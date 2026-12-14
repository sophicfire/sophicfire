// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HSNODE (docs/commands/hard_surface_nodes.md): hard-surface operations as node kinds, for an AI client building a
// part as a graph through the MCP `nodes` tool. Chamfer Edges (one or two distances), Shell (faces opened), Variable
// Fillet (radii at parameters along an edge), Draft Faces (angle, pull direction, neutral plane), Blend Surfaces and
// Match Surface (G0 / G1 / G2, with the continuity reached measured) and Part Names (the faces' and edges' lasting names,
// to give the others by name). Offset Surface (sf.offset, KindsSrfUtil.cpp) got its Solid input here too; Fillet Edges
// (sf.fillet_edges) stays the one for constant fillets.
// The geometry is the commands' own: roundEdges / shapeEdges (SolidKernel.h, OCCT when the program has it), shellSolid
// (MoveFace.h), draftFaces (FaceOps.h, OCCT) with movePlanes for solids of flat faces, blendSurfaces (BlendSrf.h),
// matchSurface (MatchSrf.h) and compareEdges (Continuity.h). The kinds run on the evaluator's own thread (not the
// model's), as every kind without mainThread does; OCCT's builders run in their throw-away child (OcctFillet.h).
// Edges and faces are given by index or by lasting name ("side.north|top", "top"), named on the spot as list_edges /
// list_faces name a solid nothing has named before (PartNames.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "core/BlendSrf.h"
#include "core/Continuity.h"
#include "core/CurveMath.h"
#include "core/FaceOps.h"
#include "core/MatchSrf.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "core/PartNames.h"
#include "core/Rebuild.h"
#include "core/SolidKernel.h"
#include "core/Tr.h"
#include "core/nodes/KindsSrfShared.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib::srfx {

namespace {

[[maybe_unused]] const char* const kHardWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Hard Surface"), QT_TRANSLATE_NOOP("DNURBS", "Chamfer Edges"), QT_TRANSLATE_NOOP("DNURBS", "Shell"),
    QT_TRANSLATE_NOOP("DNURBS", "Variable Fillet"), QT_TRANSLATE_NOOP("DNURBS", "Draft Faces"), QT_TRANSLATE_NOOP("DNURBS", "Blend Surfaces"),
    QT_TRANSLATE_NOOP("DNURBS", "Match Surface"), QT_TRANSLATE_NOOP("DNURBS", "Part Names"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Solid"), QT_TRANSLATE_NOOP("DNURBS", "Edges"), QT_TRANSLATE_NOOP("DNURBS", "Distance"),
    QT_TRANSLATE_NOOP("DNURBS", "Distance 2"), QT_TRANSLATE_NOOP("DNURBS", "Face"), QT_TRANSLATE_NOOP("DNURBS", "Done"),
    QT_TRANSLATE_NOOP("DNURBS", "Kernel"), QT_TRANSLATE_NOOP("DNURBS", "Thickness"), QT_TRANSLATE_NOOP("DNURBS", "Open Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "Volume"), QT_TRANSLATE_NOOP("DNURBS", "Parameters"), QT_TRANSLATE_NOOP("DNURBS", "Radii"),
    QT_TRANSLATE_NOOP("DNURBS", "Faces"), QT_TRANSLATE_NOOP("DNURBS", "Angle"), QT_TRANSLATE_NOOP("DNURBS", "Pull"),
    QT_TRANSLATE_NOOP("DNURBS", "Neutral Plane"), QT_TRANSLATE_NOOP("DNURBS", "Surface A"), QT_TRANSLATE_NOOP("DNURBS", "Edge A"),
    QT_TRANSLATE_NOOP("DNURBS", "Surface B"), QT_TRANSLATE_NOOP("DNURBS", "Edge B"), QT_TRANSLATE_NOOP("DNURBS", "Continuity"),
    QT_TRANSLATE_NOOP("DNURBS", "Bulge A"), QT_TRANSLATE_NOOP("DNURBS", "Bulge B"), QT_TRANSLATE_NOOP("DNURBS", "Blend"),
    QT_TRANSLATE_NOOP("DNURBS", "Achieved"), QT_TRANSLATE_NOOP("DNURBS", "Gap"), QT_TRANSLATE_NOOP("DNURBS", "Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Edge"), QT_TRANSLATE_NOOP("DNURBS", "Target"), QT_TRANSLATE_NOOP("DNURBS", "Target Edge"),
    QT_TRANSLATE_NOOP("DNURBS", "Face Names"), QT_TRANSLATE_NOOP("DNURBS", "Edge Names"), QT_TRANSLATE_NOOP("DNURBS", "Both Sides"),
};

constexpr const char* kGroup = "Hard Surface";  // the node library's sub-heading under Surface

NodeKind hardKind(const char* key, const char* name)
{
    NodeKind k = kind(key, name, "Surface");
    k.group = kGroup;
    return k;
}

std::string fmt(double d)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", d);
    return buf;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// The polysurface's lasting names, as list_faces / list_edges give them for a solid nothing has named yet.
struct Names {
    std::vector<std::string> faces, edges;
};
Names namesOf(const ON_Brep& b, double tol)
{
    Names n;
    const auto pn = partNamesFor(b, nullptr, std::string(), tol);
    if (!pn) return n;
    for (const FaceName& f : pn->faces) n.faces.push_back(f.alias);
    for (const EdgeName& e : edgeNames(b, *pn)) n.edges.push_back(e.alias);
    return n;
}

// "edge 3 'side.north|top'".
std::string partLabel(const Names& n, bool face, int i)
{
    const auto& list = face ? n.faces : n.edges;
    std::string s = std::string(face ? "face " : "edge ") + std::to_string(i);
    if (i >= 0 && size_t(i) < list.size() && !list[size_t(i)].empty()) s += " '" + list[size_t(i)] + "'";
    return s;
}

std::string someNames(const std::vector<std::string>& list)
{
    std::string s;
    for (size_t i = 0; i < list.size() && i < 16; ++i) s += (i ? ", " : "") + std::to_string(i) + " " + list[i];
    if (list.size() > 16) s += " ...";
    return s;
}

// Faces or edges given by index (a number) or by name (text; several in one text separated by ',' or ';'). False and
// `error` naming the one not found and the ones there are.
bool partsIn(const ON_Brep& b, const Data& d, bool faces, const Names& names, const char* port, std::vector<int>& out, std::string& error)
{
    const int count = faces ? b.m_F.Count() : b.m_E.Count();
    const auto& list = faces ? names.faces : names.edges;
    auto take = [&](const std::string& word) {
        const std::string w = trimmed(word);
        if (w.empty()) return true;
        char* end = nullptr;
        const long i = std::strtol(w.c_str(), &end, 10);
        if (end && *end == 0) {
            if (i < 0 || i >= count) {
                error = tr("%1: there is no %2 %3 (the solid has %4: 0 to %5).", port, faces ? "face" : "edge", std::to_string(i),
                           std::to_string(count), std::to_string(count - 1));
                return false;
            }
            out.push_back(int(i));
            return true;
        }
        const std::string lw = lower(w);
        for (size_t j = 0; j < list.size(); ++j)
            if (lower(list[j]) == lw) {
                out.push_back(int(j));
                return true;
            }
        // A short name split since ("top" when there are top.a and top.b): every piece.
        bool any = false;
        for (size_t j = 0; j < list.size(); ++j)
            if (lower(list[j]).rfind(lw + ".", 0) == 0 && faces) out.push_back(int(j)), any = true;
        if (any) return true;
        error = tr("%1: no %2 named '%3'. The %4s here: %5.", port, faces ? "face" : "edge", w, faces ? "face" : "edge", someNames(list));
        return false;
    };
    for (const Value& v : d) {
        if (v.empty()) continue;
        if (const std::string* t = v.asText()) {
            std::string cur;
            for (char c : *t + ",") {
                if (c == ',' || c == ';') {
                    if (!take(cur)) return false;
                    cur.clear();
                } else cur += c;
            }
            continue;
        }
        const auto n = convert(v, Type::Number);
        if (!n || !n->asNumber() || std::floor(*n->asNumber()) != *n->asNumber()) {
            error = tr("%1 takes %2 indices or names.", port, faces ? "face" : "edge");
            return false;
        }
        if (!take(std::to_string((long long)*n->asNumber()))) return false;
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return true;
}

// Edges between two faces (the ones a chamfer or a fillet can take); a named edge that is not: an error.
bool twoFaced(const ON_Brep& b, const std::vector<int>& edges, const Names& n, std::string& error)
{
    for (int e : edges)
        if (b.m_E[e].m_ti.Count() != 2) {
            error = tr("%1 is not between two faces (an open edge): only edges where two faces meet can be rounded or chamfered.",
                       partLabel(n, false, e));
            return false;
        }
    return true;
}

// Chamfers or fillets `size` across eat into the edges leaving the chosen edges' ends: an edge with a chosen edge at
// each end loses `size` at both, so it must be longer than that (else the two cut each other and the result is folded
// even when it reads as valid). Straight edges only (the measure is along them); false and `error` naming both edges.
bool notOverlapping(const ON_Brep& b, const std::vector<int>& edges, double size, const Names& n, const char* what, std::string& error)
{
    const std::set<int> chosen(edges.begin(), edges.end());
    std::vector<int> endsAt(size_t(b.m_V.Count()), -1);
    for (int e : edges)
        for (int vi : b.m_E[e].m_vi)
            if (vi >= 0) endsAt[size_t(vi)] = e;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& x = b.m_E[i];
        if (chosen.count(i) || x.m_vi[0] < 0 || x.m_vi[1] < 0 || x.m_vi[0] == x.m_vi[1] || !x.IsLinear()) continue;
        const int a = endsAt[size_t(x.m_vi[0])], c = endsAt[size_t(x.m_vi[1])];
        const int at = (a >= 0) + (c >= 0);
        const double len = x.PointAtStart().DistanceTo(x.PointAtEnd());
        if (at == 2 && 2 * size >= len - 1e-9) {
            error = tr("%1 %2 is too big for %3 and %4: they would meet on %5, which is only %6 long. Make it less than %7.", what, fmt(size),
                       partLabel(n, false, a), partLabel(n, false, c), partLabel(n, false, i), fmt(len), fmt(len / 2));
            return false;
        }
        if (at >= 1 && size >= len - 1e-9) {
            error = tr("%1 %2 is too big for %3: it runs past the end of %4, which is only %5 long.", what, fmt(size),
                       partLabel(n, false, a >= 0 ? a : c), partLabel(n, false, i), fmt(len));
            return false;
        }
    }
    return true;
}

// What the kernel said about the edges it could not do: "edge 3 'side.north|top': why; ...".
std::string failedEdges(const EdgeRoundResult& r, const Names& n)
{
    std::string s;
    for (size_t i = 0; i < r.failed.size(); ++i) {
        s += (i ? "; " : "") + partLabel(n, false, r.failed[i]);
        const std::string why = i < r.why.size() ? r.why[i] : std::string();
        if (!why.empty()) s += ": " + why;
    }
    return s;
}

double volumeOrZero(const ON_Brep& b)
{
    return b.IsSolid() ? brepVolume(b).value : 0;
}

bool stopped(RunArgs& a, std::string& error)
{
    if (a.ctx.progress && !a.ctx.progress(std::string(), 0)) return error = tr("Stopped."), true;
    return false;
}

std::optional<Continuity> continuityOf(const std::string& w)
{
    const std::string s = lower(trimmed(w));
    if (s == "g0" || s == "position" || s == "0") return Continuity::Position;
    if (s == "g1" || s == "tangency" || s == "tangent" || s == "1") return Continuity::Tangency;
    if (s == "g2" || s == "curvature" || s == "2") return Continuity::Curvature;
    return std::nullopt;
}
int levelOf(Continuity c) { return c == Continuity::Position ? 0 : c == Continuity::Tangency ? 1 : 2; }
std::string levelWord(int level) { return level < 0 ? std::string("none") : "G" + std::to_string(level); }

std::vector<std::pair<std::string, std::string>> continuityChoices()
{
    return {{"G0", "G0 (position)"}, {"G1", "G1 (tangency)"}, {"G2", "G2 (curvature)"}};
}

// The open edges of `b` (one face).
std::vector<int> openEdges(const ON_Brep& b)
{
    std::vector<int> out;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() == 1) out.push_back(e);
    return out;
}
ON_3dPoint edgeMiddle(const ON_Brep& b, int e) { return b.m_E[e].PointAt(b.m_E[e].Domain().Mid()); }

// The edge picked by the port (one), or with none given the open edge of `b` nearest `other`'s open edges (and that one).
bool pickEdgePair(const ON_Brep& a, const Data& da, const Names& na, const char* pa, const ON_Brep& b, const Data& db, const Names& nb,
                  const char* pb, int& ea, int& eb, std::string& error)
{
    std::vector<int> la, lb;
    if (!partsIn(a, da, false, na, pa, la, error) || !partsIn(b, db, false, nb, pb, lb, error)) return false;
    if (la.size() > 1 || lb.size() > 1) return error = tr("%1 and %2 take one edge each.", pa, pb), false;
    const std::vector<int> ca = la.empty() ? openEdges(a) : la, cb = lb.empty() ? openEdges(b) : lb;
    if (ca.empty()) return error = tr("%1: the surface has no open edge.", pa), false;
    if (cb.empty()) return error = tr("%1: the surface has no open edge.", pb), false;
    double best = ON_DBL_MAX;
    for (int i : ca)
        for (int j : cb) {
            // Nearest by the ends and the middle together, so two edges side by side beat two crossing ones.
            const ON_BrepEdge &x = a.m_E[i], &y = b.m_E[j];
            const double d = edgeMiddle(a, i).DistanceTo(edgeMiddle(b, j)) +
                             std::min(x.PointAtStart().DistanceTo(y.PointAtStart()) + x.PointAtEnd().DistanceTo(y.PointAtEnd()),
                                      x.PointAtStart().DistanceTo(y.PointAtEnd()) + x.PointAtEnd().DistanceTo(y.PointAtStart()));
            if (d < best) best = d, ea = i, eb = j;
        }
    return true;
}

// The edge of `b` lying along `target`'s edge `te` (nearest by its middle and ends), -1 when none is near.
int edgeAlong(const ON_Brep& b, const ON_Brep& target, int te, double tol)
{
    int best = -1;
    double bestD = ON_DBL_MAX;
    const ON_BrepEdge& t = target.m_E[te];
    for (int e = 0; e < b.m_E.Count(); ++e) {
        const ON_BrepEdge& x = b.m_E[e];
        const double d = std::max({edgeMiddle(b, e).DistanceTo(edgeMiddle(target, te)),
                                   std::min(x.PointAtStart().DistanceTo(t.PointAtStart()), x.PointAtStart().DistanceTo(t.PointAtEnd())),
                                   std::min(x.PointAtEnd().DistanceTo(t.PointAtStart()), x.PointAtEnd().DistanceTo(t.PointAtEnd()))});
        if (d < bestD) bestD = d, best = e;
    }
    const double size = t.PointAtStart().DistanceTo(t.PointAtEnd()) + edgeMiddle(target, te).DistanceTo(t.PointAtStart());
    return bestD <= std::max(1000 * tol, 0.01 * size) ? best : -1;
}

// How `a`'s edge `ea` meets `b`'s edge `eb` (their faces along them).
EdgeComparison meeting(const ON_Brep& a, int ea, const ON_Brep& b, int eb, double tol)
{
    ContinuityLimits lim;
    lim.distance = std::max(tol, 1e-6);
    return compareEdges(a, a.m_E[ea].m_ti[0], b, b.m_E[eb].m_ti[0], 24, lim);
}

std::vector<NodeKind> hardSurfaceKinds()
{
    std::vector<NodeKind> ks;
    // ---------------------------------------------------------------- hs.names
    {
        NodeKind k = hardKind("hs.names", "Part Names");
        k.inputs = {in("Solid", Type::Geometry)};
        k.outputs = {out("Face Names", Type::Text), out("Edge Names", Type::Text)};
        k.outputs[0].list = k.outputs[1].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Solid takes a polysurface (or a surface)."));
            if (!b) return false;
            const Names n = namesOf(*b, tolerance(a.ctx));
            for (const std::string& s : n.faces) a.out[0].push_back(Value::text(s));
            for (const std::string& s : n.edges) a.out[1].push_back(Value::text(s));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The lasting names of a polysurface's faces and edges, by index (top, side.north, side.north|top): what Chamfer Edges, Shell, Variable Fillet and Draft Faces take")));
    }
    // ---------------------------------------------------------------- hs.chamfer
    {
        NodeKind k = hardKind("hs.chamfer", "Chamfer Edges");
        k.inputs = {in("Solid", Type::Geometry), maybe(whole("Edges", Type::Any)), in("Distance", Type::Number, num(1)),
                    in("Distance 2", Type::Number, num(0)), maybe(in("Face", Type::Any))};
        k.outputs = {out("Solid", Type::Geometry), out("Done", Type::Integer), out("Volume", Type::Number), out("Kernel", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Solid takes a polysurface."));
            if (!b || stopped(a, error)) return false;
            const double tol = tolerance(a.ctx);
            const Names n = namesOf(*b, tol);
            std::vector<int> edges;
            if (!partsIn(*b, a.in[1], false, n, "Edges", edges, error)) return false;
            if (edges.empty()) return error = tr("Edges: give the edges to chamfer, by index or name (Part Names lists them): %1.", someNames(n.edges)), false;
            if (!twoFaced(*b, edges, n, error)) return false;
            const double d1 = number(a.in[2]), d2raw = number(a.in[3]);
            const double d2 = d2raw > 0 ? d2raw : d1;
            if (!(d1 > tol)) return error = tr("Distance must be more than the model's tolerance (%1).", fmt(tol)), false;
            if (!notOverlapping(*b, edges, std::max(d1, d2), n, "Distance", error)) return false;
            EdgeRoundResult r;
            if (std::abs(d1 - d2) <= tol) {
                r = roundEdges(*b, edges, d1, true, tol);
            } else {
                // Two distances: Distance on Face (one of each edge's two faces; none given: its first), Distance 2 on the other.
                std::vector<int> faceList;
                if (!partsIn(*b, a.in[4], true, n, "Face", faceList, error)) return false;
                if (faceList.size() > 1) return error = tr("Face takes one face."), false;
                std::vector<EdgeShape> shapes;
                for (int e : edges) {
                    EdgeShape s;
                    s.edge = e, s.d1 = d1, s.d2 = d2;
                    const ON_BrepEdge& be = b->m_E[e];
                    const int f0 = b->m_T[be.m_ti[0]].m_li >= 0 ? b->m_T[be.m_ti[0]].Face()->m_face_index : -1;
                    const int f1 = b->m_T[be.m_ti[1]].m_li >= 0 ? b->m_T[be.m_ti[1]].Face()->m_face_index : -1;
                    s.face = f0;
                    if (!faceList.empty()) {
                        if (faceList[0] == f1) s.face = f1;
                        else if (faceList[0] != f0) {
                            // Not beside this edge: Distance goes on the edge's face nearest it (its side of the part).
                            const ON_3dPoint m = faceMiddleNormal(*b, faceList[0]).point;
                            const double dd0 = faceMiddleNormal(*b, f0).point.DistanceTo(m), dd1 = faceMiddleNormal(*b, f1).point.DistanceTo(m);
                            s.face = dd1 < dd0 ? f1 : f0;
                        }
                    }
                    shapes.push_back(s);
                }
                r = shapeEdges(*b, shapes, true, tol);
                if (!r.brep && !occtShapingAvailable())
                    return error = tr("A chamfer with two different distances needs OCCT, which this build does not have; give Distance 2 0 for an even chamfer."), false;
            }
            if (!r.brep) return error = tr("The chamfer could not be made: %1.", failedEdges(r, n)), false;
            if (!r.failed.empty()) a.warnings.push_back(tr("Some edges were left sharp: %1.", failedEdges(r, n)));
            const int done = int(edges.size() - r.failed.size());
            const double v = volumeOrZero(*r.brep);
            a.out[0].push_back(geometry(std::move(r.brep)));
            a.out[1].push_back(Value::integer(done));
            a.out[2].push_back(Value::number(v));
            a.out[3].push_back(Value::text(r.kernel.empty() ? "Sophicfire" : r.kernel == "DNURBS" ? "Sophicfire" : r.kernel));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Edges of a solid cut off flat: Distance back along both faces, or Distance on Face and Distance 2 on the other (OCCT). Edges by index or lasting name (side.north|top)")));
    }
    // ---------------------------------------------------------------- hs.shell
    {
        NodeKind k = hardKind("hs.shell", "Shell");
        k.inputs = {in("Solid", Type::Geometry), in("Thickness", Type::Number, num(1)), maybe(whole("Open Faces", Type::Any))};
        k.outputs = {out("Solid", Type::Geometry), out("Volume", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Solid takes a closed polysurface."));
            if (!b || stopped(a, error)) return false;
            const double tol = tolerance(a.ctx), t = number(a.in[1]);
            if (!(t > tol)) return error = tr("Thickness must be more than the model's tolerance (%1).", fmt(tol)), false;
            const Names n = namesOf(*b, tol);
            std::vector<int> open;
            if (!partsIn(*b, a.in[2], true, n, "Open Faces", open, error)) return false;
            MoveFacesResult r = shellSolid(*b, open, t, tol);
            if (!r.brep) {
                std::string which;
                for (size_t i = 0; i < open.size(); ++i) which += (i ? ", " : "") + partLabel(n, true, open[i]);
                return error = tr("The solid could not be shelled%1: %2", which.empty() ? std::string() : " (opening " + which + ")",
                                  r.why.empty() ? std::string("no reason given.") : r.why),
                       false;
            }
            const double v = volumeOrZero(*r.brep);
            a.out[0].push_back(geometry(std::move(r.brep)));
            a.out[1].push_back(Value::number(v));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A solid hollowed with walls Thickness thick inside it, Open Faces (index or name: top) taken away; none: a sealed hollow")));
    }
    // ---------------------------------------------------------------- hs.fillet.variable
    {
        NodeKind k = hardKind("hs.fillet.variable", "Variable Fillet");
        k.inputs = {in("Solid", Type::Geometry), maybe(whole("Edges", Type::Any)), whole("Parameters", Type::Number, num(0)),
                    whole("Radii", Type::Number, num(1))};
        k.inputs[2].defaults = {Value::number(0), Value::number(1)};
        k.inputs[3].defaults = {Value::number(1), Value::number(2)};
        k.outputs = {out("Solid", Type::Geometry), out("Done", Type::Integer), out("Volume", Type::Number), out("Kernel", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Solid takes a polysurface."));
            if (!b || stopped(a, error)) return false;
            const double tol = tolerance(a.ctx);
            const Names n = namesOf(*b, tol);
            std::vector<int> edges;
            if (!partsIn(*b, a.in[1], false, n, "Edges", edges, error)) return false;
            if (edges.empty()) return error = tr("Edges: give the edges to round, by index or name (Part Names lists them): %1.", someNames(n.edges)), false;
            if (!twoFaced(*b, edges, n, error)) return false;
            std::vector<double> ts, rs;
            for (const Value& v : a.in[2])
                if (auto c = convert(v, Type::Number); c && c->asNumber()) ts.push_back(*c->asNumber());
            for (const Value& v : a.in[3])
                if (auto c = convert(v, Type::Number); c && c->asNumber()) rs.push_back(*c->asNumber());
            if (ts.empty() || ts.size() != rs.size())
                return error = tr("Parameters and Radii must be lists of the same length (%1 and %2): a radius at each parameter.",
                                  std::to_string(ts.size()), std::to_string(rs.size())),
                       false;
            for (size_t i = 0; i < ts.size(); ++i) {
                if (ts[i] < -1e-9 || ts[i] > 1 + 1e-9) return error = tr("Parameters are shares of the edge's length, 0 to 1 (%1 is not).", fmt(ts[i])), false;
                if (!(rs[i] > tol)) return error = tr("Every radius must be more than the model's tolerance (radius %1 is %2).", std::to_string(i), fmt(rs[i])), false;
            }
            const double rmin = *std::min_element(rs.begin(), rs.end()), rmax = *std::max_element(rs.begin(), rs.end());
            if (!notOverlapping(*b, edges, rmax, n, "Radius", error)) return false;
            EdgeRoundResult r;
            if (rmax - rmin <= tol) {
                r = roundEdges(*b, edges, rmin, false, tol);  // one radius: the usual fillet (OCCT or Sophicfire's own)
            } else {
                // Each edge's radius law: the radii at the points at those shares of its length (its ends among them).
                // In order along the edge; an end not given takes the radius nearest it.
                std::vector<std::pair<double, double>> law;
                for (size_t i = 0; i < ts.size(); ++i) law.emplace_back(std::clamp(ts[i], 0.0, 1.0), rs[i]);
                std::sort(law.begin(), law.end());
                if (law.front().first > 1e-9) law.insert(law.begin(), {0.0, law.front().second});
                if (law.back().first < 1 - 1e-9) law.emplace_back(1.0, law.back().second);
                std::vector<EdgeShape> shapes;
                for (int e : edges) {
                    EdgeShape s;
                    s.edge = e;
                    const ON_BrepEdge& be = b->m_E[e];
                    const double len = arcLength(be, be.Domain().Min(), be.Domain().Max());
                    std::vector<double> lengths;
                    for (const auto& [t, r0] : law) lengths.push_back(t * len);
                    const std::vector<double> at = len > 0 ? parametersAtLengths(be, lengths) : std::vector<double>{};
                    for (size_t i = 0; i < law.size(); ++i) {
                        const double t = i < at.size() ? at[i] : be.Domain().ParameterAt(law[i].first);
                        s.radii.emplace_back(be.PointAt(t), law[i].second);
                    }
                    shapes.push_back(std::move(s));
                }
                r = shapeEdges(*b, shapes, false, tol);
                if (!r.brep && !occtShapingAvailable())
                    return error = tr("A radius changing along the edge needs OCCT, which this build does not have; give one radius (all Radii the same) for a plain fillet."), false;
            }
            if (!r.brep) return error = tr("The fillet could not be made: %1.", failedEdges(r, n)), false;
            if (!r.failed.empty()) a.warnings.push_back(tr("Some edges were left sharp: %1.", failedEdges(r, n)));
            const int done = int(edges.size() - r.failed.size());
            const double v = volumeOrZero(*r.brep);
            a.out[0].push_back(geometry(std::move(r.brep)));
            a.out[1].push_back(Value::integer(done));
            a.out[2].push_back(Value::number(v));
            a.out[3].push_back(Value::text(r.kernel.empty() || r.kernel == "DNURBS" ? "Sophicfire" : r.kernel));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Edges of a solid rounded with a radius that changes along them: Radii at Parameters (shares 0 to 1 of each edge's length; OCCT); all radii the same: a plain fillet")));
    }
    // ---------------------------------------------------------------- hs.draft
    {
        NodeKind k = hardKind("hs.draft", "Draft Faces");
        k.inputs = {in("Solid", Type::Geometry), maybe(whole("Faces", Type::Any)), in("Angle", Type::Number, num(3)),
                    in("Pull", Type::Vector, vector(0, 0, 1)), in("Neutral Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Solid", Type::Geometry), out("Faces", Type::Integer), out("Volume", Type::Number), out("Kernel", Type::Text)};
        k.outputs[1].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Solid takes a closed polysurface."));
            if (!b || stopped(a, error)) return false;
            if (!b->IsSolid()) return error = tr("Solid must be closed: draft tilts the faces of a solid."), false;
            const double tol = tolerance(a.ctx), deg = number(a.in[2]);
            if (!(std::abs(deg) > 1e-6 && std::abs(deg) < 89.9)) return error = tr("Angle is in degrees, more than 0 and less than 90 (or negative to lean out)."), false;
            ON_3dVector pull = vectorOf(a.in[3]);
            if (!pull.Unitize()) return error = tr("Pull must be a direction (not zero): the way the part comes out of its mould."), false;
            const ON_Plane neutral = planeOf(a.in[4]);
            const Names n = namesOf(*b, tol);
            std::vector<int> faces;
            if (!partsIn(*b, a.in[1], true, n, "Faces", faces, error)) return false;
            if (faces.empty())  // none given: every face the pull runs along (its walls)
                for (int f = 0; f < b->m_F.Count(); ++f)
                    if (std::abs(outwardNormal(*b, f) * pull) < 0.02) faces.push_back(f);
            if (faces.empty()) return error = tr("Faces: no face runs along Pull (its walls); give the faces to draft by index or name: %1.", someNames(n.faces)), false;
            for (int f : faces)
                if (std::abs(outwardNormal(*b, f) * neutral.zaxis) > 1 - 1e-9)
                    return error = tr("%1 is parallel to the neutral plane, so there is no line to tilt it about; leave it out.", partLabel(n, true, f)), false;
            const double angle = deg * ON_PI / 180;
            // Every wall leans the same way: toward the part's middle as it goes along Pull. An outside wall's normal then
            // turns towards Pull, an inside wall's (a shell's, a pocket's: its normal faces the middle) away from it, so
            // the two walls of a shell stay parallel and it keeps its thickness.
            const ON_3dPoint mid = b->BoundingBox().Center();
            std::vector<int> outer, inner;
            for (int f : faces) {
                const FacePoint fp = faceMiddleNormal(*b, f);
                ON_3dVector h = fp.point - mid;
                h -= (h * pull) * pull;
                (outwardNormal(*b, f) * h < 0 ? inner : outer).push_back(f);
            }
            MoveFacesResult r;
            std::string kernel;
            std::string planarWhy;
            const bool flat = planarSolid(*b, tol, &planarWhy);
            if (flat) {
                // A solid of flat faces: each face's plane turned about the line where it meets the neutral plane; the
                // corners go where their planes now meet. Exact, all in one go.
                std::vector<std::pair<int, ON_Plane>> planes;
                for (int f : faces) {
                    const ON_3dVector nf = outwardNormal(*b, f);
                    const FacePoint fp = faceMiddleNormal(*b, f);
                    ON_Line axis;
                    if (!ON_Intersect(ON_Plane(fp.point, nf), neutral, axis))
                        return error = tr("%1 does not meet the neutral plane.", partLabel(n, true, f)), false;
                    ON_3dVector d = axis.Direction();
                    d.Unitize();
                    const bool in = std::find(inner.begin(), inner.end(), f) != inner.end();
                    ON_3dVector up = nf;
                    up.Rotate(angle, d);
                    if ((up * pull < nf * pull) != in) up = nf, up.Rotate(-angle, d);
                    planes.emplace_back(f, ON_Plane(axis.from, up));
                }
                r = movePlanes(*b, planes, tol);
                kernel = "Sophicfire";
            }
            if (!r.brep && faceOpsAvailable()) {
                // OCCT: the outside walls, then the inside ones the other way (found again on the result by where they were).
                const std::string planarFail = r.why;
                r = outer.empty() ? MoveFacesResult{std::make_unique<ON_Brep>(*b), {}} : draftFaces(*b, outer, pull, neutral, angle, tol);
                if (r.brep && !inner.empty()) {
                    std::vector<int> again;
                    for (int f : inner) {
                        const FacePoint was = faceMiddleNormal(*b, f);
                        int best = -1;
                        double bestD = ON_DBL_MAX;
                        for (int g = 0; g < r.brep->m_F.Count(); ++g) {
                            const FacePoint now = faceMiddleNormal(*r.brep, g);
                            const double dd = now.point.DistanceTo(was.point);
                            if (now.normal * was.normal > 0.99 && dd < bestD) bestD = dd, best = g;
                        }
                        if (best >= 0) again.push_back(best);
                    }
                    const ON_Brep first = *r.brep;
                    r = draftFaces(first, again, pull, neutral, -angle, tol);
                }
                if (!r.brep && !planarFail.empty()) r.why += " (" + planarFail + ")";
                kernel = "OCCT";
            }
            if (!r.brep) {
                std::string which;
                for (size_t i = 0; i < faces.size() && i < 8; ++i) which += (i ? ", " : "") + partLabel(n, true, faces[i]);
                std::string why = r.why;
                if (!faceOpsAvailable() && !flat) why = tr("a solid with curved faces is drafted by OCCT, which this build does not have (%1)", planarWhy);
                return error = tr("The faces could not be drafted (%1): %2", which, why.empty() ? std::string("no reason given.") : why), false;
            }
            const double v = volumeOrZero(*r.brep);
            a.out[0].push_back(geometry(std::move(r.brep)));
            for (int f : faces) a.out[1].push_back(Value::integer(f));
            a.out[2].push_back(Value::number(v));
            a.out[3].push_back(Value::text(kernel));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Faces of a solid tilted by Angle (degrees) about where they meet the neutral plane, leaning in along Pull so the part leaves its mould; no faces given: every wall along Pull")));
    }
    // ---------------------------------------------------------------- hs.blendsrf
    {
        NodeKind k = hardKind("hs.blendsrf", "Blend Surfaces");
        k.inputs = {in("Surface A", Type::Geometry), maybe(in("Edge A", Type::Any)), in("Surface B", Type::Geometry), maybe(in("Edge B", Type::Any)),
                    in("Continuity", Type::Text, text("G2")), in("Bulge A", Type::Number, num(1)), in("Bulge B", Type::Number, num(1))};
        k.inputs[4].choices = continuityChoices;
        k.outputs = {out("Blend", Type::Geometry), out("Achieved", Type::Text), out("Gap", Type::Number), out("Angle", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> ka, kb;
            const ON_Brep* sa = brepIn(a.in[0], ka, error, tr("Surface A takes a surface or polysurface."));
            if (!sa) return false;
            const ON_Brep* sb = brepIn(a.in[2], kb, error, tr("Surface B takes a surface or polysurface."));
            if (!sb || stopped(a, error)) return false;
            const auto c = continuityOf(words(a.in[4]));
            if (!c) return error = tr("Continuity is G0, G1 or G2."), false;
            const double tol = tolerance(a.ctx);
            const Names na = namesOf(*sa, tol), nb = namesOf(*sb, tol);
            int ea = -1, eb = -1;
            if (!pickEdgePair(*sa, a.in[1], na, "Edge A", *sb, a.in[3], nb, "Edge B", ea, eb, error)) return false;
            if (const std::string w = blendEdgeRefusal(*sa, ea); !w.empty()) return error = tr("Edge A (%1): %2", partLabel(na, false, ea), w), false;
            if (const std::string w = blendEdgeRefusal(*sb, eb); !w.empty()) return error = tr("Edge B (%1): %2", partLabel(nb, false, eb), w), false;
            const double ba = number(a.in[5]), bb = number(a.in[6]);
            if (!(ba > 0) || !(bb > 0)) return error = tr("Bulge A and Bulge B must be more than 0 (1: the usual)."), false;
            BlendSrfEdge A{sa, ea, *c, ba}, B{sb, eb, *c, bb};
            std::string why;
            auto r = blendSurfaces(A, B, tol, why);
            if (!r) return error = tr("The blend could not be made between %1 and %2: %3", partLabel(na, false, ea), partLabel(nb, false, eb), why), false;
            // What it reached: its edge along each, compared as EdgeContinuity compares them; the worse of the two.
            int level = 2;
            double gap = 0, ang = 0;
            for (const auto& [s, e] : {std::pair<const ON_Brep*, int>{sa, ea}, std::pair<const ON_Brep*, int>{sb, eb}}) {
                const int be = edgeAlong(*r, *s, e, tol);
                if (be < 0) {
                    level = -1;
                    continue;
                }
                const EdgeComparison m = meeting(*r, be, *s, e, tol);
                level = std::min(level, m.ok ? m.level : -1);
                gap = std::max(gap, m.maxDistance), ang = std::max(ang, m.maxAngle * 180 / ON_PI);
            }
            if (level < levelOf(*c)) a.warnings.push_back(tr("Asked for %1, reached %2.", levelWord(levelOf(*c)), levelWord(level)));
            a.out[0].push_back(geometry(std::move(r)));
            a.out[1].push_back(Value::text(levelWord(level)));
            a.out[2].push_back(Value::number(gap));
            a.out[3].push_back(Value::number(ang));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface joining an open edge of one surface to an open edge of another, G0, G1 or G2 at both (no edges given: the nearest pair); Achieved: the continuity measured")));
    }
    // ---------------------------------------------------------------- hs.matchsrf
    {
        NodeKind k = hardKind("hs.matchsrf", "Match Surface");
        k.inputs = {in("Surface", Type::Geometry), maybe(in("Edge", Type::Any)), in("Target", Type::Geometry), maybe(in("Target Edge", Type::Any)),
                    in("Continuity", Type::Text, text("G2"))};
        k.inputs[4].choices = continuityChoices;
        k.outputs = {out("Surface", Type::Geometry), out("Achieved", Type::Text), out("Gap", Type::Number), out("Angle", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> ka, kb;
            const ON_Brep* s = brepIn(a.in[0], ka, error, tr("Surface takes a surface."));
            if (!s) return false;
            const ON_Brep* t = brepIn(a.in[2], kb, error, tr("Target takes a surface or polysurface."));
            if (!t || stopped(a, error)) return false;
            if (s->m_F.Count() != 1) return error = tr("Surface takes a single surface (this has %1 faces): match changes one surface.", std::to_string(s->m_F.Count())), false;
            const auto c = continuityOf(words(a.in[4]));
            if (!c) return error = tr("Continuity is G0, G1 or G2."), false;
            const double tol = tolerance(a.ctx);
            const Names ns = namesOf(*s, tol), nt = namesOf(*t, tol);
            int e = -1, te = -1;
            if (!pickEdgePair(*s, a.in[1], ns, "Edge", *t, a.in[3], nt, "Target Edge", e, te, error)) return false;
            if (const std::string w = matchEdgeRefusal(*s, e); !w.empty()) return error = tr("Edge (%1): %2", partLabel(ns, false, e), w), false;
            int added = 0;
            std::string why;
            auto r = matchSurface(*s, e, *t, te, *c, tol, added, why);
            if (!r && why.find("too few control points") != std::string::npos) {
                // A flat or ruled surface (degree 1, two points across) cannot take G1 / G2: rebuilt first to a cubic with
                // at least 4 points each way (a plane stays exact), as MatchSrf's message asks a user to do by hand.
                ON_NurbsSurface n;
                if (s->m_F[0].GetNurbForm(n)) {
                    double dev = 0;
                    std::string rwhy;
                    auto rb = rebuildFace(*s, std::max(n.CVCount(0), 4), std::max(n.CVCount(1), 4), std::max(n.Degree(0), 3),
                                          std::max(n.Degree(1), 3), tol, dev, rwhy);
                    if (rb) {
                        std::string why2;
                        if (auto r2 = matchSurface(*rb, e, *t, te, *c, tol, added, why2)) {
                            r = std::move(r2);
                            a.warnings.push_back(tr("Surface had too few control points across for %1: rebuilt to a cubic first (it moved %2 at most).",
                                                    levelWord(levelOf(*c)), fmt(dev)));
                        } else why = why2;
                    }
                }
            }
            if (!r) return error = tr("%1 could not be matched to %2: %3", partLabel(ns, false, e), partLabel(nt, false, te), why), false;
            int level = -1;
            double gap = 0, ang = 0;
            if (const int me = edgeAlong(*r, *t, te, tol); me >= 0) {
                const EdgeComparison m = meeting(*r, me, *t, te, tol);
                level = m.ok ? m.level : -1, gap = m.maxDistance, ang = m.maxAngle * 180 / ON_PI;
            }
            if (level < levelOf(*c)) a.warnings.push_back(tr("Asked for %1, reached %2.", levelWord(levelOf(*c)), levelWord(level)));
            a.out[0].push_back(geometry(std::move(r)));
            a.out[1].push_back(Value::text(levelWord(level)));
            a.out[2].push_back(Value::number(gap));
            a.out[3].push_back(Value::number(ang));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface's edge moved onto an edge of a target, meeting it G0, G1 or G2 (no edges given: the nearest pair); Achieved: the continuity measured")));
    }
    return ks;
}

}  // namespace

// Made when the list of kinds is first used (NodeKinds.h, addKindSource).
[[maybe_unused]] const bool hardSurfaceAdded = addKindSource([] { return hardSurfaceKinds(); });

}  // namespace dn::nodes::kindlib::srfx

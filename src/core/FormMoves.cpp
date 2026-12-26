// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A: the move executor (FormMoves.h). Each operation is translated against the shape as it is, then run in a
// scratch document of its own through the command runner and the line player, as run_command and the intents do.
#include "core/FormMoves.h"

#include "core/AlignShapes.h"
#include "core/Check.h"
#include "core/SectionCage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>

#include "core/BoundingBox.h"
#include "core/CommandRunner.h"
#include "core/Contour.h"
#include "core/CurveMath.h"
#include "core/Features.h"
#include "core/FormMovesHard.h"
#include "core/FormStyle.h"
#include "core/IntentChecks.h"
#include "core/Interrupt.h"
#include "core/Measure.h"
#include "core/PartsByIndex.h"
#include "core/PlanExpect.h"
#include "core/PointsFromObjects.h"
#include "core/StyleFit.h"
#include "core/ToolsFiles.h"

namespace dn::form {

const char* const kRunRecordKey = "dn.form_style";

namespace {

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.6g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

std::string pt(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

const char* axisName(int a) { return a == 0 ? "x" : a == 1 ? "y" : "z"; }

IntentStep runStep(const std::string& line)
{
    Json a = Json::object();
    a.set("command", Json::string(line));
    return {"run_command", a};
}

IntentStep selectStep(std::vector<Json> ids)
{
    Json a = Json::object();
    Json arr = Json::array();
    for (auto& v : ids) arr.push(v);
    a.set("ids", arr);
    return {"select", a};
}

IntentStep keyStep(const char* key)
{
    Json a = Json::object();
    a.set("key", Json::string(key));
    return {"send_input", a};
}

IntentStep intentStep(const Json& intent) { return {"intent", intent}; }

Json target() { return Json::string("$target"); }

// ---- reading the shape

struct EdgeInfo {
    int index = 0;
    ON_3dPoint a, b, mid;
    bool closed = false;
    double length = 0;
    double angle = 0;  // degrees between the two faces' normals at the middle (0: tangent)
    bool sharp = false;
    int faces[2] = {-1, -1};
    int axis = -1;     // a straight-ish edge's axis (0 x, 1 y, 2 z), -1 when it runs along none
};

ON_3dVector faceNormal(const ON_Brep& b, int fi, const ON_2dPoint& uv)
{
    const ON_BrepFace& f = b.m_F[fi];
    ON_3dVector n = f.NormalAt(uv.x, uv.y);
    if (f.m_bRev) n = -n;
    return n;
}

std::vector<EdgeInfo> edgeInfos(const ON_Brep& b)
{
    std::vector<EdgeInfo> out;
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        EdgeInfo info;
        info.index = ei;
        const ON_Interval d = e.Domain();
        info.a = e.PointAt(d[0]), info.b = e.PointAt(d[1]), info.mid = e.PointAt(d.Mid());
        info.closed = info.a.DistanceTo(info.b) < 1e-9 * (1 + info.a.DistanceTo(ON_3dPoint::Origin)) || e.IsClosed();
        double len = 0;
        for (int k = 0; k < 32; ++k) len += e.PointAt(d.ParameterAt(k / 32.0)).DistanceTo(e.PointAt(d.ParameterAt((k + 1) / 32.0)));
        info.length = len;
        if (e.m_ti.Count() == 2) {
            double worst = 0;
            for (double s : {0.2, 0.5, 0.8}) {
                ON_3dVector n[2];
                for (int k = 0; k < 2; ++k) {
                    const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
                    const ON_Interval td = t.Domain();
                    // the trims may run against the edge: both ends of the sample pair alike near the middle
                    const double tp = td.ParameterAt(t.m_bRev3d ? 1 - s : s);
                    n[k] = faceNormal(b, t.FaceIndexOf(), ON_2dPoint(t.PointAt(tp)));
                    info.faces[k] = t.FaceIndexOf();
                }
                if (n[0].Unitize() && n[1].Unitize()) worst = std::max(worst, std::acos(std::clamp(n[0] * n[1], -1.0, 1.0)) * 180 / ON_PI);
            }
            info.angle = worst;
            info.sharp = worst > 8;
        }
        if (!info.closed) {
            ON_3dVector dir = info.b - info.a;
            if (dir.Unitize())
                for (int k = 0; k < 3; ++k)
                    if (std::fabs(dir[k]) > 0.92) info.axis = k;
        }
        out.push_back(info);
    }
    return out;
}

// The largest flat face (its index and area; -1 when none).
// The largest flat face (its index and area; -1 when none). Faces at least 0.8 of the largest count as as large: of
// those, the one facing most upward (a box's top, not its bottom: the face one looks at).
std::pair<int, double> largestFlatFace(const ON_Brep& b, double tol)
{
    std::vector<std::pair<int, double>> flat;
    double most = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        ON_Plane p;
        if (!b.m_F[fi].IsPlanar(&p, std::max(tol, 1e-6))) continue;
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        const double a = one ? brepAreaQuick(*one) : 0;
        flat.push_back({fi, a});
        most = std::max(most, a);
    }
    int best = -1;
    double bestArea = 0, bestUp = -2;
    for (const auto& [fi, a] : flat) {
        if (a < 0.8 * most) continue;
        ON_Plane p;
        b.m_F[fi].IsPlanar(&p, std::max(tol, 1e-6));
        const double up = (b.m_F[fi].m_bRev ? -1.0 : 1.0) * p.zaxis.z;
        if (up > bestUp + 1e-9) bestUp = up, best = fi, bestArea = a;
    }
    return {best, bestArea};
}

// The shape's box and sides.
MoveShape shapeOf(const Document& doc, ObjectId id)
{
    MoveShape s;
    s.doc = &doc;
    s.id = id;
    const Object* o = doc.find(id);
    s.geometry = o ? o->geometry.get() : nullptr;
    s.brep = ON_Brep::Cast(s.geometry);
    if (s.geometry) s.box = tightBoxIn({s.geometry}, ON_Plane::World_xy);  // the shape's own extremes, not its control points'
    if (s.box.IsValid()) {
        const ON_3dVector d = s.box.Diagonal();
        for (int k = 0; k < 3; ++k) s.side[k] = d[k];
        int order[3] = {0, 1, 2};
        std::sort(order, order + 3, [&](int x, int y) { return s.side[x] > s.side[y]; });
        s.longAxis = order[0], s.midAxis = order[1], s.shortAxis = order[2];
    }
    return s;
}

// ---- the ops' parameters


// A tier's radius: edges.first x edges.ratio^(tier - 1), a share of the smallest dimension.
double tierSize(const Json& style, int tier)
{
    const double first = dn::style::number(style, "edges", "first", 0.2), ratio = dn::style::number(style, "edges", "ratio", 0.4);
    return first * std::pow(ratio, std::max(0, tier - 1));
}

std::string edgeList(const std::vector<int>& e)
{
    std::string s;
    for (size_t i = 0; i < e.size() && i < 12; ++i) s += (i ? ", " : "") + std::to_string(e[i]);
    if (e.size() > 12) s += " ... (" + std::to_string(e.size()) + ")";
    return s;
}

// The sharp edges a move's `on` names.
std::vector<int> edgesOn(const MoveContext& c, const std::string& on, std::string& said)
{
    const MoveShape& s = c.shape;
    std::vector<int> out;
    if (!s.brep) return out;
    const auto infos = edgeInfos(*s.brep);
    const double h = std::max(s.side[2], 1e-9);
    std::set<int> rim;
    if (on == "rim") {
        const FeatureSet fs = recognizeFeatures(*s.brep, c.tol);
        for (const Feature& f : fs.features)
            if (f.type == "hole" || f.type == "cutout" || f.type == "pocket")
                for (int e : f.edges) rim.insert(e);
    }
    // Card 61F: outer: the body's own edges, between faces of a size (each over 3 % of the surface), not the rims of small
    // holes, slots and bosses made before it (so a grid of perforations is cut on the plain box and the body rounded after).
    std::set<int> small;
    if (on == "outer") {
        std::vector<double> area(size_t(s.brep->m_F.Count()), 0);
        double total = 0;
        for (int fi = 0; fi < s.brep->m_F.Count(); ++fi) {
            std::unique_ptr<ON_Brep> one(s.brep->DuplicateFace(fi, false));
            area[size_t(fi)] = one ? brepAreaQuick(*one) : 0;
            total += area[size_t(fi)];
        }
        for (int fi = 0; fi < s.brep->m_F.Count(); ++fi)
            if (area[size_t(fi)] < 0.03 * total) small.insert(fi);
    }
    std::set<int> outline;
    if (on == "outline") {
        const int fi = largestFlatFace(*s.brep, c.tol).first;
        if (fi >= 0)
            for (int k = 0; k < s.brep->m_F[fi].m_li.Count(); ++k) {
                const ON_BrepLoop& loop = s.brep->m_L[s.brep->m_F[fi].m_li[k]];
                for (int j = 0; j < loop.m_ti.Count(); ++j)
                    if (s.brep->m_T[loop.m_ti[j]].m_ei >= 0) outline.insert(s.brep->m_T[loop.m_ti[j]].m_ei);
            }
    }
    for (const EdgeInfo& e : infos) {
        if (!e.sharp) continue;
        bool take = false;
        if (on.empty() || on == "all" || on == "sharp" || on == "remaining") take = true;
        else if (on == "long") take = e.axis == s.longAxis;
        else if (on == "short") take = e.axis == s.shortAxis;
        else if (on == "across") take = e.axis != s.longAxis;  // 61B: all but the ones along the length (the ends' outlines)
        else if (on == "vertical") take = e.axis == 2;
        else if (on == "horizontal") take = e.axis != 2 && std::fabs(e.a.z - e.b.z) < 0.02 * h;
        else if (on == "top") take = e.mid.z > s.box.m_max.z - 0.02 * h && std::fabs(e.a.z - e.b.z) < 0.02 * h;
        else if (on == "bottom") take = e.mid.z < s.box.m_min.z + 0.02 * h && std::fabs(e.a.z - e.b.z) < 0.02 * h;
        else if (on == "rim") take = rim.count(e.index) > 0;
        else if (on == "outline") take = outline.count(e.index) > 0;
        else if (on == "outer") take = !small.count(e.faces[0]) && !small.count(e.faces[1]);
        if (take) out.push_back(e.index);
    }
    said = std::to_string(out.size()) + " " + (on.empty() ? std::string("sharp") : on) + " edge" + (out.size() == 1 ? "" : "s");
    return out;
}

// ---- the translators

MoveExpansion roundEdges(const MoveContext& c, bool chamfer)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep) return e.gap = std::string(chamfer ? "chamfer" : "fillet") + " needs a polysurface (this shape is a " + (s.geometry ? "mesh or SubD" : "nothing") + ")", e;
    const std::string on = lower(m.str("on", "all"));
    std::string said;
    std::vector<int> edges = edgesOn(c, on, said);
    if (edges.empty()) return e.skip = "no sharp edges are " + (on == "all" ? std::string("left") : on) + " on this shape", e;
    const int tier = int(m.num("tier", 0));
    double sz = m.get("size") ? m.num("size") : tierSize(*c.style, tier > 0 ? tier : 1);
    double size = sz * s.minDim();
    const double asked = size;
    // A hole's rim takes at most 0.45 of the hole's radius: more (a pierced blob's rim on a curved face) sends OCCT's
    // fillet into an approximation that does not end and cannot be stopped.
    {
        const FeatureSet fs = recognizeFeatures(*s.brep, c.tol);
        const std::set<int> chosen(edges.begin(), edges.end());
        for (const Feature& f : fs.features) {
            if (f.type != "hole") continue;
            const Info* d = f.info.get("diameter");
            if (!d) continue;
            const bool touches = std::any_of(f.edges.begin(), f.edges.end(), [&](int x) { return chosen.count(x) > 0; });
            if (touches && size > 0.45 * 0.5 * d->number) {
                size = 0.45 * 0.5 * d->number;
                e.notes.push_back("a hole's rim (D" + num(d->number) + ") takes at most 0.45 of its radius: " + num(size));
            }
        }
    }
    // Card 35L-B's check: a size its neighbouring faces cannot take is made smaller (and said so), at most 4 times.
    const double beforeCheck = size;
    // Card 77L: measured once, not again for every size.
    std::vector<EdgeRoundingLimit> limits = edgeRoundingLimits(*s.brep, edges);
    std::string why = edgeRoundingRefusal(limits, size, chamfer);
    for (int k = 0; k < 4 && !why.empty(); ++k) {
        size *= 0.7;
        why = edgeRoundingRefusal(limits, size, chamfer);
    }
    // Card 77L: the edges too narrow for even that size (fine grooves' rims) left as they are and the others rounded, when
    // the two sets do not meet at a corner (a rounding running into a sharp edge of another size is what kernels fail at).
    if (!why.empty()) {
        std::set<int> narrow, corners;
        for (const EdgeRoundingLimit& l : limits)
            if (size >= l.limit * (1 - 1e-6)) narrow.insert(l.edge);
        for (int x : narrow)
            for (int k = 0; k < 2; ++k) corners.insert(s.brep->m_E[x].m_vi[k]);
        std::vector<int> wide;
        bool apart = true;
        for (int x : edges) {
            if (narrow.count(x)) continue;
            wide.push_back(x);
            for (int k = 0; k < 2; ++k) apart = apart && !corners.count(s.brep->m_E[x].m_vi[k]);
        }
        if (apart && !wide.empty()) {
            edges = wide;
            limits = edgeRoundingLimits(*s.brep, edges);
            size = beforeCheck;
            why = edgeRoundingRefusal(limits, size, chamfer);
            for (int k = 0; k < 4 && !why.empty(); ++k) {
                size *= 0.7;
                why = edgeRoundingRefusal(limits, size, chamfer);
            }
            if (why.empty()) e.notes.push_back(std::to_string(narrow.size()) + " edges whose faces are too narrow for it (edge " + std::to_string(*narrow.begin()) + " ...) left sharp");
        }
    }
    if (!why.empty()) return e.skip = "the edges cannot take a " + std::string(chamfer ? "chamfer" : "fillet") + " of " + num(asked) + " or less: " + why, e;
    if (size < beforeCheck) e.notes.push_back("size " + num(beforeCheck) + " was more than the faces beside the edges take: made " + num(size));
    e.sizeUsed = size / std::max(s.minDim(), 1e-12);
    Json intent = Json::object();
    intent.set("op", Json::string(chamfer ? "chamfer" : "fillet"));
    intent.set("id", target());
    Json arr = Json::array();
    for (int i : edges) arr.push(Json::number(i));
    intent.set("edges", arr);
    intent.set(chamfer ? "distance" : "radius", Json::number(size));
    e.calls.push_back(intentStep(intent));
    e.summary = std::string(chamfer ? "chamfer " : "fillet R") + num(size) + (tier > 0 ? " (tier " + std::to_string(tier) + ")" : std::string()) + " on " + said +
                " (" + edgeList(edges) + ")";
    return e;
}

MoveExpansion hole(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "hole needs a closed polysurface", e;
    const int a = s.axisNamed(m.str("axis"), s.shortAxis);
    // The diameter: a share of the smaller side across the axis.
    const int u = (a + 1) % 3, v = (a + 2) % 3;
    const double across = std::min(s.side[u], s.side[v]);
    const double d = std::max(m.num("size", 0.35), 0.01) * across;
    const int count = std::max(1, int(m.num("count", 1)));
    const int along = s.side[u] >= s.side[v] ? u : v;
    const double margin = 0.1 * s.side[a] + d;
    // Each hole goes through the middle of the body at its station, and is no wider than most of the room the body has
    // around it there: the box's middle line runs beside a bent body (an S-bent bar: the hole came out a notch in its
    // side, or missed), and a hole sized by the box cuts a body thinner than its box in two.
    const double kMostOfWidth = 0.72;
    double least = d, most = 0;
    int moved = 0, narrowed = 0;
    std::vector<ON_3dPoint> centres;
    for (int i = 0; i < count; ++i) {
        ON_3dPoint cpt = s.box.Center();
        if (count > 1) cpt[along] = s.box.m_min[along] + s.side[along] * (double(i) + 0.5) / double(count);
        else if (m.get("at")) cpt[along] = s.box.m_min[along] + s.side[along] * m.num("at");
        centres.push_back(cpt);
    }
    const auto spots = holeSpots(*s.brep, a, along, centres, 0.5 * d / kMostOfWidth * 1.001);
    for (int i = 0; i < count; ++i) {
        ON_3dPoint cpt = spots[size_t(i)].centre;
        double di = d;
        moved += spots[size_t(i)].moved;
        if (const double room = spots[size_t(i)].room; room > 0 && di > kMostOfWidth * 2 * room) di = kMostOfWidth * 2 * room, ++narrowed;
        least = std::min(least, di), most = std::max(most, di);
        cpt[a] = s.box.m_min[a] - margin;
        e.calls.push_back(runStep(std::string("Cylinder Axis=") + (a == 0 ? "X" : a == 1 ? "Y" : "Z") + " " + pt(cpt) + " " + num(0.5 * di) + " " +
                                  num(s.side[a] + 2 * margin)));
    }
    if (moved) e.notes.push_back(std::to_string(moved) + (moved == 1 ? " hole" : " holes") + " moved off the box's middle line onto the middle of the body there");
    if (narrowed)
        e.notes.push_back(std::to_string(narrowed) + (narrowed == 1 ? " hole" : " holes") + " made narrower than D" + num(d) + ": at most " + num(kMostOfWidth) +
                          " of the body's own width there, seen along the hole");
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("BooleanDifference"));
    std::vector<Json> cutters;
    for (int i = 0; i < count; ++i) cutters.push_back(Json::string("$" + std::to_string(i + 1)));
    e.calls.push_back(selectStep(cutters));
    e.calls.push_back(keyStep("Enter"));
    e.summary = std::to_string(count) + " hole" + (count > 1 ? "s" : "") + " D" + num(least) + (most > least * 1.001 ? " to D" + num(most) : std::string()) +
                " through along " + axisName(a);
    return e;
}

MoveExpansion groove(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "groove needs a closed polysurface", e;
    // The lines cross the main direction: planes square to `axis` (the long side by default).
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    const int count = std::max(1, int(m.num("count", 1)));
    const std::vector<double> stations = stationsOf(m, *c.style, count);  // several: spread evenly (61B: span, divide)
    const double w = std::max(m.num("width", dn::style::number(*c.style, "seams", "width", 0.03)), 1e-4) * s.minDim();
    const double dp = std::max(m.num("depth", dn::style::number(*c.style, "seams", "depth", 0.03)), 1e-4) * s.minDim();
    const std::string finish = m.str("finish", "none");
    std::string fin = finish == "fillet" ? "Fillet" : finish == "chamfer" ? "Chamfer" : finish == "blend" ? "Blend" : "None";
    const double lip = finish == "none" ? 0 : 0.3 * w;
    // Each line: a contour of the solid at one plane (Contour with a spacing longer than the shape gives that one), then
    // Groove along it.
    const double big = 10 * std::max(s.maxDim(), 1.0);
    int call = 0;
    // Card FORMUSE: on a base, the split lines follow its named loops: first the soft ones (a gentle turn, or a line
    // the base keeps for a split line), then its rings that are not crisp turns (a groove in a tight pair would cut the
    // turn away); the rest, if the language asks for more, across the main direction as before. follow=no: as before.
    std::vector<const BaseLoop*> follow;
    // Card 77S: a loop an earlier step cut a groove along is not cut again (a second groove in the floor of the first did
    // not close up, and is no new line to see): the lines that would follow it go round the body beside it, parallel to it.
    std::vector<const BaseLoop*> taken;
    if (c.onBase && c.loops && lower(m.str("follow")) != "no") {
        auto cutAlready = [&](const BaseLoop& l) {
            bool closed = false;
            const std::vector<ON_3dPoint> path = loopPath(l, nullptr, closed);
            const size_t stepBy = std::max<size_t>(1, path.size() / 24);
            int off = 0, all = 0;
            for (size_t k = 0; k < path.size(); k += stepBy) {
                ON_3dPoint q;
                ++all;
                if (closestPointOn(*s.brep, path[k], q) && q.DistanceTo(path[k]) > std::max(0.25 * w, 0.01 * s.minDim())) ++off;
            }
            return 2 * off > all;
        };
        for (const bool soft : {true, false})
            for (const BaseLoop& l : *c.loops) {
                if (l.rim || l.soft != soft || (!soft && (!l.ring || l.tight > 0))) continue;
                if (int(follow.size()) >= count) break;
                (cutAlready(l) ? taken : follow).push_back(&l);
            }
    }
    // Card FORMFIX: every line's path first (the contours of the body as this step finds it), then the grooves: a line
    // across the body cut after one along a loop no longer takes its path from the grooved body (a contour that dropped
    // into the first groove and out again, whose cutter twisted there and did not close up); Groove bridges the first
    // groove's gap along the path.
    std::vector<int> pathCalls;
    auto contourAt = [&](const ON_3dPoint& p, const ON_3dPoint& q) {
        e.calls.push_back(selectStep({target()}));
        ++call;
        e.calls.push_back(runStep("Contour " + pt(p) + " " + pt(q) + " " + num(big)));
        ++call;
        pathCalls.push_back(call);
    };
    std::string along;
    // Card 77S: a line across one that follows a loop, cut as deep, only touches its floor where they cross (a saddle: the
    // streamline's three lines ran out of time there): a little shallower, the floors stay apart.
    const double crossDepth = 0.9 * dp;
    std::vector<double> depths;
    bool crosses = false;
    for (const BaseLoop* l : follow) {
        bool closed = false;
        std::vector<ON_3dPoint> path = loopPath(*l, s.brep, closed);
        if (path.size() < 3) continue;
        // A loop lying near one plane (a ring at a station, a belt running round): the split line is the body cut by that
        // plane (a planar ring groove: clean and quick on a body of many patches); one that wanders off it is swept
        // along its own path.
        ON_3dPoint centre;
        ON_3dVector normal;
        double dev = 1e300;
        if (bestFitPlane(path, centre, normal) && normal.Unitize()) {
            crosses = crosses || std::fabs(normal[a]) < 0.9;
            dev = 0;
            for (const ON_3dPoint& q : path) dev = std::max(dev, std::fabs((q - centre) * normal));
        }
        if (closed && dev <= 0.15 * s.minDim()) {
            contourAt(centre, centre + normal);
            along += (along.empty() ? "" : ", ") + l->name + (dev > 1e-3 * s.minDim() ? " (in its plane, within " + num(dev) + ")" : "");
            continue;
        }
        // At most about 48 points, evenly by index (the loop's points are already spread by the base's density).
        std::vector<ON_3dPoint> pts;
        const size_t stepBy = std::max<size_t>(1, (path.size() + 47) / 48);
        for (size_t k = 0; k < path.size(); k += stepBy) pts.push_back(path[k]);
        std::string line = std::string("InterpCrv") + (closed ? " Closed=Yes" : "");
        for (const ON_3dPoint& q : pts) line += " " + pt(q);
        e.calls.push_back(runStep(line + " Enter"));
        ++call;
        pathCalls.push_back(call);
        along += (along.empty() ? "" : ", ") + l->name;
    }
    int planar = count - int(follow.size());
    if (!taken.empty() && planar > 0) {
        // The heights along the taken loop's own direction where a ring has room: one closed line there (no handle or
        // hole in the way), the body much the same a groove's width either side (no other groove or step), and the groove
        // no deeper than 0.4 of the way in. The lines share them evenly.
        bool closed = false;
        ON_3dPoint centre;
        ON_3dVector n;
        std::vector<double> clear;
        double lo = 1e300, hi = -1e300;
        if (bestFitPlane(loopPath(*taken.front(), nullptr, closed), centre, n) && n.Unitize()) {
            for (int i = 0; i < 8; ++i) {
                const double t = (s.box.Corner(i & 1, (i >> 1) & 1, i >> 2) - centre) * n;
                lo = std::min(lo, t), hi = std::max(hi, t);
            }
            auto ringAt = [&](double t) {  // its length; 0: not one closed line
                const ON_Plane pl(centre + t * n, n);
                const PlaneCut cut = cutWithPlane({s.brep}, pl, 0.001);
                if (cut.curves.size() != 1 || !cut.curves.front() || !cut.curves.front()->IsClosed()) return 0.0;
                return arcLength(*cut.curves.front(), cut.curves.front()->Domain().Min(), cut.curves.front()->Domain().Max());
            };
            const int levels = 24;
            for (int i = 1; i + 1 < levels; ++i) {
                const double t = lo + (hi - lo) * (i + 0.5) / levels, len = ringAt(t);
                if (!(len > 0) || 0.4 * len / (2 * ON_PI) < dp) continue;
                bool even = true;
                for (double side : {-1.0, 1.0}) even = even && std::fabs(ringAt(t + side * w) - len) < 0.12 * len;
                if (even) clear.push_back(t);
            }
        }
        std::vector<double> at;
        const size_t rings = std::min(clear.size(), size_t(planar));
        for (size_t k = 0; k < rings; ++k) {
            const double t = clear[size_t((double(k) + 0.5) / double(rings) * double(clear.size()))];
            if (at.empty() || t - at.back() > 2.5 * w) at.push_back(t);
        }
        if (at.empty() && follow.empty())
            return e.skip = "the base's loop " + taken.front()->name + " was grooved by an earlier step, and nowhere beside it is there room for a groove " +
                            num(w) + " wide and " + num(dp) + " deep round the body",
                   e;
        for (double t : at) {
            const ON_3dPoint p = centre + t * n;
            contourAt(p, p + n);
        }
        along += (along.empty() ? "" : ", ") + taken.front()->name + " (grooved by an earlier step: " + std::to_string(at.size()) + " round the body parallel to it)";
        planar = 0;
    }
    depths.assign(pathCalls.size(), dp);
    crosses = crosses && planar > 0;
    for (int i = 0; i < planar; ++i) {
        const double t = stations[size_t(i)];
        ON_3dPoint p = s.box.Center();
        p[a] = s.box.m_min[a] + std::clamp(t, 0.02, 0.98) * s.side[a];
        ON_3dPoint q = p;
        q[a] += 1;
        contourAt(p, q);
        depths.push_back(crosses ? crossDepth : dp);
    }
    size_t line = 0;
    for (int pc : pathCalls) {
        e.calls.push_back(selectStep({target(), Json::string("$" + std::to_string(pc) + "*")}));
        ++call;
        e.calls.push_back(runStep("Groove Width=" + num(w) + " Depth=" + num(depths[line++]) + " Edge=" + fin + " EdgeSize=" + num(lip) + " FloorRadius=0"));
        ++call;
    }
    const int made = int(pathCalls.size());
    e.summary = std::to_string(made) + " split line" + (made != 1 ? "s" : "") + " " + num(w) + " wide, " + num(dp) + " deep, " +
                (along.empty() ? std::string("across ") + axisName(a)
                               : std::string("along the base's loop") + (follow.size() > 1 ? "s " : " ") + along + (planar > 0 ? std::string(" and across ") + axisName(a) : std::string()) +
                                     (crosses ? " (those " + num(crossDepth) + " deep, off the floor of the line they cross)" : std::string()));
    return e;
}

MoveExpansion recess(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep) return e.gap = "recess needs a polysurface", e;
    const auto [face, area] = largestFlatFace(*s.brep, c.tol);
    // A flat face too small to read as the shape's face (a thick curve's end cap) is no place for a panel either.
    const double boxFace = s.side[s.longAxis] * s.side[s.midAxis];
    if (face < 0 || area < 0.15 * boxFace) {
        const std::string why = face < 0 ? "recess needs a flat face; this shape has none (a panel on a curved face is not made yet)"
                                         : "recess needs a flat face; the largest here (face " + std::to_string(face) + ", " + num(area) +
                                               ") is under 15 % of the shape's broad side (a panel on a curved face is not made yet)";
        if (m.get("optional") && m.get("optional")->b) return e.skip = why, e;
        return e.gap = why, e;
    }
    // The face's smaller side, from its box.
    std::unique_ptr<ON_Brep> faceOnly(s.brep->DuplicateFace(face, false));
    ON_BoundingBox fb = faceOnly ? tightBoxIn({faceOnly.get()}, ON_Plane::World_xy) : s.brep->m_F[face].BoundingBox();
    double sides[3] = {fb.Diagonal().x, fb.Diagonal().y, fb.Diagonal().z};
    std::sort(sides, sides + 3);
    const double small = sides[1];
    double depth = std::max(m.num("depth", 0.05), 1e-4) * s.minDim();
    const double margin = std::clamp(m.num("margin", 0.15), 0.0, 0.45) * small;
    // Card 77N: no deeper than a share of the wall or body behind the face (a container's side is thinner than the language's
    // share of the whole shape).
    {
        const ON_BrepFace& f = s.brep->m_F[face];
        ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        if (f.m_bRev) n = -n;
        ON_Plane pl(fb.Center(), n);
        ON_BoundingBox in;
        if (faceOnly && n.Unitize()) in = tightBoxIn({faceOnly.get()}, pl);
        std::vector<std::pair<ON_3dPoint, ON_3dPoint>> rays;
        for (int i = 1; i <= 6 && in.IsValid(); ++i)
            for (int j = 1; j <= 6; ++j) {
                const ON_3dPoint p = pl.PointAt(in.m_min.x + (in.m_max.x - in.m_min.x) * i / 7.0, in.m_min.y + (in.m_max.y - in.m_min.y) * j / 7.0, in.Center().z);
                rays.push_back({p + 1e-3 * s.maxDim() * n, p - 1e-3 * s.maxDim() * n});
            }
        if (const double behind = materialBehind(*s.brep, rays); behind > 0 && depth > kMostOfWall * behind) {
            e.notes.push_back("cut " + num(kMostOfWall * behind) + " deep, not " + num(depth) + ": the material behind the face is " + num(behind) + " thick");
            depth = kMostOfWall * behind;
        }
    }
    const std::string finish = m.str("finish", "none");
    const std::string fin = finish == "fillet" ? "Fillet" : finish == "chamfer" ? "Chamfer" : finish == "blend" ? "Blend" : "None";
    const double lip = finish == "none" ? 0 : std::min(0.4 * depth, 0.2 * margin);
    e.calls.push_back(runStep("SelNone"));
    e.calls.push_back(runStep("Recess Depth=" + num(depth) + " Margin=" + num(margin) + " Draft=0 Edge=" + fin + " EdgeSize=" + num(lip) + " FloorRadius=0"));
    Json part = Json::object();
    part.set("id", target());
    part.set("face", Json::number(face));
    Json give = Json::object();
    give.set("part", part);
    e.calls.push_back({"send_input", give});
    e.summary = "recess " + num(depth) + " deep, margin " + num(margin) + " on face " + std::to_string(face) + " (the largest flat one)";
    return e;
}

MoveExpansion proportion(const MoveContext& c)
{
    MoveExpansion e;
    const MoveShape& s = c.shape;
    const Json* ratios = dn::style::layerOf(*c.style, "massing") ? dn::style::layerOf(*c.style, "massing")->get("proportion") : nullptr;
    double r[3] = {0, 0, 0};
    if (ratios && ratios->isArray() && ratios->items.size() == 3) r[0] = ratios->items[0].n, r[1] = ratios->items[1].n, r[2] = ratios->items[2].n;
    else if (const double q = ratioNamed(dn::style::text(*c.style, "massing", "ratio")); q > 1) r[0] = q * q, r[1] = q, r[2] = 1;  // 61B: r^2 : r : 1
    else return e.skip = "massing.proportion gives no three ratios (nor massing.ratio a proportion)", e;
    std::sort(r, r + 3, [](double x, double y) { return x > y; });
    const double strength = std::clamp(c.move->num("strength", dn::style::number(*c.style, "massing", "strength", 1.0)), 0.0, 1.0);
    if (!(r[0] > 0) || !(s.maxDim() > 0)) return e.skip = "the shape has no size", e;
    double f[3] = {1, 1, 1};
    const int order[3] = {s.longAxis, s.midAxis, s.shortAxis};
    for (int k = 1; k < 3; ++k) {
        const double want = s.maxDim() * r[k] / r[0], have = std::max(s.side[order[k]], 1e-9);
        f[order[k]] = std::pow(want / have, strength);
    }
    // 61B: a round section stays round. Two sides within 2 % of each other (a cylinder's diameter both ways, a disc)
    // or massing.symmetry radial: those two sides are scaled alike (their factors' geometric mean).
    {
        const bool radial = dn::style::text(*c.style, "massing", "symmetry") == "radial";
        for (int x = 0; x < 3; ++x)
            for (int y = x + 1; y < 3; ++y) {
                const double sx = s.side[x], sy = s.side[y];
                const bool equal = std::fabs(sx - sy) <= 0.02 * std::max(sx, sy);
                const bool radialPair = radial && y < 2;  // radial: round about z
                // Merge of 61B and 61C: a language that asks for these two sides clearly unlike (its targets more
                // than 15 % apart, e.g. Moore's 2.4 : 1.2 reclining body from a cylinder) gets them, unless radial.
                const double tx = sx * f[x], ty = sy * f[y];
                const bool asksUnlike = std::fabs(tx - ty) > 0.10 * std::max(tx, ty);
                if (!(radialPair || (equal && !asksUnlike))) continue;
                const double g = std::sqrt(f[x] * f[y]);
                if (std::fabs(f[x] - f[y]) > 1e-9) e.notes.push_back(std::string("kept round across ") + axisName(x) + axisName(y) + ": both scaled x" + num(g));
                f[x] = f[y] = g;
            }
    }
    if (std::fabs(f[0] - 1) < 1e-3 && std::fabs(f[1] - 1) < 1e-3 && std::fabs(f[2] - 1) < 1e-3) return e.skip = "the shape already has these proportions", e;
    // About the middle of its footing: the shape stays standing where it stood (scaled about its own middle, one resting on
    // the ground sank into it, or lifted off it, by half the change in its height).
    ON_3dPoint about = s.box.Center();
    about.z = s.box.m_min.z;
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("ScaleNU " + pt(about) + " " + num(f[0]) + "," + num(f[1]) + "," + num(f[2])));
    e.summary = "proportion toward " + num(r[0]) + " : " + num(r[1]) + " : " + num(r[2]) + " (scaled x" + num(f[0]) + " y" + num(f[1]) + " z" + num(f[2]) + ")";
    return e;
}

// Twist, Taper and Bend along the main axis through the box's middle.
MoveExpansion deform(const MoveContext& c, const std::string& op)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.geometry) return e.gap = op + " needs a shape", e;
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    ON_3dPoint p0 = s.box.Center(), p1 = s.box.Center();
    p0[a] = s.box.m_min[a], p1[a] = s.box.m_max[a];
    e.calls.push_back(selectStep({target()}));
    if (op == "twist") {
        const double ang = m.num("angle", 30);
        e.calls.push_back(runStep("Twist " + pt(p0) + " " + pt(p1) + " " + num(ang)));
        e.summary = "twist " + num(ang) + " degrees along " + axisName(a);
    } else if (op == "taper") {
        const int u = (a + 1) % 3, v = (a + 2) % 3;
        const double r0 = 0.5 * std::max(s.side[u], s.side[v]), sc = std::max(m.num("scale", 0.6), 0.05);
        e.calls.push_back(runStep("Taper " + pt(p0) + " " + pt(p1) + " " + num(r0) + " " + num(r0 * sc)));
        e.summary = "taper to " + num(sc) + " along " + axisName(a);
    } else {
        // Bend: the spine along the axis at the box's middle, through a point off the far end toward the short side
        // (an arc turning about `angle`).
        const double ang = std::clamp(m.num("angle", 30), -170.0, 170.0) * ON_PI / 180;
        const int off = a == s.shortAxis ? s.midAxis : s.shortAxis;
        const double L = s.side[a];
        ON_3dPoint q = p1;
        const double R = std::fabs(ang) > 1e-6 ? L / std::fabs(ang) : 1e9;
        q[a] = s.box.m_min[a] + R * std::sin(std::fabs(ang));
        q[off] += (ang > 0 ? 1 : -1) * R * (1 - std::cos(ang));
        e.calls.push_back(runStep("Bend " + pt(p0) + " " + pt(p1) + " " + pt(q)));
        e.summary = "bend about " + num(m.num("angle", 30)) + " degrees along " + axisName(a) + " toward " + axisName(off);
    }
    return e;
}

MoveExpansion cut(const MoveContext& c, bool bevel)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "a cut needs a closed polysurface", e;
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    const double ang = m.num("angle", bevel ? 45 : 20) * ON_PI / 180;
    // A plain cut slices an end off, sloped by `angle`; a bevel cut takes a long top edge off at `angle`.
    ON_3dPoint o = s.box.Center();
    ON_3dVector n;
    if (bevel) {
        const int u = a == s.shortAxis ? s.midAxis : s.shortAxis;  // the cut faces up the short side
        const int w = 3 - a - u;
        const double take = std::clamp(m.num("size", 0.3), 0.02, 0.9);
        o[u] = s.box.m_max[u] - take * s.side[u];
        o[w] = s.box.m_max[w];
        n = std::cos(ang) * s.axis(u) + std::sin(ang) * s.axis(w);
    } else {
        const double at = std::clamp(m.num("at", 0.85), 0.05, 0.95);
        o[a] = s.box.m_min[a] + at * s.side[a];
        const int u = a == s.shortAxis ? s.midAxis : s.shortAxis;
        n = std::cos(ang) * s.axis(a) + std::sin(ang) * s.axis(u);
    }
    n.Unitize();
    Json intent = Json::object();
    intent.set("op", Json::string("cut_plane"));
    intent.set("id", target());
    Json plane = Json::object();
    Json jo = Json::array(), jn = Json::array();
    for (int k = 0; k < 3; ++k) jo.push(Json::number(o[k])), jn.push(Json::number(n[k]));
    plane.set("origin", jo);
    plane.set("normal", jn);
    intent.set("plane", plane);
    intent.set("keep", Json::string(m.str("keep", "big") == "small" ? "above" : "below"));
    e.calls.push_back(intentStep(intent));
    e.summary = bevel ? "bevel cut at " + num(m.num("angle", 45)) + " degrees along " + axisName(a) : "end cut sloped " + num(m.num("angle", 20)) + " degrees across " + axisName(a);
    return e;
}

MoveExpansion shell(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "shell needs a closed polysurface", e;
    const double t = std::max(m.num("size", 0.08), 0.005) * s.minDim();
    Json intent = Json::object();
    intent.set("op", Json::string("shell"));
    intent.set("id", target());
    intent.set("thickness", Json::number(t));
    Json open = Json::array();
    if (lower(m.str("on", "largest")) != "none") {
        const int face = largestFlatFace(*s.brep, c.tol).first;
        if (face >= 0) open.push(Json::number(face));
    }
    intent.set("open_faces", open);
    e.calls.push_back(intentStep(intent));
    e.summary = "shell, walls " + num(t) + (open.items.empty() ? " (closed)" : ", open at face " + num(open.items[0].n));
    return e;
}

std::mutex g_movesMutex;
std::vector<MoveKind>& kinds()
{
    static std::vector<MoveKind> k = [] {
        std::vector<MoveKind> v;
        auto add = [&](const char* op, const char* what, const char* zh, MoveTranslator t) { v.push_back({op, what, zh, true, {}, std::move(t)}); };
        auto later = [&](const char* op, const char* what, const char* zh, const char* missing) { v.push_back({op, what, zh, false, missing, {}}); };
        add("proportion", "Scales the shape toward massing.proportion (longest : middle : shortest), by massing.strength (ScaleNU).", "按体量比例缩放（ScaleNU）",
            proportion);
        add("fillet", "Rounds the sharp edges `on` names (all, long, short, vertical, horizontal, top, bottom, outline, rim, remaining) with tier's radius "
                      "(edges.first x edges.ratio^(tier-1)) or size, a share of the smallest dimension (the fillet intent: FilletEdge).",
            "倒圆角（按级）", [](const MoveContext& c) { return roundEdges(c, false); });
        v.back().retrySmaller = true;
        add("chamfer", "Chamfers the sharp edges `on` names, the same way (the chamfer intent: ChamferEdge).", "倒斜角",
            [](const MoveContext& c) { return roundEdges(c, true); });
        v.back().retrySmaller = true;
        add("hole", "Holes straight through along `axis` (short by default), size a share of the smaller side across it, count along the longer one "
                    "(Cylinder, BooleanDifference).",
            "挖洞贯通", hole);
        add("groove", "Split lines: count lines square to `axis` (long by default) from `at` to 1 - at, width and depth shares of the smallest "
                      "dimension, lips finished (Contour, Groove).",
            "分缝线", groove);
        add("recess", "Presses a panel into the largest flat face, depth a share of the smallest dimension, margin a share of the face's smaller "
                      "side (Recess).",
            "凹进面板", recess);
        add("cut", "Slices an end off at `at` along `axis`, sloped by `angle`; keeps the big piece (the cut_plane intent).", "切削", [](const MoveContext& c) {
            return cut(c, false);
        });
        v.back().keepsOnePiece = true;
        add("bevel_cut", "Takes a long top edge off with a plane at `angle`, size the share of the side taken (the cut_plane intent).", "斜切",
            [](const MoveContext& c) { return cut(c, true); });
        v.back().keepsOnePiece = true;
        add("twist", "Twists the shape about its main axis by `angle` (Twist).", "扭转", [](const MoveContext& c) { return deform(c, "twist"); });
        add("taper", "Narrows the far end to `scale` of the near end along the main axis (Taper).", "收分", [](const MoveContext& c) { return deform(c, "taper"); });
        add("bend", "Bends the shape along its main axis by about `angle` (Bend).", "弯", [](const MoveContext& c) { return deform(c, "bend"); });
        add("shell", "Hollows the shape to walls `size` thick, open at the largest flat face (on=none: closed) (the shell intent).", "抽壳", shell);
        later("slice_stack", "Cuts the shape into count slices and stacks them turned or shifted (a contour stack).", "切片堆叠",
              "a move that turns contour slices into stacked plates (Contour gives the curves; extruding and turning each slice is not one command yet)");
        later("stack", "Stacks copies of the body, each turned or shifted.", "堆叠", "a stacking move for any body (59A's stack works on building masses only)");
        later("fold_plate", "Bends a plate along a fold line, standing it up (a developable band).", "弯板", "a fold of a solid plate along a line (59 batch's plates are surfaces made from masses)");
        later("emboss", "Presses a curve pattern into a face.", "压印", "a pattern pressed into a face along curves (Groove cuts one line; a pattern of them is not a move yet)");
        later("bridge", "Joins two parts with a bridging piece.", "桥接", "a bridge between two solids' faces (34C's bridge works on SubD faces)");
        later("grow", "Grows a part out of a face along a path.", "长出", "growing out of a polysurface's face (34C's grow works on SubD faces)");
        later("soften", "Makes the whole a soft continuous skin (SubD, or an SDF smooth union after batch 54).", "软化成一体",
              "a polysurface turned to a soft SubD skin that later moves can still work on (ToSubD makes one, but the moves here need a polysurface; batch 54's SDF)");
        later("boss", "Raises a boss on a face.", "凸台", "choosing where a boss goes on any shape (the boss intent needs a face and a place)");
        later("rib", "Stands ribs on a face.", "肋", "ribs on any shape (Rib needs a curve on a face)");
        addHardMoves(v);  // card 61B: boss, rib, emboss, the curved recess (FormMovesHard.cpp)
        addSculptMoves(v);  // card 61C
        return v;
    }();
    return k;
}

int stepIndexOf(const Json& ops, const std::string& key)
{
    char* end = nullptr;
    const long n = std::strtol(key.c_str(), &end, 10);
    if (end && *end == 0 && !key.empty()) return n >= 1 && n <= long(ops.items.size()) ? int(n - 1) : -1;
    for (size_t i = 0; i < ops.items.size(); ++i)
        if (ops.items[i].str("name") == key || (ops.items[i].str("name").empty() && ops.items[i].str("op") == key)) return int(i);
    return -1;
}

// ---- running one operation in a scratch document

struct Scratch {
    Document doc;
    CommandRunner run{doc};
    CommandFilePlayer player{run};
    std::vector<std::string> said;
    Scratch()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    std::string lastSaid() const
    {
        for (size_t i = said.size(); i-- > 0;)
            if (said[i].rfind("Command: ", 0) != 0 && !said[i].empty()) return said[i];
        return {};
    }
};

Json resolveTarget(const Json& v, ObjectId target)
{
    if (v.isString() && v.s == "$target") return Json::number(double(target));
    if (v.isArray()) {
        Json out = Json::array();
        for (const Json& x : v.items) out.push(resolveTarget(x, target));
        return out;
    }
    if (v.isObject()) {
        Json out = Json::object();
        for (const auto& [k, x] : v.fields) out.set(k, resolveTarget(x, target));
        return out;
    }
    return v;
}

// "$N*": every new object of call N (a contour's several curves), spread into the list it stands in.
Json spreadAll(const Json& v, const std::vector<std::vector<long long>>& made)
{
    if (v.isArray()) {
        Json out = Json::array();
        for (const Json& x : v.items) {
            if (x.isString() && x.s.size() > 2 && x.s[0] == '$' && x.s.back() == '*') {
                const int call = std::atoi(x.s.c_str() + 1);
                if (call >= 1 && call <= int(made.size()))
                    for (long long oid : made[size_t(call - 1)]) out.push(Json::number(double(oid)));
                continue;
            }
            out.push(spreadAll(x, made));
        }
        return out;
    }
    if (v.isObject()) {
        Json out = Json::object();
        for (const auto& [k, x] : v.fields) out.set(k, spreadAll(x, made));
        return out;
    }
    return v;
}

std::vector<ObjectId> idsNow(const Document& doc)
{
    std::vector<ObjectId> out;
    for (const auto& o : doc.objects()) out.push_back(o.id);
    return out;
}

// Runs one call; false with why when it fails.
bool runCall(Scratch& S, const IntentStep& step, ObjectId target, std::vector<std::vector<long long>>& made, std::vector<std::string>& calls, std::string& why);

bool runCalls(Scratch& S, const std::vector<IntentStep>& steps, ObjectId target, std::vector<std::string>& calls, std::string& why)
{
    std::vector<std::vector<long long>> made;
    for (const IntentStep& s : steps)
        if (!runCall(S, s, target, made, calls, why)) return false;
    return true;
}

bool runCall(Scratch& S, const IntentStep& step, ObjectId target, std::vector<std::vector<long long>>& made, std::vector<std::string>& calls, std::string& why)
{
    Document& doc = S.doc;
    const Json withTarget = spreadAll(resolveTarget(step.args, target), made);
    const Json a = planResolveReferences(withTarget, made, &why);
    if (!why.empty()) return false;
    const std::vector<ObjectId> before = idsNow(doc);
    if (step.tool == "intent") {
        // A core intent, stage by stage (its own calls counted on their own).
        std::vector<std::vector<long long>> inner;
        Json carry;
        for (int stage = 0;; ++stage) {
            const IntentExpansion ie = expandIntent(doc, a, ON_Plane::World_xy, stage, inner, carry);
            if (!ie.why.empty()) return why = ie.why, false;
            for (const IntentStep& s : ie.steps)
                if (!runCall(S, s, target, inner, calls, why)) return false;
            if (!ie.more) break;
            carry = ie.carry;
        }
    } else {
        calls.push_back(step.tool + " " + (step.tool == "run_command" ? a.str("command") : json::write(a)));
        if (step.tool == "run_command") {
            S.said.clear();
            S.player.play(commandFileLines(a.str("command")), "form");
            if (S.player.stoppedAt() > 0) return why = S.player.stopReason().empty() ? S.lastSaid() : S.player.stopReason(), false;
        } else if (step.tool == "select") {
            std::vector<ObjectId> ids;
            if (const Json* l = a.get("ids"))
                for (const auto& v : l->items) ids.push_back(ObjectId(v.n));
            doc.clearSelection();
            doc.setSelection(ids);
        } else if (step.tool == "select_parts") {
            std::vector<int> idx;
            const bool faces = a.get("faces") != nullptr;
            if (const Json* l = a.get(faces ? "faces" : "edges"))
                for (const auto& v : l->items) idx.push_back(int(v.n));
            const std::string w = selectParts(doc, ObjectId(a.num("id")), idx, faces, a.str("mode", "set"));
            if (!w.empty()) return why = w, false;
        } else if (step.tool == "send_input" && a.get("key")) {
            const std::string k = a.str("key");
            if (k == "Escape") S.run.input(Input::escape());
            else S.run.input(Input::enter());
        } else if (step.tool == "send_input" && a.get("part")) {
            const Json& p = *a.get("part");
            auto in = partInput(doc, S.run.prompt(), ObjectId(p.num("id")), int(p.num("face", -1)), int(p.num("edge", -1)), why);
            if (!in) return false;
            S.run.input(*in);
        } else if (step.tool == "send_input" && a.get("text")) {
            S.run.typed(a.str("text"));
        } else {
            return why = "the executor cannot make the call " + step.tool, false;
        }
    }
    std::vector<long long> fresh;
    for (const auto& o : doc.objects())
        if (std::find(before.begin(), before.end(), o.id) == before.end()) fresh.push_back((long long)o.id);
    made.push_back(fresh);
    return true;
}

bool isSolidLike(const ON_Geometry* g)
{
    if (const ON_Brep* b = ON_Brep::Cast(g)) return b->m_F.Count() > 0;
    return ON_Extrusion::Cast(g) || ON_SubD::Cast(g) || ON_Mesh::Cast(g);
}

double sizeOf(const ON_Geometry& g)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g); b && b->IsSolid()) return brepVolume(*b).value;
    const ON_BoundingBox bb = g.BoundingBox();
    return bb.IsValid() ? bb.Diagonal().x * bb.Diagonal().y * bb.Diagonal().z * 1e-3 : 0;
}

// Card 61C: the target (when still there) and every new solid or surface of the scratch document, as one polysurface
// of several pieces (curves and points left out; a mesh or SubD piece is not joined in).
std::shared_ptr<const ON_Geometry> keptTogether(const Document& doc, ObjectId target)
{
    auto out = std::make_shared<ON_Brep>();
    for (const auto& o : doc.objects()) {
        if (o.hidden || !o.geometry) continue;
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get()); b && b->m_F.Count() > 0) out->Append(*b);
        else if (const ON_Extrusion* x = ON_Extrusion::Cast(o.geometry.get())) {
            std::unique_ptr<ON_Brep> xb(x->BrepForm());
            if (xb) out->Append(*xb);
        } else if (const ON_Surface* srf = ON_Surface::Cast(o.geometry.get())) {
            std::unique_ptr<ON_Brep> sb(srf->BrepForm());
            if (sb) out->Append(*sb);
        }
    }
    (void)target;
    if (out->m_F.Count() == 0) return nullptr;
    return out;
}

// The geometry put into a scratch document: an extrusion as its polysurface.
std::shared_ptr<const ON_Geometry> asWorking(const ON_Geometry& g)
{
    if (const ON_Extrusion* x = ON_Extrusion::Cast(&g)) {
        std::shared_ptr<ON_Brep> b(x->BrepForm());
        if (b) return b;
    }
    return std::shared_ptr<const ON_Geometry>(g.Duplicate());
}

}  // namespace

int MoveShape::axisNamed(const std::string& name, int fallback) const
{
    const std::string n = lower(name);
    if (n == "long") return longAxis;
    if (n == "mid") return midAxis;
    if (n == "short") return shortAxis;
    if (n == "x") return 0;
    if (n == "y") return 1;
    if (n == "z") return 2;
    return fallback;
}

void registerMove(MoveKind kind)
{
    std::lock_guard<std::mutex> lk(g_movesMutex);
    for (MoveKind& k : kinds())
        if (k.op == kind.op) {
            k = std::move(kind);
            return;
        }
    kinds().push_back(std::move(kind));
}

const MoveKind* moveKind(const std::string& op)
{
    std::lock_guard<std::mutex> lk(g_movesMutex);
    for (const MoveKind& k : kinds())
        if (k.op == op) return &k;
    return nullptr;
}

std::vector<const MoveKind*> moveKinds()
{
    std::lock_guard<std::mutex> lk(g_movesMutex);
    std::vector<const MoveKind*> out;
    for (const MoveKind& k : kinds()) out.push_back(&k);
    return out;
}

std::string movesText()
{
    std::string s = "Operations a form language's sequence.ops may use (each runs existing commands; sizes are shares of the shape's smallest dimension):\n";
    for (const MoveKind* k : moveKinds()) {
        if (k->arch) continue;  // card 65B: an architectural style's move (describe_style kind=arch name=moves)
        if (k->op.rfind("jewelry:", 0) == 0) continue;  // card 66C: a jewelry move (describe_style kind=jewelry name=moves)
        s += "- " + k->op + " (" + k->whatZh + "): " + k->what;
        if (!k->made) s += " NOT MADE YET: always a gap (missing: " + k->missing + ").";
        s += "\n";
    }
    s += "Every op takes name, optional (a gap in an optional step is a note) and note.";
    return s;
}

int MovesRun::done() const
{
    int n = 0;
    for (const StepOutcome& s : steps) n += s.status == "done";
    return n;
}

std::string MovesRun::report(bool withCalls) const
{
    std::string s;
    if (!error.empty()) return "error: " + error;
    for (const std::string& n : notes) s += "note: " + n + "\n";
    for (const StepOutcome& st : steps) {
        s += std::to_string(st.index) + ". " + st.op + (st.name.empty() ? "" : " (" + st.name + ")") + ": " + st.status;
        if (!st.summary.empty()) s += " - " + st.summary;
        if (!st.why.empty()) s += (st.status == "done" ? " - " : ": ") + st.why;
        s += "\n";
        for (const std::string& n : st.notes) s += "   note: " + n + "\n";
        if (st.seconds >= 2) s += "   time: " + num(std::round(st.seconds * 10) / 10) + " s\n";  // card 58E
        if (withCalls)
            for (const std::string& c : st.calls) s += "   " + c + "\n";
    }
    if (!gaps.items.empty()) {
        s += "_gaps (" + std::to_string(gaps.items.size()) + "):\n";
        for (const Json& g : gaps.items) s += "  step " + num(g.num("step")) + " " + g.str("op") + ": " + g.str("missing") + "\n";
    }
    return s;
}

bool opsOf(const Json& style, const Json& params, Json& ops, std::string& why)
{
    const Json* seq = dn::style::layerOf(style, "sequence");
    const Json* list = seq ? seq->get("ops") : style.get("ops");
    ops = Json::array();
    if (list && !list->isArray()) return why = "sequence.ops: a list of operations [{\"op\": \"fillet\", ...}, ...]", false;
    if (list) ops = *list;
    if (params.isObject())
        for (const auto& [k, v] : params.fields) {
            if (!k.empty() && k[0] == '_') continue;
            const int i = stepIndexOf(ops, k);
            if (i < 0) {
                why = "params: no step \"" + k + "\" (steps: ";
                for (size_t j = 0; j < ops.items.size(); ++j)
                    why += std::to_string(j + 1) + " " + ops.items[j].str("op") + (ops.items[j].str("name").empty() ? "" : " \"" + ops.items[j].str("name") + "\"") +
                           (j + 1 < ops.items.size() ? ", " : "");
                why += ")";
                return false;
            }
            if (!v.isObject()) return why = "params." + k + ": a group of fields {\"size\": 0.2, ...}", false;
            for (const auto& [f, x] : v.fields) ops.items[size_t(i)].set(f, x);
        }
    else if (!params.isNull() && !(params.isObject()))
        return why = "params: a group {\"<step number or name>\": {...}}", false;
    return true;
}

MovesRun runMoves(const ON_Geometry& shape, const Json& ops, const Json& style, const RunOptions& options)
{
    MovesRun r;
    if (!ops.isArray()) return r.error = "the operations are not a list", r;
    std::shared_ptr<const ON_Geometry> cur = asWorking(shape);
    if (!cur) return r.error = "no shape", r;
    // Card FORMUSE: a real base. A SubD is made NURBS first (the moves cut and round polysurfaces); its named loops
    // and its big form are kept.
    const ON_SubD* subd = ON_SubD::Cast(&shape);
    r.onBase = options.base > 0 || (options.base < 0 && (subd || !options.loops.empty()));
    // Card FORMUSE: fillet / chamfer tiers on a SectionCage base made on the SubD: each tier's radius given to the crisp
    // structure lines its `on` names (top: the highest lengthwise line, bottom: the lowest, vertical / outline: the
    // rings, all: the rest) as a tight pair, the cage made again, then made NURBS.
    std::map<int, StepOutcome> onSubd;
    std::unique_ptr<ON_SubD> retightened;
    if (subd && r.onBase && !options.cageSpec.empty()) {
        CageSpec spec;
        std::string why;
        if (parseCageWords(options.cageSpec, spec, why)) {
            const ON_BoundingBox bb = shape.BoundingBox();
            double sides[3] = {bb.Diagonal().x, bb.Diagonal().y, bb.Diagonal().z};
            std::sort(sides, sides + 3);
            const double minDim = std::max(sides[0], 1e-9);
            auto height = [&](const std::string& name) {
                for (const BaseLoop& l : options.loops)
                    if (lower(l.name) == lower(name)) {
                        double z = 0;
                        int n = 0;
                        for (const auto& c : l.chains)
                            for (const ON_3dPoint& p : c) z += p.z, ++n;
                        return n ? z / n : 0.0;
                    }
                return 0.0;
            };
            // A line lying flat (a ring round a standing body, a shoulder along a lying one) is a top or a foot edge; one
            // that rises is a plan corner (`vertical`).
            auto flat = [&](const std::string& name) {
                for (const BaseLoop& l : options.loops)
                    if (lower(l.name) == lower(name)) {
                        ON_BoundingBox b;
                        for (const auto& c : l.chains)
                            for (const ON_3dPoint& p : c) b.Set(p, b.IsValid());
                        if (!b.IsValid()) return true;
                        const ON_3dVector d = b.Diagonal();
                        return d.z < 0.35 * std::max(d.x, d.y);
                    }
                return true;
            };
            std::set<size_t> used;
            bool changed = false;
            for (size_t i = 0; i < ops.items.size(); ++i) {
                const Json& m = ops.items[i];
                const std::string op = m.str("op");
                if (op != "fillet" && op != "chamfer") continue;
                const std::string on = lower(m.str("on", "all"));
                std::vector<size_t> crisp;
                for (size_t k = 0; k < spec.creases.size(); ++k)
                    if (!spec.creases[k].soft && !used.count(k)) crisp.push_back(k);
                std::vector<size_t> pick;
                auto better = [&](size_t a, long best, bool highest) {
                    if (best < 0) return true;
                    const double ha = height(spec.creases[a].name), hb = height(spec.creases[size_t(best)].name);
                    return highest ? ha > hb : ha < hb;
                };
                auto lengthwise = [&](bool highest) {
                    long best = -1;
                    for (size_t k : crisp)
                        if (flat(spec.creases[k].name) && better(k, best, highest)) best = long(k);
                    if (best >= 0) pick.push_back(size_t(best));
                };
                if (on == "top" || on == "rim") lengthwise(true);
                else if (on == "bottom" || on == "foot") lengthwise(false);
                else if (on == "vertical" || on == "short" || on == "outline" || on == "plan") {
                    for (size_t k : crisp)
                        if (!flat(spec.creases[k].name)) pick.push_back(k);
                } else {
                    pick = crisp;
                }
                if (pick.empty()) continue;
                const int tier = int(m.num("tier", 0));
                double R = (m.get("size") ? m.num("size") : tierSize(style, tier > 0 ? tier : 1)) * minDim;
                // A tight pair holds a turn of about its radius; the tier's share of the smallest side is for a solid's
                // edge and on a whole body can be wider than the turn's own surroundings: at most 0.18 of the smallest
                // side, and at most 4 times the base's own radius there.
                double cap = 0.18 * minDim;
                for (size_t k : pick)
                    if (spec.creases[k].tight > 0) cap = std::min(cap, 4 * spec.creases[k].tight);
                const bool capped = R > cap;
                if (capped) R = cap;
                StepOutcome out;
                out.index = int(i) + 1;
                out.op = op;
                out.name = m.str("name");
                out.status = "done";
                std::string names;
                for (size_t k : pick) {
                    CageCrease& c = spec.creases[k];
                    const double was = c.tight;
                    c.tight = R;
                    c.tightSide = 0;
                    used.insert(k);
                    changed = true;
                    names += (names.empty() ? "" : ", ") + c.name;
                    out.calls.push_back("run_command SectionCage Id=<the base> Crease=<its creases, with " + c.name + "@" + (c.station ? "s" : "p") + std::to_string(c.index) +
                                        ":tight=" + num(R) + ">" + (was > 0 ? "  (was tight=" + num(was) + ")" : "  (was a hard crease)"));
                }
                out.summary = std::string(op == "chamfer" ? "chamfer" : "fillet") + " tier " + std::to_string(tier > 0 ? tier : 1) + " R" + num(R) + " on the base's " +
                              names + " as a tight pair on the SubD (made before the base was made NURBS)";
                if (op == "chamfer") out.notes.push_back("a SubD turn is round: the chamfer tier is a tight round of its size on the base");
                if (capped) out.notes.push_back("the tier's size was more than the base's turn there takes: made R" + num(R));
                onSubd[int(i)] = out;
            }
            if (changed) {
                CageResult cr = sectionCage(spec);
                if (cr.subd) retightened = std::move(cr.subd);
                else onSubd.clear(), r.notes.push_back("the tiers could not be made on the SubD (" + cr.why + "): they work on the NURBS form instead");
            }
        }
    }
    if (subd && r.onBase) {  // base=0: as before (the moves get the SubD as it is)
        std::string why;
        SubDToBrepStats st;
        cur = baseAsNurbs(retightened ? *retightened : *subd, options.tol, why, options.mergeBase, &st);
        if (!cur) return r.error = "the SubD base could not be made NURBS for the moves (" + why + ")", r;
        r.result = cur;
        const ON_Brep* b = ON_Brep::Cast(cur.get());
        // Card FORMFIX: merged (ToNURBS Merge=Yes): the patches that are one smooth piece one surface, so the kernel works
        // on far fewer faces.
        r.notes.push_back("the SubD base was made NURBS first (" +
                          (options.mergeBase ? "ToNURBS Merge=Yes: " + std::to_string(st.patches) + " patches merged into " + std::to_string(b ? b->m_F.Count() : 0) + " surfaces"
                                             : "ToNURBS, " + std::to_string(b ? b->m_F.Count() : 0) + " patches") +
                          "): the moves cut and round polysurfaces; the SubD base itself is kept as it is (its turns stay "
                          "where its structure lines put them; a fillet tier on the SubD itself is a tight pair: SectionCage Id=N Crease=NAME@pJ:tight=R)");
    }
    if (r.onBase && !options.loops.empty()) {
        std::string names;
        for (const BaseLoop& l : options.loops) names += (names.empty() ? "" : ", ") + l.name;
        r.notes.push_back("on a base with named loops (" + names + "): grooves follow them, and the big form is the base's (proportion and body steps skipped)");
    }
    r.result = cur;
    std::shared_ptr<const Carried> carried = options.carried;  // card 65B
    r.carried = carried;
    const int n = int(ops.items.size());
    const int last = options.upTo < 0 ? n : std::min(n, options.upTo);
    const auto runStart = InterruptScope::Clock::now();
    for (int i = 0; i < last; ++i) {
        if (options.cancel && options.cancel->load()) {
            r.cancelled = true;
            break;
        }
        if (options.progress) options.progress(i + 1, last, ops.items[size_t(i)].str("op"));
        if (auto it = onSubd.find(i); it != onSubd.end()) {  // card FORMUSE: made on the SubD base already
            StepOutcome out = it->second;
            out.geometry = cur;
            r.steps.push_back(out);
            continue;
        }
        const Json& m = ops.items[size_t(i)];
        // Card 58E: the step's time, put on its outcome however the step ends (where the time goes on a slow run).
        struct StepClock {
            MovesRun& r;
            int index;
            InterruptScope::Clock::time_point start = InterruptScope::Clock::now();
            ~StepClock()
            {
                if (!r.steps.empty() && r.steps.back().index == index)
                    r.steps.back().seconds = std::chrono::duration<double>(InterruptScope::Clock::now() - start).count();
            }
        } stepClock{r, i + 1};
        StepOutcome out;
        out.index = i + 1;
        out.op = m.str("op");
        out.name = m.str("name");
        out.optional = m.get("optional") && m.get("optional")->isBool() && m.get("optional")->b;
        out.geometry = cur;
        auto gap = [&](const std::string& missing) {
            out.status = "gap";
            out.why = missing;
            Json g = Json::object();
            g.set("step", Json::number(i + 1));
            g.set("op", Json::string(out.op));
            g.set("missing", Json::string(missing));
            if (out.optional) g.set("optional", Json::boolean(true));
            r.gaps.push(g);
        };
        const MoveKind* k = moveKind(out.op);
        if (!k) {
            gap("no move \"" + out.op + "\" (describe_style kind=form name=moves lists them)");
            r.steps.push_back(out);
            continue;
        }
        if (!k->made || !k->translate) {
            gap(k->missing.empty() ? "not made yet" : k->missing);
            r.steps.push_back(out);
            continue;
        }
        // Card FORMUSE: on a base, the big form is the base's (made for likeness first); a step that remakes it is
        // skipped, saying so (on_base: true in the step runs it anyway).
        // So is one that bends the whole of it (its structure lines would move with it), and one that makes a body of its
        // own in place of the shape (a sculpture's way: bands, plates, a lattice ...), which is no treatment of a base.
        static const std::set<std::string> bends{"bend", "twist", "taper", "crumple", "stand"};
        static const std::set<std::string> ownBody{"band", "plates", "lattice", "net", "slice_stack", "stack", "strings", "voxelize"};
        if (r.onBase && (out.op == "proportion" || out.op == "body" || bends.count(out.op) || ownBody.count(out.op)) &&
            !(m.get("on_base") && m.get("on_base")->isBool() && m.get("on_base")->b)) {
            out.status = "skipped";
            out.why = out.op == "proportion" ? "on a base the proportions are the base's (likeness first: the base sets the big form, the language only how it is treated)"
                      : out.op == "body"     ? "on a base the body is the base itself (remaking it as a lofted body would lose its form and its structure lines)"
                      : bends.count(out.op)  ? "on a base the big form is the base's: a " + (out.op == "stand" ? std::string("turning upright") : out.op) + " of the whole would move its structure lines and lose its likeness (on_base: true runs it)"
                                             : "this step makes a body of its own in place of the shape (a sculpture's way), not a treatment of a base's skin (on_base: true runs it)";
            r.steps.push_back(out);
            continue;
        }
        // Each try: the shape as it is now in a scratch document of its own, the operation translated against it and its
        // calls run under a time limit. A fillet or chamfer the kernel cannot make is tried again smaller (said so).
        Json move = m;
        std::shared_ptr<const ON_Geometry> after;
        std::string why, lastSaid;
        MoveExpansion e;
        bool gapped = false, skipped = false;
        // The step's time: its own limit, within what is left of the run's (the tries share it).
        using Clock = InterruptScope::Clock;
        Clock::time_point deadline = Clock::time_point::max();
        if (options.stepSeconds > 0) deadline = Clock::now() + std::chrono::milliseconds(long(options.stepSeconds * 1000));
        if (options.totalSeconds > 0) deadline = std::min(deadline, runStart + std::chrono::milliseconds(long(options.totalSeconds * 1000)));
        bool pocket = false;  // card 77N: a panel cut as a layer that did not come out, tried as a pocket in the flat of the top
        for (int attempt = 0; attempt < (k->retrySmaller ? 3 : pocket ? 2 : 1); ++attempt) {
            if (Clock::now() >= deadline) {
                if (attempt == 0) why = "not run: the run's time (" + num(options.totalSeconds) + " s) was used up by the steps before it";
                break;
            }
            if (attempt > 0 && pocket) {
                move.set("pocket", Json::boolean(true));
                out.notes.push_back("cut as a layer it did not come out (" + why + "): made as a straight pocket in the flat of the top");
                out.calls.clear();
            } else if (attempt > 0) {
                const double before = move.num("size", e.sizeUsed);
                move.set("size", Json::number(before * 0.6));
                out.notes.push_back("the kernel could not make it (" + why + "): tried again at 0.6 of the size");
                out.calls.clear();
            }
            why.clear();
            after.reset();
            Scratch S;
            S.doc.setUnits(options.units);
            S.doc.setAbsoluteTolerance(options.tol);
            const ObjectId id = S.doc.add(*cur);
            if (!id) {
                why = "the shape is not valid";
                break;
            }
            S.doc.clearUndo();
            const ON_Geometry* added = S.doc.find(id) ? S.doc.find(id)->geometry.get() : nullptr;  // 61B: to see whether it changed
            MoveContext c;
            c.style = &style;
            c.move = &move;
            c.index = i;
            c.shape = shapeOf(S.doc, id);
            c.tol = options.tol;
            c.carried = carried;
            c.onBase = r.onBase;
            c.loops = options.loops.empty() ? nullptr : &options.loops;
            {
                InterruptScope limit(deadline, options.cancel);  // card 61C: a move made in core runs under the step's time too
                e = k->translate(c);
                // Card 77L: a step whose planning itself ran out of time (its measures are then unfinished) is given up,
                // not called skipped or run on.
                if (limit.reason() != InterruptReason::None && !e.built && e.gap.empty()) {
                    out.summary = e.summary;
                    why = "gave up: out of time (" + num(options.stepSeconds) + " s a step, " + num(options.totalSeconds) + " s a run; measuring this shape was too slow)";
                    break;
                }
            }
            out.summary = e.summary;
            for (const std::string& n : e.notes) out.notes.push_back(n);
            if (!e.gap.empty()) {
                gapped = true;
                break;
            }
            if (!e.skip.empty() || (e.calls.empty() && !e.built && !e.carriedAfter)) {
                skipped = true;
                break;
            }
            bool ok = false;
            if (!e.built && e.calls.empty() && e.carriedAfter) {
                // Card 65B: done on the carried state alone (a style move on the building, or on the rules the building
                // is made with): the shape stays as it was.
                out.calls.push_back("core " + out.op + ": " + e.summary + " (made in core, on the building)");
                ok = true;
            } else if (e.built) {
                // Card 61C: made in core (no command makes it yet): said so in the calls.
                out.calls.push_back("core " + out.op + ": " + e.summary + " (made in core: no single command makes this yet)");
                ok = true;
            } else {
                InterruptScope limit(deadline, options.cancel);
                ok = runCalls(S, e.calls, id, out.calls, why);
                // Card 58E: a command still waiting after the calls (a fillet the kernel could not make asks for its
                // edges again) is cancelled, never left waiting; the step fails with what the command said.
                if (S.run.active()) {
                    const std::string prompt = S.run.promptLine();
                    std::string said;
                    for (size_t k = S.said.size(); k-- > 0 && said.empty();)
                        if (S.said[k].rfind("Command: ", 0) != 0 && S.said[k].rfind("ReadCommandFile", 0) != 0 && S.said[k] != prompt && !S.said[k].empty()) said = S.said[k];
                    S.run.input(Input::escape());
                    if (ok || why.empty())
                        why = "the command did not finish" + (said.empty() ? std::string() : ": " + said) + " (it asked again, \"" + prompt +
                              "\"; cancelled, nothing left waiting)";
                    ok = false;
                }
                if (limit.reason() != InterruptReason::None) why = "gave up: out of time (" + num(options.stepSeconds) + " s a step, " + num(options.totalSeconds) + " s a run; the kernel was too slow on this shape)";
            }
            lastSaid = S.lastSaid();
            // The shape after it: the target when it is still there and changed, else the biggest new solid.
            if (why.empty() && !e.built && e.calls.empty() && e.carriedAfter) {
                after = cur;  // card 65B: the shape as it was; the state changed
            } else if (why.empty() && e.built) {
                after = e.built;
            } else if (why.empty() && k->manyPieces) {
                // Card 61C: several pieces by design: the target (when still there) and every new solid or surface.
                after = keptTogether(S.doc, id);
                if (!after) why = "the step left no shape";
            } else if (why.empty()) {
                if (const Object* o = S.doc.find(id); o && !o->hidden && o->geometry.get() == added) {
                    // 61B: the shape is as it was (a command that refused, saying why, still ends): not done.
                    std::string said;
                    for (size_t k = S.said.size(); k-- > 0 && said.empty();)
                        if (S.said[k].rfind("Command: ", 0) != 0 && S.said[k].rfind("ReadCommandFile", 0) != 0 &&
                            !(S.said[k].size() > 11 && S.said[k].compare(S.said[k].size() - 11, 11, ": cancelled") == 0))
                            said = S.said[k];
                    if (!said.empty()) why = "the shape did not change: " + said;
                    else after = cur;
                } else if (o && !o->hidden) after = o->geometry;
                else {
                    double best = -1;
                    int pieces = 0;
                    for (const auto& o : S.doc.objects()) {
                        if (o.id == id || o.hidden || !isSolidLike(o.geometry.get())) continue;
                        ++pieces;
                        const double v = sizeOf(*o.geometry);
                        if (v > best) best = v, after = o.geometry;
                    }
                    // Only a cut keeps one piece of several by design; anything else that falls apart is not taken
                    // (a hole through a thin curved body cuts it in two): said, never one piece kept quietly.
                    if (pieces > 1 && !k->keepsOnePiece) {
                        why = "it cut the shape into " + std::to_string(pieces) + " pieces (the shape is too thin there for it)";
                        after.reset();
                    }
                }
                if (!after && why.empty()) why = "the step left no shape";
                if (after && !k->keepsOnePiece && !k->manyPieces && pieceCount(*after) > pieceCount(*cur)) {
                    why = "it cut the shape into " + std::to_string(pieceCount(*after)) + " pieces (the shape is too thin there for it)";
                    after.reset();
                }
            }
            if (why.empty() || why.rfind("gave up", 0) == 0 || Clock::now() >= deadline) break;
            if (out.op == "recess" && !k->retrySmaller && attempt == 0) pocket = e.summary.find("on the top (cut as a layer") != std::string::npos;
        }
        if (gapped) {
            gap(e.gap);
            r.steps.push_back(out);
            continue;
        }
        if (skipped) {
            out.status = "skipped";
            out.why = e.skip.empty() ? "nothing to do" : e.skip;
            r.steps.push_back(out);
            continue;
        }
        if (!why.empty()) {
            out.status = "failed";
            out.why = why;
            Json g = Json::object();
            g.set("step", Json::number(i + 1));
            g.set("op", Json::string(out.op));
            g.set("missing", Json::string("failed: " + why));
            r.gaps.push(g);
            r.steps.push_back(out);
            continue;
        }
        if (after.get() == cur.get() && !e.carriedAfter) {
            out.status = "skipped";
            out.why = "the commands changed nothing (" + (lastSaid.empty() ? std::string("no message") : lastSaid) + ")";
            r.steps.push_back(out);
            continue;
        }
        out.status = "done";
        out.geometry = after;
        cur = after;
        r.result = cur;
        if (e.carriedAfter) carried = e.carriedAfter, r.carried = carried;  // card 65B
        r.steps.push_back(out);
    }
    if (options.cancel && options.cancel->load()) r.cancelled = true;
    // A run that leaves the shape no longer a valid polysurface says so (check checks=["valid"] reads the same), on the
    // first step whose result is not valid: the steps are kept and "done", but "done" alone hid it (two holes through a
    // bent, filleted bar: an edge 0.01 off its face, five steps of five "done"). The result is looked at once, after the
    // run; only a result that is not valid has the steps' results looked at one by one for where it began.
    if (const ON_Brep* rb = ON_Brep::Cast(r.result.get()); rb && !r.cancelled && !checkGeometry(*rb, options.tol).valid) {
        for (StepOutcome& st : r.steps) {
            const ON_Brep* sb = st.status == "done" ? ON_Brep::Cast(st.geometry.get()) : nullptr;
            if (!sb) continue;
            const CheckResult cr = checkGeometry(*sb, options.tol);
            if (cr.valid) continue;
            st.notes.push_back("after this step the shape is " + cr.summary + " The step is kept; check checks=[\"valid\"] says the same.");
            break;
        }
    }
    return r;
}

// ---- into a document

namespace {

std::string recordText(const ApplyOptions& o, const ON_UUID& source)
{
    Json j = Json::object();
    j.set("style", Json::string(o.styleText));
    if (!o.mixText.empty()) j.set("mix", Json::string(o.mixText));
    if (o.run.params.isObject() && !o.run.params.fields.empty()) j.set("params", o.run.params);
    if (o.run.upTo >= 0) j.set("steps", Json::number(o.run.upTo));
    char buf[64];
    ON_UuidToString(source, buf);
    j.set("source", Json::string(buf));
    return json::write(j);
}

}  // namespace

bool runRecordOf(const Document& doc, ObjectId id, RunRecord& out)
{
    const Object* o = doc.find(id);
    if (!o) return false;
    for (const auto& [k, v] : o->userStrings) {
        if (k != kRunRecordKey) continue;
        const auto j = json::parse(v);
        if (!j || !j->isObject()) return false;
        out.style = j->str("style");
        out.mix = j->str("mix");
        if (const Json* p = j->get("params"); p && p->isObject()) out.params = *p;
        out.steps = int(j->num("steps", -1));
        out.source = ON_UuidFromString(j->str("source").c_str());
        return true;
    }
    return false;
}

ApplyResult applyToDocument(Document& doc, ObjectId source, const Json& style, const ApplyOptions& options)
{
    ApplyResult a;
    const Object* src = doc.find(source);
    if (!src || !src->geometry) return a.why = "no object " + std::to_string(source), a;
    // A result of an earlier run: made again from its recorded source, replacing it.
    ObjectId replacing = 0;
    RunRecord rec;
    std::shared_ptr<const ON_Geometry> shape = src->geometry;
    ON_UUID sourceUuid = src->uuid;
    if (runRecordOf(doc, source, rec)) {
        const Object* orig = doc.findUuid(rec.source);
        if (!orig) return a.why = "the shape this result was made from is gone (its record names " + std::string("a source no longer in the model") + ")", a;
        replacing = source;
        shape = orig->geometry;
        sourceUuid = orig->uuid;
    }
    std::string why;
    Json ops;
    if (!opsOf(style, options.run.params, ops, why)) return a.why = why, a;
    // Card FORMUSE: a base's named loops, read off the object it is made on.
    RunOptions runOpts = options.run;
    if (const Object* b = doc.findUuid(sourceUuid)) {
        if (runOpts.loops.empty()) runOpts.loops = baseLoopsOf(doc, b->id);
        if (runOpts.cageSpec.empty())
            for (const auto& [k, v] : b->userStrings)
                if (k == "SectionCage") runOpts.cageSpec = v;
    }
    a.run = options.precomputed ? *options.precomputed : runMoves(*shape, ops, style, runOpts);
    if (!a.run.error.empty()) return a.why = a.run.error, a;
    if (a.run.cancelled) return a.why = "cancelled", a;
    const std::string label = "FormStyle " + style.str("id", "own");
    const int total = int(a.run.steps.size());
    // The first undo step: the result added (or the old result set back to the source), the source hidden.
    const bool open = doc.recording();
    if (!open) doc.beginUndo(options.undoPrefix + label + ": the result");
    ObjectId res = replacing;
    const std::shared_ptr<const ON_Geometry>& first = shape;
    if (!res) {
        res = doc.add(*asWorking(*first), src->layer);
        if (!res) {
            if (!open) doc.cancelUndo();
            return a.why = "the shape could not be added", a;
        }
        if (!options.keepSource) doc.setState(source, true, false);
    } else {
        doc.replace(res, *asWorking(*first));
    }
    doc.setObjectName(res, dn::style::text(style, "about", "name", style.str("id", "form")));
    if (const std::string col = dn::style::text(style, "surface", "colour"); dn::style::isColour(col))
        doc.setObjectColor(res, ON_Color(std::stoi(col.substr(1, 2), nullptr, 16), std::stoi(col.substr(3, 2), nullptr, 16), std::stoi(col.substr(5, 2), nullptr, 16)));
    {
        std::vector<std::pair<std::string, std::string>> us;
        if (const Object* o = doc.find(res))
            for (const auto& kv : o->userStrings)
                if (kv.first != kRunRecordKey) us.push_back(kv);
        us.push_back({kRunRecordKey, recordText(options, sourceUuid)});
        doc.setObjectUserStrings(res, us);
    }
    int stepsMade = 1;
    // One undo step an operation that changed the shape.
    for (const StepOutcome& st : a.run.steps) {
        if (st.status != "done" || !st.geometry) continue;
        doc.endUndo();
        doc.beginUndo(options.undoPrefix + "FormStyle " + std::to_string(st.index) + "/" + std::to_string(total) + ": " + st.op + (st.summary.empty() ? "" : " - " + st.summary));
        doc.replace(res, *st.geometry);
        ++stepsMade;
    }
    // Card FORMUSE: on a base, what it kept: likeness (each view against the base) and its named loops (recorded on the
    // result, by name: kept or moved).
    if (a.run.onBase && a.run.result) {
        for (const std::string& n : a.run.notes) a.baseText += "base: " + n + "\n";
        a.likeness = likenessToBase(*shape, *a.run.result);
        if (a.likeness.lowest >= 0) {
            a.baseText += "likeness to the base:";
            for (const auto& [v, iou] : a.likeness.views) a.baseText += " " + v + " " + std::to_string(int(std::lround(100 * iou))) + " %";
            a.baseText += "\n";
            if (a.likeness.lowest < 1 - kLikenessDropAllowed)
                a.baseText += "WARNING: likeness to the base dropped to " + std::to_string(int(std::lround(100 * a.likeness.lowest))) + " % in the " + a.likeness.view +
                              " view, more than the " + std::to_string(int(std::lround(100 * kLikenessDropAllowed))) +
                              " % a language may move it: the language changed the big form (turn its deforming steps down with params, or choose one that keeps it)\n";
        }
        if (!runOpts.loops.empty()) {
            const ON_BoundingBox bb = shape->BoundingBox();
            const double within = 0.01 * std::max(bb.Diagonal().Length(), 1e-6);
            std::string rec, kept, moved;
            for (const BaseLoop& l : runOpts.loops) {
                const bool on = loopKept(*a.run.result, l, within) >= 0.8;
                rec += (rec.empty() ? "" : ",") + l.name + (on ? ":kept" : ":moved");
                (on ? kept : moved) += (((on ? kept : moved).empty()) ? "" : ", ") + l.name;
            }
            std::vector<std::pair<std::string, std::string>> us;
            if (const Object* o = doc.find(res))
                for (const auto& kv : o->userStrings)
                    if (kv.first != "form.loops") us.push_back(kv);
            us.push_back({"form.loops", rec});
            doc.setObjectUserStrings(res, us);
            a.baseText += "the base's named loops: " + (kept.empty() ? std::string("none") : kept) + " kept on the result" +
                          (moved.empty() ? std::string() : "; moved off it by the language: " + moved) + "\n";
        }
    }
    if (!open) doc.endUndo();
    a.result = res;
    a.undoSteps = stepsMade;
    doc.setSelection({res});
    return a;
}

std::shared_ptr<const ON_Geometry> shapeToRun(const Document& doc, ObjectId source, std::string& why)
{
    const Object* src = doc.find(source);
    if (!src || !src->geometry) return why = "no object " + std::to_string(source), nullptr;
    RunRecord rec;
    if (!runRecordOf(doc, source, rec)) return src->geometry;
    const Object* orig = doc.findUuid(rec.source);
    if (!orig) return why = "the shape this result was made from is gone", nullptr;
    return orig->geometry;
}

}  // namespace dn::form

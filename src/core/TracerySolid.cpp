// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/TracerySolid.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/Boolean.h"
#include "core/Deform.h"
#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/ExtrudeSrf.h"
#include "core/History.h"
#include "core/Measure.h"
#include "core/Sdf.h"
#include "core/SdfNurbs.h"
#include "core/SurfaceTools.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMouldings.h"
#include "core/TraceryOutline.h"
#include "core/TraceryPattern.h"
#include "core/VoxelField.h"
#include "core/nodes/Json.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 2 * kPi;

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}
std::string fixed(double v, int digits)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", digits, v);
    return buf;
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
void setStrings(Document& doc, ObjectId id, const std::vector<std::pair<std::string, std::string>>& add)
{
    const Object* o = doc.find(id);
    if (!o) return;
    auto s = o->userStrings;
    for (const auto& [k, v] : add) {
        bool found = false;
        for (auto& [k2, v2] : s)
            if (k2 == k) v2 = v, found = true;
        if (!found) s.emplace_back(k, v);
    }
    if (s != o->userStrings) doc.setObjectUserStrings(id, s);
}

Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(double k, Vec2 a) { return {k * a.x, k * a.y}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 unit(Vec2 a)
{
    const double l = len(a);
    return l > 0 ? Vec2{a.x / l, a.y / l} : Vec2{1, 0};
}
Vec2 polar(Vec2 c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }

Graph planeGraph(const ON_Plane& pl)
{
    Graph g;
    g.plane = pl;
    return g;
}

ON_3dPoint P3(Vec2 p, double z = 0) { return ON_3dPoint(p.x, p.y, z); }

// From one plane's coordinates to another's (a move and a turn).
ON_Xform planeXform(const ON_Plane& from, const ON_Plane& to)
{
    ON_Xform x;
    x.Rotation(from, to);
    return x;
}

// ---------------------------------------------------------------- curves of a ProductCurve

Vec2 startOf(const ProductCurve& c) { return c.isArc ? polar(c.c, c.r, c.a0) : c.p0; }
Vec2 endOf(const ProductCurve& c) { return c.isArc ? polar(c.c, c.r, c.a0 + c.sweep) : c.p1; }
bool isFull(const ProductCurve& c) { return c.isArc && (c.full || std::fabs(std::fabs(c.sweep) - kTau) < 1e-9); }
double curveLength(const ProductCurve& c) { return c.isArc ? c.r * (isFull(c) ? kTau : std::fabs(c.sweep)) : len(c.p1 - c.p0); }
// The unit direction the curve leaves its start (end: arriving at the end, as it runs).
Vec2 tangentAtStart(const ProductCurve& c)
{
    if (!c.isArc) return unit(c.p1 - c.p0);
    const double s = c.sweep < 0 ? -1 : 1;
    return {-std::sin(c.a0) * s, std::cos(c.a0) * s};
}
Vec2 tangentAtEnd(const ProductCurve& c)
{
    if (!c.isArc) return unit(c.p1 - c.p0);
    const double a = c.a0 + c.sweep, s = c.sweep < 0 ? -1 : 1;
    return {-std::sin(a) * s, std::cos(a) * s};
}
// Twice the signed area a loop edge sweeps about the origin (exact for arcs).
double areaTerm(const ProductCurve& c)
{
    if (!c.isArc) return c.p0.x * c.p1.y - c.p1.x * c.p0.y;
    const double sw = isFull(c) ? (c.sweep < 0 ? -kTau : kTau) : c.sweep;
    const double t0 = c.a0, t1 = c.a0 + sw;
    return c.c.x * c.r * (std::sin(t1) - std::sin(t0)) - c.c.y * c.r * (std::cos(t1) - std::cos(t0)) + c.r * c.r * (t1 - t0);
}
double loopArea(const BarLoop& l)
{
    double a = 0;
    for (const ProductCurve& e : l.edges) a += areaTerm(e);
    return a / 2;
}
double loopLength(const BarLoop& l)
{
    double s = 0;
    for (const ProductCurve& e : l.edges) s += curveLength(e);
    return s;
}

// ---------------------------------------------------------------- section curves

ON_NurbsCurve lineNc(ON_2dPoint a, ON_2dPoint b)
{
    ON_NurbsCurve n;
    ON_LineCurve(ON_3dPoint(a.x, a.y, 0), ON_3dPoint(b.x, b.y, 0)).GetNurbForm(n);
    return n;
}
// A quarter of an ellipse (exact, rational) from `from` to `to` round the corner `corner` (the box's corner the quarter
// bends towards): control points from, corner, to, the middle weighted √2/2.
ON_NurbsCurve quarterNc(ON_2dPoint from, ON_2dPoint corner, ON_2dPoint to)
{
    ON_NurbsCurve n(3, true, 3, 3);
    const double w = std::sqrt(0.5);
    n.SetCV(0, ON_4dPoint(from.x, from.y, 0, 1));
    n.SetCV(1, ON_4dPoint(corner.x * w, corner.y * w, 0, w));
    n.SetCV(2, ON_4dPoint(to.x, to.y, 0, 1));
    n.m_knot[0] = n.m_knot[1] = 0;
    n.m_knot[2] = n.m_knot[3] = 1;
    return n;
}

using Path = std::vector<ON_NurbsCurve>;  // pieces end to end

// The section's outline on one side: from the top of the axis (0, top) to the bar's edge on the plane (hw, 0).
std::optional<Path> sectionPath(const std::string& section0, double hw, double H, std::string* why)
{
    const std::string section = lower(section0);
    using P = ON_2dPoint;
    Path p;
    if (section == "flat") {
        p.push_back(lineNc(P(0, H), P(hw, H)));
        p.push_back(lineNc(P(hw, H), P(hw, 0)));
    } else if (section == "bevel") {
        const double c = 0.45 * std::min(hw, H);
        p.push_back(lineNc(P(0, H), P(hw - c, H)));
        p.push_back(lineNc(P(hw - c, H), P(hw, H - c)));
        p.push_back(lineNc(P(hw, H - c), P(hw, 0)));
    } else if (section == "round") {
        p.push_back(quarterNc(P(0, H), P(hw, H), P(hw, 0)));
    } else if (section == "torus") {
        if (H > hw * 1.02) {
            p.push_back(quarterNc(P(0, H), P(hw, H), P(hw, H - hw)));
            p.push_back(lineNc(P(hw, H - hw), P(hw, 0)));
        } else
            p.push_back(quarterNc(P(0, H), P(hw, H), P(hw, 0)));
    } else if (section == "groove") {
        const double g = 0.35 * hw, c = 0.3 * std::min(hw, H);
        if (!(H > 1.2 * g)) {
            if (why) *why = "a groove needs the height above a third of the half width";
            return std::nullopt;
        }
        // concave: round the corner (g, H - g) below the top's edge
        p.push_back(quarterNc(P(0, H - g), P(g, H - g), P(g, H)));
        p.push_back(lineNc(P(g, H), P(hw - c, H)));
        p.push_back(lineNc(P(hw - c, H), P(hw, H - c)));
        p.push_back(lineNc(P(hw, H - c), P(hw, 0)));
    } else if (section == "ridge") {
        p.push_back(lineNc(P(0, H), P(hw, 0.3 * H)));
        p.push_back(lineNc(P(hw, 0.3 * H), P(hw, 0)));
    } else if (section.rfind("moulding:", 0) == 0 || section.rfind("molding:", 0) == 0 || !canonicalMoulding(section).empty()) {
        // a 48A moulding section turned on its side: its height runs from the bar's edge (y = 0) to the axis (the top), its
        // projection is the bar's height above the plane; its back (x = 0) is the plane, its top the axis
        std::string what = section.substr(section.find(':') == std::string::npos ? 0 : section.find(':') + 1);
        MouldingSpec ms;
        if (std::string c = canonicalMoulding(what); !c.empty()) ms.profile = c;
        else {
            ms.profile = "custom";
            ms.stack = what;
        }
        std::string w;
        auto g = mouldingGraph(ms, "Section", &w);
        if (!g) {
            if (why) *why = "moulding " + what + ": " + w;
            return std::nullopt;
        }
        const Evaluation e = evaluate(*g);
        const ProductResult* pr = e.product("section");
        const auto sz = sectionSize(*g, e);
        if (!pr || pr->curves.empty() || !sz || !(sz->height > 0) || !(sz->projection > 0)) {
            if (why) *why = "moulding " + what + ": its section could not be made";
            return std::nullopt;
        }
        const ProductCurve& loop = pr->curves[0];
        const double Hm = sz->height, Pm = sz->projection, eps = 1e-6 * (Hm + Pm);
        const Vec2 o = ms.at;
        auto onWall = [&](const ProductCurve& c) {
            if (c.isArc) return false;
            return std::fabs(c.p0.x - o.x) < eps && std::fabs(c.p1.x - o.x) < eps;
        };
        auto onTop = [&](const ProductCurve& c) {
            if (c.isArc) return false;
            return std::fabs(c.p0.y - o.y - Hm) < eps && std::fabs(c.p1.y - o.y - Hm) < eps;
        };
        // the loop runs from the wall's foot up the members, then (maybe) along the top back to the wall and down it: the
        // front is all but those closing lines, less any member lying flat on the wall at its foot (it would lie on the
        // plane: the bar then stands on a narrower base)
        std::vector<ProductCurve> chain(loop.parts.begin(), loop.parts.end());
        if (!chain.empty() && onWall(chain.back())) chain.pop_back();
        if (!chain.empty() && onTop(chain.back())) chain.pop_back();
        while (!chain.empty() && onWall(chain.front())) chain.erase(chain.begin());
        if (chain.empty()) {
            if (why) *why = "moulding " + what + ": no front to its section";
            return std::nullopt;
        }
        // to (s, z): s = hw (1 - y/Hm), z = H x / Pm
        ON_Xform xf(ON_Xform::IdentityTransformation);
        xf.m_xform[0][0] = 0, xf.m_xform[0][1] = -hw / Hm, xf.m_xform[0][3] = hw + hw * o.y / Hm;
        xf.m_xform[1][0] = H / Pm, xf.m_xform[1][1] = 0, xf.m_xform[1][3] = -H * o.x / Pm;
        const Graph g0 = planeGraph(ON_xy_plane);
        for (const ProductCurve& c : chain) {
            ON_NurbsCurve nc = toNurbs(g0, c);
            nc.Transform(xf);
            p.push_back(nc);
        }
        // from the axis down to the edge
        auto sOf = [](const ON_NurbsCurve& c, bool end) { return (end ? c.PointAtEnd() : c.PointAtStart()).x; };
        if (sOf(p.front(), false) > sOf(p.back(), true)) {
            std::reverse(p.begin(), p.end());
            for (auto& c : p) c.Reverse();
        }
        for (const auto& c : p) {
            ON_BoundingBox bb = c.BoundingBox();
            if (bb.m_min.y < -1e-9 * H || bb.m_min.x < -1e-9 * hw || bb.m_max.x > hw * (1 + 1e-9)) {
                if (why) *why = "moulding " + what + ": its section steps in behind its back (it must stay between the wall and its front)";
                return std::nullopt;
            }
        }
        // the ends exactly on the axis and on the edge
        ON_3dPoint s0 = p.front().PointAtStart(), s1 = p.back().PointAtEnd();
        if (std::fabs(s0.x) > 1e-6 * hw) p.insert(p.begin(), lineNc(ON_2dPoint(0, s0.y), ON_2dPoint(s0.x, s0.y)));
        if (std::fabs(s1.y) > 1e-9 * H) p.push_back(lineNc(ON_2dPoint(s1.x, s1.y), ON_2dPoint(s1.x, 0)));
        s1 = p.back().PointAtEnd();
        if (!(s1.x > 0.05 * hw)) {
            if (why) *why = "moulding " + what + ": its section stands on nothing";
            return std::nullopt;
        }
    } else {
        if (why) *why = "no section " + section0 + " (flat, bevel, round, torus, groove, ridge, or moulding:<profile>)";
        return std::nullopt;
    }
    return p;
}

std::unique_ptr<ON_Curve> polyOf(Path p)
{
    auto pc = std::make_unique<ON_PolyCurve>();
    for (auto& c : p) {
        auto* nc = new ON_NurbsCurve(c);
        if (pc->Count() > 0) nc->SetStartPoint(pc->PointAtEnd());
        pc->Append(nc);
    }
    if (pc->Count() > 1)
        if (auto* last = ON_NurbsCurve::Cast(pc->SegmentCurve(pc->Count() - 1))) last->SetEndPoint(pc->PointAtStart());
    return pc;
}

}  // namespace

std::unique_ptr<ON_Curve> sweepSectionCurve(const std::string& section, double hw, double H, bool half, std::string* why)
{
    if (!(hw > 0) || !(H > 0)) {
        if (why) *why = "the section needs a width and a height";
        return nullptr;
    }
    auto p = sectionPath(section, hw, H, why);
    if (!p) return nullptr;
    const double top = p->front().PointAtStart().y;
    const double foot = p->back().PointAtEnd().x;  // the bar's edge on the plane (a moulding may stand narrower)
    Path loop = *p;
    if (half) {
        loop.push_back(lineNc(ON_2dPoint(foot, 0), ON_2dPoint(0, 0)));
        loop.push_back(lineNc(ON_2dPoint(0, 0), ON_2dPoint(0, top)));
    } else {
        loop.push_back(lineNc(ON_2dPoint(foot, 0), ON_2dPoint(-foot, 0)));
        ON_Xform mirror(ON_Xform::IdentityTransformation);
        mirror.m_xform[0][0] = -1;
        for (auto it = p->rbegin(); it != p->rend(); ++it) {
            ON_NurbsCurve c = *it;
            c.Transform(mirror);
            c.Reverse();
            loop.push_back(c);
        }
    }
    return polyOf(std::move(loop));
}

// ---------------------------------------------------------------- spec

const std::vector<std::string>& solidMethodNames()
{
    static const std::vector<std::string> v = {"steps", "sweep", "sdf"};
    return v;
}
const std::vector<std::string>& sectionNames()
{
    static const std::vector<std::string> v = {"flat", "bevel", "round", "torus", "groove", "ridge"};
    return v;
}
const std::vector<std::string>& sdfProfileNames()
{
    static const std::vector<std::string> v = {"dome", "round", "ridge"};
    return v;
}
const std::vector<std::string>& sdfOutputNames()
{
    static const std::vector<std::string> v = {"sdf", "mesh", "nurbs"};
    return v;
}
const std::vector<std::string>& sweepPathNames()
{
    static const std::vector<std::string> v = {"outline", "centre"};
    return v;
}

std::vector<std::string> checkSolid(const SolidSpec& s)
{
    std::vector<std::string> p;
    auto in = [](const std::vector<std::string>& v, const std::string& w) { return std::find(v.begin(), v.end(), w) != v.end(); };
    if (!in(solidMethodNames(), s.method)) p.push_back("method: steps, sweep or sdf");
    if (!(s.height >= 0)) p.push_back("height must not be below 0");
    if (s.steps < 0 || s.steps > 8) p.push_back("steps: 0 (the source's layers) to 8");
    if (!(s.stepWidth >= 0)) p.push_back("step width must not be below 0");
    if (!in(sdfProfileNames(), s.profile)) p.push_back("profile: dome, round or ridge");
    if (!in(sdfOutputNames(), s.output)) p.push_back("output: sdf, mesh or nurbs");
    if (!(s.blend >= 0)) p.push_back("blend must not be below 0");
    if (s.resolution != 0 && (s.resolution < 32 || s.resolution > 640)) p.push_back("resolution: 32 to 640 (0: by the bar)");
    if (s.method == "sweep") {
        std::string why;
        if (!sectionPath(s.section, 1, 1, &why) && why.rfind("a groove", 0) != 0) p.push_back(why);
    }
    if (!in(sweepPathNames(), s.path)) p.push_back("path: outline or centre");
    if (!(s.sectionWidth >= 0)) p.push_back("section width must not be below 0");
    return p;
}

json::Value solidJson(const SolidSpec& s)
{
    using json::Value;
    Value o = Value::object();
    o.set("method", Value::string(s.method));
    o.set("height", Value::number(s.height));
    o.set("inward", Value::boolean(s.inward));
    o.set("steps", Value::number(s.steps));
    o.set("stepWidth", Value::number(s.stepWidth));
    o.set("stepOuter", Value::boolean(s.stepOuter));
    o.set("section", Value::string(s.section));
    o.set("path", Value::string(s.path));
    o.set("sectionWidth", Value::number(s.sectionWidth));
    o.set("profile", Value::string(s.profile));
    o.set("blend", Value::number(s.blend));
    o.set("resolution", Value::number(s.resolution));
    o.set("output", Value::string(s.output));
    return o;
}

std::optional<SolidSpec> solidFromJson(const json::Value& v, const SolidSpec& base, std::string* why)
{
    SolidSpec s = base;
    if (!v.isObject()) {
        if (why) *why = "the solid's spec is an object";
        return std::nullopt;
    }
    auto str = [&](const char* k, std::string& out) {
        if (const json::Value* x = v.get(k); x && x->isString()) out = lower(x->s);
    };
    auto numv = [&](const char* k, double& out) {
        if (const json::Value* x = v.get(k); x && x->isNumber()) out = x->n;
    };
    auto intv = [&](const char* k, int& out) {
        if (const json::Value* x = v.get(k); x && x->isNumber()) out = int(std::lround(x->n));
    };
    auto flag = [&](const char* k, bool& out) {
        if (const json::Value* x = v.get(k); x && x->isBool()) out = x->b;
    };
    str("method", s.method);
    numv("height", s.height);
    numv("thickness", s.height);
    flag("inward", s.inward);
    intv("steps", s.steps);
    numv("stepWidth", s.stepWidth);
    flag("stepOuter", s.stepOuter);
    if (const json::Value* x = v.get("section"); x && x->isString()) s.section = x->s;
    str("path", s.path);
    if (s.path == "center" || s.path == "centreline" || s.path == "centerline") s.path = "centre";
    numv("sectionWidth", s.sectionWidth);
    str("profile", s.profile);
    numv("blend", s.blend);
    intv("resolution", s.resolution);
    str("output", s.output);
    if (const auto p = checkSolid(s); !p.empty()) {
        if (why) *why = p.front();
        return std::nullopt;
    }
    return s;
}

double SolidSource::barWidth() const
{
    double w = 0;
    for (double h : halfWidths) w = std::max(w, 2 * h);
    return w;
}

namespace {

// ---------------------------------------------------------------- the steps

struct Ring {
    std::vector<BarLoop> outer, openings;
};

// Ring k: every centre line at its own half width less k·a (a line with nothing left is dropped), the arrangement
// trimmed again.
std::vector<Ring> stepRings(const SolidSource& src, int L, double a, bool stepOuter, std::string& why)
{
    std::vector<Ring> rings;
    if (src.flush) {
        Ring r;
        for (const RegionFace& f : src.faces) {
            r.outer.push_back(f.outer);
            for (const BarLoop& h : f.holes) r.openings.push_back(h);
        }
        rings.push_back(r);
        return rings;
    }
    for (int k = 0; k < L; ++k) {
        std::vector<ProductCurve> sk;
        std::vector<double> hw;
        for (size_t i = 0; i < src.skeleton.size(); ++i) {
            const double h = src.halfWidths[i] - k * a;
            if (h > 0.08 * src.halfWidths[i] && h > 1e-9) sk.push_back(src.skeleton[i]), hw.push_back(h);
        }
        if (sk.empty()) break;
        const BarRegions br = trimBars(sk, hw, 1);
        if (!br.ok()) {
            if (k == 0) {
                why = br.why.empty() ? "the bars could not be trimmed" : br.why;
                return {};
            }
            break;
        }
        Ring r;
        r.outer = (stepOuter || k == 0) ? br.outer : rings.front().outer;
        r.openings = br.openings.empty() ? std::vector<BarLoop>{} : br.openings[0];
        rings.push_back(std::move(r));
    }
    return rings;
}

std::vector<BarLoop> allLoops(const Ring& r)
{
    std::vector<BarLoop> v = r.outer;
    v.insert(v.end(), r.openings.begin(), r.openings.end());
    return v;
}

std::vector<std::unique_ptr<ON_Brep>> planarFaces(const std::vector<RegionFace>& faces, double z, double tol)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const Graph g = planeGraph(ON_Plane(ON_3dPoint(0, 0, z), ON_3dVector::XAxis, ON_3dVector::YAxis));
    for (const RegionFace& f : faces) {
        std::vector<std::unique_ptr<ON_Curve>> keep;
        std::vector<const ON_Curve*> raw;
        keep.push_back(loopCurve(g, f.outer));
        for (const BarLoop& h : f.holes) keep.push_back(loopCurve(g, h));
        for (const auto& c : keep) raw.push_back(c.get());
        PlanarSurfaces ps = planarSurfaces(raw, ON_3dVector::ZAxis, tol);
        for (auto& b : ps.breps) out.push_back(std::move(b));
    }
    return out;
}

bool onCut(const ON_Brep& b, int fi, const std::vector<double>& cuts, double tol)
{
    if (cuts.empty()) return false;
    const ON_BoundingBox bb = b.m_F[fi].BoundingBox();
    for (double c : cuts)
        if (std::fabs(bb.m_min.x - c) < tol && std::fabs(bb.m_max.x - c) < tol) return true;
    return false;
}

bool isHorizontal(const ON_Brep& b, int fi)
{
    ON_Plane pl;
    const ON_Surface* s = b.m_F[fi].SurfaceOf();
    return s && s->IsPlanar(&pl, 1e-7) && std::fabs(pl.zaxis.z) > 0.999;
}

// Faces joined into closed polysurfaces (each group one), normals out.
std::unique_ptr<ON_Brep> joinAll(std::vector<std::unique_ptr<ON_Brep>>& pieces, double tol, int* groups, std::string& why)
{
    std::vector<const ON_Brep*> raw;
    for (const auto& p : pieces)
        if (p) raw.push_back(p.get());
    if (raw.empty()) {
        why = "nothing to join";
        return nullptr;
    }
    if (raw.size() == 1) {
        if (groups) *groups = 1;
        return std::make_unique<ON_Brep>(*raw[0]);
    }
    JoinBrepsResult j = joinBreps(raw, tol);
    auto out = std::make_unique<ON_Brep>();
    int n = 0;
    std::vector<bool> used(raw.size(), false);
    for (size_t i = 0; i < j.breps.size(); ++i) {
        out->Append(*j.breps[i]);
        ++n;
        for (int u : j.used[i]) used[size_t(u)] = true;
    }
    for (size_t i = 0; i < raw.size(); ++i)
        if (!used[i]) out->Append(*raw[i]), ++n;
    if (groups) *groups = n;
    return out;
}

int shells(const ON_Brep& b)
{
    ON_SimpleArray<ON_Brep*> parts;
    const int n = b.GetConnectedComponents(parts, true);
    for (int i = 0; i < parts.Count(); ++i) delete parts[i];
    return std::max(n, b.m_F.Count() ? 1 : 0);
}

std::unique_ptr<ON_Brep> bend(std::vector<std::unique_ptr<ON_Brep>>& faces, const std::function<ON_3dPoint(const ON_3dPoint&)>& morph, double tol,
                              std::string& why)
{
    std::vector<std::unique_ptr<ON_Brep>> bent;
    for (auto& f : faces) {
        if (!f) continue;
        Deformed d = deform(*f, morph, tol);
        auto* b = ON_Brep::Cast(d.geometry.get());
        if (!b) {
            why = "a face could not be bent onto the surface" + (d.why.empty() ? std::string() : ": " + d.why);
            return nullptr;
        }
        d.geometry.release();
        bent.emplace_back(b);
    }
    int groups = 0;
    return joinAll(bent, tol * 10, &groups, why);
}

SolidResult growSteps(const SolidSource& src, const SolidSpec& s, double tol)
{
    SolidResult R;
    double hwMin = 1e300;
    for (double h : src.halfWidths) hwMin = std::min(hwMin, h);
    const double H = s.height > 0 ? s.height : src.barWidth();
    int L = s.steps > 0 ? s.steps : std::max(2, src.layers);
    if (src.flush) L = 1;
    const double a = s.stepWidth > 0 ? s.stepWidth : hwMin / L;
    std::string why;
    const std::vector<Ring> rings = stepRings(src, L, a, s.stepOuter, why);
    if (rings.empty()) {
        R.why = why.empty() ? "no bars to grow" : why;
        return R;
    }
    L = int(rings.size());
    const double side = (src.morph && s.inward) ? -1 : 1;
    std::vector<double> z(size_t(L) + 1);
    for (int k = 0; k <= L; ++k) z[size_t(k)] = side * H * k / L;
    const std::vector<double>& cuts = src.cuts;
    std::function<bool(Vec2)> keep;
    if (cuts.size() >= 2) {
        const double x0 = cuts.front(), x1 = cuts.back();
        keep = [=](Vec2 p) { return p.x > x0 && p.x < x1; };
    }
    std::vector<ProductCurve> cutLines;
    const Box2 sb = boxOf(src.skeleton);
    const double reach = sb.height() + 10 * src.barWidth() + 1;
    for (double c : cuts) {
        ProductCurve l;
        l.isArc = false;
        l.p0 = {c, sb.y0 - reach};
        l.p1 = {c, sb.y1 + reach};
        cutLines.push_back(l);
    }
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    const double ctol = 1e-6 * (1 + src.barWidth());
    for (int k = 0; k < L; ++k) {
        std::string w;
        const std::vector<RegionFace> faces = splitRegion(allLoops(rings[size_t(k)]), cutLines, keep, &w);
        if (faces.empty()) {
            R.why = "ring " + std::to_string(k + 1) + " has no faces" + (w.empty() ? std::string() : ": " + w);
            return R;
        }
        for (auto& f : planarFaces(faces, z[size_t(k)], tol)) {
            std::string w2;
            auto prism = extrudeSurface(*f, ON_3dVector(0, 0, z[size_t(k) + 1] - z[size_t(k)]), true, tol, w2);
            if (!prism) {
                R.why = "a ring could not be extruded: " + w2;
                return R;
            }
            for (int fi = 0; fi < prism->m_F.Count(); ++fi) {
                if (isHorizontal(*prism, fi)) {
                    const double h = prism->m_F[fi].BoundingBox().Center().z;
                    const bool bottom = std::fabs(h - z[size_t(k)]) < std::fabs(h - z[size_t(k) + 1]);
                    if (bottom && k != 0) continue;
                    if (!bottom && k != L - 1) continue;
                } else if (onCut(*prism, fi, cuts, ctol))
                    continue;
                pieces.emplace_back(prism->DuplicateFace(fi, false));
            }
        }
        if (k + 1 < L) {  // the band left on top of ring k
            const Ring& lo = rings[size_t(k)];
            const Ring& hi = rings[size_t(k) + 1];
            std::vector<BarLoop> v = lo.openings;
            v.insert(v.end(), hi.openings.begin(), hi.openings.end());
            if (s.stepOuter) {
                v.insert(v.end(), lo.outer.begin(), lo.outer.end());
                v.insert(v.end(), hi.outer.begin(), hi.outer.end());
            }
            const std::vector<RegionFace> band = splitRegion(v, cutLines, keep, &w);
            for (auto& f : planarFaces(band, z[size_t(k) + 1], tol))
                for (int fi = 0; fi < f->m_F.Count(); ++fi) pieces.emplace_back(f->DuplicateFace(fi, false));
        }
    }
    std::unique_ptr<ON_Brep> b;
    if (src.morph) {
        b = bend(pieces, src.morph, tol, why);
    } else {
        int groups = 0;
        b = joinAll(pieces, tol, &groups, why);
        if (b) b->Transform(planeXform(ON_xy_plane, src.plane));
    }
    if (!b) {
        R.why = why.empty() ? "the rings did not join" : why;
        return R;
    }
    R.closed = b->IsSolid();
    R.pieces = shells(*b);
    R.parts = L;
    R.exact = !src.morph;
    if (R.closed) R.volume = std::fabs(brepVolume(*b).value);
    R.brep = std::move(b);
    std::string said = std::to_string(L) + (L == 1 ? " ring" : " rings") + " of " + num(std::fabs(H) / L) + " rising, set in " + num(a) + " each";
    if (src.flush) said = "cut flush (Cut): one ring " + num(H) + " thick";
    if (src.morph) said += src.mapped == "ring" ? ", bent round the surface a period at a time" : ", bent onto the surface";
    R.summary = "steps: " + said;
    return R;
}

// ---------------------------------------------------------------- the sweep

ON_Xform sectionPlacement(Vec2 at, Vec2 lateral)
{
    // section (s, z) -> the plane's (at + s·lateral, z)
    return planeXform(ON_xy_plane, ON_Plane(P3(at), ON_3dVector(lateral.x, lateral.y, 0), ON_3dVector::ZAxis));
}

// A closed solid: the section (in the xy plane: s, z) revolved round the vertical through `centre`, starting with s
// along `from`, by `angle` (radians, counter-clockwise seen from above when positive).
std::unique_ptr<ON_Brep> revolved(const ON_Curve& section, Vec2 centre, Vec2 from, double radiusAt, double angle, double tol, std::string& why)
{
    std::unique_ptr<ON_Curve> c(section.DuplicateCurve());
    // the section at `radiusAt` out from the axis along `from`
    c->Transform(sectionPlacement(centre + radiusAt * from, from));
    const bool whole = std::fabs(std::fabs(angle) - kTau) < 1e-9;
    ON_Line axis(P3(centre, 0), P3(centre, 1));
    if (angle < 0) axis.Reverse();
    auto side = revolveCurve(*c, axis, std::fabs(angle), tol, why);
    if (!side) return nullptr;
    if (whole) {
        side->SetTrimIsoFlags();
        return side;
    }
    std::vector<std::unique_ptr<ON_Brep>> parts;
    parts.push_back(std::move(side));
    std::unique_ptr<ON_Curve> c1(c->DuplicateCurve());
    c1->Rotate(angle, ON_3dVector::ZAxis, P3(centre));
    for (const ON_Curve* e : {static_cast<const ON_Curve*>(c.get()), static_cast<const ON_Curve*>(c1.get())}) {
        std::vector<const ON_Curve*> raw{e};
        ON_Plane pl;
        e->IsPlanar(&pl, tol);
        PlanarSurfaces ps = planarSurfaces(raw, pl.zaxis, tol);
        if (ps.breps.empty()) {
            why = "an end of a revolved bar could not be capped";
            return nullptr;
        }
        parts.push_back(std::move(ps.breps[0]));
    }
    int groups = 0;
    auto b = joinAll(parts, tol, &groups, why);
    if (!b || !b->IsSolid()) {
        why = "a revolved bar did not close";
        return nullptr;
    }
    return b;
}

std::unique_ptr<ON_Brep> extruded(const ON_Curve& section, Vec2 at, Vec2 dir, double length, double tol, std::string& why)
{
    std::unique_ptr<ON_Curve> c(section.DuplicateCurve());
    const Vec2 lat{-dir.y, dir.x};
    c->Transform(sectionPlacement(at, lat));
    std::vector<const ON_Curve*> raw{c.get()};
    ON_Plane pl;
    c->IsPlanar(&pl, tol);
    PlanarSurfaces ps = planarSurfaces(raw, pl.zaxis, tol);
    if (ps.breps.empty()) {
        why = "a bar's section made no face";
        return nullptr;
    }
    auto b = extrudeSurface(*ps.breps[0], ON_3dVector(dir.x * length, dir.y * length, 0), true, tol, why);
    return b;
}

// A vertical prism over a convex polygon, from z0 to z1.
std::unique_ptr<ON_Brep> prismOver(const std::vector<Vec2>& poly, double z0, double z1, double tol)
{
    ON_Polyline pl;
    for (Vec2 p : poly) pl.Append(P3(p, z0));
    pl.Append(pl[0]);
    ON_PolylineCurve pc(pl);
    std::vector<const ON_Curve*> raw{&pc};
    PlanarSurfaces ps = planarSurfaces(raw, ON_3dVector::ZAxis, tol);
    if (ps.breps.empty()) return nullptr;
    std::string why;
    return extrudeSurface(*ps.breps[0], ON_3dVector(0, 0, z1 - z0), true, tol, why);
}

// Where centre lines leave a point: every direction (a line passing through counts twice).
struct Leaving {
    Vec2 dir;
    int curve = -1;
    bool end = false;  // the curve ends (or starts) here
};
std::vector<Leaving> leavingAt(const std::vector<ProductCurve>& sk, Vec2 J, double eps)
{
    std::vector<Leaving> out;
    for (size_t i = 0; i < sk.size(); ++i) {
        const ProductCurve& c = sk[i];
        if (distanceToCurve(c, J) > eps) continue;
        const bool atStart = !isFull(c) && len(startOf(c) - J) <= eps, atEnd = !isFull(c) && len(endOf(c) - J) <= eps;
        Vec2 t;
        if (c.isArc) {
            const double a = std::atan2(J.y - c.c.y, J.x - c.c.x), sg = c.sweep < 0 ? -1 : 1;
            t = {-std::sin(a) * sg, std::cos(a) * sg};
        } else
            t = unit(c.p1 - c.p0);
        if (atStart) out.push_back({t, int(i), true});
        else if (atEnd) out.push_back({-1.0 * t, int(i), true});
        else {
            out.push_back({t, int(i), false});
            out.push_back({-1.0 * t, int(i), false});
        }
    }
    return out;
}

double angleOf(Vec2 v) { return std::atan2(v.y, v.x); }
// The angle turned counter-clockwise from a to b, in [0, 2π).
double ccwFrom(Vec2 a, Vec2 b)
{
    double t = angleOf(b) - angleOf(a);
    while (t < 0) t += kTau;
    while (t >= kTau) t -= kTau;
    return t;
}

SolidResult growSweep(const SolidSource& src, const SolidSpec& s, double tol)
{
    SolidResult R;
    if (src.morph) {
        R.why = "a sweep is made in the plane: for a band on a surface use Method=Steps";
        return R;
    }
    if (src.flush) {
        R.why = "a sweep needs the centre lines' bars (Cut gives flush faces): cut with Frame, Whole, Fade or none";
        return R;
    }
    const double hwMax = src.barWidth() / 2;
    const double H = s.height > 0 ? s.height : 2 * hwMax;
    const auto& sk = src.skeleton;
    double scale = 0;
    for (const auto& c : sk) {
        const Box2 b = boxOf({c});
        scale = std::max({scale, std::fabs(b.x0), std::fabs(b.x1), std::fabs(b.y0), std::fabs(b.y1)});
    }
    const double eps = 1e-7 * (1 + scale);
    std::vector<std::unique_ptr<ON_Brep>> solids;
    std::set<std::pair<long long, long long>> roundedCorners;
    int pieces = 0, mitres = 0, roundEnds = 0;
    std::string why;
    for (size_t i = 0; i < sk.size(); ++i) {
        const ProductCurve& c = sk[i];
        const double hw = src.halfWidths[i];
        const double Hi = H * hw / hwMax;
        auto full = sweepSectionCurve(s.section, hw, Hi, false, &why);
        auto half = sweepSectionCurve(s.section, hw, Hi, true, &why);
        if (!full || !half) {
            R.why = why;
            return R;
        }
        std::unique_ptr<ON_Brep> body;
        if (c.isArc) {
            if (!(c.r > hw * 1.001)) {
                R.why = "an arc of radius " + num(c.r) + " is narrower than its bar (" + num(2 * hw) + ")";
                return R;
            }
            const double sw = isFull(c) ? kTau : c.sweep;
            body = revolved(*full, c.c, Vec2{std::cos(c.a0), std::sin(c.a0)}, c.r, sw, tol, why);
        } else {
            const double l = len(c.p1 - c.p0);
            if (!(l > eps)) continue;
            body = extruded(*full, c.p0, unit(c.p1 - c.p0), l, tol, why);
        }
        if (!body) {
            R.why = "bar " + std::to_string(i + 1) + ": " + why;
            return R;
        }
        solids.push_back(std::move(body));
        ++pieces;
        if (isFull(c)) continue;
        // the ends: outside corners mitred to the bisector, free ends turned round
        for (int e = 0; e < 2; ++e) {
            const Vec2 J = e == 0 ? startOf(c) : endOf(c);
            const Vec2 u = e == 0 ? tangentAtStart(c) : -1.0 * tangentAtEnd(c);  // leaving J along the bar
            const std::vector<Leaving> at = leavingAt(sk, J, 1e3 * eps);
            std::vector<double> others;
            for (const Leaving& l : at)
                if (!(l.curve == int(i) && l.end && dot(l.dir, u) > 0.999999)) others.push_back(ccwFrom(u, l.dir));
            const Vec2 t = -1.0 * u;
            if (others.empty()) {
                // a free end: the half section turned round the end, from the left round the back to the right
                const Vec2 left{-u.y, u.x};
                auto cap = revolved(*half, J, left, 0, kPi, tol, why);
                if (!cap) {
                    R.why = "bar " + std::to_string(i + 1) + "'s end: " + why;
                    return R;
                }
                solids.push_back(std::move(cap));
                ++roundEnds;
                continue;
            }
            std::sort(others.begin(), others.end());
            // the sector on the left (counter-clockwise to the first other) and on the right (clockwise to the last)
            for (int sideK = 0; sideK < 2; ++sideK) {
                const double alpha = sideK == 0 ? others.front() : kTau - others.back();
                if (alpha <= kPi + 1e-3) continue;
                const double sg = sideK == 0 ? 1 : -1;
                const Vec2 n{-u.y * sg, u.x * sg};  // towards the sector
                if (alpha < kTau * 330 / 360) {
                    // run on along the tangent to the sector's bisector: the half on that side, cut by the bisector plane
                    const double E = hw * std::fabs(std::cos(alpha / 2) / std::sin(alpha / 2));
                    if (!(E > eps)) continue;
                    // extruded along t from J the section's s runs to the left of t; the half lies on +s: mirrored when
                    // the sector is on the right of t
                    std::unique_ptr<ON_Curve> h3(half->DuplicateCurve());
                    const Vec2 latT{-t.y, t.x};
                    if (dot(latT, n) < 0) {
                        ON_Xform m(ON_Xform::IdentityTransformation);
                        m.m_xform[0][0] = -1;
                        h3->Transform(m);
                    }
                    auto ext = extruded(*h3, J, t, 2 * E + hw, tol, why);
                    if (!ext) continue;
                    const Vec2 b = unit(Vec2{std::cos(angleOf(u) + sg * alpha / 2), std::sin(angleOf(u) + sg * alpha / 2)});
                    // the side of the bisector the bar keeps: towards n and back along u
                    Vec2 m{-b.y, b.x};
                    if (dot(m, (1.0 * n) - 0.5 * t) < 0) m = -1.0 * m;
                    const double K = 4 * (hw + E) + 1;
                    const std::vector<Vec2> poly = {J - K * b, J + K * b, J + K * b + K * m, J - K * b + K * m};
                    auto wedge = prismOver(poly, -Hi - 1, 2 * Hi + 1, tol);
                    if (!wedge) continue;
                    std::string bw;
                    auto cutOut = directBoolean(*ext, *wedge, DirectBooleanOp::Intersection, tol, bw);
                    if (cutOut.empty()) {
                        R.why = "a mitre at an outside corner could not be cut: " + bw;
                        return R;
                    }
                    for (auto& x : cutOut) solids.push_back(std::move(x));
                    ++mitres;
                } else {
                    // a very sharp outside corner: turned round the point instead of a long mitre (once per corner)
                    const auto key = std::make_pair((long long)std::llround(J.x / (1e4 * eps)), (long long)std::llround(J.y / (1e4 * eps)));
                    if (roundedCorners.count(key)) continue;
                    roundedCorners.insert(key);
                    std::unique_ptr<ON_Curve> h3(half->DuplicateCurve());
                    auto cap = revolved(*h3, J, n, 0, sg * (alpha - kPi), tol, why);
                    if (cap) solids.push_back(std::move(cap)), ++roundEnds;
                }
            }
        }
    }
    if (solids.empty()) {
        R.why = "no bars to sweep";
        return R;
    }
    std::vector<const ON_Brep*> raw;
    for (const auto& b : solids) raw.push_back(b.get());
    // Many parts touching along faces (bars meeting end to end, mitres) and tangent at points (circles touching): OCCT's
    // general fuse takes them all at once; DNURBS's own Boolean only when OCCT is not there.
    BooleanResult u;
    if (solidsFusingInstalled()) {
        std::string fw;
        u.breps = fuseSolids(raw, tol, fw);
        if (u.breps.empty()) u.error = fw;
        u.note = "OCCT's fuse";
    } else
        u = booleanSets(raw, {}, BooleanOp::Union, tol);
    if (!u.error.empty() || u.breps.empty()) {
        R.why = "the swept bars could not be joined into one: " + (u.error.empty() ? std::string("nothing came out") : u.error);
        return R;
    }
    auto out = std::make_unique<ON_Brep>();
    for (auto& b : u.breps) out->Append(*b);
    out->Transform(planeXform(ON_xy_plane, src.plane));
    R.pieces = int(u.breps.size());
    R.closed = true;
    for (auto& b : u.breps) R.closed = R.closed && b->IsSolid();
    R.volume = std::fabs(brepVolume(*out).value);
    R.parts = pieces;
    R.exact = true;
    R.brep = std::move(out);
    R.summary = "sweep: section " + s.section + " " + num(H) + " high along " + std::to_string(pieces) + " centre lines" +
                (mitres ? ", " + std::to_string(mitres) + " outside corners mitred" : std::string()) +
                (roundEnds ? ", " + std::to_string(roundEnds) + " ends turned round" : std::string()) + ", joined by a Boolean union" +
                (u.note.empty() ? std::string() : " (" + u.note + ")");
    return R;
}

// ---------------------------------------------------------------- card 47G: the sweep along the outlines

// The section seen from an outline: 47E's (s, z) from the axis to the bar's edge turned into (d, z) from the edge in,
// foot first; pieces lying flat at the top are left to the top face, pieces on the plane at the foot to the bottom.
std::optional<OutlineSection> outlineSection(const std::string& section, double width, double H, std::string* why)
{
    auto p = sectionPath(section, width, H, why);
    if (!p || p->empty()) return std::nullopt;
    double foot = p->back().PointAtEnd().x;
    if (foot > 0 && foot < width * (1 - 1e-9)) {
        // a moulding standing on a narrower foot: made as wide as asked at its foot (its s scales with the half width)
        p = sectionPath(section, width * width / foot, H, why);
        if (!p || p->empty()) return std::nullopt;
        foot = p->back().PointAtEnd().x;
    }
    OutlineSection o;
    ON_Xform x(ON_Xform::IdentityTransformation);
    x.m_xform[0][0] = -1, x.m_xform[0][3] = foot;
    for (auto it = p->rbegin(); it != p->rend(); ++it) {
        ON_NurbsCurve c = *it;
        c.ChangeDimension(3);
        c.Transform(x);
        c.Reverse();
        c.SetDomain(0, std::max(c.ControlPolygonLength(), 1e-9 * (H + width)));  // a length: (u, v) near even
        o.pieces.push_back(c);
    }
    auto flat = [&](const ON_NurbsCurve& c) {
        const double y = c.PointAtEnd().y, eps = 1e-9 * (H + width);
        for (int i = 0; i < c.CVCount(); ++i) {
            ON_3dPoint q;
            c.GetCV(i, q);
            if (std::fabs(q.y - y) > eps) return false;
        }
        return true;
    };
    while (o.pieces.size() > 1 && flat(o.pieces.back())) o.pieces.pop_back();
    while (o.pieces.size() > 1 && flat(o.pieces.front()) && std::fabs(o.pieces.front().PointAtEnd().y) < 1e-9 * (H + width))
        o.pieces.erase(o.pieces.begin());
    // ends snapped: the foot on the plane, every piece starting where the one before ends
    for (size_t i = 0; i < o.pieces.size(); ++i) {
        if (i == 0) {
            ON_3dPoint a = o.pieces[0].PointAtStart();
            a.y = 0, a.z = 0;
            a.x = std::max(0.0, a.x);
            o.pieces[0].SetStartPoint(a);
        } else
            o.pieces[i].SetStartPoint(o.pieces[i - 1].PointAtEnd());
    }
    for (const auto& c : o.pieces) {
        const ON_BoundingBox bb = c.BoundingBox();
        if (bb.m_min.x < -1e-9 * width || bb.m_min.y < -1e-9 * H) {
            if (why) *why = "the section " + section + " reaches out beyond the bar's edge or below the plane";
            return std::nullopt;
        }
    }
    return o;
}

// A straight wall up to `top` (the outer edge with StepOuter=No).
OutlineSection wallSection(double top)
{
    OutlineSection o;
    ON_NurbsCurve c = lineNc(ON_2dPoint(0, 0), ON_2dPoint(0, top));
    c.ChangeDimension(3);
    c.SetDomain(0, std::max(top, 1e-12));
    o.pieces.push_back(c);
    return o;
}

// The bar region's loops: the outer edges and the openings at the full bar width.
std::vector<BarLoop> outlineLoops(const SolidSource& src, std::string& why)
{
    const BarRegions br = trimBars(src.skeleton, src.halfWidths, 1);
    if (!br.ok()) {
        why = br.why.empty() ? "the bars could not be trimmed" : br.why;
        return {};
    }
    std::vector<BarLoop> loops = br.outer;
    if (!br.openings.empty()) loops.insert(loops.end(), br.openings[0].begin(), br.openings[0].end());
    return loops;
}

double outlineWidthAsked(const SolidSource& src, const SolidSpec& s)
{
    double hwMin = 1e300;
    for (double h : src.halfWidths) hwMin = std::min(hwMin, h);
    return s.sectionWidth > 0 ? s.sectionWidth : 0.92 * hwMin;
}

SolidResult growOutline(const SolidSource& src, const SolidSpec& s, double tol)
{
    SolidResult R;
    if (src.morph) {
        R.why = "a sweep is made in the plane: for a band on a surface use Method=Steps";
        return R;
    }
    if (src.flush) {
        R.why = "a sweep needs the centre lines' bars (Cut gives flush faces): cut with Frame, Whole, Fade or none";
        return R;
    }
    const double H = s.height > 0 ? s.height : src.barWidth();
    std::string why;
    const std::vector<BarLoop> loops = outlineLoops(src, why);
    if (loops.empty()) {
        R.why = why.empty() ? "no outline" : why;
        return R;
    }
    const double asked = outlineWidthAsked(src, s);
    double width = asked;
    OutlineSweepResult o;
    int tries = 0;
    for (; tries < 12; ++tries) {
        auto sec = outlineSection(s.section, width, H, &why);
        if (!sec) {
            R.why = why;
            return R;
        }
        const OutlineSection wall = wallSection(sec->top());
        o = sweepOutlines(loops, *sec, s.stepOuter ? nullptr : &wall, tol);
        if (o.brep || !o.narrow) break;
        width *= 0.8;  // the section met itself across a bar: narrower everywhere
    }
    if (!o.brep) {
        R.why = o.why.empty() ? "the outline sweep could not be made" : o.why;
        return R;
    }
    std::unique_ptr<ON_Brep> b = std::move(o.brep);
    b->Transform(planeXform(ON_xy_plane, src.plane));
    R.closed = b->IsSolid();
    if (!R.closed) {
        R.why = "the outline sweep did not close";
        return R;
    }
    R.pieces = shells(*b);
    // the sweep's own volume (exact surfaces, integrated along the section): integrating the trimmed faces takes seconds
    R.volume = std::fabs(o.volume);
    R.parts = o.faces;
    R.exact = true;
    R.brep = std::move(b);
    R.summary = "sweep along the outlines: section " + s.section + " " + num(H) + " high, reaching " + num(width) + " in from every edge" +
                (tries > 0 ? " (narrowed from " + num(asked) + ": a bar is narrower than twice the section)" : std::string()) + ", " +
                std::to_string(o.loops) + " outlines, " + std::to_string(o.mitres) + " corners mitred, " + std::to_string(o.smooth) +
                " tangent joins, " + std::to_string(o.faces) + " faces (exact surfaces, mitre edges fitted within " + num(o.fitError) + ")" +
                (s.stepOuter ? std::string() : ", the outer edge straight up");
    return R;
}

// ---------------------------------------------------------------- the SDF

struct SdfSetup {
    double H = 0, hwMax = 0, hwMin = 1e300, k = 0;
    std::string profile;
    // "section": a sweep's section (at the widest bar; narrower bars scaled) followed exactly, the pieces joined sharp
    std::vector<std::vector<ON_2dPoint>> section;
    // "outline" (card 47G): the outline sweep's field
    std::shared_ptr<const OutlineField> outline;
};

SdfSetup sdfSetup(const SolidSource& src, const SolidSpec& s)
{
    SdfSetup u;
    for (double h : src.halfWidths) u.hwMax = std::max(u.hwMax, h), u.hwMin = std::min(u.hwMin, h);
    u.H = s.height > 0 ? s.height : 2 * u.hwMax;
    u.k = s.blend > 0 ? s.blend : 0.5 * u.hwMin;
    u.profile = s.profile;
    if (s.method == "sweep" && s.path == "outline") {
        u.profile = "outline";
        u.k = 0;
        std::string why;
        const std::vector<BarLoop> loops = outlineLoops(src, why);
        auto sec = outlineSection(s.section, outlineWidthAsked(src, s), u.H, &why);
        if (!loops.empty() && sec) {
            const OutlineSection wall = wallSection(sec->top());
            auto f = std::make_shared<OutlineField>(loops, *sec, s.stepOuter ? nullptr : &wall, src.barWidth());
            if (f->ok()) u.outline = f;
        }
    } else if (s.method == "sweep") {
        u.profile = "section";
        u.k = 0;
        if (auto c = sweepSectionCurve(s.section, u.hwMax, u.H, false)) {
            // straight pieces by their ends, curved ones by 24 points each (a few dozen sides: the distance is worked out
            // millions of times)
            std::vector<ON_2dPoint> poly;
            const ON_PolyCurve* pc = ON_PolyCurve::Cast(c.get());
            const int segs = pc ? pc->Count() : 1;
            for (int si = 0; si < segs; ++si) {
                const ON_Curve* seg = pc ? pc->SegmentCurve(si) : c.get();
                const int n = seg->IsLinear(1e-9) ? 1 : 24;
                for (int i = 0; i < n; ++i) {
                    const ON_3dPoint q = seg->PointAt(seg->Domain().ParameterAt(double(i) / n));
                    poly.push_back(ON_2dPoint(q.x, q.y));
                }
            }
            u.section.push_back(std::move(poly));
        }
    }
    return u;
}

// One wire's distance in its section (d: across, from the centre line; z: up), half width hw and height Hi.
double wireDistance(const std::string& profile, double d, double z, double hw, double Hi)
{
    if (profile == "ridge") {
        // the triangle (-hw, 0), (hw, 0), (0, Hi): the distance to it, signed
        d = std::fabs(d);
        const double L = std::hypot(hw, Hi);
        const double nx = Hi / L, nz = hw / L;  // the slope's outward normal
        const double slope = (d - hw) * nx + z * nz;  // > 0 outside the slope
        const double bottom = -z;
        if (d <= hw && z >= 0 && slope <= 0) return std::max(slope, bottom);
        // outside: to the nearest of the edges
        auto seg = [](double px, double pz, double ax, double az, double bx, double bz) {
            const double ex = bx - ax, ez = bz - az, l2 = ex * ex + ez * ez;
            const double t = std::clamp(((px - ax) * ex + (pz - az) * ez) / l2, 0.0, 1.0);
            return std::hypot(px - ax - t * ex, pz - az - t * ez);
        };
        return std::min(seg(d, z, 0, Hi, hw, 0), seg(d, z, 0, 0, hw, 0));
    }
    // an ellipse of half axes hw (across) and Hi (up), centred on the plane; scaled so it never overstates
    const double q = std::sqrt(d * d + (z * hw / Hi) * (z * hw / Hi)) - hw;
    return q * std::min(1.0, Hi / hw);
}

// The pieces near points: a grid of buckets over the plane.
struct Buckets {
    double x0 = 0, y0 = 0, cell = 1;
    int nx = 1, ny = 1;
    std::vector<std::vector<int>> at;
    void build(const std::vector<ProductCurve>& sk, const std::vector<double>& reach, double cellSize)
    {
        Box2 all;
        std::vector<Box2> boxes;
        for (size_t i = 0; i < sk.size(); ++i) {
            Box2 b = boxOf({sk[i]});
            b.x0 -= reach[i], b.y0 -= reach[i], b.x1 += reach[i], b.y1 += reach[i];
            boxes.push_back(b);
            all.grow(Vec2{b.x0, b.y0});
            all.grow(Vec2{b.x1, b.y1});
        }
        x0 = all.x0, y0 = all.y0;
        cell = std::max(cellSize, std::max(all.width(), all.height()) / 256);
        nx = std::max(1, int(std::ceil(all.width() / cell)) + 1);
        ny = std::max(1, int(std::ceil(all.height() / cell)) + 1);
        at.assign(size_t(nx * ny), {});
        for (size_t i = 0; i < boxes.size(); ++i) {
            const int i0 = std::clamp(int((boxes[i].x0 - x0) / cell), 0, nx - 1), i1 = std::clamp(int((boxes[i].x1 - x0) / cell), 0, nx - 1);
            const int j0 = std::clamp(int((boxes[i].y0 - y0) / cell), 0, ny - 1), j1 = std::clamp(int((boxes[i].y1 - y0) / cell), 0, ny - 1);
            for (int a = i0; a <= i1; ++a)
                for (int b = j0; b <= j1; ++b) at[size_t(a * ny + b)].push_back(int(i));
        }
    }
    const std::vector<int>& near(double x, double y) const
    {
        static const std::vector<int> none;
        const int a = int(std::floor((x - x0) / cell)), b = int(std::floor((y - y0) / cell));
        if (a < 0 || b < 0 || a >= nx || b >= ny) return none;
        return at[size_t(a * ny + b)];
    }
};

double sdfAt(const SolidSource& src, const SdfSetup& u, const std::vector<int>& near, double x, double y, double z, double far)
{
    if (u.outline) return std::max((*u.outline)(x, y, z), -z);
    // the wires' distances, nearest first, folded by the smooth minimum
    double best[64];
    int n = 0;
    const Vec2 p{x, y};
    const bool flat = u.profile == "dome" || u.profile == "ridge";
    for (int i : near) {
        const double hw = src.halfWidths[size_t(i)];
        const double Hi = u.H * hw / u.hwMax;
        const double d = distanceToCurve(src.skeleton[size_t(i)], p);
        if (d > hw + 2 * u.k + far) continue;
        double w;
        if (!u.section.empty()) {
            const double sc = hw / u.hwMax;
            w = sc * sdfLoops2D(u.section, ON_2dPoint(d / sc, z / sc));
        } else
            w = wireDistance(u.profile == "ridge" ? "ridge" : "ellipse", d, z, hw, Hi);
        if (n < 64) best[n++] = w;
        else {
            int worst = 0;
            for (int q = 1; q < 64; ++q)
                if (best[q] > best[worst]) worst = q;
            if (w < best[worst]) best[worst] = w;
        }
    }
    if (n == 0) return flat ? std::max(far, -z) : far;
    std::sort(best, best + n);
    double f = best[0];
    for (int q = 1; q < n; ++q) f = sdfSmin(f, best[q], u.k);
    if (flat) f = std::max(f, -z);
    return f;
}

SolidResult growSdf(const SolidSource& src, const SolidSpec& s, double tol, const std::function<bool(double)>& progress = {})
{
    SolidResult R;
    if (src.morph) {
        R.why = "an SDF solid is made in the plane: for a band on a surface use Method=Steps";
        return R;
    }
    if (src.flush) {
        R.why = "an SDF solid grows from the centre lines (Cut gives flush faces): cut with Frame, Whole, Fade or none";
        return R;
    }
    const SdfSetup u = sdfSetup(src, s);
    std::vector<double> reach;
    for (double h : src.halfWidths) reach.push_back(h + 2 * u.k + 1e-9);
    Box2 all;
    for (size_t i = 0; i < src.skeleton.size(); ++i) {
        Box2 b = boxOf({src.skeleton[i]});
        all.grow(Vec2{b.x0 - reach[i], b.y0 - reach[i]});
        all.grow(Vec2{b.x1 + reach[i], b.y1 + reach[i]});
    }
    if (!all.valid()) {
        R.why = "no centre lines";
        return R;
    }
    const double longest = std::max(all.width(), all.height());
    // fine enough for the narrowest bar (about five cells across it), modest otherwise
    int res = s.resolution > 0 ? s.resolution : std::clamp(int(std::ceil(longest / (u.hwMin * 2 / 5))), 96, 360);
    double h = longest / res;
    const double zlo = u.profile == "round" ? -u.H : 0, zhi = u.H;
    ON_BoundingBox box(ON_3dPoint(all.x0, all.y0, zlo), ON_3dPoint(all.x1, all.y1, zhi));
    ScalarGrid g = ScalarGrid::over(box, h, 3 * h);
    // at most 24 million samples (about 100 MB of floats)
    while (g.count() > 24'000'000) {
        h *= 1.25;
        res = int(longest / h);
        g = ScalarGrid::over(box, h, 3 * h);
    }
    Buckets bk;
    bk.build(src.skeleton, reach, 2 * h);
    // inside negative, the field's own convention (a Field part's values are distances)
    std::atomic<bool> stop{false};
    const size_t cols = g.nx * g.ny;
    for (size_t idx = 0; idx < cols && !stop; ++idx) {
        const size_t i = idx % g.nx, j = idx / g.nx;
        const ON_3dPoint p0 = g.node(i, j, 0);
        const std::vector<int>& near = bk.near(p0.x, p0.y);
        for (size_t k = 0; k < g.nz; ++k) {
            const double z = g.origin.z + double(k) * g.h;
            g.v[g.at(i, j, k)] = float(sdfAt(src, u, near, p0.x, p0.y, z, 4 * h));
        }
        if (progress && (idx & 4095) == 0 && !progress(0.5 * double(idx) / double(cols))) stop = true;
    }
    if (stop) {
        R.why = "stopped";
        return R;
    }
    SdfTree tree;
    SdfNode part;
    part.name = "Tracery " + src.name;
    part.shape = SdfShape::Field;
    part.field = std::make_shared<const ScalarGrid>(std::move(g));
    tree.root.children.push_back(std::move(part));
    tree.root.name = "Tracery";
    tree.resolution = std::clamp(res, 64, 512);
    tree.coarse = std::clamp(res / 2, 32, 256);
    const ON_Xform toWorld = planeXform(ON_xy_plane, src.plane);
    if (s.output == "nurbs") {
        SdfObject o;
        o.tree = tree;
        o.toWorld = toWorld;
        SdfNurbsSettings ns;
        ns.quads = 900;
        SdfNurbsResult nr = sdfToNurbs(o, ns, tol);
        if (!nr.brep) {
            R.why = "the SDF could not be made NURBS: " + nr.why;
            return R;
        }
        R.closed = nr.brep->IsSolid();
        R.pieces = shells(*nr.brep);
        R.volume = std::fabs(nr.volume);
        R.brep = std::move(nr.brep);
        R.summary = "sdf: " + u.profile + " " + num(u.H) + " high, blend " + num(u.k) + ", made NURBS (" + std::to_string(nr.faces) + " patches" + nr.text() + ")";
    } else {
        ON_Mesh m = s.output == "sdf" ? sdfObjectMesh(tree, toWorld) : [&] {
            SdfMeshSettings ms;
            ms.resolution = tree.resolution;
            ON_Mesh x = sdfMesh(tree, ms);
            x.Transform(toWorld);
            return x;
        }();
        if (m.FaceCount() == 0) {
            R.why = "the SDF made no surface";
            return R;
        }
        // The sampled grid's gradient is trilinear: its normals band in stripes along the cells. The points are moved onto
        // the exact surface of the distance worked out from the centre lines (Newton steps) and take its gradient as their
        // normal, except along sharp edges, where the mesh's own normal stays. A sweep's section (sharp edges all along) is
        // left as dual contouring made it: moving points next to its edges raises teeth along them.
        if (u.profile != "section") {
            ON_Xform back = toWorld;
            back.Invert();
            const double e = 0.05 * h;
            auto F = [&](const ON_3dPoint& q) { return sdfAt(src, u, bk.near(q.x, q.y), q.x, q.y, q.z, 4 * h); };
            auto grad = [&](const ON_3dPoint& q) {
                ON_3dVector g((F(q + ON_3dVector(e, 0, 0)) - F(q - ON_3dVector(e, 0, 0))) / (2 * e),
                              (F(q + ON_3dVector(0, e, 0)) - F(q - ON_3dVector(0, e, 0))) / (2 * e),
                              (F(q + ON_3dVector(0, 0, e)) - F(q - ON_3dVector(0, 0, e))) / (2 * e));
                return g;
            };
            if (!m.HasVertexNormals()) m.ComputeVertexNormals();
            const ON_Mesh before(m);  // kept should the moved points fold a triangle
            const bool hadNormals = m.HasVertexNormals();
            // a vertex split along a sharp edge (copies at one place, one normal each) moves as one or not at all
            struct Move {
                ON_3dPoint to;
                ON_3dVector n;
                bool ok = true;
                bool rim = false;
                ON_3dPoint rimTo;
            };
            const bool flatBack = u.profile == "dome" || u.profile == "ridge" || u.profile == "section" || u.profile == "outline";
            std::map<std::array<double, 3>, Move> moves;
            for (int vi = 0; vi < m.m_V.Count(); ++vi) {
                const ON_3dPoint p = m.Vertex(vi);
                const std::array<double, 3> key{p.x, p.y, p.z};
                auto it = moves.find(key);
                if (it == moves.end()) {
                    Move mv;
                    ON_3dPoint q = back * p;
                    const ON_3dPoint q0 = q;
                    for (int k = 0; k < 3; ++k) {
                        const ON_3dVector g = grad(q);
                        const double gl2 = g * g;
                        if (!(gl2 > 1e-12)) break;
                        q = q - (F(q) / gl2) * g;
                    }
                    ON_3dVector n = grad(q);
                    mv.ok = q.DistanceTo(q0) <= 0.75 * h && n.Unitize();  // else a corner the field rounds: left as it is
                    mv.to = toWorld * q;
                    mv.n = toWorld * n;
                    mv.n.Unitize();
                    // on a flat back, a point by the back's edge also has its place there: on the plane, at the outline
                    if (flatBack && std::fabs(q0.z) < 0.75 * h) {
                        ON_3dPoint r(q0.x, q0.y, 0);
                        const double zs = 1e-3 * h;  // just above the plane, where the outline is the wires' own
                        for (int k = 0; k < 4; ++k) {
                            const ON_3dPoint a(r.x, r.y, zs);
                            const ON_2dVector g((F(a + ON_3dVector(e, 0, 0)) - F(a - ON_3dVector(e, 0, 0))) / (2 * e),
                                                (F(a + ON_3dVector(0, e, 0)) - F(a - ON_3dVector(0, e, 0))) / (2 * e));
                            const double gl2 = g * g;
                            if (!(gl2 > 1e-12)) break;
                            const double f = F(a);
                            r.x -= f / gl2 * g.x, r.y -= f / gl2 * g.y;
                        }
                        if (r.DistanceTo(q0) <= 0.75 * h) mv.rim = true, mv.rimTo = toWorld * r;
                    }
                    it = moves.emplace(key, mv).first;
                }
                if (hadNormals) {
                    ON_3dVector old(m.m_N[vi]);
                    if (old.Unitize() && old * it->second.n < std::cos(40 * kPi / 180)) it->second.ok = false;  // a sharp edge
                }
            }
            for (int vi = 0; vi < m.m_V.Count(); ++vi) {
                const ON_3dPoint p = m.Vertex(vi);
                const Move& mv = moves[{p.x, p.y, p.z}];
                if (!mv.ok) {
                    if (mv.rim) m.SetVertex(vi, mv.rimTo);  // the back's edge: onto its outline, its normals kept
                    continue;
                }
                m.SetVertex(vi, mv.to);
                if (hadNormals) m.m_N[vi] = ON_3fVector(float(mv.n.x), float(mv.n.y), float(mv.n.z));
            }
            if (!hadNormals) m.ComputeVertexNormals();
            if (!m.IsValid()) m = before;
            if (m.HasDoublePrecisionVertices()) m.UpdateSinglePrecisionVertices();
        }
        bool manifold = true;
        {
            // watertight by position: the reduced SDF mesh splits its vertices along sharp edges (to shade them sharp)
            ON_Mesh w(m);
            w.CombineIdenticalVertices(true, true);
            // watertight: every edge has a face on each side (edges where parts touch, with four, still close)
            const ON_MeshTopology& top = w.Topology();
            int naked = 0;
            for (int ei = 0; ei < top.m_tope.Count(); ++ei)
                if (top.m_tope[ei].m_topf_count == 1) ++naked;
            R.closed = naked == 0;
            manifold = w.IsManifold(true) != 0;
        }
        ON_SimpleArray<int> labels;
        R.pieces = m.GetConnectedComponents(true, true, labels);
        R.volume = std::fabs(meshVolume(m));
        R.mesh = std::make_unique<ON_Mesh>(std::move(m));
        R.summary = "sdf: " + u.profile + " " + num(u.H) + " high, blend " + num(u.k) + ", " + std::to_string(res) + " cells across" +
                    (s.output == "sdf" ? " (an SDF object: SDFToNURBS / SDFToMesh take it on)" : " (a mesh)") +
                    (manifold ? std::string() : std::string("; parts touch at an edge or a point (not manifold there)"));
    }
    R.parts = int(src.skeleton.size());
    R.exact = false;
    return R;
}

}  // namespace

double tracerySdf(const SolidSource& src, const SolidSpec& spec, const ON_3dPoint& p)
{
    const SdfSetup u = sdfSetup(src, spec);
    std::vector<int> all(src.skeleton.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
    return sdfAt(src, u, all, p.x, p.y, p.z, 1e300);
}

SolidResult growSolid(const SolidSource& src, const SolidSpec& spec, double tol)
{
    const auto t0 = std::chrono::steady_clock::now();
    SolidResult R;
    tol = std::max(tol, 1e-6);
    if (!src.ok()) {
        R.why = src.why.empty() ? "nothing to grow from" : src.why;
        return R;
    }
    if (src.halfWidths.size() != src.skeleton.size()) {
        R.why = "a half width for every centre line";
        return R;
    }
    if (const auto p = checkSolid(spec); !p.empty()) {
        R.why = p.front();
        return R;
    }
    if (spec.method == "steps") {
        R = growSteps(src, spec, tol);
        // Bars of changing width (Fade) step straight across where the width changes; those steps lie on one line in
        // every ring, and the outer edge's rings then do not close against each other: made again with the outer edge
        // straight up, and said
        if (spec.stepOuter && (!R.ok() || !R.closed)) {
            SolidSpec straight = spec;
            straight.stepOuter = false;
            SolidResult again = growSteps(src, straight, tol);
            if (again.ok() && again.closed) {
                again.summary += " (the outer edge straight up: stepped it did not close, where bars change width)";
                R = std::move(again);
            }
        }
    }
    else if (spec.method == "sweep" && spec.path == "outline") {
        // Card 47G: one exact polysurface swept round the outlines; when it cannot be made (or Output=Mesh) the same
        // section round the same outlines as a distance field, meshed fine with its points on the field's surface
        std::string why;
        if (spec.output != "mesh" || src.morph || src.flush) {
            R = growOutline(src, spec, tol);
            if (!R.ok()) why = R.why;
        }
        if (!src.morph && !src.flush && (spec.output == "mesh" || !why.empty())) {
            SolidSpec ms = spec;
            ms.output = "mesh";
            if (ms.resolution == 0) {
                // fine: about eight cells across the narrowest bar
                double hwMin = 1e300, longest = 0;
                for (double h : src.halfWidths) hwMin = std::min(hwMin, h);
                const Box2 b = boxOf(src.skeleton);
                longest = std::max(b.width(), b.height()) + 2 * src.barWidth();
                ms.resolution = std::clamp(int(std::ceil(longest / (hwMin / 4))), 160, 320);
            }
            SolidResult m = growSdf(src, ms, tol);
            if (m.ok()) {
                std::string said = "sweep along the outlines: section " + spec.section + " followed by a distance field and meshed fine";
                if (!why.empty()) said += ", as the exact sweep could not be made (" + why.substr(0, why.find('\n')) + ")";
                m.summary = said + "; " + m.summary.substr(m.summary.find(", ") + 2);
                R = std::move(m);
            } else if (why.empty())
                R = std::move(m);
        }
    }
    else if (spec.method == "sweep") {
        // Exact (NURBS, one fuse) unless asked for a mesh, or too many parts for one fuse to be quick; when the fuse
        // cannot make it, the same sections are followed by a distance field (sharp union, mitres at the true
        // intersections, outside corners and free ends rounded) and meshed.
        size_t segs = 1;
        if (auto p = sectionPath(spec.section, 1, 1, nullptr)) segs = p->size();
        const bool big = src.skeleton.size() * segs > 60;
        std::string why;
        if (spec.output != "mesh" && !big && !src.morph && !src.flush) {
            R = growSweep(src, spec, tol);
            if (!R.ok()) why = R.why;
        } else if (src.morph || src.flush)
            R = growSweep(src, spec, tol);  // says why not
        if (!src.morph && !src.flush && (spec.output == "mesh" || big || !why.empty())) {
            SolidSpec ms = spec;
            ms.output = "mesh";  // a plain mesh: the sampled field drawn as an SDF object shows teeth along the section's sharp edges
            R = growSdf(src, ms, tol);
            if (R.ok()) {
                std::string said = "sweep: section " + spec.section + " followed by a distance field and meshed (sharp joins; outside corners and free ends rounded)";
                if (!why.empty()) said += ", as the exact fuse failed (" + why.substr(0, why.find('\n')) + ")";
                else if (big) said += ", as " + std::to_string(src.skeleton.size()) + " centre lines x " + std::to_string(segs) +
                                     " section pieces are too many for one quick exact fuse (fewer pieces or a simpler section make it NURBS)";
                R.summary = said + "; " + R.summary.substr(R.summary.find(", ") + 2);
            }
        }
    }
    else R = growSdf(src, spec, tol);
    R.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (R.ok())
        R.summary += "; " + std::string(R.closed ? "closed" : "NOT closed") + ", " + std::to_string(R.pieces) + (R.pieces == 1 ? " piece" : " pieces") +
                     ", volume " + num(R.volume) + " (" + fixed(R.seconds, 2) + " s)";
    return R;
}

// ---------------------------------------------------------------- checks

std::vector<RegionFace> sourceFaces(const SolidSource& src)
{
    if (src.flush) return src.faces;
    if (src.skeleton.empty()) return {};
    const BarRegions br = trimBars(src.skeleton, src.halfWidths, 1);
    if (!br.ok()) return {};
    std::vector<BarLoop> loops = br.outer;
    if (!br.openings.empty()) loops.insert(loops.end(), br.openings[0].begin(), br.openings[0].end());
    return splitRegion(loops, {}, nullptr);
}

const std::vector<std::string>& metalNames()
{
    static const std::vector<std::string> v = {"silver", "gold18", "gold14", "gold22", "gold24", "platinum", "palladium", "brass", "bronze", "titanium", "steel", "wax"};
    return v;
}
double metalDensity(const std::string& m)
{
    // g/cm³, the usual casting alloys: sterling silver, yellow golds, platinum 950, palladium 950
    static const std::map<std::string, double> d = {{"silver", 10.36}, {"gold18", 15.5}, {"gold14", 13.1}, {"gold22", 17.8}, {"gold24", 19.32},
                                                    {"platinum", 20.1}, {"palladium", 11.4}, {"brass", 8.5}, {"bronze", 8.8}, {"titanium", 4.5},
                                                    {"steel", 7.9}, {"wax", 0.95}};
    auto it = d.find(lower(m));
    return it == d.end() ? 0 : it->second;
}

namespace {

// The largest circle inside an opening (its centre's distance to the outline), by a grid then finer grids round the best.
double inRadius(const BarLoop& l)
{
    const std::vector<Vec2> pts = loopPoints(l, 3);
    if (pts.size() < 3) return 0;
    Box2 b;
    for (Vec2 p : pts) b.grow(p);
    auto dist = [&](Vec2 p) {
        double best = 1e300;
        for (const ProductCurve& e : l.edges) best = std::min(best, distanceToCurve(e, p));
        return best;
    };
    double bestR = 0;
    Vec2 bestP{(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2};
    double w = b.width(), h = b.height();
    Vec2 c = bestP;
    for (int round = 0; round < 6; ++round) {
        const int n = round == 0 ? 24 : 10;
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j) {
                const Vec2 p{c.x - w / 2 + w * i / n, c.y - h / 2 + h * j / n};
                if (!pointInLoop(l, p)) continue;
                const double r = dist(p);
                if (r > bestR) bestR = r, bestP = p;
            }
        c = bestP;
        w /= 4, h /= 4;
    }
    return bestR;
}

}  // namespace

CheckResult checkSource(const SolidSource& src, const CheckSpec& spec, const ON_Geometry* solid)
{
    CheckResult C;
    const double mm = spec.unitsPerMm > 0 ? spec.unitsPerMm : 1;
    const bool jewel = lower(spec.use) != "panel";
    const double minWire = spec.minWire > 0 ? spec.minWire : 0.4 * mm;
    const double minHole = spec.minHole > 0 ? spec.minHole : 0.4 * mm;
    const double minRib = spec.minRib > 0 ? spec.minRib : 3 * mm;
    const double tool = spec.tool > 0 ? spec.tool : 3 * mm;
    const double scale = src.morph ? src.scale : 1;
    // Where a problem is, for the Tracery panel: a point of the source's plane put in the model.
    auto inModel = [&](Vec2 p) { return src.morph ? src.morph(ON_3dPoint(p.x, p.y, 0)) : src.plane.PointAt(p.x, p.y); };
    auto startOf = [](const ProductCurve& c) { return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0), c.c.y + c.r * std::sin(c.a0)} : c.p0; };
    auto middleOf = [&](const ProductCurve& c) {
        if (!c.parts.empty()) return startOf(c.parts.front());
        if (c.isArc) return Vec2{c.c.x + c.r * std::cos(c.a0 + (c.full ? 0 : c.sweep / 2)), c.c.y + c.r * std::sin(c.a0 + (c.full ? 0 : c.sweep / 2))};
        return Vec2{(c.p0.x + c.p1.x) / 2, (c.p0.y + c.p1.y) / 2};
    };
    auto mark = [&](const char* kind, Vec2 at, double size, std::string text) {
        if (C.marks.size() < 200) C.marks.push_back({kind, inModel(at), size, std::move(text)});
    };
    auto inMm = [&](double v) { return num(v / mm) + " mm"; };
    // wires (ribs)
    double hwMin = 1e300;
    for (double h : src.halfWidths) hwMin = std::min(hwMin, h);
    C.minWire = src.halfWidths.empty() ? 0 : 2 * hwMin * scale;
    const double limitW = jewel ? minWire : minRib;
    for (size_t k = 0; k < src.halfWidths.size(); ++k) {
        const double h = src.halfWidths[k];
        if (2 * h * scale < limitW * (1 - 1e-9)) {
            ++C.thinWires;
            if (k < src.skeleton.size()) mark("wire", middleOf(src.skeleton[k]), 2 * h * scale, std::string(jewel ? "wire " : "rib ") + inMm(2 * h * scale) + " wide, under " + inMm(limitW));
        }
    }
    // regions
    const std::vector<RegionFace> faces = sourceFaces(src);
    C.pieces = int(faces.size());
    double holeMin = 1e300;
    for (const RegionFace& f : faces) {
        C.outerArea += std::fabs(loopArea(f.outer));
        C.cutLength += loopLength(f.outer);
        for (const BarLoop& h : f.holes) {
            ++C.holes;
            const double a = std::fabs(loopArea(h));
            C.outerArea += 0;  // the outer loop's area holds it already
            C.barArea -= a;
            C.cutLength += loopLength(h);
            const double d = 2 * inRadius(h) * scale;
            holeMin = std::min(holeMin, d);
            if (d < (jewel ? minHole : tool) * (1 - 1e-9)) {
                ++C.smallHoles;
                Vec2 mid{0, 0};
                for (const ProductCurve& e : h.edges) {
                    const Vec2 q = middleOf(e);
                    mid.x += q.x / double(h.edges.size()), mid.y += q.y / double(h.edges.size());
                }
                if (!h.edges.empty()) mark("hole", mid, d, std::string(jewel ? "hole " : "gap ") + inMm(d) + " across, under " + inMm(jewel ? minHole : tool));
            }
            // corners: sharp cusps (jewellery) and inside corners a round cutter cannot make (panel)
            const size_t n = h.edges.size();
            for (size_t k = 0; k < n; ++k) {
                const ProductCurve& e0 = h.edges[k];
                const ProductCurve& e1 = h.edges[(k + 1) % n];
                const Vec2 a0 = tangentAtEnd(e0), a1 = tangentAtStart(e1);
                const double turn = std::atan2(cross(a0, a1), dot(a0, a1));  // the opening is on the left
                // the opening's corner angle: π - turn for a left turn (convex for the opening)
                // a point sharper than 30 degrees: a cusp of metal into the opening (a right turn) or a sliver of the
                // opening between two bars (a left turn)
                if (std::fabs(turn) > 5 * kPi / 6) {
                    ++C.sharpCusps;
                    if (jewel) mark("cusp", startOf(e1), 0, "a point sharper than 30 degrees");
                }
                if (turn > 1e-3) ++C.tightCorners;  // a corner of the opening: a round cutter leaves its radius
            }
            for (const ProductCurve& e : h.edges)
                if (e.isArc && e.sweep > 0 && e.r * scale < tool / 2 && !(n == 1)) ++C.tightCorners;
        }
    }
    C.barArea += C.outerArea;
    C.outerArea *= scale * scale;
    C.barArea *= scale * scale;
    C.cutLength *= scale;
    C.minHole = C.holes ? holeMin : 0;
    C.openRatio = C.outerArea > 0 ? 1 - C.barArea / C.outerArea : 0;
    // the solid
    if (solid) {
        if (const ON_Brep* b = ON_Brep::Cast(solid)) {
            C.pieces = shells(*b);
            if (b->IsSolid()) C.volume = std::fabs(brepVolume(*b).value);
        } else if (const ON_Mesh* m = ON_Mesh::Cast(solid)) {
            ON_SimpleArray<int> labels;
            C.pieces = m->GetConnectedComponents(true, true, labels);
            C.volume = std::fabs(meshVolume(*m));
        }
    }
    const double cm3 = C.volume / (mm * mm * mm) / 1000;
    const double dens = metalDensity(spec.metal);
    C.weight = cm3 * dens;
    // in words
    auto u = [&](double v) { return num(v / mm) + " mm"; };
    std::string s;
    if (jewel) {
        s = "jewellery: narrowest wire " + u(C.minWire) + " (casting needs " + u(minWire) + ")";
        if (C.thinWires) {
            C.problems.push_back(std::to_string(C.thinWires) + " wires under " + u(minWire));
            s += ", " + std::to_string(C.thinWires) + " under it";
        }
        s += "; smallest hole " + u(C.minHole) + " of " + std::to_string(C.holes) + " (needs " + u(minHole) + ")";
        if (C.smallHoles) {
            C.problems.push_back(std::to_string(C.smallHoles) + " holes under " + u(minHole) + " (they fill when cast)");
            s += ", " + std::to_string(C.smallHoles) + " under it";
        }
        s += "; " + std::to_string(C.sharpCusps) + " sharp cusp points";
        s += "; " + std::to_string(C.pieces) + (C.pieces == 1 ? " piece" : " pieces");
        if (C.pieces != 1) C.problems.push_back("not one piece: " + std::to_string(C.pieces) + " separate parts");
        if (solid) s += "; volume " + num(cm3 * 1000) + " mm³, " + fixed(C.weight, 2) + " g in " + lower(spec.metal) + " (" + num(dens) + " g/cm³)";
    } else {
        s = "panel: narrowest rib " + u(C.minWire) + " (needs " + u(minRib) + ")";
        if (C.thinWires) {
            C.problems.push_back(std::to_string(C.thinWires) + " ribs under " + u(minRib));
            s += ", " + std::to_string(C.thinWires) + " under it";
        }
        s += "; smallest cut gap " + u(C.minHole) + " (a " + u(tool) + " cutter)";
        if (C.smallHoles) {
            C.problems.push_back(std::to_string(C.smallHoles) + " openings narrower than the cutter");
            s += ", " + std::to_string(C.smallHoles) + " too narrow for it";
        }
        s += "; " + std::to_string(C.tightCorners) + " inside corners the cutter rounds off";
        s += "; open area " + fixed(100 * C.openRatio, 1) + " % (" + std::to_string(C.holes) + " openings), cut lines " + num(C.cutLength / mm / 1000) + " m";
        s += "; " + std::to_string(C.pieces) + (C.pieces == 1 ? " piece" : " pieces");
        if (C.pieces != 1) C.problems.push_back("not one piece: " + std::to_string(C.pieces) + " separate parts");
    }
    if (src.morph && std::fabs(scale - 1) > 1e-6) s += " (measured in the plane, times " + num(scale) + " for the surface)";
    C.ok = C.problems.empty();
    s += C.ok ? ". OK." : ". Problems: " + [&] {
        std::string p;
        for (size_t i = 0; i < C.problems.size(); ++i) p += (i ? "; " : "") + C.problems[i];
        return p;
    }() + ".";
    C.summary = s;
    return C;
}

// ---------------------------------------------------------------- cut lines

std::string cutLinesSvg(const SolidSource& src, double unitsPerMm)
{
    const std::vector<RegionFace> faces = sourceFaces(src);
    Box2 b;
    for (const RegionFace& f : faces)
        for (Vec2 p : loopPoints(f.outer, 5)) b.grow(p);
    if (!b.valid()) return {};
    const double pad = 0.02 * std::max(b.width(), b.height());
    const double mm = unitsPerMm > 0 ? unitsPerMm : 1;
    auto X = [&](double x) { return fixed(x - b.x0 + pad, 4); };
    auto Y = [&](double y) { return fixed(b.y1 - y + pad, 4); };
    std::ostringstream o;
    const double W = b.width() + 2 * pad, Hh = b.height() + 2 * pad;
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << fixed(W / mm, 3) << "mm\" height=\"" << fixed(Hh / mm, 3) << "mm\" viewBox=\"0 0 "
      << fixed(W, 4) << " " << fixed(Hh, 4) << "\">\n";
    o << "<g fill=\"none\" stroke=\"#000\" stroke-width=\"" << fixed(0.1 * mm, 4) << "\">\n";
    auto loopPath = [&](const BarLoop& l) {
        std::string d;
        bool first = true;
        for (const ProductCurve& e : l.edges) {
            const Vec2 a = startOf(e);
            if (first) d += "M" + X(a.x) + " " + Y(a.y), first = false;
            if (!e.isArc) {
                d += " L" + X(e.p1.x) + " " + Y(e.p1.y);
                continue;
            }
            const double sw = isFull(e) ? (e.sweep < 0 ? -kTau : kTau) : e.sweep;
            // full circles in two halves; y flipped, so counter-clockwise becomes the SVG's sweep flag 0
            const int halves = std::fabs(sw) > kPi * 1.999 ? 2 : 1;
            for (int k = 1; k <= halves; ++k) {
                const Vec2 p = polar(e.c, e.r, e.a0 + sw * k / halves);
                const double part = std::fabs(sw) / halves;
                d += " A" + fixed(e.r, 4) + " " + fixed(e.r, 4) + " 0 " + (part > kPi ? "1" : "0") + " " + (sw > 0 ? "0" : "1") + " " + X(p.x) + " " + Y(p.y);
            }
        }
        return d + " Z";
    };
    for (const RegionFace& f : faces) {
        o << "<path d=\"" << loopPath(f.outer) << "\"/>\n";
        for (const BarLoop& h : f.holes) o << "<path d=\"" << loopPath(h) << "\"/>\n";
    }
    o << "</g>\n</svg>\n";
    return o.str();
}

std::string cutLinesDxf(const SolidSource& src)
{
    const std::vector<RegionFace> faces = sourceFaces(src);
    std::ostringstream o;
    auto pair = [&](int code, const std::string& v) { o << code << "\n" << v << "\n"; };
    auto f = [](double v) { return fixed(v, 6); };
    pair(0, "SECTION");
    pair(2, "ENTITIES");
    auto put = [&](const BarLoop& l, const char* layer) {
        for (const ProductCurve& e : l.edges) {
            if (!e.isArc) {
                pair(0, "LINE");
                pair(8, layer);
                pair(10, f(e.p0.x)), pair(20, f(e.p0.y)), pair(30, "0.0");
                pair(11, f(e.p1.x)), pair(21, f(e.p1.y)), pair(31, "0.0");
                continue;
            }
            if (isFull(e)) {
                pair(0, "CIRCLE");
                pair(8, layer);
                pair(10, f(e.c.x)), pair(20, f(e.c.y)), pair(30, "0.0");
                pair(40, f(e.r));
                continue;
            }
            // counter-clockwise from the start angle to the end angle, in degrees
            double a0 = e.a0, a1 = e.a0 + e.sweep;
            if (e.sweep < 0) std::swap(a0, a1);
            auto deg = [](double a) {
                double d = a * 180 / kPi;
                while (d < 0) d += 360;
                while (d >= 360) d -= 360;
                return d;
            };
            pair(0, "ARC");
            pair(8, layer);
            pair(10, f(e.c.x)), pair(20, f(e.c.y)), pair(30, "0.0");
            pair(40, f(e.r));
            pair(50, f(deg(a0)));
            pair(51, f(deg(a1)));
        }
    };
    for (const RegionFace& fc : faces) {
        put(fc.outer, "OUTLINE");
        for (const BarLoop& h : fc.holes) put(h, "OPENINGS");
    }
    pair(0, "ENDSEC");
    pair(0, "EOF");
    return o.str();
}

// ---------------------------------------------------------------- in a document

namespace {

std::map<std::string, std::string>& failedSigs()
{
    static std::map<std::string, std::string> m;
    return m;
}

int solidLayer(Document& doc)
{
    designLayers(doc);
    int top = -1;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].parent == -1 && doc.layers()[i].name == "Tracery") top = int(i);
    if (top < 0) return -1;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].parent == top && doc.layers()[i].name == "Solid") return int(i);
    Layer l;
    l.name = "Solid";
    l.color = ON_Color(150, 110, 40);
    l.parent = top;
    return doc.addLayer(l);
}

// What the solid depends on: its source's bars and their make (a design's graph, a pattern's inputs) and its own spec.
std::string sourceSignature(const Document& doc, const std::string& source)
{
    if (const ObjectId b = barsOf(doc, source)) {
        const Object* o = doc.find(b);
        return o ? "d|" + userString(*o, kBarsSigKey) + "|" + std::to_string(o->geometry ? o->geometry->DataCRC(0) : 0) : std::string();
    }
    if (const ObjectId b = patternBars(doc, source)) {
        const Object* o = doc.find(b);
        return o ? "p|" + userString(*o, kPatternSigKey) : std::string();
    }
    return {};
}

}  // namespace

SolidSource solidSource(const Document& doc, const std::string& name)
{
    SolidSource src;
    src.name = name;
    if (barsOf(doc, name)) {
        auto g = loadGraph(doc, name);
        if (!g) {
            src.why = "no tracery graph " + name;
            return src;
        }
        src.kind = "design";
        const Evaluation e = evaluate(*g);
        src.plane = g->plane;
        src.skeleton = skeletonOf(e);
        double w = 6;
        int layers = 1;
        if (const Item* it = g->item("w"); it && !it->args.empty()) w = std::atof(it->args[0].c_str());
        if (const Item* it = g->item("layers"); it && !it->args.empty()) layers = std::atoi(it->args[0].c_str());
        if (!(w > 0)) w = 6;
        src.halfWidths.assign(src.skeleton.size(), w / 2);
        src.layers = std::max(1, layers);
        if (src.skeleton.empty()) src.why = name + " has no centre lines";
        return src;
    }
    if (patternBars(doc, name)) {
        auto s = loadPattern(doc, name);
        if (!s) {
            src.why = "no tracery pattern " + name;
            return src;
        }
        src.kind = "pattern";
        std::string why;
        auto in = patternInputs(doc, *s, why);
        if (!in) {
            src.why = name + ": " + why;
            return src;
        }
        PatternResult R = buildPattern(*s, *in, doc.absoluteTolerance());
        if (!R.ok()) {
            src.why = name + ": " + R.why;
            return src;
        }
        if (R.solidSkeleton.empty() && !R.solidFlush) {
            src.why = name + " is rolled or unrolled (log-polar): its bars are bent curves; grow a solid from a rotation or wallpaper field";
            return src;
        }
        src.plane = s->plane;
        src.skeleton = R.solidSkeleton;
        src.halfWidths = R.solidHalfWidths;
        src.flush = R.solidFlush;
        src.faces = R.solidFaces;
        src.layers = R.layers;
        if (R.solidMorph) {
            src.morph = R.solidMorph;
            src.cuts = R.solidCuts;
            src.scale = R.solidScale;
            src.mapped = s->map;
        }
        if (src.skeleton.empty() && !src.flush) src.why = name + " has no centre lines";
        return src;
    }
    src.why = "no tracery design or pattern " + name;
    return src;
}

std::vector<std::string> solidNames(const Document& doc)
{
    std::vector<std::string> out;
    for (const auto& o : doc.objects()) {
        const std::string n = userString(o, kSolidKey);
        if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    }
    return out;
}

std::string nextSolidName(const Document& doc)
{
    const auto names = solidNames(doc);
    for (int i = 1;; ++i) {
        const std::string n = "Solid" + std::to_string(i);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

ObjectId solidObject(const Document& doc, const std::string& name)
{
    for (const auto& o : doc.objects())
        if (userString(o, kSolidKey) == name) return o.id;
    return 0;
}

std::optional<std::pair<std::string, SolidSpec>> loadSolid(const Document& doc, const std::string& name)
{
    const Object* o = doc.find(solidObject(doc, name));
    if (!o) return std::nullopt;
    auto v = json::parse(userString(*o, kSolidSpecKey));
    if (!v || !v->isObject()) return std::nullopt;
    std::string source;
    if (const json::Value* s = v->get("source"); s && s->isString()) source = s->s;
    auto spec = solidFromJson(*v, SolidSpec{}, nullptr);
    if (!spec) return std::nullopt;
    // a sweep saved before card 47G ran along the centre lines: it stays so
    if (!v->get("path")) spec->path = "centre";
    return std::make_pair(source, *spec);
}

SolidApplied applySolid(Document& doc, const std::string& name, const std::string& sourceName, const SolidSpec& s, const std::string& step)
{
    SolidApplied out;
    out.source = solidSource(doc, sourceName);
    if (!out.source.ok()) {
        out.summary = name + ": " + out.source.why + ".";
        return out;
    }
    out.result = growSolid(out.source, s, doc.absoluteTolerance());
    SolidResult& R = out.result;
    if (!R.ok()) {
        out.summary = name + ": " + R.why + ".";
        return out;
    }
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    const int layer = solidLayer(doc);
    const ON_Geometry& g = R.brep ? static_cast<const ON_Geometry&>(*R.brep) : static_cast<const ON_Geometry&>(*R.mesh);
    ObjectId id = solidObject(doc, name);
    if (id) {
        const Object* o = doc.find(id);
        // a brep and a mesh are different kinds: the object is made new when the kind changes
        const bool sameKind = o && o->geometry && ((ON_Brep::Cast(o->geometry.get()) != nullptr) == (R.brep != nullptr));
        if (sameKind) doc.replace(id, g);
        else {
            doc.remove(id);
            id = 0;
        }
    }
    if (!id) {
        id = doc.add(g, layer);
        if (id) doc.setObjectName(id, name + " (" + s.method + ")");
    }
    if (id) {
        json::Value spec = solidJson(s);
        spec.set("source", json::Value::string(sourceName));
        setStrings(doc, id, {{kSolidKey, name}, {kSolidSpecKey, json::write(spec)}, {kSolidSigKey, sourceSignature(doc, sourceName) + "#" + json::write(spec)}});
    }
    if (own) doc.endUndo();
    failedSigs().erase(name);
    out.id = id;
    out.ok = id != 0;
    out.summary = name + " from " + sourceName + ": " + R.summary + ".";
    return out;
}

bool deleteSolid(Document& doc, const std::string& name, const std::string& step)
{
    const ObjectId id = solidObject(doc, name);
    if (!id) return false;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    doc.remove(id);
    if (own) doc.endUndo();
    return true;
}

std::vector<std::string> followSolids(Document& doc)
{
    std::vector<std::string> said;
    for (const std::string& name : solidNames(doc)) {
        const ObjectId id = solidObject(doc, name);
        const Object* o = doc.find(id);
        if (!o) continue;
        auto ld = loadSolid(doc, name);
        if (!ld) continue;
        json::Value spec = solidJson(ld->second);
        spec.set("source", json::Value::string(ld->first));
        const std::string sig = sourceSignature(doc, ld->first) + "#" + json::write(spec);
        if (userString(*o, kSolidSigKey) == sig) continue;
        auto fs = failedSigs().find(name);
        if (fs != failedSigs().end() && fs->second == sig) continue;
        const SolidApplied a = applySolid(doc, name, ld->first, ld->second, "Tracery solid");
        if (!a.ok) {
            failedSigs()[name] = sig;
            said.push_back(a.summary + " It keeps its last shape.");
        } else
            said.push_back(name + " made again from " + ld->first + " (" + fixed(a.result.seconds, 2) + " s).");
    }
    return said;
}

namespace {

[[maybe_unused]] const bool kHooked = [] {
    addStepEndHook([](Document& doc) {
        if (solidNames(doc).empty()) return;
        // the sources first (their own hooks are idempotent: whatever they made again is not made twice)
        followDesigns(doc);
        for (const std::string& line : followPatterns(doc)) stepMessage(line);
        for (const std::string& line : followSolids(doc)) stepMessage(line);
    }, StepPass::TracerySolid);
    return true;
}();

}  // namespace

// ---------------------------------------------------------------- examples

std::vector<std::string> solidExampleNames() { return {"ring", "pendant", "panel"}; }

std::string solidExampleNote(const std::string& n)
{
    if (n == "ring") return "a band of cusped quatrefoil squares round a cylinder of 18 mm, rims on both edges, thickened 1.2 mm outwards in two steps";
    if (n == "pendant") return "seven roses of rotating petals (one in the middle, six round it) cut by a circle of 28 mm with a frame, grown as an SDF dome of 0.8 mm wire";
    if (n == "panel") return "a translational panel of cusped quatrefoils fading towards its edge, three stepped mouldings";
    return {};
}

std::string makeSolidExample(Document& doc, const std::string& raw, const ON_3dPoint& at, const std::string& step, std::string& why, SolidApplied* applied)
{
    const std::string name = lower(raw);
    const auto names = solidExampleNames();
    if (std::find(names.begin(), names.end(), name) == names.end()) {
        why = "no solid example " + raw + " (ring, pendant, panel)";
        return {};
    }
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    auto done = [&](const std::string& result) {
        if (own) doc.endUndo();
        return result;
    };
    auto design = [&](MotifSpec ms, const ON_3dVector& off) -> std::string {
        const std::string gname = nextDesignName(doc);
        auto g = motifGraph(ms, gname, &why);
        if (!g) return {};
        g->plane = ON_Plane(at + off, ON_3dVector::XAxis, ON_3dVector::YAxis);
        const DesignResult r = addDesign(doc, *g, step, false);
        if (!r.ok) why = "the cell could not be made: " + r.summary;
        return r.ok ? gname : std::string();
    };
    PatternSpec p;
    p.plane = ON_Plane(at, ON_3dVector::XAxis, ON_3dVector::YAxis);
    SolidSpec ss;
    if (name == "ring") {
        // squares of 6 mm round a cylinder of radius 9 (an 18 mm ring, size about 57), 8 mm wide band
        MotifSpec ms = *motifExample("panel");
        ms.size = 6;
        ms.bar = 0.8;
        ms.layers = 1;
        p.cell = design(ms, ON_3dVector(-30, 0, 0));
        p.field.symmetry = "wallpaper";
        p.field.group = "p1";
        p.field.ny = 1;
        p.plane = ON_Plane(at + ON_3dVector(-30, -30, 0), ON_3dVector::XAxis, ON_3dVector::YAxis);
        p.cut.frame = 1.0;
        ON_Cylinder cyl(ON_Circle(ON_Plane(at, ON_3dVector::ZAxis), 9), 8);
        std::unique_ptr<ON_Brep> cb(ON_BrepCylinder(cyl, false, false));
        p.surface = cb ? doc.add(*cb) : 0;
        p.map = "ring";
        p.skeleton = false;
        ss.method = "steps";
        ss.height = 1.2;
        ss.steps = 2;
    } else if (name == "pendant") {
        MotifSpec ms = *motifExample("rosette");
        // roses of radius 6: one in the middle, six round it touching (12 apart), the circle of 14 cutting through the
        // outer ones so their bars run into the frame
        ms.size = 6;
        ms.bar = 0.8;
        ms.layers = 1;
        p.cell = design(ms, ON_3dVector(-40, 0, 0));
        p.field.symmetry = "rotation";
        p.field.count = 6;
        p.field.rings = 1;
        p.field.spacing = 12;
        p.field.centre = true;
        p.bar = 0.8;
        p.boundary = doc.add(ON_ArcCurve(ON_Circle(p.plane, 14)));
        p.cut.mode = "frame";
        p.cut.frame = 1.6;
        ss.method = "sdf";
        ss.profile = "dome";
        // a plain mesh, its points on the exact distance and its normals from it: an SDF object is drawn from its sampled
        // field, whose trilinear gradient shades in stripes on wires this thin
        ss.output = "mesh";
        ss.height = 1.0;
    } else {  // panel
        MotifSpec ms = *motifExample("panel");
        p.cell = design(ms, ON_3dVector(-260, 150, 0));
        p.field.symmetry = "wallpaper";
        p.field.group = "p1";
        // 5 x 3 squares cut by a rectangle, the bars fading towards its edge (narrower than half dropped): the middle full,
        // the edge dissolving
        p.field.nx = 5, p.field.ny = 3;
        ON_Polyline pl;
        for (const ON_3dPoint& q : {ON_3dPoint(0, 0, 0), ON_3dPoint(500, 0, 0), ON_3dPoint(500, 300, 0), ON_3dPoint(0, 300, 0), ON_3dPoint(0, 0, 0)})
            pl.Append(at + ON_3dVector(q));
        p.boundary = doc.add(ON_PolylineCurve(pl));
        p.cut.mode = "fade";
        p.cut.fadeDistance = 120;
        p.cut.fadeMin = 0.5;
        p.bar = 10;
        ss.method = "steps";
        ss.steps = 3;
        ss.height = 12;
        ss.stepOuter = false;  // a panel set into a wall: its outer edge straight
    }
    if (p.cell.empty()) {
        if (why.empty()) why = "the cell could not be made";
        return done({});
    }
    const std::string pname = nextPatternName(doc);
    const PatternApplied a = applyPattern(doc, pname, p, step);
    if (!a.ok) {
        why = a.summary;
        return done({});
    }
    const std::string sname = nextSolidName(doc);
    SolidApplied sa = applySolid(doc, sname, pname, ss, step);
    if (!sa.ok) {
        why = sa.summary;
        return done({});
    }
    if (applied) *applied = std::move(sa);
    return done(sname);
}

// ---------------------------------------------------------------- run_code

json::Value solidCall(Document& doc, const std::string& op, const std::string& name0, const json::Value& data, std::string& why)
{
    using json::Value;
    const double mm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    auto resultJson = [&](const std::string& name, const SolidApplied& a) {
        Value o = Value::object();
        o.set("name", Value::string(name));
        o.set("id", Value::number(double(a.id)));
        o.set("source", Value::string(a.source.name));
        o.set("summary", Value::string(a.summary));
        o.set("closed", Value::boolean(a.result.closed));
        o.set("pieces", Value::number(a.result.pieces));
        o.set("volume", Value::number(a.result.volume));
        o.set("exact", Value::boolean(a.result.exact));
        o.set("seconds", Value::number(a.result.seconds));
        o.set("kind", Value::string(a.result.brep ? "polysurface" : "mesh"));
        return o;
    };
    if (op == "solids") {
        Value a = Value::array();
        for (const std::string& n : solidNames(doc)) {
            Value o = Value::object();
            o.set("name", Value::string(n));
            o.set("id", Value::number(double(solidObject(doc, n))));
            if (auto ld = loadSolid(doc, n)) {
                o.set("source", Value::string(ld->first));
                o.set("spec", solidJson(ld->second));
            }
            a.push(o);
        }
        return a;
    }
    if (op == "solid") {
        if (const json::Value* ex = data.get("example"); ex && ex->isString()) {
            ON_3dPoint at = ON_3dPoint::Origin;
            if (const json::Value* p = data.get("at"); p && p->isArray() && p->items.size() >= 2)
                at = ON_3dPoint(p->items[0].n, p->items[1].n, p->items.size() > 2 ? p->items[2].n : 0);
            SolidApplied a;
            const std::string n = makeSolidExample(doc, ex->s, at, "TracerySolid", why, &a);
            if (n.empty()) return Value();
            return resultJson(n, a);
        }
        std::string name = name0;
        std::string source;
        SolidSpec base;
        if (!name.empty())
            if (auto ld = loadSolid(doc, name)) source = ld->first, base = ld->second;
        if (const json::Value* s = data.get("source"); s && s->isString()) source = s->s;
        if (source.empty()) {
            why = "say which design or pattern the solid grows from (source)";
            return Value();
        }
        auto spec = solidFromJson(data, base, &why);
        if (!spec) return Value();
        if (name.empty()) name = nextSolidName(doc);
        const SolidApplied a = applySolid(doc, name, source, *spec, "TracerySolid");
        if (!a.ok) {
            why = a.summary;
            return Value();
        }
        return resultJson(name, a);
    }
    if (op == "deleteSolid") {
        if (!deleteSolid(doc, name0, "TracerySolid delete")) {
            why = "no tracery solid " + name0;
            return Value();
        }
        return Value::boolean(true);
    }
    if (op == "check" || op == "cutlines") {
        // the target: a solid (its source then), a design or a pattern
        std::string source = name0;
        const ON_Geometry* solid = nullptr;
        if (auto ld = loadSolid(doc, name0)) {
            source = ld->first;
            if (const Object* o = doc.find(solidObject(doc, name0))) solid = o->geometry.get();
        }
        const SolidSource src = solidSource(doc, source);
        if (!src.ok()) {
            why = src.why;
            return Value();
        }
        if (op == "cutlines") {
            std::string format = "svg";
            if (const json::Value* f = data.get("format"); f && f->isString()) format = lower(f->s);
            const std::string text = format == "dxf" ? cutLinesDxf(src) : cutLinesSvg(src, mm);
            Value o = Value::object();
            o.set("format", Value::string(format));
            o.set("text", Value::string(text));
            if (const json::Value* p = data.get("path"); p && p->isString()) {
                FILE* fp = std::fopen(p->s.c_str(), "wb");
                if (!fp) {
                    why = "cannot write " + p->s;
                    return Value();
                }
                std::fwrite(text.data(), 1, text.size(), fp);
                std::fclose(fp);
                o.set("path", Value::string(p->s));
            }
            return o;
        }
        CheckSpec cs;
        cs.unitsPerMm = mm;
        if (const json::Value* u = data.get("use"); u && u->isString()) cs.use = lower(u->s);
        if (const json::Value* m = data.get("metal"); m && m->isString()) cs.metal = lower(m->s);
        auto numv = [&](const char* k, double& out) {
            if (const json::Value* x = data.get(k); x && x->isNumber()) out = x->n;
        };
        numv("minWire", cs.minWire);
        numv("minHole", cs.minHole);
        numv("minRib", cs.minRib);
        numv("tool", cs.tool);
        if (cs.use != "jewellery" && cs.use != "jewelry" && cs.use != "panel") {
            why = "use: jewellery or panel";
            return Value();
        }
        if (metalDensity(cs.metal) <= 0) {
            why = "metal: silver, gold18, gold14, gold22, gold24, platinum, palladium, brass, bronze, titanium, steel or wax";
            return Value();
        }
        const CheckResult C = checkSource(src, cs, solid);
        Value o = Value::object();
        o.set("use", Value::string(cs.use == "panel" ? "panel" : "jewellery"));
        o.set("ok", Value::boolean(C.ok));
        o.set("summary", Value::string(C.summary));
        Value probs = Value::array();
        for (const std::string& p : C.problems) probs.push(Value::string(p));
        o.set("problems", probs);
        o.set("minWire", Value::number(C.minWire));
        o.set("minHole", Value::number(C.minHole));
        o.set("holes", Value::number(C.holes));
        o.set("smallHoles", Value::number(C.smallHoles));
        o.set("thinWires", Value::number(C.thinWires));
        o.set("sharpCusps", Value::number(C.sharpCusps));
        o.set("tightCorners", Value::number(C.tightCorners));
        o.set("pieces", Value::number(C.pieces));
        o.set("openRatio", Value::number(C.openRatio));
        o.set("barArea", Value::number(C.barArea));
        o.set("outerArea", Value::number(C.outerArea));
        o.set("cutLength", Value::number(C.cutLength));
        o.set("volume", Value::number(C.volume));
        o.set("weight", Value::number(C.weight));
        o.set("metal", Value::string(cs.metal));
        o.set("unitsPerMm", Value::number(mm));
        return o;
    }
    why = "unknown tracery solid call " + op;
    return Value();
}

}  // namespace dn::tracery

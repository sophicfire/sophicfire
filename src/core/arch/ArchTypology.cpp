// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65C: a style's type and scale (ArchTypology.h). Every layout works on the footprint's oriented box, turned so
// its "north" side is the one facing most nearly +Y, in metres; the rings and blocks are prisms of planar faces.
#include "core/arch/ArchTypology.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>

#include "core/FormStyle.h"
#include "core/UrbanPlan.h"
#include "core/arch/ArchFit.h"
#include "core/arch/MassForm.h"
#include "opennurbs.h"

namespace dn::arch::typology {

namespace {

using V2 = ON_2dPoint;
using Poly = std::vector<V2>;

double num(const Json& style, const char* field, double fallback) { return dn::style::number(style, "typology", field, fallback); }

std::string fmt(double v)
{
    char b[32];
    if (std::fabs(v - std::round(v)) < 0.05) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.1f", v);
    return b;
}

std::string nameOf(const Json& style) { return dn::style::text(style, "about", "name", style.str("id", "the style")); }
std::string nameZhOf(const Json& style) { return dn::style::text(style, "about", "name_zh", nameOf(style)); }

bool courtType(const std::string& p) { return p != "single" && p != "staggered" && p != "point" && p != "row"; }

// The heights Building Rules uses for the style (metres): ground, typical, top.
void heights(const Json& style, const Spec& t, double& hg, double& ht, double& htop)
{
    ht = t.storeyHeight > 0 ? t.storeyHeight : dn::style::number(style, "proportion", "typical_height", 3.3);
    hg = t.groundHeight > 0 ? t.groundHeight : dn::style::number(style, "proportion", "ground_height", std::max(ht, 3.6));
    htop = t.topHeight > 0 ? t.topHeight : dn::style::number(style, "proportion", "top_height", ht);
    ht = std::max(ht, 2.2), hg = std::max(hg, 2.2), htop = std::max(htop, 2.2);
}

// A mass's height (metres) that Building Rules makes n storeys of.
double heightFor(const Json& style, const Spec& t, int n)
{
    double hg, ht, htop;
    heights(style, t, hg, ht, htop);
    if (n <= 1) return hg;
    return hg + (n - 2) * ht + htop;
}

// The foot of a mass: its outline's points (model units), its foot's height and its height.
struct Foot {
    bool ok = false;
    std::string why;
    std::vector<V2> pts;
    bool hole = false;
    double z0 = 0, height = 0;
};

Foot footOf(const ON_Geometry& g, double tol)
{
    Foot f;
    dn::arch::mass::Request rq;
    if (!dn::arch::mass::planFromGeometry(g, tol, rq, f.why)) return f;
    ON_BoundingBox bb;
    if (!g.GetBoundingBox(bb, false) || !bb.IsValid()) return f.why = "no box", f;
    f.z0 = bb.m_min.z, f.height = bb.m_max.z - bb.m_min.z;
    if (rq.curves.empty()) return f.why = "no outline at its foot", f;
    const ON_Curve& c = *rq.curves.front();
    const ON_Interval d = c.Domain();
    for (int k = 0; k < 256; ++k) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(k / 256.0));
        f.pts.push_back(V2(p.x, p.y));
    }
    f.hole = rq.curves.size() > 1;
    f.ok = true;
    return f;
}

// The footprint's frame: centre, x and y axes (y the side facing most nearly +Y), half sizes along them (model units).
struct Frame {
    V2 c;
    ON_2dVector x{1, 0}, y{0, 1};
    double hx = 0, hy = 0;
};

Frame frameOf(const std::vector<V2>& pts)
{
    const dn::urban::Obb o = dn::urban::orientedBox(pts);
    Frame f;
    f.c = o.c;
    const ON_2dVector a = o.u, b(-o.u.y, o.u.x);
    // Candidates for "north": +a, -a, +b, -b; take the one nearest +Y.
    struct Cand {
        ON_2dVector y;
        double hy, hx;
    };
    const Cand cs[4] = {{a, o.hu, o.hv}, {-a, o.hu, o.hv}, {b, o.hv, o.hu}, {-b, o.hv, o.hu}};
    int best = 0;
    for (int i = 1; i < 4; ++i)
        if (cs[i].y.y > cs[best].y.y + 1e-9) best = i;
    f.y = cs[best].y;
    f.x = ON_2dVector(f.y.y, -f.y.x);  // right-handed: x to the east of y
    f.hy = cs[best].hy, f.hx = cs[best].hx;
    return f;
}

Poly rect(double x0, double y0, double x1, double y1) { return {V2(x0, y0), V2(x1, y0), V2(x1, y1), V2(x0, y1)}; }

double signedArea(const Poly& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
    return a / 2;
}

// A level polygon with holes (local metres) made a closed prism in model units: local (x, y) -> c + x X + y Y.
std::shared_ptr<ON_Brep> prism(const Frame& fr, double u, Poly outer, std::vector<Poly> holes, double z0, double h)
{
    auto toWorld = [&](const V2& p) {
        const ON_2dPoint w = fr.c + fr.x * (p.x * u) + fr.y * (p.y * u);
        return ON_3dPoint(w.x, w.y, z0);
    };
    // Each side a line of its own (a polyline would make one creased edge, its corners lost when the plan is sampled).
    auto curves = [&](Poly p, bool ccw, ON_SimpleArray<ON_Curve*>& out) {
        if ((signedArea(p) > 0) != ccw) std::reverse(p.begin(), p.end());
        for (size_t i = 0; i < p.size(); ++i) out.Append(new ON_LineCurve(toWorld(p[i]), toWorld(p[(i + 1) % p.size()])));
    };
    ON_SimpleArray<ON_Curve*> boundary;
    curves(outer, true, boundary);
    std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(ON_Plane(ON_3dPoint(0, 0, z0), ON_3dVector::ZAxis), boundary, false));
    if (!b || b->m_F.Count() != 1) {
        if (!b)
            for (int i = 0; i < boundary.Count(); ++i) delete boundary[i];
        return nullptr;
    }
    for (const Poly& hp : holes) {
        ON_SimpleArray<ON_Curve*> hc;
        curves(hp, false, hc);
        if (!b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, hc, false)) return nullptr;
    }
    ON_LineCurve path(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, h));
    if (!ON_BrepExtrudeFace(*b, 0, path, true)) return nullptr;
    if (!b->IsSolid()) return nullptr;
    if (b->SolidOrientation() < 0) b->Flip();
    b->Compact();
    return std::shared_ptr<ON_Brep>(b.release());
}

// A rectangle split into k courts along its longer side by cross ranges `r` deep; `weights` the courts' shares of the length.
std::vector<Poly> courtsIn(double x0, double y0, double x1, double y1, double r, int k, const std::vector<double>& weights)
{
    std::vector<Poly> out;
    const bool alongX = (x1 - x0) >= (y1 - y0);
    const double len = (alongX ? x1 - x0 : y1 - y0) - (k - 1) * r;
    double total = 0;
    for (int i = 0; i < k; ++i) total += i < int(weights.size()) ? weights[size_t(i)] : 1;
    double at = alongX ? x0 : y0;
    for (int i = 0; i < k; ++i) {
        const double l = len * (i < int(weights.size()) ? weights[size_t(i)] : 1) / total;
        out.push_back(alongX ? rect(at, y0, at + l, y1) : rect(x0, at, x1, at + l));
        at += l + r;
    }
    return out;
}

// How many courts fit one behind the other along a ring's long inside (each at least `minLen` long, cross ranges `r`).
int courtsFor(const Spec& t, double inLong, double inShort, double r, double minLen)
{
    if (t.courts > 0) return std::max(1, std::min(t.courts, int((inLong + r) / (minLen + r))));
    int k = inLong >= 1.7 * inShort ? 2 : 1;
    if (inLong >= 2.6 * inShort) k = 3;
    return std::max(1, std::min(k, int((inLong + r) / (minLen + r))));
}

// Card 65E-1: the row type (shophouses, canal houses): narrow houses side by side along the footprint's long side (the
// street), each frontage between size_min and size_max, ring_depth deep; a second row backing onto the first's yards when
// the plot is deep enough for both. Storeys go n, n+1, n, n-1 along the row (inside the type's range) so each house reads.
// Rectangles in the frame (x east-west over W, y north-south over D), metres.
struct RowHouse {
    double x0, y0, x1, y1;
    int storeys;
};
std::vector<RowHouse> rowLayout(const Spec& t, double W, double D, int n)
{
    const double lo = t.sizeMin > 0 ? t.sizeMin : 4, hi = std::max(lo, t.sizeMax > 0 ? t.sizeMax : 7);
    const bool alongX = W >= D;
    const double L = alongX ? W : D, A = alongX ? D : W;  // along the street, across it
    int k = std::max(1, int(std::ceil(L / hi - 1e-9)));
    if (L / k < lo && k > 1) k = std::max(1, int(std::floor(L / lo)));
    k = std::min(k, 24);
    const double w = L / k;
    const double d = std::min(A, t.ringDepth > 0 ? t.ringDepth : std::max(2 * w, 10.0));
    const int rows = A >= 2 * d + 4 ? 2 : 1;
    const int lowest = std::max(1, t.storeysMin > 0 ? t.storeysMin : n - 1);
    const int highest = std::max(lowest, t.storeysMax > 0 ? t.storeysMax : n + 1);
    static const int step[4] = {0, 1, 0, -1};
    std::vector<RowHouse> out;
    for (int r = 0; r < rows; ++r)
        for (int i = 0; i < k; ++i) {
            const double a0 = -L / 2 + i * w, a1 = a0 + w;
            const double c0 = r == 0 ? -A / 2 : A / 2 - d, c1 = c0 + d;  // the first row on the south (front) edge
            const int s = std::clamp(n + step[(i + 2 * r) % 4], lowest, highest);
            out.push_back(alongX ? RowHouse{a0, c0, a1, c1, s} : RowHouse{c0, a0, c1, a1, s});
        }
    return out;
}

// The ring depth for a court share s on a w x d rectangle (one court).
double ringFor(double w, double d, double s)
{
    s = std::clamp(s, 0.02, 0.85);
    const double b = 2 * (w + d), disc = b * b - 16 * w * d * (1 - s);
    return disc > 0 ? (b - std::sqrt(disc)) / 8 : std::min(w, d) / 4;
}

}  // namespace

const std::vector<std::string>& planTypes()
{
    static const std::vector<std::string> v = {"single", "courtyard", "siheyuan", "round", "gallery", "skywell", "fortress", "staggered", "point",
                                               "row"};  // card 65E-1
    return v;
}

std::string planTypeZh(const std::string& p)
{
    if (p == "single") return "单栋";
    if (p == "courtyard") return "围合院落";
    if (p == "siheyuan") return "四合院";
    if (p == "round") return "圆形土楼";
    if (p == "gallery") return "廊院";
    if (p == "skywell") return "天井院";
    if (p == "fortress") return "方围屋";
    if (p == "staggered") return "雁行错落";
    if (p == "point") return "点式塔";
    if (p == "row") return "联排";
    return p;
}

Spec read(const Json& style)
{
    Spec t;
    const Json* l = dn::style::layerOf(style, "typology");
    if (!l || !l->isObject() || l->fields.empty()) return t;
    t.has = true;
    t.plan = l->str("plan", "single");
    t.storeys = int(std::lround(num(style, "storeys", 0)));
    t.storeysMin = int(std::lround(num(style, "storeys_min", t.storeys)));
    t.storeysMax = int(std::lround(num(style, "storeys_max", t.storeys)));
    if (t.storeys <= 0 && t.storeysMin > 0) t.storeys = t.storeysMin;
    if (t.storeysMax > 0 && t.storeysMax < t.storeysMin) std::swap(t.storeysMax, t.storeysMin);
    t.storeyHeight = num(style, "storey_height", 0);
    t.groundHeight = t.topHeight = t.storeyHeight;  // one height for every storey when the type gives it
    t.courtShare = num(style, "court_share", 0);
    t.ringDepth = num(style, "ring_depth", 0);
    t.gallery = num(style, "gallery", 0);
    t.courts = int(std::lround(num(style, "courts", 0)));
    t.sizeMin = num(style, "size_min", 0);
    t.sizeMax = num(style, "size_max", 0);
    t.note = l->str("what");
    t.noteZh = l->str("what_zh");
    return t;
}

MassShape shapeOf(const ON_Geometry& mass, double u, double tol)
{
    MassShape s;
    const Foot f = footOf(mass, tol);
    if (!f.ok || f.pts.size() < 3) return s;
    const Frame fr = frameOf(f.pts);
    s.width = 2 * std::max(fr.hx, fr.hy) / u;
    s.depth = 2 * std::min(fr.hx, fr.hy) / u;
    s.height = f.height / u;
    s.hasCourt = f.hole;
    s.ok = true;
    return s;
}

int storeysFor(const Json& style, const Spec& t, double H)
{
    double hg, ht, htop;
    heights(style, t, hg, ht, htop);
    return std::max(1, 1 + int(std::lround((H - hg - htop) / ht)) + 1);
}

Judgement judge(const Json& style, const MassShape& m)
{
    Judgement j;
    const Spec t = read(style);
    if (!t.has || !m.ok) return j;
    j.storeys = storeysFor(style, t, m.height);
    const std::string name = nameOf(style), zh = nameZhOf(style);
    const std::string what = t.note.empty() ? "a " + t.plan + " type" : t.note;
    const std::string whatZh = t.noteZh.empty() ? planTypeZh(t.plan) : t.noteZh;
    const int lo = t.storeysMin > 0 ? t.storeysMin : t.storeys, hi = t.storeysMax > 0 ? t.storeysMax : t.storeys;
    const std::string range = lo == hi ? std::to_string(lo) : std::to_string(lo) + "-" + std::to_string(hi);
    if ((lo > 0 && j.storeys < lo) || (hi > 0 && j.storeys > hi)) {
        j.poor = true;
        j.en.push_back(name + " is " + what + " (" + range + (hi == 1 ? " storey" : " storeys") + "); this mass is " + fmt(m.height) + " m high, about " +
                       std::to_string(j.storeys) + (j.storeys == 1 ? " storey." : " storeys."));
        j.zh.push_back(zh + "是" + whatZh + "（" + range + " 层）；这个体块高 " + fmt(m.height) + " 米、约 " + std::to_string(j.storeys) + " 层。");
    }
    if (t.plan != "row" && t.sizeMin > 0 && m.depth < t.sizeMin) {  // card 65E-1: a row's sizes are one house's frontage
        j.poor = true;
        const std::string court = courtType(t.plan) ? (", too small for its court" + std::string(t.plan == "round" ? " ring" : "")) : std::string();
        j.en.push_back("The mass is " + fmt(m.width) + " x " + fmt(m.depth) + " m" + court + " (the type wants " + fmt(t.sizeMin) + " m or more across).");
        j.zh.push_back("这个体块 " + fmt(m.width) + " × " + fmt(m.depth) + " 米" + (courtType(t.plan) ? "，放不下院子" : "") + "（这种类型至少要 " + fmt(t.sizeMin) +
                       " 米宽）。");
    }
    if (t.plan != "row" && t.sizeMax > 0 && m.width > 1.5 * t.sizeMax) {
        j.poor = true;
        j.en.push_back("The mass is " + fmt(m.width) + " m long; one " + name + " is at most about " + fmt(t.sizeMax) + " m.");
        j.zh.push_back("这个体块长 " + fmt(m.width) + " 米；一座" + zh + "最多约 " + fmt(t.sizeMax) + " 米。");
    }
    if (j.poor) {
        j.en.push_back("Typology=Regroup lays the footprint out as " + what + "; Keep leaves the mass as it is.");
        j.zh.push_back("选“按风格重组”会在占地里按" + whatZh + "重新排；“保持”不动体块。");
    }
    return j;
}

Judgement judge(const Json& style, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double u, double tol)
{
    Judgement out;
    int poor = 0;
    for (const auto& g : masses) {
        if (!g) continue;
        const Judgement j = judge(style, shapeOf(*g, u, tol));
        if (!j.poor) continue;
        if (++poor == 1) out = j;
    }
    if (poor > 1) {
        out.en.insert(out.en.begin(), std::to_string(poor) + " of the masses do not suit the type; the first:");
        out.zh.insert(out.zh.begin(), "有 " + std::to_string(poor) + " 个体块不合这种类型，第一个：");
    }
    return out;
}

Regrouped regroup(const Json& styleIn, const ON_Geometry& mass, double u, double tol)
{
    Regrouped R;
    R.style = styleIn;
    const Spec t = read(styleIn);
    if (!t.has) return R.why = nameOf(styleIn) + " has no typology layer (it keeps the mass)", R;
    const Foot foot = footOf(mass, tol);
    if (!foot.ok) return R.why = "the mass: " + foot.why, R;
    const Frame fr = frameOf(foot.pts);
    const double W = 2 * fr.hx / u, D = 2 * fr.hy / u;  // metres, x east-west, y north-south
    int n = t.storeys > 0 ? t.storeys : storeysFor(styleIn, t, foot.height / u);
    if (t.storeysMin > 0) n = std::max(n, t.storeysMin);
    if (t.storeysMax > 0) n = std::min(n, t.storeysMax);
    n = std::max(1, n);
    R.storeys = n;
    const double H = heightFor(styleIn, t, n);
    const double z0 = foot.z0;
    const double cap = t.sizeMax > 0 ? t.sizeMax : 1e9;
    std::string what, whatZh;
    char buf[256];

    // The style as the layout wants it: no court carved again (the masses have theirs), the gallery if the type has one.
    Json style = styleIn;
    {
        Json plan = style.get("plan") && style.get("plan")->isObject() ? *style.get("plan") : Json::object();
        plan.set("type", Json::string(courtType(t.plan) ? "courtyard" : "auto"));
        style.set("plan", plan);
        if (const Json* ms = style.get("massing"); ms && ms->isObject())
            if (const Json* ops = ms->get("ops"); ops && ops->isArray()) {
                Json keep = Json::array();
                for (const Json& o : ops->items)
                    if (o.str("op") != "courtyard") keep.push(o);
                Json m2 = *ms;
                m2.set("ops", keep);
                style.set("massing", m2);
            }
        if (t.storeyHeight > 0) {
            Json pr = style.get("proportion") && style.get("proportion")->isObject() ? *style.get("proportion") : Json::object();
            for (const char* f : {"ground_height", "typical_height", "top_height"}) pr.set(f, Json::number(t.storeyHeight));
            style.set("proportion", pr);
        }
        if (t.gallery > 0 && (t.plan == "gallery" || t.plan == "staggered")) {
            Json el = style.get("elements") && style.get("elements")->isObject() ? *style.get("elements") : Json::object();
            el.set("colonnade", Json::string(t.plan == "gallery" ? "court" : "all"));
            el.set("colonnade_depth", Json::number(t.gallery));
            el.set("colonnade_storeys", Json::number(1));
            style.set("elements", el);
        }
    }

    auto add = [&](const Poly& outer, const std::vector<Poly>& holes, double h) {
        auto b = prism(fr, u, outer, holes, z0, h * u);
        if (b) R.masses.push_back(b);
        return b != nullptr;
    };
    // A block (or a few in a row) no larger than the type's: tiles of the footprint with lanes between.
    auto tiles = [&](double lane, double tol125) {
        std::vector<std::array<double, 4>> out;
        const int nx = W > tol125 * cap ? std::min(3, int(std::ceil((W + lane) / (cap + lane)))) : 1;
        const int ny = D > tol125 * cap ? std::min(3, int(std::ceil((D + lane) / (cap + lane)))) : 1;
        const double tw = std::min(cap, (W - (nx - 1) * lane) / nx), td = std::min(cap, (D - (ny - 1) * lane) / ny);
        const double ox = -(nx * tw + (nx - 1) * lane) / 2, oy = -(ny * td + (ny - 1) * lane) / 2;
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const double x0 = ox + i * (tw + lane), y0 = oy + j * (td + lane);
                out.push_back({x0, y0, x0 + tw, y0 + td});
            }
        return out;
    };
    const double share = t.courtShare > 0 ? t.courtShare : 0.3;
    const std::string& p = t.plan;
    if (p == "single" || p == "point") {
        if (p == "point") {
            const double s = std::min({W, D, cap});
            add(rect(-s / 2, -s / 2, s / 2, s / 2), {}, H);
            std::snprintf(buf, sizeof buf, "a point block %s x %s m, %d storeys", fmt(s).c_str(), fmt(s).c_str(), n);
            what = buf;
            whatZh = "点式塔 " + fmt(s) + " × " + fmt(s) + " 米、" + std::to_string(n) + " 层";
        } else {
            const auto ts = tiles(4, 1.25);
            for (const auto& r : ts) add(rect(r[0], r[1], r[2], r[3]), {}, H);
            std::snprintf(buf, sizeof buf, "%zu block%s of %d storey%s, %s x %s m", ts.size(), ts.size() == 1 ? "" : "s", n, n == 1 ? "" : "s",
                          fmt(ts[0][2] - ts[0][0]).c_str(), fmt(ts[0][3] - ts[0][1]).c_str());
            what = buf;
            whatZh = std::to_string(ts.size()) + " 栋 " + std::to_string(n) + " 层的楼，各 " + fmt(ts[0][2] - ts[0][0]) + " × " + fmt(ts[0][3] - ts[0][1]) + " 米";
        }
    } else if (p == "row") {
        const auto hs = rowLayout(t, W, D, n);
        int smin = 1000, smax = 0;
        for (const auto& h : hs) {
            add(rect(h.x0, h.y0, h.x1, h.y1), {}, heightFor(styleIn, t, h.storeys));
            smin = std::min(smin, h.storeys), smax = std::max(smax, h.storeys);
        }
        const double hw = std::min(hs[0].x1 - hs[0].x0, hs[0].y1 - hs[0].y0), hd = std::max(hs[0].x1 - hs[0].x0, hs[0].y1 - hs[0].y0);
        const std::string range = smin == smax ? std::to_string(smin) : std::to_string(smin) + "-" + std::to_string(smax);
        std::snprintf(buf, sizeof buf, "a row of %zu narrow houses of %s storeys, %s x %s m each", hs.size(), range.c_str(), fmt(hw).c_str(), fmt(hd).c_str());
        what = buf;
        whatZh = std::to_string(hs.size()) + " 栋窄的联排房子，" + range + " 层，每栋 " + fmt(hw) + " × " + fmt(hd) + " 米";
    } else if (p == "skywell") {
        // Compact houses, each round one small, deep court in front of its main hall; a lane between houses.
        const auto ts = tiles(3, 1.25);
        for (const auto& r : ts) {
            const double w = r[2] - r[0], d = r[3] - r[1], cx = (r[0] + r[2]) / 2, cy = (r[1] + r[3]) / 2;
            const double cw = std::clamp(std::sqrt(share * w * d * 1.6), 3.2, std::max(3.2, w - 5)), cd = std::clamp(share * w * d / cw, 2.8, std::max(2.8, d - 6));
            const double yc = cy - 0.12 * d;
            std::vector<Poly> holes;
            if (w >= cw + 4 && d >= cd + 5) holes.push_back(rect(cx - cw / 2, yc - cd / 2, cx + cw / 2, yc + cd / 2));
            if (add(rect(r[0], r[1], r[2], r[3]), holes, H)) R.courts += int(holes.size());
        }
        std::snprintf(buf, sizeof buf, "%zu house%s of %d storey%s round a sky-well each, %s x %s m", ts.size(), ts.size() == 1 ? "" : "s", n, n == 1 ? "" : "s",
                      fmt(ts[0][2] - ts[0][0]).c_str(), fmt(ts[0][3] - ts[0][1]).c_str());
        what = buf;
        whatZh = std::to_string(ts.size()) + " 座 " + std::to_string(n) + " 层的天井院，各 " + fmt(ts[0][2] - ts[0][0]) + " × " + fmt(ts[0][3] - ts[0][1]) + " 米";
    } else if (p == "round") {
        // A round ring: the largest circle in the footprint, the ring as deep as the court share asks.
        const double Rr = std::min({W, D, cap}) / 2;
        double r = t.ringDepth > 0 ? std::min(t.ringDepth, 0.45 * Rr) : Rr * (1 - std::sqrt(std::clamp(share, 0.05, 0.8)));
        r = std::clamp(r, std::min(4.0, 0.4 * Rr), 0.6 * Rr);
        // Card 74G: one facet a bay (about 3.6 m of the outer wall, room for a window in each), at least 36: a large ring
        // no longer a polygon of 36 long sides.
        const int seg = std::clamp(int(std::lround(2 * ON_PI * Rr / 3.6)), 36, 120);
        Poly outer, inner;
        for (int i = 0; i < seg; ++i) {
            const double a = 2 * ON_PI * i / seg;
            outer.push_back(V2(Rr * std::cos(a), Rr * std::sin(a)));
            inner.push_back(V2((Rr - r) * std::cos(a), (Rr - r) * std::sin(a)));
        }
        if (add(outer, {inner}, H)) R.courts = 1;
        std::snprintf(buf, sizeof buf, "a round ring %s m across, %s m deep, %d storeys round a court %s m across", fmt(2 * Rr).c_str(), fmt(r).c_str(), n,
                      fmt(2 * (Rr - r)).c_str());
        what = buf;
        whatZh = "直径 " + fmt(2 * Rr) + " 米的圆环，环深 " + fmt(r) + " 米、" + std::to_string(n) + " 层，围着直径 " + fmt(2 * (Rr - r)) + " 米的院子";
    } else if (p == "staggered") {
        // Blocks stepping diagonally (a flight of geese): each no larger than the type's, overlapping at a corner.
        const int k = W > 1.3 * cap || D > 1.3 * 0.75 * cap ? 3 : 2;
        const double wb = std::min(cap, W / (1 + 0.6 * (k - 1))), db = std::min(cap * 0.75, D / (1 + 0.5 * (k - 1)));
        const double sx = 0.6 * wb, sy = 0.5 * db;
        const double tw = wb + (k - 1) * sx, td = db + (k - 1) * sy;
        const double X = -tw / 2, Y = -td / 2;
        Poly poly;
        auto xi = [&](int i) { return X + i * sx; };
        auto yi = [&](int i) { return Y + i * sy; };
        poly.push_back(V2(xi(0), yi(0)));
        for (int i = 0; i + 1 < k; ++i) poly.push_back(V2(xi(i) + wb, yi(i))), poly.push_back(V2(xi(i) + wb, yi(i + 1)));
        poly.push_back(V2(xi(k - 1) + wb, yi(k - 1)));
        poly.push_back(V2(xi(k - 1) + wb, yi(k - 1) + db));
        for (int i = k - 1; i >= 1; --i) poly.push_back(V2(xi(i), yi(i) + db)), poly.push_back(V2(xi(i), yi(i - 1) + db));
        poly.push_back(V2(xi(0), yi(0) + db));
        add(poly, {}, H);
        std::snprintf(buf, sizeof buf, "%d blocks of %d storey%s, %s x %s m each, stepping diagonally", k, n, n == 1 ? "" : "s", fmt(wb).c_str(), fmt(db).c_str());
        what = buf;
        whatZh = std::to_string(k) + " 栋 " + std::to_string(n) + " 层的屋子，各 " + fmt(wb) + " × " + fmt(db) + " 米，斜着错开（雁行）";
    } else {
        // Rings round courts: courtyard, siheyuan, gallery, fortress.
        double w = std::min(W, cap), d = std::min(D, cap);
        double towerHalf = 0;
        if (p == "fortress") {
            towerHalf = std::clamp(0.09 * std::min(w, d), 2.0, 3.5);
            w -= 2 * towerHalf, d -= 2 * towerHalf;  // the towers stand out over the corners
        }
        double r = t.ringDepth > 0 ? t.ringDepth : ringFor(w, d, share);
        const double minCourt = p == "siheyuan" ? 6 : 4;
        r = std::min(r, 0.5 * (std::min(w, d) - minCourt));
        if (r < 2.5) {
            // Too small for a ring round a court: one block of the type's storeys.
            add(rect(-w / 2, -d / 2, w / 2, d / 2), {}, H);
            std::snprintf(buf, sizeof buf, "one block of %d storey%s, %s x %s m (too small for a court)", n, n == 1 ? "" : "s", fmt(w).c_str(), fmt(d).c_str());
            what = buf;
            whatZh = std::to_string(n) + " 层的一栋，" + fmt(w) + " × " + fmt(d) + " 米（放不下院子）";
        } else if (p == "siheyuan") {
            // Card 65F: separate halls round the court, one building of several masses (BuildingShape.h's group): the
            // main hall to the north deepest and full width, the south row shallower with the gate house at its east end,
            // side halls set in a step from the outer line; a gap at each corner of the court (the style's group says
            // what closes them: covered walks, a wall round it). On a deep plot a cross hall makes two courts.
            const double dn = std::min(1.15 * r, 0.3 * d), ds = 0.85 * r, dw = 0.85 * r, e = std::min(1.5, 0.2 * r);
            const double g = std::clamp(0.5 * r, 2.5, 4.5), gw = std::clamp(0.16 * w, 3.6, 5.4);
            const double x0 = -w / 2, x1 = w / 2, y0 = -d / 2, y1 = d / 2;
            const double cx0 = x0 + e + dw, cx1 = x1 - e - dw, cy0 = y0 + ds, cy1 = y1 - dn;
            const int k = t.courts > 0 ? std::min(t.courts, 2) : (cy1 - cy0 >= 1.5 * (cx1 - cx0) && cy1 - cy0 >= 2 * minCourt + 0.7 * r + 2 * g ? 2 : 1);
            auto hall = [&](const Poly& pl, const char* role) {
                if (add(pl, {}, H)) R.roles.push_back(role);
            };
            hall(rect(x0, y1 - dn, x1, y1), "main");
            if (x1 - gw - g - x0 >= 4) hall(rect(x0, y0, x1 - gw - g, y0 + ds), "");
            hall(rect(x1 - gw, y0, x1, y0 + std::max(0.8 * ds, std::min(ds, 5.0))), "gate");
            if (cy1 - g - (cy0 + g) >= 3) {
                hall(rect(x0 + e, cy0 + g, x0 + e + dw, cy1 - g), "");
                hall(rect(x1 - e - dw, cy0 + g, x1 - e, cy1 - g), "");
            }
            if (k == 2 && cx1 - cx0 - 2 * g >= 4) {
                const double ym = cy0 + 0.42 * (cy1 - cy0), hd = 0.35 * r;
                hall(rect(cx0 + g, ym - hd, cx1 - g, ym + hd), "");
            }
            R.courts = k;
            Json plan = style.get("plan") && style.get("plan")->isObject() ? *style.get("plan") : Json::object();
            plan.set("type", Json::string("auto"));  // the halls are solid: no court carved in each
            style.set("plan", plan);
            std::snprintf(buf, sizeof buf, "%zu separate one-storey halls round %d court%s, %s x %s m (main hall to the north, gate house at the south-east)",
                          R.masses.size(), k, k == 1 ? "" : "s", fmt(w).c_str(), fmt(d).c_str());
            what = buf;
            whatZh = fmt(w) + " × " + fmt(d) + " 米，" + std::to_string(R.masses.size()) + " 座分开的一层房子围着 " + std::to_string(k) + " 进院子（北面正房，东南角大门）";
        } else {
            const double x0 = -w / 2, x1 = w / 2, y0 = -d / 2, y1 = d / 2;
            const double inL = std::max(w, d) - 2 * r, inS = std::min(w, d) - 2 * r;
            const int k = courtsFor(t, inL, inS, r, minCourt);
            std::vector<double> weights;
            if (p == "gallery" && k == 2) weights = {0.42, 0.58};  // a smaller first court, a larger one behind
            const std::vector<Poly> holes = courtsIn(x0 + r, y0 + r, x1 - r, y1 - r, r, k, weights);
            Poly outer = rect(x0, y0, x1, y1);
            if (p == "fortress") {
                const double a = towerHalf;
                outer = {V2(x0 + a, y0), V2(x1 - a, y0), V2(x1 - a, y0 + a), V2(x1, y0 + a), V2(x1, y1 - a), V2(x1 - a, y1 - a),
                         V2(x1 - a, y1), V2(x0 + a, y1), V2(x0 + a, y1 - a), V2(x0, y1 - a), V2(x0, y0 + a), V2(x0 + a, y0 + a)};
            }
            if (add(outer, holes, H)) R.courts = int(holes.size());
            if (p == "fortress") {
                const double Ht = heightFor(styleIn, t, n + 1);
                for (const V2& c : {V2(x0, y0), V2(x1, y0), V2(x1, y1), V2(x0, y1)}) add(rect(c.x - towerHalf, c.y - towerHalf, c.x + towerHalf, c.y + towerHalf), {}, Ht);
            }
            const char* kind = p == "gallery" ? "with a gallery round each court" : p == "fortress" ? "with a tower a storey higher at each corner" : "";
            std::snprintf(buf, sizeof buf, "a ring %s x %s m, %s m deep, %d storey%s, %d court%s %s", fmt(w).c_str(), fmt(d).c_str(), fmt(r).c_str(), n, n == 1 ? "" : "s",
                          int(holes.size()), holes.size() == 1 ? "" : "s", kind);
            what = buf;
            while (!what.empty() && what.back() == ' ') what.pop_back();
            whatZh = fmt(w) + " × " + fmt(d) + " 米的围合，进深 " + fmt(r) + " 米、" + std::to_string(n) + " 层，" + std::to_string(holes.size()) + " 进院子" +
                     (p == "gallery" ? "，院子四周有廊" : p == "fortress" ? "，四角各一座高一层的角楼" : "");
        }
    }
    if (R.masses.empty()) return R.why = "the layout made no solid (" + what + ")", R;
    R.style = style;
    R.said = what;
    R.saidZh = whatZh;
    R.ok = true;
    return R;
}

Regrouped regroup(const Json& style, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double u, double tol)
{
    Regrouped all;
    all.style = style;
    std::vector<std::string> said, saidZh;
    for (const auto& g : masses) {
        if (!g) continue;
        Regrouped r = regroup(style, *g, u, tol);
        if (!r.ok) return r;
        all.masses.insert(all.masses.end(), r.masses.begin(), r.masses.end());
        // Card 65F: each original's masses one group when the layout gave them roles (the halls of one siheyuan).
        for (size_t k = 0; k < r.masses.size(); ++k) {
            all.roles.push_back(k < r.roles.size() ? r.roles[k] : std::string());
            all.groups.push_back(r.roles.empty() ? -1 : int(said.size()));
        }
        all.style = r.style;
        all.courts += r.courts;
        all.storeys = std::max(all.storeys, r.storeys);
        said.push_back(r.said), saidZh.push_back(r.saidZh);
    }
    if (all.masses.empty()) return all.why = "no masses to lay out", all;
    for (size_t i = 0; i < said.size(); ++i) {
        all.said += (i ? "; " : "") + said[i];
        all.saidZh += (i ? "；" : "") + saidZh[i];
    }
    all.ok = true;
    return all;
}

// ---- the type's measures (on core/arch/ArchFit.h's plan view)

namespace {

using fit::PlanView;

// The courts big enough to count (at least 4 m2).
std::vector<int> realCourts(const PlanView& v)
{
    std::vector<int> out;
    for (size_t i = 0; i < v.courtArea.size(); ++i)
        if (v.courtArea[i] >= 4.0) out.push_back(int(i));
    return out;
}

double eaveOf(const PlanView& v, bool& ok)
{
    std::vector<std::pair<double, double>> t = v.roofFeet;
    ok = !t.empty();
    if (!ok) return 0;
    std::sort(t.begin(), t.end());
    double total = 0;
    for (const auto& x : t) total += x.second;
    double acc = 0;
    for (const auto& x : t) {
        acc += x.second;
        if (acc >= total / 2) return x.first;
    }
    return t.back().first;
}

std::once_flag g_registered;

}  // namespace

void registerMeasures()
{
    std::call_once(g_registered, [] {
        fit::addMeasure("court_count", "open courts inside the building (each at least 4 m2 open to the sky, a gallery's walk counted with its court)", "count",
                        [](const PlanView& v, double& value, std::string& why) {
                            if (!v.massBox.IsValid()) return why = "no mass", false;
                            if (v.coveredArea <= 0) return why = "no roof or upper floor", false;
                            value = double(realCourts(v).size());
                            return true;
                        });
        fit::addMeasure("ring_plan", "how round the plan round the courts is (its area over the circle reaching its farthest point: a circle 1, a square 0.64; 0 with no court)",
                        "ratio", [](const PlanView& v, double& value, std::string& why) {
                            if (!v.massBox.IsValid() || v.court.empty()) return why = "no mass", false;
                            if (realCourts(v).empty()) return value = 0, true;
                            double sx = 0, sy = 0, n = 0;
                            for (int j = 0; j < v.ny; ++j)
                                for (int i = 0; i < v.nx; ++i)
                                    if (v.court[size_t(j * v.nx + i)] != -1) sx += v.cx(i), sy += v.cy(j), n += 1;
                            if (n <= 0) return why = "no plan", false;
                            sx /= n, sy /= n;
                            double rmax = 0;
                            for (int j = 0; j < v.ny; ++j)
                                for (int i = 0; i < v.nx; ++i)
                                    if (v.court[size_t(j * v.nx + i)] != -1) rmax = std::max(rmax, std::hypot(v.cx(i) - sx, v.cy(j) - sy));
                            rmax += 0.5 * v.cell;
                            value = std::min(1.0, n * v.cell * v.cell / (ON_PI * rmax * rmax));
                            return true;
                        });
        fit::addMeasure("court_gallery", "columns standing at a court's edge (within a metre of it): a gallery, cloister walk or peristyle round the court", "count",
                        [](const PlanView& v, double& value, std::string& why) {
                            if (!v.massBox.IsValid() || v.court.empty()) return why = "no mass", false;
                            value = 0;
                            const int reach = int(std::ceil(1.0 * v.metre / v.cell));
                            for (const ON_2dPoint& c : v.columns) {
                                const int ci = int((c.x - v.x0) / v.cell), cj = int((c.y - v.y0) / v.cell);
                                bool near = false;
                                for (int dj = -reach; dj <= reach && !near; ++dj)
                                    for (int di = -reach; di <= reach && !near; ++di) {
                                        const int i = ci + di, j = cj + dj;
                                        if (i < 0 || j < 0 || i >= v.nx || j >= v.ny) continue;
                                        const int k = v.court[size_t(j * v.nx + i)];
                                        near = k >= 0 && v.courtArea[size_t(k)] >= 4.0;
                                    }
                                value += near ? 1 : 0;
                            }
                            return true;
                        });
        fit::addMeasure("eave_height", "how high the eaves are above the foot (metres): where the roof's faces start, the median by area", "m",
                        [](const PlanView& v, double& value, std::string& why) {
                            bool ok = false;
                            value = eaveOf(v, ok);
                            return ok ? true : (why = "no roof", false);
                        });
        fit::addMeasure("court_depth", "how deep the largest court is: the eaves' height over the court's narrower width (a sky-well 1 or more, a wide court 0.3 or less)",
                        "ratio", [](const PlanView& v, double& value, std::string& why) {
                            const auto cs = realCourts(v);
                            if (cs.empty()) return why = "no court", false;
                            int best = cs.front();
                            for (int k : cs)
                                if (v.courtArea[size_t(k)] > v.courtArea[size_t(best)]) best = k;
                            int i0 = v.nx, i1 = -1, j0 = v.ny, j1 = -1;
                            for (int j = 0; j < v.ny; ++j)
                                for (int i = 0; i < v.nx; ++i)
                                    if (v.court[size_t(j * v.nx + i)] == best) i0 = std::min(i0, i), i1 = std::max(i1, i), j0 = std::min(j0, j), j1 = std::max(j1, j);
                            const double width = std::min(i1 - i0 + 1, j1 - j0 + 1) * v.cell / v.metre;
                            bool ok = false;
                            const double eave = eaveOf(v, ok);
                            if (!ok) return why = "no roof", false;
                            value = width > 0 ? eave / width : 0;
                            return true;
                        });
    });
}

std::vector<std::string> measureNames() { return {"court_count", "ring_plan", "court_gallery", "eave_height", "court_depth"}; }

namespace {
[[maybe_unused]] const bool kRegistered = (registerMeasures(), true);
}  // namespace

}  // namespace dn::arch::typology

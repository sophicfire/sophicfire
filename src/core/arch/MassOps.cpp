// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49A: mass operations before the 45C rules (MassOps.h). Our own simple rules, named as the diagram grammar's
// operations are (pilotis, cantilever, carve, stagger, courtyard).
#include "core/arch/MassOps.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <sstream>

#include "core/UrbanPlan.h"
#include "core/arch/MassForm.h"
#include "core/arch/StraightSkeleton.h"

namespace dn::arch::building {

namespace urban = dn::urban;
namespace skel = dn::arch::skel;

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool largestOf(const std::vector<Region>& rs, Region& out)
{
    double best = 0;
    bool any = false;
    for (const Region& r : rs)
        if (r.area() > best) best = r.area(), out = r, any = true;
    return any;
}

std::vector<double> sideDistances(const Region& g, const std::string& sides, double d)
{
    std::vector<double> out;
    auto ring = [&](const Ring& r) {
        for (size_t k = 0; k < r.size(); ++k) {
            const ON_2dVector e = r[(k + 1) % r.size()] - r[k];
            const double l = std::sqrt(e.x * e.x + e.y * e.y);
            const ON_2dVector n = l > 0 ? ON_2dVector(e.y / l, -e.x / l) : ON_2dVector(0, 0);
            out.push_back(onSides(sides, bearing(n)) ? d : 0.0);
        }
    };
    ring(g.outer);
    for (const Ring& h : g.holes) ring(h);
    return out;
}

Region shrunk(const Region& g, const std::vector<double>& dist, double eps)
{
    bool ok = false;
    auto parts = urban::skeletonSetback(g, dist, nullptr, ok);
    if (!ok) parts = urban::setbackRegion(g, dist, eps);
    Region out;
    return largestOf(parts, out) ? out : g;
}

// Card 65B: a rectangle in the plan's box frame (u along its long side, v across, from the centre).
Ring boxRect(const urban::Obb& b, double u0, double u1, double v0, double v1)
{
    const ON_2dVector v(-b.u.y, b.u.x);
    auto at = [&](double s, double t) { return b.c + b.u * s + v * t; };
    return {at(u0, v0), at(u1, v0), at(u1, v1), at(u0, v1)};
}

// The plan's parts where keep(p) holds (inside the region's and the rings' segments), the largest; false when none.
bool clipped(const Region& plan, const std::vector<Ring>& rings, double eps, const std::function<bool(const Pt&)>& keep, Region& out)
{
    std::vector<urban::Seg> segs;
    urban::addSegments(plan, segs);
    for (const Ring& r : rings) urban::addSegments(r, segs);
    return largestOf(urban::regionWhere(segs, eps, keep), out);
}

// Card 65B: an annular sector (a fan) fitted into the box: half-angle th, opening toward +v (or -v when flip).
Ring fanRing(const urban::Obb& b, double th, double inner, bool flip, double m)
{
    th = std::clamp(th, 0.15, 1.3);
    double ro = b.hu / std::sin(th);
    double ri = (ro - 2 * b.hv) / std::cos(th);
    if (ri < inner * ro) ri = inner * ro;
    const double reach = ro;  // the far arc's middle on the far side
    const double sgn = flip ? -1 : 1;
    const ON_2dVector v(-b.u.y * sgn, b.u.x * sgn);
    const Pt apex = b.c + v * (b.hv - reach);
    Ring r;
    // Card 74F: each arc in facets about a bay wide (3.6 m), not 24 slivers: a facade gets its windows facet by facet,
    // and 1.4 m facets (a 30 m library) were each too narrow for one, so the whole curved front came out blank.
    auto facets = [&](double radius, int least) {
        const double bay = 3.6 * (m > 0 ? m : 1);
        return std::clamp(int(std::lround(radius * 2 * th / bay)), least, 24);
    };
    const int ko = facets(ro, 6), ki = facets(ri, 3);
    for (int i = 0; i <= ko; ++i) {
        const double a = -th + 2 * th * i / ko;
        r.push_back(apex + b.u * (ro * std::sin(a)) + v * (ro * std::cos(a)));
    }
    for (int i = ki; i >= 0; --i) {
        const double a = -th + 2 * th * i / ki;
        r.push_back(apex + b.u * (ri * std::sin(a)) + v * (ri * std::cos(a)));
    }
    if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
    return r;
}

}  // namespace

bool onSides(const std::string& sides, double b)
{
    std::string up = sides;
    for (char& c : up) c = char(std::toupper(static_cast<unsigned char>(c)));
    for (char& c : up)
        if (c == ',' || c == ';') c = ' ';
    if (up.empty() || up == "ALL") return true;
    static const char* const c4[] = {"N", "E", "S", "W"};
    const std::string c8 = compass(b), k4 = c4[int(std::floor(std::fmod(b + 45 + 360, 360) / 90)) % 4];
    std::istringstream is(up);
    std::string w;
    while (is >> w)
        if (w == c8 || w == k4) return true;
    return false;
}

bool offsetRegion(const Region& g, double d, Region& out)
{
    std::vector<skel::Loop> loops{skel::Loop{g.outer, {}}};
    for (const Ring& h : g.holes) loops.push_back(skel::Loop{h, {}});
    std::string why;
    const auto res = skel::offsetMitred(loops, d, &why);
    std::vector<Ring> outers, holes;
    for (const auto& l : res) {
        if (l.pts.size() < 3) continue;
        (urban::signedArea(l.pts) > 0 ? outers : holes).push_back(l.pts);
    }
    if (outers.empty()) return false;
    size_t best = 0;
    for (size_t i = 1; i < outers.size(); ++i)
        if (urban::signedArea(outers[i]) > urban::signedArea(outers[best])) best = i;
    out = Region{outers[best], {}};
    for (const Ring& h : holes)
        if (!h.empty() && urban::inRing(out.outer, h[0])) out.holes.push_back(h);
    return true;
}

MassPlan massPlan(const Rules& rules, const Region& base, double m, double eps, std::vector<std::string>& warnings)
{
    (void)warnings;
    MassPlan mp;
    mp.base = base, mp.m = m, mp.eps = eps;
    const std::string g = lowerOf(rules.grounding);
    if (!g.empty() && g != "flush" && g != "plinth" && g != "pilotis") {
        mp.why = "Grounding must be flush, plinth or pilotis (not \"" + rules.grounding + "\")";
        return mp;
    }
    mp.plinth = g == "plinth";
    std::vector<Rules::MassOp> ops = rules.massing;
    // Card 73C: pilotis lower than a storey are short posts under a deck: no storey is opened (a one-storey house kept).
    mp.posts = g == "pilotis" && rules.postHeight > 0;
    if (mp.posts) ops.erase(std::remove_if(ops.begin(), ops.end(), [](const Rules::MassOp& o) { return lowerOf(o.op) == "pilotis"; }), ops.end());
    if (g == "pilotis" && !mp.posts && std::none_of(ops.begin(), ops.end(), [](const Rules::MassOp& o) { return lowerOf(o.op) == "pilotis"; })) {
        Rules::MassOp p;
        p.op = "pilotis";
        ops.push_back(p);
    }
    mp.columnSize = std::clamp(rules.columnSize > 0 ? rules.columnSize : 0.5, 0.2, 2.0) * m;
    for (Rules::MassOp o : ops) {
        o.op = lowerOf(o.op);
        if (dn::arch::mass::isFormOp(o.op)) {  // card 59A: the true form (MassForm.h); Building Rules cuts its storeys from it
            mp.forms.push_back(o);
            continue;
        }
        // Card 65B: court, terrace, fan, compose and void are the style moves' plan operations (StyleMoves.h).
        static const char* const kOps[] = {"pilotis", "cantilever", "carve", "stagger", "courtyard", "court", "terrace", "fan", "compose", "void"};
        if (std::none_of(std::begin(kOps), std::end(kOps), [&](const char* k) { return o.op == k; })) {
            mp.why = "Massing op must be pilotis, cantilever, carve, stagger, courtyard, court, terrace, fan, compose or void, or a 59A form: twist, lean, taper, "
                     "pyramid, inverted, bend, round, ramp, pull, pixel, stack, path (not \"" + o.op + "\")";
            return mp;
        }
        o.depth *= m, o.width *= m, o.shift *= m;
        if (o.op == "pilotis") {
            mp.open = std::clamp(o.storeys, 1, 3);
            mp.openInset = o.depth > 0 ? o.depth : 2.5 * m;
        } else if (o.op == "courtyard") {
            const double d = o.depth > 0 ? o.depth : 12 * m;
            const urban::Obb box = urban::orientedBox(mp.base.outer);
            if (!mp.base.holes.empty()) continue;  // it has one
            if (2 * box.hv < 2 * d + 8 * m) continue;  // too narrow for a ring and a court of 8 m: a style's courtyard only where it fits
            Region in;
            if (offsetRegion(mp.base, -d, in) && in.outer.size() >= 3) {
                Ring h = in.outer;
                std::reverse(h.begin(), h.end());
                mp.base.holes.push_back(h);
            }
        } else {
            mp.ops.push_back(o);
        }
    }
    return mp;
}

Region shrunkBySides(const Region& g, const std::vector<double>& dist, double eps) { return shrunk(g, dist, eps); }

void MassPlan::storeyPlan(int i, int n, Region& plan) const
{
    if (i < open && n > open) {
        Region in;
        if (offsetRegion(plan, -openInset, in) && in.area() > 4 * m * m) plan = in;
    }
    for (const Rules::MassOp& o : ops) {
        if (o.op == "cantilever") {
            const int k = std::clamp(o.storeys, 1, std::max(1, n - 1));
            if (i < k && n > k && o.depth > 0) {
                // Card 77S: as the ground storey set in (BuildingShape.cpp): not where too little is left of it (a plan of
                // crossing blades drawn in 3 m came out as one 5 m2 scrap of 150).
                const Region in = shrunk(plan, sideDistances(plan, o.sides, o.depth), eps);
                if (in.area() > 0.35 * plan.area()) plan = in;
            }
        } else if (o.op == "carve") {
            const int to = o.to < 0 ? n - 1 : o.to;
            if (i < o.from || i > to) continue;
            ON_BoundingBox bb;
            for (const Pt& p : plan.outer) bb.Set(ON_3dPoint(p.x, p.y, 0), true);
            const std::string c = [&] {
                std::string u = o.corner;
                for (char& ch : u) ch = char(std::toupper(static_cast<unsigned char>(ch)));
                return u;
            }();
            const double w = o.width > 0 ? o.width : 0.3 * (bb.m_max.x - bb.m_min.x), d = o.depth > 0 ? o.depth : 0.3 * (bb.m_max.y - bb.m_min.y);
            const bool east = c.find('E') != std::string::npos, north = c.find('N') != std::string::npos;
            const double x0 = east ? bb.m_max.x - w : bb.m_min.x - 1, x1 = east ? bb.m_max.x + 1 : bb.m_min.x + w;
            const double y0 = north ? bb.m_max.y - d : bb.m_min.y - 1, y1 = north ? bb.m_max.y + 1 : bb.m_min.y + d;
            std::vector<urban::Seg> segs;
            urban::addSegments(plan, segs);
            const Ring rect{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)};
            urban::addSegments(rect, segs);
            const Region keep = plan;
            auto parts = urban::regionWhere(segs, eps, [&](const Pt& p) { return keep.contains(p) && !(p.x > x0 && p.x < x1 && p.y > y0 && p.y < y1); });
            Region out;
            if (largestOf(parts, out) && out.area() > 0.2 * plan.area()) plan = out;
        } else if (o.op == "court" || o.op == "void") {
            // Card 65B: a court (open to the sky; a light well when small) or a void through the storeys from .. to:
            // `share` sizes it against the plan's box (court: both sides; void: its width along the long side), `depth`
            // a court's ring (when no share). A void runs through the depth but leaves `scale` of it at the back (a
            // storey's plan stays one piece).
            const int to = o.to < 0 ? n - 1 : o.to;
            if (i < o.from || i > to) continue;
            const urban::Obb b = urban::orientedBox(plan.outer);
            if (o.op == "court") {
                Ring h;
                if (o.share > 0) {
                    const double su = std::min(o.share * b.hu, b.hu - 2.5 * m), sv = std::min(o.share * b.hv, b.hv - 2.5 * m);
                    if (su < 1.2 * m || sv < 1.2 * m) continue;
                    h = boxRect(b, -su, su, -sv, sv);
                } else {
                    Region in;
                    const double d = std::min(o.depth > 0 ? o.depth : 6 * m, b.hv - 1.5 * m);
                    if (d < 2.5 * m || !offsetRegion(plan, -d, in) || in.outer.size() < 3) continue;
                    h = in.outer;
                }
                bool inside = true;
                for (const Pt& p : h) inside = inside && plan.contains(p);
                if (!inside) continue;
                std::reverse(h.begin(), h.end());
                plan.holes.push_back(h);
            } else {
                const double w = std::clamp(o.share > 0 ? o.share : 0.3, 0.05, 0.8) * b.hu;
                const double at = std::clamp(o.amplitude, -0.9, 0.9) * b.hu;  // amplitude: its middle along the long side, a share from the centre
                const double back = std::clamp(o.scale > 0 ? o.scale : 0.15, 0.08, 0.9) * 2 * b.hv;
                const Ring rect = boxRect(b, at - w, at + w, -b.hv - m, b.hv - back);
                const Region keep = plan;
                Region out;
                if (clipped(plan, {rect}, eps, [&](const Pt& p) { return keep.contains(p) && !urban::inRing(rect, p); }, out) && out.area() > 0.3 * plan.area())
                    plan = out;
            }
        } else if (o.op == "terrace") {
            // Card 65B: terraces: every `every` storeys the plan steps back `depth` more on `sides`, at most `count` steps
            // (0: 5) and never more than 45 % of the plan's depth.
            const int every = std::max(1, o.every);
            const int steps = std::min(i / every, o.count > 0 ? o.count : 5);
            if (steps <= 0 || o.depth <= 0) continue;
            const urban::Obb b = urban::orientedBox(plan.outer);
            const double d = std::min(steps * o.depth, 0.45 * 2 * b.hv);
            plan = shrunk(plan, sideDistances(plan, o.sides, d), eps);
        } else if (o.op == "fan") {
            // Card 65B: the plan made a fan (an annular sector) fitted into its box, opening toward `toward` (N/S/E/W:
            // the side across the long axis nearest it), `angle` the fan's whole angle in degrees, storeys from .. to.
            const int to = o.to < 0 ? n - 1 : o.to;
            if (i < o.from || i > to) continue;
            const urban::Obb b = urban::orientedBox(plan.outer);
            bool flip = false;
            if (!o.toward.empty()) {
                const ON_2dVector v(-b.u.y, b.u.x);
                double brg = 0;
                std::string t = o.toward;
                for (char& ch : t) ch = char(std::toupper(static_cast<unsigned char>(ch)));
                brg = t == "S" ? 180 : t == "E" ? 90 : t == "W" ? 270 : 0;
                const ON_2dVector w(std::sin(brg * ON_PI / 180), std::cos(brg * ON_PI / 180));
                flip = v * w < 0;
            }
            const Ring f = fanRing(b, (o.angle > 0 ? o.angle : 70) * ON_PI / 360, std::clamp(o.scale > 0 ? o.scale : 0.35, 0.1, 0.9), flip, m);
            if (urban::signedArea(f) > 4 * m * m) plan = Region{f, {}};
        } else if (o.op == "compose") {
            // Card 65B: the plan as two volumes. mode (in `rule`): major_minor (a minor part, `share` of the length at
            // the +u end, set back `shift` and only `storeys` high), juxtaposed (two halves slid apart across by `shift`,
            // the second `storeys` high), interlocking (above `storeys`, a bar across the first, `share` of its length
            // wide, standing out `depth` on both long sides), centre_wings (a middle block `share` of the length rising
            // over two lower wings of `storeys`).
            const urban::Obb b = urban::orientedBox(plan.outer);
            const std::string mode = o.rule.empty() ? "major_minor" : o.rule;
            const int low = std::clamp(o.storeys > 0 ? o.storeys : std::max(1, n / 2), 1, std::max(1, n));
            const double sh = o.shift;
            Ring partA, partB;
            if (mode == "centre_wings") {
                // a central block rising over two lower wings, symmetric (above the wings' storeys, the middle only)
                if (i < low || n < 2) continue;
                const double w = std::clamp(o.share > 0 ? o.share : 0.4, 0.15, 0.8) * b.hu;
                plan = Region{boxRect(b, -w, w, -b.hv, b.hv), {}};
                continue;
            }
            if (mode == "interlocking") {
                if (i < low || n < 2) continue;
                const double w = std::clamp(o.share > 0 ? o.share : 0.35, 0.15, 0.8) * b.hu, d = o.depth > 0 ? o.depth : 0.35 * 2 * b.hv;
                partA = boxRect(b, -w, w, -b.hv - d, b.hv + d);
                plan = Region{partA, {}};
                continue;
            }
            const double split = mode == "juxtaposed" ? 0 : b.hu * (1 - 2 * std::clamp(o.share > 0 ? o.share : 0.35, 0.1, 0.6));
            const bool high = i >= low;
            partA = boxRect(b, -b.hu, split, -b.hv, b.hv);
            if (high && n > 1) {
                plan = Region{partA, {}};
                continue;
            }
            const double off = sh != 0 ? sh : (mode == "juxtaposed" ? 0.3 * b.hv : -0.25 * b.hv);
            partB = boxRect(b, split - (mode == "juxtaposed" ? 0 : 0.0), b.hu, -b.hv + off, b.hv + off);
            Region out;
            if (clipped(Region{partA, {}}, {partB}, eps, [&](const Pt& p) { return urban::inRing(partA, p) || urban::inRing(partB, p); }, out)) plan = out;
        } else if (o.op == "stagger") {
            const int every = std::max(1, o.every);
            if (i == 0 || o.shift == 0 || (i / every) % 2 == 0) continue;
            const urban::Obb box = urban::orientedBox(plan.outer);
            // Card 65B: toward=across slides the blocks across the long side (cantilevers front and back).
            const ON_2dVector t = (lowerOf(o.toward) == "across" ? ON_2dVector(-box.u.y, box.u.x) : box.u) * o.shift;
            for (Pt& p : plan.outer) p = p + t;
            for (Ring& h : plan.holes)
                for (Pt& p : h) p = p + t;
        }
    }
}

}  // namespace dn::arch::building

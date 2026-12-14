// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C8 (BelowGrade.h): entrance_cover, the one cover a metro entrance is known by, over each stair hole
// below_grade cut: a canopy (a thin plate on slim posts, or a row of umbrella columns whose heads meet over the hole:
// card 74C7's ColumnKinds), a disc on a ring of posts (a glass drum under it when glazed), a shell landing on its four
// corners with an arch open on each side, a vault (two crossing: a groin vault on its corners; or one barrel open at its
// ends; pointed or round), a wall with no roof whose top rises and falls round the mouth, or planted terraces stepping
// up round it that one can walk up (the hole a cut into them). Sized to the hole with an overhang. Our own methods
// (docs/案例笔记/手法索引.md 101-103), never from a work.
#include <algorithm>
#include <cmath>

#include "core/arch/BelowGradeImpl.h"
#include "core/arch/ColumnKinds.h"
#include "core/arch/Roof.h"

namespace dn::arch::moves::impl {

using namespace below;

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;
namespace col = dn::arch::columns;

const char* kKinds = "canopy, disc, shell, vault, wavy_wall or terraces";

void post(ON_Brep*& b, const Pt& p, double z0, double z1, double d)
{
    ON_Cylinder cy(ON_Circle(ON_Plane(ON_3dPoint(p.x, p.y, z0), ON_3dVector::ZAxis), d / 2), z1 - z0);
    append(b, ON_BrepCylinder(cy, true, true));
}

// A pointed (two arcs, their centres 0.35 of the half span off the middle) or round arch's height at t in [-1, 1],
// 1 at the crown, 0 at the feet.
double archAt(double t, bool pointed)
{
    t = std::min(1.0, std::fabs(t));
    if (!pointed) return std::sqrt(std::max(0.0, 1 - t * t));
    const double c = 0.35, r = 1 + c;
    return std::sqrt(std::max(0.0, r * r - (t + c) * (t + c))) / std::sqrt(r * r - c * c);
}

// The glass round three sides of the hole (not where people come in), `out` past its edge, from the ground to z1.
ON_Brep* glassU(const Hole& h, double out, double z1, double m)
{
    const Pt E = h.entry();
    auto at = [&](double x, double y) { return E + h.d * x + h.s * y; };
    const double L = 2 * h.hl, a = h.hw + out, g = 0.05 * m;
    const Ring u = {at(-out, a + g), at(-out, a), at(L + out, a), at(L + out, -a), at(-out, -a), at(-out, -a - g), at(L + out + g, -a - g), at(L + out + g, a + g)};
    return prismUp(u, h.z0, z1 - h.z0);
}

struct Ask {
    std::string kind;
    double over = 1.5, H = 0, th = 0, col = 0.25, spacing = 6, amp = 1, rise = 0.6, tread = 2;
    std::string support = "posts";
    bool glass = false, pointed = true, cross = true, planted = true;
    int waves = 0, tiers = 4;
};

// One cover over hole h; what it is in a few words, or empty with why.
std::string cover(Work& w, const Hole& h, const Ask& q, std::vector<std::string>& notes, std::string& why)
{
    const double m = w.m, z0 = h.z0;
    const double pt = 0.25 * m;  // the parapet round the hole
    const double hl = h.hl + pt + q.over, hw = h.hw + pt + q.over;
    std::string said;
    if (q.kind == "canopy") {
        const double H = q.H > 0 ? q.H : 3.6 * m, th = q.th > 0 ? q.th : 0.3 * m;
        const double a = h.hw + pt + 0.35 * m;  // the posts' line beside the hole
        if (q.support == "umbrella") {
            // two rows of umbrellas whose square heads meet over the middle of the hole
            const int n = std::max(1, roundCount(2 * hl / std::max(q.spacing, 2 * m)));
            col::Spec sp;
            sp.kind = col::Kind::Umbrella;
            sp.square = true;
            sp.shaft = std::max(q.col, 0.3 * m);
            sp.spanU = 2 * hl / n;
            sp.spanV = 2 * a;
            sp.depth = std::min(0.35 * H, 0.18 * std::max(sp.spanU, sp.spanV));
            sp.plate = th;
            ON_Brep shafts, heads;
            for (const double side : {-1.0, 1.0})
                for (int i = 0; i < n; ++i) {
                    const Pt p = h.c + h.d * (-hl + sp.spanU * (i + 0.5)) + h.s * (side * a);
                    if (!col::column(sp, p, z0, z0 + H, h.d, shafts, heads, why)) return {};
                }
            add(w, bld::Part::Site, 0, "cover_column", new ON_Brep(shafts));
            add(w, bld::Part::Site, 0, "cover_canopy", new ON_Brep(heads));
            said = "a canopy of " + std::to_string(2 * n) + " umbrella columns, heads " + metresText(sp.spanU, m) + " x " + metresText(sp.spanV, m) + ", " +
                   metresText(H, m) + " up";
        } else {
            add(w, bld::Part::Site, 0, "cover_canopy", prismUp(rectAt(h.c, h.d, h.s, hl, std::max(hw, a + 0.5 * m)), z0 + H, th));
            const int n = std::max(2, ceilCount((2 * h.hl) / q.spacing) + 1);
            ON_Brep* posts = nullptr;
            for (const double side : {-1.0, 1.0})
                for (int i = 0; i < n; ++i) post(posts, h.c + h.d * (-h.hl + 0.3 * m + (2 * h.hl - 0.6 * m) * i / (n - 1)) + h.s * (side * a), z0, z0 + H, q.col);
            add(w, bld::Part::Site, 0, "cover_column", posts);
            said = "a canopy " + metresText(2 * hl, m) + " x " + metresText(2 * std::max(hw, a + 0.5 * m), m) + " on " + std::to_string(2 * n) + " posts, " + metresText(H, m) + " up";
        }
        if (q.glass) add(w, bld::Part::Glass, 0, "cover_glass", glassU(h, pt + 0.15 * m, z0 + H, m));
        return said;
    }
    if (q.kind == "disc") {
        const double H = q.H > 0 ? q.H : 4.5 * m, th = q.th > 0 ? q.th : 0.35 * m;
        const double half = std::hypot(h.hl, h.hw), R = std::hypot(h.hl + q.over, h.hw + q.over) + pt;
        ON_Cylinder disc(ON_Circle(ON_Plane(ON_3dPoint(h.c.x, h.c.y, z0 + H), ON_3dVector::ZAxis), R), th);
        add(w, bld::Part::Site, 0, "cover_disc", ON_BrepCylinder(disc, true, true));
        const double rc = std::min(R - 0.4 * m, std::max(half + 0.8 * m, 0.7 * R));
        const int n = std::max(6, roundCount(2 * ON_PI * rc / q.spacing));
        ON_Brep* posts = nullptr;
        const double a0 = std::atan2(-h.d.y, -h.d.x) + ON_PI / n;  // none in the middle of the way in
        for (int i = 0; i < n; ++i) {
            const double a = a0 + 2 * ON_PI * i / n;
            post(posts, h.c + ON_2dVector(std::cos(a), std::sin(a)) * rc, z0, z0 + H, q.col);
        }
        add(w, bld::Part::Site, 0, "cover_column", posts);
        said = "a disc " + metresText(2 * R, m) + " across, " + metresText(H, m) + " up on " + std::to_string(n) + " posts";
        if (q.glass) {
            // a glass drum round the hole, open where people come in
            const double rg = half + 0.5 * m, open = std::asin(std::min(1.0, (h.hw + 0.4 * m) / rg)), mid = std::atan2(-h.d.y, -h.d.x);
            const int k = std::clamp(ceilCount(rg * (2 * ON_PI - 2 * open) / (0.8 * m)), 12, 96);
            Ring ring;
            for (int i = 0; i <= k; ++i) {
                const double a = mid + open + (2 * ON_PI - 2 * open) * i / k;
                ring.push_back(h.c + ON_2dVector(std::cos(a), std::sin(a)) * (rg + 0.05 * m));
            }
            for (int i = k; i >= 0; --i) {
                const double a = mid + open + (2 * ON_PI - 2 * open) * i / k;
                ring.push_back(h.c + ON_2dVector(std::cos(a), std::sin(a)) * rg);
            }
            add(w, bld::Part::Glass, 0, "cover_glass", prismUp(ring, z0, H));
            said += ", a glass drum under it";
        }
        return said;
    }
    if (q.kind == "shell" || q.kind == "vault") {
        const bool vault = q.kind == "vault";
        const double lu = 2 * hl, lv = 2 * hw, th = q.th > 0 ? q.th : (vault ? 0.35 : 0.25) * m;
        const double H = q.H > 0 ? q.H : std::clamp((vault ? (q.pointed ? 0.62 : 0.5) : 0.42) * std::min(lu, lv), 3.2 * m, 14 * m);
        const ON_3dPoint origin(h.c.x - h.d.x * hl - h.s.x * hw, h.c.y - h.d.y * hl - h.s.y * hw, z0);
        std::function<double(double, double)> top;
        if (vault && q.cross)
            top = [&](double a, double b) { return z0 + H * std::max(archAt(2 * a / lu - 1, q.pointed), archAt(2 * b / lv - 1, q.pointed)); };
        else if (vault)
            top = [&](double, double b) { return z0 + H * archAt(2 * b / lv - 1, q.pointed); };
        else
            top = [&](double a, double b) {
                const double u = 2 * a / lu - 1, v = 2 * b / lv - 1;
                return z0 + H * (1 - u * u * v * v) + 0.3 * H * (1 - u * u) * (1 - v * v);
            };
        // the shell's foot sunk its thickness into the ground (it lands, not floats)
        const int na = std::clamp(ceilCount(lu / (0.6 * m)) + 1, 13, 41), nb = std::clamp(ceilCount(lv / (0.6 * m)) + 1, 13, 41);
        auto b = dn::arch::roof::fieldSolid(origin, v3(h.d), v3(h.s), lu, lv, top, th, na, nb, w.tol, why);
        if (!b) return {};
        add(w, bld::Part::Site, 0, vault ? "cover_vault" : "cover_shell", b.release());
        if (q.glass) notes.push_back("no glass under a curved cover: it stays open");
        if (vault)
            return std::string(q.cross ? "two crossing " : "a barrel ") + (q.pointed ? "pointed " : "round ") + (q.cross ? "vaults landing on their corners, " : "vault open at its ends, ") +
                   metresText(lu, m) + " x " + metresText(lv, m) + ", " + metresText(H, m) + " high";
        return "a shell " + metresText(lu, m) + " x " + metresText(lv, m) + " landing on its corners, an arch open on each side, " + metresText(H, m) + " high";
    }
    if (q.kind == "wavy_wall") {
        // a wall round the mouth (the way in left open), its top rising and falling along it; no roof
        const double th = q.th > 0 ? q.th : 0.3 * m, base = q.H > 0 ? q.H : 2.4 * m, amp = std::min(q.amp, base - 0.9 * m);
        const double ol = hl + th, ow = hw + th;  // the wall's outer line
        const double P = 4 * (ol + ow);
        const int waves = q.waves > 0 ? q.waves : std::max(2, roundCount(P / (10 * m)));
        // the outer corners counterclockwise from the entry end's right (seen coming in)
        const Pt c0 = h.c - h.d * ol - h.s * ow, c1 = h.c + h.d * ol - h.s * ow, c2 = h.c + h.d * ol + h.s * ow, c3 = h.c - h.d * ol + h.s * ow;
        const Pt cs[4] = {c0, c1, c2, c3};
        ON_Brep* wall = nullptr;
        double p0 = 0;
        const double gapHalf = h.hw + pt + 0.3 * m;
        for (int k = 0; k < 4; ++k) {
            const Pt a = cs[k], bnd = cs[(k + 1) % 4];
            const double len = (bnd - a).Length() - th;  // to the next side's face (each corner once)
            const ON_2dVector along = unit(bnd - a);
            // the parts of this side: the whole of it, or (the entry end) either side of the way in
            std::vector<std::pair<double, double>> parts{{0, len}};
            if (k == 3) {
                const double half = (bnd - a).Length() / 2;
                parts = {{0, half - gapHalf}, {half + gapHalf, len}};
            }
            for (const auto& [s0, s1] : parts) {
                if (s1 - s0 < 0.3 * m) continue;
                Ring prof{Pt(s0, -0.3 * m), Pt(s1, -0.3 * m)};
                const int ns = std::max(2, ceilCount((s1 - s0) / (0.5 * m)));
                for (int i = ns; i >= 0; --i) {
                    const double s = s0 + (s1 - s0) * i / ns;
                    prof.push_back(Pt(s, base + amp * std::sin(2 * ON_PI * waves * (p0 + s) / P)));
                }
                append(wall, uprightPrism(a, z0, along, prof, th));
            }
            p0 += (bnd - a).Length();
        }
        add(w, bld::Part::Site, 0, "cover_wall", wall);
        if (q.glass) notes.push_back("a wavy wall has no roof to hang glass from: it stays open");
        return "a wall round the mouth " + metresText(2 * ol, m) + " x " + metresText(2 * ow, m) + ", no roof, its top rising and falling " + std::to_string(waves) +
               " times between " + metresText(base - amp, m) + " and " + metresText(base + amp, m);
    }
    if (q.kind == "terraces") {
        // tiers stepping up round the hole, the highest at its edge; the hole a cut into them from the way in
        const int n = q.tiers;
        const double far = h.hl + pt + n * q.tread + 2 * m;
        const Ring strip = rectAt(h.c - h.d * (far / 2 - (h.hl + pt) / 2), h.d, h.s, (far + h.hl + pt) / 2 + 1e-3 * m, h.hw + pt);
        auto tierRect = [&](int k, double grow) {
            const double e = pt + (n - k) * q.tread + grow;
            return rectAt(h.c, h.d, h.s, h.hl + e, h.hw + e);
        };
        ON_Brep *tiers = nullptr, *green = nullptr;
        const double eps = 1e-5 * m;
        for (int k = 0; k < n; ++k) {
            std::vector<dn::urban::Seg> segs;
            const Ring rk = tierRect(k, 0);
            dn::urban::addSegments(rk, segs);
            dn::urban::addSegments(strip, segs);
            for (const Region& r : dn::urban::regionWhere(segs, eps, [&](const Pt& p) { return dn::urban::inRing(rk, p) && !dn::urban::inRing(strip, p); }))
                append(tiers, slab(r, z0 + k * q.rise, q.rise));
            if (q.planted) {
                // the planting on what this tier leaves open, a white edge 0.3 m round it
                const Ring in = tierRect(k, -0.3 * m), next = k + 1 < n ? tierRect(k + 1, 0.3 * m) : Ring{};
                Ring sg = rectAt(h.c - h.d * (far / 2 - (h.hl + pt) / 2), h.d, h.s, (far + h.hl + pt) / 2 + 0.3 * m, h.hw + pt + 0.3 * m);
                std::vector<dn::urban::Seg> s2;
                dn::urban::addSegments(in, s2);
                if (!next.empty()) dn::urban::addSegments(next, s2);
                dn::urban::addSegments(sg, s2);
                for (const Region& r : dn::urban::regionWhere(s2, eps, [&](const Pt& p) {
                         return dn::urban::inRing(in, p) && !dn::urban::inRing(sg, p) && (next.empty() || !dn::urban::inRing(next, p));
                     }))
                    if (r.area() > 0.5 * m * m) append(green, slab(r, z0 + (k + 1) * q.rise, 0.08 * m));
            }
        }
        add(w, bld::Part::Site, 0, "cover_terrace", tiers);
        add(w, bld::Part::Site, 0, "cover_planting", green);
        // a glass rail on the top tier along the cut
        const double topZ = z0 + n * q.rise;
        const Pt E2 = h.entry();
        auto at = [&](double x, double y) { return E2 + h.d * x + h.s * y; };
        const double a = h.hw + pt, x0 = -(pt + q.tread), x1 = 2 * h.hl + pt, g = 0.05 * m;
        const Ring rail = {at(x0, a + g), at(x0, a), at(x1, a), at(x1, -a), at(x0, -a), at(x0, -a - g), at(x1 + g, -a - g), at(x1 + g, a + g)};
        add(w, bld::Part::Glass, 0, "cover_glass", prismUp(rail, topZ, 1.0 * m));
        const double side = 2 * (h.hw + pt + n * q.tread);
        return std::to_string(n) + " planted terraces round the hole, " + metresText(q.rise, m) + " a step up to " + metresText(n * q.rise, m) + ", " +
               metresText(2 * (h.hl + pt + n * q.tread), m) + " x " + metresText(side, m);
    }
    why = "kind \"" + q.kind + "\" is no cover (" + kKinds + ")";
    return {};
}

Did entranceCover(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    std::vector<Hole> holes = holesOf(w);
    std::string first;
    if (holes.empty()) {
        // nothing to cover yet: the way down cut first, in the building's place (below_grade's defaults)
        const Did d = defaultHole(c, w, notes);
        holes = holesOf(w);
        if (holes.empty()) return {{}, d.skip, d.gap.empty() ? "no stair hole to cover, and none could be cut" : d.gap};
        first = d.summary + "; ";
    }
    Ask q;
    q.kind = word(mv, "kind", "canopy");
    if (q.kind == "wavy" || q.kind == "wall") q.kind = "wavy_wall";
    if (q.kind == "terrace") q.kind = "terraces";
    if (q.kind == "umbrella") q.kind = "canopy", q.support = "umbrella";
    if (q.kind != "canopy" && q.kind != "disc" && q.kind != "shell" && q.kind != "vault" && q.kind != "wavy_wall" && q.kind != "terraces")
        return {{}, {}, "kind \"" + q.kind + "\" is no cover (" + kKinds + ")"};
    q.over = metres(mv, "overhang", q.kind == "wavy_wall" ? 1.2 : 1.5, 0, 8, m);
    q.H = mv.get("height") ? metres(mv, "height", 4, 2.4, 15, m) : 0;
    q.th = mv.get("thickness") ? metres(mv, "thickness", 0.3, 0.05, 1.5, m) : 0;
    if (q.kind == "canopy") q.support = word(mv, "support", q.support);
    if (q.support != "posts" && q.support != "umbrella") return {{}, {}, "support is posts or umbrella (not \"" + q.support + "\")"};
    q.col = metres(mv, "column", 0.25, 0.08, 1.5, m);
    q.spacing = metres(mv, "spacing", 6, 2, 15, m);
    const std::string enc = word(mv, "enclosure", "open");
    if (enc != "open" && enc != "glass") return {{}, {}, "enclosure is open or glass (not \"" + enc + "\")"};
    q.glass = enc == "glass";
    auto flag = [&](const char* k, bool fallback) {
        const Json* v = mv.get(k);
        return v && v->isBool() ? v->b : fallback;
    };
    q.pointed = flag("pointed", true);
    q.cross = flag("cross", true);
    q.planted = flag("planted", true);
    q.waves = int(value(mv, "waves", 0, 0, 12));
    q.amp = metres(mv, "amplitude", 1.0, 0.2, 4, m);
    q.tiers = int(value(mv, "tiers", 4, 1, 6));
    q.rise = metres(mv, "rise", 0.6, 0.3, 3, m);
    q.tread = metres(mv, "tread", 2, 1, 8, m);
    const int which = int(value(mv, "hole", 0, 0, 4));
    if (which > int(holes.size())) return {{}, {}, "hole " + std::to_string(which) + ": there are " + std::to_string(holes.size()) + " stair holes"};
    // a cover made before over the same holes goes (the last one asked wins)
    for (size_t i = 0; i < holes.size(); ++i) {
        if (which && int(i) + 1 != which) continue;
        const Hole& h = holes[i];
        const double reach = h.hl + h.hw + 20 * m;
        takeKinds(w, {"cover_canopy", "cover_column", "cover_disc", "cover_shell", "cover_vault", "cover_wall", "cover_terrace", "cover_planting", "cover_glass"},
                  [&](const ON_BoundingBox& bb) {
                      const ON_3dPoint p = bb.Center();
                      return std::hypot(p.x - h.c.x, p.y - h.c.y) < reach;
                  });
    }
    std::string out, why;
    int made = 0;
    for (size_t i = 0; i < holes.size(); ++i) {
        if (which && int(i) + 1 != which) continue;
        const std::string s = cover(w, holes[i], q, notes, why);
        if (s.empty()) return {{}, {}, why.empty() ? "the cover could not be made" : why};
        if (!made) out = s;
        ++made;
    }
    if (made > 1) out += " (over each of the " + std::to_string(made) + " holes)";
    refreshGround(w, true);
    return {first + out, {}, {}};
}

}  // namespace

void addCoverMove(std::vector<MoveKind>& v)
{
    v.push_back(buildingMove("entrance_cover", info("entrance_cover") ? info("entrance_cover")->what.c_str() : "",
                             info("entrance_cover") ? info("entrance_cover")->whatZh.c_str() : "", entranceCover));
}

}  // namespace dn::arch::moves::impl

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C6 (docs/commands/batch74_design_moves_library.md "74C6 完成"): the roof as a shape of its own. roof_plane
// (flat, sag, dish, flare from a spine or round the edge, butterfly; on the walls, posts, a centre column or posts round
// its edge; turned, rising, cantilevered, thinned, lifted) and wavy_roof (waves, a row of vaults, closed or exposed, a
// free shell) on a rectangle and an L, in metres and millimetres: the roof a closed valid solid, no wall, glass or post
// through it, the walls meeting its underside; the measures roof_tilt, roof_overhang_max, roof_wave_count, roof_lift.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/MoreIntersect.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
namespace dm = dn::arch::design_moves;
using Json = dn::json::Value;

namespace {

const std::vector<bld::Pt> kRect = {bld::Pt(0, 0), bld::Pt(24, 0), bld::Pt(24, 12), bld::Pt(0, 12)};
const std::vector<bld::Pt> kL = {bld::Pt(0, 0), bld::Pt(24, 0), bld::Pt(24, 9), bld::Pt(9, 9), bld::Pt(9, 20), bld::Pt(0, 20)};
const std::vector<bld::Pt> kLong = {bld::Pt(0, 0), bld::Pt(60, 0), bld::Pt(60, 14), bld::Pt(0, 14)};

Json moveOf(const std::string& op, std::initializer_list<std::pair<const char*, Json>> fields)
{
    Json m = Json::object();
    m.set("op", Json::string(op));
    for (const auto& [k, v] : fields) m.set(k, v);
    return m;
}
Json S(const char* s) { return Json::string(s); }
Json N(double v) { return Json::number(v); }

bld::Building buildWith(const std::vector<bld::Pt>& plan, double height, const std::vector<Json>& moves, double unit = 1)
{
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    for (const Json& m : moves) {
        CHECK(mv::withMove(style, m, withIt, why));
        style = withIt;
    }
    bld::Rules r;
    r.unit = unit;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    bld::Input in;
    for (const bld::Pt& p : plan) in.footprint.outer.push_back(bld::Pt(p.x * unit, p.y * unit));
    in.height = height * unit;
    in.facing = ON_2dVector(0, -1);  // the entrance on the south
    return bld::build(in, r, 1e-6 * unit);
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

void dump(const bld::Building& B)
{
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    for (const auto& l : B.moveGaps) std::printf("    gap: %s\n", l.c_str());
}

const bld::Piece* shapedRoof(const bld::Building& B)
{
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Roof && (p.kind.rfind("roof plane", 0) == 0 || p.kind.rfind("wavy roof", 0) == 0) && p.brep) return &p;
    return nullptr;
}

int countKind(const bld::Building& B, bld::Part part, const std::string& kind)
{
    int n = 0;
    for (const auto& p : B.pieces) n += p.part == part && p.kind == kind && p.brep && p.brep->m_F.Count() > 0 ? 1 : 0;
    return n;
}

// The roof's top and underside over a plan point: its mesh hit by an upright line (false: not over it).
struct RoofMesh {
    std::unique_ptr<ON_Mesh> mesh;
    bool at(double x, double y, double& lo, double& hi) const
    {
        lo = 1e300, hi = -1e300;
        if (!mesh) return false;
        const ON_3dPoint o(x, y, 0);
        for (int fi = 0; fi < mesh->m_F.Count(); ++fi) {
            const ON_MeshFace& f = mesh->m_F[fi];
            const int tris = f.IsQuad() ? 2 : 1;
            for (int t = 0; t < tris; ++t) {
                const int i0 = f.vi[0], i1 = t == 0 ? f.vi[1] : f.vi[2], i2 = t == 0 ? f.vi[2] : f.vi[3];
                const ON_3dPoint a = mesh->m_V[i0], b = mesh->m_V[i1], c = mesh->m_V[i2];
                const double d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
                if (std::abs(d) < 1e-12) continue;
                const double u = ((o.x - a.x) * (c.y - a.y) - (c.x - a.x) * (o.y - a.y)) / d, v = ((b.x - a.x) * (o.y - a.y) - (o.x - a.x) * (b.y - a.y)) / d;
                if (u < -1e-9 || v < -1e-9 || u + v > 1 + 1e-9) continue;
                const double z = a.z + u * (b.z - a.z) + v * (c.z - a.z);
                lo = std::min(lo, z), hi = std::max(hi, z);
            }
        }
        return hi > lo - 1e-9 && lo < 1e299;
    }
};

// The roof a closed valid solid; every wall, glass, frame and post under it stays under its top (no wall through the
// roof), and the walls carried up meet its underside (no gap over `gap`). False with what is wrong said.
bool roofSound(const bld::Building& B, double m, const char* what)
{
    const bld::Piece* r = shapedRoof(B);
    if (!r) {
        std::printf("  %s: no shaped roof\n", what);
        dump(B);
        return false;
    }
    bool ok = true;
    if (!r->brep->IsValid() || !r->brep->IsSolid()) std::printf("  %s: the roof is not a closed valid solid\n", what), ok = false;
    RoofMesh rm;
    rm.mesh = dn::meshOfBrep(*r->brep, 0.01 * m);
    int through = 0, gaps = 0, checked = 0;
    double worst = 0, worstGap = 0;
    for (const auto& p : B.pieces) {
        if (&p == r || !p.brep) continue;
        const bool under = p.part == bld::Part::Wall || p.part == bld::Part::Glass || p.part == bld::Part::Frame;
        if (!under) continue;
        for (int i = 0; i < p.brep->m_V.Count(); ++i) {
            const ON_3dPoint q = p.brep->m_V[i].point;
            double lo = 0, hi = 0;
            if (!rm.at(q.x, q.y, lo, hi)) continue;
            ++checked;
            if (q.z > hi + 0.005 * m) ++through, worst = std::max(worst, q.z - hi);
        }
    }
    // the top corners of the carried-up walls and the glass on them: the roof's underside right over each (only the
    // highest point over a spot counts: the solid under a band of glass stops at the glass)
    std::vector<ON_3dPoint> tops;
    for (const auto& p : B.pieces)
        if (p.brep && (p.kind == "roof infill" || (p.kind == "clerestory" && p.part == bld::Part::Glass)))
            for (int i = 0; i < p.brep->m_V.Count(); ++i) tops.push_back(p.brep->m_V[i].point);
    for (const ON_3dPoint& q : tops) {
        bool higher = false;
        for (const ON_3dPoint& o : tops) higher = higher || (std::abs(o.x - q.x) < 0.25 * m && std::abs(o.y - q.y) < 0.25 * m && o.z > q.z + 0.02 * m);
        if (higher) continue;
        double lo = 0, hi = 0;
        if (!rm.at(q.x, q.y, lo, hi)) continue;
        // a pane of the band standing on it (its face spans from this top up to the roof)
        bool glazed = false;
        for (const auto& p : B.pieces)
            if (p.brep && p.kind == "clerestory" && p.part == bld::Part::Glass)
                for (int fi = 0; fi < p.brep->m_F.Count() && !glazed; ++fi) {
                    ON_BoundingBox fb;
                    p.brep->m_F[fi].GetTightBoundingBox(fb);
                    glazed = q.x > fb.m_min.x - 0.3 * m && q.x < fb.m_max.x + 0.3 * m && q.y > fb.m_min.y - 0.3 * m && q.y < fb.m_max.y + 0.3 * m &&
                             fb.m_min.z <= q.z + 0.05 * m && fb.m_max.z > q.z + 0.05 * m;
                }
        if (glazed) continue;
        if (lo - q.z > 0.12 * m) {
            if (std::getenv("C6DBG") && lo - q.z > worstGap) std::printf("    gap at %.2f %.2f z %.2f under %.2f\n", q.x, q.y, q.z, lo);
            ++gaps, worstGap = std::max(worstGap, lo - q.z);
        }
    }
    if (through) std::printf("  %s: %d points stand through the roof (by %.3f m)\n", what, through, worst / m), ok = false;
    if (gaps) std::printf("  %s: %d top corners of the carried-up walls stop under the roof (by %.3f m)\n", what, gaps, worstGap / m), ok = false;
    if (!B.moveGaps.empty()) std::printf("  %s: gaps\n", what), dump(B), ok = false;
    std::printf("  %s: roof %d faces, %d points checked under it%s\n", what, r->brep->m_F.Count(), checked, ok ? "" : " (FAILED)");
    return ok;
}

double measure(const bld::Building& B, const char* m, double metre, bool* measured = nullptr)
{
    Json e = Json::object(), ck = Json::array(), c = Json::object();
    c.set("measure", Json::string(m));
    ck.push(c);
    e.set("check", ck);
    const auto res = dm::checks(e, B, {}, metre);
    if (measured) *measured = !res.empty() && res[0].measured;
    if (!res.empty() && !res[0].measured) std::printf("    %s not measured: %s\n", m, res[0].miss.c_str());
    return res.empty() ? -1 : res[0].value;
}

}  // namespace

// Every profile with every support on a rectangle and an L: a closed solid roof, nothing through it, the walls up to it.
TEST(roof74c6_plane_profiles_and_supports)
{
    struct Case {
        const char* name;
        std::vector<std::pair<const char*, Json>> f;
    };
    const std::vector<Case> profiles = {
        {"flat", {{"profile", S("flat")}, {"rise", N(3)}, {"cantilever", N(6)}, {"taper", N(0.8)}, {"turn", N(12)}}},
        {"sag", {{"profile", S("sag")}, {"sag", N(0.8)}, {"overhang", N(1.5)}}},
        {"dish", {{"profile", S("dish")}, {"sag", N(0.8)}, {"taper", N(0.5)}}},
        {"flare", {{"profile", S("flare")}, {"upturn", N(2.5)}, {"overhang", N(3)}}},
        {"flare-edge", {{"profile", S("flare")}, {"from", S("edge")}, {"overhang", N(1.6)}, {"upturn", N(1)}}},
        {"butterfly", {{"profile", S("butterfly")}, {"pitch", N(10)}, {"overhang", N(1.5)}}},
    };
    const char* supports[] = {"walls", "posts", "centre_column", "edge"};
    for (int plan = 0; plan < 2; ++plan)
        for (const Case& c : profiles)
            for (const char* sup : supports) {
                Json m = Json::object();
                m.set("op", S("roof_plane"));
                for (const auto& [k, v] : c.f) m.set(k, v);
                m.set("support", S(sup));
                if (std::string(sup) == "posts" || std::string(sup) == "edge") m.set("lift", N(2));
                if (std::string(sup) == "walls") m.set("lift", N(0.6));
                const bld::Building B = buildWith(plan == 0 ? kRect : kL, 4.5, {m});
                CHECK(B.ok);
                const std::string what = std::string(plan == 0 ? "rect " : "L ") + c.name + " on " + sup;
                CHECK(roofSound(B, 1, what.c_str()));
                if (std::string(c.name) == "flare-edge") continue;  // the brim stands on the walls' top
                if (std::string(sup) == "posts" || std::string(sup) == "edge" || std::string(sup) == "centre_column") CHECK(countKind(B, bld::Part::Wall, "roof post") == 1);
                if (std::string(sup) == "walls") CHECK(countKind(B, bld::Part::Glass, "clerestory") == 1);
            }
}

// The shed plane's numbers: it rises to the entrance (south) end and reaches out there; its edge is a blade; the
// measures read the tilt, the cantilever and the lift.
TEST(roof74c6_plane_measures)
{
    const bld::Building B = buildWith(kRect, 4.5,
                                      {moveOf("roof_plane", {{"profile", S("flat")}, {"rise", N(3)}, {"cantilever", N(6)}, {"overhang", N(0.5)}, {"taper", N(0.8)},
                                                             {"axis", S("short")}, {"toward", S("s")}, {"lift", N(0.8)}})});
    CHECK(B.ok);
    dump(B);
    const bld::Piece* r = shapedRoof(B);
    CHECK(r != nullptr);
    if (!r) return;
    ON_BoundingBox bb;
    r->brep->GetTightBoundingBox(bb);
    std::printf("  roof box %.2f..%.2f x %.2f..%.2f, z %.2f..%.2f\n", bb.m_min.x, bb.m_max.x, bb.m_min.y, bb.m_max.y, bb.m_min.z, bb.m_max.z);
    CHECK(bb.m_min.y < -6.3 && bb.m_min.y > -6.7);  // 6 m out to the south past 0.5 m of overhang
    CHECK(bb.m_max.y > 12.4 && bb.m_max.y < 12.6);
    // the high end is the south one
    RoofMesh rm;
    rm.mesh = dn::meshOfBrep(*r->brep, 0.01);
    double lo = 0, hiS = 0, hiN = 0;
    CHECK(rm.at(12, -6.0, lo, hiS));
    const double bladeS = hiS - lo;
    CHECK(rm.at(12, 12.3, lo, hiN));
    std::printf("  top south %.2f north %.2f, the blade at the south end %.3f m\n", hiS, hiN, bladeS);
    CHECK(hiS > hiN + 2.5);
    CHECK(bladeS < 0.12);
    const double tilt = measure(B, "roof_tilt", 1), over = measure(B, "roof_overhang_max", 1), lift = measure(B, "roof_lift", 1);
    std::printf("  roof_tilt %.2f, roof_overhang_max %.2f, roof_lift %.2f\n", tilt, over, lift);
    CHECK(std::abs(tilt - std::atan(3.0 / 19.0) * 180 / ON_PI) < 1.0);
    CHECK(std::abs(over - 6.5) < 0.2);
    CHECK(std::abs(lift - 0.8) < 0.1);
    // turned: the roof is off the walls by the angle
    const bld::Building T = buildWith(kRect, 4.5, {moveOf("roof_plane", {{"turn", N(15)}, {"rise", N(2)}})});
    CHECK(roofSound(T, 1, "turned"));
    const bld::Piece* tr = shapedRoof(T);
    CHECK(tr != nullptr);
    if (tr) {
        // its long edges are not parallel to the walls: an edge of the roof's lowest corner runs at 15 deg
        double best = 90;
        for (int i = 0; i < tr->brep->m_E.Count(); ++i) {
            const ON_BrepEdge& e = tr->brep->m_E[i];
            ON_3dVector d = e.PointAtEnd() - e.PointAtStart();
            d.z = 0;
            if (d.Length() < 5 || !d.Unitize()) continue;
            const double a = std::acos(std::min(1.0, std::abs(d.x))) * 180 / ON_PI;
            best = std::min(best, std::min(a, 90 - a));
        }
        std::printf("  turned: edges %.1f deg off the walls\n", best);
        CHECK(std::abs(best - 15) < 1);
    }
}

// The sagging, dished and butterfly roofs are lower in the middle; the floating one stands over the deck on posts.
TEST(roof74c6_lower_in_the_middle_and_floating)
{
    for (const char* prof : {"sag", "dish", "butterfly"}) {
        const bld::Building B = buildWith(kRect, 4.5, {moveOf("roof_plane", {{"profile", S(prof)}, {"sag", N(1)}, {"pitch", N(10)}, {"overhang", N(1)}})});
        CHECK(roofSound(B, 1, prof));
        const bld::Piece* r = shapedRoof(B);
        if (!r) continue;
        RoofMesh rm;
        rm.mesh = dn::meshOfBrep(*r->brep, 0.01);
        double lo = 0, hiMid = 0, hiEdge = 0;
        CHECK(rm.at(12, 6.6, lo, hiMid));
        CHECK(rm.at(0.5, 0.5, lo, hiEdge));
        std::printf("  %s: middle %.2f, edge %.2f, tilt %.1f\n", prof, hiMid, hiEdge, measure(B, "roof_tilt", 1));
        CHECK(hiMid < hiEdge - 0.3);
        CHECK(measure(B, "roof_tilt", 1) < 2);
    }
    // floating 2.5 m over the roof deck on posts (a butterfly over a hotel's roof terrace): the deck and its parapet stay
    const bld::Building F = buildWith(kRect, 9, {moveOf("roof_plane", {{"profile", S("butterfly")}, {"support", S("posts")}, {"lift", N(2.5)}, {"overhang", N(1.5)}})});
    CHECK(roofSound(F, 1, "floating butterfly"));
    CHECK(countKind(F, bld::Part::Roof, "roof") == 1);
    const double lift = measure(F, "roof_lift", 1);
    std::printf("  floating: roof_lift %.2f\n", lift);
    CHECK(lift > 1.5 && lift < 3);
    CHECK(countKind(F, bld::Part::Glass, "clerestory") == 0);
}

// The wavy roof: waves and a row of vaults on a long plan count their crests, closed or exposed (glass under the section);
// a free shell lands at its corners and clears the building.
TEST(roof74c6_wavy_roofs)
{
    for (const char* prof : {"wave", "arch"})
        for (const char* edge : {"closed", "exposed"}) {
            const bld::Building B =
                buildWith(kLong, 6, {moveOf("wavy_roof", {{"profile", S(prof)}, {"count", N(prof[0] == 'w' ? 6 : 12)}, {"amplitude", N(prof[0] == 'w' ? 1 : 1.3)}, {"edge", S(edge)}})});
            const std::string what = std::string(prof) + " " + edge;
            CHECK(roofSound(B, 1, what.c_str()));
            const double waves = measure(B, "roof_wave_count", 1);
            if (const bld::Piece* rr = shapedRoof(B)) {
                // its box is the roof's (the end caps' planes cut to them, not squares as long as the roof)
                const ON_BoundingBox lb = rr->brep->BoundingBox();
                std::printf("  %s: box z %.2f..%.2f\n", what.c_str(), lb.m_min.z, lb.m_max.z);
                CHECK(lb.m_max.z - lb.m_min.z < 2.5);
            }
            std::printf("  %s: roof_wave_count %.0f\n", what.c_str(), waves);
            CHECK(waves == (prof[0] == 'w' ? 6 : 12));
            CHECK((countKind(B, bld::Part::Glass, "clerestory") == 1) == (std::string(edge) == "exposed"));
        }
    // the waves along the short side, on columns at the troughs
    const bld::Building C = buildWith(kRect, 4.5, {moveOf("wavy_roof", {{"direction", S("short")}, {"wavelength", N(4)}, {"support", S("columns")}, {"overhang", N(1)}})});
    CHECK(roofSound(C, 1, "short waves on columns"));
    CHECK(measure(C, "roof_wave_count", 1) == 3);
    CHECK(countKind(C, bld::Part::Wall, "roof post") == 1);
    // the shell: 3 waves, landing at its corners (its foot on the ground), clearing the building
    const bld::Building Sh = buildWith(kLong, 8, {moveOf("wavy_roof", {{"kind", S("shell")}, {"count", N(3)}, {"amplitude", N(4)}, {"lift", N(2)}})});
    CHECK(Sh.ok);
    const bld::Piece* r = shapedRoof(Sh);
    CHECK(r != nullptr);
    if (r) {
        CHECK(r->brep->IsSolid() && r->brep->IsValid());
        ON_BoundingBox bb;
        r->brep->GetTightBoundingBox(bb);
        RoofMesh rm;
        rm.mesh = dn::meshOfBrep(*r->brep, 0.02);
        double lo = 1e300, hi = 0, minUnder = 1e300;
        for (double x = 0.5; x < 60; x += 3)
            for (double y = 0.5; y < 14; y += 3)
                if (rm.at(x, y, lo, hi)) minUnder = std::min(minUnder, lo);
        std::printf("  shell: z %.2f..%.2f, lowest underside over the building %.2f, waves %.0f\n", bb.m_min.z, bb.m_max.z, minUnder, measure(Sh, "roof_wave_count", 1));
        CHECK(std::abs(bb.m_min.z) < 0.05);
        CHECK(minUnder > 8 + 0.3 + 1.5);
        CHECK(measure(Sh, "roof_wave_count", 1) == 3);
    }
    CHECK(roofSound(Sh, 1, "shell"));
}

// Metres and millimetres: the same pieces and measures.
TEST(roof74c6_units)
{
    const std::vector<Json> plane = {moveOf("roof_plane", {{"profile", S("sag")}, {"rise", N(2)}, {"cantilever", N(4)}, {"taper", N(0.6)}, {"support", S("posts")}, {"lift", N(1.5)}})};
    const std::vector<Json> wave = {moveOf("wavy_roof", {{"profile", S("arch")}, {"count", N(8)}, {"edge", S("exposed")}})};
    for (const auto* moves : {&plane, &wave}) {
        const bld::Building a = buildWith(kRect, 4.5, *moves, 1), b = buildWith(kRect, 4.5, *moves, 1000);
        CHECK(a.ok && b.ok);
        CHECK(a.pieces.size() == b.pieces.size());
        CHECK(roofSound(b, 1000, "millimetres"));
        for (const char* m : {"roof_tilt", "roof_overhang_max", "roof_wave_count", "roof_lift"}) {
            bool ma = false, mb = false;
            const double va = measure(a, m, 1, &ma), vb = measure(b, m, 1000, &mb);
            CHECK(ma == mb);
            if (ma) {
                std::printf("  %s: m %.3f, mm %.3f\n", m, va, vb);
                CHECK(std::abs(va - vb) < 0.02 * std::max(1.0, std::abs(va)));
            }
        }
    }
}

// The library: the ops and their parameters known to the design moves' table, written in a style, described.
TEST(roof74c6_library)
{
    CHECK(dm::paramsOf("roof_plane") != nullptr);
    CHECK(dm::paramsOf("wavy_roof") != nullptr);
    CHECK(mv::info("roof_plane") != nullptr && mv::info("wavy_roof") != nullptr);
    const std::string t = mv::movesText();
    CHECK(t.find("roof_plane") != std::string::npos && t.find("wavy_roof") != std::string::npos);
    // a wrong word is a gap that says why
    const bld::Building B = buildWith(kRect, 4.5, {moveOf("roof_plane", {{"profile", S("dome")}})});
    CHECK(said(B.moveGaps, "profile is flat, sag, dish, flare or butterfly"));
    // a style with both moves and every field they take passes the style schema (apply_move and ArchMove check it)
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    CHECK(mv::withMove(style, moveOf("roof_plane", {{"profile", S("flare")}, {"turn", N(10)}, {"rise", N(2)}, {"toward", S("s")}, {"cantilever", N(4)}, {"taper", N(0.5)},
                                                    {"sag", N(1)}, {"pitch", N(9)}, {"upturn", N(2)}, {"from", S("spine")}, {"lift", N(1)}, {"support", S("posts")},
                                                    {"spacing", N(5)}, {"column", N(0.2)}, {"axis", S("short")}, {"overhang", N(1)}, {"thickness", N(0.3)}}),
                       withIt, why));
    style = withIt;
    CHECK(mv::withMove(style, moveOf("wavy_roof", {{"profile", S("arch")}, {"count", N(5)}, {"wavelength", N(3)}, {"amplitude", N(1)}, {"direction", S("long")},
                                                   {"edge", S("exposed")}, {"kind", S("roof")}, {"height", N(12)}, {"support", S("columns")}}),
                       withIt, why));
    const std::vector<std::string> errs = st::validate(withIt);
    for (const auto& e2 : errs) std::printf("  schema: %s\n", e2.c_str());
    CHECK(errs.empty());
    bool listed = false;
    for (const auto& [n, w] : dm::measures()) listed = listed || n == "roof_wave_count";
    CHECK(listed);
}

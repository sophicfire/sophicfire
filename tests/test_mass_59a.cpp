// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59A (docs/commands/batch59_curved_architecture.md, "59A 体块形操作"): masses that are not upright boxes, as true
// geometry (core/arch/MassForm.h): reading the ops; twist, lean, taper / pyramid / inverted, bend, round, ramp and pull,
// pixel, stack, path; their order and refusals; millimetre and metre models alike; Building Rules cutting its storeys
// out of a style's twisted mass; the arch.mass node and the MassForm command.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Measure.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassForm.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
using bld::Pt;
using bld::Region;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }
Region rect(double x0, double y0, double x1, double y1) { return Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}}; }

double volumeOf(const ON_Brep& b)
{
    return dn::brepVolume(b).value;
}

double volumeOf(const ms::Form& F)
{
    double v = 0;
    for (const auto& p : F.pieces) v += volumeOf(*p.brep);
    return v;
}

ms::Form make(const std::string& ops, double m = 1, Region plan = rect(0, 0, 20, 20), double H = 140, int storeys = 40)
{
    ms::Request rq;
    rq.m = m, rq.tol = 1e-3 * m;
    for (Pt& p : plan.outer) p = Pt(p.x * m, p.y * m);
    for (auto& h : plan.holes)
        for (Pt& p : h) p = Pt(p.x * m, p.y * m);
    rq.plan = plan, rq.height = H * m, rq.storeys = storeys;
    std::string why;
    if (!ms::parseOps(ops, m, rq.ops, why)) {
        ms::Form F;
        F.why = "read: " + why;
        return F;
    }
    return ms::makeForm(rq);
}

bool solidAll(const ms::Form& F)
{
    for (const auto& p : F.pieces)
        if (!p.brep || !p.brep->IsSolid() || !p.brep->IsValid()) return false;
    return !F.pieces.empty();
}

Pt centreAt(const ms::Form& F, double z)
{
    Region r;
    if (!F.planAt(z, r)) return Pt(1e9, 1e9);
    return dn::urban::centroid(r.outer);
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN59A_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId add(const ON_Geometry& g)
    {
        doc.beginUndo("add");
        const dn::ObjectId id = doc.add(g);
        doc.endUndo();
        return id;
    }
};

}  // namespace

TEST(mass_59a_reading_ops)
{
    std::vector<ms::Op> ops;
    std::string why;
    CHECK(ms::parseOps("twist 90 about=NE; lean=8,toward=N,from=10\ntaper 0.6", 1, ops, why));
    CHECK(ops.size() == 3);
    if (ops.size() == 3) {
        CHECK(ops[0].op == "twist" && ops[0].angle == 90 && ops[0].about == "NE");
        CHECK(ops[1].op == "lean" && ops[1].angle == 8 && ops[1].toward == "N" && ops[1].from == 10);
        CHECK(ops[2].op == "taper" && near(ops[2].scale, 0.6, 1e-12));
    }
    // A ramp's slope as 1:12; a compass word bare.
    CHECK(ms::parseOps("ramp 1:12 S", 1, ops, why) && ops.size() == 1 && near(ops[0].slope, 1.0 / 12, 1e-12) && ops[0].toward == "S");
    // Lengths in model units: a 4 m radius in a millimetre model is 4000.
    CHECK(ms::parseOps("round 4000", 1000, ops, why) && near(ops[0].radius, 4, 1e-12));
    CHECK(ms::parseOps("pixel 7500 rule=random/sun share=0.2 seed=3 colours=#ff0000/#00ff00", 1000, ops, why));
    CHECK(near(ops[0].cell, 7.5, 1e-12) && ops[0].rule == "random sun" && ops[0].seed == 3 && ops[0].colours == "#ff0000 #00ff00");
    // A style's JSON (metres).
    CHECK(ms::parseOps(R"([{"op": "twist", "angle": 45, "per": "storey"}, {"op": "ramp", "slope": 0.1, "toward": "E"}])", 1000, ops, why));
    CHECK(ops.size() == 2 && ops[0].per == "storey" && near(ops[1].slope, 0.1, 1e-12));
    // Wrong words are named.
    CHECK(!ms::parseOps("spin 90", 1, ops, why) && has(why, "not a mass operation"));
    CHECK(!ms::parseOps("twist 90 colour=red", 1, ops, why) && has(why, "no setting \"colour\""));
    CHECK(!ms::parseOps("lean eight", 1, ops, why) && has(why, "not one of its values"));
    // Written back and read again: the same.
    CHECK(ms::parseOps("lean 8 toward=E from=3", 1000, ops, why));
    std::vector<ms::Op> again;
    CHECK(ms::parseOps(ms::opText(ops[0], 1000), 1000, again, why) && again.size() == 1 && again[0].angle == 8 && again[0].toward == "E" && again[0].from == 3);
}

TEST(mass_59a_twist)
{
    // A 20 m square tower, 40 storeys, twisted 45 degrees about its centre: one solid, four twisted ruled sides and two
    // flat ends; every section the square turned (the volume of the prism); the top a quarter turn of 45 degrees.
    const ms::Form F = make("twist 45");
    CHECK(F.ok && solidAll(F));
    if (!F.ok) return std::printf("    %s\n", F.why.c_str()), void();
    CHECK(F.pieces.size() == 1 && F.faces == 6);
    CHECK(near(volumeOf(F), 400.0 * 140, 400.0 * 140 * 0.002));
    Region top;
    CHECK(F.planAt(139, top));
    // A corner of the top section: the square's (0,0) corner turned by about 44.7 degrees round (10,10).
    double best = 0;
    for (const Pt& p : top.outer) best = std::max(best, std::atan2(p.y - 10, p.x - 10));
    const double expect = std::atan2(-10, -10) + 45 * ON_PI / 180 * 139 / 140 + 2 * ON_PI;
    bool turned = false;
    for (const Pt& p : top.outer) turned = turned || near(std::atan2(p.y - 10, p.x - 10) + 2 * ON_PI, expect, 0.01) || near(std::atan2(p.y - 10, p.x - 10), expect - 2 * ON_PI, 0.01);
    CHECK(turned);
    (void)best;
    CHECK(near(top.area(), 400, 1.0));
    // The side faces are not flat (twisted), the ends are.
    int planar = 0;
    for (int i = 0; i < F.pieces[0].brep->m_F.Count(); ++i) planar += F.pieces[0].brep->m_F[i].IsPlanar() ? 1 : 0;
    CHECK(planar == 2);
    // Per storey: 2 degrees a storey over 40 storeys is 80 in all; more than 45 a storey is refused.
    const ms::Form G = make("twist 2 per=storey");
    CHECK(G.ok && has(G.notes.empty() ? "" : G.notes[0], "twist 80"));
    const ms::Form bad = make("twist 50 per=storey");
    CHECK(!bad.ok && has(bad.why, "shear apart"));
    // About a corner: the corner stays put.
    const ms::Form C = make("twist 90 about=SW");
    CHECK(C.ok);
    Region t;
    if (C.ok && C.planAt(139.9, t)) {
        bool corner = false;
        for (const Pt& p : t.outer) corner = corner || p.DistanceTo(Pt(0, 0)) < 0.05;
        CHECK(corner);
    }
    // Stepped: each storey an upright prism.
    const ms::Form S = make("twist 45 mode=stepped", 1, rect(0, 0, 20, 20), 35, 10);
    CHECK(S.ok && S.pieces.size() == 10 && S.faces == 60);
}

TEST(mass_59a_lean_taper_pyramid)
{
    // Leaning 10 degrees north from storey 20 of 40: walls truly sloped (planar, not upright), the top shifted north by
    // tan 10 x 70 m; the lower part upright.
    const ms::Form L = make("lean 10 toward=N from=20");
    CHECK(L.ok && solidAll(L));
    if (!L.ok) return std::printf("    %s\n", L.why.c_str()), void();
    CHECK(L.faces == 10);
    const Pt c0 = centreAt(L, 10), c1 = centreAt(L, 139);
    CHECK(near(c0.y, 10, 0.01) && near(c1.y - 10, std::tan(10 * ON_PI / 180) * 69, 0.05) && near(c1.x, 10, 0.01));
    int sloped = 0;
    for (int i = 0; i < L.pieces[0].brep->m_F.Count(); ++i) {
        const ON_BrepFace& f = L.pieces[0].brep->m_F[i];
        ON_3dVector nrm = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        if (std::fabs(nrm.z) > 0.1 && std::fabs(nrm.z) < 0.9) ++sloped;
    }
    CHECK(sloped == 2);  // the north and south walls above storey 20 (east and west lean within their own plane)
    CHECK(near(volumeOf(L), 400.0 * 140, 1));  // a sheared prism keeps its volume
    CHECK(!make("lean 65").ok);
    // Taper to 0.5 about the centre: a frustum.
    const ms::Form T = make("taper 0.5");
    CHECK(T.ok && solidAll(T) && T.faces == 6);
    CHECK(near(volumeOf(T), 140.0 / 3 * (400 + 100 + 200), 1));
    // Pyramid: to a point, four triangles and the foot.
    const ms::Form P = make("pyramid", 1, rect(0, 0, 30, 30), 40, 10);
    CHECK(P.ok && solidAll(P) && P.faces == 5);
    CHECK(near(volumeOf(P), 900.0 * 40 / 3, 1));
    // Inverted: larger at the top; about the south side it keeps the south wall upright.
    const ms::Form I = make("inverted 1.5 about=S", 1, rect(0, 0, 20, 20), 35, 10);
    CHECK(I.ok && solidAll(I));
    Region top;
    if (I.ok && I.planAt(34.9, top)) {
        ON_BoundingBox bb;
        for (const Pt& p : top.outer) bb.Set(ON_3dPoint(p.x, p.y, 0), true);
        CHECK(near(bb.m_min.y, 0, 0.01) && near(bb.m_max.y - bb.m_min.y, 30, 0.2));
    }
    CHECK(!make("inverted 0.5").ok);
    // A point on a curved plan is refused (say scale=0.05).
    CHECK(has(make("round shape=ellipse; pyramid").why, "scale=0.05"));
}

TEST(mass_59a_bend_round)
{
    // Bent 60 degrees toward the east over a 40-storey slab (20 x 12): the top's centre east of the foot, the top tilted.
    const ms::Form B = make("bend 60 toward=E", 1, rect(0, 0, 12, 20), 140, 40);
    CHECK(B.ok && solidAll(B));
    if (!B.ok) return std::printf("    %s\n", B.why.c_str()), void();
    ON_BoundingBox bb = B.pieces[0].brep->BoundingBox();
    const double R = 140 / (ON_PI / 3);
    CHECK(near(bb.m_max.z, R * std::sin(ON_PI / 3) + 6 * std::sin(ON_PI / 3), 0.5));
    CHECK(bb.m_max.x > 6 + R * (1 - std::cos(ON_PI / 3)) - 1);
    // Tighter than the block is deep: refused.
    const ms::Form tight = make("bend radius=5 toward=E", 1, rect(0, 0, 12, 20), 140, 40);
    CHECK(!tight.ok && has(tight.why, "fold"));
    // Bend before twist: refused, the order named.
    CHECK(has(make("bend 30; twist 20").why, "before bend"));
    // Rounded corners: area less the corners' (4 - pi) r^2.
    const ms::Form R4 = make("round 4", 1, rect(0, 0, 30, 20), 20, 5);
    CHECK(R4.ok && solidAll(R4));
    CHECK(near(volumeOf(R4), (600 - (4 - ON_PI) * 16) * 20, 1));
    CHECK(has(make("round 12", 1, rect(0, 0, 30, 20), 20, 5).why, "does not fit"));
    // Capsule and ellipse in the plan's box.
    const ms::Form cap = make("round shape=capsule", 1, rect(0, 0, 30, 20), 20, 5);
    CHECK(cap.ok && near(volumeOf(cap), (ON_PI * 100 + 10 * 20) * 20, 1));
    const ms::Form el = make("round ellipse; twist 30", 1, rect(0, 0, 30, 20), 20, 5);
    CHECK(el.ok && solidAll(el) && near(volumeOf(el), ON_PI * 15 * 10 * 20, 2));
    // Only some corners.
    const ms::Form two = make("round 4 corners=NE/SW", 1, rect(0, 0, 30, 20), 20, 5);
    CHECK(two.ok && near(volumeOf(two), (600 - (4 - ON_PI) * 8) * 20, 1));
}

TEST(mass_59a_ramp_pull)
{
    // A ramp rising north at 1:12 over a 60 m deep block 10 m tall: from 5 m to 10 m; walkable.
    const ms::Form R = make("ramp 1:12 toward=N", 1, rect(0, 0, 30, 60), 10, 3);
    CHECK(R.ok && solidAll(R));
    if (!R.ok) return std::printf("    %s\n", R.why.c_str()), void();
    CHECK(near(R.slope, 1.0 / 12, 1e-9) && R.walkable);
    CHECK(near(volumeOf(R), 30 * 60 * (5 + 10) / 2.0, 3));
    // Steeper than 1:12: said not walkable.
    const ms::Form S = make("ramp 1:8 toward=S", 1, rect(0, 0, 30, 60), 10, 3);
    CHECK(S.ok && !S.walkable);
    bool said = false;
    for (const auto& n : S.notes) said = said || has(n, "not walkable");
    CHECK(said);
    // Pull the north-east corner up from 8 m (a pyramid pull): planar roof, sloped.
    const ms::Form P = make("pull low=8 toward=NE", 1, rect(0, 0, 40, 40), 60, 18);
    CHECK(P.ok && solidAll(P) && P.slope > 0 && !P.walkable);
    if (P.ok) {
        CHECK(near(P.height, 60, 0.01));
    }
    // A low end above the top: refused.
    CHECK(!make("pull low=80", 1, rect(0, 0, 40, 40), 60, 18).ok);
    // Twisted, then a ramp: the cut works on the curved walls too.
    const ms::Form TR = make("twist 30; ramp 1:4 toward=E", 1, rect(0, 0, 20, 20), 40, 12);
    CHECK(TR.ok && solidAll(TR));
}

TEST(mass_59a_pixel)
{
    // A 30 x 18 slab of 10 storeys in 6 m cells: 5 x 3 a storey; random removal with a seed is the same twice; cells
    // coloured; the ground storey kept whole.
    const ms::Form A = make("pixel 6 rule=random share=0.25 seed=7", 1, rect(0, 0, 30, 18), 35, 10);
    const ms::Form B = make("pixel 6 rule=random share=0.25 seed=7", 1, rect(0, 0, 30, 18), 35, 10);
    CHECK(A.ok && B.ok && A.pieces.size() == B.pieces.size());
    if (!A.ok) return std::printf("    %s\n", A.why.c_str()), void();
    CHECK(A.pieces.size() < 150 && A.pieces.size() > 90);
    int ground = 0;
    for (const auto& p : A.pieces) {
        ground += p.storey == 0 ? 1 : 0;
        CHECK(p.kind == "cell" && p.colour != ON_Color::UnsetColor && p.brep->m_F.Count() == 6);
    }
    CHECK(ground == 15);
    // Sun terraces toward the south: the top storey loses the most rows on the south.
    const ms::Form S = make("pixel 6 rule=sun toward=S", 1, rect(0, 0, 30, 18), 35, 10);
    CHECK(S.ok);
    Region top, low;
    CHECK(S.planAt(33, top) && S.planAt(2, low));
    CHECK(top.area() < low.area());
    // By hand, outside the grid: refused with the grid's size.
    CHECK(has(make("pixel 6 cells=9:0:0", 1, rect(0, 0, 30, 18), 35, 10).why, "outside the grid"));
    const ms::Form H = make("pixel 6 cells=0:0:9/1:0:9 colours=none", 1, rect(0, 0, 30, 18), 35, 10);
    CHECK(H.ok && H.pieces.size() == 148 && H.pieces[0].colour == ON_Color::UnsetColor);
    // A view through the middle, pushed cells, alternate storeys slid.
    const ms::Form V = make("pixel 6 rule=view/push seed=2 shift=1.5", 1, rect(0, 0, 30, 18), 35, 10);
    CHECK(V.ok && V.pieces.size() < 150);
    // Cells on a twisted tower turn with it.
    const ms::Form T = make("twist 40; pixel 5 rule=none", 1, rect(0, 0, 20, 20), 35, 10);
    CHECK(T.ok && T.pieces.size() == 160);
    // The storey's plan for Building Rules: the cells' union.
    Region st;
    CHECK(A.planAt(1.75, st) && near(st.area(), 540, 0.5));
}

TEST(mass_59a_stack_path)
{
    // Four boxes of three storeys, turned 15 degrees each way in turn: four solids, each resting on the one below.
    const ms::Form S = make("stack 4 angle=15", 1, rect(0, 0, 40, 16), 42, 12);
    CHECK(S.ok && solidAll(S) && S.pieces.size() == 4);
    if (!S.ok) return std::printf("    %s\n", S.why.c_str()), void();
    for (const auto& p : S.pieces) CHECK(p.kind == "box");
    // Shifted off the box below: refused.
    CHECK(has(make("stack 4 shift=60", 1, rect(0, 0, 40, 16), 42, 12).why, "rests on nothing"));
    // A ring 10 m wide round a 30 m radius: the annulus's area.
    const ms::Form R = make("path ring width=10 radius=30", 1, rect(0, 0, 80, 80), 20, 6);
    CHECK(R.ok && solidAll(R));
    if (!R.ok) std::printf("    ring: %s\n", R.why.c_str());
    CHECK(near(volumeOf(R), ON_PI * (35 * 35 - 25 * 25) * 20, 20));
    // With a gap toward the south: a C.
    const ms::Form C = make("path ring width=10 radius=30 gap=60 toward=S", 1, rect(0, 0, 80, 80), 20, 6);
    CHECK(C.ok && solidAll(C) && volumeOf(C) < volumeOf(R));
    // A snake, 100 m long, 12 m wide, one and a half waves.
    const ms::Form N = make("path snake width=12 length=100 amplitude=10 waves=1.5", 1, rect(0, 0, 100, 40), 18, 5);
    CHECK(N.ok && solidAll(N));
    CHECK(N.ok && volumeOf(N) > 100 * 12 * 18);  // longer than its straight length
    // Too tight a snake: refused with the reason.
    CHECK(has(make("path snake width=20 length=60 amplitude=20 waves=3", 1, rect(0, 0, 60, 40), 18, 5).why, "cross itself"));
}

TEST(mass_59a_units)
{
    // The same ops in a millimetre model give the same mass scaled by 1000.
    const char* ops = "twist 30; lean 6 toward=E from=4; round 2";
    const ms::Form a = make(ops, 1, rect(0, 0, 24, 18), 42, 12);
    const ms::Form b = make("twist 30; lean 6 toward=E from=4; round 2000", 1000, rect(0, 0, 24, 18), 42, 12);
    CHECK(a.ok && b.ok && a.faces == b.faces);
    CHECK(near(volumeOf(b) / 1e9, volumeOf(a), volumeOf(a) * 1e-4));
    const ms::Form pa = make("pixel 6 rule=random seed=4", 1, rect(0, 0, 30, 18), 35, 10);
    const ms::Form pb = make("pixel 6000 rule=random seed=4", 1000, rect(0, 0, 30, 18), 35, 10);
    CHECK(pa.ok && pb.ok && pa.pieces.size() == pb.pieces.size());
}

TEST(mass_59a_building_rules_and_style)
{
    // Building Rules with a style's twist: each storey's plan is the twisted mass's section (turned more storey by
    // storey); the building is made.
    bld::Rules r;
    bld::Rules::MassOp tw;
    tw.op = "twist", tw.angle = 60;
    r.massing.push_back(tw);
    r.storeys = 20;
    r.detail = "simple";
    bld::Input in;
    in.footprint = rect(0, 0, 24, 24);
    const bld::Building B = bld::build(in, r, 0.001);
    CHECK(B.ok);
    if (!B.ok) return std::printf("    %s\n", B.why.c_str()), void();
    CHECK(B.storeys.size() == 20);
    auto angleOf = [](const Region& g) {
        // the direction of the first long edge
        const Pt a = g.outer[0], b = g.outer[1];
        return std::atan2(b.y - a.y, b.x - a.x);
    };
    const double a0 = angleOf(B.storeys[0].plan), a1 = angleOf(B.storeys[19].plan);
    double d = std::fmod(std::fabs(a1 - a0) * 180 / ON_PI, 90);
    d = std::min(d, 90 - d);
    CHECK(d > 20);  // turned (near 60, mod the square's symmetry)
    // A bad op in a style is refused with the reason.
    bld::Rules bad;
    bld::Rules::MassOp tb;
    tb.op = "twist", tb.angle = 60, tb.per = "storey";
    bad.massing.push_back(tb);
    const bld::Building X = bld::build(in, bad, 0.001);
    CHECK(!X.ok && has(X.why, "shear apart"));
    // A style with the new ops passes the format check.
    const char* style = R"({"id": "test-twist", "parent": "neutral", "massing": {"ops": [{"op": "twist", "angle": 40, "about": "NE"},
        {"op": "ramp", "slope": 0.0833, "toward": "S"}, {"op": "pixel", "cell": 7.5, "rule": "random sun", "share": 0.2, "seed": 4, "colours": "bright"}]}})";
    const auto v = dn::json::parse(style);
    CHECK(v && dn::arch::style::validate(*v).empty());
    if (v)
        for (const auto& p : dn::arch::style::validate(*v)) std::printf("    %s\n", p.c_str());
    const auto w = dn::json::parse(R"({"id": "test-bad", "parent": "neutral", "massing": {"ops": [{"op": "twirl"}]}})");
    CHECK(w && !dn::arch::style::validate(*w).empty());
}

TEST(mass_59a_node_and_command)
{
    // The node: a 30 x 30 square curve, twist 90 and taper 0.6, in a millimetre model.
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.mass");
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(30000, 0, 0), ON_3dPoint(30000, 30000, 0), ON_3dPoint(0, 30000, 0), ON_3dPoint(0, 0, 0)}) pl.Append(p);
    std::shared_ptr<const ON_Geometry> c(new ON_PolylineCurve(pl));
    CHECK(g.setValue(n, "Footprint", dn::nodes::Data{dn::nodes::Value::geometry(c)}));
    CHECK(g.setValue(n, "Ops", dn::nodes::Data{dn::nodes::Value::text("twist 90; taper 0.6")}));
    CHECK(g.setValue(n, "Height", dn::nodes::Data{dn::nodes::Value::number(90000)}));
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* st = g.state(n);
    CHECK(st && st->error.empty());
    if (st && !st->error.empty()) std::printf("    %s\n", st->error.c_str());
    if (st && st->error.empty()) {
        CHECK(st->outputs[0].size() == 1 && st->outputs[1].size() == 1);
        CHECK(st->outputs[3].size() == 1 && st->outputs[3][0].asInteger() && *st->outputs[3][0].asInteger() == 6);
    }
    // A wrong op: the node says why.
    CHECK(g.setValue(n, "Ops", dn::nodes::Data{dn::nodes::Value::text("twist 90 spin=2")}));
    dn::nodes::Evaluator ev2(g);
    ev2.runAll(ctx);
    st = g.state(n);
    CHECK(st && has(st->error, "no setting \"spin\""));

    // The command: a footprint curve, ops typed with no spaces.
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Meters);
    ON_Polyline sq;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(24, 0, 0), ON_3dPoint(24, 16, 0), ON_3dPoint(0, 16, 0), ON_3dPoint(0, 0, 0)}) sq.Append(p);
    const dn::ObjectId id = s.add(ON_PolylineCurve(sq));
    s.doc.setSelection({id});
    const size_t before = s.doc.objects().size();
    std::string said = s.line("MassForm Ops=lean=8,toward=N;round=3 Height=42 Enter");
    CHECK(has(said, "MassForm: 1 pieces"));
    CHECK(s.doc.objects().size() == before + 1);
    // A typed op that is no option is added to Ops; a wrong one is named.
    s.doc.setSelection({id});
    said = s.line("MassForm Ops=- twist=45 Height=30 Enter");
    CHECK(has(said, "MassForm: 1 pieces"));
    s.doc.setSelection({id});
    said = s.line("MassForm Ops=- spin=4 Escape");
    CHECK(has(said, "neither an option nor an operation"));
    // Pixel cells coloured in the document.
    s.doc.setSelection({id});
    said = s.line("MassForm Ops=pixel=4,rule=none Height=12 StoreyHeight=3 Enter");
    CHECK(has(said, "pieces"));
    int coloured = 0;
    for (const auto& o : s.doc.objects()) coloured += o.color != ON_Color::UnsetColor ? 1 : 0;
    CHECK(coloured == 6 * 4 * 4);
}


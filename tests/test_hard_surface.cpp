// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34D (docs/commands/ai_freeform.md, 硬表面): grooves (a parting line across several faces, its width and depth
// measured back, its lips filleted or blended G2), recesses (pressed in, drafted, a pad raised, the rim chamfered),
// Boolean with Fillet= (the seams rounded and measured), FilletChain (the edges round a face; a radius spread along a
// chain), BlendEdge on a ring of edges meeting at corners and ending when nothing can be blended (gap 3), FilletCorners
// Continuity=Curvature (gap 10), OffsetSrf Solid=Yes on a swept free-form canopy (gap 6).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/CurveCorners.h"
#include "core/Document.h"
#include "core/FilletEdge.h"
#include "core/HardSurface.h"
#include "core/OffsetSrf.h"
#include "core/SurfaceQuality.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
#include "core/Meshing.h"
#include "core/CurveTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int edgeAt(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].PointAt(b.m_E[e].Domain().Mid()).DistanceTo(m) < 1e-6) return e;
    return -1;
}
// The flat face whose plane passes through p with this normal.
int faceFacing(const ON_Brep& b, const ON_3dVector& n, const ON_3dPoint& p)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_Plane pl;
        if (!b.m_F[f].IsPlanar(&pl, 1e-6)) continue;
        if (std::abs(pl.zaxis * n) > 0.999 && std::abs(pl.DistanceTo(p)) < 1e-6) return f;
    }
    return -1;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
};

bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }

// A 20 x 20 x 10 box with its four upright edges rounded with radius 2 (8 side faces).
std::unique_ptr<ON_Brep> roundedBlock()
{
    auto b = box(0, 0, 0, 20, 20, 10);
    std::vector<int> ups;
    for (const ON_3dPoint& m : {P(0, 0, 5), P(20, 0, 5), P(20, 20, 5), P(0, 20, 5)}) ups.push_back(edgeAt(*b, m));
    auto r = dn::filletEdges(*b, ups, 2, tol);
    return std::move(r.brep);
}

}  // namespace

TEST(hard_1_groove_straight_measured)
{
    auto b = box(0, 0, 0, 20, 10, 10);
    ON_LineCurve path(P(4, 5, 10), P(16, 5, 10));
    dn::GrooveOptions o;
    o.width = 2, o.depth = 1;
    const dn::GrooveResult r = dn::cutGroove(*b, path, o, tol);
    CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid());
    if (!r.brep) {
        std::printf("  groove: %s\n", r.why.c_str());
        return;
    }
    const double v = dn::meshVolume(*r.brep);
    std::printf("  groove: volume %.4f, width %.4f .. %.4f, depth %.4f .. %.4f, %d/%d stations, lips %d, floor %d\n", v, r.widthMin, r.widthMax,
                r.depthMin, r.depthMax, r.stationsCut, r.stations, r.lipEdges, r.floorEdges);
    CHECK(std::abs(v - (2000 - 2 * 1 * 12)) < 0.05);
    CHECK(r.stationsCut == 12);
    CHECK(std::abs(r.widthMin - 2) < 0.01 && std::abs(r.widthMax - 2) < 0.01);
    CHECK(std::abs(r.depthMin - 1) < 0.01 && std::abs(r.depthMax - 1) < 0.01);
    CHECK(r.lipEdges == 4);   // round the opening on the top face
    CHECK(r.facesCrossed == 1);
    CHECK(has(r.text(), "width 2") && has(r.text(), "depth 1"));
}

TEST(hard_2_groove_ring_across_eight_faces)
{
    auto body = roundedBlock();
    CHECK(body && body->IsSolid() && body->m_F.Count() == 10);
    if (!body) return;
    // The parting line: round the block at half height, on its 4 flat sides and 4 rounded corners.
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0, 5), P(20, 0, 5), P(20, 20, 5), P(0, 20, 5), P(0, 0, 5)}) pl.Append(p);
    ON_PolylineCurve sq(pl);
    const dn::CornersResult rc = dn::filletCorners(sq, 2, tol, ON_PI / 180);
    CHECK(rc.curve && rc.filleted == 4);
    if (!rc.curve) return;
    dn::GrooveOptions o;
    o.width = 1, o.depth = 0.5;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::GrooveResult r = dn::cutGroove(*body, *rc.curve, o, tol);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid());
    if (!r.brep) {
        std::printf("  ring groove: %s\n", r.why.c_str());
        return;
    }
    std::printf("  ring groove: %s; %d faces, %.2f s\n", r.text().c_str(), r.brep->m_F.Count(), took);
    CHECK(r.closedPath && r.facesCrossed == 8);
    CHECK(r.stationsCut == 12);
    CHECK(std::abs(r.widthMin - 1) < 0.01 && std::abs(r.widthMax - 1) < 0.01);
    CHECK(std::abs(r.depthMin - 0.5) < 0.01 && std::abs(r.depthMax - 0.5) < 0.01);
    CHECK(dn::meshVolume(*r.brep) < dn::meshVolume(*body) - 30);
    CHECK(took < testing::loadScaled(30));
}

TEST(hard_3_groove_command_lips_filleted_and_blended)
{
    // The parting line round the rounded block (a closed path over 8 faces): its lips are two closed loops, rounded,
    // blended (G2) or chamfered by DNURBS's own edge rounding (the app uses OCCT first; tests/occt has the corners).
    for (const char* finish : {"Fillet", "Blend", "Chamfer"}) {
        Session s;
        auto body = roundedBlock();
        if (!body) return;
        const double v0 = dn::meshVolume(*body);
        const dn::ObjectId id = s.doc.add(*body);
        ON_Polyline pl;
        for (const ON_3dPoint& p : {P(0, 0, 5), P(20, 0, 5), P(20, 20, 5), P(0, 20, 5), P(0, 0, 5)}) pl.Append(p);
        ON_PolylineCurve sq(pl);
        const dn::CornersResult rc = dn::filletCorners(sq, 2, tol, ON_PI / 180);
        const dn::ObjectId c = s.doc.add(*rc.curve);
        s.doc.setSelection({id, c});
        s.line(std::string("Groove Width=1 Depth=0.5 Edge=") + finish + " EdgeSize=0.15 FloorRadius=0");
        CHECK(!s.run.active());
        const ON_Brep* b = s.brep(id);
        CHECK(b && b->IsSolid() && b->IsValid());
        std::printf("  Groove Edge=%s: %s", finish, s.said.c_str());
        // DNURBS's own rounding (no OCCT in this test program) may not round lips on fitted walls: then nothing changes
        // and the message says why (tests/occt/test_occt_hard_surface.cpp rounds them with OCCT, as the app does).
        if (has(s.said, "No groove was cut")) {
            CHECK(has(s.said, "Nothing was changed") && std::abs(dn::meshVolume(*s.brep(id)) - v0) < 0.01);
            continue;
        }
        CHECK(has(s.said, "over 8 faces") && has(s.said, "width 1") && has(s.said, "depth 0.5"));
        CHECK(has(s.said, "Lips: 16 edges"));
        CHECK(has(s.said, "new faces"));
        if (std::string(finish) == "Fillet") CHECK(has(s.said, "radius 0.15") && has(s.said, " G1"));
        if (std::string(finish) == "Blend") CHECK(has(s.said, "blended (G2)") && !has(s.said, " 0 G2,"));
        // Batch 35: round a block's sides the groove is a flat ring (depth exactly 0.5, it was 0.4991 .. 0.5); its
        // chamfer round the rounded corners is conical (8 of the 16 faces flat).
        if (std::string(finish) == "Chamfer") CHECK(has(s.said, "chamfered 0.15") && has(s.said, "8 flat"));
        // One undo puts the block back.
        s.run.typed("Undo");
        CHECK(std::abs(dn::meshVolume(*s.brep(id)) - v0) < 0.01);
    }
    // Without a finish: the numbers.
    {
        Session s;
        auto body = roundedBlock();
        const dn::ObjectId id = s.doc.add(*body);
        ON_Polyline pl;
        for (const ON_3dPoint& p : {P(0, 0, 5), P(20, 0, 5), P(20, 20, 5), P(0, 20, 5), P(0, 0, 5)}) pl.Append(p);
        ON_PolylineCurve sq(pl);
        const dn::CornersResult rc = dn::filletCorners(sq, 2, tol, ON_PI / 180);
        const dn::ObjectId c = s.doc.add(*rc.curve);
        s.doc.setSelection({id, c});
        s.line("Groove Width=1 Depth=0.5 Edge=None EdgeSize=0 FloorRadius=0");
        std::printf("  Groove: %s", s.said.c_str());
        CHECK(!s.run.active() && has(s.said, "over 8 faces") && has(s.said, "width 1, depth 0.5.") && has(s.said, "flat ring") && has(s.said, "Lips: 16 edges left sharp"));
    }
    // A failing finish changes nothing and says why.
    Session w;
    const dn::ObjectId id = w.doc.add(*box(0, 0, 0, 20, 10, 10));
    const dn::ObjectId c = w.doc.add(ON_LineCurve(P(4, 5, 10), P(16, 5, 10)));
    w.doc.setSelection({id, c});
    w.line("Groove Width=2 Depth=1 Edge=Fillet EdgeSize=5");
    CHECK(!w.run.active() && has(w.said, "Nothing was changed") && std::abs(dn::meshVolume(*w.brep(id)) - 2000) < 0.01);
}

TEST(hard_4_recess_drafted_pad_and_rim)
{
    auto b = box(0, 0, 0, 20, 10, 10);
    const int top = faceFacing(*b, ON_3dVector(0, 0, 1), P(0, 0, 10));
    CHECK(top >= 0);
    dn::RecessOptions o;
    o.depth = 2, o.margin = 2;
    dn::RecessResult r = dn::recessFace(*b, top, nullptr, o, tol);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) {
        std::printf("  recess: %s\n", r.why.c_str());
        return;
    }
    std::printf("  recess: %s, volume %.3f\n", r.text().c_str(), dn::meshVolume(*r.brep));
    CHECK(std::abs(dn::meshVolume(*r.brep) - (2000 - 16 * 6 * 2)) < 0.05);
    CHECK(std::abs(r.depthMeasured - 2) < 0.01 && std::abs(r.floorArea - 96) < 0.05 && r.rimEdges == 4 && r.floorEdges == 8);
    // Drafted 10 degrees: the floor narrower by 2 tan 10 on each side.
    o.draft = 10;
    r = dn::recessFace(*b, top, nullptr, o, tol);
    CHECK(r.brep && r.brep->IsSolid());
    const double in = 2 * std::tan(10 * ON_PI / 180);
    if (r.brep) {
        std::printf("  drafted: %s\n", r.text().c_str());
        CHECK(std::abs(r.floorArea - (16 - 2 * in) * (6 - 2 * in)) < 0.05 && std::abs(r.depthMeasured - 2) < 0.01);
    }
    // A pad raised 1 inside the border inset 2.
    o.draft = 0, o.depth = -1;
    r = dn::recessFace(*b, top, nullptr, o, tol);
    CHECK(r.brep && r.brep->IsSolid());
    if (r.brep) {
        std::printf("  pad: %s\n", r.text().c_str());
        CHECK(std::abs(r.depthMeasured + 1) < 0.01);
        CHECK(std::abs(dn::meshVolume(*r.brep) - (2000 + 96)) < 0.05);
    }
    // A round pad (a circle outline) raised 1.5, drafted 5 degrees, its rim (where it meets the face) chamfered 0.2.
    ON_Circle circle(ON_Plane(P(10, 5, 10), ON_3dVector(0, 0, 1)), 3);
    ON_ArcCurve ring(circle);
    o.depth = -1.5, o.draft = 5, o.rim = dn::EdgeFinish::Chamfer, o.rimSize = 0.2;
    r = dn::recessFace(*b, top, &ring, o, tol);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) std::printf("  round pad: %s\n", r.why.c_str());
    if (r.brep) {
        std::printf("  round pad: %s; %s\n", r.text().c_str(), r.rounding.text().c_str());
        CHECK(std::abs(r.depthMeasured + 1.5) < 0.01 && r.rimEdges == 1);
        CHECK(r.rounding.faces == 1);  // a cone (curved one way)
    }
    o.rim = dn::EdgeFinish::None, o.rimSize = 0;
    // A curved face is refused with why.
    auto rb = roundedBlock();
    int curved = -1;
    for (int f = 0; f < rb->m_F.Count() && curved < 0; ++f)
        if (!rb->m_F[f].IsPlanar(nullptr, 1e-6)) curved = f;
    r = dn::recessFace(*rb, curved, nullptr, o, tol);
    CHECK(!r.brep && has(r.why, "not flat"));
}

TEST(hard_5_recess_command_and_curve_outline)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(0, 0, 0, 20, 10, 10));
    const int top = faceFacing(*s.brep(id), ON_3dVector(0, 0, 1), P(0, 0, 10));
    ON_Circle circle(ON_Plane(P(10, 5, 12), ON_3dVector(0, 0, 1)), 3);
    const dn::ObjectId c = s.doc.add(ON_ArcCurve(circle));
    s.doc.setSelection({c});
    s.line("Recess Depth=1.5 Draft=0 Edge=Fillet EdgeSize=0.25 FloorRadius=0");
    CHECK(s.run.active());
    s.run.input(dn::Input::pickedFace(id, top, P(10, 5, 10)));
    CHECK(!s.run.active());
    std::printf("  Recess: %s", s.said.c_str());
    CHECK(has(s.said, "inside the curve") && has(s.said, "depth measured 1.5"));
    CHECK(has(s.said, "radius 0.25"));
    const double v = dn::meshVolume(*s.brep(id));
    CHECK(v < 2000 - ON_PI * 9 * 1.5 + 2 && v > 2000 - ON_PI * 9 * 1.5 - 2);
}

TEST(hard_6_boolean_fillet_seams)
{
    // A round boss (a cylinder) unioned onto a plate, its seam (the circle at its foot) rounded 1 in the same command.
    auto cyl = [](double x, double y, double z0, double r, double h) {
        ON_Cylinder c(ON_Circle(ON_Plane(P(x, y, z0), ON_3dVector(0, 0, 1)), r), h);
        return std::unique_ptr<ON_Brep>(ON_BrepCylinder(c, true, true));
    };
    Session s;
    const dn::ObjectId plate = s.doc.add(*box(0, 0, 0, 30, 20, 4));
    const dn::ObjectId boss = s.doc.add(*cyl(15, 10, 2, 4, 8));
    s.doc.setSelection({plate, boss});
    s.line("BooleanUnion Fillet=1");
    CHECK(!s.run.active());
    std::printf("  BooleanUnion Fillet=1: %s", s.said.c_str());
    CHECK(has(s.said, "Seams: 1 edges filleted 1") && has(s.said, "radius 1"));
    dn::ObjectId made = 0;
    for (const auto& o : s.doc.objects()) made = o.id;
    const ON_Brep* b = s.brep(made);
    CHECK(b && b->IsSolid());
    // The seams found directly: a box boss's foot is 4 edges.
    auto a = box(0, 0, 0, 30, 20, 4), bb = box(10, 5, 2, 20, 15, 10);
    dn::BooleanResult u = dn::booleanSolids(*a, *bb, dn::BooleanOp::Union, tol);
    CHECK(u.breps.size() == 1);
    if (u.breps.size() == 1) {
        CHECK(dn::edgesOnBoth(*u.breps[0], {a.get()}, {bb.get()}, tol).size() == 4);
        CHECK(dn::edgesWhereMet(*u.breps[0], {a.get(), bb.get()}, tol).size() == 4);
    }
    // A blind round hole (Difference) with a blend (G2) on its rim.
    Session t;
    const dn::ObjectId p2 = t.doc.add(*box(0, 0, 0, 30, 20, 4));
    const dn::ObjectId cut = t.doc.add(*cyl(15, 10, 2, 4, 8));
    t.doc.setSelection({p2});
    t.line("BooleanDifference Fillet=0.5 FilletType=Blend");
    t.doc.setSelection({cut});
    t.run.input(dn::Input::enter());
    CHECK(!t.run.active());
    std::printf("  BooleanDifference Fillet=0.5 FilletType=Blend: %s", t.said.c_str());
    CHECK(has(t.said, "Seams: 1 edges blended 0.5") && !has(t.said, " 0 G2,"));
    // Too large a radius: nothing changed, and why.
    Session w;
    const dn::ObjectId p3 = w.doc.add(*box(0, 0, 0, 30, 20, 4));
    const dn::ObjectId b3 = w.doc.add(*cyl(15, 10, 2, 4, 8));
    w.doc.setSelection({p3, b3});
    w.line("BooleanUnion Fillet=50");
    CHECK(!w.run.active() && w.doc.find(p3) && w.doc.find(b3));
    CHECK(has(w.said, "could not be filleted") && has(w.said, "Nothing was changed"));
}

TEST(hard_7_fillet_chain_face_ring_and_radii)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(0, 0, 0, 20, 10, 10));
    const int top = faceFacing(*s.brep(id), ON_3dVector(0, 0, 1), P(0, 0, 10));
    CHECK(dn::faceLoopEdges(*s.brep(id), top).size() == 4);
    s.line("FilletChain Radius=1 EndRadius=0 Type=Fillet");
    CHECK(s.run.active());
    s.run.input(dn::Input::pickedFace(id, top, P(10, 5, 10)));
    CHECK(!s.run.active());
    std::printf("  FilletChain: %s", s.said.c_str());
    CHECK(has(s.said, "4 edges (the edges round face") && has(s.said, "60 long") && has(s.said, "radius 1"));
    CHECK(s.brep(id)->IsSolid());
    // Blended (G2) round the face: BlendEdge's sections on a ring with corners (gap 3).
    Session t;
    const dn::ObjectId id2 = t.doc.add(*box(0, 0, 0, 20, 10, 10));
    t.line("FilletChain Radius=1.5 EndRadius=0 Type=Blend");
    t.run.input(dn::Input::pickedFace(id2, top, P(10, 5, 10)));
    CHECK(!t.run.active());
    std::printf("  FilletChain Blend: %s", t.said.c_str());
    CHECK(has(t.said, "blended (G2)") && t.brep(id2)->IsSolid());
    // The radii along a chain: 1 at its start to 3 at its end, by length.
    auto b = box(0, 0, 0, 20, 10, 10);
    const std::vector<int> ring = dn::faceLoopEdges(*b, top);
    const auto shapes = dn::chainShapes(*b, ring, {1, 3});
    CHECK(shapes.size() == 4 && std::abs(dn::chainLength(*b, ring) - 60) < 1e-9);
    if (shapes.size() == 4) {
        CHECK(std::abs(shapes[0].radii.front().second - 1) < 1e-9 && std::abs(shapes[3].radii.back().second - 3) < 1e-9);
        // Each edge starts where the one before ended, with the same radius.
        for (size_t k = 1; k < 4; ++k)
            CHECK(shapes[k].radii.front().first.DistanceTo(shapes[k - 1].radii.back().first) < 1e-9 &&
                  std::abs(shapes[k].radii.front().second - shapes[k - 1].radii.back().second) < 1e-9);
    }
    // Without OCCT a variable radius says so and changes nothing.
    Session w;
    const dn::ObjectId id3 = w.doc.add(*box(0, 0, 0, 20, 10, 10));
    w.line("FilletChain Radius=1 EndRadius=2 Type=Fillet");
    w.run.input(dn::Input::pickedFace(id3, top, P(10, 5, 10)));
    CHECK(!w.run.active());
    if (!dn::occtShapingAvailable()) CHECK(has(w.said, "Nothing was changed") && std::abs(dn::meshVolume(*w.brep(id3)) - 2000) < 0.01);
}

TEST(hard_8_blend_edge_ring_and_failure_ends)
{
    // Gap 3: BlendEdge on the 4 edges round the top (corners with the upright edges left sharp): done, closed, G2.
    auto b = box(0, 0, 0, 20, 10, 10);
    std::vector<int> ring;
    for (const ON_3dPoint& m : {P(10, 0, 10), P(20, 5, 10), P(10, 10, 10), P(0, 5, 10)}) ring.push_back(edgeAt(*b, m));
    auto r = dn::blendEdges(*b, ring, 1.5, tol);
    CHECK(r.brep && r.failed.empty() && r.brep->IsSolid() && r.brep->IsValid());
    if (r.brep) {
        const dn::RoundingReport rep = dn::roundingReport(*b, *r.brep, tol);
        std::printf("  BlendEdge ring: %s\n", rep.text().c_str());
        CHECK(rep.faces == 4 && rep.g2 >= 8);
    }
    // A failing BlendEdge ends instead of waiting for more edges. (Three blended edges at one corner were the failing case
    // until card 39C1 made their corner patch; now a distance larger than the box does.)
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.onCancelled([&](const std::string& m) { said += m + "\n"; });
    const auto id = doc.add(*box(0, 0, 0, 20, 10, 10));
    const ON_Brep& bb = *ON_Brep::Cast(doc.find(id)->geometry.get());
    const int e1 = edgeAt(bb, P(10, 0, 10)), e2 = edgeAt(bb, P(20, 5, 10)), e3 = edgeAt(bb, P(20, 0, 5));
    run.typed("BlendEdge");
    run.typed("Distance=30");
    run.input(dn::Input::pickedEdge(id, e1, P(10, 0, 10)));
    run.input(dn::Input::pickedEdge(id, e2, P(20, 5, 10)));
    run.input(dn::Input::pickedEdge(id, e3, P(20, 0, 5)));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    std::printf("  BlendEdge three at a corner: %s", said.c_str());
    CHECK(has(said, "could not be") && has(said, "Nothing was changed"));
}

TEST(hard_9_fillet_corners_curvature_continuous)
{
    Session s;
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0), P(40, 0), P(40, 20), P(0, 20), P(0, 0)}) pl.Append(p);
    const dn::ObjectId id = s.doc.add(ON_PolylineCurve(pl));
    s.doc.setSelection({id});
    s.line("FilletCorners Continuity=Curvature 4");
    CHECK(!s.run.active());
    std::printf("  FilletCorners G2: %s", s.said.c_str());
    CHECK(has(s.said, "4 corners filleted") && has(s.said, "Curvature-continuous (G2)") && has(s.said, "tightest bend"));
    const ON_Curve* c = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    CHECK(c && c->IsClosed());
    if (!c) return;
    // Across every joint the curvature matches (a line's 0 at both ends of each blend): G2.
    double worst = 0, peak = 0;
    const ON_Interval d = c->Domain();
    for (int i = 0; i < 4000; ++i) {
        ON_3dPoint p;
        ON_3dVector t, k1, k2;
        const double a = d.ParameterAt(i / 4000.0), e = 1e-7 * d.Length();
        c->EvCurvature(a, p, t, k1, 0, nullptr);
        c->EvCurvature(std::min(d.Max(), a + e), p, t, k2, 0, nullptr);
        peak = std::max(peak, k1.Length());
        worst = std::max(worst, (k1 - k2).Length());
    }
    std::printf("  largest curvature step %.3g (peak curvature %.3g)\n", worst, peak);
    CHECK(worst < 0.01 * peak);
    const dn::Fairness f = dn::curveFairness(*c);
    CHECK(f.measured);
    // Arc corners for comparison: the curvature jumps from 0 to 1/4 at each tangent point.
    ON_PolylineCurve sq(pl);
    const dn::CornersResult arcs = dn::filletCorners(sq, 4, tol, ON_PI / 180, false);
    CHECK(arcs.curve && arcs.tightest == 0);
}

TEST(hard_10_offset_solid_swept_canopy)
{
    // Gap 6 (33E): a swept free-form canopy (an arc swept along a wavy rail, 18 m, in mm with the 0.001 tolerance)
    // thickened 250 with OffsetSrf Solid=Yes.
    std::vector<ON_3dPoint> pts = {P(0, 0, 4000), P(6000, 1500, 4600), P(12000, 0, 4200), P(18000, -1500, 4800)};
    auto rail = dn::curveThroughPoints(pts, 3, false);
    ON_Arc arc(P(0, -3500, 3500), P(0, 0, 4000), P(0, 3500, 3500));
    ON_ArcCurve profile(arc);
    dn::SweepResult sw = dn::sweep1(*rail, {&profile}, dn::SweepFrame::Freeform, false, ON_3dVector(0, 0, 1), tol);
    CHECK(sw.brep != nullptr);
    if (!sw.brep) return;
    Session s;
    const dn::ObjectId id = s.doc.add(*sw.brep);
    s.doc.setSelection({id});
    const auto t0 = std::chrono::steady_clock::now();
    s.line("OffsetSrf Solid=Yes DeleteInput=No 250");
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  OffsetSrf Solid=Yes 250 on the canopy (%.2f s): %s", took, s.said.c_str());
    CHECK(!s.run.active());
    dn::ObjectId made = 0;
    for (const auto& o : s.doc.objects())
        if (o.id != id) made = o.id;
    const ON_Brep* b = made ? s.brep(made) : nullptr;
    CHECK(b && b->IsSolid() && b->IsValid());
    if (b) {
        const double v = dn::meshVolume(*b);
        const double area = dn::meshBrep(*sw.brep, dn::meshQuality(*sw.brep, 2)).area();
        std::printf("  volume %.4g, area x 250 %.4g\n", v, area * 250);
        CHECK(std::abs(v - area * 250) < 0.02 * area * 250);
    }
    CHECK(took < testing::loadScaled(60));
}

TEST(hard_11_mirror_boss_with_hole_and_rib)
{
    // A plate 40 x 20 x 4 with a boss 6 x 6 x 6 and a hole of diameter 2 through boss and plate, and a rib 1 thick: the
    // boss (with its hole) and the rib mirrored across the plate's middle (x = 20).
    auto plate = box(0, 0, 0, 40, 20, 4), boss = box(5, 7, 4, 11, 13, 10), rib = box(2, 2, 4, 14, 3, 8);
    dn::BooleanResult u = dn::booleanSets({plate.get(), boss.get(), rib.get()}, {}, dn::BooleanOp::Union, tol);
    CHECK(u.breps.size() == 1);
    if (u.breps.size() != 1) return;
    ON_Cylinder cy(ON_Circle(ON_Plane(P(8, 10, -1), ON_3dVector(0, 0, 1)), 1), 12);
    std::unique_ptr<ON_Brep> drill(ON_BrepCylinder(cy, true, true));
    dn::BooleanResult d = dn::booleanSolids(*u.breps[0], *drill, dn::BooleanOp::Difference, tol);
    CHECK(d.breps.size() == 1);
    if (d.breps.size() != 1) return;
    const ON_Brep& part = *d.breps[0];
    const double v0 = dn::meshVolume(part);
    // The faces of the boss and its hole: those lying within x 5 .. 11, y 7 .. 13.
    std::vector<int> faces, ribFaces;
    for (int f = 0; f < part.m_F.Count(); ++f) {
        const ON_BoundingBox fb = part.m_F[f].BoundingBox();
        if (fb.m_min.x > 4.99 && fb.m_max.x < 11.01 && fb.m_min.y > 6.99 && fb.m_max.y < 13.01) faces.push_back(f);
        if (fb.m_min.x > 1.99 && fb.m_max.x < 14.01 && fb.m_min.y > 1.99 && fb.m_max.y < 3.01 && fb.m_max.z > 4.01) ribFaces.push_back(f);
    }
    CHECK(faces.size() >= 6 && ribFaces.size() >= 3);
    Session s;
    const dn::ObjectId id = s.doc.add(part);
    s.line("MirrorFeature Plane=X Margin=0");
    CHECK(s.run.active());
    std::vector<std::pair<std::uint64_t, int>> parts;
    for (int f : faces) parts.emplace_back(id, f);
    s.run.input(dn::Input::pickedFaces(parts));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    std::printf("  MirrorFeature boss: %s", s.said.c_str());
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsSolid() && b->IsValid());
    if (!b) return;
    // The new boss stands at x 29 .. 35 with the hole through it and the plate at x 32.
    CHECK(dn::insideSolid(*b, P(30, 8, 8)) && !dn::insideSolid(*b, P(32, 10, 8)) && !dn::insideSolid(*b, P(32, 10, 2)));
    CHECK(dn::insideSolid(*b, P(33.5, 10, 2)));
    const double boss6 = 6 * 6 * 6 - ON_PI * 6, holeInPlate = ON_PI * 4;
    const double v1 = dn::meshVolume(*b);
    std::printf("  volume %.3f -> %.3f (wanted %.3f)\n", v0, v1, v0 + boss6 - holeInPlate);
    CHECK(std::abs(v1 - (v0 + boss6 - holeInPlate)) < 0.2);
    // The rib next, from the faces round it.
    const ON_Brep part2 = *b;
    std::vector<int> rf;
    for (int f = 0; f < part2.m_F.Count(); ++f) {
        const ON_BoundingBox fb = dn::facesBox(part2, {f}, 0);
        if (fb.m_min.x > 1.99 && fb.m_max.x < 14.01 && fb.m_min.y > 1.99 && fb.m_max.y < 3.01 && fb.m_max.z > 4.01) rf.push_back(f);
    }
    dn::MirrorRegionResult mr = dn::mirrorRegion(part2, dn::facesBox(part2, rf, 0.2), ON_Plane(P(20, 10, 2), ON_3dVector(1, 0, 0)), tol);
    CHECK(mr.brep && mr.brep->IsSolid());
    if (!mr.brep) std::printf("  rib (%zu faces): %s\n", rf.size(), mr.why.c_str());
    if (mr.brep) {
        std::printf("  rib: %s\n", mr.text().c_str());
        CHECK(std::abs(mr.volumeAfter - (v1 + 12 * 1 * 4)) < 0.2 && dn::insideSolid(*mr.brep, P(30, 2.5, 6)));
    }
    // A feature reaching over the plane is refused.
    dn::MirrorRegionResult bad = dn::mirrorRegion(part2, dn::facesBox(part2, rf, 0.2), ON_Plane(P(8, 10, 2), ON_3dVector(1, 0, 0)), tol);
    CHECK(!bad.brep && has(bad.why, "across the mirror plane"));
}

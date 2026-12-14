// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75E (docs/commands/sketch_1001_windows_roofs.md, "SketchRoof" and "屋顶结构，所有类型"): roofs over any plan and
// their framing, the geometry. The command rows are in test_sketch_1001.cpp (s1001_sketch_roof_cmd).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "testing.h"

namespace {
using namespace dn::s1001;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
const double wallTop = 3;

bool closedSolid(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    return m.faceCount() > 0;
}

// The six acceptance plans, at the wall top.
std::vector<std::vector<ON_3dPoint>> plan(const std::string& name)
{
    auto lift = [](std::vector<std::vector<ON_3dPoint>> ls) {
        for (auto& l : ls)
            for (auto& p : l) p.z = wallTop;
        return ls;
    };
    if (name == "rect") return lift({{P(0, 0), P(10, 0), P(10, 6), P(0, 6)}});
    if (name == "L") return lift({{P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 9), P(0, 9)}});
    if (name == "T") return lift({{P(0, 0), P(12, 0), P(12, 4), P(8, 4), P(8, 10), P(4, 10), P(4, 4), P(0, 4)}});
    if (name == "U") return lift({{P(0, 0), P(12, 0), P(12, 9), P(8, 9), P(8, 4), P(4, 4), P(4, 9), P(0, 9)}});
    if (name == "court") return lift({{P(0, 0), P(12, 0), P(12, 12), P(0, 12)}, {P(4, 4), P(4, 8), P(8, 8), P(8, 4)}});
    return lift({{P(0, 0), P(9, 0), P(11, 5), P(6, 4), P(5, 9), P(0, 7)}});  // irregular, one reflex corner
}

// The roof's top at (x, y): the highest up-facing face over it; false when no face is over it.
bool topZ(const dn::SketchModel& m, double x, double y, double& z)
{
    bool any = false;
    z = -1e300;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        const auto& F = m.faces()[size_t(f)];
        if (!F.alive || F.normal.z < 0.05) continue;
        // inside (or within 1e-6 of) the face in plan
        bool in = false, onEdge = false;
        for (const auto& loop : m.faceLoops(f))
            for (size_t i = 0; i < loop.size(); ++i) {
                const ON_3dPoint a = m.point(loop[i]), b = m.point(loop[(i + 1) % loop.size()]);
                if ((a.y > y) != (b.y > y) && x < a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y)) in = !in;
                const ON_Line ln(P(a.x, a.y), P(b.x, b.y));
                double t = 0;
                ln.ClosestPointTo(P(x, y), &t);
                if (ln.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(P(x, y)) < 1e-6) onEdge = true;
            }
        if (!in && !onEdge) continue;
        const ON_3dPoint o = m.point(F.outer[0]);
        const double zz = o.z - (F.normal.x * (x - o.x) + F.normal.y * (y - o.y)) / F.normal.z;
        z = std::max(z, zz);
        any = true;
    }
    return any;
}
// Frame vertices above the roof's top, or outside it in plan.
int poking(const dn::SketchModel& roof, const dn::SketchModel& frame)
{
    int bad = 0;
    for (const auto& v : frame.vertices()) {
        if (!v.alive) continue;
        double z = 0;
        if (!topZ(roof, v.p.x, v.p.y, z) || v.p.z > z + 1e-6) {
            ++bad;
            if (std::getenv("E75_DEBUG") && bad < 6) std::printf("    poke %.4f %.4f %.4f top %.4f\n", v.p.x, v.p.y, v.p.z, z);
        }
    }
    return bad;
}
// Vertices without a mirror partner about x = cx (and y = cy when cy is given).
int unmirrored(const dn::SketchModel& m, double cx, double cy = 1e300)
{
    int bad = 0;
    for (const auto& v : m.vertices()) {
        if (!v.alive) continue;
        if (m.findVertex(P(2 * cx - v.p.x, v.p.y, v.p.z)) < 0) ++bad;
        if (cy < 1e299 && m.findVertex(P(v.p.x, 2 * cy - v.p.y, v.p.z)) < 0) ++bad;
    }
    return bad;
}
int aSlope(const dn::SketchModel& m)
{
    for (int f = 0; f < int(m.faces().size()); ++f)
        if (m.faces()[size_t(f)].alive && m.faces()[size_t(f)].normal.z > 0.05 && m.faces()[size_t(f)].normal.z < 0.999) return f;
    return -1;
}
RoofFrameSizes sizes()
{
    RoofFrameSizes s;
    s.rw = 0.05, s.rd = 0.15, s.rs = 0.6, s.mw = 0.05, s.md = 0.2;
    return s;
}
}  // namespace

// SketchRoof's geometry: every plan with the types that make sense is a closed solid with what the type has.
TEST(s1001_roofs_any_plan)
{
    const std::vector<std::string> plans{"rect", "L", "T", "U", "court", "irregular"};
    for (const auto& name : plans) {
        for (RoofType t : {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::HalfHip, RoofType::Shed, RoofType::FlatTop,
                           RoofType::Mansard}) {
            RoofSpec p;
            p.type = t;
            p.pitch = 30;
            p.overhang = 0.5;
            dn::SketchModel out(tol);
            RoofMade made;
            std::string why;
            const bool ok = buildRoof(out, plan(name), p, &made, &why);
            CHECK(ok);
            if (!ok) continue;
            CHECK(closedSolid(out));
            CHECK(made.slopes >= 1);
            CHECK(made.eaveZ < wallTop - 0.5 * std::tan(ON_PI / 6) + 1e-6);  // the eave is the overhang out, lower
            if (t == RoofType::Gable || t == RoofType::HipAndGable || t == RoofType::HalfHip) CHECK(made.gables >= 2 || name == "court" || name == "irregular");  // no square wing ends there: hipped all round
            if (t == RoofType::FlatTop) CHECK(made.flats >= 1);
            if (t == RoofType::Hip && name != "court") CHECK(made.gables == 0 && made.flats == 0);
        }
    }
    // The rectangle's hip roof: 4 slopes and the soffit, ridge 3 tan 30 over the wall top (overhang 0).
    RoofSpec hip;
    hip.overhang = 0;
    dn::SketchModel h(tol);
    RoofMade made;
    CHECK(buildRoof(h, plan("rect"), hip, &made));
    CHECK(made.slopes == 4 && made.faces == 5 && h.findVertex(P(3, 3, wallTop + 3 * std::tan(ON_PI / 6))) >= 0);
    // Gable on the rectangle: the short ends stand; slopes 2, the hip-and-gable joins each long slope's two parts.
    RoofSpec g;
    g.type = RoofType::Gable;
    dn::SketchModel gm(tol);
    CHECK(buildRoof(gm, plan("rect"), g, &made) && made.slopes == 2 && made.gables == 2);
    CHECK(made.gableEdges == std::vector<int>({1, 3}));
    g.type = RoofType::HipAndGable;
    dn::SketchModel hg(tol);
    CHECK(buildRoof(hg, plan("rect"), g, &made) && made.slopes == 4);
    // Picked gables: only edge 1 stands.
    g.type = RoofType::Gable, g.gables = {1}, g.autoGables = false;
    dn::SketchModel g1(tol);
    CHECK(buildRoof(g1, plan("rect"), g, &made) && made.gableEdges == std::vector<int>({1}) && made.slopes == 3);
    // The irregular plan has no square wing end: a gable picked there (its west side) stands, and is framed with verges.
    g.type = RoofType::Gable, g.gables = {5}, g.autoGables = false;
    dn::SketchModel ig(tol);
    CHECK(buildRoof(ig, plan("irregular"), g, &made) && made.gableEdges == std::vector<int>({5}) && made.gables == 1);
    {
        RoofFrameCount ic;
        dn::SketchModel f(tol);
        CHECK(buildRoofFrameAll(f, ig, aSlope(ig), sizes(), &ic) > 0 && ic.verges == 2 && poking(ig, f) == 0);
    }
    // A level face with a hole: the courtyard; not level: refused.
    dn::SketchModel face(tol);
    face.addPolyline(plan("court")[0], true);
    face.addPolyline(plan("court")[1], true);
    int f = -1;
    for (int i = 0; i < int(face.faces().size()); ++i)
        if (face.faces()[size_t(i)].alive && !face.faces()[size_t(i)].holes.empty()) f = i;
    std::vector<std::vector<ON_3dPoint>> loops;
    CHECK(f >= 0 && roofLoops(face, f, loops) && loops.size() == 2);
    auto tilted = plan("rect");
    tilted[0][2].z += 1;
    dn::SketchModel no(tol);
    std::string why;
    CHECK(!buildRoof(no, tilted, hip, nullptr, &why) && why.find("level") != std::string::npos);
    // Points on straight runs do not count as edges.
    auto extra = plan("rect");
    extra[0].insert(extra[0].begin() + 1, P(5, 0, wallTop));
    CHECK(straightRunsJoined(extra, tol)[0].size() == 4);
}

// The frame on every plan and type: rafters and joists, members where faces meet, nothing above the roof or outside it.
TEST(s1001_roof_frames_all_types)
{
    struct Case {
        std::string plan;
        RoofType type;
    };
    const std::vector<Case> cases{{"rect", RoofType::Hip},        {"rect", RoofType::Gable},       {"rect", RoofType::HipAndGable},
                                  {"rect", RoofType::HalfHip},    {"rect", RoofType::Mansard},     {"rect", RoofType::FlatTop},
                                  {"rect", RoofType::Shed},       {"L", RoofType::Hip},            {"L", RoofType::Gable},
                                  {"L", RoofType::HipAndGable},   {"T", RoofType::Hip},            {"T", RoofType::Gable},
                                  {"T", RoofType::HipAndGable},   {"T", RoofType::Mansard},        {"U", RoofType::Hip},
                                  {"U", RoofType::Gable},         {"U", RoofType::HipAndGable},    {"court", RoofType::Hip},
                                  {"court", RoofType::FlatTop},   {"court", RoofType::Mansard},    {"irregular", RoofType::Hip},
                                  {"irregular", RoofType::Gable}, {"irregular", RoofType::HipAndGable}, {"irregular", RoofType::FlatTop}};
    for (const auto& k : cases) {
        RoofSpec p;
        p.type = k.type;
        p.overhang = 0;
        dn::SketchModel roof(tol);
        RoofMade made;
        CHECK(buildRoof(roof, plan(k.plan), p, &made));
        RoofFrameCount c;
        dn::SketchModel frame(tol);
        std::string why;
        const int n = buildRoofFrameAll(frame, roof, aSlope(roof), sizes(), &c, &why);
        CHECK(n > 0);
        CHECK(closedSolid(frame));
        const int bad = poking(roof, frame);
        if (std::getenv("E75_DEBUG"))
            std::printf("  %s %d: r%d j%d ridge%d curb%d hip%d val%d verge%d\n", k.plan.c_str(), int(k.type), c.rafters, c.joists, c.ridges, c.curbs, c.hips, c.valleys, c.verges);
        CHECK(bad == 0);
        if (bad) std::printf("  %s %d: %d frame points above or outside the roof\n", k.plan.c_str(), int(k.type), bad);
        // members where the type has them
        if (k.type == RoofType::Hip || k.type == RoofType::HipAndGable || k.type == RoofType::Mansard) CHECK(c.hips >= 4);
        if (k.type != RoofType::Shed && k.type != RoofType::FlatTop && k.plan != "irregular") CHECK(c.ridges >= 1);
        if ((k.type == RoofType::Gable || k.type == RoofType::HipAndGable || k.type == RoofType::HalfHip || k.type == RoofType::Shed) &&
            k.plan != "irregular")
            CHECK(c.verges >= 2);
        if (k.type == RoofType::Mansard || k.type == RoofType::FlatTop) CHECK(c.curbs >= 4);
        if (k.type == RoofType::FlatTop) CHECK(c.joists >= 1);
        if ((k.plan == "T" || k.plan == "U") && k.type == RoofType::Hip) CHECK(c.valleys == 2);
        if (k.plan == "court" && k.type == RoofType::Hip) CHECK(c.valleys == 4 && c.hips == 4);
        if (k.plan == "L" && k.type == RoofType::Hip) CHECK(c.valleys == 1);
        if (k.plan == "T" && k.type == RoofType::Hip) CHECK(c.valleys == 2);
        // symmetric plans: the frame is mirrored (rafters paired at hips and valleys the same on both halves)
        if (k.plan == "rect" && k.type != RoofType::Shed) CHECK(unmirrored(frame, 5, 3) == 0);
        if (k.plan == "T" || k.plan == "U") CHECK(unmirrored(frame, 6) == 0);
        if (k.plan == "court") CHECK(unmirrored(frame, 6, 6) == 0);
    }
}

// Valleys on an L: the jack rafters meet the valley in pairs, mirrored about the valley's line (x = y on this L, whose
// wings are the same width), and the valley rafter's top is on the valley.
TEST(s1001_roof_frame_valley_pairs)
{
    // A square L, symmetric about x = y.
    const std::vector<std::vector<ON_3dPoint>> L{
        {P(0, 0, 3), P(10, 0, 3), P(10, 4, 3), P(4, 4, 3), P(4, 10, 3), P(0, 10, 3)}};
    RoofSpec p;
    dn::SketchModel roof(tol);
    CHECK(buildRoof(roof, L, p));
    RoofFrameCount c;
    dn::SketchModel frame(tol);
    CHECK(buildRoofFrameAll(frame, roof, aSlope(roof), sizes(), &c) > 0);
    CHECK(c.valleys == 1 && c.hips == 5 && c.ridges == 2);
    int bad = 0, all = 0;
    for (const auto& v : frame.vertices()) {
        if (!v.alive) continue;
        ++all;
        if (frame.findVertex(P(v.p.y, v.p.x, v.p.z)) < 0) ++bad;
    }
    CHECK(all > 0 && bad == 0);
    CHECK(poking(roof, frame) == 0);
}

// Gables get a verge rafter along each sloped free edge; mansards a curb plate at the break, not a ridge board; a flat
// top joists; different pitches still pair.
TEST(s1001_roof_frame_verges_curbs_joists)
{
    RoofSpec p;
    p.type = RoofType::Gable;
    dn::SketchModel roof(tol);
    CHECK(buildRoof(roof, plan("rect"), p));
    RoofFrameCount c;
    dn::SketchModel frame(tol);
    CHECK(buildRoofFrameAll(frame, roof, aSlope(roof), sizes(), &c) > 0);
    CHECK(c.verges == 4 && c.ridges == 1 && c.hips == 0);
    // the verges lie along the gable ends, inside: x in [0, 0.05] and [9.95, 10]
    const auto b = frame.boundingBox();
    CHECK(std::abs(b.m_min.x) < 1e-6 && std::abs(b.m_max.x - 10) < 1e-6);
    // Mansard: 4 curb plates and 4 + 4 hips, one ridge.
    p.type = RoofType::Mansard;
    dn::SketchModel mroof(tol);
    CHECK(buildRoof(mroof, plan("rect"), p));
    dn::SketchModel mf(tol);
    CHECK(buildRoofFrameAll(mf, mroof, aSlope(mroof), sizes(), &c) > 0);
    CHECK(c.curbs == 4 && c.hips == 8 && c.ridges == 1);
    // Flat top: joists across the short way of the flat (along y), curbs round it.
    p.type = RoofType::FlatTop;
    dn::SketchModel froof(tol);
    CHECK(buildRoof(froof, plan("rect"), p));
    dn::SketchModel ff(tol);
    CHECK(buildRoofFrameAll(ff, froof, aSlope(froof), sizes(), &c) > 0);
    CHECK(c.curbs == 4 && c.joists >= 3 && c.ridges == 0);
    CHECK(poking(froof, ff) == 0);
}

// Options: without tails the frame stops at the wall line (overhang in from the eaves); tails run out to the eaves; a
// wall plate along every eave; ties across opposite rafters. The hip rafter's low end stays inside the eave corner.
TEST(s1001_roof_frame_tails_plate_ties)
{
    RoofSpec p;
    p.type = RoofType::Hip;
    p.overhang = 0.5;
    dn::SketchModel roof(tol);
    CHECK(buildRoof(roof, plan("rect"), p));
    RoofFrameSizes s = sizes();
    s.overhang = 0.5;
    RoofFrameCount c;
    dn::SketchModel inside(tol);
    CHECK(buildRoofFrameAll(inside, roof, aSlope(roof), s, &c) > 0);
    auto b = inside.boundingBox();
    CHECK(b.m_min.x > -1e-6 && b.m_max.x < 10 + 1e-6 && b.m_min.y > -1e-6 && b.m_max.y < 6 + 1e-6);  // inside the walls
    s.tails = true;
    dn::SketchModel tails(tol);
    CHECK(buildRoofFrameAll(tails, roof, aSlope(roof), s, &c) > 0);
    b = tails.boundingBox();
    CHECK(b.m_min.x < -0.45 && b.m_max.x > 10.45);  // out to the eaves
    CHECK(b.m_min.x > -0.5 - 1e-6 && b.m_max.x < 10.5 + 1e-6);  // the hip rafters cut at the eave corner, not past it
    CHECK(poking(roof, tails) == 0);
    s.tails = false, s.plate = true, s.ties = true, s.plw = 0.1, s.pld = 0.075;
    dn::SketchModel full(tol);
    CHECK(buildRoofFrameAll(full, roof, aSlope(roof), s, &c) > 0);
    CHECK(c.plates == 4 && c.ties >= 5);
    CHECK(poking(roof, full) == 0);
    // the plates lie inside the wall line, under the rafters
    b = full.boundingBox();
    CHECK(b.m_min.x > -1e-6 && b.m_max.x < 10 + 1e-6);
    // Gable with an overhang and no tails: the verges sit on the gable walls (x 0 and 10), the ridge stops there too.
    p.type = RoofType::Gable;
    dn::SketchModel groof(tol);
    CHECK(buildRoof(groof, plan("rect"), p));
    s.plate = s.ties = false;
    dn::SketchModel gf(tol);
    CHECK(buildRoofFrameAll(gf, groof, aSlope(groof), s, &c) > 0 && c.verges == 4);
    b = gf.boundingBox();
    CHECK(std::abs(b.m_min.x) < 1e-6 && std::abs(b.m_max.x - 10) < 1e-6);
    // An L: across each ridge the shorter face takes the other's rafter lines, so the ties find opposite rafters.
    dn::SketchModel lroof(tol);
    CHECK(buildRoof(lroof, plan("L"), p));
    s.ties = true;
    dn::SketchModel lf(tol);
    CHECK(buildRoofFrameAll(lf, lroof, aSlope(lroof), s, &c) > 0 && c.ties >= 12);
    CHECK(poking(lroof, lf) == 0);
}

// Pictures for the card (not a check): with DNURBS_75E_DUMP=<folder>, each plan's roofs (every type side by side, in
// millimetres) and their frames written as <plan>_roofs.3dm and <plan>_frames.3dm. Without it, nothing.
TEST(s1001_roofs_dump_for_pictures)
{
    const char* dir = std::getenv("DNURBS_75E_DUMP");
    if (!dir) return;
    dn::initOpenNurbs();
    struct Row {
        std::string plan;
        std::vector<RoofType> types;
    };
    const std::vector<Row> rows{
        {"rect", {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::HalfHip, RoofType::Mansard, RoofType::FlatTop, RoofType::Shed}},
        {"L", {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::Mansard}},
        {"T", {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::HalfHip}},
        {"U", {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::FlatTop}},
        {"court", {RoofType::Hip, RoofType::FlatTop, RoofType::Mansard}},
        {"irregular", {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::FlatTop}}};
    const double k = 1000;  // metres to millimetres
    for (const auto& r : rows) {
        dn::Document roofs, frames, first, second;
        int i = 0;
        for (RoofType t : r.types) {
            auto loops = plan(r.plan);
            double w = 0, h = 0;
            for (auto& l : loops)
                for (auto& p : l) w = std::max(w, p.x), h = std::max(h, p.y);
            const double x = (i % 3) * (w + 6), y = -(i / 3) * (h + 6);  // three a row
            ++i;
            for (auto& l : loops)
                for (auto& p : l) p = P((p.x + x) * k, (p.y + y) * k, p.z * k);
            RoofSpec sp;
            sp.type = t;
            sp.overhang = 500;
            if (r.plan == "irregular") sp.gables = {5}, sp.autoGables = false;  // no square wing end: its west side picked
            dn::SketchModel roof(0.01);
            if (!buildRoof(roof, loops, sp)) continue;
            dn::storeSketch(roofs, 0, roof);
            RoofFrameSizes s;
            s.overhang = 500;
            s.plate = true;
            RoofFrameCount c;
            dn::SketchModel frame(0.01);
            buildRoofFrameAll(frame, roof, aSlope(roof), s, &c);
            dn::storeSketch(frames, 0, frame);
            if (i == 1) dn::storeSketch(first, 0, frame);
            if (i == 2) dn::storeSketch(second, 0, frame);
            std::printf("  %s type %d: %d rafters %d joists %d ridges %d curbs %d hips %d valleys %d verges %d plates\n", r.plan.c_str(), int(t),
                        c.rafters, c.joists, c.ridges, c.curbs, c.hips, c.valleys, c.verges, c.plates);
            const auto fb = frame.boundingBox();
            std::printf("    frame x %.0f..%.0f (walls %.0f..%.0f) y %.0f..%.0f\n", fb.m_min.x, fb.m_max.x, x * k, (x + w) * k, fb.m_min.y, fb.m_max.y);
        }
        dn::write3dm(roofs, std::string(dir) + "/" + r.plan + "_roofs.3dm");
        dn::write3dm(frames, std::string(dir) + "/" + r.plan + "_frames.3dm");
        dn::write3dm(first, std::string(dir) + "/" + r.plan + "_frame0.3dm");
        dn::write3dm(second, std::string(dir) + "/" + r.plan + "_frame1.3dm");
    }
}

// With an overhang and no tails the whole frame stays inside the walls (the plan's outline), on every plan and type.
TEST(s1001_roof_frame_inside_walls)
{
    for (const std::string name : {"rect", "L", "T", "U", "court", "irregular"})
        for (RoofType t : {RoofType::Hip, RoofType::Gable, RoofType::HipAndGable, RoofType::HalfHip, RoofType::Mansard, RoofType::FlatTop, RoofType::Shed}) {
            RoofSpec p;
            p.type = t;
            p.overhang = 0.3;
            if (name == "irregular") p.gables = {5}, p.autoGables = false;
            dn::SketchModel roof(tol);
            if (!buildRoof(roof, plan(name), p)) continue;
            RoofFrameSizes s = sizes();
            s.overhang = 0.3, s.plate = true, s.plw = 0.1, s.pld = 0.075;
            dn::SketchModel frame(tol);
            CHECK(buildRoofFrameAll(frame, roof, aSlope(roof), s) > 0);
            // every point over the plan (inside its outline, or on it)
            dn::SketchModel walls(tol);
            for (const auto& l : plan(name)) walls.addPolyline(l, true);
            int out = 0;
            for (const auto& v : frame.vertices()) {
                if (!v.alive) continue;
                bool in = false;
                for (int f = 0; f < int(walls.faces().size()); ++f)
                    if (walls.faces()[size_t(f)].alive && walls.pointInFace(f, P(v.p.x, v.p.y, wallTop))) in = true;
                if (!in) {
                    if (out < 3) std::printf("  %s %d: frame point %.3f %.3f %.3f outside the walls\n", name.c_str(), int(t), v.p.x, v.p.y, v.p.z);
                    ++out;
                }
            }
            CHECK(out == 0);
        }
}

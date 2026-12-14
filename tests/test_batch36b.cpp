// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 36B (docs/commands/batch36_gaps.md): the surface and modeling gaps left by batches 34 and 35.
//   seams    check continuity between a blend and the surfaces it bridges finds both seams
//   thicken  a coarse cage's roof thickened 400: subdivided first, the layer within 400 +- 15 %
//   blend    BlendEdge round a G2 tower top: where two blends meet, G2 too
//   opacity  a background bitmap's opacity kept in the 3dm
//   camera   three-point perspective and an off-centre principal point from vanishing points
//   log      the runner tells each input as it reaches the command (the MCP input log)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/BlendSrf.h"
#include "core/CommandRunner.h"
#include "core/CurveCorners.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include "core/Meshing.h"
#include "core/ModelCheck.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/SubDSymmetry.h"
#include "core/SurfaceQuality.h"
#include "core/ToolsFiles.h"
#include "core/ViewImages.h"
#include "core/ViewProportions.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

double seconds(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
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
    bool line(const std::string& text)
    {
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    const dn::Object& last() const { return doc.objects().back(); }
};

std::vector<int> pick(const dn::Object& o, dn::PartKind k, const std::string& w)
{
    const auto t = dn::partTopo(o);
    std::string why;
    const auto v = dn::json::parse(w);
    const auto got = dn::partsWhere(*t, k, v ? *v : dn::json::Value(), &why);
    if (!got) std::printf("  where %s: %s\n", w.c_str(), why.c_str());
    return got ? *got : std::vector<int>{};
}

std::unique_ptr<ON_Brep> plate(double x0, double y0, double x1, double y1, double z)
{
    ON_3dPoint c[4] = {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z)};
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->SetKnot(0, 0, 0), s->SetKnot(0, 1, 1), s->SetKnot(1, 0, 0), s->SetKnot(1, 1, 1);
    s->SetCV(0, 0, c[0]), s->SetCV(1, 0, c[1]), s->SetCV(1, 1, c[2]), s->SetCV(0, 1, c[3]);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    b->Create(s);
    return b;
}

int edgeAtX(const ON_Brep& b, double x)
{
    for (int e = 0; e < b.m_E.Count(); ++e) {
        const ON_3dPoint m = b.m_E[e].PointAt(b.m_E[e].Domain().Mid());
        if (std::abs(m.x - x) < 1e-6 && std::abs(b.m_E[e].PointAtStart().x - x) < 1e-6) return e;
    }
    return -1;
}

}  // namespace

// Batch 35 left: intent blend's measured line sometimes said the blend and its second surface "do not meet along an
// open edge (within 27)" (34A's seamsBetween). The two plates of tests/mcp/test_intent_freeform.py, blended G2.
TEST(b36_seams_between_blend_and_both_sides)
{
    dn::Document doc;
    auto a = plate(0, -120000, 10000, -110000, 0), b = plate(15000, -120000, 25000, -110000, 3000);
    const int ea = edgeAtX(*a, 10000), eb = edgeAtX(*b, 15000);
    CHECK(ea >= 0 && eb >= 0);
    if (ea < 0 || eb < 0) return;
    dn::BlendSrfEdge A{a.get(), ea}, B{b.get(), eb};
    std::string why;
    auto blend = dn::blendSurfaces(A, B, 0.001, why);
    CHECK(blend != nullptr);
    if (!blend) {
        std::printf("  blend: %s\n", why.c_str());
        return;
    }
    const dn::ObjectId ia = doc.add(*a), ib = doc.add(*b), is = doc.add(*blend);
    const auto lines = dn::qualityLines(doc, {is}, {ia, ib}, "continuity");
    for (const auto& l : lines) std::printf("  %s\n", l.c_str());
    CHECK(lines.size() == 2);
    for (const auto& l : lines) CHECK(l.find("do not meet") == std::string::npos && l.find("G2") != std::string::npos);
}

// Card 36B row 3: a_org_05's roof (a 3 x 3 x 2 cage, the nine top faces) thickened 400 outward: batch 35 measured 315
// to 486 on the cage's own 16 points; subdivided first, the layer lies within 400 +- 15 %.
TEST(b36_thicken_coarse_roof_within_15_percent)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 12000,9000,0 6000"));
    const dn::Object& o = s.last();
    const ON_SubD& sd = *ON_SubD::Cast(o.geometry.get());
    const auto roof = pick(o, dn::PartKind::Face, R"({"z": 6000})");
    CHECK(roof.size() == 9);
    dn::SubDNet net = dn::subdNet(sd);
    dn::OffsetMeasure m;
    std::string why;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::EvenThicken r = dn::thickenFacesEven(net, sd, roof, 400, &m, &why);
    std::printf("  roof 400 out: refined %d (%d -> %d faces, region %zu), %zu side faces, %s (%.2f s) %s\n", r.refined, r.facesBefore, r.facesAfter,
                r.region.size(), r.sides.size(), m.text().c_str(), seconds(t0), why.c_str());
    CHECK(!r.sides.empty() && r.refined >= 1 && r.region.size() == 9u * 4u);
    CHECK(m.min >= 340 && m.max <= 460);
    auto made = dn::subdOfNet(net, &sd, &why);
    CHECK(made && made->IsSolid());
    if (made) {
        const auto pts = dn::subdControlPoints(*made);
        for (const ON_Plane& pl : {ON_Plane(P(6000, 0, 0), ON_3dVector::XAxis), ON_Plane(P(0, 4500, 0), ON_3dVector::YAxis)}) {
            const dn::SymmetryReport rep = dn::symmetryOf(pts, pl, 1e-3);
            CHECK(rep.worst < 1);
        }
        const ON_BoundingBox b0 = dn::subdSurfaceMesh(sd, 2).BoundingBox(), b1 = dn::subdSurfaceMesh(*made, 2).BoundingBox();
        std::printf("  height %.1f -> %.1f\n", b0.Diagonal().z, b1.Diagonal().z);
        CHECK(b1.Diagonal().z - b0.Diagonal().z > 340 && b1.Diagonal().z - b0.Diagonal().z < 460);
    }
    // Already even (the middle four faces of a 4 x 4 x 2 cage): not subdivided.
    CHECK(s.line("SubDBox XFaces=4 YFaces=4 ZFaces=2 -4000,-4000,0 4000,4000,0 3000"));
    const ON_SubD& sd2 = *ON_SubD::Cast(s.last().geometry.get());
    const auto mid = pick(s.last(), dn::PartKind::Face, R"({"z": 3000, "box": {"min": [-2000, -2000, 2900], "max": [2000, 2000, 3100]}})");
    dn::SubDNet net2 = dn::subdNet(sd2);
    dn::OffsetMeasure m2;
    const dn::EvenThicken r2 = dn::thickenFacesEven(net2, sd2, mid, 200, &m2, &why);
    CHECK(r2.refined == 0 && r2.sides.size() == 8 && m2.min >= 196 && m2.max <= 204);
}

// Card 36B row 4: BlendEdge round the top of a tower whose plan corners are G2. Batch 35: 24 G2, 8 G1 (each strip
// fitted on its own: flat against radius 3e7 where two meet), 8 G0. Now the strips' ends follow their sweeps to the
// second derivative: those 8 read G2.
TEST(b36_blend_edge_round_g2_tower_top_all_g2)
{
    Session s;
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0), P(30000, 0), P(30000, 20000), P(0, 20000), P(0, 0)}) pl.Append(p);
    ON_PolylineCurve rect(pl);
    const dn::CornersResult plan = dn::filletCorners(rect, 5000, 0.001, ON_PI / 180, true);
    CHECK(plan.curve && plan.filleted == 4);
    if (!plan.curve) return;
    s.doc.clearSelection();
    s.doc.select(s.doc.add(*plan.curve));
    CHECK(s.line("ExtrudeCrv Solid=Yes DeleteInput=Yes 40000"));
    const ON_Brep* b = ON_Brep::Cast(s.last().geometry.get());
    CHECK(b && b->IsSolid());
    if (!b) return;
    std::vector<int> top;
    for (int e = 0; e < b->m_E.Count(); ++e)
        if (std::abs(b->m_E[e].PointAt(b->m_E[e].Domain().Mid()).z - 40000) < 1e-6) top.push_back(e);
    CHECK(top.size() == 8);
    const auto t0 = std::chrono::steady_clock::now();
    const dn::FilletResult r = dn::blendEdges(*b, top, 1500, 0.001);
    CHECK(r.brep && r.brep->IsSolid() && r.failed.empty());
    if (!r.brep) return;
    dn::QualityLimits lim;
    lim.distance = 0.01;
    lim.size = r.brep->BoundingBox().Diagonal().Length();
    int g2 = 0, g1 = 0, g0 = 0;
    for (const auto& q : dn::polysurfaceSeams(*r.brep, lim)) {
        if (q.open || !q.measured) continue;
        (q.level == "G2" ? g2 : q.level == "G1" ? g1 : g0)++;
        if (q.level == "G1")
            std::printf("    G1 seam %d: angle %.3g, curvature %.3g apart (radii %.6g / %.6g) at %g,%g,%g\n", q.edge, q.angle, q.curvature, q.radiusA,
                        q.radiusB, q.curvatureAt.x, q.curvatureAt.y, q.curvatureAt.z);
    }
    std::printf("  tower top blended 1500: %d G2, %d G1, %d G0 (%.2f s)\n", g2, g1, g0, seconds(t0));
    CHECK(g2 >= 32 && g1 == 0 && g0 == 8);
}

// Card 36B row 5 (the reference image's part): a background bitmap's opacity goes into the 3dm and comes back.
TEST(b36_view_bitmap_opacity_in_3dm)
{
    dn::ViewBitmap bm;
    bm.path = "ref.png";
    bm.screen = true;
    bm.opacity = 0.35;
    ON_3dmView view;
    view.m_vp = ON_Viewport::DefaultPerspectiveViewZUp;
    dn::putViewBitmap(&bm, view);
    auto back = dn::viewBitmapOf(view);
    CHECK(back && std::abs(back->opacity - 0.35) < 1e-9);
    // A copy of the view keeps it (the document holds copies).
    const ON_3dmView copy = view;
    CHECK(dn::viewBitmapOf(copy) && std::abs(dn::viewBitmapOf(copy)->opacity - 0.35) < 1e-9);
    // Opaque again: nothing kept.
    bm.opacity = 1;
    ON_3dmView opaque = view;
    dn::putViewBitmap(&bm, opaque);
    ON_wString text;
    CHECK(!opaque.m_vp.GetUserString(dn::kViewBitmapOpacityKey, text) || text.IsEmpty());
    // On a plane (a parallel view's trace image) too, and through the file.
    dn::Document doc;
    std::vector<ON_3dmView> views(doc.viewportIds().size());
    CHECK(views.size() >= 2);
    if (views.size() < 2) return;
    views[1] = view;
    dn::ViewBitmap trace;
    trace.path = "plan.png";
    trace.width = 100, trace.height = 50;
    trace.opacity = 0.6;
    views[0].m_vp = ON_Viewport::DefaultTopViewYUp;
    dn::putViewBitmap(&trace, views[0]);
    doc.setViewportViews(views);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_b36_opacity.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    CHECK(again.viewportViews().size() >= 2);
    if (again.viewportViews().size() >= 2) {
        const auto t = dn::viewBitmapOf(again.viewportViews()[0]), p = dn::viewBitmapOf(again.viewportViews()[1]);
        CHECK(t && t->path == "plan.png" && std::abs(t->opacity - 0.6) < 1e-9);
        CHECK(p && p->screen && std::abs(p->opacity - 0.35) < 1e-9);
    }
    std::filesystem::remove(path);
}

namespace {

// A camera as the viewport keeps one (yaw from +x toward +y, pitch down, roll anticlockwise as seen), its focal in
// pixels and principal point: where a world direction vanishes in its image (y down).
struct Cam {
    ON_3dVector d, right, up;
    double f;
    ON_2dPoint p;
    Cam(double yaw, double pitch, double roll, double focal, ON_2dPoint pp) : f(focal), p(pp)
    {
        const double y = yaw * ON_PI / 180, t = pitch * ON_PI / 180, r = roll * ON_PI / 180;
        d = ON_3dVector(std::cos(t) * std::cos(y), std::cos(t) * std::sin(y), -std::sin(t));
        ON_3dVector r0 = ON_CrossProduct(d, ON_3dVector::ZAxis);
        r0.Unitize();
        const ON_3dVector u0 = ON_CrossProduct(r0, d);
        right = std::cos(r) * r0 + std::sin(r) * u0;
        up = -std::sin(r) * r0 + std::cos(r) * u0;
    }
    ON_2dPoint vanish(const ON_3dVector& w) const
    {
        const double x = w * right, yy = -(w * up), z = w * d;
        return ON_2dPoint(p.x + f * x / z, p.y + f * yy / z);
    }
};

}  // namespace

// Card 36B: the camera from three vanishing points (three-point perspective) finds the principal point too, and a
// principal point given (a cropped photo) is used; the old two-point cases are as they were.
TEST(b36_camera_three_point_and_off_centre)
{
    const double w = 1600, h = 1000;
    // Looking down 20 degrees, 35 from +x toward +y, rolled 3 degrees, focal 900, the principal point off the middle.
    const Cam cam(35, 20, 3, 900, ON_2dPoint(830, 470));
    const ON_2dPoint v1 = cam.vanish(ON_3dVector::XAxis), v2 = cam.vanish(ON_3dVector::YAxis), v3 = cam.vanish(-ON_3dVector::ZAxis);
    const auto c = dn::cameraFromVanishingPoints(v1, v2, w, h, false, 1600, 1000, &v3);
    std::printf("  three-point: focal %.2f, yaw %.3f, pitch %.3f, roll %.3f, principal %.2f, %.2f, vertical check %.3g, off %.3f deg\n", c.focal,
                c.yaw, c.pitch, c.roll, c.principal.x, c.principal.y, c.verticalCheck, c.offCentre);
    CHECK(c.ok && c.threePoint && c.principalEstimated);
    CHECK(std::abs(c.focal - 900) < 0.5 && std::abs(c.yaw - 35) < 0.05 && std::abs(c.pitch - 20) < 0.05 && std::abs(c.roll - 3) < 1);
    CHECK(std::abs(c.principal.x - 830) < 0.5 && std::abs(c.principal.y - 470) < 0.5 && c.verticalCheck < 0.01);
    // The viewport's camera looks through the photo's middle: that direction vanishes there in the photo's camera.
    const ON_3dVector look = dn::vanishingViewDirection(c, ON_3dVector::XAxis);
    const ON_2dPoint at = cam.vanish(look);
    CHECK(std::abs(at.x - w / 2) < 0.5 && std::abs(at.y - h / 2) < 0.5);
    // The same photo with its principal point given and only two points: the same camera.
    const ON_2dPoint pp(830, 470);
    const auto g = dn::cameraFromVanishingPoints(v1, v2, w, h, false, 1600, 1000, nullptr, &pp);
    CHECK(g.ok && g.principalGiven && std::abs(g.focal - 900) < 0.5 && std::abs(g.yaw - 35) < 0.05 && std::abs(g.pitch - 20) < 0.05 &&
          std::abs(g.roll - c.roll) < 1e-6);
    // The first direction along +y: the view direction turns with it.
    const ON_3dVector lookY = dn::vanishingViewDirection(c, ON_3dVector::YAxis);
    CHECK(std::abs(lookY.x + look.y) < 1e-9 && std::abs(lookY.y - look.x) < 1e-9 && std::abs(lookY.z - look.z) < 1e-9);
    // A centred camera with no roll: the principal ray itself, and the old formulas' numbers.
    const Cam level(30, 10, 0, 800, ON_2dPoint(w / 2, h / 2));
    const ON_2dPoint a1 = level.vanish(ON_3dVector::XAxis), a2 = level.vanish(ON_3dVector::YAxis), a3 = level.vanish(-ON_3dVector::ZAxis);
    const auto l3 = dn::cameraFromVanishingPoints(a1, a2, w, h, true, 1600, 1000, &a3);
    CHECK(l3.ok && std::abs(l3.focal - 800) < 0.5 && std::abs(l3.pitch - 10) < 0.05 && std::abs(l3.roll) < 0.05 && l3.offCentre < 0.05);
    CHECK(l3.why.find("level is ignored") != std::string::npos);
    // Centred and rolled: the roll exactly (off centre it is the roll of the ray through the photo's middle).
    const Cam rolled(35, 20, 3, 900, ON_2dPoint(w / 2, h / 2));
    const ON_2dPoint b1 = rolled.vanish(ON_3dVector::XAxis), b2 = rolled.vanish(ON_3dVector::YAxis), b3 = rolled.vanish(-ON_3dVector::ZAxis);
    const auto r3 = dn::cameraFromVanishingPoints(b1, b2, w, h, false, 1600, 1000, &b3);
    CHECK(r3.ok && std::abs(r3.roll - 3) < 0.05 && std::abs(r3.yaw - 35) < 0.05 && std::abs(r3.pitch - 20) < 0.05 && r3.offCentre < 0.05);
    // Three points on one line: no camera.
    const ON_2dPoint m1(100, 500), m2(1500, 500), m3(800, 500);
    CHECK(!dn::cameraFromVanishingPoints(m1, m2, w, h, false, 0, 0, &m3).ok);
}

// Card 36B: the runner tells its observer each input as it reaches the command, what it drops, and each start (the
// window writes them to mcp_input.log while AI control is on).
TEST(b36_runner_input_observer)
{
    Session s;
    std::vector<std::string> seen;
    s.run.setInputObserver([&](const std::string& t) { seen.push_back(t); });
    s.run.input(dn::Input::enter());
    CHECK(!seen.empty() && seen.back() == "no command running: Enter");
    s.run.start("Line", "");
    CHECK(seen.back() == "start Line");
    s.run.input(dn::Input::picked(P(0, 0)));
    CHECK(seen.back().rfind("Line <- point", 0) == 0);
    s.run.input(dn::Input::escape());
    CHECK(seen.back() == "Line <- Esc");
}

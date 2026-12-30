// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BalloonLab (docs/commands/balloon.md, 修正 2026-11-17): the user's DONG BALLOON LAB's way of working, converted to
// DNURBS objects only at the end.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/Balloon.h"
#include "core/BalloonLab.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/Meshing.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Lab {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Lab()
    {
        dn::historySettings() = dn::HistorySettings{};
        dn::balloonSettings() = dn::BalloonSettings{};
        dn::balloonSettings().radius = 0.5;
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.start("BalloonLab");
    }
    void type(const std::string& t) { run.typed(t); }
    void enter() { run.input(dn::Input::enter()); }
    void esc() { run.input(dn::Input::escape()); }
    // The mouse over (x, y) in a Top view: a ray straight down, 0.01 a pixel.
    void at(double x, double y)
    {
        run.setCursorRay(ON_Line(P(x, y, 100), P(x, y, -100)), [](const ON_3dPoint&) { return 0.01; });
    }
    void mouse(int part, double x, double y, const std::string& text = {})
    {
        at(x, y);
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        in.point = P(x, y);
        in.text = text;
        run.input(in);
    }
    void click(double x, double y, bool shift = false)
    {
        mouse(0, x, y, shift ? "shift" : "");
        mouse(2, x, y, shift ? "shift click" : "click");
    }
    void dragFromTo(double x0, double y0, double x1, double y1)
    {
        mouse(0, x0, y0);
        for (int k = 1; k <= 4; ++k) mouse(1, x0 + (x1 - x0) * k / 4, y0 + (y1 - y0) * k / 4);
        mouse(2, x1, y1);
    }
    size_t shown() { return run.preview(ON_3dPoint::UnsetPoint).meshes.size(); }
    std::string mode()
    {
        for (const auto& o : run.prompt().options)
            if (o.name == "Mode") return o.value;
        return {};
    }
    std::vector<dn::ObjectId> tubes() const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects())
            if (auto i = dn::balloonInfo(*o.geometry); i && !i->sphere) out.push_back(o.id);
        return out;
    }
};

// Each face's turn (its corners' order) agrees with the normals at its corners: outward and counter-clockwise.
bool facesOutward(const dn::DisplayMesh& m, double* worst = nullptr)
{
    double w = 1;
    for (const auto& f : m.faces) {
        const ON_3dPoint a = m.vertices[size_t(f[0])], b = m.vertices[size_t(f[1])], c = m.vertices[size_t(f[2])];
        ON_3dVector n = ON_CrossProduct(b - a, c - a);
        if (f[2] == f[3] || n.Length() < 1e-14) n = ON_CrossProduct(b - a, c - a);
        if (!n.Unitize()) continue;
        ON_3dVector avg = m.normals[size_t(f[0])] + m.normals[size_t(f[1])] + m.normals[size_t(f[2])];
        if (!avg.Unitize()) continue;
        w = std::min(w, n * avg);
    }
    if (worst) *worst = w;
    return w > 0.3;
}

}  // namespace

// The drawing meshes: a tube with round caps, a loop that meets itself, a sphere; all wound outward.
TEST(balloon_lab_meshes)
{
    auto c = dn::balloonCenterline({P(0, 0), P(4, 3), P(8, 0, 2)}, false, dn::BalloonCurve::CatmullRom);
    const auto tube = dn::balloonTubeMesh(dn::balloonPath(*c), 0.5, true, true);
    double w = 0;
    CHECK(tube && !tube->faces.empty());
    CHECK(facesOutward(*tube, &w));
    std::printf("  tube: %zu points, %zu faces, worst facing %.3f\n", tube->vertices.size(), tube->faces.size(), w);
    // Every point about the radius from the centerline (the caps' from their end).
    const dn::BalloonPath path = dn::balloonPath(*c);
    double lo = 1e9, hi = 0;
    for (const ON_3dPoint& p : tube->vertices) {
        double d = 0;
        path.nearest(p, &d);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    std::printf("  tube surface from the centerline %.4f .. %.4f\n", lo, hi);
    CHECK(lo > 0.45 && hi < 0.55);
    std::vector<ON_3dPoint> ring;
    for (int k = 0; k < 9; ++k) ring.push_back(P(3 * std::cos(2 * ON_PI * k / 9), 3 * std::sin(2 * ON_PI * k / 9), 0.4 * std::sin(4 * ON_PI * k / 9)));
    auto lc = dn::balloonCenterline(ring, true, dn::BalloonCurve::Centripetal);
    const auto loop = dn::balloonTubeMesh(dn::balloonPath(*lc), 0.3, true, true);
    CHECK(facesOutward(*loop, &w));
    // The loop's seam: the last ring's quads reach the first ring (no open end).
    std::map<std::pair<int, int>, int> edges;
    for (const auto& f : loop->faces)
        for (int k = 0; k < 4; ++k) {
            int a = f[size_t(k)], b = f[size_t((k + 1) % 4)];
            if (a == b) continue;
            edges[{std::min(a, b), std::max(a, b)}]++;
        }
    bool closed = true;
    for (const auto& [e, n] : edges) closed = closed && n == 2;
    CHECK(closed);
    const auto sph = dn::balloonSphereMesh(P(1, 2, 3), 2);
    CHECK(facesOutward(*sph, &w));
}

// Draw: points, Enter makes a lab tube (nothing in the document yet) and goes to Edit; the lab's undo and redo; a
// point being drawn is taken back first.
TEST(balloon_lab_draw_undo)
{
    Lab l;
    CHECK(l.run.active() && l.run.prompt().balloonLab && l.mode() == "Draw");
    l.click(0, 0);
    l.click(4, 2);
    l.click(8, 0);
    CHECK(l.shown() == 1);  // the tube being drawn, live
    l.type("Undo");         // the last point
    l.click(9, 1);
    l.enter();
    CHECK(l.run.active());
    CHECK(l.mode() == "Edit");
    CHECK(l.doc.objects().empty());
    CHECK(l.shown() == 1);
    l.type("Draw");
    l.click(0, 5);
    l.click(6, 5);
    l.enter();
    CHECK(l.shown() == 2);
    l.type("Undo");
    CHECK(l.shown() == 1);
    l.type("Redo");
    CHECK(l.shown() == 2);
    // Convert: both as balloon tubes with their centerlines and History, in the document now.
    l.enter();
    CHECK(!l.run.active());
    const auto tubes = l.tubes();
    CHECK(tubes.size() == 2);
    for (auto t : tubes) CHECK(dn::balloonCenterlineOf(l.doc, t) != 0 && dn::hasHistory(*l.doc.find(t)));
    CHECK(l.doc.objects().size() == 4);
    // The first tube's last point is the one clicked after the undo.
    bool found = false;
    for (auto t : tubes) {
        const auto i = dn::balloonCurrentInfo(l.doc, t);
        if (i && i->through.size() == 3 && i->through[2].DistanceTo(P(9, 1)) < 1e-9) found = true;
    }
    CHECK(found);
    // One undo step of the document takes the whole conversion back.
    l.doc.undo();
    CHECK(l.doc.objects().empty());
}

// Edit drags a selected tube's point (one lab undo step); Move drags the selected balloons.
TEST(balloon_lab_edit_move)
{
    Lab l;
    for (auto p : {P(0, 0), P(5, 0), P(10, 0)}) l.click(p.x, p.y);
    l.enter();  // Edit, the tube selected
    l.dragFromTo(5, 0, 5, 3);
    l.type("Move");
    l.dragFromTo(10, 0, 10, 4);  // on the tube's end: the whole tube 4 up
    l.type("Undo");              // the move back
    l.type("Redo");
    l.type("Convert");
    CHECK(!l.run.active());
    const auto tubes = l.tubes();
    CHECK(tubes.size() == 1);
    if (tubes.empty()) return;
    const auto i = dn::balloonCurrentInfo(l.doc, tubes[0]);
    CHECK(i && i->through.size() == 3);
    if (!i || i->through.size() != 3) return;
    std::printf("  points %.3f,%.3f  %.3f,%.3f  %.3f,%.3f\n", i->through[0].x, i->through[0].y, i->through[1].x, i->through[1].y,
                i->through[2].x, i->through[2].y);
    CHECK(i->through[0].DistanceTo(P(0, 4)) < 1e-6);
    CHECK(i->through[1].DistanceTo(P(5, 7)) < 1e-6);
    CHECK(i->through[2].DistanceTo(P(10, 4)) < 1e-6);
}

// Snap: a point clicked on a lab balloon lands on its surface (half sunk in with SnapOffset 0).
TEST(balloon_lab_snap)
{
    Lab l;
    l.click(0, 0);
    l.click(10, 0);
    l.enter();
    l.type("Draw");
    l.type("Radius=0.25");
    l.click(5, 0);  // straight down onto the first tube: its top
    l.click(5, 6);
    l.enter();
    l.type("Convert");
    const auto tubes = l.tubes();
    CHECK(tubes.size() == 2);
    for (auto t : tubes) {
        const auto i = dn::balloonCurrentInfo(l.doc, t);
        if (i && std::abs(i->radius - 0.25) < 1e-12) {
            std::printf("  second tube starts at %.4f %.4f %.4f\n", i->through[0].x, i->through[0].y, i->through[0].z);
            CHECK(i->through[0].DistanceTo(P(5, 0, 0.5)) < 1e-3);
        }
    }
}

// B breaks where clicked, J joins the two back (or closes one), R rebuilds; colours; tween, array, mirror, sphere.
TEST(balloon_lab_tools)
{
    Lab l;
    l.type("Color=2");
    for (auto p : {P(0, 0), P(6, 0), P(12, 0)}) l.click(p.x, p.y);
    l.enter();
    l.type("Break");
    l.click(6, 0);
    CHECK(l.shown() == 2);
    l.type("Break");  // off
    l.type("Select");
    l.click(2, 0);
    l.click(10, 0, true);
    l.type("Join");
    CHECK(l.shown() == 1);
    l.type("Rebuild=5");
    // Tween with a second tube drawn above it.
    l.type("Draw");
    l.type("SelectNone");  // else the colour goes onto the selected tube too, as in the tool
    l.type("Color=#2050c8");
    l.click(0, 8);
    l.click(12, 8);
    l.enter();
    l.type("Select");
    l.click(3, 0);
    l.click(3, 8, true);
    dn::balloonSettings().tweenCount = 2;
    l.type("Tween");
    CHECK(l.shown() == 4);
    // The selected (the two in-betweens) mirrored across y = -2, then a polar array of 3 round Z through (6, -2).
    dn::balloonSettings().center = P(6, -2, 0);
    l.type("Mirror=Y");
    CHECK(l.shown() == 6);
    dn::balloonSettings().polarCount = 3;
    dn::balloonSettings().polarAxis = 2;
    l.type("ArrayPolar");
    CHECK(l.shown() == 10);
    l.type("Sphere");
    CHECK(l.shown() == 11);
    l.type("Delete");  // the new sphere (selected)
    CHECK(l.shown() == 10);
    l.type("Sphere");
    l.type("Hide");
    CHECK(l.shown() == 10);
    l.type("ShowAll");
    CHECK(l.shown() == 11);
    l.type("Convert");
    CHECK(!l.run.active());
    const auto tubes = l.tubes();
    CHECK(tubes.size() == 10);
    // Colours kept: the first (red) tube and the in-betweens blended towards blue.
    int red = 0, blended = 0;
    for (auto t : tubes) {
        const ON_Color c = l.doc.find(t)->color;
        if (c == dn::balloonSwatches()[1]) ++red;
        else if (c.Blue() > 60 && c.Red() > 60) ++blended;
    }
    std::printf("  %d red, %d blended\n", red, blended);
    if (red != 1) std::printf("%s", l.said.c_str());
    CHECK(red == 1);
    CHECK(blended == 8);
    // The joined tube went through 5 points.
    bool five = false;
    for (auto t : tubes)
        if (const auto i = dn::balloonCurrentInfo(l.doc, t); i && i->through.size() == 5) five = true;
    CHECK(five);
}

// Esc steps back (the break tool, the tube being drawn, the selection), then leaves the lab; its balloons are kept
// with the document (nothing made) and the next BalloonLab goes on with them. An empty lab is left at once.
TEST(balloon_lab_escape)
{
    Lab l;
    l.click(0, 0);
    l.click(4, 0);
    l.enter();  // a tube, selected
    l.type("Draw");
    l.click(0, 3);
    l.esc();  // the point being drawn
    CHECK(l.run.active() && l.shown() == 1);
    l.esc();  // the selection
    CHECK(l.run.active());
    l.esc();  // leaves, keeping the tube
    CHECK(!l.run.active());
    CHECK(l.doc.objects().empty());
    CHECK(!l.doc.balloonLab().empty());
    l.run.start("BalloonLab");
    CHECK(l.run.active() && l.shown() == 1);
    Lab e;
    e.esc();
    CHECK(!e.run.active());
    CHECK(e.doc.balloonLab().empty());
}

// The user's case: tubes drawn, not converted, then BalloonLab (or BalloonTube, or any command) started again: the
// tubes are still there. Discard asks (Enter keeps them); Yes throws them away; Convert empties what is kept.
TEST(balloon_lab_kept)
{
    Lab l;
    l.type("Color=3");
    for (auto p : {P(0, 0), P(5, 2), P(10, 0)}) l.click(p.x, p.y);
    l.enter();
    l.type("Draw");
    l.click(0, 6);
    l.click(8, 6);
    l.enter();
    CHECK(l.shown() == 2);
    l.run.start("BalloonLab");  // again, while it runs
    CHECK(l.run.active() && l.shown() == 2);
    l.run.start("BalloonTube");  // another command
    CHECK(l.run.runningName() == "BalloonTube");
    l.esc();
    l.run.start("Line");
    l.esc();
    l.run.start("BalloonLab");
    CHECK(l.shown() == 2);
    CHECK(l.said.find("goes on with its 2 balloons") != std::string::npos);
    l.type("Leave");
    CHECK(!l.run.active() && !l.doc.balloonLab().empty());
    l.run.start("BalloonLab");
    l.type("Discard");
    CHECK(l.run.prompt().text.find("Discard") != std::string::npos);
    l.enter();  // no
    CHECK(l.run.active() && l.shown() == 2 && !l.doc.balloonLab().empty());
    l.type("Discard");
    l.type("Yes");
    CHECK(!l.run.active() && l.doc.balloonLab().empty() && l.doc.objects().empty());
    l.run.start("BalloonLab");
    CHECK(l.shown() == 0);
    l.click(0, 0);
    l.click(3, 0);
    l.enter();
    l.type("Convert");
    CHECK(l.doc.balloonLab().empty());
    CHECK(l.tubes().size() == 1);
}

// The kept balloons in the tool's JSON read back as they were (points, radius, caps, kind, colour, hidden), and the
// file keeps them: saved, opened into another document, BalloonLab goes on with them.
TEST(balloon_lab_saved_with_file)
{
    std::vector<dn::DongBalloon> in(2);
    in[0].points = {P(0, 0, 0), P(1.5, -2.25, 3), P(4, 1, 0.5)};
    in[0].radius = 0.37;
    in[0].kind = dn::BalloonCurve::Chordal;
    in[0].capEnd = false;
    in[0].color = ON_Color(10, 200, 30);
    in[0].material = "pearl";
    in[1].sphere = true;
    in[1].center = P(2, -3, 4);
    in[1].radius = 0.8;
    in[1].hidden = true;
    std::vector<dn::DongBalloon> back;
    std::string why;
    CHECK(dn::readDongBalloons(dn::writeDongBalloons(in), back, why));
    CHECK(back.size() == 2);
    if (back.size() == 2) {
        CHECK(back[0].points.size() == 3 && back[0].points[1].DistanceTo(P(1.5, -2.25, 3)) < 1e-9);
        CHECK(std::abs(back[0].radius - 0.37) < 1e-12 && back[0].kind == dn::BalloonCurve::Chordal && back[0].capStart && !back[0].capEnd);
        CHECK(back[0].color == ON_Color(10, 200, 30) && back[0].material == "pearl" && !back[0].closed);
        CHECK(back[1].sphere && back[1].center.DistanceTo(P(2, -3, 4)) < 1e-9 && back[1].hidden);
    }
    Lab l;
    for (auto p : {P(0, 0), P(5, 2), P(10, 0)}) l.click(p.x, p.y);
    l.enter();
    l.type("Sphere");
    l.type("Leave");
    const std::string file = (std::filesystem::temp_directory_path() / "dnurbs_balloon_lab_kept.3dm").string();
    CHECK(dn::write3dm(l.doc, file, &why));
    Lab o;
    o.esc();  // the fresh lab of the second session left (nothing in it)
    CHECK(dn::read3dm(o.doc, file, &why));
    CHECK(!o.doc.balloonLab().empty());
    o.run.start("BalloonLab");
    CHECK(o.shown() == 2);
    o.type("Convert");
    CHECK(o.tubes().size() == 1);
    if (o.tubes().size() == 1) {
        const auto i = dn::balloonCurrentInfo(o.doc, o.tubes()[0]);
        CHECK(i && i->through.size() == 3 && i->through[1].DistanceTo(P(5, 2)) < 1e-9 && std::abs(i->radius - 0.5) < 1e-12);
    }
    std::remove(file.c_str());
}

// The user's hummingbird read into the lab, drawn at once, then converted: 39 tubes and 21 spheres.
TEST(balloon_lab_hummingbird)
{
    Lab l;
    const std::string path = std::string(DNURBS_SOURCE_DIR) + "/tests/data/dong_hummingbird.json";
    const auto t0 = std::chrono::steady_clock::now();
    l.type("Import=" + path);
    const auto t1 = std::chrono::steady_clock::now();
    const size_t n = l.shown();
    const auto t2 = std::chrono::steady_clock::now();
    l.shown();  // again: the meshes kept
    const auto t3 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::printf("  read %.1f ms, first drawing %.1f ms, again %.2f ms, %zu balloons\n", ms(t0, t1), ms(t1, t2), ms(t2, t3), n);
    CHECK(n == 60);
    CHECK(ms(t2, t3) < testing::loadScaled(50));
    // A ray onto the bird picks a balloon.
    l.type("Select");
    l.type("SelectAll");
    l.type("Convert");
    CHECK(!l.run.active());
    int tubes = 0, spheres = 0;
    for (const auto& o : l.doc.objects())
        if (auto i = dn::balloonInfo(*o.geometry)) (i->sphere ? spheres : tubes)++;
    std::printf("  converted: %d tubes, %d spheres\n", tubes, spheres);
    CHECK(tubes == 39 && spheres == 21);
}

// ---- 修正 2026-12-27 (the user: "convert 之后就没办法再按 balloon 物体编辑了"): converted balloons worked on again.

namespace {

// The document's look at one balloon: where its tube is against its own mark (0: about its centerline at its radius).
double tubeError(const dn::Document& doc, dn::ObjectId id)
{
    const auto i = dn::balloonCurrentInfo(doc, id);
    if (!i || i->path.size() < 2) return 1e300;
    const auto m = dn::cachedMesh(doc.find(id)->geometry);
    if (!m) return 1e300;
    const auto path = dn::balloonPath(i->path, i->closed);
    double worst = 0;
    for (const auto& v : m->vertices) worst = std::max(worst, std::abs(path.pointAt(path.nearest(v)).DistanceTo(v) / i->radius - 1));
    return worst;
}

}  // namespace

TEST(balloon_lab_edits_converted_in_place)
{
    Lab l;
    l.type("Color=2");
    for (auto p : {P(0, 0), P(5, 0), P(10, 0)}) l.click(p.x, p.y);
    l.enter();
    l.type("Convert");
    CHECK(l.tubes().size() == 1 && l.doc.objects().size() == 2);
    if (l.tubes().empty()) return;
    const auto id = l.tubes()[0];
    const auto line = dn::balloonCenterlineOf(l.doc, id);
    const ON_UUID uuid = l.doc.find(id)->uuid;
    // Convert leaves the tube selected: the lab started again edits it at once.
    CHECK(l.doc.selected() == std::vector<dn::ObjectId>{id});
    l.run.start("BalloonLab");
    CHECK(l.mode() == "Edit" && l.shown() == 1);
    CHECK(!l.doc.isVisible(*l.doc.find(id)) && !l.doc.isVisible(*l.doc.find(line)));  // drawn by the lab, not twice
    CHECK(l.doc.balloonLab().empty());                                                // nothing changed: nothing to keep
    l.dragFromTo(5, 0, 5, 3);
    l.type("Radius=0.8");
    l.type("ApplyStyle");
    l.type("Convert");
    CHECK(!l.run.active() && l.doc.balloonLab().empty());
    CHECK(l.doc.objects().size() == 2);  // the same two objects
    const auto* o = l.doc.find(id);
    CHECK(o && o->uuid == uuid && l.doc.isVisible(*o) && dn::hasHistory(*o));
    CHECK(o->color == dn::balloonSwatches()[1]);
    CHECK(dn::balloonCenterlineOf(l.doc, id) == line);
    const auto i = dn::balloonCurrentInfo(l.doc, id);
    CHECK(i && std::abs(i->radius - 0.8) < 1e-9 && i->through.size() == 3 && i->through[1].DistanceTo(P(5, 3)) < 1e-6);
    std::printf("  tube against its centerline %.4f\n", tubeError(l.doc, id));
    CHECK(tubeError(l.doc, id) < 0.05);
    CHECK(l.said.find("1 balloon changed in place") != std::string::npos);
    // One undo step of the document: as it was; redone, the new one.
    l.doc.undo();
    const auto u = dn::balloonCurrentInfo(l.doc, id);
    CHECK(u && std::abs(u->radius - 0.5) < 1e-9 && u->through[1].DistanceTo(P(5, 0)) < 1e-6);
    CHECK(l.doc.objects().size() == 2);
    l.doc.redo();
    const auto r = dn::balloonCurrentInfo(l.doc, id);
    CHECK(r && std::abs(r->radius - 0.8) < 1e-9);
    // History goes on with the new radius: the centerline moved, the tube follows it.
    l.doc.setSelection({line});
    l.run.start("Move");
    l.type("0,0,0");
    l.type("0,0,7");
    const auto h = dn::balloonCurrentInfo(l.doc, id);
    CHECK(h && std::abs(h->radius - 0.8) < 1e-9 && std::abs(h->path[0].z - 7) < 1e-6);
    CHECK(tubeError(l.doc, id) < 0.05);
}

// In the lab a click takes a converted balloon in, one step of the lab's undo; leaving without a change leaves nothing.
TEST(balloon_lab_click_takes_in)
{
    Lab l;
    for (double y : {0.0, 5.0, 10.0}) {
        l.type("Draw");
        l.click(0, y);
        l.click(8, y);
        l.enter();
    }
    l.type("Convert");
    CHECK(l.tubes().size() == 3);
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    CHECK(l.shown() == 0);
    l.type("Select");
    l.click(4, 5);
    CHECK(l.shown() == 1);
    l.click(4, 10, true);
    CHECK(l.shown() == 2);
    l.type("Undo");
    CHECK(l.shown() == 1);
    int seen = 0;
    for (auto t : l.tubes()) seen += l.doc.isVisible(*l.doc.find(t));
    CHECK(seen == 2);
    l.type("Undo");
    CHECK(l.shown() == 0);
    l.type("Redo");
    CHECK(l.shown() == 1);
    l.type("Leave");
    CHECK(!l.run.active() && l.doc.balloonLab().empty());
    CHECK(l.doc.labHidden().empty());
    // Move takes in what it grabs; another command started meanwhile: the change is kept, the object shown as it was.
    l.run.start("BalloonLab");
    l.type("Move");
    l.dragFromTo(8, 5, 8, 6);
    CHECK(l.shown() == 1 && !l.doc.balloonLab().empty());
    l.run.start("Line");
    l.esc();
    CHECK(l.doc.labHidden().empty());
    l.run.start("BalloonLab");
    CHECK(l.shown() == 1 && l.doc.labHidden().size() == 2);
    l.type("Convert");
    CHECK(l.tubes().size() == 3 && l.doc.objects().size() == 6);
    int moved = 0;
    for (auto t : l.tubes())
        if (const auto i = dn::balloonCurrentInfo(l.doc, t); i && std::abs(i->through[0].y - 6) < 1e-6) ++moved;
    CHECK(moved == 1);
    // Locked balloons are left alone.
    const auto first = l.tubes()[0];
    l.doc.setState(first, false, true);
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    l.type("Select");
    l.click(4, 0);
    CHECK(l.shown() == 0);
    l.esc();
}

// Break, Join, Delete and copies of converted balloons: the objects follow, none left behind or doubled.
TEST(balloon_lab_converted_break_join_delete)
{
    Lab l;
    for (double y : {0.0, 5.0, 10.0}) {
        l.type("Draw");
        l.click(0, y);
        l.click(6, y);
        l.click(12, y);
        l.enter();
    }
    l.type("Convert");
    const auto was = l.tubes();
    CHECK(was.size() == 3);
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    l.type("Break");
    l.click(6, 0);  // straight at a document's balloon
    CHECK(l.shown() == 2);
    l.type("Break");
    l.type("Convert");
    CHECK(l.tubes().size() == 4 && l.doc.objects().size() == 8);
    CHECK(l.doc.find(was[0]) != nullptr);
    for (auto t : l.tubes()) CHECK(tubeError(l.doc, t) < 0.05);
    // The two halves joined again, the middle tube deleted, the last copied.
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    l.type("Select");
    l.click(2, 0);
    l.click(10, 0, true);
    l.type("Join");
    l.click(6, 5);
    l.type("Delete");
    CHECK(!l.doc.balloonLab().empty());
    l.type("Leave");  // kept, deletion and all
    CHECK(l.tubes().size() == 4);
    l.run.start("BalloonLab");
    l.type("Select");
    l.click(6, 10);
    l.type("Duplicate");
    l.type("Convert");
    std::printf("%s", l.said.substr(l.said.rfind("Converted")).c_str());
    CHECK(l.tubes().size() == 3 && l.doc.objects().size() == 6);
    CHECK(l.doc.find(was[0]) && !l.doc.find(was[1]) && l.doc.find(was[2]));
    // Only a deletion kept: it still counts.
    l.doc.setSelection({was[0]});
    l.run.start("BalloonLab");
    l.type("Delete");
    l.type("Leave");
    CHECK(!l.doc.balloonLab().empty() && l.tubes().size() == 3);
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    l.enter();
    CHECK(!l.run.active() && l.tubes().size() == 2 && l.doc.balloonLab().empty());
}

// Spheres and tubes moved, turned or scaled as objects since come in where they are; one squashed by hand does not.
TEST(balloon_lab_takes_moved_ones)
{
    Lab l;
    l.click(0, 0);
    l.click(6, 0);
    l.enter();
    l.type("Convert");
    const auto tube = l.tubes()[0];
    l.doc.setSelection({tube});  // the tube alone, off its centerline
    l.run.start("Move");
    l.type("0,0,0");
    l.type("0,20,0");
    const auto ball = dn::addBalloonSphere(l.doc, P(1, 2, 3), 0.5);
    l.doc.setSelection({ball});
    l.run.start("Move");
    l.type("0,0,0");
    l.type("10,0,0");
    l.doc.setSelection({ball});
    l.run.start("Scale");
    l.type("11,2,3");
    l.type("2");
    const auto bi = dn::balloonInfo(*l.doc.find(ball)->geometry);
    CHECK(bi && bi->center.DistanceTo(P(11, 2, 3)) < 1e-6 && std::abs(bi->radius - 1) < 1e-6);
    l.doc.setSelection({tube, ball});
    l.run.start("BalloonLab");
    CHECK(l.shown() == 2 && l.mode() == "Select");
    l.type("Nudge=Z+");
    l.type("Convert");
    const auto ti = dn::balloonCurrentInfo(l.doc, tube);
    const auto si = dn::balloonInfo(*l.doc.find(ball)->geometry);
    CHECK(ti && std::abs(ti->through[0].y - 20) < 1e-6 && ti->through[0].z > 1e-6);
    CHECK(si && si->center.z > 3 + 1e-6 && std::abs(si->radius - 1) < 1e-6);
    CHECK(tubeError(l.doc, tube) < 0.05);
    if (si) CHECK(l.doc.find(ball)->geometry->BoundingBox().Center().DistanceTo(si->center) < 1e-3);
    // Not changed and without a centerline (an imported or copied one, made by an older version): made again all the same.
    const auto old = l.doc.find(tube)->geometry;
    l.doc.setSelection({tube});
    l.run.start("BalloonLab");
    l.type("Convert");
    CHECK(l.doc.find(tube)->geometry != old && tubeError(l.doc, tube) < 0.05);
    // Squashed to a third: no plain sphere any more.
    auto g = std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(l.doc.find(ball)->geometry->Duplicate()));
    g->Transform(ON_Xform::ScaleTransformation(ON_Plane(si->center, ON_3dVector::ZAxis), 1, 1, 1.0 / 3));
    CHECK(l.doc.replace(ball, *g));
    l.doc.setSelection({ball});
    l.run.start("BalloonLab");
    CHECK(l.shown() == 0);
    CHECK(l.said.find("reshaped by hand") != std::string::npos);
    l.esc();
}

// Drawn and converted: the same shape, also with tight bends and points close together (the user's picture).
TEST(balloon_lab_drawn_is_converted)
{
    const std::vector<std::vector<ON_3dPoint>> lines = {
        {P(0, 0), P(0.3, 0)}, {P(0, 0), P(1.2, 0.1), P(1.4, 1.3)}, {P(0, 0), P(3, 0), P(3, 0.9), P(0, 0.9)}, {P(0, 0), P(4, 3), P(8, 0, 2)}};
    for (const auto& pts : lines) {
        const auto c = dn::balloonCenterline(pts, false, dn::BalloonCurve::CatmullRom);
        CHECK(c != nullptr);
        dn::BalloonTubeOptions o;
        o.radius = 0.8;
        const auto made = dn::balloonTube(*c, o, 0.001);
        CHECK(made.geometry != nullptr);
        if (!made.geometry) continue;
        const auto path = dn::balloonPath(*c);
        const auto m = dn::cachedMesh(std::shared_ptr<const ON_Geometry>(ON_Geometry::Cast(made.geometry->Duplicate())));
        const auto drawn = dn::balloonTubeMesh(path, o.radius, true, true);
        auto furthest = [&](const dn::DisplayMesh& d) {
            double w = 0;
            for (const auto& v : d.vertices) w = std::max(w, path.pointAt(path.nearest(v)).DistanceTo(v) / o.radius);
            return w;
        };
        const double a = furthest(*m), b = furthest(*drawn);
        std::printf("  converted reaches %.3f radius, drawn %.3f\n", a, b);
        CHECK(a < 1.035 && b < 1.02);
    }
}

// 2026-12-27 (the user: a balloon's thickness could not be changed while editing it): Radius and Curve act on the
// selected balloons at once, without Style; a spin box's steps are one undo; in Draw they are the next tube's.
TEST(balloon_lab_radius_on_selected)
{
    Lab l;
    auto radii = [&l] {
        std::vector<double> r;
        const auto pv = l.run.preview(ON_3dPoint::UnsetPoint);
        for (const auto& m : pv.meshes) {
            ON_BoundingBox b;
            for (const auto& v : m.mesh->vertices) b.Set(v, true);
            r.push_back(0.5 * (b.m_max.z - b.m_min.z));  // tubes lying flat
        }
        return r;
    };
    auto near = [](double a, double b) { return std::abs(a - b) < 0.03 * b; };
    auto option = [&l](const char* name) {
        for (const auto& o : l.run.prompt().options)
            if (o.name == name) return o.value;
        return std::string();
    };
    l.click(0, 0), l.click(5, 0), l.click(10, 0);
    l.enter();  // made, selected, Edit
    CHECK(l.mode() == "Edit" && dn::balloonSettings().labSelected == 1);
    for (const char* v : {"Radius=0.6", "Radius=0.7", "Radius=0.8"}) l.type(v);
    CHECK(radii().size() == 1 && near(radii()[0], 0.8));
    CHECK(l.said.find("Radius 0.8 on 1 balloon.") != std::string::npos);
    l.type("Undo");  // the three steps at once, and the panel's radius with them
    CHECK(near(radii()[0], 0.5) && option("Radius") == "0.5");
    l.type("Redo");
    CHECK(near(radii()[0], 0.8) && option("Radius") == "0.8");
    // Asked for: the value typed next.
    l.type("Radius");
    l.type("1");
    CHECK(near(radii()[0], 1));
    // In Draw the next tube's: the one made stays.
    l.type("Draw");
    CHECK(dn::balloonSettings().labSelected == 0);
    l.type("Radius=0.3");
    CHECK(near(radii()[0], 1));
    l.click(0, 5), l.click(10, 5);
    l.enter();
    CHECK(radii().size() == 2 && near(radii()[0], 1) && near(radii()[1], 0.3));
    // One clicked: its own radius is shown; two selected: both.
    l.type("Select");
    l.click(5, 0);
    CHECK(option("Radius") == "1");
    l.click(5, 5, true);
    CHECK(dn::balloonSettings().labSelected == 2);
    l.type("Radius=0.4");
    CHECK(near(radii()[0], 0.4) && near(radii()[1], 0.4));
    CHECK(l.said.find("Radius 0.4 on 2 balloons.") != std::string::npos);
    l.type("Curve=Chordal");
    CHECK(l.said.find("Chordal on 2 balloons.") != std::string::npos);
    l.type("Radius=0");  // not one: nothing changes
    CHECK(near(radii()[0], 0.4));
    l.type("Convert");
    CHECK(l.tubes().size() == 2 && dn::balloonSettings().labSelected == 0);
    for (auto id : l.tubes()) {
        const auto i = dn::balloonCurrentInfo(l.doc, id);
        CHECK(i && std::abs(i->radius - 0.4) < 1e-9 && i->kind == dn::BalloonCurve::Chordal);
    }
    // Converted ones, taken in again: changed in place.
    l.run.start("BalloonLab");
    l.type("Radius=0.9");
    l.type("Convert");
    CHECK(l.tubes().size() == 2);
    for (auto id : l.tubes()) CHECK(std::abs(dn::balloonCurrentInfo(l.doc, id)->radius - 0.9) < 1e-9);
}

// 修正 2026-12-29 (the user: balloons could not be undone). The lab's undo goes on after it was left and entered again,
// by Leave or by another command; with nothing left to undo and nothing changed, Undo leaves it.
TEST(balloon_lab_undo_after_leaving)
{
    Lab l;
    for (double y : {0.0, 4.0, 8.0}) {
        l.type("Draw");
        l.click(0, y);
        l.click(6, y);
        l.enter();
    }
    CHECK(l.shown() == 3);
    l.type("Leave");
    CHECK(!l.run.active() && dn::balloonLabUndoNext(l.doc));
    l.run.start("BalloonLab");
    l.type("Undo");
    CHECK(l.shown() == 2);
    l.type("Redo");
    CHECK(l.shown() == 3);
    l.type("Undo");
    l.run.start("Point");  // another command: a step of the document's
    CHECK(l.run.runningName() == "Point");
    l.type("20,20,0");
    if (l.run.active()) l.enter();
    CHECK(l.doc.objects().size() == 1);
    CHECK(!dn::balloonLabUndoNext(l.doc));  // the point is the last thing done
    l.doc.undo();
    CHECK(dn::balloonLabUndoNext(l.doc));  // then the lab's
    l.run.start("BalloonLab");
    CHECK(l.shown() == 2);
    l.type("Undo");
    CHECK(l.shown() == 1);
    l.type("Undo");
    CHECK(l.run.active() && l.shown() == 0);
    l.type("Undo");  // nothing left: the lab ends
    CHECK(!l.run.active());
}

// The lab is not gone on with when its objects were changed meanwhile: they are read again.
TEST(balloon_lab_undo_not_stale)
{
    Lab l;
    l.click(0, 0);
    l.click(6, 0);
    l.enter();
    l.type("Convert");
    const auto tubes = l.tubes();
    CHECK(tubes.size() == 1);
    if (tubes.empty()) return;
    const auto line = dn::balloonCenterlineOf(l.doc, tubes[0]);
    l.run.start("BalloonLab");
    l.type("Radius=0.7");
    l.type("ApplyStyle");
    l.type("Leave");
    CHECK(dn::balloonLabUndoNext(l.doc));
    l.doc.setSelection({line});
    l.run.start("Move");
    l.type("0,0,0");
    l.type("0,0,3");
    CHECK(!dn::balloonLabUndoNext(l.doc));
    l.doc.undo();
    CHECK(dn::balloonLabUndoNext(l.doc));
}

// Undo of Convert: the objects go and the balloons are the lab's again, its undo with them; Redo converts again.
TEST(balloon_lab_convert_undone)
{
    Lab l;
    l.click(0, 0);
    l.click(6, 0);
    l.enter();
    l.type("Mirror=Y");  // on the axis itself: nothing to see, so not made
    CHECK(l.shown() == 1);
    CHECK(l.said.find("mirror image there already") != std::string::npos);
    l.type("Mirror=X");
    CHECK(l.shown() == 2);
    l.type("Convert");
    CHECK(!l.run.active() && l.tubes().size() == 2 && l.doc.balloonLab().empty());
    CHECK(!l.doc.takeBalloonLabReturned());
    l.doc.undo();
    CHECK(l.doc.objects().empty() && !l.doc.balloonLab().empty());
    CHECK(l.doc.takeBalloonLabReturned() && !l.doc.takeBalloonLabReturned());
    CHECK(l.doc.redoConvertsBalloonLab());
    l.run.start("BalloonLab");
    CHECK(l.shown() == 2);
    l.type("Leave");
    CHECK(l.doc.canRedo() && l.doc.redo());
    CHECK(l.tubes().size() == 2 && l.doc.balloonLab().empty());
    l.doc.undo();
    CHECK(l.tubes().empty());
    l.run.start("BalloonLab");
    l.type("Undo");  // the mirroring
    CHECK(l.shown() == 1);
    CHECK(!l.doc.redoConvertsBalloonLab() && !l.doc.canRedo());  // other balloons now: converting those would lose this
    CHECK(!l.doc.redo() && l.tubes().empty());
    l.type("Convert");
    CHECK(l.tubes().size() == 1);
}

// Balloons drawn after the Convert that is undone stay beside those it brings back.
TEST(balloon_lab_convert_undone_beside_new)
{
    Lab l;
    l.click(0, 0);
    l.click(6, 0);
    l.enter();
    l.type("Convert");
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    l.type("Draw");
    l.click(0, 9);
    l.click(6, 9);
    l.enter();
    l.type("Leave");
    CHECK(l.tubes().size() == 1);
    l.doc.undo();
    CHECK(l.tubes().empty());
    l.run.start("BalloonLab");
    CHECK(l.shown() == 2);
}

// Mirror by two points, as any drawing program mirrors: the selected balloons, or those clicked when none is.
TEST(balloon_lab_mirror_line)
{
    Lab l;
    l.type("Color=2");
    for (auto p : {P(1, 0), P(3, 2), P(6, 1)}) l.click(p.x, p.y);
    l.enter();
    l.type("Mirror");
    CHECK(l.run.prompt().text.find("Start of the mirror line") != std::string::npos);
    CHECK(!l.run.prompt().wantsRay);  // points with the object snaps
    l.type("0,0,0");
    CHECK(l.run.prompt().text.find("End of the mirror line") != std::string::npos);
    CHECK(l.run.preview(P(0, 5)).meshes.size() == 2);  // the copy, live
    l.type("0,0,0");                                   // the same point: asked again
    CHECK(l.run.prompt().text.find("End of the mirror line") != std::string::npos);
    l.type("0,5,0");
    CHECK(l.shown() == 2 && l.run.active());
    CHECK(l.said.find("1 balloon mirrored.") != std::string::npos);
    l.type("Undo");
    CHECK(l.shown() == 1);
    l.type("Redo");
    CHECK(l.shown() == 2);
    // None selected: clicked first. A line at 45 degrees swaps x and y.
    l.type("SelectNone");
    l.type("Mirror");
    CHECK(l.run.prompt().text.find("Balloons to mirror") != std::string::npos);
    l.enter();  // none yet: it asks on, and never converts
    CHECK(l.run.active() && l.run.prompt().text.find("Balloons to mirror") != std::string::npos);
    l.click(3, 2);
    l.enter();
    l.type("0,0,0");
    l.type("1,1,0");
    CHECK(l.shown() == 3);
    // Esc ends Mirror, not the lab; Undo inside it goes back a point.
    l.type("Mirror");
    l.type("0,0,0");
    l.type("Undo");
    CHECK(l.run.prompt().text.find("Start of the mirror line") != std::string::npos);
    l.esc();
    CHECK(l.run.active() && l.run.prompt().text.find("irror") == std::string::npos && l.shown() == 3);
    l.type("Convert");
    int left = 0, swapped = 0;
    for (auto t : l.tubes())
        if (const auto i = dn::balloonCurrentInfo(l.doc, t); i && i->through.size() == 3) {
            left += i->through[1].DistanceTo(P(-3, 2)) < 1e-9;
            swapped += i->through[1].DistanceTo(P(2, 3)) < 1e-9 && i->through[2].DistanceTo(P(1, 6)) < 1e-9;
            CHECK(l.doc.find(t)->color == dn::balloonSwatches()[1]);
        }
    CHECK(left == 1);
    CHECK(swapped == 1);
}

// Mirror while a tube is being drawn: the tube is finished and mirrored.
TEST(balloon_lab_mirror_while_drawing)
{
    Lab l;
    l.click(2, 0);
    l.click(5, 1);
    l.type("Mirror=X");
    CHECK(l.shown() == 2);
    l.type("Convert");
    CHECK(l.tubes().size() == 2);
}

// ---- Symmetry (修正 2026-12-29, the user: 镜像着创建气球，镜像着编辑)

namespace {

// Every balloon the lab would convert, as a set of points mirrored across x = c: whether the set is its own mirror image.
struct Shown {
    std::vector<dn::BalloonInfo> all;
    explicit Shown(Lab& l)
    {
        l.type("Convert");
        for (auto t : l.doc.objects())
            if (const auto i = dn::balloonCurrentInfo(l.doc, t.id); i && !ON_Curve::Cast(t.geometry.get())) all.push_back(*i);
    }
    int count(const ON_3dPoint& p) const  // balloons with a point (or centre) there
    {
        int n = 0;
        for (const auto& i : all)
            n += i.sphere ? i.center.DistanceTo(p) < 1e-6
                          : std::any_of(i.through.begin(), i.through.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) < 1e-6; });
        return n;
    }
    bool symmetric(double c = 0, double tol = 1e-6) const
    {
        const ON_Xform x = dn::balloonSymmetryImages(1, P(c, 0))[0];
        return std::all_of(all.begin(), all.end(), [&](const dn::BalloonInfo& a) {
            return std::any_of(all.begin(), all.end(), [&](const dn::BalloonInfo& b) {
                if (a.sphere != b.sphere || a.closed != b.closed || std::abs(a.radius - b.radius) > 1e-9) return false;
                return a.sphere ? (x * a.center).DistanceTo(b.center) < tol
                                : !dn::balloonImageOrder(a.through, x, b.through, a.closed, tol).empty();
            });
        });
    }
};

}  // namespace

TEST(balloon_symmetry_names_and_images)
{
    CHECK(dn::balloonSymmetryName(0) == "None" && dn::balloonSymmetryName(1) == "X" && dn::balloonSymmetryName(5) == "XZ");
    CHECK(dn::balloonSymmetryOf("xy") == 3 && dn::balloonSymmetryOf("Off") == 0 && !dn::balloonSymmetryOf("w") && !dn::balloonSymmetryOf(""));
    CHECK(dn::balloonSymmetryImages(0, P(0, 0)).empty());
    CHECK(dn::balloonSymmetryImages(1, P(2, 0)).size() == 1 && dn::balloonSymmetryImages(3, P(0, 0)).size() == 3 &&
          dn::balloonSymmetryImages(7, P(0, 0)).size() == 7);
    CHECK((dn::balloonSymmetryImages(1, P(2, 0))[0] * P(5, 1, 3)).DistanceTo(P(-1, 1, 3)) < 1e-12);
    const auto x = dn::balloonSymmetryImages(1, P(0, 0))[0];
    const std::vector<ON_3dPoint> arch{P(-3, 0), P(-1, 2), P(1, 2), P(3, 0)};
    CHECK((dn::balloonImageOrder(arch, x, arch, false, 1e-6) == std::vector<int>{3, 2, 1, 0}));
    const std::vector<ON_3dPoint> loop{P(2, 0), P(1, 2), P(-1, 2), P(-2, 0)};
    CHECK((dn::balloonImageOrder(loop, x, loop, true, 1e-6) == std::vector<int>{3, 2, 1, 0}));
    CHECK(dn::balloonImageOrder(arch, x, {P(-3, 0), P(-1, 2), P(1, 2), P(4, 0)}, false, 1e-6).empty());
}

// A tube drawn on one side is there on the other, live while drawn; its points, moves, radius and colour go along.
TEST(balloon_lab_symmetry_draw_and_edit)
{
    Lab l;
    l.type("Symmetry=X");
    CHECK(l.said.find("Symmetry X (x = 0)") != std::string::npos);
    l.click(2, 0);
    l.click(5, 1);
    CHECK(l.run.preview(P(5, 1)).meshes.size() == 2);  // both, while drawing
    l.click(7, 4);
    l.enter();
    CHECK(l.shown() == 2);
    CHECK(l.said.find("with its mirror image") != std::string::npos);
    CHECK(l.mode() == "Edit");
    l.dragFromTo(7, 4, 8, 6);
    l.type("Radius=0.8");
    CHECK(l.said.find("Radius 0.8 on 2 balloons") != std::string::npos);
    l.type("Color=3");
    l.type("Move");
    l.dragFromTo(5, 1, 6, 3);  // the whole tube 1, 2 across: the other the mirrored way
    l.type("Undo");
    l.type("Undo");  // the colour, then the move: one step each for both sides
    l.type("Redo");
    l.type("Redo");
    Shown s(l);
    CHECK(s.all.size() == 2 && s.symmetric());
    CHECK(s.count(P(9, 8)) == 1 && s.count(P(-9, 8)) == 1 && s.count(P(3, 2)) == 1 && s.count(P(-3, 2)) == 1);
    for (const auto& i : s.all) CHECK(std::abs(i.radius - 0.8) < 1e-9);
}

// The other side is taken as well: dragging the image moves the one drawn, and moving across the plane does not tie them.
TEST(balloon_lab_symmetry_from_the_other_side)
{
    Lab l;
    l.type("Symmetry=X");
    l.click(3, 0);
    l.click(3, 5);
    l.enter();
    l.type("Select");
    l.click(-3, 2.5);
    l.type("Move");
    l.dragFromTo(-3, 2.5, 1, 2.5);  // over the plane and to the other side
    l.dragFromTo(1, 2.5, 4, 2.5);
    Shown s(l);
    CHECK(s.all.size() == 2 && s.symmetric());
    CHECK(s.count(P(4, 0)) == 1 && s.count(P(-4, 0)) == 1);
}

// Both selected: they go apart or together, each once.
TEST(balloon_lab_symmetry_both_selected)
{
    Lab l;
    l.type("Symmetry=X");
    l.click(3, 0);
    l.click(3, 5);
    l.enter();
    l.type("SelectAll");
    l.type("Move");
    l.dragFromTo(-3, 2.5, -5, 3.5);
    l.type("Duplicate");
    CHECK(l.shown() == 4);
    Shown s(l);
    CHECK(s.all.size() == 4 && s.symmetric());
    CHECK(s.count(P(5, 1)) == 1 && s.count(P(-5, 1)) == 1);
}

// In the middle: one balloon, not two; it stays in the middle, its two sides alike.
TEST(balloon_lab_symmetry_middle)
{
    Lab l;
    l.type("Symmetry=X");
    l.click(0.05, 0);  // 5 pixels off: on the plane
    l.click(-0.04, 6);
    l.enter();
    CHECK(l.shown() == 1);
    l.dragFromTo(0, 6, 2, 8);  // only along the plane
    l.type("Draw");
    for (auto p : {P(-4, 10), P(-2, 12), P(2, 12), P(4, 10)}) l.click(p.x, p.y);
    l.enter();
    CHECK(l.shown() == 2);  // an arch that is its own image
    l.dragFromTo(4, 10, 6, 9);
    l.type("Move");
    l.dragFromTo(2, 12, 4, 13);
    l.type("Sphere");
    CHECK(l.shown() == 3);
    Shown s(l);
    CHECK(s.all.size() == 3 && s.symmetric());
    CHECK(s.count(P(0, 8)) == 1 && s.count(P(0, 0)) == 1);
    CHECK(s.count(P(6, 10)) == 1 && s.count(P(-6, 10)) == 1 && s.count(P(2, 13)) == 1);
}

// Break, Join, Tween, arrays, Hide and Delete on both sides.
TEST(balloon_lab_symmetry_tools)
{
    Lab l;
    l.type("Symmetry=X");
    l.click(3, 0);
    l.click(13, 0);
    l.enter();
    l.type("Break");
    l.click(8, 0);
    CHECK(l.shown() == 4);
    l.type("Break");
    l.type("Join");  // the two pieces, still selected
    CHECK(l.shown() == 2);
    l.type("Rebuild=5");
    l.type("Draw");
    l.click(3, 6);
    l.click(13, 6);
    l.enter();
    l.type("Select");
    l.click(8, 0);
    l.click(8, 6, true);
    l.type("Tween=2");
    CHECK(l.shown() == 8);
    l.type("Hide");
    CHECK(l.shown() == 4);
    l.type("ShowAll");
    l.click(8, 6);
    l.type("Delete");
    CHECK(l.shown() == 6);
    // An arch cut on one side is cut on both: three pieces; in the middle: two.
    l.type("Draw");
    for (auto p : {P(-9, 20), P(-4, 24), P(4, 24), P(9, 20)}) l.click(p.x, p.y);
    l.enter();
    l.type("Break");
    l.click(9, 20);  // too near an end is cut a little in
    CHECK(l.shown() == 9);
    l.type("Undo");
    l.type("Break");
    l.type("Break");
    const auto mid = l.shown();
    l.at(0, 0);
    // Above the middle of the arch, wherever its top is.
    for (double y = 23; y < 27 && l.shown() == mid; y += 0.2) l.click(0.3, y);
    CHECK(l.shown() == mid + 1);
    Shown s(l);
    CHECK(s.symmetric(0, 0.01));
}

// Two planes: four at once. The plane elsewhere: SymmetryAt, and through the selected.
TEST(balloon_lab_symmetry_planes)
{
    Lab l;
    l.type("Symmetry=XY");
    l.click(3, 2);
    l.click(6, 5);
    l.enter();
    CHECK(l.shown() == 4);
    l.dragFromTo(6, 5, 7, 7);
    l.type("Undo");
    l.type("Redo");
    l.type("SelectNone");
    l.type("SymmetryAt");
    CHECK(l.said.find("Select a balloon first") != std::string::npos);
    l.type("Symmetry=Off");
    l.type("Draw");
    l.click(20, 0);
    l.click(20, 6);
    l.enter();
    CHECK(l.shown() == 5);
    l.type("Symmetry=X");
    l.type("SymmetryAt");
    CHECK(l.said.find("(x = 20)") != std::string::npos);
    CHECK(l.said.find("4 balloons have no mirror image here") != std::string::npos);
    l.type("Draw");
    l.click(23, 0);
    l.click(24, 6);
    l.enter();
    CHECK(l.shown() == 7);
    Shown s(l);
    for (double sx : {-1., 1.})
        for (double sy : {-1., 1.}) CHECK(s.count(P(7 * sx, 7 * sy)) == 1);
    CHECK(s.count(P(17, 0)) == 1 && s.count(P(16, 6)) == 1 && s.count(P(20, 6)) == 1);
}

// Converted balloons: the one on the other side comes in with the one clicked, and both objects are changed in place.
TEST(balloon_lab_symmetry_converted)
{
    Lab l;
    l.type("Symmetry=X");
    l.click(3, 0);
    l.click(5, 4);
    l.enter();
    l.type("Convert");
    const auto was = l.tubes();
    CHECK(was.size() == 2);
    l.doc.clearSelection();
    l.run.start("BalloonLab");
    l.type("Select");
    l.click(3, 0);
    l.type("Edit");
    l.dragFromTo(5, 4, 7, 5);
    l.type("Convert");
    CHECK(l.tubes() == was);
    int right = 0, left = 0;
    for (auto t : l.tubes())
        if (const auto i = dn::balloonCurrentInfo(l.doc, t))
            for (const auto& p : i->through) right += p.DistanceTo(P(7, 5)) < 1e-6, left += p.DistanceTo(P(-7, 5)) < 1e-6;
    CHECK(right == 1 && left == 1);
    // BalloonTube too.
    l.doc.clearSelection();
    l.run.start("BalloonTube");
    for (const char* t : {"3,9,0", "6,9,0"}) l.type(t);
    CHECK(l.run.preview(P(8, 9)).curves.size() == 2);
    l.enter();
    CHECK(l.tubes().size() == 4);
    CHECK(l.said.find("2 balloon tubes made (symmetry X") != std::string::npos);
    CHECK(l.doc.undo() && l.tubes().size() == 2);
}

// Off again: each side alone; Mirror does not double what is there.
TEST(balloon_lab_symmetry_off)
{
    Lab l;
    l.type("Symmetry");  // None, X, Y, Z in turn
    l.click(3, 0);
    l.click(6, 0);
    l.enter();
    l.type("Mirror=X");
    CHECK(l.shown() == 2);
    CHECK(l.said.find("1 balloon has its mirror image there already") != std::string::npos);
    l.type("Symmetry");
    CHECK(dn::balloonSettings().symmetry == 2);
    l.type("Symmetry=X");
    l.type("Symmetry=Off");
    l.type("Symmetry=On");  // as it was last
    CHECK(dn::balloonSettings().symmetry == 1);
    l.type("Symmetry=Off");
    CHECK(l.said.find("Symmetry off.") != std::string::npos);
    l.type("Edit");
    l.dragFromTo(6, 0, 6, 3);
    Shown s(l);
    CHECK(s.count(P(6, 3)) == 1 && s.count(P(-6, 3)) == 0 && s.count(P(-6, 0)) == 1);
}

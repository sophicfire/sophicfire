// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card ALIGN (the user, 2026-12-07): a second window on a wall could not be lined up with the first. SketchWindow and
// SketchDoor now snap a new opening's sides, centre line, sill and head to the openings already on the wall (within a
// few pixels), draw the lines they lined up with, show the distances to the neighbours, follow the mouse before the
// click, and take the nearest opening's heights or centre line exactly with AlignTo.
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SketchModel.h"
#include "core/arch/OpeningAlign.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementModel.h"
#include "testing.h"

namespace {

namespace pl = dn::place;
namespace pd = dn::place::detail;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;

dn::ObjectId last(const dn::Document& doc) { return doc.objects().empty() ? 0 : doc.objects().back().id; }

// A Sketch wall along x from 0, its front at y = 0 looking along -y (SketchWall Align=Left), in millimetres.
dn::ObjectId sketchWall(dn::Document& doc, dn::CommandRunner& run, double len, double thick, double height)
{
    dn::SketchModel s(tol);
    s.addEdge(P(0, 0), P(len, 0));
    const auto ids = dn::storeSketch(doc, 0, s);
    run.start("SketchWall", "Align=Left Thickness=" + std::to_string(thick) + " Height=" + std::to_string(height));
    run.input(dn::Input::pickedCurve(ids[0], P(len / 2, 0)));
    run.input(dn::Input::enter());
    return last(doc);
}
int frontFace(const dn::Document& doc, dn::ObjectId wall)
{
    const auto m = dn::sketchModelOf(doc, wall);
    int k = 0;
    for (int f = 0; f < int(m->faces().size()); ++f) {
        if (!m->faces()[size_t(f)].alive) continue;
        if (m->faces()[size_t(f)].normal.y < -0.99 && m->faceCenter(f).y < -249) return k;
        ++k;
    }
    return -1;
}
// The placed component just made (the frame, or the outline when Frame=No).
pd::Instance placedLast(const dn::Document& doc)
{
    for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
        if (auto i = it->geometry ? pd::instanceOf(*it->geometry) : std::nullopt) return *i;
    return {};
}
double centreX(const pd::Instance& i) { return (i.frame.origin + ((i.u0 + i.u1) / 2) * i.frame.xaxis).x; }
bool near(double a, double b, double e = 0.5) { return std::abs(a - b) <= e; }

// The front face is found again each time (a cut renumbers faces); clicks are on it (y -250).
std::string place(dn::Document& doc, dn::CommandRunner& run, dn::ObjectId wall, int, const char* cmd, const std::string& args, ON_3dPoint click)
{
    const int face = frontFace(doc, wall);
    click.y = -250;
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start(cmd, args);
    run.input(dn::Input::pickedFace(wall, face, click));
    run.input(dn::Input::enter());
    run.onMessage({});
    return said;
}

}  // namespace

TEST(opening_align_snap_boxes)
{
    // Two windows on one wall plane (x across, z up, facing -y), 1200 x 1500; the other at sill 900, centre x 2600.
    pl::OpeningBox a;
    a.frame = ON_Plane(P(2600, 0, 900), ON_3dVector::XAxis, ON_3dVector::ZAxis);
    a.u0 = -600, a.u1 = 600, a.h = 1500;
    pl::OpeningBox me = a;
    me.frame.origin = P(6000, 0, 950);
    me.frame.UpdateEquation();
    // Within 80: the sill comes down to 900; across nothing lines up.
    auto s = pl::snapOpening(me, 0, 0, true, {a}, 80);
    CHECK(near(s.dx, 0) && near(s.dy, -50) && s.guides.size() == 1 && s.said.size() == 1);
    // A door does not rise: no change up.
    s = pl::snapOpening(me, 0, 0, false, {a}, 80);
    CHECK(near(s.dy, 0) && s.guides.empty());
    // Right above: the centre lines meet (30 off).
    me.frame.origin = P(2630, 0, 3600);
    me.frame.UpdateEquation();
    s = pl::snapOpening(me, 0, 0, true, {a}, 80);
    CHECK(near(s.dx, -30) && near(s.dy, 0) && s.guides.size() == 1);
    // Its left side 40 from the other's right side: they meet.
    me.frame.origin = P(2600 + 1200 + 40, 0, 3600);
    me.frame.UpdateEquation();
    s = pl::snapOpening(me, 0, 0, true, {a}, 80);
    CHECK(near(s.dx, -40));
    // At the same heights: centre on centre would put one on the other, so it is not offered...
    me.frame.origin = P(2630, 0, 900);
    me.frame.UpdateEquation();
    s = pl::snapOpening(me, 0, 0, true, {a}, 80);
    CHECK(near(s.dx, 0));
    // ...but side to side, next to each other, still is.
    me.frame.origin = P(2600 + 1200 + 40, 0, 900);
    me.frame.UpdateEquation();
    s = pl::snapOpening(me, 0, 0, true, {a}, 80);
    CHECK(near(s.dx, -40));
    // Another wall plane (100 behind): across, nothing; heights still.
    pl::OpeningBox back = a;
    back.frame.origin = P(6000, 100, 900);
    back.frame.UpdateEquation();
    me.frame.origin = P(6030, 0, 950);
    me.frame.UpdateEquation();
    s = pl::snapOpening(me, 0, 0, true, {back}, 80);
    CHECK(near(s.dx, 0) && near(s.dy, -50));
    // No tolerance (typed input): nothing moves.
    s = pl::snapOpening(me, 0, 0, true, {a}, 0);
    CHECK(s.dx == 0 && s.dy == 0 && s.guides.empty());
    CHECK(pl::alignWhatOf("center") == pl::AlignWhat::Centre && !pl::alignWhatOf("up"));
}

TEST(opening_align_sketch_window)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run{doc};
    const auto wall = sketchWall(doc, run, 10000, 250, 6000);
    const int f = frontFace(doc, wall);
    CHECK(f >= 0);
    // The first window exactly: left side 2000 from the wall's end, sill 900.
    place(doc, run, wall, f, "SketchWindow", "Width=1200 Height=1500 Sill=900 Left=2000 Frame=No Attach=Yes", P(3000, 0, 1000));
    const pd::Instance a = placedLast(doc);
    CHECK(a.landed && near(centreX(a), 2600) && near(a.frame.origin.z, 900));
    // Ten millimetres a pixel (as the window gives it): 80 mm to snap.
    run.setCursorRay(ON_Line(P(0, -10000, 0), P(0, 0, 0)), [](const ON_3dPoint&) { return 10.0; });
    // Clicked 50 above the first one's sill, far along: its sill comes down to 900, and it says so.
    std::string said = place(doc, run, wall, f, "SketchWindow", "Width=1200 Height=1500 Frame=No Attach=Yes", P(6000, 0, 950));
    const pd::Instance b = placedLast(doc);
    CHECK(near(b.frame.origin.z, 900) && near(centreX(b), 6000));
    CHECK(said.find("Lined up") != std::string::npos && said.find("sill") != std::string::npos);
    // Above the first, 30 off its centre: centred over it.
    place(doc, run, wall, f, "SketchWindow", "Width=1200 Height=1500 Frame=No Attach=Yes", P(2630, 0, 3600));
    const pd::Instance c = placedLast(doc);
    CHECK(near(centreX(c), 2600) && near(c.frame.origin.z, 3600));
    // Left given: it is not moved across, whatever is near.
    place(doc, run, wall, f, "SketchWindow", "Width=1200 Height=1500 Left=5420 Frame=No Attach=Yes", P(6020, 0, 3620));
    const pd::Instance d = placedLast(doc);
    CHECK(near(centreX(d), 5420 + 600) && near(d.frame.origin.z, 3600));
    // Typed (no pixel size): clicked where it is, nothing snapped; AlignTo=Heights takes the nearest one's sill and head.
    run.setCursorRay(std::nullopt, {});
    said = place(doc, run, wall, f, "SketchWindow", "Width=800 Height=1000 AlignTo=Heights Frame=No Attach=Yes", P(8500, 0, 200));
    const pd::Instance e = placedLast(doc);
    CHECK(near(e.frame.origin.z, 900) && near(e.h, 1500) && near(centreX(e), 8500));
    CHECK(said.find("level with") != std::string::npos);
    // AlignTo=Centre: a low door (under the sills) centred under the nearest opening on this wall, the second window.
    place(doc, run, wall, f, "SketchDoor", "Width=900 Height=800 AlignTo=Centre Frame=No Attach=Yes", P(6400, 0, 300));
    const pd::Instance g = placedLast(doc);
    CHECK(g.landed && near(centreX(g), 6000) && near(g.frame.origin.z, 0));
}

TEST(opening_align_hover_preview)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run{doc};
    const auto wall = sketchWall(doc, run, 10000, 250, 3000);
    const int f = frontFace(doc, wall);
    place(doc, run, wall, f, "SketchWindow", "Width=1200 Height=1500 Sill=900 Left=2000 Frame=No Attach=Yes", P(3000, 0, 1000));
    run.setCursorRay(ON_Line(P(0, -10000, 0), P(0, 0, 0)), [](const ON_3dPoint&) { return 10.0; });
    run.start("SketchWindow", "Width=1200 Height=1500 Frame=No");
    // The prompt asks for the face under the cursor and the mouse ray (the outline follows the mouse).
    CHECK(run.prompt().faceUnderCursor && run.prompt().wantsRay);
    run.setFaceUnderCursor(std::make_pair(std::uint64_t(wall), frontFace(doc, wall)));
    const dn::Preview pv = run.preview(P(6000, -250, 940));
    // The outline where a click would put it (its sill at 900, lined up), the sill line, the gap to the first window.
    CHECK(pv.shapes.size() == 1 && pv.guides.size() == 1 && !pv.labels.empty());
    double lowZ = 1e300;
    if (!pv.shapes.empty())
        for (const auto& q : pv.shapes[0]) lowZ = std::min(lowZ, q.z);
    CHECK(near(lowZ, 900));
    bool gap = false;
    for (const auto& [at, text] : pv.labels) gap = gap || text.find("2200") != std::string::npos;  // its left side 5400, the first's right 3200
    CHECK(gap);
    run.input(dn::Input::escape());
}

#include "core/Gumball.h"

// Dragged with the gumball, a placed window stays in its wall and is read back where it went.
TEST(opening_align_drag_reads_back)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run{doc};
    const auto wall = sketchWall(doc, run, 10000, 250, 3000);
    place(doc, run, wall, 0, "SketchWindow", "Width=1200 Height=1500 Sill=900 Left=2000 Frame=Yes Attach=Yes", P(3000, 0, 1000));
    dn::ObjectId comp = 0;
    for (const auto& o : doc.objects())
        if (o.geometry && pd::instanceOf(*o.geometry)) comp = o.id;
    CHECK(comp != 0);
    doc.setSelection({comp});
    ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dVector(1000, 0, 200));
    CHECK(dn::applyGumball(doc, xf, false) > 0);
    const pd::Instance i = pd::instanceOf(*doc.find(comp)->geometry).value_or(pd::Instance());
    CHECK(near(centreX(i), 3600) && near(i.frame.origin.z, 1100));
}

// MoveComponent AlignTo=<id>: the other's sill and head, its centre line, or both.
TEST(opening_align_move_component)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run{doc};
    const auto wall = sketchWall(doc, run, 10000, 250, 4000);
    auto placedId = [&] {
        dn::ObjectId id = 0;
        for (const auto& o : doc.objects())
            if (o.geometry && pd::instanceOf(*o.geometry)) id = o.id;
        return id;
    };
    place(doc, run, wall, 0, "SketchWindow", "Width=1200 Height=1500 Sill=900 Left=2000 Frame=No Attach=Yes", P(3000, 0, 1000));
    const dn::ObjectId a = placedId();
    place(doc, run, wall, 0, "SketchWindow", "Width=800 Height=1000 Sill=300 Left=6000 Frame=No Attach=Yes", P(6000, 0, 1000));
    const dn::ObjectId b = placedId();
    place(doc, run, wall, 0, "SketchWindow", "Width=600 Height=600 Sill=2900 Left=1000 Frame=No Attach=Yes", P(1000, 0, 3000));
    const dn::ObjectId c = placedId();
    CHECK(a && b && c && a != b && b != c);
    auto move = [&](dn::ObjectId id, const std::string& args) {
        std::string said;
        run.onMessage([&](const std::string& s) { said += s + "\n"; });
        doc.setSelection({id});
        run.start("MoveComponent", "");
        std::string w;
        for (char ch : args + " ") {  // one option a line, as typed
            if (ch != ' ') {
                w += ch;
            } else if (!w.empty()) {
                run.input(dn::Input::typed(w));
                w.clear();
            }
        }
        if (run.active()) run.input(dn::Input::enter());
        run.onMessage({});
        return said;
    };
    std::string said = move(b, "AlignTo=" + std::to_string(a) + " Align=Heights");
    pd::Instance ib = pd::instanceOf(*doc.find(b)->geometry).value_or(pd::Instance());
    CHECK(near(ib.frame.origin.z, 900) && near(ib.h, 1500) && near(centreX(ib), 6400));
    said = move(c, "AlignTo=" + std::to_string(a) + " Align=Centre");
    pd::Instance ic = pd::instanceOf(*doc.find(c)->geometry).value_or(pd::Instance());
    CHECK(near(centreX(ic), 2600) && near(ic.frame.origin.z, 2900));
    // Itself: refused, said.
    said = move(a, "AlignTo=" + std::to_string(a));
    CHECK(said.find("itself") != std::string::npos);
}

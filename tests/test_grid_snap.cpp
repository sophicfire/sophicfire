// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Grid and grid snap (docs/commands/grid_snap.md, section 5): the rows that need no window. The commands against a
// pretend window with four viewports; the grid arithmetic; the grid kept in the 3dm where openNURBS (and Rhino) read it;
// FilletEdge's arrow in Grid Snap's steps. The window's side (F8 / F9, the status bar, the arrow keys, Viewport
// Properties) is checked in the app.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/GridSnap.h"
#include "core/commands/FilletEdgeCommand.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool same(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-9; }

// A runner with a pretend window: four viewports' grids (the second active), the switches.
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::GridSettings grids[4];
    int active = 1;
    dn::GridSnapState switches;
    std::string said;
    std::vector<std::string> ops;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setGridSnapHooks(
            [this] {
                dn::GridSnapState s = switches;
                s.grid = grids[active];
                return std::optional<dn::GridSnapState>(s);
            },
            [this](const dn::GridSnapState& s, bool all) {
                switches = s;
                if (all)
                    for (auto& g : grids) g = s.grid;
                else grids[active] = s.grid;
            });
        run.setViewActions([this](const std::string& op, double) {
            ops.push_back(op);
            return true;
        });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};

}  // namespace

// Row 1: GridOptions Spacing=5 MajorEvery=4: the active viewport every 5, a thick line every 20; the others as they were.
TEST(gridsnap_1_grid_options_current_viewport)
{
    Session s;
    s.run.start("GridOptions", "Spacing=5 MajorEvery=4");
    CHECK(!s.run.active());
    CHECK(s.grids[1].spacing == 5 && s.grids[1].majorEvery == 4);
    // The snap step followed the spacing (they were the same); the extents stay 100 out from the middle.
    CHECK(s.grids[1].snapSpacing == 5 && s.grids[1].extents == 100);
    for (int i : {0, 2, 3}) CHECK(s.grids[i] == dn::GridSettings{});
    // The lines drawn: every 5, thick at 20, 40 ...
    const auto lines = dn::gridLineOffsets(s.grids[1]);
    CHECK(lines.size() == 40);
    int thick = 0;
    for (const auto& [d, major] : lines) {
        CHECK(std::abs(std::fmod(std::abs(d), 5.0)) < 1e-9);
        CHECK(major == (std::abs(std::fmod(std::abs(d), 20.0)) < 1e-9));
        thick += major;
    }
    CHECK(thick == 10);
    // The default grid: every 1, thick every 10, 100 each way.
    const auto plain = dn::gridLineOffsets(dn::GridSettings{});
    CHECK(plain.size() == 200 && plain.front().first == -100 && plain.back().first == 100 && plain.back().second);

    // Typed one at a time, and the switches.
    s.type({"GridOptions", "ShowGrid=No", "Extents", "50", "SnapSpacing=0.5", ""});
    CHECK(!s.run.active());
    CHECK(!s.grids[1].showGrid && s.grids[1].extents == 50 && s.grids[1].snapSpacing == 0.5 && s.grids[1].spacing == 5);
    // Wrong values are refused.
    s.type({"GridOptions", "Spacing=-1"});
    CHECK(s.run.active() && s.said.find("more than 0") != std::string::npos);
    s.type({"MajorEvery=2.5"});
    CHECK(s.said.find("whole number") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(s.grids[1].spacing == 5 && s.grids[1].majorEvery == 4);
    // Grid's buttons: Off, On.
    s.run.start("Grid", "On");
    CHECK(s.grids[1].showGrid);
    s.run.start("Grid", "Off");
    CHECK(!s.grids[1].showGrid);
}

// Row 2: Apply=All: all four viewports change.
TEST(gridsnap_2_apply_all)
{
    Session s;
    s.type({"GridOptions", "Apply=All", "Spacing=2", ""});
    for (const auto& g : s.grids) CHECK(g.spacing == 2 && g.snapSpacing == 2);
    // Apply=All gives the others the active one's grid at once, as it is.
    Session t;
    t.grids[1].majorEvery = 5;
    t.type({"GridOptions", "Apply=All", ""});
    for (const auto& g : t.grids) CHECK(g.majorEvery == 5);
}

// Row 3: saved and opened again, the grids are there; in the file they sit on each view's construction plane, the
// standard openNURBS fields (what Rhino reads).
TEST(gridsnap_3_saved_in_3dm)
{
    namespace fs = std::filesystem;
    const fs::path path = fs::temp_directory_path() / "dnurbs_grid_snap_test.3dm";
    dn::Document doc;
    doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    dn::GridSettings g;
    g.spacing = 5, g.majorEvery = 4, g.extents = 200, g.snapSpacing = 2.5, g.showAxes = false;
    std::vector<ON_3dmView> views;
    for (int i = 0; i < 4; ++i) {
        ON_3dmView v;
        v.m_vp = i == 1 ? ON_Viewport::DefaultPerspectiveViewZUp : ON_Viewport::DefaultTopViewYUp;
        dn::gridToView(i == 2 ? g : dn::GridSettings{}, v);
        static const wchar_t* const kNames[4] = {L"Top", L"Perspective", L"Front", L"Right"};
        v.m_name = kNames[i];  // as the window names them (namedView)
        views.push_back(v);
    }
    doc.setViewportViews(views);
    std::string error;
    CHECK(dn::write3dm(doc, path.string(), &error));

    // Read back with openNURBS alone.
    ONX_Model model;
    CHECK(model.Read(path.string().c_str()));
    int found = 0;
    for (int k = 0; k < model.m_settings.m_views.Count(); ++k) {
        const ON_3dmView& v = model.m_settings.m_views[k];
        if (!v.m_name.EqualOrdinal(L"Front", true)) continue;
        ++found;
        CHECK(v.m_cplane.m_grid_spacing == 5 && v.m_cplane.m_snap_spacing == 2.5);
        CHECK(v.m_cplane.m_grid_line_count == 40 && v.m_cplane.m_grid_thick_frequency == 4);
        CHECK(v.m_bShowConstructionGrid && !v.m_bShowConstructionAxes);
    }
    CHECK(found == 1);

    // And by DNURBS: each viewport its own.
    dn::Document again;
    CHECK(dn::read3dm(again, path.string(), &error));
    CHECK(again.viewportViews().size() == 4);
    if (again.viewportViews().size() == 4) {
        CHECK(dn::gridFromView(again.viewportViews()[2]) == g);
        CHECK(dn::gridFromView(again.viewportViews()[0]) == dn::GridSettings{});
    }
    fs::remove(path);

    // Only standard grids: no views need writing for them (a file stays as it was before this card).
    dn::Document plain;
    plain.add(ON_LineCurve(P(0, 0), P(10, 0)));
    std::vector<ON_3dmView> standard(4);
    for (auto& v : standard) dn::gridToView(dn::GridSettings{}, v);
    plain.setViewportViews(standard);
    CHECK(dn::write3dm(plain, path.string(), &error));
    ONX_Model m2;
    CHECK(m2.Read(path.string().c_str()));
    CHECK(m2.m_settings.m_views.Count() == 0);
    fs::remove(path);
}

// Row 4: Grid Snap on, SnapSpacing=2: a point near (3.1, 4.9) goes to (4, 4); on a turned construction plane too.
TEST(gridsnap_4_point_to_grid)
{
    CHECK(same(dn::gridPoint(P(3.1, 4.9), ON_xy_plane, 2), P(4, 4)));
    CHECK(same(dn::gridPoint(P(3.1, 4.9, 7), ON_xy_plane, 2), P(4, 4, 7)));  // the height off the plane kept
    CHECK(same(dn::gridPoint(P(-0.9, 0.9), ON_xy_plane, 1), P(-1, 1)));
    CHECK(same(dn::gridPoint(P(3.1, 4.9), ON_xy_plane, 0), P(3.1, 4.9)));  // no step: as it was
    ON_Plane turned(P(1, 1), ON_3dVector(1, 1, 0), ON_3dVector(-1, 1, 0));
    const ON_3dPoint q = dn::gridPoint(turned.PointAt(2.2, -3.7), turned, 1);
    CHECK(same(q, turned.PointAt(2, -4)));
    // SnapSize sets the step (the active viewport's); on a page its own.
    Session s;
    s.type({"SnapSize", "2"});
    CHECK(s.grids[1].snapSpacing == 2 && s.grids[1].spacing == 1);
    s.switches.page = true;
    s.type({"SnapSize", "5"});
    CHECK(s.switches.pageSnap == 5 && s.grids[1].snapSpacing == 2);
    s.type({"SnapSize", "0"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    // Grid Snap with Ortho: along the direction, in steps; a square's sides in steps.
    CHECK(same(dn::steppedAlong(P(1, 1), P(1, 5.4), 2), P(1, 5)));
    CHECK(same(dn::steppedAlong(P(0, 0), P(3, 4), 2), P(3.6, 4.8)));
    CHECK(same(dn::steppedFrom(P(1, 1), P(3.9, 3.9), ON_xy_plane, 2), P(3, 3)));
}

// Row 6: OrthoAngle=30: only 0, 30, 60 ... degrees from the last point.
TEST(gridsnap_6_ortho_angle)
{
    Session s;
    s.type({"OrthoAngle", "30"});
    CHECK(s.switches.orthoAngle == 30);
    s.type({"OrthoAngle", "200"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    const ON_3dPoint base = P(2, 3);
    for (double deg = 0; deg < 360; deg += 7) {
        const double r = deg * ON_PI / 180;
        const ON_3dPoint p = base + 10 * ON_3dVector(std::cos(r), std::sin(r), 0);
        const ON_3dPoint q = dn::orthoAnglePoint(base, p, ON_xy_plane, 30);
        double a = std::atan2(q.y - base.y, q.x - base.x) * 180 / ON_PI;
        if (a < 0) a += 360;
        CHECK(std::abs(std::remainder(a, 30.0)) < 1e-6);
        // The nearest step, as far along it as the cursor is.
        CHECK(std::abs(std::remainder(a - deg, 360.0)) <= 15 + 1e-6);
        CHECK(std::abs(q.DistanceTo(base) - 10 * std::cos((a - deg) * ON_PI / 180)) < 1e-9);
    }
    // 90: the plain Ortho.
    CHECK(same(dn::orthoAnglePoint(base, P(7, 4), ON_xy_plane, 90), P(7, 3)));
    CHECK(same(dn::orthoAnglePoint(base, P(3, 9), ON_xy_plane, 90), P(2, 9)));
}

// Row 7 (the commands; the keys and the status bar in the app): Snap and Ortho turn over, or On / Off.
TEST(gridsnap_7_switches)
{
    Session s;
    s.run.start("Snap");
    CHECK(s.switches.gridSnap && s.said.find("Grid Snap on.") != std::string::npos);
    s.run.start("Snap");
    CHECK(!s.switches.gridSnap);
    s.run.start("Ortho", "On");
    CHECK(s.switches.ortho);
    s.run.start("Ortho", "Off");
    CHECK(!s.switches.ortho);
    s.run.start("Ortho");
    CHECK(s.switches.ortho);
    // The step a dragged size keeps to.
    s.switches.gridSnap = false;
    dn::CommandContext ctx{s.doc};
    ctx.gridSnapState = [&] {
        dn::GridSnapState st = s.switches;
        st.grid.snapSpacing = 2;
        return std::optional<dn::GridSnapState>(st);
    };
    CHECK(ctx.gridSnapStep() == 0);
    s.switches.gridSnap = true;
    CHECK(ctx.gridSnapStep() == 2);
    s.switches.page = true;
    s.switches.pageSnap = 10;
    CHECK(ctx.gridSnapStep() == 10);
}

// Row 8: SetRotateIncrement=45 (the arrow keys in the app).
TEST(gridsnap_8_rotate_increment)
{
    Session s;
    s.type({"Setrotateincrement", "45"});
    CHECK(s.switches.rotateIncrement == 45 && !s.run.active());
    s.type({"SetRotateIncrement", "0"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(s.switches.rotateIncrement == 45);
}

// Row 9 (the window in the app): ViewportProperties asks the window for it; its toolbar buttons for theirs.
TEST(gridsnap_9_viewport_properties)
{
    Session s;
    s.run.start("ViewportProperties");
    s.run.start("ViewportProperties", "Toggle Projection");
    s.run.start("ViewportProperties", "Lens, Length");
    CHECK(s.ops.size() == 3 && s.ops[0] == "viewportproperties" && s.ops[1] == "viewportproperties:toggleprojection" &&
          s.ops[2] == "viewportproperties:lens");
}

// Gumball drags in Grid Snap's steps (decision 7).
TEST(gridsnap_gumball_steps)
{
    dn::GumballShape g;
    g.frame = ON_xy_plane;
    g.size = 1;
    dn::GumballDrag d;
    d.ok = true;
    d.value = 3.3;
    d.move = ON_3dVector(3.3, 0, 0);
    const auto x = dn::steppedGumballDrag(g, dn::GumballPart::MoveX, ON_xy_plane, d, 2);
    CHECK(x.value == 4 && std::abs(x.move.x - 4) < 1e-12);
    dn::GumballDrag c;
    c.ok = true;
    c.move = ON_3dVector(1.2, -2.9, 0);
    const auto m = dn::steppedGumballDrag(g, dn::GumballPart::Center, ON_xy_plane, c, 1);
    CHECK(std::abs(m.move.x - 1) < 1e-12 && std::abs(m.move.y + 3) < 1e-12);
    // A rotation is left to the rotation snap.
    dn::GumballDrag r;
    r.ok = true;
    r.value = 33;
    CHECK(dn::steppedGumballDrag(g, dn::GumballPart::RotateZ, ON_xy_plane, r, 2).value == 33);
}

// Row 10: Grid Snap on: FilletEdge's dragged arrow keeps the radius to SnapSpacing's steps.
TEST(gridsnap_10_fillet_arrow_steps)
{
    Session s;
    dn::FilletEdgeCommand::setBackground(false);
    s.switches.gridSnap = true;
    s.grids[1].snapSpacing = 2;
    s.type({"Box", "0,0", "10,10", "10"});
    const dn::ObjectId id = s.doc.objects().back().id;
    const ON_Brep* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
    int edge = -1;
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(P(10, 10, 5)) < 1e-6) edge = i;
    CHECK(edge >= 0);
    s.type({"FilletEdge", "Radius", "1"});
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint::UnsetPoint));
    const auto h = s.run.prompt().dragHandle;
    const auto pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(h.has_value() && pv.handle.has_value());
    if (!h || !pv.handle) return;
    const ON_3dPoint base = pv.handle->base;
    ON_3dVector dir = h->dir;
    dir.Unitize();
    ON_3dVector across = ON_CrossProduct(dir, ON_3dVector::ZAxis);
    if (!across.Unitize()) across = ON_3dVector::XAxis;
    auto send = [&](int part, double t) {
        const ON_3dPoint q = base + t * dir;
        s.run.setCursorRay(ON_Line(q - 50 * across, q + 50 * across), {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        s.run.input(in);
    };
    auto radius = [&] { return std::atof(s.run.prompt().options[0].value.c_str()); };
    send(0, h->tip.DistanceTo(base));
    send(1, 3.04);
    CHECK(std::abs(radius() - 4) < 1e-9);  // 3.04 to the nearest 2
    send(1, 5.5);
    CHECK(std::abs(radius() - 6) < 1e-9);
    send(2, 5.5);
    // Enter makes it: radius 6.
    s.type({""});
    CHECK(!s.run.active());
    // The rounded edge's sides moved 6 back from the corner: the box's x = 10 face now ends at y = 4.
    const ON_Brep* made = ON_Brep::Cast(s.doc.find(id) ? s.doc.find(id)->geometry.get() : s.doc.objects().back().geometry.get());
    bool at4 = false;
    for (int i = 0; made && i < made->m_V.Count(); ++i)
        at4 = at4 || (std::abs(made->m_V[i].point.x - 10) < 1e-6 && std::abs(made->m_V[i].point.y - 4) < 1e-6);
    CHECK(at4);
}

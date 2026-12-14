// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selecting by user text, by a region of control points, and the other selections (docs/commands/select_keys_more.md,
// section 5).
#include <filesystem>
#include <memory>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SelectKeys.h"
#include "testing.h"

namespace fs = std::filesystem;

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
using V = std::vector<dn::ObjectId>;

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    V sel(const char* cmd, std::initializer_list<std::string> typed = {}, const std::string& args = {})
    {
        doc.clearSelection();
        said.clear();
        run.start(cmd, args);
        for (const std::string& t : typed) run.input(dn::Input::typed(t));
        return doc.selected();
    }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    int index(dn::ObjectId id, const ON_3dPoint& at) const
    {
        const auto pts = dn::controlPoints(*doc.find(id)->geometry);
        for (size_t i = 0; i < pts.size(); ++i)
            if (pts[i].DistanceTo(at) < 1e-9) return int(i);
        return -1;
    }
    size_t selectedPoints(dn::ObjectId id) const
    {
        const auto s = doc.selectedPoints();
        const auto it = s.find(id);
        return it == s.end() ? 0 : it->second.size();
    }
    // A click on control point `i` of `id`, as the window gives it (Prompt::pickControlPoint).
    void clickPoint(dn::ObjectId id, int i)
    {
        dn::Input in = dn::Input::picked(dn::controlPoints(*doc.find(id)->geometry)[size_t(i)]);
        in.object = id;
        in.part = i;
        run.input(in);
    }
};

// Control points at (i, j, 0): u is x, v is y.
dn::ObjectId grid(Session& s, int nu, int nv)
{
    auto* n = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    n->MakeClampedUniformKnotVector(0, 1.0);
    n->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) n->SetCV(i, j, P(i, j));
    ON_Brep b;
    ON_Surface* made = n;
    b.Create(made);
    const auto id = s.doc.add(b);
    s.doc.setPointsOn(id, true);
    return id;
}

// Three lines; the first two with the key 楼层 (3F and 4F), on the attributes and on the geometry.
struct Keyed : Session {
    dn::ObjectId a = 0, b = 0, c = 0;
    Keyed()
    {
        a = doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
        doc.setObjectUserStrings(a, {{"楼层", "3F"}, {"材料", "混凝土"}});
        ON_LineCurve withText(P(0, 2), P(1, 2));
        withText.SetUserString(L"楼层", L"4F");  // a geometry user string
        b = doc.add(withText);
        c = doc.add(ON_LineCurve(P(0, 4), P(1, 4)));
        doc.setObjectUserStrings(c, {{"Material", "Steel"}});
    }
};

}  // namespace

TEST(select_keys_1_sel_key)
{
    Keyed s;
    CHECK(s.sel("SelKey", {"楼层"}) == (V{s.a, s.b}));
    CHECK(!s.run.active());
    CHECK(s.sel("SelKey", {"MATERIAL"}) == V{s.c});  // case aside
    CHECK(s.sel("SelKey", {"材*"}) == V{s.a});        // * matches any letters
    CHECK(s.sel("SelKey", {}, "楼?") == (V{s.a, s.b}));
    // No match: said so, the selection unchanged.
    s.doc.setSelection({s.c});
    s.said.clear();
    s.run.start("SelKey", "Nope");
    CHECK(s.doc.selected() == V{s.c} && s.saidText("No objects"));
    // Not an undo step.
    const auto steps = s.doc.undoCount();
    s.sel("SelKey", {"楼层"});
    CHECK(s.doc.undoCount() == steps);
}

TEST(select_keys_2_3_key_value_and_value)
{
    Keyed s;
    CHECK(s.sel("SelKeyValue", {"楼层", "3*"}) == V{s.a});
    CHECK(s.sel("SelKeyValue", {}, "楼层=4f") == V{s.b});
    CHECK(s.sel("SelKeyValue", {"楼层", "5F"}).empty() && s.saidText("No objects"));
    CHECK(s.sel("SelValue", {"4f"}) == V{s.b});  // 3: case aside
    CHECK(s.sel("SelValue", {"steel"}) == V{s.c});
    CHECK(s.sel("SelValue", {"*"}).size() == 3);
}

TEST(select_keys_hidden_locked_passed_over)
{
    Keyed s;
    s.doc.setState(s.b, false, true);  // locked
    CHECK(s.sel("SelKey", {"楼层"}) == V{s.a});
    s.doc.setState(s.a, true, false);  // hidden
    CHECK(s.sel("SelKey", {"楼层"}).empty());
}

TEST(select_keys_user_text_kept_in_file)
{
    Keyed s;
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const fs::path dir = fs::temp_directory_path() / "test_files_select_keys";
    fs::create_directories(dir);
    const std::string path = (dir / "keys.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int attr = 0, geom = 0;
    for (const dn::Object& o : back.objects()) {
        for (const auto& [k, v] : o.userStrings) attr += (k == "楼层" && v == "3F") || (k == "Material" && v == "Steel");
        ON_wString w;
        geom += o.geometry->GetUserString(L"楼层", w) && w == L"4F";
    }
    CHECK(attr == 2 && geom == 1);
    // Undoable change of the user text.
    s.doc.beginUndo("user text");
    CHECK(s.doc.setObjectUserStrings(s.c, {}));
    s.doc.endUndo();
    CHECK(s.doc.find(s.c)->userStrings.empty());
    s.doc.undo();
    CHECK(s.doc.find(s.c)->userStrings.size() == 1);
}

TEST(select_keys_4_control_point_region)
{
    Session s;
    const auto id = grid(s, 6, 6);
    s.run.start("SelControlPointRegion");
    CHECK(s.run.active() && s.run.prompt().pickControlPoint);
    s.clickPoint(id, s.index(id, P(1, 1)));
    CHECK(s.run.active());
    s.clickPoint(id, s.index(id, P(3, 4)));
    CHECK(!s.run.active());
    CHECK(s.selectedPoints(id) == 12);  // 3 x 4
    for (int i = 1; i <= 3; ++i)
        for (int j = 1; j <= 4; ++j) CHECK(s.doc.isPointSelected(id, s.index(id, P(i, j))));
    CHECK(!s.doc.isPointSelected(id, s.index(id, P(0, 0))) && !s.doc.isPointSelected(id, s.index(id, P(4, 4))));
    // A point given without the window (an object snap's, typed) finds the control point there.
    s.doc.clearPointSelection();
    s.run.start("SelControlPointRegion");
    s.run.input(dn::Input::picked(P(5, 5)));
    s.run.input(dn::Input::typed("4,4,0"));
    CHECK(!s.run.active() && s.selectedPoints(id) == 4);
    // Card 77G: a curve's control points make a run (they were refused); with no points shown at all it says so.
    Session t;
    const auto c = t.doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    t.doc.setPointsOn(c, true);
    t.run.start("SelControlPointRegion");
    CHECK(t.run.active());
    t.run.input(dn::Input::typed("0,0,0"));
    t.run.input(dn::Input::typed("5,0,0"));
    CHECK(!t.run.active() && t.selectedPoints(c) == 2);
    Session u;
    u.doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    u.run.start("SelControlPointRegion");
    CHECK(!u.run.active());
}

TEST(select_keys_5_deselect_connected)
{
    Session s;
    const auto id = grid(s, 6, 6);
    // Two patches: (0..1, 0..1) and (4..5, 3..5).
    for (int i = 0; i <= 1; ++i)
        for (int j = 0; j <= 1; ++j) s.doc.selectPoint(id, s.index(id, P(i, j)));
    for (int i = 4; i <= 5; ++i)
        for (int j = 3; j <= 5; ++j) s.doc.selectPoint(id, s.index(id, P(i, j)));
    CHECK(s.selectedPoints(id) == 10);
    s.run.start("Deselectconnectedpoints");
    CHECK(s.run.active() && s.run.prompt().pickControlPoint);
    s.clickPoint(id, s.index(id, P(2, 2)));  // not selected: asked again
    CHECK(s.run.active());
    s.clickPoint(id, s.index(id, P(1, 0)));
    CHECK(!s.run.active());
    CHECK(s.selectedPoints(id) == 6);
    for (int i = 4; i <= 5; ++i)
        for (int j = 3; j <= 5; ++j) CHECK(s.doc.isPointSelected(id, s.index(id, P(i, j))));
    // Nothing selected: said at once.
    s.doc.clearPointSelection();
    s.run.start("Deselectconnectedpoints");
    CHECK(!s.run.active());
    // A curve's points join along it.
    std::set<int> among{0, 1, 2, 4, 5};
    ON_Polyline pl;
    for (int i = 0; i < 6; ++i) pl.Append(P(i, 10));
    ON_PolylineCurve curve(pl);
    CHECK(dn::connectedControlPoints(curve, 1, among) == (std::vector<int>{0, 1, 2}));
    CHECK(dn::connectedControlPoints(curve, 3, among).empty());
}

TEST(select_keys_6_volume_pipe)
{
    Session s;
    const auto axis = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    // A small box well inside the radius-2 pipe, and one half out of it.
    auto box = [&](double x, double y) {
        ON_3dPoint c[8] = {P(x, y, -0.5), P(x + 1, y, -0.5), P(x + 1, y + 1, -0.5), P(x, y + 1, -0.5),
                           P(x, y, 0.5),  P(x + 1, y, 0.5),  P(x + 1, y + 1, 0.5),  P(x, y + 1, 0.5)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        return s.doc.add(*b);
    };
    const auto inside = box(4, -0.5);
    const auto halfOut = box(6, 1.5);  // y from 1.5 to 2.5
    s.doc.clearSelection();
    s.run.start("SelVolumePipe");
    CHECK(s.run.prompt().pickCurve);
    s.run.input(dn::Input::pickedCurve(axis, P(5, 0)));
    s.run.input(dn::Input::typed("2"));
    CHECK(!s.run.active());
    CHECK(s.doc.selected() == V{inside});
    CHECK(!s.doc.isSelected(halfOut) && !s.doc.isSelected(axis));
    // A point on the pipe's side gives the radius.
    s.doc.clearSelection();
    s.run.start("SelVolumePipe");
    s.run.input(dn::Input::pickedCurve(axis, P(5, 0)));
    s.run.input(dn::Input::picked(P(3, 3)));
    CHECK((s.doc.selected() == V{inside, halfOut}) || (s.doc.selected() == V{halfOut, inside}));
}

TEST(select_keys_sel_light)
{
    Session s;
    s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    CHECK(s.sel("SelLight").empty() && s.saidText("No lights"));
}

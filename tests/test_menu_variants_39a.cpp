// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39A (docs/commands/batch39_plan.md): the menu items that run a command with an option, each run as its menu item
// runs it (the command's name and the item's option text from registry/actions.json) and checked.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Containers.h"
#include "core/Document.h"
#include "core/PathsOnSurfaces.h"
#include "core/ViewImages.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    std::vector<std::pair<std::string, double>> ops;
    std::optional<dn::ViewBitmap> bitmap;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setViewActions([this](const std::string& op, double v) {
            ops.emplace_back(op, v);
            return true;
        });
        run.setViewBitmapHooks([this] { return bitmap; },
                               [this](const std::optional<dn::ViewBitmap>& b) {
                                   bitmap = b;
                                   return true;
                               },
                               [](const ON_3dPoint& p) { return std::optional<ON_2dPoint>(ON_2dPoint(p.x, p.y)); });
        run.setColourImageReader([](const std::string&) -> std::optional<dn::RgbaImage> {
            dn::RgbaImage img;
            img.width = 200;
            img.height = 100;
            return img;
        });
        run.setCameraInfo([] {
            dn::CommandContext::CameraInfo c;
            c.perspective = false;
            c.eye = P(0, 0, 10);
            c.target = P(0, 0, 0);
            return std::optional<dn::CommandContext::CameraInfo>(c);
        });
    }
    void pick(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    void type(const std::string& t) { run.input(dn::Input::typed(t)); }
    bool asked(const std::string& op, double v = 0) const
    {
        for (const auto& o : ops)
            if (o.first == op && std::abs(o.second - v) < 1e-9) return true;
        return false;
    }
    const ON_Curve* newestCurve() const
    {
        const ON_Curve* c = nullptr;
        for (const auto& o : doc.objects())
            if (const auto* k = ON_Curve::Cast(o.geometry.get())) c = k;
        return c;
    }
};

// Every point along the curve on x^2/a^2 - y^2/b^2 = 1 (about the origin, axis along x; either branch, as BothSides is
// remembered between runs).
bool onHyperbola(const ON_Curve* c, double a, double b)
{
    if (!c) return false;
    const ON_Interval d = c->Domain();
    for (int i = 0; i <= 20; ++i) {
        const ON_3dPoint p = c->PointAt(d.ParameterAt(i / 20.0));
        if (!near(p.x * p.x / (a * a) - p.y * p.y / (b * b), 1, 1e-6) || !near(p.z, 0)) return false;
    }
    return true;
}

// The curve's lowest z, sampled (its bounding box is its control points' and reaches lower).
double lowest(const ON_Curve* c)
{
    double z = 1e300;
    const ON_Interval d = c->Domain();
    for (int i = 0; i <= 4000; ++i) z = std::min(z, c->PointAt(d.ParameterAt(i / 4000.0)).z);
    return z;
}

std::string text(const std::string& rel)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/" + rel);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
}  // namespace

// Zoom, One to One and One to One Calibration; SetView, Two Point Perspective.
TEST(menu_variants_39a_zoom_set_view)
{
    Session s;
    CHECK(s.run.start("Zoom", "Zoom One to One"));
    CHECK(!s.run.active() && s.asked("zoom1to1"));
    CHECK(s.run.start("Zoom", "Zoom One to One Calibration"));
    CHECK(!s.run.active() && s.asked("calibrate1to1"));
    CHECK(s.run.start("SetView", "Two Point Perspective"));
    CHECK(!s.run.active() && s.asked("setview:perspective") && s.asked("twopoint", 1));
    CHECK(has(s.said, "Two-point perspective."));
}

// Zoom with nothing typed: a window dragged at once zooms to it and ends Zoom (2026-11-22, the user: having to pick
// Window first is backwards); another way chosen, or Esc, lets go of the drag.
TEST(zoom_drag_window_at_first_prompt)
{
    Session s;
    CHECK(s.run.start("Zoom"));
    CHECK(s.run.active() && s.asked("tool:zoomwindow"));
    s.type("DragDone");  // what the window sends when the drag is done
    CHECK(!s.run.active());
    CHECK(s.run.start("Zoom"));
    s.type("Extents");
    CHECK(!s.run.active() && s.asked("tool:none") && s.asked("zoomextents"));
    s.ops.clear();
    CHECK(s.run.start("Zoom"));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.asked("tool:none"));
}

// Hyperbola's four ways, each the same curve: a 3, b 4 about the origin along x.
TEST(menu_variants_39a_hyperbola)
{
    {  // Center, Focus: the centre, the focus, the vertex, the end.
        Session s;
        CHECK(s.run.start("Hyperbola", "Center, Focus"));
        for (const ON_3dPoint& p : {P(0, 0), P(5, 0), P(3, 0)}) s.pick(p);
        s.type("8");
        CHECK(!s.run.active() && onHyperbola(s.newestCurve(), 3, 4));
        CHECK(has(s.said, "a 3"));
    }
    {  // Center, Coefficient: the centre, a, b, the direction, the end.
        Session s;
        CHECK(s.run.start("Hyperbola", "Center, Coefficient"));
        s.pick(P(0, 0));
        s.type("3");
        s.type("4");
        s.pick(P(10, 0));
        s.type("8");
        CHECK(!s.run.active() && onHyperbola(s.newestCurve(), 3, 4));
    }
    {  // From Foci: the two foci (the centre half way), the vertex, the end.
        Session s;
        CHECK(s.run.start("Hyperbola", "From Foci"));
        CHECK(has(s.run.promptLine(), "First focus"));
        s.pick(P(-5, 0));
        s.pick(P(5, 0));
        s.pick(P(3, 0));
        s.type("8");
        CHECK(!s.run.active() && onHyperbola(s.newestCurve(), 3, 4));
    }
    {  // Vertex, Focus: the vertex, the focus beyond it, the centre behind it, the end.
        Session s;
        CHECK(s.run.start("Hyperbola", "Vertex, Focus"));
        CHECK(has(s.run.promptLine(), "Vertex of hyperbola"));
        s.pick(P(3, 0));
        s.pick(P(5, 0));
        s.pick(P(0, 7));  // only its place along the axis counts
        s.type("8");
        CHECK(!s.run.active() && onHyperbola(s.newestCurve(), 3, 4));
    }
    {  // Vertex, Focus with a typed instead of the centre; a centre on the focus's side is refused.
        Session s;
        CHECK(s.run.start("Hyperbola", "Vertex, Focus"));
        s.pick(P(3, 0));
        s.pick(P(5, 0));
        s.pick(P(4, 0));
        CHECK(s.run.active() && has(s.said, "behind the vertex"));
        s.type("3");
        s.type("8");
        CHECK(!s.run.active() && onHyperbola(s.newestCurve(), 3, 4));
    }
}

// Catenary, From Parameter and From Apex.
TEST(menu_variants_39a_catenary)
{
    {  // Ends 10 apart at the same height, parameter 5: it sags 5 (cosh 1 - 1) and is 10 sinh 1 long.
        Session s;
        CHECK(s.run.start("Catenary", "From Parameter"));
        s.pick(P(0, 0));
        s.pick(P(10, 0));
        CHECK(s.run.active() && has(s.run.promptLine(), "parameter"));
        s.type("5");
        CHECK(!s.run.active());
        const ON_Curve* c = s.newestCurve();
        CHECK(c != nullptr);
        if (c) {
            CHECK(near(lowest(c), -5 * (std::cosh(1.0) - 1), 1e-3));
            double L = 0;  // along it, in short straight steps
            const ON_Interval d = c->Domain();
            for (int i = 0; i < 4000; ++i) L += c->PointAt(d.ParameterAt(i / 4000.0)).DistanceTo(c->PointAt(d.ParameterAt((i + 1) / 4000.0)));
            CHECK(near(L, 10 * std::sinh(1.0), 1e-3));
        }
        std::string why;
        CHECK(near(dn::catenaryLengthForParameter(P(0, 0), P(10, 0), ON_3dVector(0, 0, -1), 5, why), 10 * std::sinh(1.0), 1e-9));
        CHECK(std::isnan(dn::catenaryLengthForParameter(P(0, 0), P(10, 0), ON_3dVector(0, 0, -1), 0, why)));
    }
    {  // The lowest point at the origin, one end 4 across and 3 up: the other end mirrored, the lowest point kept.
        Session s;
        CHECK(s.run.start("Catenary", "From Apex"));
        CHECK(has(s.run.promptLine(), "Lowest point"));
        s.pick(P(0, 0, 0));
        s.type("4,0,3");
        CHECK(!s.run.active());
        const ON_Curve* c = s.newestCurve();
        CHECK(c != nullptr);
        if (c) {
            CHECK(c->PointAtStart().DistanceTo(P(-4, 0, 3)) < 1e-6 && c->PointAtEnd().DistanceTo(P(4, 0, 3)) < 1e-6);
            CHECK(near(lowest(c), 0, 1e-3));
        }
        ON_3dPoint other;
        double L = 0;
        std::string why;
        CHECK(dn::catenaryFromApex(P(0, 0, 0), P(4, 0, 3), ON_3dVector(0, 0, -1), other, L, why));
        // k (cosh(4/k) - 1) = 3, length 2 k sinh(4/k).
        double lo = 0.1, hi = 100;
        for (int i = 0; i < 200; ++i) {
            const double m = 0.5 * (lo + hi);
            (m * (std::cosh(4 / m) - 1) > 3 ? lo : hi) = m;
        }
        CHECK(near(L, 2 * lo * std::sinh(4 / lo), 1e-6) && other.DistanceTo(P(-4, 0, 3)) < 1e-9);
        CHECK(!dn::catenaryFromApex(P(0, 0, 0), P(4, 0, -1), ON_3dVector(0, 0, -1), other, L, why));  // below the apex
    }
}

// Hyperlink's five menu items: attach, view, select by it, open, detach.
TEST(menu_variants_39a_hyperlink)
{
    Session s;
    std::string opened;
    s.run.setOpenUrl([&opened](const std::string& u) {
        opened = u;
        return true;
    });
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 1), P(1, 1)));
    s.doc.setSelection({a});
    CHECK(s.run.start("Hyperlink", "Attach Hyperlink"));
    s.type("https://example.com/spec");
    CHECK(!s.run.active() && s.doc.find(a)->url == "https://example.com/spec" && s.doc.find(b)->url.empty());
    s.doc.clearSelection();
    CHECK(s.run.start("Hyperlink", "View Hyperlinks"));
    CHECK(has(s.said, "https://example.com/spec"));
    CHECK(s.run.start("Hyperlink", "Select Objects by Hyperlink"));
    s.type("spec");
    CHECK(s.doc.isSelected(a) && !s.doc.isSelected(b));
    CHECK(s.run.start("Hyperlink", "Open Hyperlink"));
    CHECK(opened == "https://example.com/spec");
    s.doc.setSelection({a});
    CHECK(s.run.start("Hyperlink", "Detach Hyperlink"));
    CHECK(!s.run.active() && s.doc.find(a)->url.empty());
}

// BackgroundBitmap's ten menu items on one viewport's bitmap.
TEST(menu_variants_39a_background_bitmap)
{
    Session s;
    CHECK(s.run.start("BackgroundBitmap", "Place"));
    CHECK(s.run.active());
    s.type("plan.png");
    s.pick(P(0, 0));
    s.pick(P(100, 50));
    CHECK(!s.run.active() && s.bitmap && near(s.bitmap->width, 100) && near(s.bitmap->height, 50));
    CHECK(s.run.start("BackgroundBitmap", "Hide"));
    CHECK(s.bitmap && s.bitmap->hidden);
    CHECK(s.run.start("BackgroundBitmap", "Show"));
    CHECK(s.bitmap && !s.bitmap->hidden);
    CHECK(s.run.start("BackgroundBitmap", "Grayscale"));
    CHECK(!s.run.active() && s.bitmap && s.bitmap->gray);  // from the menu it switches and ends
    CHECK(s.run.start("BackgroundBitmap", "Grayscale"));
    CHECK(s.bitmap && !s.bitmap->gray);
    CHECK(s.run.start("BackgroundBitmap", "Move"));
    s.pick(P(0, 0));
    s.pick(P(10, 5));
    CHECK(!s.run.active() && s.bitmap && s.bitmap->plane.origin.DistanceTo(P(10, 5)) < 1e-9);
    CHECK(s.run.start("BackgroundBitmap", "Scale"));
    s.pick(P(10, 5));
    s.pick(P(20, 5));
    s.pick(P(30, 5));
    CHECK(!s.run.active() && s.bitmap && near(s.bitmap->width, 200) && near(s.bitmap->height, 100));
    CHECK(s.run.start("BackgroundBitmap", "Align"));
    for (const ON_3dPoint& p : {P(10, 5), P(210, 5), P(0, 0), P(0, 100)}) s.pick(p);
    CHECK(!s.run.active() && s.bitmap && s.bitmap->plane.origin.DistanceTo(P(0, 0)) < 1e-9 && near(s.bitmap->width, 100));
    CHECK(s.run.start("BackgroundBitmap", "Refresh"));
    CHECK(!s.run.active() && has(s.said, "read again from plan.png"));
    // Extract: the bitmap's file copied.
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_menu_variants_39a";
    std::filesystem::create_directories(dir);
    const std::string from = (dir / "plan.png").string(), to = (dir / "copy.png").string();
    { std::ofstream(from) << "picture"; }
    std::filesystem::remove(to);
    s.bitmap->path = from;
    CHECK(s.run.start("BackgroundBitmap", "Extract"));
    s.type(to);
    CHECK(!s.run.active() && std::filesystem::exists(to));
    CHECK(s.run.start("BackgroundBitmap", "Remove"));
    CHECK(!s.bitmap);
}

// PointCloud's three menu items.
TEST(menu_variants_39a_point_cloud)
{
    Session s;
    std::vector<dn::ObjectId> pts;
    for (int i = 0; i < 4; ++i) pts.push_back(s.doc.add(ON_Point(P(i, 0))));
    s.doc.setSelection(pts);
    CHECK(s.run.start("PointCloud", "Create Point Cloud"));
    CHECK(!s.run.active());
    dn::ObjectId cloud = 0;
    for (const auto& o : s.doc.objects())
        if (ON_PointCloud::Cast(o.geometry.get())) cloud = o.id;
    CHECK(cloud != 0);
    const auto more = s.doc.add(ON_Point(P(9, 9)));
    s.doc.setSelection({cloud});
    CHECK(s.run.start("PointCloud", "Add Points"));
    s.doc.setSelection({more});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get())->m_P.Count() == 5);
    s.doc.setSelection({cloud});
    CHECK(s.run.start("PointCloud", "Remove Points"));
    s.doc.selectPoint(cloud, 0);
    s.doc.selectPoint(cloud, 1);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get())->m_P.Count() == 3);
}

// Containers: every container the Window menu names has something to show, and it is in the layout.
TEST(menu_variants_39a_containers)
{
    const std::string actions = text("registry/actions.json"), layout = text("registry/layouts/default.json");
    int found = 0, closest = 0;
    for (const std::string& name : dn::containerNames()) {
        CHECK(has(actions, "\"args\": \"" + name + "\""));  // the menu's own wording
        const auto t = dn::containerTarget(name);
        CHECK(t.has_value());
        if (!t) continue;
        ++found;
        closest += t->closest ? 1 : 0;
        if (t->kind != dn::ContainerTarget::Kind::Panel) CHECK(has(layout, "\"id\": \"" + t->target + "\""));
        if (t->kind == dn::ContainerTarget::Kind::Sidebar) CHECK(has(layout, "\"toolbar\": \"" + t->target + "\""));
    }
    CHECK(found == 25);
    CHECK(closest == 8);
    CHECK(dn::containerTarget("sub_d_sidebar") && dn::containerTarget("sub_d_sidebar")->target == "tb.sub_d_sidebar");
    CHECK(dn::containerTarget("Named Views")->kind == dn::ContainerTarget::Kind::Panel);
    CHECK(!dn::containerTarget("Nonsense"));
    CHECK(!dn::containerTarget(""));
}

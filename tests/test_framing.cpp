// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Zooming to objects (docs/commands/zoom_extents.md): the box shown and the view settings that fit it.
#include <cmath>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Framing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// Where a point lands on an orthographic Top view of w x h with this fit (screen y down).
ON_2dPoint onScreen(const dn::OrthoFit& f, const ON_3dPoint& p, double w, double h)
{
    return ON_2dPoint(w / 2 + f.panX + f.scale * p.x, h / 2 + f.panY - f.scale * p.y);
}
}  // namespace

TEST(zoom_1_ortho_centres_and_fills)
{
    // A 20 x 10 box far from the origin, in an 800 x 600 view: 90% of the width, centred.
    ON_BoundingBox box(P(100, 50), P(120, 60));
    const auto f = dn::fitOrtho(box, ON_xy_plane, 800, 600);
    const ON_2dPoint a = onScreen(f, P(100, 50), 800, 600), b = onScreen(f, P(120, 60), 800, 600);
    CHECK(std::abs(0.5 * (a.x + b.x) - 400) < 1e-9 && std::abs(0.5 * (a.y + b.y) - 300) < 1e-9);
    CHECK(std::abs((b.x - a.x) - 0.9 * 800) < 1e-9 && std::abs(a.y - b.y) <= 0.9 * 600 + 1e-9);
    // Tall instead: the height decides.
    const auto g = dn::fitOrtho(ON_BoundingBox(P(0, 0), P(10, 100)), ON_xy_plane, 800, 600);
    CHECK(std::abs(g.scale * 100 - 0.9 * 600) < 1e-9);
}

TEST(zoom_2_perspective_keeps_direction_and_fits)
{
    ON_3dVector fwd(-1, -1, -0.6), right(1, -1, 0);
    fwd.Unitize();
    right.Unitize();
    ON_3dVector up = ON_CrossProduct(right, fwd);
    up.Unitize();
    const double focal = 600, w = 800, h = 600;
    ON_BoundingBox box(P(-5, 3, 0), P(30, 12, 8));
    const auto f = dn::fitPerspective(box, fwd, right, up, focal, w, h);
    // Every corner inside the 90% frame, and at least one on its edge (as close as it can be).
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    const ON_3dPoint eye = f.target - f.distance * fwd;
    double worst = 0;
    bool inside = true;
    for (const auto& p : corners) {
        const ON_3dVector v = p - eye;
        const double depth = v * fwd;
        const double sx = std::abs(focal * (v * right) / depth) / (0.5 * w), sy = std::abs(focal * (v * up) / depth) / (0.5 * h);
        inside = inside && depth > 0 && sx <= 0.9 + 1e-9 && sy <= 0.9 + 1e-9;
        worst = std::max({worst, sx, sy});
    }
    CHECK(inside && std::abs(worst - 0.9) < 1e-6);
    CHECK(f.target.DistanceTo(box.Center()) < 1e-9);
}

TEST(zoom_3_which_objects)
{
    dn::Document doc;
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    doc.add(ON_LineCurve(P(50, 50), P(60, 60)));
    // Hidden layers do not count; locked ones do.
    dn::Layer off;
    off.name = "Hidden";
    off.visible = false;
    const int hidden = doc.addLayer(off);
    doc.add(ON_LineCurve(P(-500, 0), P(-400, 0)), hidden);
    dn::Layer shut;
    shut.name = "Locked";
    shut.locked = true;
    doc.add(ON_LineCurve(P(0, 0), P(0, 70)), doc.addLayer(shut));  // locked: counts
    ON_BoundingBox all = dn::zoomBox(doc, false);
    CHECK(all.IsValid() && std::abs(all.m_min.x) < 1e-9 && std::abs(all.m_max.x - 60) < 1e-9 && std::abs(all.m_max.y - 70) < 1e-9);
    // Selected only.
    doc.setSelection({a});
    ON_BoundingBox sel = dn::zoomBox(doc, true);
    CHECK(sel.IsValid() && std::abs(sel.m_max.x - 10) < 1e-9 && std::abs(sel.m_max.y) < 1e-9);
    // Nothing: invalid (the view goes back to its default).
    dn::Document empty;
    CHECK(!dn::zoomBox(empty, false).IsValid());
}

TEST(zoom_6_tiny_objects_are_not_magnified_without_end)
{
    // A line 0.001 long: shown as at least 1 unit across.
    const auto f = dn::fitOrtho(ON_BoundingBox(P(5, 5), P(5.001, 5)), ON_xy_plane, 800, 600);
    CHECK(std::abs(f.scale - 0.9 * 600 / dn::kMinZoomSize) < 1e-9);
}

TEST(zoom_4_zoom_selected_asks_when_nothing_is_selected)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string finished;
    run.onFinished([&](const std::string& n) { finished = n; });
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    run.typed("ZoomSelected");
    CHECK(run.active() && run.prompt().selectObjects && finished.empty());  // asks for objects
    doc.setSelection({a});
    run.typed("");
    CHECK(!run.active() && finished == "ZoomSelected");  // the app zooms to the selection then
    finished.clear();
    run.typed("ZoomAllSelected");  // something selected: at once
    CHECK(!run.active() && finished == "ZoomAllSelected");
    // Nothing changes in the document, and Undo has nothing of it to take back.
    CHECK(doc.objects().size() == 1 && !doc.canUndo());
}

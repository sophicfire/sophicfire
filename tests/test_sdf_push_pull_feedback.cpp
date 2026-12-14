// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-PP (docs/commands/sdf.md, "SDF Push/Pull 的反馈"): SDFPushPull shows the face under the cursor and an arrow
// along its normal, the face moving with the drag and the distance; snaps and a press on the last face's arrow; SDFEdit's
// part and SDFAdd's object under the cursor; the hover never meshes again.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Sdf.h"
#include "core/SdfFaceCue.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

dn::SdfNode part(dn::SdfShape s, ON_3dVector size, ON_3dVector at = ON_3dVector(0, 0, 0))
{
    dn::SdfNode n;
    n.shape = s;
    n.name = dn::sdfShapeName(s);
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    return n;
}

// The user's object (2026-12-08): a 20 box with a ball of radius 8 blended onto its -x side.
dn::SdfTree boxAndBall()
{
    dn::SdfTree t;
    t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
    dn::SdfNode ball = part(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dVector(-14, 0, -4));
    ball.blend = 4;
    t.root.children.push_back(ball);
    return t;
}

// Twenty parts in a row, each blended with the one before.
dn::SdfTree twentyParts()
{
    dn::SdfTree t;
    for (int i = 0; i < 20; ++i) {
        dn::SdfNode n = i % 2 ? part(dn::SdfShape::Sphere, ON_3dVector(5, 5, 5), ON_3dVector(i * 7.0, 0, 3))
                              : part(dn::SdfShape::Box, ON_3dVector(8, 8, 8), ON_3dVector(i * 7.0, 0, 0));
        n.blend = i ? 1.5 : 0;
        t.root.children.push_back(n);
    }
    return t;
}

dn::ObjectId addSdf(dn::Document& doc, const dn::SdfTree& t)
{
    return doc.add(dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation));
}

std::function<double(const ON_3dPoint&)> pixel(double size)
{
    return [size](const ON_3dPoint&) { return size; };
}

void drag(dn::CommandRunner& run, int phase, const ON_Line& ray, const ON_3dPoint& snap = ON_3dPoint::UnsetPoint)
{
    run.setCursorRay(ray, pixel(0.1));
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = phase;
    in.point = snap.IsValid() ? snap : P(0, 0, 0);
    if (snap.IsValid()) in.text = "snap";
    run.input(in);
}

ON_BoundingBox loopsBox(const std::vector<dn::PreviewPolyline>& loops)
{
    ON_BoundingBox b;
    for (const auto& l : loops)
        for (const auto& p : l) b.Set(p, true);
    return b;
}

double ms(std::chrono::steady_clock::time_point a)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
}

}  // namespace

// sdfHitsAt gives what sdfRayHit gives where its ray meets the surface.
TEST(sdfpp_hits_at_match_ray_hit)
{
    const dn::SdfTree t = boxAndBall();
    const ON_Line rays[] = {ON_Line(P(5, 5, 100), P(5, 5, 0)), ON_Line(P(100, 2, 1), P(0, 2, 1)),
                            ON_Line(P(-14, 0, -100), P(-14, 0, -4)), ON_Line(P(3, -100, -2), P(3, 0, -2))};
    for (const ON_Line& r : rays) {
        const auto hit = dn::sdfRayHit(t, r);
        CHECK(hit.has_value());
        if (!hit) continue;
        const auto again = dn::sdfHitsAt(t, {hit->point});
        CHECK(again.size() == 1 && again[0].part == hit->part && again[0].face == hit->face);
        CHECK(again.size() == 1 && (again[0].normal - hit->normal).Length() < 1e-12);
    }
    const auto top = dn::sdfRayHit(t, rays[0]);
    CHECK(top && top->part == dn::SdfPath{0} && top->face == 4);
    const auto ball = dn::sdfRayHit(t, rays[2]);
    CHECK(ball && ball->part == dn::SdfPath{1} && ball->face == 6);
    // Seen or hidden: the top's middle from above and from below; a point on the ball behind the box from +x.
    const auto up = dn::sdfSeenFrom(t, {P(0, 0, 10), P(-14, 0, -12)}, ON_3dVector(0, 0, 1));
    const auto down = dn::sdfSeenFrom(t, {P(0, 0, 10)}, ON_3dVector(0, 0, -1));
    const auto fromX = dn::sdfSeenFrom(t, {P(-22, 0, -4)}, ON_3dVector(1, 0, 0));
    CHECK(up.size() == 2 && up[0] && !up[1] && down.size() == 1 && !down[0] && fromX.size() == 1 && !fromX[0]);
}

// SDFEdit's ball seen from the front (-y), where the box hides part of it: card SDF-CUE keeps the hidden stretches of its
// wireframe (drawn dashed) instead of leaving them out, so the frame reads whole.
TEST(sdfpp_hidden_outline_dashed)
{
    dn::SdfObject o;
    o.tree = boxAndBall();
    const ON_3dVector view(0.6, -1, 0.4);
    const dn::SdfCue ball = dn::sdfCueOf(o, dn::sdfPartFrame(o.tree, {1}, view), view);
    CHECK(!ball.seen.empty() && !ball.hidden.empty() && ball.fill.empty());
    // The box's top seen from above: whole, filled.
    const ON_3dVector up(0.3, -0.5, 1);
    const dn::SdfCue top = dn::sdfCueOf(o, dn::sdfFaceFrame(o.tree, {0}, 4, up), up);
    CHECK(top.fill.size() == 1 && top.seen.size() == 1 && top.hidden.empty());
}

// The face under the cursor: its outline round the top face, tinted, with an arrow up; a second look does not label the
// mesh again.
TEST(sdfpp_hover_shows_face_and_arrow)
{
    dn::Document doc;
    const dn::ObjectId id = addSdf(doc, boxAndBall());
    dn::CommandRunner run(doc);
    run.start("SDFPushPull");
    run.setCursorRay(ON_Line(P(5, 5, 100), P(5, 5, 0)), pixel(0.1));
    const dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.marks.size() == 1 && !pv.marks[0].curves.empty() && !pv.marks[0].dashed);  // seen whole from above
    CHECK(pv.fills.size() == 1 && !pv.fills[0].empty() && pv.meshes.empty());
    CHECK(pv.moreHandles.size() == 1);
    if (pv.moreHandles.size() == 1) {
        const auto& h = pv.moreHandles[0];
        CHECK(near(h.base.z, 10, 0.05) && near(h.base.x, 5, 1e-6));
        CHECK(near(h.tip.z - h.base.z, 6, 1e-6) && near(h.tip.x, h.base.x, 1e-9));  // 60 pixels of 0.1 straight up
    }
    if (!pv.fills.empty()) {
        // The top face: its outline lies at the top, round most of the 20 x 20 square.
        const ON_BoundingBox b = loopsBox(pv.fills[0]);
        CHECK(b.m_max.z < 10.05 && b.m_min.z > 5);
        CHECK(b.m_max.x > 9 && b.m_max.y > 9 && b.m_min.y < -9 && b.m_min.x < -8);
        int high = 0, all = 0;
        for (const auto& l : pv.fills[0])
            for (const auto& p : l) ++all, high += p.z > 9.9;
        CHECK(all > 0 && high * 10 >= all * 8);
    }
    // The +x side: a different outline, the arrow along +x.
    run.setCursorRay(ON_Line(P(100, 2, 1), P(0, 2, 1)), pixel(0.1));
    const dn::Preview side = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(side.fills.size() == 1 && side.moreHandles.size() == 1);
    if (side.fills.size() == 1) {
        const ON_BoundingBox b = loopsBox(side.fills[0]);
        CHECK(b.m_min.x > 9.5 && b.m_max.z > 9 && b.m_min.z < -9);
    }
    if (side.moreHandles.size() == 1) CHECK(side.moreHandles[0].tip.x > side.moreHandles[0].base.x + 5);
    // Nothing under the cursor: nothing shown.
    run.setCursorRay(ON_Line(P(100, 100, 100), P(100, 100, 0)), pixel(0.1));
    CHECK(run.preview(ON_3dPoint::UnsetPoint).empty());
    // Card SDF-CUE: a face's cue is worked out once while the cursor stays on it and the view turns less than 2 degrees.
    dn::SdfCueCache cues;
    const auto o = dn::sdfOf(*doc.find(id)->geometry);
    CHECK(o.has_value());
    if (o) {
        const auto a = cues.face(doc, id, *o, {0}, 4, P(5, 5, 10), ON_3dVector(0, 0, 1));
        const auto b = cues.face(doc, id, *o, {0}, 4, P(6, 5, 10), ON_3dVector(0.01, 0, 1));
        CHECK(cues.built() == 1 && !a.empty() && a.seen == b.seen);
        cues.face(doc, id, *o, {0}, 0, P(10, 2, 1), ON_3dVector(1, 0, 0));
        CHECK(cues.built() == 2);
    }
    run.input(dn::Input::enter());
}

// A plane's cut face cannot be pushed: the hover says so (no arrow); card SDF-CUE: a quiet square round the point shows
// the plane.
TEST(sdfpp_hover_plane_says_cannot)
{
    dn::Document doc;
    dn::SdfTree t;
    t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
    dn::SdfNode cut = part(dn::SdfShape::Plane, ON_3dVector(1, 1, 1), ON_3dVector(0, 0, 5));
    cut.op = dn::SdfOp::Intersect;
    t.root.children.push_back(cut);
    addSdf(doc, t);
    dn::CommandRunner run(doc);
    run.start("SDFPushPull");
    run.setCursorRay(ON_Line(P(3, 3, 100), P(3, 3, 0)), pixel(0.1));
    const dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.labels.size() == 1 && pv.labels[0].second.find("Can't") != std::string::npos);
    CHECK(pv.labels.size() == 1 && near(pv.labels[0].first.z, 5, 0.05));
    CHECK(!pv.marks.empty() && pv.fills.empty() && pv.moreHandles.empty() && !pv.handle);
    ON_BoundingBox square;
    for (const auto& m : pv.marks)
        for (const auto& c : m.curves) square.Union(c->BoundingBox());
    CHECK(square.IsValid() && near(square.m_min.z, 5, 1e-6) && near(square.m_max.z, 5, 1e-6) && square.m_max.x > 3 && square.m_min.x < 3);
    run.input(dn::Input::enter());
}

// Dragging: the outline moves with the face, the arrow and the distance follow; a snap's point sets the distance; a press
// on the last face's arrow goes on from there; a typed number still sets it exactly.
TEST(sdfpp_drag_arrow_label_snap_and_regrab)
{
    dn::Document doc;
    const dn::ObjectId id = addSdf(doc, boxAndBall());
    dn::CommandRunner run(doc);
    run.start("SDFPushPull");
    const size_t steps = doc.undoNames().size();
    drag(run, 0, ON_Line(P(100, 2, 1), P(0, 2, 1)));
    CHECK(run.prompt().dragHandle.has_value());  // the window snaps while the face is dragged
    if (run.prompt().dragHandle) CHECK(run.prompt().dragHandle->skipSnaps == std::vector<std::uint64_t>{id});
    const dn::Preview start = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(start.handle && start.fills.size() == 1);
    const double startMinX = start.fills.empty() ? 0 : loopsBox(start.fills[0]).m_min.x;
    drag(run, 1, ON_Line(P(15, -100, 1), P(15, 100, 1)));
    dn::Preview mid = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(mid.handle && near(mid.handle->base.x, 15, 1e-6) && mid.handle->active);
    CHECK(mid.handle && mid.handle->text.find('5') != std::string::npos && mid.readout == mid.handle->text);
    CHECK(mid.fills.size() == 1 && near(loopsBox(mid.fills[0]).m_min.x, startMinX + 5, 1e-6));
    // An object snap's point: its distance along the axis.
    drag(run, 1, ON_Line(P(15, -100, 1), P(15, 100, 1)), P(17, 40, -30));
    mid = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(mid.handle && near(mid.handle->base.x, 17, 1e-6));
    CHECK(doc.undoNames().size() == steps);
    drag(run, 2, ON_Line(P(16, -100, 1), P(16, 100, 1)));
    CHECK(doc.undoNames().size() == steps + 1);
    auto o = dn::sdfOf(*doc.find(id)->geometry);
    CHECK(o && near(o->tree.root.children[0].size.x, 26, 1e-6));
    CHECK(!run.prompt().dragHandle);
    // The last face keeps its arrow (at x 16, 6 long), with the distance.
    run.setCursorRay(ON_Line(P(50, 50, 100), P(50, 50, 0)), pixel(0.1));
    const dn::Preview after = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(after.handle && near(after.handle->base.x, 16, 1e-6) && near(after.handle->tip.x, 22, 1e-6));
    // Pressed on its tip and dragged 3 further out.
    drag(run, 0, ON_Line(P(20, 2, 100), P(20, 2, -100)));
    drag(run, 1, ON_Line(P(23, 2, 100), P(23, 2, -100)));
    drag(run, 2, ON_Line(P(23, 2, 100), P(23, 2, -100)));
    o = dn::sdfOf(*doc.find(id)->geometry);
    CHECK(o && near(o->tree.root.children[0].size.x, 29, 1e-6));
    CHECK(o && near(dn::sdfDistance(o->tree, P(-11, 8, 9)), 1, 1e-6));  // the -x face stayed at x -10
    CHECK(doc.undoNames().size() == steps + 2);
    run.typed("2");  // exactly 2 from where that face began
    o = dn::sdfOf(*doc.find(id)->geometry);
    CHECK(o && near(o->tree.root.children[0].size.x, 22, 1e-6));
    const dn::Preview typed = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(typed.handle && near(typed.handle->base.x, 12, 1e-6));
    // Undone: the arrow goes (the object is no longer as the face left it).
    doc.undo();
    run.setCursorRay(ON_Line(P(50, 50, 100), P(50, 50, 0)), pixel(0.1));
    CHECK(!run.preview(ON_3dPoint::UnsetPoint).handle);
    run.input(dn::Input::enter());
}

// SDFEdit: the part a click would choose is outlined with its name; SDFAdd: the object a click would add to is named.
TEST(sdfpp_edit_and_add_hover)
{
    dn::Document doc;
    const dn::ObjectId id = addSdf(doc, boxAndBall());
    doc.setSelection({id});
    dn::CommandRunner run(doc);
    run.start("SDFEdit");
    run.typed("Part=1");  // the ball chosen: only the hovered part's cue shows
    run.setCursorRay(ON_Line(P(-14, 0, -100), P(-14, 0, -4)), pixel(0.1));
    dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.labels.size() == 1 && pv.labels[0].second.find("Sphere") != std::string::npos);
    CHECK(!pv.marks.empty() && pv.meshes.empty());  // card SDF-CUE: the ball's wireframe, no tinted mesh
    if (!pv.marks.empty()) {
        ON_BoundingBox b;
        for (const auto& c : pv.marks[0].curves) b.Union(c->BoundingBox());
        CHECK(b.IsValid() && b.m_max.x < 0);  // the ball, on the -x side
    }
    run.input(dn::Input::enter());
    doc.clearSelection();
    run.start("SDFAdd");
    run.setCursorRay(ON_Line(P(5, 5, 100), P(5, 5, 0)), pixel(0.1));
    pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.labels.size() == 1 && pv.markers.size() == 1);
    run.input(dn::Input::escape());
}

// Fast: the hover only follows the ray (no meshing); timings on the user's object and on twenty parts.
TEST(sdfpp_hover_and_drag_timings)
{
    for (int k = 0; k < 2; ++k) {
        dn::Document doc;
        const dn::SdfTree t = k ? twentyParts() : boxAndBall();
        addSdf(doc, t);
        dn::CommandRunner run(doc);
        run.start("SDFPushPull");
        const ON_Line top = k ? ON_Line(P(28, 1, 100), P(28, 1, 0)) : ON_Line(P(5, 5, 100), P(5, 5, 0));
        auto t0 = std::chrono::steady_clock::now();
        run.setCursorRay(top, pixel(0.1));
        run.preview(ON_3dPoint::UnsetPoint);
        const double first = ms(t0);
        t0 = std::chrono::steady_clock::now();
        const int n = 30;
        for (int i = 0; i < n; ++i) {
            run.setCursorRay(ON_Line(top.from + ON_3dVector(0.05 * i, 0, 0), top.to + ON_3dVector(0.05 * i, 0, 0)), pixel(0.1));
            run.preview(ON_3dPoint::UnsetPoint);
        }
        const double hover = ms(t0) / n;
        // The view turning 3 degrees a move (a perspective view's ray turns across the screen): the outline's visibility
        // is worked out again each time.
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) {
            const double a = (3.0 * i) * ON_PI / 180.0;
            const ON_3dVector d(0.3 * std::sin(a), 0.3 * std::cos(a), -1);
            run.setCursorRay(ON_Line(top.to - 100 * d, top.to), pixel(0.1));
            run.preview(ON_3dPoint::UnsetPoint);
        }
        const double turning = ms(t0) / n;
        // A drag: each move meshes coarsely (as before this card) and the preview moves the outline.
        drag(run, 0, top);
        t0 = std::chrono::steady_clock::now();
        const int moves = 5;
        for (int i = 1; i <= moves; ++i) {
            const double z = (k ? 4 : 10) + i;
            drag(run, 1, ON_Line(P(-100, 0, z), P(100, 0, z)) );
            run.preview(ON_3dPoint::UnsetPoint);
        }
        const double move = ms(t0) / moves;
        drag(run, 2, ON_Line(P(-100, 0, 14), P(100, 0, 14)));
        run.input(dn::Input::enter());
        std::printf("  SDF-PP %s: first hover %.1f ms, hover %.2f ms, view turning %.2f ms, drag move %.1f ms\n",
                    k ? "20 parts" : "box + ball", first, hover, turning, move);
        CHECK(hover < 30 && turning < 30);
    }
}

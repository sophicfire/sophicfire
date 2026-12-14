// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-CUE (docs/commands/sdf.md, "SDF-CUE 完成"): the face and part cues of the SDF commands are worked out from the
// primitives themselves (a box face's rectangle, a cap's circle, a part's wireframe), follow the part's place, never
// zigzag, are split where the object hides them, and a drag shows the moved primitive's frame.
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

dn::SdfNode part(dn::SdfShape s, ON_3dVector size, ON_Xform place = ON_Xform::IdentityTransformation)
{
    dn::SdfNode n;
    n.shape = s;
    n.name = dn::sdfShapeName(s);
    n.size = size;
    n.xform = place;
    return n;
}

ON_Xform moveTurn(const ON_3dVector& by, double degrees)
{
    ON_Xform r;
    r.Rotation(degrees * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    return ON_Xform::TranslationTransformation(by) * r;
}

// The recording's object (2026-12-08): a 30 mm box and a ball of diameter 33 blended (7.6) onto its -x side.
dn::SdfTree recording()
{
    dn::SdfTree t;
    t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(30, 30, 30)));
    dn::SdfNode ball = part(dn::SdfShape::Sphere, ON_3dVector(16.5, 16.5, 16.5), ON_Xform::TranslationTransformation(-24, -2, -4));
    ball.blend = 7.6;
    t.root.children.push_back(ball);
    return t;
}

// Sharp turns (more than `degrees` between one step and the next) along a polyline (a closed one round its start too).
int sharpTurns(const dn::PreviewPolyline& l, double degrees)
{
    std::vector<ON_3dPoint> p;
    for (const auto& q : l)
        if (p.empty() || p.back().DistanceTo(q) > 1e-9) p.push_back(q);
    const bool closed = p.size() > 3 && p.front().DistanceTo(p.back()) < 1e-9;
    if (closed) p.pop_back();
    const size_t n = p.size();
    int turns = 0;
    for (size_t i = closed ? 0 : 1; i + (closed ? 0 : 1) < n; ++i) {
        ON_3dVector a = p[i] - p[(i + n - 1) % n], b = p[(i + 1) % n] - p[i];
        if (!a.Unitize() || !b.Unitize()) continue;
        turns += a * b < std::cos(degrees * ON_PI / 180);
    }
    return turns;
}

ON_BoundingBox boxOf(const std::vector<dn::PreviewPolyline>& ls)
{
    ON_BoundingBox b;
    for (const auto& l : ls)
        for (const auto& p : l) b.Set(p, true);
    return b;
}

ON_BoundingBox marksBox(const dn::Preview& pv)
{
    ON_BoundingBox b;
    for (const auto& m : pv.marks)
        for (const auto& c : m.curves) b.Union(c->BoundingBox());
    return b;
}

std::function<double(const ON_3dPoint&)> pixel(double size)
{
    return [size](const ON_3dPoint&) { return size; };
}

double ms(std::chrono::steady_clock::time_point a)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
}

}  // namespace

// A box face's frame is its rectangle: the four corners of the face, in the model, wherever the part is put.
TEST(sdfcue_box_face_is_its_rectangle)
{
    dn::SdfTree t;
    const ON_Xform place = moveTurn(ON_3dVector(5, -3, 2), 30);
    t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(30, 20, 10), place));
    const dn::SdfFrame top = dn::sdfFaceFrame(t, {0}, 4, ON_3dVector(0, 0, 1));
    CHECK(top.lines.size() == 1 && top.fill.size() == 1);
    if (top.lines.size() != 1) return;
    const auto& l = top.lines[0];
    CHECK(l.size() == 5 && l.front().DistanceTo(l.back()) < 1e-12);  // four corners, closed
    const ON_3dPoint corners[4] = {place * P(15, 10, 5), place * P(-15, 10, 5), place * P(-15, -10, 5), place * P(15, -10, 5)};
    for (const ON_3dPoint& c : corners) {
        bool found = false;
        for (const auto& p : l) found = found || p.DistanceTo(c) < 1e-9;
        CHECK(found);
    }
    // The -x side: 20 by 10 at x -15 of the part.
    const dn::SdfFrame side = dn::sdfFaceFrame(t, {0}, 1, ON_3dVector(-1, 0, 0));
    CHECK(side.lines.size() == 1);
    if (side.lines.size() == 1) {
        const ON_Xform back = place.Inverse();
        const ON_BoundingBox b = boxOf({side.lines[0]});
        ON_BoundingBox own;
        for (const auto& p : side.lines[0]) own.Set(back * p, true);
        CHECK(near(own.m_min.x, -15, 1e-9) && near(own.m_max.x, -15, 1e-9) && near(own.m_max.y, 10, 1e-9) && near(own.m_min.z, -5, 1e-9));
        CHECK(b.IsValid());
    }
    // A rounded box: the rectangle sits on the rounded edges' middles, its corners round, still no sharp turn.
    t.root.children[0].rounding = 2;
    const dn::SdfFrame round = dn::sdfFaceFrame(t, {0}, 4, ON_3dVector(0, 0, 1));
    CHECK(round.lines.size() == 1 && round.lines[0].size() > 20);
    if (round.lines.size() == 1) {
        CHECK(sharpTurns(round.lines[0], 15) == 0);
        for (const auto& p : round.lines[0]) CHECK(std::abs(dn::sdfDistance(t, p)) < 1e-6);  // on the surface
    }
}

// A cylinder's cap is a circle of its radius; its side the two end circles and two silhouette lines across the view;
// a sphere its silhouette circle; all follow the part's place.
TEST(sdfcue_round_faces)
{
    dn::SdfTree t;
    const ON_Xform place = moveTurn(ON_3dVector(10, 4, -2), 40);
    t.root.children.push_back(part(dn::SdfShape::Cylinder, ON_3dVector(6, 6, 10), place));
    const ON_3dPoint top = place * P(0, 0, 5);
    const dn::SdfFrame cap = dn::sdfFaceFrame(t, {0}, 4, ON_3dVector(0, 0, 1));
    CHECK(cap.lines.size() == 1 && cap.fill.size() == 1);
    if (cap.lines.size() == 1) {
        CHECK(cap.lines[0].size() >= 64);
        for (const auto& p : cap.lines[0]) CHECK(near(p.DistanceTo(top), 6, 1e-9) && near(p.z, top.z, 1e-9));
        CHECK(sharpTurns(cap.lines[0], 6) == 0);
    }
    const dn::SdfFrame side = dn::sdfFaceFrame(t, {0}, 6, ON_3dVector(0, -1, 0.3));
    CHECK(side.lines.size() == 4 && side.fill.size() == 1);  // two circles, two lines
    int lines = 0;
    for (const auto& l : side.lines) {
        if (l.size() != 2) continue;
        ++lines;
        CHECK(near(l[0].DistanceTo(l[1]), 10, 1e-9));
        for (const auto& p : l) CHECK(std::abs(dn::sdfDistance(t, p)) < 1e-9);
    }
    CHECK(lines == 2);
    // A sphere: one circle of its radius round its middle, across the view.
    t.root.children.push_back(part(dn::SdfShape::Sphere, ON_3dVector(4, 4, 4), ON_Xform::TranslationTransformation(-20, 0, 0)));
    const ON_3dVector view(1, -2, 1);
    const dn::SdfFrame ball = dn::sdfFaceFrame(t, {1}, 6, view);
    CHECK(ball.lines.size() == 1);
    if (ball.lines.size() == 1)
        for (const auto& p : ball.lines[0]) CHECK(near(p.DistanceTo(P(-20, 0, 0)), 4, 1e-9) && near((p - P(-20, 0, 0)) * view, 0, 1e-9));
}

// No frame zigzags: every polyline of every shape's faces and wireframe turns smoothly (a few degrees a step) except at a
// box's or an outline's real corners.
TEST(sdfcue_no_zigzag)
{
    dn::SdfTree t;
    t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(30, 30, 30)));
    dn::SdfNode rounded = part(dn::SdfShape::Box, ON_3dVector(10, 8, 6), moveTurn(ON_3dVector(40, 0, 0), 15));
    rounded.rounding = 1.5;
    t.root.children.push_back(rounded);
    t.root.children.push_back(part(dn::SdfShape::Cylinder, ON_3dVector(5, 5, 12), moveTurn(ON_3dVector(0, 40, 0), 0)));
    t.root.children.push_back(part(dn::SdfShape::Cone, ON_3dVector(5, 2, 12), moveTurn(ON_3dVector(0, -40, 0), 0)));
    t.root.children.push_back(part(dn::SdfShape::Capsule, ON_3dVector(3, 3, 14), moveTurn(ON_3dVector(-40, 0, 0), 0)));
    t.root.children.push_back(part(dn::SdfShape::Torus, ON_3dVector(8, 2, 1), moveTurn(ON_3dVector(0, 0, 40), 0)));
    t.root.children.push_back(part(dn::SdfShape::Sphere, ON_3dVector(16.5, 16.5, 16.5), moveTurn(ON_3dVector(-24, -2, -4), 0)));
    dn::SdfNode ex = part(dn::SdfShape::Extrude, ON_3dVector(1, 1, 5), moveTurn(ON_3dVector(40, 40, 0), 0));
    ex.loops = {{ON_2dPoint(0, 0), ON_2dPoint(8, 0), ON_2dPoint(8, 3), ON_2dPoint(3, 3), ON_2dPoint(3, 8), ON_2dPoint(0, 8)}};
    t.root.children.push_back(ex);
    const ON_3dVector view(0.4, -1, 0.6);
    dn::SdfObject o;
    o.tree = t;
    int polylines = 0;
    for (int i = 0; i < int(t.root.children.size()); ++i) {
        const dn::SdfShape s = t.root.children[size_t(i)].shape;
        // Real corners a polyline may have: a sharp box's face 4, an L outline 6; a capsule's outline turns where its sides
        // meet its domes (smoothly).
        const int corners = s == dn::SdfShape::Box && i == 0 ? 4 : s == dn::SdfShape::Extrude ? 6 : 0;
        std::vector<dn::SdfFrame> frames{dn::sdfPartFrame(t, {i}, view)};
        for (int f = 0; f <= 6; ++f) frames.push_back(dn::sdfFaceFrame(t, {i}, f, view));
        for (const dn::SdfFrame& fr : frames) {
            // As shown (cut into even steps, split where hidden): the same.
            const dn::SdfCue cue = dn::sdfCueOf(o, fr, view);
            for (const auto* set : {&fr.lines, &cue.seen, &cue.hidden})
                for (const auto& l : *set) {
                    ++polylines;
                    const int turns = sharpTurns(l, 12);
                    CHECK(turns <= corners);
                    if (turns > corners) std::printf("    part %d: %d sharp turns in %zu points\n", i, turns, l.size());
                }
        }
    }
    CHECK(polylines > 60);
}

// Where the object hides a stretch of a frame it is kept (dashed), not left out: the box's wireframe seen from the front
// has its three back edges hidden and the ball's seam side partly hidden, all of its length still drawn.
TEST(sdfcue_hidden_stretches_kept)
{
    dn::SdfObject o;
    o.tree = recording();
    const ON_3dVector view(0.5, -1, 0.7);
    const dn::SdfFrame box = dn::sdfPartFrame(o.tree, {0}, view);
    CHECK(box.lines.size() == 12);
    const dn::SdfCue cue = dn::sdfCueOf(o, box, view);
    CHECK(!cue.seen.empty() && !cue.hidden.empty());
    double all = 0, shown = 0;
    for (const auto& l : box.lines) all += l[0].DistanceTo(l[1]);
    for (const auto* set : {&cue.seen, &cue.hidden})
        for (const auto& l : *set)
            for (size_t i = 1; i < l.size(); ++i) shown += l[i - 1].DistanceTo(l[i]);
    CHECK(near(shown, all, 1e-6 * all));
    // The box's -x face (half inside the ball): its rectangle is whole, part of it hidden.
    const dn::SdfCue face = dn::sdfCueOf(o, dn::sdfFaceFrame(o.tree, {0}, 1, ON_3dVector(-1, -0.3, 0.2)), ON_3dVector(-1, -0.3, 0.2));
    CHECK(!face.seen.empty() && !face.hidden.empty() && face.fill.size() == 1);
    // Seen from above the top face is seen whole.
    const dn::SdfCue top = dn::sdfCueOf(o, dn::sdfFaceFrame(o.tree, {0}, 4, ON_3dVector(0.2, -0.3, 1)), ON_3dVector(0.2, -0.3, 1));
    CHECK(top.seen.size() == 1 && top.hidden.empty());
}

// Groups: the box round their parts; repeated parts: every copy.
TEST(sdfcue_groups_and_copies)
{
    dn::SdfTree t;
    dn::SdfNode g;
    g.shape = dn::SdfShape::Group;
    g.name = "Group 1";
    g.children.push_back(part(dn::SdfShape::Sphere, ON_3dVector(2, 2, 2)));
    g.children.push_back(part(dn::SdfShape::Box, ON_3dVector(4, 4, 4), ON_Xform::TranslationTransformation(10, 0, 0)));
    g.xform = ON_Xform::TranslationTransformation(0, 5, 0);
    t.root.children.push_back(g);
    const dn::SdfFrame f = dn::sdfPartFrame(t, {0}, ON_3dVector(0, 0, 1));
    CHECK(f.lines.size() == 12);
    const ON_BoundingBox b = boxOf(f.lines);
    CHECK(near(b.m_min.x, -2, 1e-6) && near(b.m_max.x, 12, 1e-9) && near(b.m_min.y, 3, 1e-6) && near(b.m_max.y, 7, 1e-6));
    dn::SdfNode row = part(dn::SdfShape::Box, ON_3dVector(2, 2, 2), ON_Xform::TranslationTransformation(0, -20, 0));
    dn::SdfModifier rep;
    rep.kind = dn::SdfModKind::Repeat;
    rep.a = 5, rep.count = 3, rep.axis = 0;
    row.mods.push_back(rep);
    t.root.children.push_back(row);
    const dn::SdfFrame copies = dn::sdfPartFrame(t, {1}, ON_3dVector(0, 0, 1));
    CHECK(copies.lines.size() == 36 && near(boxOf(copies.lines).m_max.x, 11, 1e-9));
    // A face of the copy nearest the point.
    const dn::SdfFrame last = dn::sdfFaceFrame(t, {1}, 4, ON_3dVector(0, 0, 1), P(10.2, -20, 1));
    CHECK(last.lines.size() == 1 && near(boxOf(last.lines).m_min.x, 9, 1e-9));
}

// SDFPushPull: the hovered face is its rectangle; while dragging the frame is the moved face (the primitive pushed as far as
// the drag), steady each move; SDFEdit: the hovered part's wireframe, and while the gumball moves the chosen part, its
// wireframe where it is going. No mesh tint anywhere.
TEST(sdfcue_drag_ghost_is_moved_primitive)
{
    dn::Document doc;
    const dn::ObjectId id = doc.add(dn::sdfObjectMesh(recording(), ON_Xform::IdentityTransformation));
    dn::CommandRunner run(doc);
    run.start("SDFPushPull");
    const ON_Line side(P(100, 3, 2), P(0, 3, 2));
    run.setCursorRay(side, pixel(0.1));
    dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.fills.size() == 1 && pv.meshes.empty());
    if (pv.fills.size() == 1) {
        const ON_BoundingBox b = boxOf(pv.fills[0]);
        CHECK(near(b.m_min.x, 15, 1e-9) && near(b.m_max.x, 15, 1e-9) && near(b.m_min.y, -15, 1e-9) && near(b.m_max.z, 15, 1e-9));
    }
    auto drag = [&](int phase, const ON_Line& ray) {
        run.setCursorRay(ray, pixel(0.1));
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = phase;
        in.point = P(0, 0, 0);
        run.input(in);
    };
    drag(0, side);
    for (double x : {17.0, 19.0, 21.5}) {
        drag(1, ON_Line(P(x, -100, 2), P(x, 100, 2)));
        pv = run.preview(ON_3dPoint::UnsetPoint);
        CHECK(pv.fills.size() == 1 && pv.meshes.empty());
        if (pv.fills.size() != 1) continue;
        // The ghost is the pushed box's +x face: at x, the same 30 x 30.
        const ON_BoundingBox b = boxOf(pv.fills[0]);
        CHECK(near(b.m_min.x, x, 1e-6) && near(b.m_max.x, x, 1e-6) && near(b.m_max.y - b.m_min.y, 30, 1e-9));
        dn::SdfTree want = recording();
        dn::sdfPushPull(want, {0}, 0, x - 15);
        const dn::SdfFrame f = dn::sdfFaceFrame(want, {0}, 0, ON_3dVector(1, 0, 0));
        CHECK(f.fill.size() == 1 && boxOf(f.fill).m_min.DistanceTo(b.m_min) < 1e-6 && boxOf(f.fill).m_max.DistanceTo(b.m_max) < 1e-6);
    }
    drag(2, ON_Line(P(21.5, -100, 2), P(21.5, 100, 2)));
    run.input(dn::Input::enter());

    // SDFEdit: the ball hovered shows its wireframe (no tinted mesh); the box (pushed to x 21.5 above) chosen and moved 3
    // along x live.
    doc.setSelection({id});
    run.start("SDFEdit");
    run.typed("Part=1");  // the ball chosen too: only its cue shows
    run.setCursorRay(ON_Line(P(-24, -100, -4), P(-24, 0, -4)), pixel(0.1));
    pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.meshes.empty() && !pv.marks.empty() && pv.labels.size() == 1);
    if (!pv.labels.empty()) CHECK(pv.labels[0].second.find("Sphere") != std::string::npos);
    const ON_BoundingBox ballBox = marksBox(pv);
    CHECK(ballBox.IsValid() && near(ballBox.m_min.x, -24 - 16.5, 0.2) && ballBox.m_max.x < -7);
    run.typed("Part=0");
    run.typed("~Move=3,0,0");
    run.setCursorRay(ON_Line(P(100, 100, 100), P(99, 99, 99)), pixel(0.1));
    pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.meshes.empty() && !pv.marks.empty());
    const ON_BoundingBox ghost = marksBox(pv);
    CHECK(near(ghost.m_min.x, -12, 1e-6) && near(ghost.m_max.x, 24.5, 1e-6) && near(ghost.m_max.z, 15, 1e-6));
    run.typed("Move=3,0,0");
    run.input(dn::Input::enter());
}

// Timings: hover on one face, the view turning, a drag's move, on the recording's object and on twenty parts.
TEST(sdfcue_timings)
{
    for (int k = 0; k < 2; ++k) {
        dn::SdfTree t;
        if (k == 0) {
            t = recording();
        } else {
            for (int i = 0; i < 20; ++i) {
                dn::SdfNode n = i % 2 ? part(dn::SdfShape::Sphere, ON_3dVector(5, 5, 5), ON_Xform::TranslationTransformation(i * 7.0, 0, 3))
                                      : part(dn::SdfShape::Box, ON_3dVector(8, 8, 8), ON_Xform::TranslationTransformation(i * 7.0, 0, 0));
                n.blend = i ? 1.5 : 0;
                t.root.children.push_back(n);
            }
        }
        dn::Document doc;
        const dn::ObjectId id = doc.add(dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation));
        // A cue worked out from nothing (no cache): a face and a part's wireframe with their hidden stretches.
        double fresh = 0;
        {
            const auto o = dn::sdfOf(*doc.find(id)->geometry);
            auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 10; ++i) {
                dn::SdfCueCache c;
                c.face(doc, id, *o, {0}, 4, P(0, 0, 15), ON_3dVector(0.3, -1, 0.8));
                c.part(doc, id, *o, {1}, P(0, 0, 15), ON_3dVector(0.3, -1, 0.8));
            }
            fresh = ms(t0) / 10;
        }
        dn::CommandRunner run(doc);
        run.start("SDFPushPull");
        const ON_Line top = k ? ON_Line(P(28, 1, 100), P(28, 1, 0)) : ON_Line(P(5, 5, 100), P(5, 5, 0));
        auto t0 = std::chrono::steady_clock::now();
        const int n = 30;
        int shown = 0;  // previews that showed a cue
        for (int i = 0; i < n; ++i) {
            run.setCursorRay(ON_Line(top.from + ON_3dVector(0.05 * i, 0, 0), top.to + ON_3dVector(0.05 * i, 0, 0)), pixel(0.1));
            shown += !run.preview(ON_3dPoint::UnsetPoint).marks.empty();
        }
        const double hover = ms(t0) / n;
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) {
            const double a = (3.0 * i) * ON_PI / 180.0;
            const ON_3dVector d(0.3 * std::sin(a), 0.3 * std::cos(a), -1);
            run.setCursorRay(ON_Line(top.to - 100 * d, top.to), pixel(0.1));
            shown += !run.preview(ON_3dPoint::UnsetPoint).marks.empty();
        }
        const double turning = ms(t0) / n;
        run.input(dn::Input::enter());
        // SDFEdit: hovering parts, and the gumball's live move of the chosen part (meshing coarsely, as before).
        doc.setSelection({id});
        run.start("SDFEdit");
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) {
            run.setCursorRay(ON_Line(top.from + ON_3dVector(0.4 * i, 0, 0), top.to + ON_3dVector(0.4 * i, 0, 0)), pixel(0.1));
            shown += !run.preview(ON_3dPoint::UnsetPoint).marks.empty();
        }
        const double partHover = ms(t0) / n;
        const int moves = 5;
        double meshing = 0, cue = 0;
        for (int i = 1; i <= moves; ++i) {
            t0 = std::chrono::steady_clock::now();
            run.typed("~Move=" + std::to_string(0.5 * i) + ",0,0");
            meshing += ms(t0);
            t0 = std::chrono::steady_clock::now();
            shown += !run.preview(ON_3dPoint::UnsetPoint).marks.empty();
            cue += ms(t0);
        }
        run.typed("Move=2.5,0,0");
        run.input(dn::Input::enter());
        std::printf("  SDF-CUE %s: face hover %.2f ms, view turning %.2f ms, part hover %.2f ms, gumball move: mesh %.1f ms + cue %.2f ms; uncached face + part cue %.2f ms\n",
                    k ? "20 parts" : "box + ball", hover, turning, partHover, meshing / moves, cue / moves, fresh);
        CHECK(shown == 3 * n + moves);
        CHECK(hover < 30 && turning < 30 && partHover < 40 && cue / moves < 30);
    }
}

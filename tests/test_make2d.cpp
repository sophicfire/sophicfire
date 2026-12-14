// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Make2D (docs/commands/make2d.md, section 5).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Make2D.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::shared_ptr<const ON_Geometry> box(double x0, double y0, double z0, double s)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x0 + s, y0, z0), P(x0 + s, y0 + s, z0), P(x0, y0 + s, z0),
                       P(x0, y0, z0 + s), P(x0 + s, y0, z0 + s), P(x0 + s, y0 + s, z0 + s), P(x0, y0 + s, z0 + s)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}
double length(const ON_Curve& c)
{
    double l = 0;
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= 200; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 200.0));
        l += p.DistanceTo(prev);
        prev = p;
    }
    return l;
}
double total(const std::vector<std::unique_ptr<ON_Curve>>& v)
{
    double t = 0;
    for (const auto& c : v) t += length(*c);
    return t;
}
void dump(const char* what, const dn::Make2DResult& r)
{
    std::printf("%s: %zu visible (%.3f long), %zu hidden (%.3f)\n", what, r.visible.size(), total(r.visible), r.hidden.size(), total(r.hidden));
}
dn::Make2DView perspectiveFrom(const ON_3dPoint& eye, const ON_3dPoint& target)
{
    dn::Make2DView v;
    v.name = "Perspective";
    v.perspective = true;
    v.eye = eye;
    v.forward = target - eye;
    v.forward.Unitize();
    v.right = ON_CrossProduct(v.forward, ON_3dVector::ZAxis);
    v.right.Unitize();
    v.up = ON_CrossProduct(v.right, v.forward);
    return v;
}
}  // namespace

TEST(make2d_box)
{
    const auto b = box(0, 0, 0, 10);
    // 1: Top: a 10 x 10 square, four lines (the bottom edges lie under the top ones; the upright ones are points).
    auto top = dn::make2D({b}, dn::Make2DView::standard("Top"), {}, 0.001);
    dump("box top", top);
    CHECK(top.visible.size() == 4 && std::abs(total(top.visible) - 40) < 1e-6 && top.hidden.empty());
    CHECK(std::abs(top.box.m_max.x - top.box.m_min.x - 10) < 1e-9 && std::abs(top.box.m_max.z) < 1e-12);
    // 2, 3: from a corner, above: nine edges seen, three hidden.
    const auto pv = perspectiveFrom(P(40, -30, 35), P(5, 5, 5));
    auto persp = dn::make2D({b}, pv, {}, 0.001);
    dump("box perspective", persp);
    CHECK(persp.visible.size() == 9 && persp.hidden.empty());
    dn::Make2DOptions withHidden;
    withHidden.hidden = true;
    auto both = dn::make2D({b}, pv, withHidden, 0.001);
    dump("box perspective with hidden", both);
    CHECK(both.visible.size() == 9 && both.hidden.size() == 3);
}

TEST(make2d_cylinder_sphere)
{
    // 4: a cylinder (axis z, radius 5, height 10) from the front: two upright outlines and two level lines.
    ON_Cylinder cyl(ON_Circle(P(0, 0), 5), 10);
    const std::shared_ptr<const ON_Geometry> c(ON_BrepCylinder(cyl, true, true));
    auto front = dn::make2D({c}, dn::Make2DView::standard("Front"), {}, 0.001);
    dump("cylinder front", front);
    CHECK(front.visible.size() == 4 && std::abs(total(front.visible) - 40) < 0.05);
    // 5: a sphere: a circle, from any side.
    const std::shared_ptr<const ON_Geometry> s(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    for (const char* name : {"Top", "Front", "Right"}) {
        auto r = dn::make2D({s}, dn::Make2DView::standard(name), {}, 0.001);
        dump(name, r);
        CHECK(std::abs(total(r.visible) - 2 * ON_PI * 5) < 0.05);
    }
    auto ps = dn::make2D({s}, perspectiveFrom(P(30, -40, 20), P(0, 0, 0)), {}, 0.001);
    dump("sphere perspective", ps);
    CHECK(!ps.visible.empty());
}

TEST(make2d_hiding_and_tangents)
{
    // 6: a box in front of another (seen from the front) hides part of its edges: they break there.
    const auto back = box(0, 10, 0, 10), front = box(5, 0, 0, 4);
    auto r = dn::make2D({back, front}, dn::Make2DView::standard("Front"), {}, 0.001);
    dump("two boxes front", r);
    // The back box's bottom edge (0..10 at z=0) is broken by the front box (5..9): visible 0..5 and 9..10.
    double bottom = 0;
    for (const auto& cv : r.visible)
        if (std::abs(cv->PointAtStart().y) < 1e-6 && std::abs(cv->PointAtEnd().y) < 1e-6) bottom += length(*cv);
    CHECK(std::abs(bottom - 10) < 0.05);  // 0..5, 5..9 (the front box's own), 9..10
    // 7: a filleted edge: with Tangents=No its tangent edges are left out.
    ON_Cylinder cyl(ON_Circle(P(0, 0), 5), 10);
    const std::shared_ptr<const ON_Geometry> c(ON_BrepCylinder(cyl, true, true));
    dn::Make2DOptions noTangents;
    noTangents.tangents = false;
    auto a = dn::make2D({c}, dn::Make2DView::standard("Front"), {}, 0.001);
    auto b = dn::make2D({c}, dn::Make2DView::standard("Front"), noTangents, 0.001);
    CHECK(a.visible.size() == b.visible.size());  // a cylinder's edges are not tangent ones: nothing lost
}

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include <filesystem>

TEST(make2d_tangent_edges)
{
    // 7: a box with one edge filleted: two tangent edges where the round meets the flat faces; Tangents=No drops them.
    const auto b = box(0, 0, 0, 10);
    const ON_Brep* brep = ON_Brep::Cast(b.get());
    int edge = -1;
    for (int i = 0; i < brep->m_E.Count(); ++i) {
        const ON_3dPoint a = brep->m_E[i].PointAtStart(), z = brep->m_E[i].PointAtEnd();
        if (std::abs(a.x - 10) < 1e-9 && std::abs(z.x - 10) < 1e-9 && std::abs(a.y - 10) < 1e-9 && std::abs(z.y - 10) < 1e-9) edge = i;
    }
    CHECK(edge >= 0);
    const auto f = dn::filletEdges(*brep, {edge}, 2, 0.001);
    CHECK(f.brep != nullptr);
    if (!f.brep) return;
    const std::shared_ptr<const ON_Geometry> rounded(f.brep->Duplicate());
    const auto pv = perspectiveFrom(P(40, -30, 35), P(5, 5, 5));
    dn::Make2DOptions no;
    no.tangents = false;
    auto with = dn::make2D({rounded}, pv, {}, 0.001), without = dn::make2D({rounded}, pv, no, 0.001);
    dump("rounded with tangents", with);
    dump("rounded without", without);
    CHECK(total(without.visible) < total(with.visible) - 5);
}

TEST(make2d_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    run.setViewLookup([](const std::string& name) -> std::optional<dn::Make2DView> {
        return dn::Make2DView::standard(name.empty() ? "Top" : name);
    });
    const auto boxShape = box(0, 0, 0, 10);
    const auto id = doc.add(*boxShape);
    doc.setSelection({id});
    run.typed("Make2D");
    CHECK(run.active() && run.prompt().options.size() == 4 && run.prompt().options[3].value == "No");
    run.typed("");
    // 1: four lines, on Make2D::Top::Visible, to the right of the box, flat.
    std::vector<const dn::Object*> made;
    for (const auto& o : doc.objects())
        if (o.id != id) made.push_back(&o);
    CHECK(made.size() == 4);
    const auto& layers = doc.layers();
    bool layered = !made.empty();
    for (const auto* o : made) {
        const dn::Layer& l = layers[size_t(o->layer)];
        layered = layered && l.name == "Visible" && l.parent >= 0 && layers[size_t(l.parent)].name == "Top" &&
                  layers[size_t(layers[size_t(l.parent)].parent)].name == "Make2D";
        const ON_BoundingBox bb = o->geometry->BoundingBox();
        layered = layered && bb.m_min.x > 10 && std::abs(bb.m_max.z) < 1e-9;
    }
    CHECK(layered);
    const dn::ObjectId firstDrawingLast = made.empty() ? 0 : made.back()->id;
    CHECK(doc.find(id) && ON_Brep::Cast(doc.find(id)->geometry.get()));  // 9: the box is left as it was
    // 8: four views: Top, Front, Right and Perspective layers.
    doc.setSelection({id});
    run.typed("Make2D");
    run.typed("View");
    CHECK(run.prompt().options[0].value == "FourViews");
    run.typed("");
    int views = 0;
    for (const auto& l : layers)
        if (l.parent >= 0 && layers[size_t(l.parent)].name == "Make2D") ++views;
    CHECK(views == 4);
    // Front lies under Top, Right beside Front.
    auto boxOn = [&](const char* view) {
        ON_BoundingBox bb;
        for (const auto& o : doc.objects()) {
            const dn::Layer& l = layers[size_t(o.layer)];
            if (l.parent >= 0 && layers[size_t(l.parent)].name == view && o.id > firstDrawingLast) o.geometry->GetBoundingBox(bb, true);
        }
        return bb;
    };
    const ON_BoundingBox top = boxOn("Top"), front = boxOn("Front"), right = boxOn("Right");
    CHECK(top.IsValid() && front.IsValid() && right.IsValid());
    CHECK(front.m_max.y < top.m_min.y && std::abs(front.m_min.x - top.m_min.x) < 1e-6);
    CHECK(right.m_min.x > front.m_max.x && std::abs(right.m_min.y - front.m_min.y) < 1e-6);
    // 9: one undo takes the drawing away.
    const size_t before = doc.objects().size();
    run.typed("Undo");
    CHECK(doc.objects().size() < before);
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
    // 10: saved and read back: plain curves on the same layers.
    doc.setSelection({id});
    run.typed("Make2D");
    run.typed("View");  // back to the current view
    run.typed("");
    const char* keep = std::getenv("DNURBS_MAKE2D_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_make2d.3dm").string();
    CHECK(dn::write3dm(doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    int curves = 0;
    for (const auto& o : back.objects())
        if (ON_Curve::Cast(o.geometry.get()) && back.layers()[size_t(o.layer)].name == "Visible") ++curves;
    CHECK(curves == 4);
    if (!keep) std::filesystem::remove(file);
}

TEST(make2d_structure_lines)
{
    // testfiles/标注/20261110-225114: a wavy surface drawn with its structure lines when asked.
    ON_NurbsSurface ns(3, false, 4, 4, 6, 6);
    ns.MakeClampedUniformKnotVector(0, 1.0);
    ns.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j) ns.SetCV(i, j, P(i * 4, j * 4, ((i + j) % 2) * 3.0));
    const std::shared_ptr<const ON_Geometry> g(ns.BrepForm());
    dn::Make2DOptions plain, with;
    with.structure = true;
    const auto pv = perspectiveFrom(P(60, -50, 50), P(10, 10, 0));
    auto a = dn::make2D({g}, pv, plain, 0.001), s2 = dn::make2D({g}, pv, with, 0.001);
    dump("wavy plain", a);
    dump("wavy with structure lines", s2);
    // Two interior knots each way: four structure lines more (some may be cut where the waves hide them).
    CHECK(s2.visible.size() >= a.visible.size() + 4);
    // From the top, nothing hides anything: the structure lines come out whole.
    auto top = dn::make2D({g}, dn::Make2DView::standard("Top"), with, 0.001);
    auto topPlain = dn::make2D({g}, dn::Make2DView::standard("Top"), plain, 0.001);
    CHECK(top.visible.size() == topPlain.visible.size() + 4);
    CHECK(std::abs(total(top.visible) - total(topPlain.visible) - 4 * 20) < 0.5);
}

TEST(make2d_structure_lines_stop_at_the_outline)
{
    // testfiles/标注/20261110-225952: a sphere's structure lines going round the back stop at its outline (no tails
    // past it).
    const std::shared_ptr<const ON_Geometry> s(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 10)));
    dn::Make2DOptions with;
    with.structure = true;
    const auto pv = perspectiveFrom(P(60, -80, 50), P(0, 0, 0));
    auto r = dn::make2D({s}, pv, with, 0.001);
    dump("sphere structure", r);
    // The outline: the longest piece, a closed curve; every other point lies inside it (within the drawing's
    // tolerance).
    CHECK(!r.visible.empty());
    if (r.visible.empty()) return;
    const ON_Curve& outline = *r.visible.front();
    ON_BoundingBox ob = outline.BoundingBox();
    const ON_3dPoint c = ob.Center();
    const double rx = (ob.m_max.x - ob.m_min.x) / 2, ry = (ob.m_max.y - ob.m_min.y) / 2;
    double worst = 0;
    for (size_t i = 1; i < r.visible.size(); ++i)
        for (int k = 0; k <= 50; ++k) {
            const ON_3dPoint p = r.visible[i]->PointAt(r.visible[i]->Domain().ParameterAt(k / 50.0));
            const double e = std::hypot((p.x - c.x) / rx, (p.y - c.y) / ry);  // about 1 on the outline
            worst = std::max(worst, e);
        }
    std::printf("  furthest out: %.4f of the outline\n", worst);
    CHECK(worst < 1.003);
}

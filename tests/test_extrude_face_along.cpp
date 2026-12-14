// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtrudeSrf face AlongCurve (docs/commands/extrude_face_along_curve.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b) { return std::abs(a - b) < 3e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box(double x0)
{
    ON_3dPoint c[8] = {P(x0, 0, 0), P(x0 + 10, 0, 0), P(x0 + 10, 10, 0), P(x0, 10, 0), P(x0, 0, 2), P(x0 + 10, 0, 2), P(x0 + 10, 10, 2), P(x0, 10, 2)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int top(const ON_Brep& b)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (b.m_F[f].BoundingBox().m_min.z > 2 - 1e-6) return f;
    return -1;
}
ON_BoundingBox meshBox(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(ON_3dPoint(v), true);
    return bb;
}
const ON_Brep* brep(dn::Document& doc, dn::ObjectId id) { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
}  // namespace

TEST(extrude_face_along_line_and_arc)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto a = doc.add(*box(0));
    const auto b = doc.add(*box(20));
    const auto line = doc.add(ON_LineCurve(P(0, 0, 0), P(3, 0, 5)));
    // 1: one face along a slanting line: a leaning prism, 500.
    CHECK(run.start("ExtrudeSrf", "face AlongCurve"));
    run.input(dn::Input::pickedFace(a, top(*brep(doc, a)), P(5, 5, 2)));
    run.input(dn::Input::enter());
    CHECK(run.active() && run.prompt().pickCurve);
    CHECK(!run.preview(P(0, 0)).curves.empty());  // the face picked stays highlighted
    run.input(dn::Input::pickedCurve(line, P(0.5, 0, 0.8)));
    CHECK(!run.active() && doc.objects().size() == 4);
    const ON_Brep* r = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(r && r->IsSolid() && near(dn::meshVolume(*r), 500));
    // 5: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 3);
    // 3: two faces at once along an arc: two closed solids.
    ON_Arc arc(P(0, 0, 0), P(2, 0, 3), P(0, 0, 6));
    const auto path = doc.add(ON_ArcCurve(arc));
    CHECK(run.start("ExtrudeSrf", "face AlongCurve"));
    run.input(dn::Input::pickedFace(a, top(*brep(doc, a)), P(5, 5, 2)));
    run.input(dn::Input::pickedFace(b, top(*brep(doc, b)), P(25, 5, 2)));
    run.input(dn::Input::enter());
    run.input(dn::Input::pickedCurve(path, P(2, 0, 3)));
    CHECK(!run.active() && doc.objects().size() == 6 && doc.selected().size() == 2);
    for (dn::ObjectId id : doc.selected()) CHECK(brep(doc, id)->IsSolid());
    run.typed("Undo");
    // 4: Solid=No: only the side faces, open.
    CHECK(run.start("ExtrudeSrf", "face AlongCurve"));
    run.input(dn::Input::pickedFace(a, top(*brep(doc, a)), P(5, 5, 2)));
    run.input(dn::Input::enter());
    run.typed("Solid");
    run.input(dn::Input::pickedCurve(line, P(1.5, 0, 2.5)));
    const ON_Brep* open = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(open && !open->IsSolid() && open->m_F.Count() == 4);
    run.typed("Undo");
    // Markup 20261111-164411: the path clicked near its end runs from there. The line (0,0,0)-(3,0,5) clicked near
    // (3,0,5): the face moves by (-3,0,-5), down; clicked near (0,0,0) it moves up.
    CHECK(run.start("ExtrudeSrf", "face AlongCurve"));
    run.input(dn::Input::pickedFace(a, top(*brep(doc, a)), P(5, 5, 2)));
    run.input(dn::Input::enter());
    run.input(dn::Input::pickedCurve(line, P(2.8, 0, 4.7)));
    const ON_Brep* down = ON_Brep::Cast(doc.objects().back().geometry.get());
    const ON_BoundingBox bd = meshBox(*down);
    CHECK(bd.m_min.z < -2.9 && bd.m_max.z < 2.1);  // (Solid=No is still on from above: only the sides)
    run.typed("Undo");
    CHECK(run.start("ExtrudeSrf", "face AlongCurve"));
    run.input(dn::Input::pickedFace(a, top(*brep(doc, a)), P(5, 5, 2)));
    run.input(dn::Input::enter());
    run.input(dn::Input::pickedCurve(line, P(0.2, 0, 0.3)));
    const ON_Brep* up = ON_Brep::Cast(doc.objects().back().geometry.get());
    const ON_BoundingBox bu = meshBox(*up);
    CHECK(bu.m_min.z > 1.9 && bu.m_max.z > 6.9);
    run.typed("Undo");
    run.start("ExtrudeSrf", "face AlongCurve");
    run.input(dn::Input::pickedFace(a, top(*brep(doc, a)), P(5, 5, 2)));
    run.input(dn::Input::enter());
    run.typed("Solid");  // back to Yes for the next tests
    run.input(dn::Input::escape());
}

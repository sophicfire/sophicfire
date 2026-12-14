// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtrudeSrf face ToBoundary (docs/commands/extrude_face_to_boundary.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ExtrudeSrf.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b) { return std::abs(a - b) < 3e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x0 + sx, y0, z0), P(x0 + sx, y0 + sy, z0), P(x0, y0 + sy, z0),
                       P(x0, y0, z0 + sz), P(x0 + sx, y0, z0 + sz), P(x0 + sx, y0 + sy, z0 + sz), P(x0, y0 + sy, z0 + sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// A surface through four corners (straight lines both ways; flat when they lie in a plane).
std::unique_ptr<ON_Brep> patch(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->m_knot[0][0] = 0, s->m_knot[0][1] = 1, s->m_knot[1][0] = 0, s->m_knot[1][1] = 1;
    s->SetCV(0, 0, a);
    s->SetCV(1, 0, b);
    s->SetCV(1, 1, c);
    s->SetCV(0, 1, d);
    auto br = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    br->Create(srf);
    return br;
}
int faceAt(const ON_Brep& b, double z)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BoundingBox bb = b.m_F[f].BoundingBox();
        if (std::abs(bb.m_min.z - z) < 1e-6 && std::abs(bb.m_max.z - z) < 1e-6) return f;
    }
    return -1;
}
std::unique_ptr<ON_Brep> face(const ON_Brep& b, int f) { return std::unique_ptr<ON_Brep>(b.DuplicateFace(f, false)); }
double fineVolume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.0005;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}
}  // namespace

TEST(extrude_to_boundary_slope_and_twist)
{
    auto b = box(0, 0, 0, 10, 10, 2);
    auto top = face(*b, faceAt(*b, 2));
    // 1: up to a sloping plane, z 6 at x = 0 to 10 at x = 10 (bigger than the face): 600.
    auto slope = patch(P(-2, -2, 5.2), P(12, -2, 10.8), P(12, 12, 10.8), P(-2, 12, 5.2));
    std::string why;
    auto r = dn::extrudeToBoundary(*top, *slope, tol, why);
    CHECK(r && r->IsSolid() && near(fineVolume(*r), 600));
    // 2: up to a twisted surface z = 6 + 0.04 x y over the face (corners 6, 6, 10, 6): mean height above z 2 is 5.
    auto twist = patch(P(0, 0, 6), P(10, 0, 6), P(10, 10, 10), P(0, 10, 6));
    std::string w2;
    auto t = dn::extrudeToBoundary(*top, *twist, tol, w2);
    CHECK(t && t->IsSolid() && near(fineVolume(*t), 500));
}

TEST(extrude_to_boundary_other_cases)
{
    auto b = box(0, 0, 0, 10, 10, 2);
    auto top = face(*b, faceAt(*b, 2));
    // 3: a boundary covering half the face: refused.
    auto half = patch(P(-2, -2, 8), P(5, -2, 8), P(5, 12, 8), P(-2, 12, 8));
    std::string why;
    CHECK(!dn::extrudeToBoundary(*top, *half, tol, why) && !why.empty());
    // 4: the bottom face, with a plane below it at z = -3: it grows down, 300.
    auto bottom = face(*b, faceAt(*b, 0));
    auto below = patch(P(-2, -2, -3), P(12, -2, -3), P(12, 12, -3), P(-2, 12, -3));
    std::string w4;
    auto d = dn::extrudeToBoundary(*bottom, *below, tol, w4);
    CHECK(d && d->IsSolid() && near(fineVolume(*d), 300));
    // 5: a solid hanging above (its underside at z 7): up to it, 500.
    auto block = box(-5, -5, 7, 20, 20, 3);
    std::string w5;
    auto s = dn::extrudeToBoundary(*top, *block, tol, w5);
    CHECK(s && s->IsSolid() && near(fineVolume(*s), 500));
}

TEST(extrude_to_boundary_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto a = doc.add(*box(0, 0, 0, 10, 10, 2));
    const auto c = doc.add(*box(20, 0, 0, 10, 10, 2));
    const auto roof = doc.add(*patch(P(-2, -2, 5.2), P(32, -2, 10.8 + 0.4 * 20), P(32, 12, 10.8 + 0.4 * 20), P(-2, 12, 5.2)));
    const ON_Brep* ab = ON_Brep::Cast(doc.find(a)->geometry.get());
    const ON_Brep* cb = ON_Brep::Cast(doc.find(c)->geometry.get());
    // 6: two faces at once, one new solid each; the boxes stay as they were.
    CHECK(run.start("ExtrudeSrf", "face ToBoundary"));
    run.input(dn::Input::pickedFace(a, faceAt(*ab, 2), P(5, 5, 2)));
    run.input(dn::Input::pickedFace(c, faceAt(*cb, 2), P(25, 5, 2)));
    run.input(dn::Input::enter());
    CHECK(run.active() && run.prompt().selectObjects);
    CHECK(!run.preview(P(0, 0)).curves.empty());  // the faces picked stay highlighted
    doc.select(roof);
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 5 && doc.selected().size() == 2);
    // 7: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 3);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BlendSrf (docs/commands/blend_srf.md, section 5).
#include <cmath>
#include <string>

#include "core/BlendSrf.h"
#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
const double kTol = 0.001;

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    void pick(dn::ObjectId id, int e) { run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint)); }
};

std::unique_ptr<ON_Brep> surfaceFrom(ON_NurbsSurface* s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}
// A flat strip, x from x0 to x1, y from 0 to 10, at height z.
std::unique_ptr<ON_Brep> strip(double x0, double x1, double z)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    for (int i = 0; i < 2; ++i) s->SetKnot(0, i, double(i)), s->SetKnot(1, i, double(i));
    s->SetCV(0, 0, P(x0, 0, z));
    s->SetCV(1, 0, P(x1, 0, z));
    s->SetCV(0, 1, P(x0, 10, z));
    s->SetCV(1, 1, P(x1, 10, z));
    return surfaceFrom(s);
}
// A bumpy cubic patch, x from x0, its height depending on x and y.
std::unique_ptr<ON_Brep> bumpy(double x0, int nu, int nv, double phase, double sign)
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j)
            s->SetCV(i, j, P(x0 + sign * i, 1.5 * j, 0.5 * std::sin(0.9 * i + 0.8 * j + phase)));
    return surfaceFrom(s);
}
// The edge lying along x = x (a constant), whole.
int edgeAtX(const ON_Brep& b, double x)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (near(b.m_E[i].PointAtStart().x, x, 1e-6) && near(b.m_E[i].PointAtEnd().x, x, 1e-6)) return i;
    return -1;
}
// The blend's two boundary edges (along the first direction): each must lie on the matching side's edge.
const ON_NurbsSurface* nurbs(const ON_Brep& b) { return ON_NurbsSurface::Cast(b.m_F[0].SurfaceOf()); }

ON_3dPoint closestOnEdge(const ON_BrepEdge& e, const ON_3dPoint& p) { return e.PointAt(dn::closestParameter(e, p)); }
double boundaryGap(const ON_NurbsSurface& s, double v, const ON_BrepEdge& e)
{
    double worst = 0;
    for (int i = 0; i <= 40; ++i) {
        const ON_3dPoint p = s.PointAt(s.Domain(0).ParameterAt(i / 40.0), v);
        worst = std::max(worst, p.DistanceTo(closestOnEdge(e, p)));
    }
    return worst;
}
// Normals of the blend along a boundary against the source surface's normal at the nearest point: the worst angle
// (degrees), sign ignored.
double normalGap(const ON_NurbsSurface& s, double v, const ON_Surface& src)
{
    double worst = 0;
    for (int i = 0; i <= 24; ++i) {
        const double u = s.Domain(0).ParameterAt((i + 0.5) / 25.0);
        const ON_3dPoint p = s.PointAt(u, v);
        ON_3dVector n = s.NormalAt(u, v);
        double a = 0, c = 0;
        dn::nearestOnSurface(src, p, a, c);
        ON_3dVector m = src.NormalAt(a, c);
        worst = std::max(worst, std::acos(std::min(1.0, std::abs(n * m))) * 180 / kPi);
    }
    return worst;
}
double crossCurvature(const ON_Surface& s, double u, double v, const ON_3dVector& dir)
{
    ON_3dPoint p;
    ON_3dVector Su, Sv, Suu, Suv, Svv;
    s.Ev2Der(u, v, p, Su, Sv, Suu, Suv, Svv);
    const double E = Su * Su, F = Su * Sv, G = Sv * Sv, det = E * G - F * F;
    const double r1 = dir * Su, r2 = dir * Sv;
    const double a = (G * r1 - F * r2) / det, b = (E * r2 - F * r1) / det;
    ON_3dVector n = ON_CrossProduct(Su, Sv);
    n.Unitize();
    return (a * a * Suu + 2 * a * b * Suv + b * b * Svv) * n;
}
}  // namespace

TEST(blendsrf_1_tangent_between_strips)
{
    Session s;
    const auto a = s.doc.add(*strip(0, 10, 0)), b = s.doc.add(*strip(20, 30, 4));
    s.type({"BlendSrf", "Continuity1", "Continuity1", "Continuity2", "Continuity2"});  // Curvature -> Position -> Tangency
    s.pick(a, edgeAtX(*s.brep(a), 10));
    CHECK(s.run.active() && s.run.prompt().pickEdges);
    s.pick(b, edgeAtX(*s.brep(b), 20));
    CHECK(s.run.active() && !s.run.prompt().pickEdges && !s.run.preview(P(0, 0)).shapes.empty());
    s.type({""});
    CHECK(!s.run.active() && s.doc.objects().size() == 3 && s.saidText("control points"));
    const ON_Brep* r = s.brep(s.last());
    CHECK(r->IsValid() && r->IsSurface() && s.doc.selected().size() == 1);
    const auto* n = nurbs(*r);
    CHECK(n && n->Degree(1) == 3);
    const double v0 = n->Domain(1).Min(), v1 = n->Domain(1).Max();
    const ON_BrepEdge& ea = s.brep(a)->m_E[edgeAtX(*s.brep(a), 10)], &eb = s.brep(b)->m_E[edgeAtX(*s.brep(b), 20)];
    CHECK(boundaryGap(*n, v0, ea) < kTol && boundaryGap(*n, v1, eb) < kTol);
    CHECK(normalGap(*n, v0, *s.brep(a)->m_F[0].SurfaceOf()) < 0.05 && normalGap(*n, v1, *s.brep(b)->m_F[0].SurfaceOf()) < 0.05);
    CHECK(near(r->BoundingBox().m_min.x, 10, 1e-3) && near(r->BoundingBox().m_max.x, 20, 1e-3));
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2);
}

TEST(blendsrf_2_3_4_continuity_and_bulge)
{
    const auto a = strip(0, 10, 0), b = strip(20, 30, 4);
    const int ea = edgeAtX(*a, 10), eb = edgeAtX(*b, 20);
    std::string why;
    auto r = dn::blendSurfaces({a.get(), ea, dn::Continuity::Curvature, 1}, {b.get(), eb, dn::Continuity::Curvature, 1}, kTol, why);
    CHECK(r != nullptr);
    if (!r) return;
    const auto* n = nurbs(*r);
    CHECK(n && n->Degree(1) == 5);
    const double u = n->Domain(0).Mid();
    CHECK(near(crossCurvature(*n, u, n->Domain(1).Min(), ON_3dVector::XAxis), 0, 1e-6));  // flat there: curvature zero
    // Position: straight across.
    auto p = dn::blendSurfaces({a.get(), ea, dn::Continuity::Position, 1}, {b.get(), eb, dn::Continuity::Position, 1}, kTol, why);
    CHECK(p && nurbs(*p)->Degree(1) == 1);
    // Bulge: the shape changes, the boundary does not.
    auto t1 = dn::blendSurfaces({a.get(), ea, dn::Continuity::Tangency, 1}, {b.get(), eb, dn::Continuity::Tangency, 1}, kTol, why);
    auto t2 = dn::blendSurfaces({a.get(), ea, dn::Continuity::Tangency, 2}, {b.get(), eb, dn::Continuity::Tangency, 1}, kTol, why);
    CHECK(t1 && t2);
    const auto* n1 = nurbs(*t1), *n2 = nurbs(*t2);
    const double mu = n1->Domain(0).Mid();
    CHECK(n1->PointAt(mu, 0).DistanceTo(n2->PointAt(mu, 0)) < kTol);
    CHECK(n1->PointAt(mu, 0.5).DistanceTo(n2->PointAt(mu, 0.5)) > 0.1);
    CHECK(normalGap(*n2, n2->Domain(1).Min(), *a->m_F[0].SurfaceOf()) < 0.05);
}

TEST(blendsrf_5_free_form)
{
    const auto a = bumpy(0, 7, 8, 0.2, -1), b = bumpy(8, 7, 8, 1.7, 1);
    std::string why;
    const int ea = edgeAtX(*a, 0), eb = edgeAtX(*b, 8);
    CHECK(ea >= 0 && eb >= 0);
    auto r = dn::blendSurfaces({a.get(), ea, dn::Continuity::Curvature, 1}, {b.get(), eb, dn::Continuity::Curvature, 1}, kTol, why);
    CHECK(r != nullptr);
    if (!r) return;
    const auto* n = nurbs(*r);
    CHECK(boundaryGap(*n, n->Domain(1).Min(), a->m_E[ea]) < kTol && boundaryGap(*n, n->Domain(1).Max(), b->m_E[eb]) < kTol);
    CHECK(normalGap(*n, n->Domain(1).Min(), *a->m_F[0].SurfaceOf()) < 0.3);
    CHECK(normalGap(*n, n->Domain(1).Max(), *b->m_F[0].SurfaceOf()) < 0.3);
    // Curvature across at the first edge: the blend's matches the surface's, sampled in the middle.
    const double u = n->Domain(0).Mid(), v = n->Domain(1).Min();
    const ON_3dPoint p = n->PointAt(u, v);
    ON_3dVector across;
    ON_3dPoint q;
    ON_3dVector du, dv;
    n->Ev1Der(u, v, q, du, dv);
    across = dv;
    across.Unitize();
    double sa = 0, sc = 0;
    dn::nearestOnSurface(*a->m_F[0].SurfaceOf(), p, sa, sc);
    const double ka = crossCurvature(*a->m_F[0].SurfaceOf(), sa, sc, -across), kb = crossCurvature(*n, u, v, across);
    CHECK(std::abs(std::abs(ka) - std::abs(kb)) < 0.05 * (0.1 + std::abs(ka)));
}

TEST(blendsrf_10_stays_light_on_a_large_model)
{
    // Two big cubic patches (a hundred units across): the blend breaks at their spans and stays light.
    auto big = [](double x0, double sign, double phase) {
        auto* s = new ON_NurbsSurface(3, false, 4, 4, 8, 8);
        s->MakeClampedUniformKnotVector(0, 1.0);
        s->MakeClampedUniformKnotVector(1, 1.0);
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j) s->SetCV(i, j, P(x0 + sign * i * 18, j * 12, 8 * std::sin(0.9 * i + 0.8 * j + phase)));
        return surfaceFrom(s);
    };
    const auto a = big(0, -1, 0.2), b = big(55, 1, 1.7);
    const int ea = edgeAtX(*a, 0), eb = edgeAtX(*b, 55);
    CHECK(ea >= 0 && eb >= 0);
    std::string why;
    for (auto c : {dn::Continuity::Tangency, dn::Continuity::Curvature}) {
        auto r = dn::blendSurfaces({a.get(), ea, c, 1}, {b.get(), eb, c, 1}, kTol, why);
        CHECK(r != nullptr);
        if (!r) continue;
        const auto* n = nurbs(*r);
        CHECK(n->CVCount(0) == 8);  // the surfaces' own structure
        CHECK(boundaryGap(*n, n->Domain(1).Min(), a->m_E[ea]) < kTol && boundaryGap(*n, n->Domain(1).Max(), b->m_E[eb]) < kTol);
        CHECK(normalGap(*n, n->Domain(1).Min(), *a->m_F[0].SurfaceOf()) < 0.6 && normalGap(*n, n->Domain(1).Max(), *b->m_F[0].SurfaceOf()) < 0.6);
    }
}

TEST(blendsrf_11_shading_follows_s_shaped_free_edges)
{
    // The blend's free edges are S-shaped, with the middle on the chord: the display mesh must still follow them.
    const auto a = strip(0, 10, 0), b = strip(20, 30, 8);
    std::string why;
    auto r = dn::blendSurfaces({a.get(), edgeAtX(*a, 10), dn::Continuity::Tangency, 1}, {b.get(), edgeAtX(*b, 20), dn::Continuity::Tangency, 1}, kTol, why);
    CHECK(r != nullptr);
    if (!r) return;
    const auto set = dn::displaySettings(*r);
    const ON_Mesh m = dn::closedMesh(*r, set);
    const auto* n = nurbs(*r);
    double worst = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dPoint g = (ON_3dPoint(m.Vertex(f.vi[0])) + ON_3dPoint(m.Vertex(f.vi[1])) + ON_3dPoint(m.Vertex(f.vi[2]))) / 3;
        double u = 0, v = 0;
        worst = std::max(worst, dn::nearestOnSurface(*n, g, u, v));
    }
    CHECK(worst < 4 * set.maxDeviation);
    // Structure lines both ways: besides the four edges, some run across the gap's middle.
    int along = 0;
    for (const auto& line : dn::wireframe(*r)) {
        const ON_3dPoint s0 = line.front(), s1 = line.back();
        if (near(s0.x, s1.x, 1e-6) && s0.x > 10.5 && s0.x < 19.5) ++along;
    }
    CHECK(along >= 1);
}

TEST(blendsrf_6_no_twist)
{
    // The second strip's edge runs the other way: the blend must not twist.
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    for (int i = 0; i < 2; ++i) s->SetKnot(0, i, double(i)), s->SetKnot(1, i, double(i));
    s->SetCV(0, 0, P(30, 10, 4));
    s->SetCV(1, 0, P(20, 10, 4));
    s->SetCV(0, 1, P(30, 0, 4));
    s->SetCV(1, 1, P(20, 0, 4));
    const auto b = surfaceFrom(s);
    const auto a = strip(0, 10, 0);
    std::string why;
    auto r = dn::blendSurfaces({a.get(), edgeAtX(*a, 10), dn::Continuity::Position, 1}, {b.get(), edgeAtX(*b, 20), dn::Continuity::Position, 1}, kTol, why);
    CHECK(r != nullptr);
    if (r) {
        // Straight across: each station's two ends have the same y.
        const auto* n = nurbs(*r);
        bool same = true;
        for (int i = 0; i <= 20; ++i) {
            const double u = n->Domain(0).ParameterAt(i / 20.0);
            same = same && near(n->PointAt(u, 0).y, n->PointAt(u, 1).y, 2e-3);
        }
        CHECK(same);
    }
}

namespace {
std::unique_ptr<ON_Brep> tube(double r, double z0, double z1, double startAngle)
{
    std::string why;
    return dn::revolveCurve(ON_LineCurve(P(r * std::cos(startAngle), r * std::sin(startAngle), z0), P(r * std::cos(startAngle), r * std::sin(startAngle), z1)),
                            ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * kPi, 0.001, why);
}
int closedEdgeAt(const ON_Brep& b, double z)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].IsClosed() && near(b.m_E[i].PointAtStart().z, z, 1e-6)) return i;
    return -1;
}
}  // namespace

TEST(blendsrf_7_closed_edges)
{
    const auto a = tube(5, 0, 10, 0), b = tube(8, 20, 30, 1.7);
    std::string why;
    const int ea = closedEdgeAt(*a, 10), eb = closedEdgeAt(*b, 20);
    CHECK(ea >= 0 && eb >= 0);
    auto r = dn::blendSurfaces({a.get(), ea, dn::Continuity::Tangency, 1}, {b.get(), eb, dn::Continuity::Tangency, 1}, kTol, why);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(r->IsValid() && r->IsSurface() && r->m_F[0].IsClosed(0));
    const auto* n = nurbs(*r);
    CHECK(boundaryGap(*n, n->Domain(1).Min(), a->m_E[ea]) < kTol && boundaryGap(*n, n->Domain(1).Max(), b->m_E[eb]) < kTol);
    CHECK(normalGap(*n, n->Domain(1).Min(), *a->m_F[0].SurfaceOf()) < 0.2 && normalGap(*n, n->Domain(1).Max(), *b->m_F[0].SurfaceOf()) < 0.2);
    // No twist: a straight-through ring, each station keeps its angle.
    const double u = n->Domain(0).ParameterAt(0.3);
    const ON_3dPoint p0 = n->PointAt(u, 0), p1 = n->PointAt(u, 1);
    CHECK(std::abs(std::atan2(p0.y, p0.x) - std::atan2(p1.y, p1.x)) < 0.02);
    // Normals across the seam.
    const ON_3dVector n0 = n->NormalAt(n->Domain(0).Min() + 1e-9, 0.5), n1 = n->NormalAt(n->Domain(0).Max() - 1e-9, 0.5);
    CHECK(std::acos(std::min(1.0, std::abs(n0 * n1))) * 180 / kPi < 1);
    // The seam closes, and it meshes without gaps along it.
    int lost = 0;
    const ON_Mesh m = dn::closedMesh(*r, dn::meshQuality(*r, 1), &lost);
    CHECK(m.FaceCount() > 0 && !lost);
}

TEST(blendsrf_8_trimmed_edges)
{
    Session s;
    s.type({"Plane", "0,0", "30,30"});
    const auto plane = s.last();
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(15, 15), ON_3dVector::ZAxis), 6)));
    s.doc.setSelection({plane});
    s.type({"Split"});
    s.doc.setSelection({circle});
    s.type({""});
    dn::ObjectId outer = 0;
    int hole = -1;
    for (const auto& o : s.doc.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && b->m_F.Count() == 1 && b->m_F[0].LoopCount() == 2) {
            outer = o.id;
            for (int i = 0; i < b->m_E.Count(); ++i)
                if (b->m_E[i].IsClosed()) hole = i;
        }
    CHECK(outer != 0 && hole >= 0);
    const auto top = tube(3, 8, 20, 0);
    const auto topId = s.doc.add(*top);
    const int rim = closedEdgeAt(*s.brep(topId), 8);
    // Move the tube over the hole's centre.
    s.doc.setSelection({topId});
    s.type({"Move", "0,0", "15,15"});
    s.doc.clearSelection();
    std::string why;
    auto r = dn::blendSurfaces({s.brep(outer), hole, dn::Continuity::Tangency, 1}, {s.brep(topId), rim, dn::Continuity::Tangency, 1}, kTol, why);
    CHECK(r != nullptr);
    if (!r) return;
    const auto* n = nurbs(*r);
    CHECK(r->IsValid() && boundaryGap(*n, n->Domain(1).Min(), s.brep(outer)->m_E[hole]) < kTol);
    // Leaving the hole's edge: towards the centre of the hole (away from the plate), staying flat at first.
    const double u = n->Domain(0).ParameterAt(0.25);
    ON_3dPoint p;
    ON_3dVector du, dv;
    n->Ev1Der(u, n->Domain(1).Min(), p, du, dv);
    ON_3dVector toCentre = P(15, 15) - ON_3dPoint(p.x, p.y, 0);
    toCentre.Unitize();
    dv.Unitize();
    CHECK(dv * toCentre > 0.999);
}

TEST(blendsrf_9_refusals)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    s.type({"BlendSrf"});
    s.pick(box, 0);
    CHECK(s.run.active() && s.saidText("open edge") && s.run.prompt().pickEdges);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
    s.said.clear();
    const auto a = s.doc.add(*strip(0, 10, 0));
    const auto t = s.doc.add(*tube(5, 0, 10, 0));
    s.type({"BlendSrf"});
    s.pick(a, edgeAtX(*s.brep(a), 10));
    s.pick(a, edgeAtX(*s.brep(a), 10));
    CHECK(s.saidText("different edge") && s.run.active());
    s.said.clear();
    s.pick(t, closedEdgeAt(*s.brep(t), 10));
    CHECK(s.saidText("closed") && s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 3);
}

TEST(blendsrf_12_join_and_mesh)
{
    Session s;
    const auto a = s.doc.add(*strip(0, 10, 0)), b = s.doc.add(*strip(20, 30, 4));
    s.type({"BlendSrf"});
    s.pick(a, edgeAtX(*s.brep(a), 10));
    s.pick(b, edgeAtX(*s.brep(b), 20));
    s.type({""});
    const auto r = s.last();
    const ON_Mesh m = dn::closedMesh(*s.brep(r), dn::meshQuality(*s.brep(r), 1));
    CHECK(m.FaceCount() > 0);
    s.doc.setSelection({a, b, r});
    s.type({"Join"});
    bool one = false;
    for (const auto& o : s.doc.objects())
        if (const auto* br = ON_Brep::Cast(o.geometry.get()); br && br->m_F.Count() == 3) one = br->IsValid();
    CHECK(one);
}

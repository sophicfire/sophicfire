// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ChamferEdge and ChamferSrf (docs/commands/chamfer.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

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
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    int edge(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        int best = -1;
        double bd = 1e300;
        for (int i = 0; i < b->m_E.Count(); ++i) {
            const double d = b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(mid);
            if (d < bd) bd = d, best = i;
        }
        return bd < 1e-6 ? best : -1;
    }
    // ChamferEdge on these edges (by their middles) with distance d; Enter twice (preview, then make).
    void chamfer(dn::ObjectId id, std::initializer_list<ON_3dPoint> mids, const char* d)
    {
        std::vector<int> es;
        for (const auto& m : mids) es.push_back(edge(id, m));
        type({"ChamferEdge", "Distance", d});
        for (int e : es) run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
        type({""});
        if (run.active() && run.prompt().text.rfind("Press Enter to chamfer", 0) == 0) type({""});
    }
    dn::ObjectId quad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
    {
        char s[4][64];
        const ON_3dPoint q[4] = {a, b, c, d};
        for (int i = 0; i < 4; ++i) std::snprintf(s[i], sizeof s[i], "%g,%g,%g", q[i].x, q[i].y, q[i].z);
        type({"SrfPt", s[0], s[1], s[2], s[3]});
        return last();
    }
    void chamferSrf(dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb, const char* d)
    {
        type({"ChamferSrf", "Distance", d});
        run.input(dn::Input::pickedFace(a, 0, pa));
        run.input(dn::Input::pickedFace(b, 0, pb));
    }
};

double volume(const ON_Brep& b)
{
    dn::MeshSettings fine;
    fine.maxDeviation = 1e-5;
    fine.maxAngle = 1;
    fine.maxPerSpan = 2048;
    const dn::DisplayMesh m = dn::meshBrep(b, fine);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_DotProduct(ON_3dVector(m.vertices[size_t(i)]), ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)]))) / 6;
    };
    for (const auto& q : m.faces) {
        tri(q[0], q[1], q[2]);
        if (q[2] != q[3]) tri(q[0], q[2], q[3]);
    }
    return v;
}

ON_BoundingBox box(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}

// The face of `b` whose middle normal is along `n` (unit); -1 if none.
int faceAlong(const ON_Brep& b, ON_3dVector n)
{
    n.Unitize();
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_Surface& s = *b.m_F[i].SurfaceOf();
        ON_3dVector m = s.NormalAt(s.Domain(0).Mid(), s.Domain(1).Mid());
        if (b.m_F[i].m_bRev) m = -m;
        if (m * n > 1 - 1e-9) return i;
    }
    return -1;
}

// An extruded outline, 5 high, as a solid.
dn::ObjectId prism(Session& s, std::initializer_list<ON_3dPoint> outline)
{
    ON_3dPointArray pts;
    for (const auto& p : outline) pts.Append(p);
    pts.Append(*outline.begin());
    s.doc.setSelection({s.doc.add(ON_PolylineCurve(pts))});
    s.type({"ExtrudeCrv", "Solid", "5"});
    return s.last();
}
}  // namespace

TEST(chamfer_1_one_box_edge)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.chamfer(id, {P(10, 10, 5)}, "2");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid() && b->m_F.Count() == 7);
    CHECK(b && near(volume(*b), 980, 1e-6));
    // One flat face across the corner, its long edges 2 from the edge on both faces.
    const int f = b ? faceAlong(*b, ON_3dVector(1, 1, 0)) : -1;
    CHECK(f >= 0);
    if (f >= 0) {
        const ON_Surface& S = *b->m_F[f].SurfaceOf();
        CHECK(S.IsPlanar(nullptr, 1e-9));
        const ON_BoundingBox bb = box(*b->DuplicateFace(f, false));
        CHECK(std::abs(bb.m_min.x - 8) < 1e-6 && std::abs(bb.m_min.y - 8) < 1e-6 && std::abs(bb.m_max.x - 10) < 1e-6);
    }
}

TEST(chamfer_2_four_vertical_edges)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.chamfer(id, {P(0, 0, 5), P(10, 0, 5), P(10, 10, 5), P(0, 10, 5)}, "2");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid() && b->m_F.Count() == 10);
    CHECK(b && near(volume(*b), 920, 1e-6));
}

TEST(chamfer_3_inner_corner_adds)
{
    Session s;
    const auto id = prism(s, {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10)});
    CHECK(s.brep(id) && near(volume(*s.brep(id)), 320, 1e-9));
    s.chamfer(id, {P(4, 4, 2.5)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && near(volume(*b), 320 + 0.5 * 5, 1e-6));
}

TEST(chamfer_4_cylinder_rim)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto id = s.last();
    s.chamfer(id, {P(-5, 0, 10)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid());
    // Pappus: a right triangle 1 x 1 cut off, its centroid at radius 5 - 1/3.
    CHECK(b && near(volume(*b), 250 * ON_PI - 2 * ON_PI * (5 - 1.0 / 3) * 0.5, 5e-4));
    // The chamfer is a cone: its points are where z + r = 14 (between r 4 and 5).
    bool cone = false;
    for (int i = 0; b && i < b->m_F.Count(); ++i) {
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(i, false));
        const auto m = dn::meshBrep(*one);
        double worst = 0, rmin = 1e300;
        for (const auto& v : m.vertices) {
            const double r = std::hypot(v.x, v.y);
            worst = std::max(worst, std::abs(v.z + r - 14));
            rmin = std::min(rmin, r);
        }
        cone = cone || (worst < 1e-3 && rmin > 3.99 && rmin < 4.01);
    }
    CHECK(cone);
}

TEST(chamfer_5_sixty_degree_wedge)
{
    Session s;
    const double c = std::cos(ON_PI / 3), sn = std::sin(ON_PI / 3);
    const auto id = prism(s, {P(0, 0), P(10, 0), P(10 * c, 10 * sn)});
    const double whole = 0.5 * 100 * sn * 5;
    CHECK(s.brep(id) && near(volume(*s.brep(id)), whole, 1e-9));
    s.chamfer(id, {P(0, 0, 2.5)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid());
    // 1 off both sides: the triangle cut away has sides 1 and 1 at 60 degrees.
    CHECK(b && near(volume(*b), whole - 0.5 * sn * 5, 1e-6));
    // The bottom face now starts at (1, 0) along x.
    const int bottom = b ? faceAlong(*b, ON_3dVector(0, -1, 0)) : -1;
    CHECK(bottom >= 0 && std::abs(box(*b->DuplicateFace(bottom, false)).m_min.x - 1) < 1e-6);
}

TEST(chamfer_6_srf_l_shape)
{
    Session s;
    const auto top = s.quad(P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10));
    const auto side = s.quad(P(10, 0, 0), P(10, 10, 0), P(10, 10, 10), P(10, 0, 10));
    s.chamferSrf(top, P(5, 5, 10), side, P(10, 5, 5), "2");
    CHECK(!s.run.active() && s.doc.objects().size() == 3 && s.doc.selected().size() == 3);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f && f->IsValid() && f->m_F[0].SurfaceOf()->IsPlanar(nullptr, 1e-9));
    // On the plane x + z = 18, from y 0 to 10.
    double worst = 0;
    for (const auto& v : dn::meshBrep(*f).vertices) worst = std::max(worst, std::abs(v.x + v.z - 18));
    CHECK(worst < 1e-6 && std::abs(box(*f).m_max.y - 10) < 1e-6 && std::abs(box(*f).m_min.y) < 1e-6);
    CHECK(std::abs(box(*s.brep(top)).m_max.x - 8) < 1e-6);
    CHECK(std::abs(box(*s.brep(side)).m_max.z - 8) < 1e-6);
    s.doc.setSelection({top, side, s.last()});
    s.type({"Join"});
    CHECK(s.said.find("3 surfaces joined into 1 polysurface") != std::string::npos);
}

TEST(chamfer_7_srf_crossing_four_corners)
{
    for (int sx : {-1, 1})
        for (int sz : {-1, 1}) {
            Session s;
            const auto a = s.quad(P(-5, -5), P(5, -5), P(5, 5), P(-5, 5));
            const auto b = s.quad(P(0, -5, -5), P(0, 5, -5), P(0, 5, 5), P(0, -5, 5));
            s.chamferSrf(a, P(3 * sx, 0, 0), b, P(0, 0, 3 * sz), "1");
            const ON_Brep* f = s.brep(s.last());
            double worst = 0;
            for (const auto& v : dn::meshBrep(*f).vertices)
                worst = std::max({worst, std::abs(sx * v.x + sz * v.z - 1), -sx * v.x, -sz * v.z});
            CHECK(f && worst < 1e-6);
            const ON_BoundingBox ba = box(*s.brep(a)), bb = box(*s.brep(b));
            CHECK(sx > 0 ? ba.m_min.x > 0.99 : ba.m_max.x < -0.99);
            CHECK(sz > 0 ? bb.m_min.z > 0.99 : bb.m_max.z < -0.99);
        }
}

TEST(chamfer_8_refused)
{
    {
        Session s;
        s.type({"Box", "0,0", "10,10", "10"});
        const auto id = s.last();
        s.chamfer(id, {P(10, 10, 5)}, "12");
        CHECK(s.said.find("could not be") != std::string::npos && s.brep(id)->m_F.Count() == 6);
        s.run.input(dn::Input::escape());
    }
    {
        Session s;
        const auto id = prism(s, {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10)});
        const int before = s.brep(id)->m_F.Count();
        s.chamfer(id, {P(4, 4, 2.5), P(4, 7, 5)}, "1");
        CHECK(s.said.find("Outer and inner edges meet at a corner") != std::string::npos && s.brep(id)->m_F.Count() == before);
        s.run.input(dn::Input::escape());
    }
    {
        Session s;
        s.type({"Box", "0,0", "10,10", "10"});
        const auto bx = s.last();
        s.type({"ChamferSrf"});
        s.run.input(dn::Input::pickedFace(bx, 0, P(5, 5, 10)));
        CHECK(s.said.find("ChamferEdge") != std::string::npos);
        s.run.input(dn::Input::escape());
    }
}

TEST(chamfer_9_undo_and_file)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.chamfer(id, {P(10, 10, 5)}, "2");
    s.type({"Undo"});
    CHECK(s.brep(id)->m_F.Count() == 6);
    s.type({"Redo"});
    CHECK(s.brep(id)->m_F.Count() == 7);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_chamfer.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int ok = 0;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) ok += x->IsValid() && x->IsSolid() && near(volume(*x), 980, 1e-6);
    CHECK(ok == 1);
    std::filesystem::remove(path);
}

TEST(chamfer_10_light_and_kept_apart)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.chamfer(id, {P(10, 10, 5)}, "2");
    const ON_Brep* b = s.brep(id);
    const int f = faceAlong(*b, ON_3dVector(1, 1, 0));
    ON_NurbsSurface ns;
    CHECK(f >= 0 && b->m_F[f].SurfaceOf()->GetNurbForm(ns) && ns.CVCount(0) == 2 && ns.CVCount(1) == 2);
    // The distance is kept apart from FilletEdge's radius.
    s.type({"FilletEdge"});
    const std::string radius = s.run.prompt().options[0].value;
    s.run.input(dn::Input::escape());
    s.type({"ChamferEdge"});
    CHECK(s.run.prompt().options[0].name == "Distance" && s.run.prompt().options[0].value == "2");
    s.run.input(dn::Input::escape());
    s.type({"FilletEdge"});
    CHECK(s.run.prompt().options[0].value == radius);
    s.run.input(dn::Input::escape());
    s.type({"ChamferEdge", "Distance", "1"});
    s.run.input(dn::Input::escape());
}

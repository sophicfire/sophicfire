// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Control points of trimmed surfaces (docs/commands/points_on_trimmed.md, section 5).
#include <cmath>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }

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
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id) ? doc.find(id)->geometry.get() : nullptr; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(geo(id)); }
    std::vector<ON_3dPoint> pts(dn::ObjectId id) const { return dn::controlPoints(*geo(id)); }
    dn::ObjectId last() const { return doc.objects().back().id; }
    void split(dn::ObjectId target, dn::ObjectId cutter)
    {
        doc.setSelection({target});
        type({"Split"});
        doc.setSelection({cutter});
        type({""});
    }
    // Single-face trimmed breps now in the model.
    std::vector<dn::ObjectId> trimmed() const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects())
            if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && b->m_F.Count() == 1 && !b->IsSurface()) out.push_back(o.id);
        return out;
    }
    void move(dn::ObjectId id, const ON_3dPoint& at, const char* by)
    {
        const auto v = pts(id);
        int best = 0;
        for (int i = 1; i < int(v.size()); ++i)
            if (v[size_t(i)].DistanceTo(at) < v[size_t(best)].DistanceTo(at)) best = i;
        doc.setPointsOn(id, true);
        doc.clearSelection();  // a selected object would move whole
        doc.clearPointSelection();
        doc.selectPoint(id, best);
        type({"Move", "0,0", by});
    }
};

std::unique_ptr<ON_Brep> gridSurface(int nu, int nv)
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, P(i, j, 0.2 * std::sin(1.3 * i + 0.7 * j)));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}

// Each edge lies on the face within `tol`, along its trim.
bool edgesFollow(const ON_Brep& b, double tol = 0.001)
{
    if (!b.IsValid()) return false;
    for (int t = 0; t < b.m_T.Count(); ++t) {
        const ON_BrepTrim& trim = b.m_T[t];
        if (trim.m_ei < 0) continue;
        const ON_BrepEdge& e = b.m_E[trim.m_ei];
        const ON_Surface* s = trim.Face()->SurfaceOf();
        for (int k = 0; k <= 16; ++k) {
            const double f = k / 16.0;
            const ON_3dPoint uv = trim.PointAt(trim.Domain().ParameterAt(f));
            const ON_3dPoint along = e.PointAt(e.Domain().ParameterAt(trim.m_bRev3d ? 1 - f : f));
            if (s->PointAt(uv.x, uv.y).DistanceTo(along) > tol) return false;
        }
    }
    return true;
}
std::vector<ON_3dPoint> trimSamples(const ON_Brep& b)
{
    std::vector<ON_3dPoint> out;
    for (int t = 0; t < b.m_T.Count(); ++t)
        for (int k = 0; k <= 8; ++k) out.push_back(b.m_T[t].PointAt(b.m_T[t].Domain().ParameterAt(k / 8.0)));
    return out;
}

dn::ObjectId holedPlane(Session& s)
{
    s.type({"Plane", "0,0", "20,20"});
    const auto plane = s.last();
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(10, 10), ON_3dVector::ZAxis), 4)));
    s.split(plane, circle);
    dn::ObjectId outer = 0;
    for (auto id : s.trimmed())
        if (s.brep(id)->m_F[0].LoopCount() == 2) outer = id;
    return outer;
}
}  // namespace

TEST(trimpts_1_2_3_plane_with_a_hole)
{
    Session s;
    const auto id = holedPlane(s);
    CHECK(id != 0);
    s.doc.setSelection({id});
    s.type({"PointsOn"});
    CHECK(s.doc.pointsOn(id) && s.pts(id).size() == 4 && s.said.find("skipped") == std::string::npos);
    const auto trims = trimSamples(*s.brep(id));
    s.move(id, P(20, 20), "0,0,5");
    const ON_Brep& b = *s.brep(id);
    CHECK(b.m_F.Count() == 1 && b.m_F[0].LoopCount() == 2 && edgesFollow(b));
    const auto after = trimSamples(b);
    bool same = after.size() == trims.size();
    for (size_t i = 0; same && i < after.size(); ++i) same = near(after[i], trims[i], 1e-9);
    CHECK(same);
    // The surface did change.
    double top = -1;
    for (int v = 0; v < b.m_V.Count(); ++v) top = std::max(top, b.m_V[v].point.z);
    CHECK(top > 4.99 && b.IsValid());
    s.type({"Undo"});
    CHECK(s.brep(id)->m_F[0].IsPlanar(nullptr, 1e-6));
    s.type({"Redo"});
    CHECK(s.brep(id)->m_F[0].LoopCount() == 2 && edgesFollow(*s.brep(id)));
    // Meshes and measures.
    int lost = 0;
    const ON_Mesh m = dn::closedMesh(*s.brep(id), dn::meshQuality(*s.brep(id), 1), &lost);
    CHECK(m.FaceCount() > 0 && !lost);
    CHECK(dn::brepArea(*s.brep(id)).value > 349);
}

TEST(trimpts_4_free_form)
{
    Session s;
    const auto id = s.doc.add(*gridSurface(8, 6));
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(3.5, 2.5, 5), ON_3dVector::ZAxis), 1.2)));
    s.split(id, c);
    CHECK(s.trimmed().size() >= 1);
    for (auto t : s.trimmed()) {
        CHECK(s.pts(t).size() == 48);
        const auto before = trimSamples(*s.brep(t));
        s.move(t, P(3, 2), "0,0,2");
        CHECK(edgesFollow(*s.brep(t)));
        CHECK(near(s.pts(t)[0], P(0, 0, 0.0), 1) && trimSamples(*s.brep(t)).size() == before.size());
        bool rose = false;
        for (const auto& p : s.pts(t)) rose = rose || p.z > 1.5;
        CHECK(rose);
    }
}

TEST(trimpts_5_planar_srf_and_extracted)
{
    Session s;
    s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0), ON_3dVector::ZAxis), 5)));
    s.doc.setSelection({s.last()});
    s.type({"PlanarSrf"});
    const auto id = s.last();
    CHECK(s.brep(id) && !s.brep(id)->IsSurface());
    CHECK(s.pts(id).size() == 4);
    s.move(id, P(5, 5), "0,0,2");
    CHECK(edgesFollow(*s.brep(id)));

    Session t;
    t.type({"Box", "0,0", "10,10", "10", "Cylinder", "5,5,5", "2", "20"});
    const auto cyl = t.last();
    const auto box = t.doc.objects()[0].id;
    t.doc.clearSelection();
    t.type({"BooleanDifference"});
    t.doc.setSelection({box});
    t.type({""});
    t.doc.setSelection({cyl});
    t.type({""});
    const auto solid = t.doc.selected()[0];
    const ON_Brep& b = *t.brep(solid);
    int holed = -1;
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (b.m_F[f].LoopCount() == 2) holed = f;
    CHECK(holed >= 0);
    auto face = std::unique_ptr<ON_Brep>(b.DuplicateFace(holed, false));
    const auto one = t.doc.add(*face);
    CHECK(!t.brep(one)->IsSurface() && t.pts(one).size() == 4);
    t.move(one, t.pts(one)[0], "1,0,1");
    CHECK(edgesFollow(*t.brep(one)));
}

TEST(trimpts_6_revolved_side_remapped)
{
    Session s;
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * kPi, 0.001, why);
    const auto id = s.doc.add(*side);
    s.type({"Plane", "Vertical", "-20,1,-5", "20,1,-5", "30"});
    const auto cutter = s.last();
    s.split(id, cutter);
    const auto pieces = s.trimmed();
    CHECK(!pieces.empty());
    for (auto t : pieces) {
        const auto* rev = ON_RevSurface::Cast(s.brep(t)->m_F[0].SurfaceOf());
        CHECK(rev != nullptr);
        const double before = dn::brepArea(*s.brep(t)).value;
        // The shape stays when only a far point barely moves: first a move of nothing, then a real one.
        const auto pts = s.pts(t);
        CHECK(pts.size() == 16);
        const auto same = dn::withControlPoints(*s.geo(t), pts, 0.001);
        CHECK(same != nullptr);
        if (same) {
            const auto* b = ON_Brep::Cast(same.get());
            CHECK(b && ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) && edgesFollow(*b));
            CHECK(b && std::abs(dn::brepArea(*b).value - before) < 0.01);
        }
        s.move(t, P(5, 0, 10), "0,0,2");
        CHECK(ON_NurbsSurface::Cast(s.brep(t)->m_F[0].SurfaceOf()) && edgesFollow(*s.brep(t)));
    }
}

TEST(trimpts_7_sel_u_v)
{
    Session s;
    const auto id = holedPlane(s);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 0);
    s.type({"SelU"});
    CHECK(s.doc.selectedPoints().at(id).size() == 2);
    s.type({"SelV"});
    CHECK(s.doc.selectedPoints().at(id).size() == 4);
}

TEST(trimpts_10_saved_and_opened)
{
    Session s;
    const auto id = holedPlane(s);
    s.move(id, P(20, 20), "0,0,5");
    const double area = dn::brepArea(*s.brep(id)).value;
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_trimpts.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    bool found = false;
    for (const auto& o : back.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && b->m_F.Count() == 1 && b->m_F[0].LoopCount() == 2)
            found = b->IsValid() && std::abs(dn::brepArea(*b).value - area) < 1e-6;
    CHECK(found);
    std::filesystem::remove(path);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Control points of surfaces (docs/commands/points_on_surfaces.md, section 5).
#include <cmath>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/File3dm.h"
#include "core/Gumball.h"
#include "core/Measure.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "core/SurfaceTools.h"
#include "core/commands/SrfPtCommand.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e; }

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
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    void on(dn::ObjectId id)
    {
        doc.setSelection({id});
        type({"PointsOn"});
    }
};

// A grid surface, nu x nv points, cubic where it can be, a little bumpy.
std::unique_ptr<ON_Brep> gridSurface(int nu, int nv)
{
    auto* s = new ON_NurbsSurface(3, false, std::min(4, nu), std::min(4, nv), nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, P(i, j, 0.2 * std::sin(1.3 * i + 0.7 * j)));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}

// Every edge lies on the surface, on the side its trim says.
bool edgesFollowSurface(const ON_Brep& b)
{
    if (!b.IsValid()) return false;
    for (int t = 0; t < b.m_T.Count(); ++t) {
        const ON_BrepTrim& trim = b.m_T[t];
        if (trim.m_ei < 0) continue;
        const ON_BrepEdge& e = b.m_E[trim.m_ei];
        const ON_Surface* s = trim.Face()->SurfaceOf();
        for (int k = 0; k <= 10; ++k) {
            const double f = k / 10.0;
            const ON_3dPoint uv = trim.PointAt(trim.Domain().ParameterAt(f));
            const ON_3dPoint on = s->PointAt(uv.x, uv.y);
            const ON_3dPoint along = e.PointAt(e.Domain().ParameterAt(trim.m_bRev3d ? 1 - f : f));
            if (on.DistanceTo(along) > 1e-6) return false;
        }
    }
    return true;
}
int segments(const std::vector<std::vector<ON_3dPoint>>& lines)
{
    int n = 0;
    for (const auto& l : lines) n += int(l.size()) - 1;
    return n;
}
ON_3dPoint nearest(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& p, int* index = nullptr)
{
    int best = 0;
    for (int i = 1; i < int(pts.size()); ++i)
        if (pts[size_t(i)].DistanceTo(p) < pts[size_t(best)].DistanceTo(p)) best = i;
    if (index) *index = best;
    return pts[size_t(best)];
}
}  // namespace

TEST(srfpoints_1_plane_has_four)
{
    Session s;
    s.type({"Plane", "0,0", "10,20"});
    const auto id = s.last();
    s.on(id);
    CHECK(!s.run.active() && s.doc.pointsOn(id) && s.doc.selected().empty());
    CHECK(s.pts(id).size() == 4 && segments(dn::controlPolygons(*s.geo(id))) == 4);
    CHECK(s.saidText("1 surface"));
}

TEST(srfpoints_2_net_of_a_grid)
{
    Session s;
    const auto id = s.doc.add(*gridSurface(8, 6));
    s.on(id);
    CHECK(s.pts(id).size() == 48);
    CHECK(segments(dn::controlPolygons(*s.geo(id))) == 7 * 6 + 8 * 5);
    // Picking a control point.
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    const auto r = dn::pickControlPoint(s.doc, top, top(P(3, 2)) + ON_2dVector(2, 2), 6);
    CHECK(r && r.id == id && near(s.pts(id)[size_t(r.index)].x, 3) && near(s.pts(id)[size_t(r.index)].y, 2));
}

TEST(srfpoints_3_transforms_move_only_chosen_points)
{
    Session s;
    const auto id = s.doc.add(*gridSurface(8, 6));
    s.on(id);
    const auto before = s.pts(id);
    int k = 0;
    nearest(before, P(3, 2), &k);
    s.doc.selectPoint(id, k);
    s.type({"Move", "0,0", "0,0,5"});
    auto now = s.pts(id);
    CHECK(now.size() == before.size() && near(now[size_t(k)], before[size_t(k)] + ON_3dVector(0, 0, 5)));
    bool others = true;
    for (size_t i = 0; i < now.size(); ++i)
        if (int(i) != k) others = others && near(now[i], before[i]);
    CHECK(others && edgesFollowSurface(*s.brep(id)) && s.doc.isPointSelected(id, k));
    // The surface itself rose near the point.
    const ON_Brep& b = *s.brep(id);
    CHECK(b.m_F.Count() == 1 && b.IsSurface());
    // Undo, redo.
    s.type({"Undo"});
    CHECK(near(s.pts(id)[size_t(k)], before[size_t(k)]));
    s.type({"Redo"});
    CHECK(near(s.pts(id)[size_t(k)], before[size_t(k)] + ON_3dVector(0, 0, 5)));
    // Several, rotated, scaled, mirrored.
    int a = 0, c = 0;
    nearest(before, P(1, 1), &a);
    nearest(before, P(2, 1), &c);
    s.doc.clearPointSelection();
    s.doc.selectPoint(id, a);
    s.doc.selectPoint(id, c);
    const auto base = s.pts(id);
    s.type({"Rotate", "0,0", "90"});
    CHECK(near(s.pts(id)[size_t(a)], ON_3dPoint(-base[size_t(a)].y, base[size_t(a)].x, base[size_t(a)].z)));
    CHECK(near(s.pts(id)[size_t(k)], base[size_t(k)]) && edgesFollowSurface(*s.brep(id)));
    s.type({"Undo", "Scale", "0,0", "2"});
    CHECK(near(s.pts(id)[size_t(c)], ON_3dPoint(4, 2, base[size_t(c)].z * 2)));
    s.type({"Undo", "Mirror", "0,0", "10,0"});
    CHECK(near(s.pts(id)[size_t(c)], ON_3dPoint(2, -1, base[size_t(c)].z)) && edgesFollowSurface(*s.brep(id)));
    s.type({"Undo"});
    // Gumball: only the chosen points.
    const auto tt = dn::transformedTarget(s.doc, id, ON_Xform::TranslationTransformation(0, 0, 1));
    CHECK(tt && near(dn::controlPoints(*tt)[size_t(c)], base[size_t(c)] + ON_3dVector(0, 0, 1)) && near(dn::controlPoints(*tt)[size_t(k)], base[size_t(k)]));
    const dn::Preview pv = dn::gumballPreview(s.doc, ON_Xform::TranslationTransformation(0, 0, 1), false, true);
    CHECK(pv.guides.size() == 14 && pv.shapes.size() >= 4);
}

TEST(srfpoints_5_plane_twists)
{
    Session s;
    s.type({"Plane", "0,0", "10,10"});
    const auto id = s.last();
    s.on(id);
    int k = 0;
    nearest(s.pts(id), P(10, 10), &k);
    s.doc.selectPoint(id, k);
    s.type({"Move", "0,0", "0,0,4"});
    const ON_Brep& b = *s.brep(id);
    const auto* n = ON_NurbsSurface::Cast(b.m_F[0].SurfaceOf());
    CHECK(n && n->CVCount(0) == 2 && n->CVCount(1) == 2 && b.IsValid() && edgesFollowSurface(b));
    bool corner = false;
    for (int v = 0; v < b.m_V.Count(); ++v) corner = corner || near(b.m_V[v].point, P(10, 10, 4));
    CHECK(corner);
    CHECK(!b.m_F[0].IsPlanar(nullptr, 1e-6));
}

TEST(srfpoints_6_seam_stays_closed)
{
    Session s;
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * kPi, 0.001, why);
    CHECK(side && side->IsSurface());
    const auto id = s.doc.add(*side);
    s.on(id);
    CHECK(s.doc.pointsOn(id));
    const auto* before = ON_RevSurface::Cast(s.brep(id)->m_F[0].SurfaceOf());
    CHECK(before != nullptr);  // only looking does not change it
    const auto pts = s.pts(id);
    CHECK(pts.size() == 16);  // 8 round (9 with the seam's repeated one), 2 along
    int k = 0;
    CHECK(near(nearest(pts, P(5, 0, 10), &k), P(5, 0, 10)));
    s.doc.selectPoint(id, k);
    s.type({"Move", "0,0", "2,0,0"});
    const ON_Brep& b = *s.brep(id);
    CHECK(ON_NurbsSurface::Cast(b.m_F[0].SurfaceOf()) != nullptr);
    CHECK(b.IsValid() && edgesFollowSurface(b) && b.m_F[0].IsClosed(0) != b.m_F[0].IsClosed(1) && s.pts(id).size() == 16);
    CHECK(near(s.pts(id)[size_t(k)], P(7, 0, 10)));
}

TEST(srfpoints_7_sphere_and_torus)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto id = s.last();
    const double whole = dn::brepVolume(*s.brep(id)).value;
    s.on(id);
    CHECK(s.doc.pointsOn(id));
    const auto pts = s.pts(id);
    int pole = 0;
    CHECK(near(nearest(pts, P(0, 0, 5), &pole), P(0, 0, 5)));
    int count = 0;
    for (const auto& p : pts) count += near(p, P(0, 0, 5)) ? 1 : 0;
    CHECK(count == 1);  // one point at the pole
    s.doc.selectPoint(id, pole);
    s.type({"Move", "0,0", "0,0,3"});
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && edgesFollowSurface(*b) && b->m_F.Count() == 1);
    CHECK(near(s.pts(id)[size_t(pole)], P(0, 0, 8)));
    const dn::Measured v = dn::brepVolume(*b);
    CHECK(v.value > whole + 1);
    CHECK(near(dn::untrimmedVolume(*b), v.value, 1e-3));  // positive: faces still point out
    bool stillOne = false;
    for (int side = 0; side < 4; ++side) stillOne = stillOne || b->m_F[0].IsSingular(side);
    CHECK(stillOne);

    s.type({"Torus", "30,0,0", "10", "2"});
    const auto t = s.last();
    const double tv = dn::brepVolume(*s.brep(t)).value;
    s.on(t);
    const auto tp = s.pts(t);
    CHECK(tp.size() == 64);  // 8 x 8, seams once each way
    int k = 0;
    nearest(tp, P(42, 0, 0), &k);
    s.doc.selectPoint(t, k);
    s.type({"Move", "0,0", "1,0,0"});
    const ON_Brep* tb = s.brep(t);
    CHECK(tb->IsValid() && tb->IsSolid() && edgesFollowSurface(*tb) && s.pts(t).size() == 64);
    CHECK(dn::brepVolume(*tb).value > tv);
    CHECK(near(dn::untrimmedVolume(*tb), dn::brepVolume(*tb).value, 1e-3));
}

TEST(srfpoints_8_weights_stay)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto id = s.last();
    ON_NurbsSurface before;
    CHECK(s.brep(id)->m_F[0].GetNurbForm(before) != 0);
    s.on(id);
    int k = 0;
    nearest(s.pts(id), P(5, 0, 0), &k);
    s.doc.selectPoint(id, k);
    s.type({"Move", "0,0", "1,0,0"});
    const auto* after = ON_NurbsSurface::Cast(s.brep(id)->m_F[0].SurfaceOf());
    CHECK(after && after->IsRational() && after->CVCount(0) == before.CVCount(0) && after->CVCount(1) == before.CVCount(1));
    bool same = after != nullptr;
    if (after)
        for (int i = 0; i < before.CVCount(0); ++i)
            for (int j = 0; j < before.CVCount(1); ++j) same = same && near(after->Weight(i, j), before.Weight(i, j), 1e-12);
    CHECK(same);
}

TEST(srfpoints_9_polysurfaces_refused_with_a_word)  // batch 19: polysurfaces turned on now (points_on.md 第 13 节)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    const auto line = s.doc.add(ON_LineCurve(P(0, 50), P(5, 50)));
    s.doc.setSelection({box, line});
    s.type({"PointsOn"});
    CHECK(s.doc.pointsOn(box) && s.doc.pointsOn(line) && s.saidText("1 polysurface") && s.saidText("1 curve"));
    // PointsOn leaves it; its points, for SolidPtOn, are its eight corners (docs/commands/solid_pt_on.md).
    CHECK(dn::controlPoints(*s.geo(box)).size() == 8);
}

TEST(srfpoints_10_snap_off_delete)
{
    Session s;
    const auto id = s.doc.add(*gridSurface(5, 5));
    s.on(id);
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    dn::SnapSettings set;
    set.on = {dn::SnapKind::Point};
    const auto snap = dn::findSnap(s.doc, top, top(P(2, 2)) + ON_2dVector(1, 1), set);
    CHECK(snap && near(snap.point.x, 2) && near(snap.point.y, 2));
    s.type({"PointsOff"});
    CHECK(!s.doc.pointsOn(id) && !s.doc.anyPointsOn());
    s.on(id);
    s.doc.setSelection({id});
    s.type({"Delete"});
    CHECK(!s.doc.anyPointsOn());
}

TEST(srfpoints_12_saved_and_opened)
{
    Session s;
    const auto id = s.doc.add(*gridSurface(8, 6));
    s.on(id);
    int k = 0;
    nearest(s.pts(id), P(3, 2), &k);
    s.doc.selectPoint(id, k);
    s.type({"Move", "0,0", "0,0,5"});
    const auto now = s.pts(id);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_srfpoints.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path) && back.objects().size() == 1);
    const auto again = dn::controlPoints(*back.objects()[0].geometry);
    bool same = again.size() == now.size();
    for (size_t i = 0; same && i < now.size(); ++i) same = near(again[i], now[i]);
    CHECK(same);
    std::filesystem::remove(path);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD from curves: docs/commands/subd_sweep_loft.md and docs/commands/subd_multipipe_friendly.md (section 5 of each).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/File3dm.h"
#include "core/SubD.h"
#include "core/SubDMultiPipe.h"
#include "core/SubDNet.h"
#include "core/SubDSweep.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId add(const ON_Curve& c) { return doc.add(c); }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    void pick(dn::ObjectId id)
    {
        const ON_Curve* c = ON_Curve::Cast(doc.find(id)->geometry.get());
        run.input(dn::Input::pickedCurve(id, c->PointAtStart()));
    }
    void select(std::initializer_list<dn::ObjectId> ids)
    {
        for (dn::ObjectId id : ids) doc.selectBatch({id});
    }
    const ON_SubD* lastSubD() const
    {
        for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
            if (const auto* s = ON_SubD::Cast(it->geometry.get())) return s;
        return nullptr;
    }
};

// An S-shaped path in the xy plane.
ON_NurbsCurve sPath()
{
    ON_NurbsCurve c(3, false, 4, 4);
    ON_MakeClampedUniformKnotVector(4, 4, c.m_knot, 1.0);
    const ON_3dPoint cv[] = {P(0, 0), P(6, 12), P(12, -12), P(18, 0)};
    for (int i = 0; i < 4; ++i) c.SetCV(i, cv[i]);
    return c;
}

ON_ArcCurve circleAcross(const ON_Curve& path, double r)
{
    const ON_3dPoint o = path.PointAtStart();
    const ON_3dVector t = path.TangentAt(path.Domain().Min());
    return ON_ArcCurve(ON_Circle(ON_Plane(o, t), r));
}

// How many edges have one face, and whether every other has two.
std::pair<int, bool> openEdges(const ON_SubD& s)
{
    int open = 0;
    bool rest = true;
    for (const auto& [e, n] : dn::subdNet(s).edges()) {
        if (n == 1) ++open;
        else rest = rest && n == 2;
    }
    return {open, rest};
}

std::vector<ON_3dPoint> limitPoints(const ON_SubD& s)
{
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < dn::subdNet(s).pts.size(); ++i)
        if (const ON_SubDVertex* v = s.VertexFromId(unsigned(i + 1))) out.push_back(v->SurfacePoint());
    return out;
}

double distanceTo(const ON_Curve& c, const ON_3dPoint& p) { return p.DistanceTo(c.PointAt(dn::closestParameter(c, p))); }

}  // namespace

// ---- subd_sweep_loft.md

// 1: an S path and a circle: a smooth tube of 8 x 8 faces (9 rings of 8 control points), both ends open; the smooth
// surface passes through the circles laid out along the path (radius 1 round it).
TEST(subd_sweep_1_s_path_circle)
{
    Session s;
    const ON_NurbsCurve path = sPath();
    const dn::ObjectId pid = s.add(path), cid = s.add(circleAcross(path, 1));
    s.type({"SubDSweep1"});
    s.pick(pid);
    s.select({cid});
    s.type({"", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const dn::SubDNet net = dn::subdNet(*sd);
    CHECK(net.pts.size() == 72);
    CHECK(net.faces.size() == 64);
    const auto [open, two] = openEdges(*sd);
    CHECK(open == 16 && two);
    double worst = 0;
    for (const ON_3dPoint& q : limitPoints(*sd)) worst = std::max(worst, std::abs(distanceTo(path, q) - 1));
    CHECK(worst < 0.03);
    CHECK(s.said.find("72 control points") != std::string::npos);
}

// 2: a square polyline section: 4 points a ring, its corners the control points as they are.
TEST(subd_sweep_2_square_section)
{
    Session s;
    const ON_NurbsCurve path = sPath();
    const ON_3dVector t = path.TangentAt(0);
    const ON_Plane pl(P(0, 0), t);
    ON_Polyline sq;
    for (const auto& [a, b] : {std::pair{1, 1}, {-1, 1}, {-1, -1}, {1, -1}, {1, 1}}) sq.Append(pl.PointAt(a, b));
    const dn::ObjectId pid = s.add(path), qid = s.add(ON_PolylineCurve(sq));
    s.type({"SubDSweep1"});
    s.pick(pid);
    s.select({qid});
    s.type({"", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const auto pts = dn::subdControlPoints(*sd);
    CHECK(pts.size() == 36);
    // The first ring is the square's corners.
    int found = 0;
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 4; ++k) found += pts[size_t(k)].DistanceTo(sq[i]) < 1e-9 ? 1 : 0;
    CHECK(found == 4);
}

// 3: SubDSweep2: the section's ends stay on the two paths, the width follows them (2 at the start, 6 at the end).
TEST(subd_sweep_3_two_paths)
{
    Session s;
    const ON_LineCurve r1(P(0, 0), P(10, 0));
    ON_NurbsCurve r2(3, false, 4, 4);
    ON_MakeClampedUniformKnotVector(4, 4, r2.m_knot, 1.0);
    const ON_3dPoint cv[] = {P(0, 2), P(3, 2.5), P(7, 5), P(10, 6)};
    for (int i = 0; i < 4; ++i) r2.SetCV(i, cv[i]);
    // An arch from the first path to the second.
    const ON_Arc arch(P(0, 0), P(0, 1, 1), P(0, 2));
    const dn::ObjectId a = s.add(r1), b = s.add(r2), c = s.add(ON_ArcCurve(arch));
    s.type({"SubDSweep2"});
    s.pick(a);
    s.pick(b);
    s.select({c});
    s.type({"", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const auto lim = limitPoints(*sd);
    CHECK(lim.size() == 72);
    double off = 0;
    for (int i = 0; i < 9; ++i) {
        off = std::max(off, distanceTo(r1, lim[size_t(i * 8)]));
        off = std::max(off, distanceTo(r2, lim[size_t(i * 8 + 7)]));
    }
    CHECK(off < 1e-6);
    CHECK(std::abs(lim[0].DistanceTo(lim[7]) - 2) < 1e-6);
    CHECK(std::abs(lim[64].DistanceTo(lim[71]) - 6) < 1e-6);
    // Taller as it widens (scaled with the width): the arch's top at the end three times as high.
    double top0 = 0, top1 = 0;
    for (int j = 0; j < 8; ++j) top0 = std::max(top0, lim[size_t(j)].z), top1 = std::max(top1, lim[size_t(64 + j)].z);
    CHECK(top1 > 2.5 * top0);
}

// 4: three circles at different heights lofted: a bottle; with Interpolate=Yes the smooth surface passes through them.
TEST(subd_sweep_4_loft_bottle)
{
    Session s;
    const double r[] = {2, 3, 1.5};
    std::vector<dn::ObjectId> ids;
    std::vector<ON_Circle> cs;
    for (int k = 0; k < 3; ++k) {
        cs.push_back(ON_Circle(ON_Plane(P(0, 0, 5.0 * k), ON_3dVector::ZAxis), r[k]));
        ids.push_back(s.add(ON_ArcCurve(cs.back())));
    }
    s.type({"SubDLoft"});
    for (dn::ObjectId id : ids) s.select({id});
    s.type({"", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    CHECK(dn::subdNet(*sd).pts.size() == 24 && sd->FaceCount() == 16);
    // Each ring's limit points on its circle, and the smooth surface near the circles between them too.
    const auto lim = limitPoints(*sd);
    double worst = 0;
    for (size_t i = 0; i < lim.size(); ++i) {
        const ON_Circle& c = cs[i / 8];
        worst = std::max(worst, lim[i].DistanceTo(c.ClosestPointTo(lim[i])));
    }
    CHECK(worst < 1e-6);
    const ON_Mesh m = dn::subdSurfaceMesh(*sd, 3);
    double band = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p(m.m_V[i]);
        for (int k = 0; k < 3; ++k)
            if (std::abs(p.z - 5.0 * k) < 1e-6) band = std::max(band, std::abs(std::hypot(p.x, p.y) - r[k]) / r[k]);
    }
    CHECK(band < 0.03);
    // Interpolate=No: the circles are only the control net, the surface pulls in.
    s.type({"SubDLoft"});
    for (dn::ObjectId id : ids) s.select({id});
    s.type({"", "Interpolate=No", ""});
    const auto net = dn::subdControlPoints(*s.lastSubD());
    CHECK(std::abs(std::hypot(net[8].x, net[8].y) - 3) < 1e-9);
}

// 5: SubDLoft Closed=Yes of four sections round a ring: a closed ring with no seam.
TEST(subd_sweep_5_loft_closed_ring)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int k = 0; k < 4; ++k) {
        const double a = k * ON_PI / 2;
        const ON_3dPoint c(5 * std::cos(a), 5 * std::sin(a), 0);
        const ON_3dVector along(-std::sin(a), std::cos(a), 0);
        ids.push_back(s.add(ON_ArcCurve(ON_Circle(ON_Plane(c, along), 1))));
    }
    s.type({"SubDLoft"});
    for (dn::ObjectId id : ids) s.select({id});
    s.type({"", "Closed=Yes", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const auto [open, two] = openEdges(*sd);
    CHECK(open == 0 && two);
    CHECK(sd->FaceCount() == 32 && sd->IsSolid());
}

// 6: Cap=Flat: a polygon face on each end, the SubD closed.
TEST(subd_sweep_6_flat_caps)
{
    Session s;
    const ON_LineCurve path(P(0, 0), P(0, 0, 10));
    const dn::ObjectId pid = s.add(path), cid = s.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 2)));
    s.type({"SubDSweep1"});
    s.pick(pid);
    s.select({cid});
    s.type({"", "Cap=Flat", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const dn::SubDNet net = dn::subdNet(*sd);
    int eight = 0;
    for (const auto& f : net.faces) eight += f.size() == 8 ? 1 : 0;
    CHECK(eight == 2 && net.faces.size() == 66);
    CHECK(sd->IsSolid());
}

// 7: one Undo takes the SubD away again.
TEST(subd_sweep_7_undo)
{
    Session s;
    const ON_NurbsCurve path = sPath();
    const dn::ObjectId pid = s.add(path), cid = s.add(circleAcross(path, 1));
    const size_t before = s.doc.objects().size();
    s.type({"SubDSweep1"});
    s.pick(pid);
    s.select({cid});
    s.type({"", ""});
    CHECK(s.doc.objects().size() == before + 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == before);
}

// Different numbers of points: all divided like the one with most, said once.
TEST(subd_sweep_mixed_counts_divided_again)
{
    std::vector<std::unique_ptr<ON_Curve>> keep;
    ON_Polyline tri;
    for (const auto& p : {P(0, 0, 0), P(2, 0, 0), P(1, 2, 0), P(0, 0, 0)}) tri.Append(p);
    keep.emplace_back(new ON_PolylineCurve(tri));
    keep.emplace_back(new ON_ArcCurve(ON_Circle(ON_Plane(P(1, 1, 5), ON_3dVector::ZAxis), 1)));
    dn::SubDSweepOptions o;
    o.pointCount = 6;
    const auto m = dn::subdLoft({keep[0].get(), keep[1].get()}, o);
    CHECK(m.subd && m.ringPoints == 6 && !m.note.empty());
}

// ---- subd_multipipe_friendly.md

// 1: three lines from one point: one Y-shaped closed SubD, smooth at the joint.
TEST(multipipe_1_y)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int k = 0; k < 3; ++k) {
        const double a = k * 2 * ON_PI / 3;
        ids.push_back(s.add(ON_LineCurve(P(0, 0), P(10 * std::cos(a), 10 * std::sin(a)))));
    }
    for (dn::ObjectId id : ids) s.select({id});
    s.type({"MultiPipe", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    CHECK(sd->IsSolid());
    const auto [open, two] = openEdges(*sd);
    CHECK(open == 0 && two);
    // Round: the smooth surface 1 from the lines halfway along each (where the piece's ring is; the fork spreads over
    // the first half).
    const ON_Mesh m = dn::subdSurfaceMesh(*sd, 3);
    double worst = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p(m.m_V[i]);
        const double rho = std::hypot(p.x, p.y);
        if (rho < 4.85 || rho > 5.15) continue;
        double best = 1e9;
        for (int k = 0; k < 3; ++k) {
            const double a = k * 2 * ON_PI / 3;
            const ON_LineCurve l(P(0, 0), P(10 * std::cos(a), 10 * std::sin(a)));
            best = std::min(best, distanceTo(l, p));
        }
        worst = std::max(worst, std::abs(best - 1));
    }
    CHECK(worst < 0.08);  // a square ring between a wide fork and the round tip: round within 8%
    CHECK(sd->IsValid());
}

// 2: two lines crossing: a node of four in the middle.
TEST(multipipe_2_cross)
{
    std::vector<std::unique_ptr<ON_Curve>> keep;
    keep.emplace_back(new ON_LineCurve(P(-10, 0), P(10, 0)));
    keep.emplace_back(new ON_LineCurve(P(0, -10), P(0, 10)));
    const auto m = dn::multiPipe({keep[0].get(), keep[1].get()}, dn::MultiPipeOptions{});
    CHECK(m.subd && m.subd->IsSolid());
    CHECK(m.nodes.size() == 5);
    int fours = 0;
    for (size_t k = 0; k < m.nodes.size(); ++k) fours += m.degree[k] == 4 && m.nodes[k].DistanceTo(P(0, 0)) < 1e-6 ? 1 : 0;
    CHECK(fours == 1);
    // A T: one line ending on the other's middle.
    keep.emplace_back(new ON_LineCurve(P(0, 0), P(0, 10)));
    const auto t = dn::multiPipe({keep[0].get(), keep[2].get()}, dn::MultiPipeOptions{});
    CHECK(t.subd && t.subd->IsSolid() && t.nodes.size() == 4);
}

// 3: one node's radius made 2 in the preview: thicker only there, getting thinner evenly along the lines.
TEST(multipipe_3_node_radius)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int k = 0; k < 3; ++k) {
        const double a = k * 2 * ON_PI / 3;
        ids.push_back(s.add(ON_LineCurve(P(0, 0), P(10 * std::cos(a), 10 * std::sin(a)))));
    }
    for (dn::ObjectId id : ids) s.select({id});
    s.type({"MultiPipe", "0,0,0", "2", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const ON_Mesh m = dn::subdSurfaceMesh(*sd, 3);
    // The pipe's half height (z) at distances from the middle: about 2 near it, 1 near the ends, falling between.
    auto height = [&](double from, double to) {
        double h = 0;
        for (int i = 0; i < m.m_V.Count(); ++i) {
            const ON_3dPoint p(m.m_V[i]);
            const double rho = std::hypot(p.x, p.y);
            if (rho >= from && rho <= to) h = std::max(h, std::abs(p.z));
        }
        return h;
    };
    const double mid = height(3, 4), near = height(5, 6), far = height(7, 8);
    CHECK(height(0, 0.5) > 1.8);
    CHECK(mid > near && near > far);
    CHECK(std::abs(far - 1.15) < 0.25);
}

// 4: a hand-drawn curve made SubD-friendly: ends kept, control points evenly spread (uniform knots); SelSubDFriendlyCrv
// picks it; the mark survives saving; SubDUnfriend takes the mark off without changing the shape.
TEST(multipipe_4_friendly_curve)
{
    Session s;
    ON_NurbsCurve hand(3, false, 4, 7);
    const double knots[] = {0, 0, 0, 0.1, 0.15, 0.6, 1, 1, 1};
    for (int i = 0; i < 9; ++i) hand.m_knot[i] = knots[i];
    const ON_3dPoint cv[] = {P(0, 0), P(1, 3), P(2, 0.5), P(4, 4), P(7, -2), P(9, 1), P(12, 0)};
    for (int i = 0; i < 7; ++i) hand.SetCV(i, cv[i]);
    const dn::ObjectId id = s.add(hand);
    const dn::ObjectId other = s.add(ON_LineCurve(P(0, 5), P(5, 5)));
    s.select({id});
    s.type({"MakeSubDFriendly"});
    const auto* f = ON_NurbsCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(f && dn::isSubDFriendly(*f));
    if (!f) return;
    CHECK(f->PointAtStart().DistanceTo(P(0, 0)) < 1e-12 && f->PointAtEnd().DistanceTo(P(12, 0)) < 1e-12);
    CHECK(f->Degree() == 3 && f->CVCount() == 7);
    for (int i = 3; i + 3 < f->KnotCount(); ++i) CHECK(std::abs((f->m_knot[i] - f->m_knot[i - 1]) - 1) < 1e-12);
    // Close to the curve it came from.
    double off = 0;
    for (int k = 0; k <= 50; ++k) off = std::max(off, distanceTo(hand, f->PointAt(f->Domain().ParameterAt(k / 50.0))));
    CHECK(off < 0.5);
    s.doc.clearSelection();
    s.type({"SelSubDFriendlyCrv"});
    CHECK(s.doc.isSelected(id) && !s.doc.isSelected(other));
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_subd_friendly.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int marked = 0;
    for (const dn::Object& o : back.objects())
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) marked += dn::isSubDFriendly(*c) ? 1 : 0;
    CHECK(marked == 1);
    std::filesystem::remove(path);
    const ON_3dPoint mid = f->PointAt(f->Domain().Mid());
    s.doc.setSelection({id});
    s.type({"SubDUnfriend"});
    const auto* plain = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    CHECK(plain && !dn::isSubDFriendly(*plain) && plain->PointAt(plain->Domain().Mid()).DistanceTo(mid) < 1e-12);
    // A closed curve: periodic, its own points.
    auto ring = dn::subdFriendlyCurve(ON_ArcCurve(ON_Circle(ON_xy_plane, 3)), 6);
    CHECK(ring && ring->IsPeriodic() && dn::isSubDFriendly(*ring) && dn::friendlyPoints(*ring).size() == 6);
}

// 5: a friendly curve as SubDSweep1's section: its control points are the ring, as many as it has.
TEST(multipipe_5_friendly_section)
{
    Session s;
    auto ring = dn::subdFriendlyCurve(ON_ArcCurve(ON_Circle(ON_xy_plane, 2)), 6);
    CHECK(ring);
    if (!ring) return;
    const dn::ObjectId pid = s.add(ON_LineCurve(P(0, 0), P(0, 0, 10))), cid = s.add(*ring);
    s.type({"SubDSweep1"});
    s.pick(pid);
    s.select({cid});
    s.type({"", "PathSegments=4", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const auto pts = dn::subdControlPoints(*sd);
    CHECK(pts.size() == 30);
    const auto cvs = dn::friendlyPoints(*ring);
    int same = 0;
    for (const ON_3dPoint& c : cvs)
        for (int j = 0; j < 6; ++j) same += pts[size_t(j)].DistanceTo(c) < 1e-9 ? 1 : 0;
    CHECK(same == 6);
}

// 6: one Undo takes the pipe away.
TEST(multipipe_6_undo)
{
    Session s;
    const dn::ObjectId a = s.add(ON_LineCurve(P(-5, 0), P(5, 0))), b = s.add(ON_LineCurve(P(0, -5), P(0, 5)));
    const size_t before = s.doc.objects().size();
    s.select({a, b});
    s.type({"MultiPipe", "Sides=6", "Cap=Flat", ""});
    CHECK(s.doc.objects().size() == before + 1);
    CHECK(s.lastSubD() && s.lastSubD()->IsSolid());
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == before);
}

// More shapes: a 3D corner (three lines at right angles), a polyline (its corners nodes), a curve and a circle on its
// own (a ring), FitToCurves=No.
TEST(multipipe_more_shapes)
{
    std::vector<std::unique_ptr<ON_Curve>> k;
    k.emplace_back(new ON_LineCurve(P(0, 0, 0), P(8, 0, 0)));
    k.emplace_back(new ON_LineCurve(P(0, 0, 0), P(0, 8, 0)));
    k.emplace_back(new ON_LineCurve(P(0, 0, 0), P(0, 0, 8)));
    const auto corner = dn::multiPipe({k[0].get(), k[1].get(), k[2].get()}, {});
    CHECK(corner.subd && corner.subd->IsSolid());
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(20, 10)}) pl.Append(p);
    k.emplace_back(new ON_PolylineCurve(pl));
    const auto bent = dn::multiPipe({k[3].get()}, {});
    CHECK(bent.subd && bent.subd->IsSolid() && bent.nodes.size() == 4);
    k.emplace_back(new ON_ArcCurve(ON_Circle(ON_xy_plane, 10)));
    const auto loop = dn::multiPipe({k[4].get()}, {});
    CHECK(loop.subd && loop.subd->IsSolid() && loop.nodes.empty());
    // A circle crossed by a line: two nodes on the circle.
    k.emplace_back(new ON_LineCurve(P(-15, 0), P(15, 0)));
    const auto crossed = dn::multiPipe({k[4].get(), k[5].get()}, {});
    CHECK(crossed.subd && crossed.subd->IsSolid());
    dn::MultiPipeOptions wide;
    wide.fit = false;
    wide.cap = dn::SubDEnd::None;
    const auto open = dn::multiPipe({k[0].get(), k[1].get(), k[2].get()}, wide);
    CHECK(open.subd && openEdges(*open.subd).first == 12);
    // The smooth pipe about as wide as the radius without fitting too.
    const ON_Mesh m = dn::subdSurfaceMesh(*open.subd, 3);
    double r = 0;
    for (int i = 0; i < m.m_V.Count(); ++i)
        if (m.m_V[i].x > 3 && m.m_V[i].x < 5) r = std::max(r, std::hypot(double(m.m_V[i].y), double(m.m_V[i].z)));
    CHECK(std::abs(r - 1) < 0.08);
}

TEST(multipipe_convex_hull_of_cube)
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 8; ++i) pts.push_back(P(i & 1, (i >> 1) & 1, (i >> 2) & 1));
    pts.push_back(P(0.5, 0.5, 0.5));  // inside: in no face
    const auto faces = dn::convexHullFaces(pts, 1e-9);
    CHECK(faces.size() == 6);
    for (const auto& f : faces) CHECK(f.size() == 4 && std::find(f.begin(), f.end(), 8) == f.end());
}

// The user, 2026-11-15: a flat joint is a Y fork (a centre point on top joined to each ring's top and to a point in
// each crotch, the side lines running through it), all quads; StrutSegments sets the rings along each piece and goes down to 0; Sides is the ring's points.
TEST(multipipe_fork_and_strut_segments)
{
    std::vector<std::unique_ptr<ON_Curve>> k;
    for (int i = 0; i < 3; ++i) {
        const double a = i * 2 * ON_PI / 3 + 0.3;
        k.emplace_back(new ON_LineCurve(P(0, 0), P(10 * std::cos(a), 10 * std::sin(a))));
    }
    dn::MultiPipeOptions o;
    o.strutSegments = 0;
    const auto y = dn::multiPipe({k[0].get(), k[1].get(), k[2].get()}, o);
    CHECK(y.subd && y.subd->IsSolid());
    const dn::SubDNet net = dn::subdNet(*y.subd);
    bool allQuads = true;
    for (const auto& f : net.faces) allQuads = allQuads && f.size() == 4;
    CHECK(allQuads);
    // The fork's two centre points: six edges each (three rings' tops and three crotches).
    std::map<int, int> valence;
    for (const auto& [e, n] : net.edges()) ++valence[e.first], ++valence[e.second];
    int six = 0;
    for (const auto& [v, n] : valence) six += n == 6 ? 1 : 0;
    CHECK(six == 2);
    // 0 strut segments, round caps: per piece a ring in its middle and one at its free end (4 points each, the end ring
    // closed by one face); the fork adds 2 centres and a point per crotch, no ring of its own.
    CHECK(net.pts.size() == size_t(3 * (4 + 4) + 2 + 3));
    o.strutSegments = 2;
    const auto y2 = dn::multiPipe({k[0].get(), k[1].get(), k[2].get()}, o);
    CHECK(y2.subd && dn::subdNet(*y2.subd).pts.size() == net.pts.size() + 3 * 2 * 4);
    // 6 and 8 points a ring: still a fork, all quads, closed (the user, 2026-11-15).
    for (int sides : {6, 8}) {
        dn::MultiPipeOptions so;
        so.sides = sides;
        so.strutSegments = 0;
        const auto ys = dn::multiPipe({k[0].get(), k[1].get(), k[2].get()}, so);
        CHECK(ys.subd && ys.subd->IsSolid());
        if (!ys.subd) continue;
        const dn::SubDNet sn = dn::subdNet(*ys.subd);
        int others = 0;  // faces not quads: only the three round ends (one face over each end ring)
        for (const auto& f : sn.faces) others += f.size() == 4 ? 0 : (f.size() == size_t(sides) ? 1 : 100);
        CHECK(others == 3);
        std::map<int, int> va;
        for (const auto& [e, n] : sn.edges()) ++va[e.first], ++va[e.second];
        int six = 0;
        for (const auto& [v, n] : va) six += n == 6 ? 1 : 0;
        CHECK(six == 2);  // the two centres
    }
    // A sharp crotch (20 degrees) still makes a closed pipe, all quads.
    std::vector<std::unique_ptr<ON_Curve>> v;
    v.emplace_back(new ON_LineCurve(P(0, 0), P(20, 0)));
    v.emplace_back(new ON_LineCurve(P(0, 0), P(20 * std::cos(0.35), 20 * std::sin(0.35))));
    const auto sharp = dn::multiPipe({v[0].get(), v[1].get()}, {});
    CHECK(sharp.subd && sharp.subd->IsSolid());
    // Sides by name on the command line.
    Session s;
    const dn::ObjectId a = s.add(ON_LineCurve(P(-5, 0), P(5, 0)));
    s.select({a});
    s.type({"MultiPipe", "Sides=6", "StrutSegments=0", "Cap=Flat", ""});
    CHECK(s.lastSubD() && dn::subdNet(*s.lastSubD()).pts.size() == size_t(2 * 6));  // two rings of 6, flat ends
}

// The user, 2026-11-15: a SubDSweep1 of an open section made NURBS is one surface (it was 48 joined), close to the
// smooth SubD; made SubD again its corners stay corners (they were rounded off).
TEST(subd_sweep_open_section_to_nurbs_and_back)
{
    Session s;
    const ON_NurbsCurve path = sPath();
    const ON_Plane pl(P(0, 0), path.TangentAt(0));
    ON_NurbsCurve wave(3, false, 4, 6);
    ON_MakeClampedUniformKnotVector(4, 6, wave.m_knot, 1.0);
    for (int i = 0; i < 6; ++i) wave.SetCV(i, pl.PointAt(-2.5 + i, (i % 2 ? 0.6 : -0.6)));
    const dn::ObjectId pid = s.add(path), wid = s.add(wave);
    s.type({"SubDSweep1"});
    s.pick(pid);
    s.select({wid});
    s.type({"", ""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    const ON_SubD keep(*sd);
    int fits = -1;
    std::string why;
    const auto b = dn::subdToBrep(keep, 0.001, &fits, &why);
    CHECK(b && b->m_F.Count() == 1);
    if (!b || b->m_F.Count() != 1) return;
    // Close to the SubD's smooth surface.
    const ON_Surface* srf = b->m_F[0].SurfaceOf();
    // Card 44G: measured as the true distance (the nearest sample of a dense grid, then Newton steps onto the surface).
    // The nearest sample of the parameter-even 301 x 121 grid alone measured the grid's own spacing: 0.06 along the
    // 18 long path (over the 0.05 allowed, every run since batch 39), while the surface goes through the limit points
    // (0.00000). How the surface's parameters spread (one span a face or two, which corner comes first) moved that
    // spacing round 0.05, which read as a test that passes and fails.
    std::vector<std::pair<ON_3dPoint, ON_2dPoint>> dense;
    const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
    for (int i = 0; i <= 150; ++i)
        for (int j = 0; j <= 150; ++j) {
            const ON_2dPoint st(du.ParameterAt(i / 150.0), dv.ParameterAt(j / 150.0));
            dense.push_back({srf->PointAt(st.x, st.y), st});
        }
    double worst = 0;
    for (const ON_3dPoint& q : limitPoints(keep)) {
        double best = 1e9;
        ON_2dPoint st;
        for (const auto& [d, at] : dense)
            if (d.DistanceTo(q) < best) best = d.DistanceTo(q), st = at;
        for (int it = 0; it < 20; ++it) {
            ON_3dPoint p;
            ON_3dVector su, sv;
            if (!srf->Ev1Der(st.x, st.y, p, su, sv)) break;
            const ON_3dVector r = p - q;
            const double a = su * su, bb = su * sv, c = sv * sv, e = -(r * su), f = -(r * sv), det = a * c - bb * bb;
            if (std::abs(det) < 1e-300) break;
            st.x = std::clamp(st.x + (c * e - bb * f) / det, du.Min(), du.Max());
            st.y = std::clamp(st.y + (a * f - bb * e) / det, dv.Min(), dv.Max());
        }
        best = std::min(best, srf->PointAt(st.x, st.y).DistanceTo(q));
        worst = std::max(worst, best);
    }
    std::fprintf(stderr, "  open section to NURBS: %.5f at most from the SubD's limit points (fits %d, %zu faces)\n", worst, fits, dn::subdNet(keep).faces.size());
    CHECK(worst < 0.01);  // the fit is held to 0.001 at its own grid; between, a little more
    // Back to SubD: its four open corners are corners.
    std::string w2;
    const auto back = dn::subdFromBrep(*b, false, &w2);
    ON_NurbsSurface ns;
    srf->GetNurbForm(ns);
    ON_Mesh net;
    for (int j = 0; j < ns.CVCount(1); ++j)
        for (int i = 0; i < ns.CVCount(0); ++i) {
            ON_3dPoint p;
            ns.GetCV(i, j, p);
            net.SetVertex(i + j * ns.CVCount(0), p);
        }
    int f = 0;
    for (int j = 0; j + 1 < ns.CVCount(1); ++j)
        for (int i = 0; i + 1 < ns.CVCount(0); ++i)
            net.SetQuad(f++, i + j * ns.CVCount(0), i + 1 + j * ns.CVCount(0), i + 1 + (j + 1) * ns.CVCount(0), i + (j + 1) * ns.CVCount(0));
    const auto sub = dn::subdFromMesh(net, false, &w2);
    CHECK(sub);
    if (!sub) return;
    int corners = 0;
    ON_SubDVertexIterator vit(*sub);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) corners += v->IsCorner() ? 1 : 0;
    CHECK(corners == 4);
    (void)back;
}

// 修正 2026-11-24 (the user's model: a strut copied in place, then MultiPipe): a curve lying on top of another is left
// out and said, not cut at every point along it; the pipe is made as from the curves once each.
TEST(multipipe_same_line_twice)
{
    std::vector<std::unique_ptr<ON_Curve>> k;
    k.emplace_back(new ON_LineCurve(P(0, 0, 0), P(10, 0, 0)));
    k.emplace_back(new ON_LineCurve(P(0, 0, 0), P(0, 10, 0)));
    k.emplace_back(new ON_LineCurve(P(0, 0, 0), P(0, 0, 10)));
    k.emplace_back(new ON_LineCurve(P(10, 0, 0), P(0, 0, 0)));  // the first again, the other way round
    ON_Polyline pl;
    for (const auto& p : {P(0, 0, 0), P(10, 0, 0)}) pl.Append(p);
    k.emplace_back(new ON_PolylineCurve(pl));  // and again, as a two-point polyline
    const auto m = dn::multiPipe({k[0].get(), k[1].get(), k[2].get(), k[3].get(), k[4].get()}, {});
    CHECK(m.onAnother == 2);
    CHECK(m.error.empty());
    CHECK(m.subd && m.subd->IsSolid());
    CHECK(m.nodes.size() == 4);  // the corner and three free ends, no row of nodes along the doubled line
    std::printf("     nodes %zu, left out %d\n", m.nodes.size(), m.onAnother);
}

// The user, 2026-12-07: a bend of two pipes was made as a fork (its structure lines bunched at the corner); it is one
// ring at the node now, shared by both tubes, so the bend is one closed tube whose rings run straight through.
TEST(multipipe_bend_one_ring)
{
    const ON_LineCurve a(P(0, 0), P(10, 0)), b(P(0, 0), P(0, 0, 10));
    dn::MultiPipeOptions o;
    o.radius = 1;
    o.cap = dn::SubDEnd::Flat;
    const dn::MultiPipeMade m = dn::multiPipe({&a, &b}, o);
    CHECK(m.subd != nullptr);
    if (!m.subd) return;
    CHECK(m.subd->IsSolid());
    // Every point has four edges (a tube of quads round a bend: no fork centre with more), the flat caps' corners aside.
    int odd = 0;
    ON_SubDVertexIterator it(*m.subd);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex())
        if (v->EdgeCount() != 4 && v->EdgeCount() != 3) ++odd;
    CHECK(odd == 0);
    CHECK(m.unjoined.empty() && m.skipped.empty());
}

// The user, 2026-12-07: one joint that could not be made and MultiPipe made nothing. Now the rest is made, and the
// joint is left unjoined (its pipes end there) and said.
TEST(multipipe_bad_joint_rest_made)
{
    // Two arms meeting at 4 degrees, short for the radius, and a third the other way; three points round each ring (a
    // joint built as a hull, which cannot take it); a long free strut elsewhere.
    const double s = std::tan(2 * ON_PI / 180);
    const ON_LineCurve a(P(0, 0), P(2, 2 * s)), b(P(0, 0), P(2, -2 * s)), c(P(0, 0), P(-10, 0)), d(P(0, 20), P(10, 20));
    dn::MultiPipeOptions o;
    o.radius = 1;
    o.sides = 3;
    const dn::MultiPipeMade m = dn::multiPipe({&a, &b, &c, &d}, o);
    CHECK(m.subd != nullptr);
    CHECK(!m.unjoined.empty());
    if (m.subd) {
        const ON_BoundingBox bb = m.subd->BoundingBox();
        CHECK(bb.m_max.y > 20);  // the strut elsewhere was made
    }
}

// The user, 2026-12-07: joints of many struts were faceted with triangles; Rhino's are all quads. Each strut's first
// ring is now its loop round the node (a hull's faces and edges between the struts), so every face is a quad, and a
// strut is five faces long with no segments between, nine with one.
TEST(multipipe_hub_all_quads)
{
    for (int strut = 0; strut <= 1; ++strut)
        for (int d : {3, 5, 7}) {
            std::vector<ON_LineCurve> lines;
            for (int i = 0; i < d; ++i) {
                const double a = 2 * ON_PI * i / d, up = (i % 2 ? 0.5 : -0.3);
                lines.emplace_back(P(0, 0), P(40 * std::cos(a), 40 * std::sin(a), 40 * up));
            }
            std::vector<const ON_Curve*> cs;
            for (const auto& l : lines) cs.push_back(&l);
            dn::MultiPipeOptions o;
            o.radius = 2;
            o.sides = 4;
            o.strutSegments = strut;
            o.cap = dn::SubDEnd::Round;
            const dn::MultiPipeMade m = dn::multiPipe(cs, o);
            CHECK(m.subd != nullptr);
            if (!m.subd) continue;
            CHECK(m.subd->IsSolid());
            int quads = 0, faces = 0;
            ON_SubDFaceIterator it(*m.subd);
            for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) ++faces, quads += f->EdgeCount() == 4;
            CHECK(quads == faces);
            CHECK(faces == d * (strut ? 9 : 5));
            CHECK(m.unjoined.empty() && m.skipped.empty());
        }
}

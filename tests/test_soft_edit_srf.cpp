// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SoftEditSrf (docs/commands/soft_edit_srf.md, section 5).
#include <chrono>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Meshing.h"
#include "core/SoftEdit.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A flat w x h surface of nu x nv control points (cubic), its parameters 0..1 both ways.
std::unique_ptr<ON_Brep> flat(double w, double h, int nu, int nv)
{
    auto s = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    ON_MakeClampedUniformKnotVector(4, nu, s->m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, nv, s->m_knot[1], 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, P(w * i / (nu - 1), h * j / (nv - 1)));
    s->SetDomain(0, 0, 1);
    s->SetDomain(1, 0, 1);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    b->Create(srf);
    return b;
}

// The height of the brep's surface above (x, y).
double heightAt(const ON_Brep& b, double x, double y)
{
    const ON_Surface& s = *b.m_F[0].SurfaceOf();
    double u = 0, v = 0;
    dn::nearestOnSurface(s, P(x, y, 0), u, v);
    // Walk to the point right above (x, y): a few Newton steps in the plane.
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint p;
        ON_3dVector su, sv;
        s.Ev1Der(u, v, p, su, sv);
        const double dx = x - p.x, dy = y - p.y, det = su.x * sv.y - su.y * sv.x;
        if (std::abs(det) < 1e-300) break;
        u += (dx * sv.y - dy * sv.x) / det;
        v += (su.x * dy - su.y * dx) / det;
    }
    return s.PointAt(u, v).z;
}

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
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
};

}  // namespace

TEST(soft_edit_srf_1_3)
{
    // 1: a 20 x 20 flat surface (20 x 20 points), the middle pulled up 3, length 5: lands; round; nothing moves far off.
    const auto plane = flat(20, 20, 20, 20);
    dn::SoftEditSrfResult r = dn::softEditSurface(*plane, P(10, 10), ON_3dVector(0, 0, 3), 5, false, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    if (r.brep) {
        CHECK(std::abs(heightAt(*r.brep, 10, 10) - 3) < 1e-6);
        const double e = heightAt(*r.brep, 13, 10), n = heightAt(*r.brep, 10, 13), w = heightAt(*r.brep, 7, 10), s = heightAt(*r.brep, 10, 7);
        CHECK(e > 0.3 && std::abs(e - n) < 1e-3 && std::abs(e - w) < 1e-3 && std::abs(e - s) < 1e-3);
        const double diag = heightAt(*r.brep, 10 + 3 / std::sqrt(2.0), 10 + 3 / std::sqrt(2.0));
        CHECK(std::abs(diag - e) < 0.15 * e);  // round, not square
        for (const auto& q : {P(1, 1), P(19, 10), P(10, 1.5), P(2, 18)}) CHECK(std::abs(heightAt(*r.brep, q.x, q.y)) < 1e-9);
    }
    // 2: a long strip 40 x 10 on parameters 0..1 both ways: still round (measured on the surface, not in u, v).
    const auto strip = flat(40, 10, 40, 10);
    dn::SoftEditSrfResult t = dn::softEditSurface(*strip, P(20, 5), ON_3dVector(0, 0, 2), 4, false, 0.001);
    CHECK(t.brep != nullptr);
    if (t.brep) {
        const double along = heightAt(*t.brep, 22, 5), across = heightAt(*t.brep, 20, 7);
        CHECK(along > 0.2 && std::abs(along - across) < 0.15 * along);
    }
    // 3: 4 x 4 points: rows added, the corners stay.
    const auto few = flat(20, 20, 4, 4);
    dn::SoftEditSrfResult f = dn::softEditSurface(*few, P(10, 10), ON_3dVector(0, 0, 3), 5, false, 0.001);
    CHECK(f.brep && f.rowsAdded > 0 && std::abs(heightAt(*f.brep, 10, 10) - 3) < 1e-6);
    CHECK(f.brep && std::abs(heightAt(*f.brep, 1, 1)) < 1e-9 && std::abs(heightAt(*f.brep, 19, 19)) < 1e-9);
}

TEST(soft_edit_srf_5_8)
{
    // 5: a cylinder pulled next to its seam: both sides follow, still closed round.
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 10), 20);
    ON_NurbsSurface cs;
    cyl.GetNurbForm(cs);
    auto cb = std::make_unique<ON_Brep>();
    ON_Surface* csrf = new ON_NurbsSurface(cs);
    cb->Create(csrf);
    const ON_3dPoint at = P(10 * std::cos(0.05), 10 * std::sin(0.05), 10);
    dn::SoftEditSrfResult c = dn::softEditSurface(*cb, at, ON_3dVector(3, 0, 0), 6, false, 0.001);
    CHECK(c.brep && c.brep->IsValid());
    if (c.brep) {
        const ON_Surface& s = *c.brep->m_F[0].SurfaceOf();
        CHECK(s.IsClosed(0) || s.IsClosed(1));
        auto radiusAt = [&](double angle) {
            double best = 0, bestCos = -2;
            for (int i = 0; i <= 400; ++i)
                for (int j = 0; j <= 40; ++j) {
                    const ON_3dPoint p = s.PointAt(s.Domain(0).ParameterAt(i / 400.0), s.Domain(1).ParameterAt(j / 40.0));
                    if (std::abs(p.z - 10) > 0.3) continue;
                    ON_3dVector u(p.x, p.y, 0);
                    u.Unitize();
                    const double cosA = u * ON_3dVector(std::cos(angle), std::sin(angle), 0);
                    if (cosA > bestCos) bestCos = cosA, best = std::hypot(p.x, p.y);
                }
            return best;
        };
        CHECK(radiusAt(0.25) > 10.3 && radiusAt(-0.25) > 10.3);
        CHECK(std::abs(radiusAt(ON_PI) - 10) < 0.01);
    }
    // 6: a trimmed face (a disc cut out of a plane): still trimmed, valid, the edge following the surface.
    std::unique_ptr<ON_Brep> disc(ON_BrepTrimmedPlane(ON_Plane::World_xy, ON_ArcCurve(ON_Circle(P(0, 0), 10))));
    CHECK(disc != nullptr);
    if (disc) {
        dn::SoftEditSrfResult d = dn::softEditSurface(*disc, P(0, 0), ON_3dVector(0, 0, 2), 4, false, 0.001);
        CHECK(d.brep && d.brep->IsValid() && d.brep->m_T.Count() == disc->m_T.Count());
        if (d.brep) {
            const ON_Surface& s = *d.brep->m_F[0].SurfaceOf();
            double u = 0, v = 0;
            dn::nearestOnSurface(s, P(0, 0, 2), u, v);
            CHECK(s.PointAt(u, v).DistanceTo(P(0, 0, 2)) < 1e-6);
            for (int e = 0; e < d.brep->m_E.Count(); ++e) CHECK(std::abs(d.brep->m_E[e].PointAt(d.brep->m_E[e].Domain().Mid()).z) < 1e-3);
        }
    }
    // 7: edges fixed, a reach bigger than the surface: lands, the edges stay flat.
    const auto plane = flat(20, 20, 12, 12);
    dn::SoftEditSrfResult e = dn::softEditSurface(*plane, P(8, 8), ON_3dVector(0, 0, 2), 100, true, 0.001);
    CHECK(e.brep && std::abs(heightAt(*e.brep, 8, 8) - 2) < 1e-6);
    if (e.brep)
        for (int k = 0; k < e.brep->m_E.Count(); ++k)
            for (double f : {0.1, 0.5, 0.9}) CHECK(std::abs(e.brep->m_E[k].PointAt(e.brep->m_E[k].Domain().ParameterAt(f)).z) < 1e-9);
    // 8: a box (a polysurface): refused.
    ON_3dPoint corners[8] = {P(0, 0), P(5, 0), P(5, 5), P(0, 5), P(0, 0, 5), P(5, 0, 5), P(5, 5, 5), P(0, 5, 5)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    dn::SoftEditSrfResult x = dn::softEditSurface(*box, P(2.5, 2.5, 5), ON_3dVector(0, 0, 1), 2, false, 0.001);
    CHECK(!x.brep && x.why.find("single surface") != std::string::npos);
}

TEST(soft_edit_srf_4_9_10_command)
{
    Session s;
    const auto id = s.doc.add(*flat(20, 20, 20, 20));
    // 4: a typed number: that far along the normal.
    s.type({"SoftEditSrf"});
    s.run.input(dn::Input::pickedFace(id, 0, P(10, 10)));
    s.type({"Length", "5", "2"});
    CHECK(!s.run.active() && std::abs(heightAt(*s.brep(id), 10, 10) - 2) < 1e-6);
    s.type({"Undo"});
    CHECK(std::abs(heightAt(*s.brep(id), 10, 10)) < 1e-9);
    // 10: the length remembered.
    s.type({"SoftEditSrf"});
    bool five = false;
    for (const auto& o : s.run.prompt().options) five = five || (o.name == "Length" && o.value == "5");
    CHECK(five);
    // 9: Copy: the original stays. Esc: nothing.
    s.run.input(dn::Input::pickedFace(id, 0, P(10, 10)));
    s.type({"Copy"});
    s.run.input(dn::Input::picked(P(10, 10, -1)));
    CHECK(s.doc.objects().size() == 2 && std::abs(heightAt(*s.brep(id), 10, 10)) < 1e-9);
    s.type({"SoftEditSrf"});
    s.run.input(dn::Input::pickedFace(id, 0, P(10, 10)));
    s.run.input(dn::Input::escape());
    CHECK(std::abs(heightAt(*s.brep(id), 10, 10)) < 1e-9);
    // A face of a box: said, not taken.
    ON_3dPoint corners[8] = {P(30, 0), P(35, 0), P(35, 5), P(30, 5), P(30, 0, 5), P(35, 0, 5), P(35, 5, 5), P(30, 5, 5)};
    const auto box = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(corners)));
    s.said.clear();
    s.type({"SoftEditSrf"});
    s.run.input(dn::Input::pickedFace(box, 0, P(32, 2, 0)));
    CHECK(s.said.find("single surface") != std::string::npos && s.run.active());
    s.run.input(dn::Input::escape());
}

TEST(soft_edit_srf_sideways_meshes)
{
    // Pulled sideways (a target clicked in Top), the surface folds over itself; its display mesh used to refine there
    // without end (the normal turns right round however small the cells) and the program hung on drawing it.
    const auto plane = flat(20, 20, 20, 20);
    dn::SoftEditSrfResult r = dn::softEditSurface(*plane, P(10, 10), ON_3dVector(3, 0, 0), 5, false, 0.001);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        const auto t0 = std::chrono::steady_clock::now();
        const ON_Mesh m = dn::closedMesh(*r.brep, dn::displaySettings(*r.brep));
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(m.FaceCount() > 0 && m.FaceCount() < 100000 && s < testing::loadScaled(5));
    }
}

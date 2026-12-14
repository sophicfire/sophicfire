// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39K-bug (docs/commands/batch39_plan.md): bugs met in the image tasks, the core's side: a stretch that would move
// another part of the solid (an L's upright) is refused, so the face is moved on its own; picking a SubD's faces by
// position has a tolerance in scale with the object; a socket takes only the end faces; a recess's depth is its rim to
// its floor. Every model is made here.
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/MoveFace.h"
#include "core/Openings.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDRegions.h"
#include "core/SurfaceTools.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

constexpr double kTol = 0.001;

struct Session39k {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId box(int nx, int ny, int nz, const char* a, const char* b, const char* h)
    {
        dn::SubDFaceCounts c;
        c.x = nx, c.y = ny, c.z = nz;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
        type({"SubDBox", a, b, h});
        return doc.objects().back().id;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    int pick(dn::ObjectId id, int kind, const std::function<bool(const ON_3dPoint&, const ON_3dVector&)>& take)
    {
        const ON_SubD* s = subd(id);
        const dn::SubDNet net = dn::subdNet(*s);
        const dn::SubDIndex x = dn::subdIndex(*s);
        int n = 0;
        if (kind == dn::SubDPartFace) {
            for (size_t f = 0; f < net.faces.size(); ++f)
                if (take(net.center(int(f)), net.normal(int(f)))) doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[f]}), ++n;
        } else {
            for (size_t v = 0; v < net.pts.size(); ++v)
                if (take(net.pts[v], ON_3dVector::ZeroVector)) doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[v]}), ++n;
        }
        return n;
    }
};

}  // namespace

TEST(k39_stretch_refused_when_another_part_rises_above)
{
    // An L seen from the front: a base 100 long, 10 high, an upright 10 thick, 60 high; 40 deep.
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(100, 0, 0), ON_3dPoint(100, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 0, 60),
                          ON_3dPoint(0, 0, 60), ON_3dPoint(0, 0, 0)})
        pl.Append(p);
    std::string why;
    auto L = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 40, 0), true, kTol, why);
    CHECK(L != nullptr);
    if (!L) return;
    int baseTop = -1, uprightTop = -1;
    for (int i = 0; i < L->m_F.Count(); ++i) {
        const ON_BoundingBox b = L->m_F[i].BoundingBox();
        if (dn::outwardNormal(*L, i).z > 0.9) (b.m_max.z < 11 ? baseTop : uprightTop) = i;
    }
    CHECK(baseTop >= 0 && uprightTop >= 0);
    // The base's top: a stretch would lift the upright too: refused, with the reason.
    CHECK(!dn::stretchCut(*L, {baseTop}, kTol, why).has_value());
    CHECK(why.find("rise above") != std::string::npos);
    // The upright's top: nothing rises above it: the stretch stands.
    CHECK(dn::stretchCut(*L, {uprightTop}, kTol, why).has_value());
    // Pushed (planar here): only the base's top moves, the upright stays 60 high.
    dn::FaceDrag d;
    d.distance = 1;
    const dn::FaceDragResult r = dn::dragFaces(*L, {baseTop}, d, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        const ON_BoundingBox b = r.brep->BoundingBox();
        CHECK(std::abs(b.m_max.z - 60) < 1e-6);
    }
}

TEST(k39_subd_faces_by_position_have_a_tolerance_in_scale)
{
    Session39k s;
    const dn::ObjectId id = s.box(2, 2, 2, "-100,-100,0", "100,100,0", "305");
    // The top's middle point down 0.5: the four top faces' centres at 304.875.
    CHECK(s.pick(id, dn::SubDPartVertex, [](const ON_3dPoint& p, const ON_3dVector&) { return std::abs(p.x) < 1 && std::abs(p.y) < 1 && p.z > 300; }) == 1);
    s.type({"Move", "0,0,0", "0,0,-0.5"});
    const auto t = dn::partTopo(*s.doc.find(id));
    CHECK(t.has_value());
    if (!t) return;
    dn::json::Value where = dn::json::Value::object();
    where.set("z", dn::json::Value::number(305));
    const double tol = dn::partsWhereTolerance(*t, where);
    CHECK(tol > 0.5 && tol < 2);  // 0.2 % of the box's diagonal, less than a fifth of its shortest edge
    std::string why;
    const auto top = dn::partsWhere(*t, dn::PartKind::Face, where, &why);
    CHECK(top && top->size() == 4);
    dn::json::Value centre = dn::json::Value::object(), c = dn::json::Value::object();
    c.set("z", dn::json::Value::number(305));
    centre.set("centre", c);
    const auto byCentre = dn::partsWhere(*t, dn::PartKind::Face, centre, &why);
    CHECK(byCentre && byCentre->size() == 4);
    // tol= given: as before (0.01 does not reach 304.875).
    where.set("tol", dn::json::Value::number(0.01));
    const auto strict = dn::partsWhere(*t, dn::PartKind::Face, where, &why);
    CHECK(strict && strict->empty());
}

TEST(k39_socket_takes_the_end_faces_only)
{
    Session39k s;
    const dn::ObjectId id = s.box(3, 3, 1, "-300,-300,0", "300,300,0", "200");
    s.doc.setSelection({});
    CHECK(s.pick(id, dn::SubDPartFace, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.x > 0.9 && std::abs(c.y) < 1; }) == 1);
    s.type({"ExtrudeSubD", "Mode=Region", "300"});
    const dn::SubDNet net = dn::subdNet(*s.subd(id));
    // A box round the arm's end: its end face and the four sides' faces.
    std::vector<int> boxed;
    int end = -1;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint c = net.center(int(f));
        if (c.x > 440) boxed.push_back(int(f));
        if (c.x > 590) end = int(f);
    }
    CHECK(boxed.size() == 5 && end >= 0);
    std::vector<int> left;
    const std::vector<int> ends = dn::socketEndFaces(net, boxed, &left);
    CHECK(ends.size() == 1 && ends.front() == end);
    CHECK(left.size() == 4);
    // Faces at an end already (three arms' ends): all kept.
    CHECK(dn::socketEndFaces(net, {end}).size() == 1);
}

TEST(k39_recess_depth_is_rim_to_floor)
{
    Session39k s;
    const dn::ObjectId id = s.box(3, 3, 1, "-300,-300,0", "300,300,0", "200");
    s.doc.setSelection({});
    s.pick(id, dn::SubDPartFace, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.x > 0.9 && std::abs(c.y) < 1; });
    s.type({"ExtrudeSubD", "Mode=Region", "300"});
    s.doc.setSelection({});
    s.pick(id, dn::SubDPartFace, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.x > 0.9 && c.x > 590; });
    s.type({"ExtrudeSubD", "Mode=Region", "Inset=30", "-80"});
    const dn::OpeningsReport r = dn::openingsOf(*s.subd(id));
    CHECK(r.recesses.size() == 1);
    if (r.recesses.empty()) return;
    // Pushed in 80 on the control net: on the smooth surface the cup is a little shallower, but nowhere near the 15.8 the
    // enclosed places alone gave.
    const double depth = r.recesses[0].depth;
    std::printf("    recess: %.4g across, %.4g deep\n", r.recesses[0].width, depth);
    CHECK(depth > 50 && depth < 85);
    CHECK(r.text().find("rim to floor") != std::string::npos);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62C (docs/commands/batch62_live_modeling.md, "62C 活的参数关系"): named parameters with expressions, drivers,
// links to modifier values, history values, node sliders and transforms, kept constraints, MorphBlend, and the file.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/DesignOptions.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/LiveParams.h"
#include "core/Modifiers.h"
#include "core/PartNames.h"
#include "core/PartsByIndex.h"
#include "core/nodes/Expression.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace lp = dn::live;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool nearPt(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::setHistoryMessages([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Geometry& geo(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    ON_BoundingBox box(dn::ObjectId id) const { return doc.find(id)->geometry->BoundingBox(); }
};

dn::ObjectId addBox(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    doc.beginUndo("Box");
    const dn::ObjectId id = doc.add(*b);
    doc.endUndo();
    return id;
}

dn::ObjectId addCircle(dn::Document& doc, const ON_3dPoint& c, double r)
{
    ON_NurbsCurve nc;
    ON_Circle(ON_Plane(c, ON_3dVector::ZAxis), r).GetNurbForm(nc);
    doc.beginUndo("Circle");
    const dn::ObjectId id = doc.add(nc);
    doc.endUndo();
    return id;
}

lp::Param value(const std::string& name, double v)
{
    lp::Param p;
    p.name = name;
    p.value = v;
    return p;
}
lp::Param expr(const std::string& name, const std::string& e)
{
    lp::Param p;
    p.name = name;
    p.expr = e;
    return p;
}

double paramValue(const dn::Document& doc, const std::string& name)
{
    const lp::Evaluated e = lp::evaluate(lp::read(doc));
    return e.ok && e.values.count(name) ? e.values.at(name) : NAN;
}

lp::Target transformTarget(const char* key, int axis = 2)
{
    lp::Target t;
    t.kind = lp::TargetKind::Transform;
    t.key = key;
    t.axis = axis;
    return t;
}

// The largest distance between matching control points (curves, surfaces of each face, mesh vertices, SubD control net
// points, by component id); 1e300 when they do not match in kind or count.
double cvDiff(const ON_Geometry& a, const ON_Geometry& b)
{
    if (const auto* sa = ON_SubD::Cast(&a)) {
        const auto* sb = ON_SubD::Cast(&b);
        if (!sb || sa->VertexCount() != sb->VertexCount()) return 1e300;
        std::map<unsigned, ON_3dPoint> pa, pb;
        ON_SubDVertexIterator ia(*sa), ib(*sb);
        for (const ON_SubDVertex* v = ia.FirstVertex(); v; v = ia.NextVertex()) pa[v->m_id] = v->ControlNetPoint();
        for (const ON_SubDVertex* v = ib.FirstVertex(); v; v = ib.NextVertex()) pb[v->m_id] = v->ControlNetPoint();
        double w = 0;
        for (const auto& [id, p] : pa) {
            if (!pb.count(id)) return 1e300;
            w = std::max(w, p.DistanceTo(pb[id]));
        }
        return w;
    }
    if (const auto* ma = ON_Mesh::Cast(&a)) {
        const auto* mb = ON_Mesh::Cast(&b);
        if (!mb || ma->VertexCount() != mb->VertexCount()) return 1e300;
        double w = 0;
        for (int i = 0; i < ma->VertexCount(); ++i) w = std::max(w, ma->Vertex(i).DistanceTo(mb->Vertex(i)));
        return w;
    }
    const auto* ba = ON_Brep::Cast(&a);
    const auto* bb = ON_Brep::Cast(&b);
    if (!ba || !bb || ba->m_F.Count() != bb->m_F.Count()) return 1e300;
    double w = 0;
    for (int f = 0; f < ba->m_F.Count(); ++f) {
        ON_NurbsSurface x, y;
        if (!ba->m_F[f].SurfaceOf()->GetNurbForm(x) || !bb->m_F[f].SurfaceOf()->GetNurbForm(y) || x.CVCount(0) != y.CVCount(0) || x.CVCount(1) != y.CVCount(1))
            return 1e300;
        for (int i = 0; i < x.CVCount(0); ++i)
            for (int j = 0; j < x.CVCount(1); ++j) {
                ON_3dPoint p, q;
                x.GetCV(i, j, p), y.GetCV(i, j, q);
                w = std::max(w, p.DistanceTo(q));
            }
    }
    return w;
}

}  // namespace

// Expressions in the 43B language (Chinese names), drivers, a refused cycle naming its parameters, unknown names.
TEST(live_params_62c_1_expressions_drivers_cycles)
{
    // The Expression parser reads UTF-8 names and lists them.
    CHECK(near(*dn::nodes::evaluateExpression("层高 * 3", {{"层高", 3.6}}), 10.8));
    const auto names = dn::nodes::expressionNames("柱距 / 3 - 0.2 + max(层高, 2e-1) * pi");
    CHECK(names.size() == 2 && names[0] == "柱距" && names[1] == "层高");
    CHECK(!dn::nodes::evaluateExpression("x + 1", {}).has_value());  // still an unknown name

    Session s;
    std::string why;
    CHECK(lp::define(s.doc, value("层高", 3.6), &why));
    CHECK(lp::define(s.doc, value("柱距", 8.4), &why));
    CHECK(lp::define(s.doc, expr("柱高", "层高 * 3"), &why));
    CHECK(lp::define(s.doc, expr("窗宽", "柱距 / 3 - 0.2"), &why));
    CHECK(near(paramValue(s.doc, "柱高"), 10.8));
    CHECK(near(paramValue(s.doc, "窗宽"), 2.6));
    CHECK(lp::setValues(s.doc, {{"层高", 4}}, &why));
    CHECK(near(paramValue(s.doc, "柱高"), 12));
    // Set on a worked-out one is refused with what to do.
    CHECK(!lp::setValues(s.doc, {{"柱高", 1}}, &why) && has(why, "worked out"));

    // A cycle of three is refused and names them; nothing changed.
    CHECK(lp::define(s.doc, expr("甲", "乙 + 1"), &why) == false && has(why, "no parameter"));  // 乙 not there yet
    CHECK(lp::define(s.doc, value("丙", 1), &why));
    CHECK(lp::define(s.doc, expr("乙", "丙 * 2"), &why));
    CHECK(lp::define(s.doc, expr("甲", "乙 + 1"), &why));
    const size_t undoBefore = s.doc.undoCount();
    const std::string textBefore = lp::write(lp::read(s.doc));
    CHECK(!lp::define(s.doc, expr("丙", "甲 - 1"), &why));
    std::printf("    cycle refused: %s\n", why.c_str());
    CHECK(has(why, "cycle") && has(why, "甲") && has(why, "乙") && has(why, "丙"));
    CHECK(s.doc.undoCount() == undoBefore && lp::write(lp::read(s.doc)) == textBefore);
    CHECK(near(paramValue(s.doc, "甲"), 3));
    // Reading itself is a cycle too.
    CHECK(!lp::define(s.doc, expr("层高", "层高 + 1"), &why) && has(why, "层高 -> 层高"));

    // A driver: straight between its points, flat past the ends.
    CHECK(lp::define(s.doc, value("开合", 0), &why));
    CHECK(lp::drive(s.doc, "门角", "开合", {ON_2dPoint(0, 0), ON_2dPoint(1, 90), ON_2dPoint(0.5, 30)}, &why));
    CHECK(near(paramValue(s.doc, "门角"), 0));
    CHECK(lp::setValues(s.doc, {{"开合", 0.75}}, &why));
    CHECK(near(paramValue(s.doc, "门角"), 60));
    CHECK(lp::setValues(s.doc, {{"开合", 2}}, &why));
    CHECK(near(paramValue(s.doc, "门角"), 90));
    CHECK(!lp::drive(s.doc, "开合", "门角", {ON_2dPoint(0, 0), ON_2dPoint(1, 1)}, &why) && has(why, "cycle"));
    // Removing one that others read is refused.
    CHECK(!lp::removeParam(s.doc, "层高", &why) && has(why, "柱高"));
    CHECK(lp::removeParam(s.doc, "窗宽", &why));
    CHECK(!lp::read(s.doc).find("窗宽"));
}

// A three-storey building: 层高 drives the columns (construction history), the slabs (block instances) and the windows
// (transforms and a modifier); one parameter change is one undo step.
TEST(live_params_62c_2_three_storey_building)
{
    Session s;
    std::string why;
    CHECK(lp::define(s.doc, value("层高", 3.6), &why));
    CHECK(lp::define(s.doc, value("柱距", 8.4), &why));
    // Four columns: circles extruded with history (one run).
    std::vector<dn::ObjectId> circles;
    for (double x : {0.0, 8.4})
        for (double y : {0.0, 8.4}) circles.push_back(addCircle(s.doc, P(x, y), 0.25));
    dn::historySettings() = dn::HistorySettings{};
    dn::historySettings().record = true;
    s.doc.setSelection(circles);
    s.run.typed("ExtrudeCrv");
    s.run.input(dn::Input::typed("10.8"));
    std::vector<dn::ObjectId> columns;
    for (const dn::Object& o : s.doc.objects())
        if (dn::hasHistory(o)) columns.push_back(o.id);
    CHECK(columns.size() == 4);
    for (dn::ObjectId c : columns) {
        lp::Target t;
        t.kind = lp::TargetKind::History;
        t.key = "distance";
        CHECK(lp::link(s.doc, c, t, "层高 * 3", &why));
        if (!why.empty()) std::printf("    column link: %s\n", why.c_str());
    }
    // Slabs: a block, an instance on each floor.
    const dn::ObjectId slab0 = addBox(s.doc, P(-0.5, -0.5, -0.2), P(8.9, 8.9, 0));
    s.doc.beginUndo("Block");
    const dn::ObjectId inst0 = dn::makeBlock(s.doc, {slab0}, P(0, 0, 0), "Slab", &why);
    s.doc.endUndo();
    CHECK(inst0 != 0);
    const ON_UUID slabBlock = ON_InstanceRef::Cast(s.doc.find(inst0)->geometry.get())->m_instance_definition_uuid;
    std::vector<dn::ObjectId> slabs;
    for (int k = 1; k <= 3; ++k) {
        s.doc.beginUndo("Insert");
        slabs.push_back(dn::addInstance(s.doc, slabBlock, ON_Xform::TranslationTransformation(0, 0, 3.6 * k)));
        s.doc.endUndo();
        CHECK(lp::link(s.doc, slabs.back(), transformTarget("z"), "层高 * " + std::to_string(k), &why));
    }
    // Windows: a box on each floor, repeated along x by a modifier whose spacing is 柱距 / 3.
    std::vector<dn::ObjectId> windows;
    for (int k = 0; k < 3; ++k) {
        const double z = 3.6 * k + 0.9;
        const dn::ObjectId w = addBox(s.doc, P(0.8, -0.05, z), P(2.0, 0.05, z + 1.5));
        auto st = dn::stackOf(s.doc, *s.doc.find(w));
        dn::Modifier m = dn::defaultModifier(dn::ModKind::Repeat, s.geo(w), ON_Plane::World_xy);
        m.id = "m" + std::to_string(st->nextId++);
        CHECK(dn::setParam(m, "Count", "3", &s.doc, why) && dn::setParam(m, "Axis", "0", &s.doc, why) && dn::setParam(m, "Spacing", "2.8", &s.doc, why));
        st->layers.push_back(m);
        st->cache.resize(1);
        s.doc.beginUndo("AddModifier");
        CHECK(dn::applyStack(s.doc, w, st, &why));
        s.doc.endUndo();
        CHECK(lp::link(s.doc, w, transformTarget("z"), "层高 * " + std::to_string(k) + " + 0.9", &why));
        lp::Target sp;
        sp.kind = lp::TargetKind::Modifier;
        sp.key = "m1.Spacing";
        CHECK(lp::link(s.doc, w, sp, "柱距 / 3", &why));
        windows.push_back(w);
    }
    CHECK(near(s.box(windows[2]).m_min.z, 8.1, 1e-9) && near(s.box(windows[0]).m_max.x, 2.0 + 5.6, 1e-9));
    // What 层高 affects: the columns, slabs and windows.
    const auto aff = lp::affects(s.doc, lp::read(s.doc), "层高");
    CHECK(aff.size() == 4 + 3 + 3);

    // 层高 3.6 -> 4: one undo step.
    const size_t undoBefore = s.doc.undoCount();
    lp::Report rep;
    CHECK(lp::setValues(s.doc, {{"层高", 4}}, &why, &rep));
    CHECK(s.doc.undoCount() == undoBefore + 1);
    std::printf("    层高 = 4: %zu objects changed in one step (%s)\n", rep.changed.size(), s.doc.undoName().c_str());
    for (dn::ObjectId c : columns) CHECK(near(s.box(c).m_max.z, 12, 1e-6));
    for (int k = 1; k <= 3; ++k) {
        const auto* ref = ON_InstanceRef::Cast(s.doc.find(slabs[size_t(k - 1)])->geometry.get());
        CHECK(ref && near((ref->m_xform * P(0, 0, 0)).z, 4.0 * k));
    }
    for (int k = 0; k < 3; ++k) {
        CHECK(near(s.box(windows[size_t(k)]).m_min.z, 4.0 * k + 0.9));
        CHECK(s.doc.find(windows[size_t(k)])->modifiers != nullptr);  // the move kept the stack
    }
    CHECK(rep.changed.size() == 4 + 3 + 2);  // the ground floor's windows stay at 0.9
    // 柱距 changes the windows' repeat.
    CHECK(lp::setValues(s.doc, {{"柱距", 9}}, &why));
    CHECK(near(s.box(windows[1]).m_max.x, 2.0 + 6.0, 1e-9));
    // Undo: back to 3.6 everywhere in one step (and the stored value too).
    s.doc.undo();
    CHECK(near(s.box(windows[1]).m_max.x, 2.0 + 5.6, 1e-9));
    s.doc.undo();
    for (dn::ObjectId c : columns) CHECK(near(s.box(c).m_max.z, 10.8, 1e-6));
    CHECK(near(s.box(windows[1]).m_min.z, 4.5));
    CHECK(near(paramValue(s.doc, "层高"), 3.6));
    s.doc.redo();
    for (dn::ObjectId c : columns) CHECK(near(s.box(c).m_max.z, 12, 1e-6));
    CHECK(near(s.box(windows[2]).m_min.z, 8.9));
    dn::historySettings() = dn::HistorySettings{};
}

// A door: 开合 0..1 drives the leaf's swing, the hinge's leaf and the handle (its own turn, and following the leaf).
TEST(live_params_62c_3_door_swing)
{
    Session s;
    std::string why;
    const dn::ObjectId door = addBox(s.doc, P(0, 0, 0), P(0.9, 0.04, 2.1));
    const dn::ObjectId hinge = addBox(s.doc, P(-0.02, -0.01, 1.0), P(0.08, 0.0, 1.12));
    const dn::ObjectId handle = addBox(s.doc, P(0.72, 0.04, 1.0), P(0.86, 0.07, 1.03));
    const ON_3dPoint spindle(0.84, 0.055, 1.015);
    std::unique_ptr<ON_Geometry> handle0(s.geo(handle).Duplicate()), door0(s.geo(door).Duplicate()), hinge0(s.geo(hinge).Duplicate());
    CHECK(lp::define(s.doc, value("开合", 0), &why));
    CHECK(lp::drive(s.doc, "门角", "开合", {ON_2dPoint(0, 0), ON_2dPoint(0.5, 30), ON_2dPoint(1, 90)}, &why));
    CHECK(lp::drive(s.doc, "铰链角", "开合", {ON_2dPoint(0, 0), ON_2dPoint(0.5, 30), ON_2dPoint(1, 90)}, &why));
    CHECK(lp::drive(s.doc, "把手角", "开合", {ON_2dPoint(0, 0), ON_2dPoint(0.5, -45), ON_2dPoint(1, 0)}, &why));
    CHECK(lp::link(s.doc, door, transformTarget("rotate"), "门角", &why, nullptr, P(0, 0, 0)));
    CHECK(lp::link(s.doc, hinge, transformTarget("rotate"), "铰链角", &why, nullptr, P(0, 0, 0)));
    CHECK(lp::link(s.doc, handle, transformTarget("rotate", 1), "把手角", &why, nullptr, spindle));
    lp::Constraint f;
    f.kind = lp::ConstraintKind::Follow;
    f.a = s.doc.find(handle)->uuid;
    f.b = s.doc.find(door)->uuid;
    CHECK(lp::keep(s.doc, f, &why));
    auto expected = [&](const ON_Geometry& g0, double doorDeg, double handleDeg, bool isHandle) {
        std::unique_ptr<ON_Geometry> g(g0.Duplicate());
        if (isHandle) {
            ON_Xform r;
            r.Rotation(handleDeg * ON_PI / 180, ON_3dVector::YAxis, spindle);
            g->Transform(r);
        }
        ON_Xform d;
        d.Rotation(doorDeg * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        g->Transform(d);
        return g->BoundingBox();
    };
    for (double t : {0.0, 0.5, 1.0, 0.5, 0.0}) {
        CHECK(lp::setValues(s.doc, {{"开合", t}}, &why));
        const double deg = t == 0 ? 0 : t == 0.5 ? 30 : 90, hdeg = t == 0.5 ? -45 : 0;
        const ON_BoundingBox d = s.box(door), h = s.box(hinge), k = s.box(handle);
        const ON_BoundingBox de = expected(*door0, deg, 0, false), he = expected(*hinge0, deg, 0, false), ke = expected(*handle0, deg, hdeg, true);
        const bool ok = nearPt(d.m_min, de.m_min, 1e-9) && nearPt(d.m_max, de.m_max, 1e-9) && nearPt(h.m_min, he.m_min, 1e-9) &&
                        nearPt(h.m_max, he.m_max, 1e-9) && nearPt(k.m_min, ke.m_min, 1e-9) && nearPt(k.m_max, ke.m_max, 1e-9);
        CHECK(ok);
        // The leaf's far edge: (0.9 cos, 0.9 sin) of the swing.
        const ON_3dVector x = s.doc.find(door)->frame.xaxis;
        CHECK(near(x.x, std::cos(deg * ON_PI / 180), 1e-12) && near(x.y, std::sin(deg * ON_PI / 180), 1e-12));
        std::printf("    开合 %.1f: door %.0f deg, handle %.0f deg: %s\n", t, deg, hdeg, ok ? "placed right" : "WRONG");
    }
}

// A part mated on a box's top: the box pushed taller, the part goes up; moved sideways, it goes along; the top face cut
// away, the constraint stops and says why, the part stays.
TEST(live_params_62c_4_mate_on_top)
{
    Session s;
    std::string why;
    s.run.typed("Box");
    s.run.typed("0,0");
    s.run.typed("10,10");
    s.run.typed("5");
    const dn::ObjectId box = s.last();
    const dn::ObjectId part = addBox(s.doc, P(2, 3, 5), P(4, 5, 7));
    // "keep this" from what relations reads: the part's bottom on the box's top.
    std::string id;
    CHECK(lp::keepRelation(s.doc, part, box, "", 0, &why, &id));
    if (!why.empty()) std::printf("    keep: %s\n", why.c_str());
    const lp::Set set = lp::read(s.doc);
    CHECK(set.constraints.size() == 1 && set.constraints[0].kind == lp::ConstraintKind::Mate && set.constraints[0].faceA == "bottom" &&
          set.constraints[0].faceB == "top");
    CHECK(has(lp::constraintsInfo(s.doc).json(), "\"holds\":true"));
    // Pushed taller by 3: the part follows up.
    std::string w;
    const auto top = dn::resolveParts(s.doc, *s.doc.find(box), true, {dn::PartRef(std::string("top"))}, w);
    CHECK(w.empty() && top.size() == 1);
    const auto pushed = dn::pushFaces(s.doc, box, top, 3, dn::PushBoolean::None);
    CHECK(pushed.changed);
    CHECK(near(s.box(box).m_max.z, 8, 1e-9));
    CHECK(near(s.box(part).m_min.z, 8, 1e-9) && near(s.box(part).m_max.z, 10, 1e-9) && near(s.box(part).m_min.x, 2, 1e-9));
    // Undo takes both back.
    s.doc.undo();
    CHECK(near(s.box(part).m_min.z, 5, 1e-9));
    s.doc.redo();
    CHECK(near(s.box(part).m_min.z, 8, 1e-9));
    // The box moved sideways: the part goes along.
    {
        s.doc.beginUndo("Move");
        std::unique_ptr<ON_Geometry> g(s.geo(box).Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(5, 0, 0);
        g->Transform(xf);
        s.doc.replace(box, *g, &xf);
        s.doc.endUndo();
    }
    CHECK(near(s.box(part).m_min.x, 7, 1e-9) && near(s.box(part).m_min.z, 8, 1e-9));
    // The top cut away (the face deleted): the constraint stops and says why; the part stays.
    const ON_BoundingBox before = s.box(part);
    {
        std::unique_ptr<ON_Brep> b(ON_Brep::Cast(s.geo(box).Duplicate()));
        const auto t2 = dn::resolveParts(s.doc, *s.doc.find(box), true, {dn::PartRef(std::string("top"))}, w);
        CHECK(t2.size() == 1);
        b->DeleteFace(b->m_F[t2[0]], true);
        b->Compact();
        s.doc.beginUndo("DeleteFace");
        s.doc.replace(box, *b);
        // The box moved up too in the same step (if the part followed, it would move).
        std::unique_ptr<ON_Geometry> g(s.geo(box).Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(0, 0, 2);
        g->Transform(xf);
        s.doc.replace(box, *g, &xf);
        s.doc.endUndo();
    }
    const ON_BoundingBox after = s.box(part);
    CHECK(nearPt(before.m_min, after.m_min) && nearPt(before.m_max, after.m_max));
    const std::string info = lp::constraintsInfo(s.doc).json();
    std::printf("    stopped: %s\n", info.c_str());
    CHECK(has(info, "\"holds\":false") && has(info, "top") && has(info, "stays where it is"));
    CHECK(has(s.said, "stopped") && has(s.said, "top"));
    // Released: gone from the list.
    CHECK(lp::release(s.doc, id, 0, &why) == 1);
    CHECK(lp::read(s.doc).constraints.empty());
    // A loop of objects following each other is refused.
    const dn::ObjectId a = addBox(s.doc, P(20, 0, 0), P(21, 1, 1)), b = addBox(s.doc, P(30, 0, 0), P(31, 1, 1));
    lp::Constraint f;
    f.kind = lp::ConstraintKind::Follow;
    f.a = s.doc.find(a)->uuid, f.b = s.doc.find(b)->uuid;
    CHECK(lp::keep(s.doc, f, &why));
    std::swap(f.a, f.b);
    CHECK(!lp::keep(s.doc, f, &why) && has(why, "loop"));
}

// MorphBlend: at 0 and 1 it is the two shapes exactly (SubD, mesh, surface); between, between; a different topology is
// said; two design options blended 30 %.
TEST(live_params_62c_5_morph_blend)
{
    Session s;
    std::string why;
    // SubD versions.
    s.run.typed("SubDBox");
    s.run.typed("0,0,0");
    s.run.typed("4,4,0");
    s.run.typed("4");
    const dn::ObjectId a = s.last();
    std::unique_ptr<ON_SubD> bv(ON_SubD::Cast(s.geo(a).Duplicate()));
    CHECK(bv != nullptr);
    {
        ON_SubDVertexIterator it(*bv);
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) {
            ON_3dPoint p = v->ControlNetPoint();
            p.z += p.z > 2 ? 3 + 0.5 * p.x : 0;
            const_cast<ON_SubDVertex*>(v)->SetControlNetPoint(p, true);
        }
        bv->ClearEvaluationCache();
    }
    s.doc.beginUndo("Add");
    const dn::ObjectId b = s.doc.add(*bv);
    s.doc.endUndo();
    auto blendAt = [&](dn::ObjectId on, dn::ObjectId target, double w) {
        auto st = dn::stackOf(s.doc, *s.doc.find(on));
        dn::Modifier m = dn::defaultModifier(dn::ModKind::MorphBlend, s.geo(on), ON_Plane::World_xy);
        m.id = "m" + std::to_string(st->nextId++);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.17g", w);
        const bool set = dn::setParam(m, "Target", "#" + std::to_string(target), &s.doc, why) && dn::setParam(m, "Weight", buf, &s.doc, why);
        CHECK(set);
        if (!set) std::printf("    blend %llu -> %llu: %s\n", (unsigned long long)on, (unsigned long long)target, why.c_str());
        st->layers = {m};
        st->cache.assign(1, {});
        dn::StackResult r = dn::evaluateStack(*st, s.doc.absoluteTolerance(), true);
        return r;
    };
    {
        auto r0 = blendAt(a, b, 0), r1 = blendAt(a, b, 1), r3 = blendAt(a, b, 0.3);
        CHECK(r0.problems.empty() && r1.problems.empty() && r3.problems.empty());
        CHECK(cvDiff(*r0.geometry, s.geo(a)) == 0);
        CHECK(cvDiff(*r1.geometry, s.geo(b)) == 0);
        const double d3a = cvDiff(*r3.geometry, s.geo(a)), d3b = cvDiff(*r3.geometry, s.geo(b));
        CHECK(d3a > 0 && d3b > 0 && near(d3a / (d3a + d3b), 0.3, 1e-9));
        std::printf("    SubD: weight 0 and 1 differ from the shapes by %g and %g; 0.3 is %.3f of the way\n", cvDiff(*r0.geometry, s.geo(a)),
                    cvDiff(*r1.geometry, s.geo(b)), d3a / (d3a + d3b));
    }
    // Meshes.
    {
        auto grid = [](double lift) {
            ON_Mesh m;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) m.SetVertex(j * 4 + i, ON_3dPoint(i, j, lift * (j * 4 + i)));
            int f = 0;
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i) m.SetQuad(f++, j * 4 + i, j * 4 + i + 1, j * 4 + i + 5, j * 4 + i + 4);
            m.ComputeVertexNormals();
            return m;
        };
        const ON_Mesh m1 = grid(0), m2 = grid(0.37);
        s.doc.beginUndo("Add");
        const dn::ObjectId ma = s.doc.add(m1), mb = s.doc.add(m2);
        s.doc.endUndo();
        auto r0 = blendAt(ma, mb, 0), r1 = blendAt(ma, mb, 1);
        CHECK(cvDiff(*r0.geometry, m1) == 0 && cvDiff(*r1.geometry, m2) == 0);
        // A different topology: said, passed on.
        ON_Mesh m3(m1);  // one quad split in two: another topology
        m3.SetTriangle(0, 0, 1, 5);
        m3.SetTriangle(9, 0, 5, 4);
        m3.ComputeVertexNormals();
        s.doc.beginUndo("Add");
        const dn::ObjectId mc = s.doc.add(m3);
        s.doc.endUndo();
        auto bad = blendAt(ma, mc, 0.5);
        CHECK(!bad.problems.empty() && has(bad.problems.front(), "topology"));
        std::printf("    mesh with another topology: %s\n", bad.problems.empty() ? "" : bad.problems.front().c_str());
    }
    // Surfaces with the same control points.
    {
        auto patch = [&](double bump) {
            ON_NurbsSurface ns(3, false, 4, 4, 5, 5);
            for (int i = 0; i < 7; ++i) ns.SetKnot(0, i, i < 3 ? 0 : i > 3 ? 2 : 1), ns.SetKnot(1, i, i < 3 ? 0 : i > 3 ? 2 : 1);
            for (int i = 0; i < 5; ++i)
                for (int j = 0; j < 5; ++j) ns.SetCV(i, j, ON_3dPoint(i, j, (i == 2 && j == 2) ? bump : 0.1 * i * j * (bump > 0 ? 1 : 0)));
            ON_Brep br;
            br.NewFace(ns);
            return br;
        };
        const ON_Brep s1 = patch(0), s2 = patch(3);
        s.doc.beginUndo("Add");
        const dn::ObjectId sa = s.doc.add(s1), sb = s.doc.add(s2);
        s.doc.endUndo();
        auto r0 = blendAt(sa, sb, 0), r1 = blendAt(sa, sb, 1);
        CHECK(r0.problems.empty() && r1.problems.empty());
        CHECK(cvDiff(*r0.geometry, s.geo(sa)) == 0 && cvDiff(*r1.geometry, s.geo(sb)) == 0);
    }
    // On the object through the stack, then the weight bound to a parameter.
    {
        auto st = dn::stackOf(s.doc, *s.doc.find(a));
        dn::Modifier m = dn::defaultModifier(dn::ModKind::MorphBlend, s.geo(a), ON_Plane::World_xy);
        m.id = "m" + std::to_string(st->nextId++);
        CHECK(dn::setParam(m, "Target", "#" + std::to_string(b), &s.doc, why) && dn::setParam(m, "Weight", "0", &s.doc, why));
        st->layers.push_back(m);
        st->cache.resize(1);
        s.doc.beginUndo("AddModifier");
        CHECK(dn::applyStack(s.doc, a, st, &why));
        s.doc.endUndo();
        CHECK(lp::define(s.doc, value("混合", 0.3), &why));
        lp::Target t;
        t.kind = lp::TargetKind::Modifier;
        t.key = "m1.Weight";
        CHECK(lp::link(s.doc, a, t, "混合", &why));
        CHECK(near(*dn::stackNumber(*s.doc.find(a), "m1.Weight"), 0.3));
        CHECK(lp::setValues(s.doc, {{"混合", 1}}, &why));
        CHECK(cvDiff(s.geo(a), s.geo(b)) == 0);
        CHECK(lp::setValues(s.doc, {{"混合", 0}}, &why));
        CHECK(cvDiff(s.geo(a), *s.doc.find(a)->modifiers->base) == 0);
    }
    // Card 51C: 30 % between option A and option B.
    {
        s.run.typed("SubDBox");
        s.run.typed("10,0,0");
        s.run.typed("14,4,0");
        s.run.typed("4");
        const dn::ObjectId oa = s.last();
        std::unique_ptr<ON_SubD> ob(ON_SubD::Cast(s.geo(oa).Duplicate()));
        ON_SubDVertexIterator it(*ob);
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) {
            ON_3dPoint p = v->ControlNetPoint();
            if (p.z > 2) p.z += 6;
            const_cast<ON_SubDVertex*>(v)->SetControlNetPoint(p, true);
        }
        ob->ClearEvaluationCache();
        s.doc.beginUndo("Add");
        const dn::ObjectId obId = s.doc.add(*ob);
        s.doc.endUndo();
        s.doc.beginUndo("Options");
        CHECK(dn::options::createGroup(s.doc, "Tower", {"A", "B"}, &why));
        CHECK(dn::options::put(s.doc, "Tower", "A", {oa}, &why) == 1);
        CHECK(dn::options::put(s.doc, "Tower", "B", {obId}, &why) == 1);
        s.doc.endUndo();
        CHECK(lp::optionCounterpart(s.doc, oa, "Tower/B", &why) == obId);
        const ON_BoundingBox h0 = s.box(oa), h1 = s.box(obId);
        const auto changed = lp::blendOptions(s.doc, "Tower", "A", "B", 0.3, &why);
        CHECK(changed.size() == 1);
        if (changed.empty()) std::printf("    blend options: %s\n", why.c_str());
        const double top = s.box(oa).m_max.z;
        CHECK(near(top, h0.m_max.z + 0.3 * (h1.m_max.z - h0.m_max.z), 1e-6));
        std::printf("    option A 30%% toward B: top %.3f (A %.3f, B %.3f)\n", top, h0.m_max.z, h1.m_max.z);
    }
}

// Saved and read back: parameters, links, drivers and constraints, still live; a file without them opens as before; a
// node graph slider follows a parameter.
TEST(live_params_62c_6_file_round_trip_and_sliders)
{
    Session s;
    std::string why;
    CHECK(lp::define(s.doc, value("层高", 3.6), &why));
    CHECK(lp::define(s.doc, expr("柱高", "层高 * 3"), &why));
    CHECK(lp::define(s.doc, value("开合", 0.5), &why));
    CHECK(lp::drive(s.doc, "门角", "开合", {ON_2dPoint(0, 0), ON_2dPoint(1, 90)}, &why));
    const dn::ObjectId w = addBox(s.doc, P(0, 0, 0.9), P(1, 0.1, 2.4));
    CHECK(lp::link(s.doc, w, transformTarget("z"), "层高 + 0.9", &why));
    s.run.typed("Box");
    s.run.typed("0,10");
    s.run.typed("10,20");
    s.run.typed("5");
    const dn::ObjectId base = s.last();
    const dn::ObjectId part = addBox(s.doc, P(2, 12, 5), P(3, 13, 6));
    CHECK(lp::keepRelation(s.doc, part, base, "contact", 0, &why));
    // A node graph with a named slider, bound to 层高.
    {
        dn::nodes::Graph g;
        const auto req = dn::json::parse(R"({"nodes": [{"name": "Height", "kind": "slider", "set": {"Value": 1}}]})");
        CHECK(req.has_value());
        const auto b = dn::nodes::buildGraph(g, *req);
        CHECK(b.ok);
        if (!b.ok) std::printf("    graph: %s\n", b.error.c_str());
        s.doc.setNodeGraph(dn::nodes::writeGraph(g));
        lp::Target t;
        t.kind = lp::TargetKind::Slider;
        t.key = "Height";
        CHECK(lp::link(s.doc, 0, t, "柱高", &why));
        if (!why.empty()) std::printf("    slider: %s\n", why.c_str());
        CHECK(near(*lp::sliderValueInGraph(s.doc.nodeGraph(), "Height"), 10.8, 1e-9));
    }
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_live_params_62c.3dm").string();
    CHECK(dn::write3dm(s.doc, path, &why));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &why));
    const lp::Set a = lp::read(s.doc), b = lp::read(back);
    CHECK(b.params.size() == 4 && b.links.size() == 2 && b.constraints.size() == 1);
    CHECK(lp::write(a) == lp::write(b));
    CHECK(b.find("门角") && b.find("门角")->from == "开合" && b.find("门角")->curve.size() == 2 && b.find("柱高")->expr == "层高 * 3");
    // Still live after reading: 层高 moves the window, the box pushed moves the part.
    dn::ObjectId win = 0, baseB = 0, partB = 0;
    for (const dn::Object& o : back.objects()) {
        if (o.uuid == s.doc.find(w)->uuid) win = o.id;
        if (o.uuid == s.doc.find(base)->uuid) baseB = o.id;
        if (o.uuid == s.doc.find(part)->uuid) partB = o.id;
    }
    CHECK(win && baseB && partB);
    CHECK(lp::setValues(back, {{"层高", 4}}, &why));
    CHECK(near(back.find(win)->geometry->BoundingBox().m_min.z, 4.9));
    CHECK(near(*lp::sliderValueInGraph(back.nodeGraph(), "Height"), 12, 1e-9));
    std::string w3;
    const auto top = dn::resolveParts(back, *back.find(baseB), true, {dn::PartRef(std::string("top"))}, w3);
    CHECK(top.size() == 1);
    CHECK(dn::pushFaces(back, baseB, top, 2, dn::PushBoolean::None).changed);
    CHECK(near(back.find(partB)->geometry->BoundingBox().m_min.z, 7, 1e-9));
    std::filesystem::remove(path);
    // A file without them: nothing there, nothing changes.
    dn::Document plain;
    addBox(plain, P(0, 0, 0), P(1, 1, 1));
    const std::string path2 = (std::filesystem::temp_directory_path() / "dnurbs_live_params_62c_plain.3dm").string();
    CHECK(dn::write3dm(plain, path2, &why));
    dn::Document plainBack;
    CHECK(dn::read3dm(plainBack, path2, &why));
    CHECK(lp::read(plainBack).empty() && plainBack.objects().size() == 1);
    CHECK(lp::enforce(plainBack).empty() && lp::applyAll(plainBack) == 0);
    std::filesystem::remove(path2);
}

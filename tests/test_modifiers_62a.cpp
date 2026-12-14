// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62A (docs/commands/batch62_live_modeling.md): the modifier stack (core/Modifiers.h).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Deform.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/Modifiers.h"
#include "core/ObjectDesign.h"
#include "core/OffsetSrf.h"
#include "core/PartNames.h"
#include "core/SolidKernel.h"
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
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const dn::Object* obj(dn::ObjectId id) const { return doc.find(id); }
    const ON_Geometry& geo(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    dn::ObjectId box(double x0, double y0, double x1, double y1, double h)
    {
        type({"Box", std::to_string(x0) + "," + std::to_string(y0), std::to_string(x1) + "," + std::to_string(y1), std::to_string(h)});
        return last();
    }
    void select(dn::ObjectId id) { doc.setSelection({id}); }
};

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.15g", v);
    return buf;
}
std::string pt(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

// The largest distance between matching control points (curves, each face's surface, mesh vertices, SubD control points);
// 1e300 when they do not match in kind or count.
double cvDiff(const ON_Geometry& a, const ON_Geometry& b)
{
    double worst = 0;
    auto curves = [&](const ON_Curve& x, const ON_Curve& y) {
        ON_NurbsCurve nx, ny;
        if (!x.GetNurbForm(nx) || !y.GetNurbForm(ny) || nx.CVCount() != ny.CVCount()) return 1e300;
        double w = 0;
        for (int i = 0; i < nx.CVCount(); ++i) {
            ON_3dPoint p, q;
            nx.GetCV(i, p), ny.GetCV(i, q);
            w = std::max(w, p.DistanceTo(q));
        }
        return w;
    };
    auto surfaces = [&](const ON_Surface& x, const ON_Surface& y) {
        ON_NurbsSurface nx, ny;
        if (!x.GetNurbForm(nx) || !y.GetNurbForm(ny) || nx.CVCount(0) != ny.CVCount(0) || nx.CVCount(1) != ny.CVCount(1)) return 1e300;
        double w = 0;
        for (int i = 0; i < nx.CVCount(0); ++i)
            for (int j = 0; j < nx.CVCount(1); ++j) {
                ON_3dPoint p, q;
                nx.GetCV(i, j, p), ny.GetCV(i, j, q);
                w = std::max(w, p.DistanceTo(q));
            }
        return w;
    };
    if (const auto* ca = ON_Curve::Cast(&a)) {
        const auto* cb = ON_Curve::Cast(&b);
        return cb ? curves(*ca, *cb) : 1e300;
    }
    if (const auto* ba = ON_Brep::Cast(&a)) {
        const auto* bb = ON_Brep::Cast(&b);
        if (!bb || ba->m_F.Count() != bb->m_F.Count()) return 1e300;
        for (int f = 0; f < ba->m_F.Count(); ++f) worst = std::max(worst, surfaces(*ba->m_F[f].SurfaceOf(), *bb->m_F[f].SurfaceOf()));
        return worst;
    }
    if (const auto* ma = ON_Mesh::Cast(&a)) {
        const auto* mb = ON_Mesh::Cast(&b);
        if (!mb || ma->VertexCount() != mb->VertexCount()) return 1e300;
        for (int i = 0; i < ma->VertexCount(); ++i) worst = std::max(worst, ON_3dPoint(ma->Vertex(i)).DistanceTo(ON_3dPoint(mb->Vertex(i))));
        return worst;
    }
    return 1e300;
}

int cvCount(const ON_Geometry& g)
{
    int n = 0;
    if (const auto* c = ON_Curve::Cast(&g)) {
        ON_NurbsCurve nc;
        if (c->GetNurbForm(nc)) n += nc.CVCount();
    } else if (const auto* b = ON_Brep::Cast(&g)) {
        for (int f = 0; f < b->m_F.Count(); ++f) {
            ON_NurbsSurface ns;
            if (b->m_F[f].SurfaceOf()->GetNurbForm(ns)) n += ns.CVCount(0) * ns.CVCount(1);
        }
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        n = m->VertexCount();
    }
    return n;
}

// Adds a layer the way MCP and the panel do (a stack of its own, one undo step).
bool addLayer(dn::Document& doc, dn::ObjectId id, dn::ModKind k, std::vector<std::pair<std::string, std::string>> values, std::string* why = nullptr)
{
    const dn::Object* o = doc.find(id);
    auto s = dn::stackOf(doc, *o);
    dn::evaluateStack(*s, doc.absoluteTolerance(), true);
    dn::Modifier m = dn::defaultModifier(k, s->layers.empty() ? *s->base : *s->cache.back().geometry, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s->nextId++);
    std::string w;
    for (const auto& [n, v] : values)
        if (!dn::setParam(m, n, v, &doc, w)) {
            if (why) *why = w;
            return false;
        }
    s->layers.push_back(m);
    doc.beginUndo("add modifier");
    const bool ok = dn::applyStack(doc, id, s, why);
    doc.endUndo();
    return ok;
}

bool setLayer(dn::Document& doc, dn::ObjectId id, int layer, std::vector<std::pair<std::string, std::string>> values)
{
    const dn::Object* o = doc.find(id);
    auto s = dn::editedCopy(*o->modifiers, size_t(layer));
    std::string why;
    for (const auto& [n, v] : values)
        if (!dn::setParam(s->layers[size_t(layer)], n, v, &doc, why)) return false;
    doc.beginUndo("set modifier");
    const bool ok = dn::applyStack(doc, id, s);
    doc.endUndo();
    return ok;
}

std::string tmpFile(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

const double R = 20 / (ON_PI / 2);

}  // namespace

// ---- each modifier and its one-shot command ---------------------------------------------------------------------------

TEST(modifiers_62a_1_bend_matches_the_bend_command)
{
    Session s;
    const auto a = s.box(0, 0, 20, 2, 2);
    const auto b = s.box(0, 0, 20, 2, 2);
    const std::string through = pt(P(R, 1 + R, 1));
    s.select(a);
    s.type({"Bend", "0,1,1", "20,1,1", through});
    s.select(b);
    s.type({"AddModifier", "Type=Bend", "Start=0,1,1", "End=20,1,1", "Through=" + through, ""});
    CHECK(!s.run.active());
    CHECK(s.obj(b)->modifiers && s.obj(b)->modifiers->layers.size() == 1);
    const double d = cvDiff(s.geo(a), s.geo(b));
    std::printf("  bend: control points differ by %.3g (%d points)\n", d, cvCount(s.geo(a)));
    CHECK(d < 1e-9);
    // The base kept as it was: a plain box.
    CHECK(s.obj(b)->modifiers->base && cvCount(*s.obj(b)->modifiers->base) == 24);
    // Degrees as Bend works it out: a quarter turn.
    CHECK(std::abs(s.obj(b)->modifiers->layers[0].number("Degrees") - 90) < 1e-9);
}

TEST(modifiers_62a_2_twist_and_taper_match_their_commands)
{
    Session s;
    const auto a = s.box(0, 0, 2, 2, 10);
    const auto b = s.box(0, 0, 2, 2, 10);
    s.select(a);
    s.type({"Twist", "1,1,0", "1,1,10", "90"});
    s.select(b);
    s.type({"AddModifier", "Type=Twist", "Start=1,1,0", "End=1,1,10", "Degrees=90", ""});
    const double dt = cvDiff(s.geo(a), s.geo(b));
    CHECK(dt < 1e-9);
    const auto c = s.box(0, 0, 2, 2, 10);
    const auto e = s.box(0, 0, 2, 2, 10);
    s.select(c);
    s.type({"Taper", "1,1,0", "1,1,10", "2", "1"});
    s.select(e);
    s.type({"AddModifier", "Type=Taper", "Start=1,1,0", "End=1,1,10", "Factor=0.5", ""});
    const double dp = cvDiff(s.geo(c), s.geo(e));
    std::printf("  twist %.3g, taper %.3g\n", dt, dp);
    CHECK(dp < 1e-9);
}

TEST(modifiers_62a_3_smooth_mirror_match_their_commands)
{
    Session s;
    ON_3dPointArray pts;
    for (int i = 0; i < 8; ++i) pts.Append(P(i * 2, (i % 2) * 3, 0));
    ON_NurbsCurve crv;
    crv.CreateClampedUniformNurbs(3, 4, pts.Count(), pts.Array());
    const auto a = s.doc.add(crv);
    const auto b = s.doc.add(crv);
    s.select(a);
    s.type({"Smooth", "Factor=0.5", "Steps=3", ""});
    CHECK(addLayer(s.doc, b, dn::ModKind::Smooth, {{"Factor", "0.5"}, {"Steps", "3"}}));
    const double ds = cvDiff(s.geo(a), s.geo(b));
    // Mirror (no original kept) = the Mirror command about the plane x = 0.
    const auto c = s.doc.add(crv);
    const auto e = s.doc.add(crv);
    s.select(c);
    s.type({"Mirror", "0,0,0", "0,1,0"});
    const auto mirrored = s.last();  // Mirror keeps the original and makes the mirror image
    CHECK(mirrored != c);
    CHECK(addLayer(s.doc, e, dn::ModKind::Mirror, {{"Axis", "0"}, {"Origin", "0,0,0"}, {"Keep", "No"}}));
    const double dm = cvDiff(s.geo(mirrored), s.geo(e));
    std::printf("  smooth %.3g, mirror %.3g\n", ds, dm);
    CHECK(ds < 1e-9 && dm < 1e-9);
    // Symmetry (Keep=Yes) of a box against its side: one closed box twice as long.
    const auto f = s.box(0, 0, 4, 2, 2);
    CHECK(addLayer(s.doc, f, dn::ModKind::Mirror, {{"Axis", "0"}, {"Origin", "0,0,0"}, {"Keep", "Yes"}}));
    const auto* fb = ON_Brep::Cast(&s.geo(f));
    if (fb) std::printf("  symmetry: solid %d, volume %g, faces %d, orientation %d\n", int(fb->IsSolid()), dn::brepVolume(*fb).value, fb->m_F.Count(), fb->SolidOrientation());
    CHECK(fb && fb->IsSolid() && std::abs(dn::brepVolume(*fb).value - 32) < 1e-6);
}

TEST(modifiers_62a_4_arrays_shell_fillet_cage_flow)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    // Polar: as ArrayPolar (6 round a full turn): the same six boxes.
    const auto a = s.box(8, -1, 12, 1, 2);
    s.select(a);
    s.type({"ArrayPolar", "0,0", "6", "", ""});
    double volA = 0;
    ON_BoundingBox boxA;
    for (const auto& o : s.doc.objects())
        if (const auto* br = ON_Brep::Cast(o.geometry.get())) volA += dn::brepVolume(*br).value, boxA.Union(br->BoundingBox());
    const auto b = s.box(8, -1, 12, 1, 2);
    CHECK(addLayer(s.doc, b, dn::ModKind::RadialRepeat, {{"Count", "6"}, {"Center", "0,0,0"}, {"Angle", "360"}}));
    const auto* bb = ON_Brep::Cast(&s.geo(b));
    CHECK(bb && std::abs(dn::brepVolume(*bb).value - volA) < 1e-6 && (bb->BoundingBox().Diagonal() - boxA.Diagonal()).Length() < 1e-9);
    // Linear: three boxes touching become one solid.
    const auto c = s.box(0, 0, 2, 2, 2);
    CHECK(addLayer(s.doc, c, dn::ModKind::Repeat, {{"Count", "3"}, {"Spacing", "2"}, {"Axis", "0"}}));
    const auto* cb = ON_Brep::Cast(&s.geo(c));
    CHECK(cb && cb->IsSolid() && std::abs(dn::brepVolume(*cb).value - 24) < 1e-6);
    // Shell of a surface = OffsetSrf Solid=Yes (offsetSolid).
    ON_Surface* plane = new ON_PlaneSurface(ON_Plane::World_xy);
    static_cast<ON_PlaneSurface*>(plane)->SetExtents(0, ON_Interval(0, 10), true);
    static_cast<ON_PlaneSurface*>(plane)->SetExtents(1, ON_Interval(0, 10), true);
    ON_Brep flat;
    flat.Create(plane);
    const auto d = s.doc.add(flat);
    CHECK(addLayer(s.doc, d, dn::ModKind::Shell, {{"Thickness", "1.5"}}));
    std::string why;
    auto expect = dn::offsetSolid(flat, 0, 1.5, tol, why);
    CHECK(expect && cvDiff(*expect, s.geo(d)) < 1e-9);
    // Fillet by the edges' lasting names = roundEdges (what FilletEdge runs) on the same edges.
    const auto e = s.box(0, 0, 10, 10, 10);
    const auto names = dn::partNamesOf(*s.obj(e), tol);
    const auto* eb = ON_Brep::Cast(&s.geo(e));
    const auto en = dn::edgeNames(*eb, *names);
    int top = -1;
    for (size_t i = 0; i < en.size(); ++i)
        if (en[i].alias.find("top") != std::string::npos && top < 0) top = int(i);
    CHECK(top >= 0);
    const std::string edgeName = top >= 0 ? en[size_t(top)].alias : "";
    auto rounded = dn::roundEdges(*eb, {top}, 2, false, tol);
    CHECK(addLayer(s.doc, e, dn::ModKind::Fillet, {{"Edges", edgeName}, {"Radius", "2"}}, &why));
    CHECK(rounded.brep && cvDiff(*rounded.brep, s.geo(e)) < 1e-9);
    CHECK(s.obj(e)->modifiers->cache.back().problem.empty());
    std::printf("  fillet on '%s'\n", edgeName.c_str());
    // An edge that is not there: the layer passes its input on and says why.
    const auto g = s.box(0, 0, 10, 10, 10);
    CHECK(addLayer(s.doc, g, dn::ModKind::Fillet, {{"Edges", "nowhere|top"}, {"Radius", "1"}}));
    CHECK(s.obj(g)->modifiers->cache.back().problem.find("no edge named") != std::string::npos);
    // Cage: its points kept in the layer; with none moved the object is as it was; the far corner pulled out moves the
    // box's corner with it.
    const auto h = s.box(0, 0, 10, 10, 10);
    CHECK(addLayer(s.doc, h, dn::ModKind::Cage, {{"PointsX", "2"}, {"PointsY", "2"}, {"PointsZ", "2"}, {"Degree", "1"}}));
    CHECK(s.obj(h)->modifiers->layers[0].param("Points")->points.size() == 8);
    CHECK(cvDiff(s.geo(h), *s.obj(h)->modifiers->base) < 1e-9);
    CHECK(setLayer(s.doc, h, 0, {{"Point7", "12,12,12"}}));
    {
        const auto* hb = ON_Brep::Cast(&s.geo(h));
        double nearest = 1e300;
        for (int v = 0; hb && v < hb->m_V.Count(); ++v) nearest = std::min(nearest, hb->m_V[v].point.DistanceTo(P(12, 12, 12)));
        CHECK(nearest < 1e-9);
    }
    // Flow along a curve = CurveFlow (what Flow runs).
    ON_LineCurve baseLine(P(0, 0, 0), P(20, 0, 0));
    ON_3dPointArray arc;
    for (int i = 0; i <= 4; ++i) arc.Append(P(i * 5, (i % 2) * 4, 0));
    ON_NurbsCurve target;
    target.CreateClampedUniformNurbs(3, 4, arc.Count(), arc.Array());
    const auto bl = s.doc.add(baseLine);
    const auto tl = s.doc.add(target);
    const auto k = s.box(0, -1, 20, 1, 2);
    CHECK(addLayer(s.doc, k, dn::ModKind::Flow, {{"Base", "#" + std::to_string(bl)}, {"Target", "#" + std::to_string(tl)}}));
    const dn::CurveFlow flow(baseLine, false, target, false, false, ON_Plane::World_xy);
    dn::Deformed fd = dn::deform(*s.obj(k)->modifiers->base, flow.morph(), tol);
    CHECK(fd.geometry && cvDiff(*fd.geometry, s.geo(k)) < 1e-9);
}

// ---- the stack ------------------------------------------------------------------------------------------------------------

TEST(modifiers_62a_5_base_edit_order_undo_redo)
{
    Session s;
    const auto id = s.box(0, 0, 2, 2, 10);
    CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Degrees", "90"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Taper, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Factor", "0.5"}}));
    const auto twistTaper = s.obj(id)->geometry;
    // Reordered: taper, then twist (the taper's axis is the twist's, so they nearly commute; a bend does not).
    CHECK(addLayer(s.doc, id, dn::ModKind::Bend, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Degrees", "60"}, {"Direction", "1,0,0"}}));
    const auto three = s.obj(id)->geometry;
    {
        auto st = dn::editedCopy(*s.obj(id)->modifiers, 0);
        std::swap(st->layers[0], st->layers[2]);  // bend first, twist last
        s.doc.beginUndo("move");
        CHECK(dn::applyStack(s.doc, id, st));
        s.doc.endUndo();
    }
    const auto moved = s.obj(id)->geometry;
    CHECK(cvDiff(*three, *moved) > 1e-3);
    CHECK(s.obj(id)->modifiers->layers[0].kind == dn::ModKind::Bend && s.obj(id)->modifiers->layers[0].id == "m3");
    // Undo puts the order back (and the geometry); redo moves it again.
    CHECK(s.doc.undo());
    CHECK(s.obj(id)->geometry == three && s.obj(id)->modifiers->layers[0].kind == dn::ModKind::Twist);
    CHECK(s.doc.redo());
    CHECK(s.obj(id)->geometry == moved);
    // Editing layer 1 (taper) works out layers 1 and 2 only.
    {
        auto st = dn::editedCopy(*s.obj(id)->modifiers, 1);
        std::string w;
        CHECK(dn::setParam(st->layers[1], "Factor", "0.8", nullptr, w));
        const dn::StackResult r = dn::evaluateStack(*st, s.doc.absoluteTolerance(), true);
        CHECK(r.computed == 2);
    }
    // The base edited: on, the object shows the base; a change to it; off, the stack worked out on the new base.
    s.doc.beginUndo("base on");
    CHECK(dn::setEditingBase(s.doc, id, true));
    s.doc.endUndo();
    CHECK(cvDiff(s.geo(id), *s.obj(id)->modifiers->base) < 1e-12);
    ON_Xform up = ON_Xform::DiagonalTransformation(1, 1, 2);  // taller: replaced (no transform given: an edit of the base)
    auto taller = std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(s.geo(id).Duplicate()));
    taller->Transform(up);
    s.doc.beginUndo("edit base");
    CHECK(s.doc.replace(id, *taller));
    s.doc.endUndo();
    CHECK(s.obj(id)->modifiers && s.obj(id)->modifiers->editingBase);
    CHECK(std::abs(s.obj(id)->modifiers->base->BoundingBox().m_max.z - 20) < 1e-9);
    s.doc.beginUndo("base off");
    CHECK(dn::setEditingBase(s.doc, id, false));
    s.doc.endUndo();
    CHECK(cvDiff(s.geo(id), *moved) > 1e-3);
    {
        const dn::StackResult again = dn::evaluateStack(*dn::editedCopy(*s.obj(id)->modifiers, 0), s.doc.absoluteTolerance(), true);
        CHECK(again.geometry && cvDiff(*again.geometry, s.geo(id)) < 1e-9);
    }
    // A move takes the whole stack along: the base, the axes, the result.
    const auto before = s.obj(id)->geometry->BoundingBox();
    const ON_Xform mv = ON_Xform::TranslationTransformation(5, 0, 0);
    auto movedGeo = std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(s.geo(id).Duplicate()));
    movedGeo->Transform(mv);
    s.doc.beginUndo("move");
    CHECK(s.doc.replace(id, *movedGeo, &mv));
    s.doc.endUndo();
    CHECK(s.obj(id)->modifiers && std::abs(s.obj(id)->modifiers->layers[0].param("Start")->point.x - 6) < 1e-9);
    {
        auto st = dn::editedCopy(*s.obj(id)->modifiers, 0);
        const dn::StackResult r = dn::evaluateStack(*st, s.doc.absoluteTolerance(), true);
        CHECK(r.geometry && std::abs(r.geometry->BoundingBox().m_min.x - (before.m_min.x + 5)) < 1e-6);
    }
    // An edit of the result (not the base, not a transform) bakes the stack.
    auto edited = std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(s.geo(id).Duplicate()));
    s.doc.beginUndo("edit result");
    s.doc.replace(id, *edited);
    s.doc.endUndo();
    CHECK(!s.obj(id)->modifiers);
    const auto baked = dn::takeBakedByEdit();
    CHECK(!baked.empty() && baked.back() == id);
    CHECK(s.doc.undo() && s.obj(id)->modifiers);
}

TEST(modifiers_62a_6_toggle_remove_collapse)
{
    Session s;
    const auto id = s.box(0, 0, 2, 2, 10);
    const auto plain = s.obj(id)->geometry;
    s.select(id);
    s.type({"AddModifier", "Type=Twist", "Degrees=90", ""});
    // A command line with the options after the name runs at once on the selection.
    s.run.holdOptions({{"Type", "Taper"}, {"Factor", "0.5"}});
    s.run.start("AddModifier");
    CHECK(!s.run.active());
    s.type({"AddModifier", "Type=Bend", "Degrees=30", ""});
    CHECK(s.obj(id)->modifiers && s.obj(id)->modifiers->layers.size() == 3);
    const auto all = s.obj(id)->geometry;
    s.type({"EditModifiers", "Layer=m2", "On=No", ""});
    CHECK(!s.obj(id)->modifiers->layers[1].enabled && cvDiff(*all, s.geo(id)) > 1e-3);
    s.type({"EditModifiers", "Layer=m2", "On=Yes", ""});
    CHECK(cvDiff(*all, s.geo(id)) < 1e-9);
    s.type({"EditModifiers", "Layer=Bend", "Degrees=0", ""});
    CHECK(std::abs(s.obj(id)->modifiers->layers[2].number("Degrees")) < 1e-12);
    s.type({"EditModifiers", "Layer=m3", "Remove", ""});
    CHECK(s.obj(id)->modifiers->layers.size() == 2);
    // Collapse the first layer: the twist baked into the base, the taper left on it; the result is the same.
    const auto twoLayers = s.obj(id)->geometry;
    // As a command line gives it (options with the name are held, then the command runs on the selection).
    s.run.holdOptions({{"Layer", "m1"}});
    s.run.start("CollapseModifiers");
    CHECK(s.obj(id)->modifiers && s.obj(id)->modifiers->layers.size() == 1 && s.obj(id)->modifiers->layers[0].id == "m2");
    CHECK(cvDiff(*twoLayers, s.geo(id)) < 1e-9);
    CHECK(cvDiff(*s.obj(id)->modifiers->base, *plain) > 1e-3);
    // The whole stack: an ordinary object with the same shape.
    s.type({"CollapseModifiers"});
    CHECK(!s.obj(id)->modifiers && cvDiff(*twoLayers, s.geo(id)) < 1e-9);
    // Undo brings the stack back.
    CHECK(s.doc.undo() && s.obj(id)->modifiers && s.obj(id)->modifiers->layers.size() == 1);
    // Card 62C: a MorphBlend layer with no target yet passes its input on as it is (weight 0), with nothing to say.
    CHECK(addLayer(s.doc, id, dn::ModKind::MorphBlend, {}));
    CHECK(s.obj(id)->modifiers->cache.back().problem.empty() && cvDiff(*twoLayers, s.geo(id)) < 1e-9);
    // get_object's details list the stack.
    dn::Info d = dn::Info::mapOf();
    dn::addDesignDetails(s.doc, *s.obj(id), d);
    const std::string j = d.json();
    CHECK(j.find("\"modifiers\"") != std::string::npos && j.find("\"Factor\"") != std::string::npos && j.find("\"m4\"") != std::string::npos);
}

TEST(modifiers_62a_7_file_round_trip_and_rhino_files)
{
    dn::initOpenNurbs();
    Session s;
    const auto id = s.box(0, 0, 2, 2, 10);
    CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Degrees", "75"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Repeat, {{"Count", "2"}, {"Spacing", "5"}, {"Axis", "0"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Bend, {{"Degrees", "20"}}));
    {
        auto st = dn::editedCopy(*s.obj(id)->modifiers, 2);
        st->layers[2].enabled = false;
        s.doc.beginUndo("off");
        dn::applyStack(s.doc, id, st);
        s.doc.endUndo();
    }
    const auto plainId = s.box(20, 0, 22, 2, 2);
    const std::string path = tmpFile("dn_62a_roundtrip.3dm");
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::Object* o = nullptr;
    const dn::Object* plain = nullptr;
    for (const auto& x : back.objects()) {
        if (x.uuid == s.obj(id)->uuid) o = &x;
        if (x.uuid == s.obj(plainId)->uuid) plain = &x;
    }
    CHECK(o && o->modifiers && o->modifiers->layers.size() == 3);
    CHECK(plain && !plain->modifiers);
    if (!o || !o->modifiers) return;
    const auto& L = o->modifiers->layers;
    CHECK(L[0].kind == dn::ModKind::Twist && std::abs(L[0].number("Degrees") - 75) < 1e-12 && L[0].id == "m1");
    CHECK(L[1].kind == dn::ModKind::Repeat && L[1].number("Count") == 2 && !L[2].enabled && o->modifiers->nextId == 4);
    // The file's geometry is the result; worked out again from the read stack it is the same.
    CHECK(cvDiff(*o->geometry, s.geo(id)) < 1e-9);
    const dn::StackResult r = dn::evaluateStack(*o->modifiers, back.absoluteTolerance(), true);
    CHECK(r.geometry && cvDiff(*r.geometry, *o->geometry) < 1e-9);
    // A file Rhino wrote opens as before: no stacks, and written and read again the same.
    const std::string rhinoPath = std::string(DNURBS_SOURCE_DIR) + "/examples/rhino_made_objects.3dm";
    if (!std::filesystem::exists(rhinoPath)) {
        std::printf("  (skipped: examples/rhino_made_objects.3dm is not in the public source)\n");
        return;
    }
    dn::Document rhino;
    int skipped = 0;
    CHECK(dn::read3dm(rhino, rhinoPath, nullptr, &skipped));
    bool none = !rhino.objects().empty();
    for (const auto& x : rhino.objects()) none = none && !x.modifiers;
    CHECK(none);
    const std::string again = tmpFile("dn_62a_rhino_again.3dm");
    CHECK(dn::write3dm(rhino, again));
    dn::Document rhino2;
    CHECK(dn::read3dm(rhino2, again));
    CHECK(rhino2.objects().size() == rhino.objects().size());
    std::filesystem::remove(path);
    std::filesystem::remove(again);
}

// ---- dragging: coarse while dragging, fine on release -------------------------------------------------------------------

TEST(modifiers_62a_8_bench_six_layers_dragging_one)
{
    Session s;
    // A surface with some points, as an object a designer would stack modifiers on.
    ON_NurbsSurface ns;
    ns.Create(3, false, 4, 4, 8, 8);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) ns.SetCV(i, j, P(i * 2.0, j * 2.0, std::sin(i * 0.7) * std::cos(j * 0.6)));
    for (int k = 0; k < ns.KnotCount(0); ++k) ns.SetKnot(0, k, std::clamp(k - 2, 0, 5));
    for (int k = 0; k < ns.KnotCount(1); ++k) ns.SetKnot(1, k, std::clamp(k - 2, 0, 5));
    ON_Brep b;
    ON_Surface* srf = ns.DuplicateSurface();
    b.Create(srf);
    const auto id = s.doc.add(b);
    CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Start", "7,7,0"}, {"End", "7,7,4"}, {"Degrees", "20"}, {"Infinite", "Yes"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Bend, {{"Start", "0,7,0"}, {"End", "14,7,0"}, {"Degrees", "40"}, {"Direction", "0,0,1"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Taper, {{"Start", "0,7,0"}, {"End", "14,7,0"}, {"Factor", "0.6"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Smooth, {{"Factor", "0.3"}, {"Steps", "2"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Shell, {{"Thickness", "0.4"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Mirror, {{"Axis", "1"}, {"Origin", "0,-1,0"}, {"Keep", "Yes"}}));
    const dn::Object* o = s.obj(id);
    CHECK(o->modifiers && o->modifiers->layers.size() == 6);
    for (const auto& c : o->modifiers->cache) CHECK(c.problem.empty());
    const int baseCv = cvCount(*o->modifiers->base), resultCv = cvCount(*o->geometry);
    // Drag layer 2 (Bend) through 20 values: coarse, nothing recorded; then let go: fine, one undo step.
    const auto start = s.obj(id)->modifiers;
    const auto before = s.obj(id)->geometry;
    const size_t undoBefore = s.doc.undoCount();
    double worst = 0, total = 0;
    int frames = 0;
    for (int f = 0; f < 20; ++f) {
        auto st = dn::editedCopy(*start, 1);
        std::string w;
        dn::setParam(st->layers[1], "Degrees", std::to_string(40 + f * 2), nullptr, w);
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(dn::showLive(s.doc, id, *st));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, ms), total += ms, ++frames;
    }
    CHECK(s.doc.undoCount() == undoBefore && s.obj(id)->modifiers == start);
    auto fin = dn::editedCopy(*start, 1);
    std::string w;
    dn::setParam(fin->layers[1], "Degrees", "78", nullptr, w);
    s.doc.swapGeometry(id, before);  // as the panel does: the object as it was, so undo takes it back to that
    const auto t0 = std::chrono::steady_clock::now();
    s.doc.beginUndo("release");
    CHECK(dn::applyStack(s.doc, id, fin));
    s.doc.endUndo();
    const double fineMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(s.doc.undoCount() == undoBefore + 1);
    // From scratch (no cache), for comparison.
    auto scratch = dn::editedCopy(*fin, 0);
    const auto t1 = std::chrono::steady_clock::now();
    dn::evaluateStack(*scratch, s.doc.absoluteTolerance(), true);
    const double allMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    std::printf("  bench 6 layers, dragging layer 2 (Bend): coarse frame mean %.1f ms, worst %.1f ms; release (fine, layers 2-6) %.1f ms; "
                "all 6 from scratch %.1f ms; control points: base %d, result %d\n",
                total / frames, worst, fineMs, allMs, baseCv, cvCount(s.geo(id)));
    (void)resultCv;
    // Each layer on its own (coarse / fine), to see where the time goes.
    {
        const dn::ModifierStack& st = *s.obj(id)->modifiers;
        std::string line = "  per layer (coarse/fine ms):";
        for (size_t i = 0; i < st.layers.size(); ++i) {
            const auto& in = i == 0 ? st.base : st.cache[i - 1].geometry;
            double ms[2];
            for (int f = 0; f < 2; ++f) {
                std::string why;
                const auto a = std::chrono::steady_clock::now();
                dn::applyModifier(st.layers[i], *in, st, s.doc.absoluteTolerance(), f == 1, why);
                ms[f] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
            }
            char buf[96];
            std::snprintf(buf, sizeof buf, " %s %.1f/%.1f", dn::modifierKindName(st.layers[i].kind), ms[0], ms[1]);
            line += buf;
        }
        std::printf("%s\n", line.c_str());
    }
    // Kept for the --bench-orbit run (docs: 62A 完成).
    if (const char* out = std::getenv("DN_62A_BENCH_FILE")) dn::write3dm(s.doc, out);
}

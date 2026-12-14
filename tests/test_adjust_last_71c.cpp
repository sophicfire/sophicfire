// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): the step just done run again with other values
// (core/AdjustLast.h). For each covered command: a value changed through adjust gives the same result as the command run
// fresh with that value (control points of every object, compared within 1e-9), and it stays one undo step (undo once:
// the model before the command). A superseded step and a command that cannot run again are refused with the reason.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include "core/AdjustLast.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct S {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::AdjustLast adj{doc, run};
    std::string said;
    S() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) run.typed(t);
    }
    void enterWhileAsking(int most = 3)
    {
        for (int i = 0; i < most && run.active(); ++i) run.typed("");
    }
    std::string keys() const
    {
        std::string k;
        for (const auto& s : adj.values()) k += " " + s.key + "=" + s.value;
        return k;
    }
};

std::unique_ptr<ON_Brep> boxB(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// The edge of `id` whose middle is nearest `mid`.
int edgeNear(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& mid)
{
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    int best = -1;
    double bd = 1e300;
    for (int i = 0; b && i < b->m_E.Count(); ++i) {
        const double d = b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(mid);
        if (d < bd) bd = d, best = i;
    }
    return best;
}
int faceNear(const dn::Document& doc, dn::ObjectId id, const ON_3dVector& normal)
{
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    for (int i = 0; b && i < b->m_F.Count(); ++i) {
        ON_3dVector n = b->m_F[i].NormalAt(b->m_F[i].Domain(0).Mid(), b->m_F[i].Domain(1).Mid());
        if (b->m_F[i].m_bRev) n = -n;
        if (n * normal > 0.99) return i;
    }
    return -1;
}

// Every object's control points (curves, the surfaces of breps, mesh vertices), one list per object, the lists sorted.
using Print = std::vector<std::vector<double>>;
void addCurve(std::vector<double>& v, const ON_Curve& c)
{
    ON_NurbsCurve n;
    if (!c.GetNurbForm(n)) return;
    for (int i = 0; i < n.CVCount(); ++i) {
        ON_4dPoint p;
        n.GetCV(i, p);
        v.insert(v.end(), {p.x, p.y, p.z, p.w});
    }
}
// By volume and box instead (a Boolean's faces come in the order of its inputs, which undo may put back in another order).
Print volumePrint(const dn::Document& doc)
{
    Print out;
    for (const dn::Object& o : doc.objects()) {
        const ON_BoundingBox bb = o.geometry->BoundingBox();
        std::vector<double> v{bb.m_min.x, bb.m_min.y, bb.m_min.z, bb.m_max.x, bb.m_max.y, bb.m_max.z};
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) v.push_back(std::round(dn::meshVolume(*b) * 1e6) / 1e6);
        out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    return out;
}
Print fingerprint(const dn::Document& doc)
{
    Print out;
    for (const dn::Object& o : doc.objects()) {
        std::vector<double> v;
        const ON_Geometry* g = o.geometry.get();
        if (const auto* b = ON_Brep::Cast(g)) {
            for (int f = 0; f < b->m_F.Count(); ++f) {
                ON_NurbsSurface ns;
                if (!b->m_F[f].GetNurbForm(ns)) continue;
                for (int i = 0; i < ns.CVCount(0); ++i)
                    for (int j = 0; j < ns.CVCount(1); ++j) {
                        ON_4dPoint p;
                        ns.GetCV(i, j, p);
                        v.insert(v.end(), {p.x, p.y, p.z, p.w});
                    }
            }
            v.push_back(b->m_E.Count());
            v.push_back(b->m_F.Count());
        } else if (const auto* c = ON_Curve::Cast(g)) {
            addCurve(v, *c);
        } else if (const auto* m = ON_Mesh::Cast(g)) {
            for (int i = 0; i < m->m_V.Count(); ++i) v.insert(v.end(), {double(m->m_V[i].x), double(m->m_V[i].y), double(m->m_V[i].z)});
        } else {
            const ON_BoundingBox bb = g->BoundingBox();
            v.insert(v.end(), {bb.m_min.x, bb.m_min.y, bb.m_min.z, bb.m_max.x, bb.m_max.y, bb.m_max.z});
        }
        out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    return out;
}
bool samePrint(const Print& a, const Print& b, double* worst = nullptr)
{
    if (a.size() != b.size()) return false;
    double w = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].size() != b[i].size()) return false;
        for (size_t j = 0; j < a[i].size(); ++j) w = std::max(w, std::abs(a[i][j] - b[i][j]));
    }
    if (worst) *worst = w;
    return w <= 1e-9;
}

// One covered command: the scene before it, how it is run with a value, the value's key, the first and the changed value.
struct Case {
    const char* name;
    std::function<void(S&)> setup;
    std::function<void(S&, const std::string&)> drive;
    std::string key, first, changed;
    bool byVolume = false;
};

// Run with `first`, adjusted to `changed`; run fresh with `changed`; compared. Then one undo: the scene as set up.
void checkCase(const Case& c, int& ok)
{
    S a;
    c.setup(a);
    const Print setupPrint = fingerprint(a.doc);
    const size_t steps0 = a.doc.undoCount();
    c.drive(a, c.first);
    const bool ran = !a.run.active() && a.doc.undoCount() == steps0 + 1 && a.adj.current();
    const auto r = a.adj.adjust({{c.key, c.changed}});
    S b;
    c.setup(b);
    c.drive(b, c.changed);
    double worst = -1;
    const size_t na = a.doc.objects().size(), nb = b.doc.objects().size();
    const bool same = c.byVolume ? samePrint(volumePrint(a.doc), volumePrint(b.doc), &worst) : samePrint(fingerprint(a.doc), fingerprint(b.doc), &worst);
    const bool oneStep = a.doc.undoCount() == steps0 + 1;
    bool shown = false;
    for (const auto& s : a.adj.values())
        if (s.key == c.key && s.value == c.changed) shown = true;
    const bool differs = !samePrint(fingerprint(a.doc), [&] {
        S z;
        c.setup(z);
        c.drive(z, c.first);
        return fingerprint(z.doc);
    }());
    a.run.typed("Undo");
    const bool undone = samePrint(fingerprint(a.doc), setupPrint) && !a.run.active();
    const bool all = ran && r.ok && same && oneStep && shown && differs && undone;
    if (all) ++ok;
    else
        std::printf("  71C %s: ran=%d adjust=%d (%s) same=%d (worst %g) oneStep=%d shown=%d differs=%d undone=%d objects %zu/%zu; values:%s\n", c.name, ran,
                    r.ok, r.why.c_str(), same, worst, oneStep, shown, differs, undone, na, nb, a.keys().c_str());
    CHECK(all);
}

std::vector<Case> cases()
{
    auto none = [](S&) {};
    auto selectAll = [](S& s) {
        std::vector<dn::ObjectId> ids;
        for (const auto& o : s.doc.objects()) ids.push_back(o.id);
        s.doc.setSelection(ids);
    };
    std::vector<Case> v;
    v.push_back({"Box height", none, [](S& s, const std::string& h) { s.type({"Box", "0,0,0", "10,10,0", h}); }, "Height", "5", "8"});
    v.push_back({"Box BothSides", none, [](S& s, const std::string& b) { s.type({"Box", "BothSides=" + b, "0,0,0", "10,10,0", "5"}); }, "BothSides",
                 "No", "Yes"});
    v.push_back({"Cylinder radius", none, [](S& s, const std::string& r) { s.type({"Cylinder", "0,0,0", r, "10"}); }, "Radius", "5", "3"});
    v.push_back({"Sphere radius", none, [](S& s, const std::string& r) { s.type({"Sphere", "0,0,0", r}); }, "Radius", "5", "7.5"});
    v.push_back({"ExtrudeCrv distance",
                 [&](S& s) {
                     s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
                     selectAll(s);
                 },
                 [](S& s, const std::string& d) { s.type({"ExtrudeCrv", d}); }, "ExtrusionDistance", "5", "9"});
    v.push_back({"ExtrudeCrv Solid",
                 [&](S& s) {
                     s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
                     selectAll(s);
                 },
                 [](S& s, const std::string& y) { s.type({"ExtrudeCrv", "Solid=" + y, "5"}); }, "Solid", "No", "Yes"});
    v.push_back({"ExtrudeSrf distance",
                 [&](S& s) {
                     std::string why;
                     auto b = dn::extrudeCurve(ON_LineCurve(P(0, 0), P(5, 0)), ON_3dVector(0, 5, 0), false, 0.001, why);
                     s.doc.add(*b);
                     selectAll(s);
                 },
                 [](S& s, const std::string& d) { s.type({"ExtrudeSrf", d}); }, "ExtrusionDistance", "4", "6"});
    v.push_back({"FilletEdge radius", [](S& s) { s.doc.add(*boxB(0, 0, 0, 10, 10, 10)); },
                 [](S& s, const std::string& r) {
                     const dn::ObjectId id = s.doc.objects().front().id;
                     s.type({"FilletEdge", "Radius", r});
                     s.run.input(dn::Input::pickedEdge(id, edgeNear(s.doc, id, P(5, 0, 10)), ON_3dPoint::UnsetPoint));
                     s.run.input(dn::Input::pickedEdge(id, edgeNear(s.doc, id, P(10, 5, 10)), ON_3dPoint::UnsetPoint));
                     s.enterWhileAsking();
                 },
                 "Radius", "1", "2.5"});
    v.push_back({"ChamferEdge distance", [](S& s) { s.doc.add(*boxB(0, 0, 0, 10, 10, 10)); },
                 [](S& s, const std::string& d) {
                     const dn::ObjectId id = s.doc.objects().front().id;
                     s.type({"ChamferEdge", "Distance", d});
                     s.run.input(dn::Input::pickedEdge(id, edgeNear(s.doc, id, P(5, 0, 10)), ON_3dPoint::UnsetPoint));
                     s.enterWhileAsking();
                 },
                 "Distance", "1", "2"});
    v.push_back({"Offset distance",
                 [&](S& s) {
                     ON_Polyline pl;
                     for (const auto& p : {P(0, 0), P(10, 0), P(10, 6), P(0, 6), P(0, 0)}) pl.Append(p);
                     s.doc.add(ON_PolylineCurve(pl));
                     selectAll(s);
                 },
                 [](S& s, const std::string& d) {
                     s.type({"Offset", d});
                     s.run.input(dn::Input::picked(P(5, 3)));
                 },
                 "Distance", "1", "2"});
    v.push_back({"OffsetSrf distance",
                 [&](S& s) {
                     std::string why;
                     s.doc.add(*dn::extrudeCurve(ON_LineCurve(P(0, 0), P(10, 0)), ON_3dVector(0, 10, 0), false, 0.001, why));
                     selectAll(s);
                 },
                 [](S& s, const std::string& d) {
                     s.type({"OffsetSrf", "Solid=No", d});
                     s.enterWhileAsking();
                 },
                 "OffsetDistance", "1", "2"});
    v.push_back({"Array count",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 2, 2, 2));
                     selectAll(s);
                 },
                 [](S& s, const std::string& n) { s.type({"Array", n, "2", "1", "10", "20", ""}); }, "XNumber", "3", "5"});
    v.push_back({"Array spacing",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 2, 2, 2));
                     selectAll(s);
                 },
                 [](S& s, const std::string& d) { s.type({"Array", "3", "2", "1", d, "20", ""}); }, "XSpacing", "10", "4"});
    v.push_back({"ArrayPolar count",
                 [&](S& s) {
                     s.doc.add(*boxB(5, 0, 0, 7, 2, 2));
                     selectAll(s);
                 },
                 [](S& s, const std::string& n) { s.type({"ArrayPolar", "0,0", n, "", ""}); }, "Items", "6", "8"});
    v.push_back({"ArrayCrv count",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 1, 1, 1));
                     s.doc.add(ON_LineCurve(P(0, 0), P(30, 0)));
                     s.doc.setSelection({s.doc.objects().front().id});
                 },
                 [](S& s, const std::string& n) {
                     s.run.typed("ArrayCrv");
                     s.run.input(dn::Input::pickedCurve(s.doc.objects()[1].id, P(1, 0)));
                     s.type({n});
                     s.enterWhileAsking();
                 },
                 "Items", "4", "6"});
    v.push_back({"Bend Symmetric",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 20, 2, 2));
                     selectAll(s);
                 },
                 [](S& s, const std::string& y) { s.type({"Bend", "Symmetric=" + y, "10,1,1", "20,1,1", "15,4,1"}); }, "Symmetric", "No", "Yes"});
    v.push_back({"Twist angle",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 2, 2, 10));
                     selectAll(s);
                 },
                 [](S& s, const std::string& a) { s.type({"Twist", "1,1,0", "1,1,10", a}); }, "Angle", "45", "90"});
    v.push_back({"Taper end size",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 2, 2, 10));
                     selectAll(s);
                 },
                 [](S& s, const std::string& e) { s.type({"Taper", "1,1,0", "1,1,10", "2", e}); }, "SizeAtTheEnd", "1", "0.5"});
    v.push_back({"Shell thickness", [](S& s) { s.doc.add(*boxB(0, 0, 0, 10, 10, 10)); },
                 [](S& s, const std::string& t) {
                     const dn::ObjectId id = s.doc.objects().front().id;
                     s.type({"Shell", "Thickness", t});
                     s.run.input(dn::Input::pickedFace(id, faceNear(s.doc, id, ON_3dVector::ZAxis), P(5, 5, 10)));
                     s.enterWhileAsking();
                 },
                 "Thickness", "1", "2"});
    v.push_back({"Cone height", none, [](S& s, const std::string& h) { s.type({"Cone", "0,0,0", "5", h}); }, "Height", "10", "4"});
    v.push_back({"Torus tube", none, [](S& s, const std::string& r) { s.type({"Torus", "0,0,0", "10", r}); }, "TubeRadius", "2", "3"});
    v.push_back({"Circle radius", none, [](S& s, const std::string& r) { s.type({"Circle", "0,0", r}); }, "Radius", "5", "2"});
    v.push_back({"Rectangle width", none, [](S& s, const std::string& w) { s.type({"Rectangle", "0,0", "10", w}); }, "Width", "5", "3"});
    v.push_back({"Pipe radius",
                 [&](S& s) {
                     s.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 0, 10)));
                     selectAll(s);
                 },
                 [](S& s, const std::string& r) { s.type({"Pipe", r, "", ""}); }, "StartRadius", "1", "2"});
    v.push_back({"ArrayLinear count",
                 [&](S& s) {
                     s.doc.add(*boxB(0, 0, 0, 1, 1, 1));
                     selectAll(s);
                 },
                 [](S& s, const std::string& n) { s.type({"ArrayLinear", n, "0,0", "3,4"}); }, "NumberOfItems", "5", "3"});
    v.push_back({"ExtrudeCrvTapered angle",
                 [&](S& s) {
                     s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
                     selectAll(s);
                 },
                 [](S& s, const std::string& a) {
                     s.type({"ExtrudeCrvTapered", "DraftAngle=" + a, "5"});
                     s.enterWhileAsking();
                 },
                 "DraftAngle", "5", "10"});
    // Booleans: picked solids handed back as they were (two selection prompts, each with its own selection).
    auto twoBoxes = [](S& s) {
        s.doc.add(*boxB(0, 0, 0, 10, 10, 10));
        s.doc.add(*boxB(5, 5, 5, 15, 15, 15));
    };
    auto difference = [](S& s, const std::string& opt) {
        const dn::ObjectId a = s.doc.objects()[0].id, b = s.doc.objects()[1].id;
        s.type({"BooleanDifference", opt});
        s.doc.setSelection({a});
        s.type({""});
        s.doc.setSelection({b});
        s.type({""});
    };
    v.push_back({"BooleanDifference DeleteInput", twoBoxes, [=](S& s, const std::string& y) { difference(s, "DeleteInput=" + y); }, "DeleteInput",
                 "Yes", "No"});
    v.push_back({"BooleanDifference Fillet", twoBoxes, [=](S& s, const std::string& r) { difference(s, "Fillet=" + r); }, "Fillet", "0", "1"});
    v.push_back({"BooleanUnion DeleteInput",
                 [=](S& s) {
                     twoBoxes(s);
                     selectAll(s);
                 },
                 [](S& s, const std::string& y) {
                     s.run.holdOptions({{"DeleteInput", y}});  // typed with the name, as run_command gives it
                     s.type({"BooleanUnion"});
                 }, "DeleteInput", "Yes", "No", true});
    // Loft and Sweep1: curves picked in order, a style changed.
    auto threeCircles = [](S& s) {
        for (double z : {0.0, 10.0, 20.0})
            s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, z), ON_3dVector::ZAxis), z == 10 ? 3 : 5)));
    };
    v.push_back({"Loft style", threeCircles,
                 [](S& s, const std::string& st) {
                     s.type({"Loft", "Style=" + st});
                     std::vector<dn::ObjectId> ids;
                     for (const auto& o : s.doc.objects()) ids.push_back(o.id);
                     for (dn::ObjectId id : ids) s.doc.select(id, true);
                     s.enterWhileAsking();
                 },
                 "Style", "Normal", "Loose"});
    auto railAndProfile = [](S& s) {
        ON_3dPoint pts[4] = {P(0, 0, 0), P(10, 6, 4), P(20, 0, 10), P(30, 6, 2)};  // a rail out of any plane
        ON_NurbsCurve rail;
        rail.CreateClampedUniformNurbs(3, 4, 4, pts);
        s.doc.add(rail);
        s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector::ZAxis), 1)));
        s.doc.setSelection({s.doc.objects()[0].id});
    };
    v.push_back({"Sweep1 frame", railAndProfile,
                 [](S& s, const std::string& f) {
                     s.type({"Sweep1", "Frame=" + f});
                     s.doc.select(s.doc.objects()[1].id, true);
                     s.enterWhileAsking();
                 },
                 "Frame", "Freeform", "Roadlike"});
    return v;
}

}  // namespace

TEST(adjust71c_covered_commands)
{
    int ok = 0;
    const auto all = cases();
    for (const Case& c : all) checkCase(c, ok);
    std::printf("  71C: %d of %zu covered cases equal a fresh run\n", ok, all.size());
}

// The values found: labels from the prompts, an option's name for a number typed after it, duplicates merged.
TEST(adjust71c_values_named)
{
    S s;
    s.doc.add(*boxB(0, 0, 0, 2, 2, 2));
    s.doc.setSelection({s.doc.objects().front().id});
    s.type({"Array", "3", "2", "1", "10", "20", ""});
    std::vector<std::string> keys;
    for (const auto& v : s.adj.values()) keys.push_back(v.key);
    // Counts named as the options that show them, spacings from the prompts' words; ZSpacing (never typed) as an option.
    const std::vector<std::string> want = {"XNumber", "YNumber", "ZNumber", "XSpacing", "YSpacing", "Reference", "ZSpacing"};
    CHECK(keys == want);
    // A number typed after an option's name is that option.
    S f;
    f.doc.add(*boxB(0, 0, 0, 10, 10, 10));
    const dn::ObjectId id = f.doc.objects().front().id;
    f.type({"FilletEdge", "Radius", "1"});
    f.run.input(dn::Input::pickedEdge(id, 0, ON_3dPoint::UnsetPoint));
    f.enterWhileAsking();
    const auto fv = f.adj.values();
    CHECK(!fv.empty() && fv[0].key == "Radius" && fv[0].kind == dn::AdjustSlot::Kind::Answer && fv[0].number);
    CHECK(std::count_if(fv.begin(), fv.end(), [](const dn::AdjustSlot& v) { return v.key == "Radius"; }) == 1);
    // Picked inputs (the edge, the Enters) are not values.
    CHECK(std::none_of(fv.begin(), fv.end(), [](const dn::AdjustSlot& v) { return v.key.empty(); }));
}

// Refusals: nothing yet, an unknown value, a wrong type, a command that cannot run again, a superseded step.
TEST(adjust71c_refusals)
{
    S s;
    CHECK(s.adj.why() == "No step to adjust: run a command first." && !s.adj.adjust({{"Height", "2"}}).ok);
    s.type({"Box", "0,0,0", "10,10,0", "5"});
    auto r = s.adj.adjust({{"Depth", "2"}});
    CHECK(!r.ok && r.why.find("no value 'Depth'") != std::string::npos && r.why.find("Height") != std::string::npos);
    r = s.adj.adjust({{"Height", "tall"}});
    CHECK(!r.ok && r.why.find("is a number") != std::string::npos);
    r = s.adj.adjust({{"BothSides", "maybe"}});
    CHECK(!r.ok && r.why.find("Yes or No") != std::string::npos);
    // The same value: nothing done, no step.
    const size_t steps = s.doc.undoCount();
    const unsigned long rev = s.doc.revision();
    r = s.adj.adjust({{"Height", "5.0"}});
    CHECK(r.ok && r.changed.empty() && s.doc.undoCount() == steps && s.doc.revision() == rev);
    // A command started and cancelled leaves the box the step to adjust.
    s.type({"Sphere"});
    s.run.input(dn::Input::escape());
    CHECK(s.adj.current() && s.adj.current()->name == "Box");
    // Superseded: another change after the step (a point added outside any command).
    s.doc.beginUndo("Point");
    s.doc.add(ON_Point(ON_3dPoint(30, 0, 0)));
    s.doc.endUndo();
    CHECK(!s.adj.current() && s.adj.values().empty());
    r = s.adj.adjust({{"Height", "7"}});
    CHECK(!r.ok && r.why.find("superseded") != std::string::npos && r.why.find("Box") != std::string::npos);
    // Undone: superseded too.
    S u;
    u.type({"Sphere", "0,0,0", "5"});
    u.type({"Undo"});
    CHECK(!u.adj.current() && u.adj.why().find("superseded") != std::string::npos);
    // A command that cannot run again yet: no values, a clear refusal.
    S l;
    l.type({"Line", "0,0,0", "10,0,0"});
    CHECK(!l.adj.current() && l.adj.values().empty() && l.adj.why().find("Line cannot be adjusted") != std::string::npos);
    r = l.adj.adjust({{"Length", "3"}});
    CHECK(!r.ok && r.why.find("cannot be adjusted") != std::string::npos);
    CHECK(dn::rerunRule("Smooth").why.find("own window") != std::string::npos && !dn::rerunRule("Sculpt").ok);
    CHECK(dn::rerunRule("FilletEdge").ok && dn::rerunRule("booleandifference").ok);
    // A command running: refused until it ends.
    S w;
    w.type({"Box", "0,0,0", "10,10,0", "5"});
    w.type({"Sphere"});
    CHECK(!w.adj.current() && w.adj.why().find("Sphere is running") != std::string::npos);
}

// Changed again and again: always one step; a value that fails keeps the step as it was, still adjustable.
TEST(adjust71c_again_and_failure)
{
    S s;
    const size_t steps0 = s.doc.undoCount();
    s.type({"Cylinder", "0,0,0", "5", "10"});
    CHECK(s.adj.adjust({{"Radius", "3"}}).ok);
    CHECK(s.adj.adjust({{"Height", "4"}}).ok);
    const auto r = s.adj.adjust({{"Radius", "2"}, {"Height", "6"}});
    CHECK(r.ok && r.changed.size() == 2 && s.doc.undoCount() == steps0 + 1 && s.doc.objects().size() == 1);
    const ON_BoundingBox bb = s.doc.objects().front().geometry->BoundingBox();
    CHECK(std::abs(bb.m_max.x - 2) < 1e-9 && std::abs(bb.m_max.z - 6) < 1e-9);
    CHECK(r.made.size() == 1 && r.made[0] == s.doc.objects().front().id);
    // A radius of 0: the cylinder cannot be made; the step stays as it was (radius 2, height 6), one step, still current.
    const auto bad = s.adj.adjust({{"Radius", "0"}});
    CHECK(!bad.ok && bad.why.find("The step is as it was") != std::string::npos);
    CHECK(s.doc.objects().size() == 1 && s.doc.undoCount() == steps0 + 1 && !s.run.active());
    CHECK(std::abs(s.doc.objects().front().geometry->BoundingBox().m_max.x - 2) < 1e-9);
    CHECK(s.adj.current() && s.adj.adjust({{"Radius", "1"}}).ok);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
}

// With construction history recorded, the values go through History: the child is made again in place (same id),
// merged into the command's one step; it equals ExtrudeCrv run fresh with the value and still follows its curve.
TEST(adjust71c_through_history)
{
    auto make = [](S& s, const std::string& d) {
        const dn::ObjectId c = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
        s.doc.setSelection({c});
        dn::historySettings().record = true;
        s.type({"ExtrudeCrv", d});
        return c;
    };
    S a;
    const size_t steps0 = a.doc.undoCount();
    const dn::ObjectId curve = make(a, "5");
    CHECK(a.adj.current() && a.adj.current()->history);
    const dn::ObjectId child = a.adj.current()->made.at(0);
    const auto r = a.adj.adjust({{"ExtrusionDistance", "9"}});
    CHECK(r.ok && r.viaHistory && a.doc.find(child) && a.doc.undoCount() == steps0 + 1);  // still the one ExtrudeCrv step
    S b;
    make(b, "9");
    CHECK(samePrint(fingerprint(a.doc), fingerprint(b.doc)));
    CHECK(a.adj.values().at(0).value == "9");
    // The child keeps its history, with the new distance.
    CHECK(dn::historyOf(*a.doc.find(child)) != nullptr && dn::historyOf(*a.doc.find(child))->value("distance") == 9);
    // One undo: back to the curve alone.
    a.type({"Undo"});
    CHECK(a.doc.objects().size() == 1 && a.doc.find(curve) && !a.doc.find(child));
    dn::historySettings().record = false;
}

// Card 71G (scoring live71 l71_04): edges picked before FilletEdge ran (select_parts, Ctrl+Shift) were not handed back
// when it ran again ("FilletEdge still asked 'Select edges to fillet'"). Now the run keeps them: the result equals
// FilletEdge run fresh with the new radius on the same four edges, still one undo step.
TEST(adjust71c_edges_picked_first)
{
    auto make = [](S& s, const std::string& r) {
        const dn::ObjectId id = s.doc.add(*boxB(0, 0, 0, 40, 40, 20));
        s.doc.setEdgeParts({{id, edgeNear(s.doc, id, P(20, 0, 20))}, {id, edgeNear(s.doc, id, P(40, 20, 20))},
                            {id, edgeNear(s.doc, id, P(20, 40, 20))}, {id, edgeNear(s.doc, id, P(0, 20, 20))}});
        s.run.holdOptions({{"Radius", r}});
        s.run.start("FilletEdge");
        s.enterWhileAsking();
    };
    S a;
    make(a, "2");
    const size_t steps = a.doc.undoCount();
    CHECK(a.adj.current() != nullptr);
    const auto r = a.adj.adjust({{"Radius", "5"}});
    if (!r.ok) std::printf("  %s\n", r.why.c_str());
    CHECK(r.ok && a.doc.undoCount() == steps && a.doc.objects().size() == 1);
    S b;
    make(b, "5");
    CHECK(samePrint(fingerprint(a.doc), fingerprint(b.doc)));
    S c;
    make(c, "2");
    CHECK(!samePrint(fingerprint(a.doc), fingerprint(c.doc)));
    a.type({"Undo"});
    const ON_Brep* br = ON_Brep::Cast(a.doc.objects().front().geometry.get());
    CHECK(a.doc.objects().size() == 1 && br && br->m_F.Count() == 6);
}

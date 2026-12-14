// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Rebuild (docs/commands/rebuild.md, section 5).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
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
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId add(const ON_Geometry& g) { return doc.add(g); }
    const ON_Geometry* geo(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
    void rebuild(std::vector<dn::ObjectId> ids, std::initializer_list<const char*> in)
    {
        doc.setSelection(ids);
        type({"Rebuild"});
        type(in);
    }
};

// A wavy cubic curve with 20 control points.
ON_NurbsCurve wavy()
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 20; ++i) pts.push_back(P(i, 2 * std::sin(i * 0.6), 0.5 * std::cos(i * 0.4)));
    ON_NurbsCurve c;
    c.CreateClampedUniformNurbs(3, 4, 20, pts.data());
    return c;
}

// The largest distance from points along `a` to the polyline of `b` sampled finely.
double gap(const ON_Curve& a, const ON_Curve& b)
{
    std::vector<ON_3dPoint> poly;
    for (int i = 0; i <= 4000; ++i) poly.push_back(b.PointAt(b.Domain().ParameterAt(i / 4000.0)));
    double worst = 0;
    for (int k = 0; k <= 400; ++k) {
        const ON_3dPoint p = a.PointAt(a.Domain().ParameterAt(k / 400.0));
        double best = 1e300;
        for (size_t i = 1; i < poly.size(); ++i) {
            const ON_3dVector d = poly[i] - poly[i - 1];
            const double t = std::clamp(((p - poly[i - 1]) * d) / (d * d), 0.0, 1.0);
            best = std::min(best, p.DistanceTo(poly[i - 1] + t * d));
        }
        worst = std::max(worst, best);
    }
    return worst;
}

// The deviation the command reported last ("Maximum deviation 0.123 mm").
double reported(const std::string& said)
{
    const size_t at = said.rfind("Maximum deviation ");
    return at == std::string::npos ? -1 : std::atof(said.c_str() + at + 18);
}
}  // namespace

TEST(rebuild_1_curve_8_points)
{
    Session s;
    const ON_NurbsCurve w = wavy();
    const auto id = s.add(w);
    s.rebuild({id}, {});
    CHECK(s.run.active() && s.run.prompt().options[0].value == "20" && s.run.prompt().options[1].value == "3");
    s.type({"PointCount", "8", ""});
    const auto* c = ON_NurbsCurve::Cast(s.geo(id));
    CHECK(c && c->CVCount() == 8 && c->Degree() == 3 && c->IsValid());
    CHECK(c && c->PointAtStart().DistanceTo(w.PointAtStart()) < 1e-12 && c->PointAtEnd().DistanceTo(w.PointAtEnd()) < 1e-12);
    // Evenly spaced knots.
    bool even = true;
    if (c)
        for (int k = c->Order() - 1; k < c->CVCount() - 1; ++k)
            even = even && std::abs((c->Knot(k + 1) - c->Knot(k)) - (c->Knot(c->Order() - 1) - c->Knot(c->Order() - 2))) < 1e-12;
    CHECK(even);
    const double dev = reported(s.said);
    CHECK(c && dev > 0 && std::abs(dev - gap(w, *c)) < 0.01 * dev + 0.002);
}

TEST(rebuild_2_degree_5)
{
    Session s;
    const auto id = s.add(wavy());
    s.rebuild({id}, {"PointCount", "8", "Degree", "5", ""});
    const auto* c = ON_NurbsCurve::Cast(s.geo(id));
    CHECK(c && c->Degree() == 5 && c->CVCount() == 8);
}

TEST(rebuild_3_too_few_points)
{
    Session s;
    const auto id = s.add(wavy());
    s.rebuild({id}, {"PointCount", "3"});
    CHECK(s.said.find("at least degree + 1") != std::string::npos);
    s.type({""});
    CHECK(s.run.active() && ON_NurbsCurve::Cast(s.geo(id))->CVCount() == 20);  // nothing done
    s.run.input(dn::Input::escape());
}

TEST(rebuild_4_circle_stays_closed)
{
    Session s;
    const auto id = s.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    s.rebuild({id}, {"PointCount", "12", "Degree", "3", ""});
    const auto* c = ON_NurbsCurve::Cast(s.geo(id));
    CHECK(c && c->IsClosed() && c->IsPeriodic() && c->CVCount() == 15);  // 12 points, 3 repeated
    double worst = 0;
    if (c)
        for (int i = 0; i <= 200; ++i) {
            const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 200.0));
            worst = std::max(worst, std::abs(std::hypot(p.x, p.y) - 10));
        }
    CHECK(worst < 0.1);
}

TEST(rebuild_5_rectangle_smoothed)
{
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 5), P(0, 5), P(0, 0)}) pts.Append(p);
    const auto id = s.add(ON_PolylineCurve(pts));
    s.rebuild({id}, {"PointCount", "12", "Degree", "3", ""});
    const auto* c = ON_NurbsCurve::Cast(s.geo(id));
    CHECK(c && c->IsClosed() && c->IsValid());
    CHECK(reported(s.said) > 0.1);  // the corners are rounded off
}

TEST(rebuild_6_keep_end_directions)
{
    Session s;
    const ON_NurbsCurve w = wavy();
    const auto id = s.add(w);
    s.rebuild({id}, {"PointCount", "6", "PreserveTangents", ""});
    const auto* c = ON_NurbsCurve::Cast(s.geo(id));
    CHECK(c && c->CVCount() == 6);
    CHECK(c && c->TangentAt(c->Domain().Min()) * w.TangentAt(w.Domain().Min()) > 1 - 1e-9);
    CHECK(c && c->TangentAt(c->Domain().Max()) * w.TangentAt(w.Domain().Max()) > 1 - 1e-9);
}

namespace {
// A wavy cubic surface with 8 x 8 control points over 0..10 x 0..10.
std::unique_ptr<ON_Brep> wavySurface()
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, 8, 8);
    ON_MakeClampedUniformKnotVector(4, 8, s->m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 8, s->m_knot[1], 1.0);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) s->SetCV(i, j, P(i * 10.0 / 7, j * 10.0 / 7, std::sin(i * 0.9) * std::cos(j * 0.7)));
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* raw = s;
    b->Create(raw);
    return b;
}
}  // namespace

TEST(rebuild_7_surface_6_by_6)
{
    Session s;
    auto original = wavySurface();
    const auto id = s.add(*original);
    s.rebuild({id}, {"UPointCount", "6", "VPointCount", "6", ""});
    const auto* b = ON_Brep::Cast(s.geo(id));
    const auto* ns = b ? ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) : nullptr;
    CHECK(ns && ns->CVCount(0) == 6 && ns->CVCount(1) == 6 && ns->Degree(0) == 3 && b->IsValid());
    // The edges stay on the original edges, within the deviation reported.
    const double dev = reported(s.said);
    double worst = 0;
    const ON_Surface* o = original->m_F[0].SurfaceOf();
    if (ns)
        for (int k = 0; k <= 50; ++k)
            for (double v : {0.0, 1.0}) {
                const double t = k / 50.0;
                worst = std::max(worst, ns->PointAt(ns->Domain(0).ParameterAt(t), ns->Domain(1).ParameterAt(v))
                                            .DistanceTo(o->PointAt(o->Domain(0).ParameterAt(t), o->Domain(1).ParameterAt(v))));
            }
    CHECK(dev > 0 && worst <= 2 * dev + 1e-6);
}

TEST(rebuild_8_trimmed_keeps_hole)
{
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    const ON_PolylineCurve outer(pts);
    const ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
    auto faces = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, 0.001);
    const auto id = s.add(*faces.breps[0]);
    s.rebuild({id}, {"UPointCount", "4", "VPointCount", "4", ""});
    const auto* b = ON_Brep::Cast(s.geo(id));
    CHECK(b && b->IsValid() && b->m_L.Count() == 2 && ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()));
}

TEST(rebuild_9_polysurface_refused)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    s.rebuild({s.doc.objects().back().id}, {});
    CHECK(!s.run.active() && s.said.find("polysurface cannot be rebuilt") != std::string::npos);
}

TEST(rebuild_10_keep_input)
{
    Session s;
    const auto id = s.add(wavy());
    s.rebuild({id}, {"DeleteInput", "PointCount", "8", ""});
    CHECK(ON_NurbsCurve::Cast(s.geo(id))->CVCount() == 20 && s.doc.objects().size() == 2);
    CHECK(s.doc.selected().size() == 1 && ON_NurbsCurve::Cast(s.geo(s.doc.selected()[0]))->CVCount() == 8);
}

TEST(rebuild_11_undo_and_file)
{
    Session s;
    const auto c = s.add(wavy());
    const auto f = s.add(*wavySurface());
    s.rebuild({c, f}, {"PointCount", "8", "UPointCount", "5", "VPointCount", "6", ""});
    CHECK(ON_NurbsCurve::Cast(s.geo(c))->CVCount() == 8);
    s.type({"Undo"});
    CHECK(ON_NurbsCurve::Cast(s.geo(c))->CVCount() == 20);
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_rebuild.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int ok = 0;
    for (const auto& o : back.objects()) {
        if (const auto* nc = ON_NurbsCurve::Cast(o.geometry.get())) ok += nc->IsValid() && nc->CVCount() == 8;
        if (const auto* b = ON_Brep::Cast(o.geometry.get()))
            if (const auto* ns = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf())) ok += b->IsValid() && ns->CVCount(0) == 5 && ns->CVCount(1) == 6;
    }
    CHECK(ok == 2);
    std::filesystem::remove(path);
}

// Markup 20261111-203608: an ellipsoid rebuilt to 16 x 9 cubic stayed open at its poles
// (the end rows of points were fitted, not pinned), so Boolean refused it.
TEST(rebuild_12_ellipsoid_stays_closed)
{
    Session s;
    s.type({"Ellipsoid", "-27.1204,4.9362,0", "24.7995,-5.40755,0", "30.7598,14.3919,0", "30.7598,14.3919,24.8888"});
    const auto id = s.doc.objects().back().id;
    CHECK(ON_Brep::Cast(s.geo(id)) && ON_Brep::Cast(s.geo(id))->IsSolid());
    s.rebuild({id}, {"VPointCount", "9", "UPointCount", "16", "UDegree", "3", "VDegree", "3", ""});
    const auto* b = ON_Brep::Cast(s.geo(id));
    const auto* ns = b ? ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) : nullptr;
    CHECK(ns && b->IsValid() && b->IsSolid());
    int naked = 0;
    if (b)
        for (int e = 0; e < b->m_E.Count(); ++e) naked += b->m_E[e].m_ti.Count() == 1;
    CHECK(naked == 0);
    CHECK(reported(s.said) > 0 && reported(s.said) < 0.2);
    // The ring of points next to each pole lies in the pole's flat tangent plane (the poles stay
    // smooth, not slight tips), and the result shows with a mesh of ordinary size.
    if (ns)
        for (int j : {1, ns->CVCount(1) - 2}) {
            ON_3dPoint pole, p;
            ns->GetCV(0, j == 1 ? 0 : ns->CVCount(1) - 1, pole);
            for (int i = 0; i < ns->CVCount(0); ++i) {
                ns->GetCV(i, j, p);
                CHECK(std::abs(p.z - pole.z) < 1e-9);
            }
        }
    if (b) CHECK(dn::meshBrep(*b, dn::displaySettings(*b)).vertices.size() < 20000);
    // And a sphere sunk into its top can be taken away from it.
    s.type({"Sphere", "-27.1204,4.9362,24", "4"});
    const auto ball = s.doc.objects().back().id;
    s.doc.clearSelection();
    s.type({"BooleanDifference"});
    s.doc.setSelection({id});
    s.type({""});
    s.doc.setSelection({ball});
    s.type({""});
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    const auto* d = s.doc.objects().empty() ? nullptr : ON_Brep::Cast(s.doc.objects().begin()->geometry.get());
    CHECK(d && d->IsSolid());
}

// An open surface's edges are kept exactly (its end points are pinned to the original's edges).
TEST(rebuild_13_open_surface_edges_kept)
{
    Session s;
    auto original = wavySurface();
    const auto id = s.add(*original);
    s.rebuild({id}, {"UPointCount", "6", "VPointCount", "6", ""});
    const auto* b = ON_Brep::Cast(s.geo(id));
    const auto* ns = b ? ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) : nullptr;
    const ON_Surface* o = original->m_F[0].SurfaceOf();
    CHECK(ns != nullptr);
    if (ns)
        for (double u : {0.0, 1.0})
            for (double v : {0.0, 1.0})
                CHECK(ns->PointAt(ns->Domain(0).ParameterAt(u), ns->Domain(1).ParameterAt(v))
                          .DistanceTo(o->PointAt(o->Domain(0).ParameterAt(u), o->Domain(1).ParameterAt(v))) < 1e-9);
}

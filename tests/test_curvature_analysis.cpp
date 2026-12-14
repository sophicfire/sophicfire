// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CurvatureAnalysis and CurvatureAnalysisOff (docs/commands/curvature_analysis.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurvatureAnalysis.h"
#include "core/Document.h"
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
    dn::ObjectId last() const { return doc.objects().back().id; }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
std::unique_ptr<ON_Brep> brepOf(const ON_NurbsSurface& s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = new ON_NurbsSurface(s);
    b->Create(made);
    return b;
}
// The values of a style over the vertices with curvature (and those away from the edges and poles, when `inner`).
std::vector<double> values(const std::shared_ptr<const ON_Geometry>& g, dn::CurvatureStyle s)
{
    std::vector<double> out;
    const auto c = dn::cachedCurvatureMesh(g);
    if (!c) return out;
    for (size_t i = 0; i < c->k1.size(); ++i)
        if (std::isfinite(c->k1[i])) out.push_back(dn::curvatureValue(s, c->k1[i], c->k2[i]));
    return out;
}
std::shared_ptr<const ON_Geometry> geometry(const Session& s, dn::ObjectId id) { return s.doc.find(id)->geometry; }
}  // namespace

TEST(curvana_1_sphere)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto v = values(geometry(s, s.last()), dn::CurvatureStyle::Gaussian);
    CHECK(v.size() > 100);
    bool even = true;
    for (double x : v) even = even && std::abs(x - 0.04) < 1e-6;
    CHECK(even);
    s.doc.setSelection({s.last()});
    s.type({"CurvatureAnalysis"});
    CHECK(s.doc.curvatureAnalysis(s.last()) && s.saidText("Gaussian from"));
    // One colour all over: the range is even about zero and 0.04 is at its top.
    CHECK(std::abs(dn::curvatureShade(dn::CurvatureStyle::Gaussian, 0.04, s.doc.curvatureRangeMin(), s.doc.curvatureRangeMax()) - 1) < 1e-6);
}

TEST(curvana_2_cylinder_styles)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto g = geometry(s, s.last());
    const auto c = dn::cachedCurvatureMesh(g);
    // The side's vertices: those 5 from the axis and not on the caps.
    bool ok = true;
    int side = 0;
    for (size_t i = 0; i < c->k1.size(); ++i) {
        const ON_3dPoint p = c->mesh->vertices[i];
        if (std::abs(std::hypot(p.x, p.y) - 5) > 1e-6 || p.z < 1e-6 || p.z > 10 - 1e-6) continue;
        const ON_3dVector n = c->mesh->normals[i];
        if (std::abs(n.z) > 1e-6) continue;  // a cap's copy of an edge point
        ++side;
        ok = ok && std::abs(dn::curvatureValue(dn::CurvatureStyle::Gaussian, c->k1[i], c->k2[i])) < 1e-9;
        ok = ok && std::abs(std::abs(dn::curvatureValue(dn::CurvatureStyle::Mean, c->k1[i], c->k2[i])) - 0.1) < 1e-6;
        ok = ok && std::abs(dn::curvatureValue(dn::CurvatureStyle::MinRadius, c->k1[i], c->k2[i]) - 5) < 1e-6;
        ok = ok && dn::curvatureValue(dn::CurvatureStyle::MaxRadius, c->k1[i], c->k2[i]) > 1e6;
    }
    CHECK(side > 10 && ok);
    // An infinite radius is at the blue end, a small one at the red end.
    CHECK(dn::curvatureShade(dn::CurvatureStyle::MaxRadius, INFINITY, 1, 10) == 0);
    CHECK(dn::curvatureShade(dn::CurvatureStyle::MinRadius, 1, 1, 10) == 1);
}

TEST(curvana_3_4_saddle_and_plane)
{
    ON_NurbsSurface saddle(3, false, 3, 3, 3, 3);
    saddle.MakeClampedUniformKnotVector(0, 1.0);
    saddle.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) saddle.SetCV(i, j, P(i * 5.0, j * 5.0, (i - 1) * (j - 1) * 4.0));
    const std::shared_ptr<const ON_Geometry> g(brepOf(saddle).release());
    bool negative = true;
    for (double x : values(g, dn::CurvatureStyle::Gaussian)) negative = negative && x < 0;
    CHECK(negative);
    Session s;
    s.type({"Plane", "0,0", "10,10"});
    const auto p = geometry(s, s.last());
    bool flat = true;
    for (double x : values(p, dn::CurvatureStyle::Mean)) flat = flat && std::abs(x) < 1e-12;
    for (double x : values(p, dn::CurvatureStyle::MinRadius)) flat = flat && std::isinf(x);
    CHECK(flat && !values(p, dn::CurvatureStyle::Gaussian).empty());
    float c[3];
    dn::curvatureColour(0, c);
    CHECK(c[2] == 1 && c[0] == 0);
    dn::curvatureColour(0.5, c);
    CHECK(c[1] == 1 && c[0] == 0 && c[2] == 0);
    dn::curvatureColour(1, c);
    CHECK(c[0] == 1 && c[2] == 0);
}

TEST(curvana_5_auto_range_ignores_a_spike)
{
    // A gentle sheet with one sharp dent.
    ON_NurbsSurface n(3, false, 4, 4, 12, 12);
    n.MakeClampedUniformKnotVector(0, 1.0);
    n.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < 12; ++j) n.SetCV(i, j, P(i * 3.0, j * 3.0, std::sin(0.2 * i) + (i == 6 && j == 6 ? -6.0 : 0.0)));
    const std::shared_ptr<const ON_Geometry> g(brepOf(n).release());
    auto v = values(g, dn::CurvatureStyle::Mean);
    double most = 0;
    for (double x : v) most = std::max(most, std::abs(x));
    double lo = 0, hi = 0;
    CHECK(dn::autoCurvatureRange({g}, dn::CurvatureStyle::Mean, lo, hi));
    CHECK(hi < 0.6 * most && std::abs(lo + hi) < 1e-12);
}

TEST(curvana_6_7_range_typed_and_shared)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.type({"Sphere", "20,0,0", "2"});
    const auto b = s.last();
    s.doc.setSelection({a});
    s.type({"CurvatureAnalysis"});
    const double autoHi = s.doc.curvatureRangeMax();
    s.doc.setSelection({b});
    s.type({"CurvatureAnalysis"});
    CHECK(s.doc.curvatureRangeMax() > autoHi);  // worked out again for both, one range for both
    s.doc.clearSelection();
    s.type({"CurvatureAnalysis", "Range", "x", "-0.1", "-0.2", "0.3", ""});
    CHECK(s.saidText("Type a number") && s.saidText("above the smallest") && !s.run.active());
    CHECK(s.doc.curvatureRangeTyped() && s.doc.curvatureRangeMin() == -0.1 && s.doc.curvatureRangeMax() == 0.3);
    s.doc.clearSelection();
    s.type({"CurvatureAnalysis", "Style"});
    CHECK(s.doc.curvatureAnalysisStyle() == 1 && s.doc.curvatureRangeMax() == 0.3);  // a typed range stays
    s.type({"AutoRange", ""});
    CHECK(!s.doc.curvatureRangeTyped() && s.doc.curvatureRangeMax() != 0.3);
}

TEST(curvana_8_trimmed_and_polysurfaces)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto ball = s.last();
    s.type({"Box", "0,-10", "10,10", "20"});
    const auto box = s.last();
    s.doc.clearSelection();
    s.type({"BooleanDifference"});
    s.doc.setSelection({ball});
    s.type({""});
    s.doc.setSelection({box});
    s.type({""});
    const auto g = geometry(s, s.last());
    const auto c = dn::cachedCurvatureMesh(g);
    CHECK(c && !c->k1.empty());
    // On the sphere part 0.04, on the flat cuts 0; nothing in between from the other side of a seam.
    bool sorted = true;
    for (size_t i = 0; i < c->k1.size(); ++i) {
        if (!std::isfinite(c->k1[i])) continue;
        const double k = dn::curvatureValue(dn::CurvatureStyle::Gaussian, c->k1[i], c->k2[i]);
        sorted = sorted && (std::abs(k) < 1e-9 || std::abs(k - 0.04) < 1e-6);
    }
    CHECK(sorted);
}

TEST(curvana_9_10_11_zebra_changes_and_off)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.doc.setSelection({a});
    s.type({"Zebra"});
    s.doc.setSelection({a});
    s.type({"CurvatureAnalysis"});
    CHECK(s.doc.curvatureAnalysis(a) && !s.doc.zebra(a));
    s.doc.setSelection({a});
    s.type({"Zebra"});
    CHECK(!s.doc.curvatureAnalysis(a) && s.doc.zebra(a));
    s.doc.setSelection({a});
    s.type({"CurvatureAnalysis"});
    const auto before = dn::cachedCurvatureMesh(geometry(s, a));
    s.doc.setSelection({a});
    s.type({"Move", "0,0", "5,0"});
    const auto after = dn::cachedCurvatureMesh(geometry(s, a));
    CHECK(s.doc.curvatureAnalysis(a) && after != before && std::abs(after->mesh->vertices[0].x - before->mesh->vertices[0].x - 5) < 1e-9);
    s.type({"CurvatureAnalysisOff"});
    CHECK(!s.doc.anyCurvatureAnalysis());
    s.doc.setSelection({a});
    s.type({"CurvatureAnalysis"});
    s.doc.setSelection({a});
    s.type({"Delete"});
    CHECK(!s.doc.anyCurvatureAnalysis());
}

TEST(curvana_12_14_skips_and_records_nothing)
{
    Session s;
    s.type({"Point", "1,1"});
    const auto pt = s.last();
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(5, 5)));
    s.type({"Sphere", "0,0,0", "5"});
    const auto ball = s.last();
    s.doc.setSelection({pt, line, ball});
    s.type({"CurvatureAnalysis"});
    CHECK(s.doc.curvatureAnalysis(ball) && s.saidText("2 objects skipped"));
    const size_t n = s.doc.objects().size();
    s.type({"CurvatureAnalysisOff", "Undo"});  // takes back the sphere: the colours left no step of their own
    CHECK(s.doc.objects().size() == n - 1);
}

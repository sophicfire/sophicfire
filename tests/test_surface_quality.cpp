// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 34A (docs/commands/ai_freeform.md, "AI 的眼睛"): surface quality as numbers: check continuity, reflection,
// curvature, fairness, draft and deviation; list_edges' continuity, list_faces' curvature and fillets, get_object's
// surface structure and colour.
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>

#include "core/Document.h"
#include "core/FilletEdge.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/Rebuild.h"
#include "core/SurfaceQuality.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

const dn::Info* result(const dn::Info& r, const std::string& check, size_t nth = 0)
{
    const dn::Info* list = r.get("results");
    if (!list) return nullptr;
    for (const auto& row : list->list)
        if (row.get("check") && row.get("check")->text == check && nth-- == 0) return &row;
    return nullptr;
}
// The row of `check` for the pair (with "ids").
const dn::Info* pairResult(const dn::Info& r, const std::string& check)
{
    const dn::Info* list = r.get("results");
    if (!list) return nullptr;
    for (const auto& row : list->list)
        if (row.get("check") && row.get("check")->text == check && row.get("ids")) return &row;
    return nullptr;
}
double num(const dn::Info* row, const char* key) { return row && row->get(key) ? row->get(key)->number : std::nan(""); }
std::string text(const dn::Info* row, const char* key) { return row && row->get(key) ? row->get(key)->text : std::string(); }
bool flag(const dn::Info* row, const char* key) { return row && row->get(key) && row->get(key)->flag; }

std::unique_ptr<ON_Brep> brepOf(ON_Surface* s)
{
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    b->Create(s);
    return b;
}

// A Bezier patch: x along u over [x0, x1], y along v over [y0, y1], heights z[i][j] (nu x nv control points).
ON_NurbsSurface* patch(int nu, int nv, double x0, double x1, double y0, double y1, const std::function<double(int, int)>& z)
{
    auto* s = new ON_NurbsSurface(3, false, nu, nv, nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j)
            s->SetCV(i, j, P(x0 + (x1 - x0) * i / (nu - 1), y0 + (y1 - y0) * j / (nv - 1), z(i, j)));
    return s;
}

// A flat strip y in [-10, 0] and a strip y in [0, 6] rising as z = c y^k (k 2: curved at the seam, G1; k 3: G2).
std::pair<dn::ObjectId, dn::ObjectId> stripPair(dn::Document& doc, int k)
{
    const auto flat = brepOf(patch(2, 2, 0, 10, -10, 0, [](int, int) { return 0.0; }));
    // z = c y^k on [0, L] as a Bezier of degree k: its control heights are 0 but the last, c L^k.
    const double L = 6, c = 0.05;
    const auto up = brepOf(patch(2, k + 1, 0, 10, 0, L, [&](int, int j) { return j == k ? c * std::pow(L, k) : 0.0; }));
    return {doc.add(*flat), doc.add(*up)};
}

}  // namespace

// Acceptance row 1: two surfaces meeting tangent, curved differently: G0 about 0, G1 about 0, G2 differs, with where.
TEST(surface_quality_g1_pair)
{
    dn::Document doc;
    const auto [a, b] = stripPair(doc, 2);
    dn::CheckRequest q;
    q.ids = {a, b};
    q.checks = {"continuity"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* c = pairResult(r, "continuity");
    CHECK(c != nullptr);
    CHECK(near(num(c, "seams"), 1, 0));
    CHECK(num(c, "max_gap") < 1e-6);
    CHECK(num(c, "max_angle_degrees") < 1e-3);
    CHECK(num(c, "max_curvature_difference") > 0.9);  // flat against curved: 100 %
    const dn::Info* at = c ? c->get("max_curvature_difference_at") : nullptr;
    CHECK(at && at->list.size() == 3 && near(at->list[1].number, 0, 1e-6));  // on the seam, y 0
    const dn::Info* levels = c ? c->get("levels") : nullptr;
    CHECK(levels && near(num(levels, "G1"), 1, 0) && near(num(levels, "G2"), 0, 0));
    CHECK(flag(c, "pass"));
    // Required G2: fails, and says the seam is G1.
    q.level = "G2";
    const dn::Info r2 = dn::runChecks(doc, q);
    CHECK(!flag(&r2, "pass"));
    CHECK(text(pairResult(r2, "continuity"), "summary").find("below G2") != std::string::npos);
    // The numeric zebra: the stripes are continuous (no jump) but kink.
    dn::CheckRequest z;
    z.ids = {a, b};
    z.checks = {"reflection"};
    const dn::Info rz = dn::runChecks(doc, z);
    const dn::Info* s = pairResult(rz, "reflection");
    CHECK(num(s, "max_stripe_jump_degrees") < 1e-3 && num(s, "max_stripe_turn_change") > 0);
    const dn::Info* list = s ? s->get("stripes_by_seam") : nullptr;
    CHECK(list && !list->list.empty() && text(&list->list[0], "stripes") == "continuous, kinked");
}

// A curvature-continuous pair (z = c y^3 has no curvature at the seam) reads G2, and its stripes are smooth.
TEST(surface_quality_g2_pair)
{
    dn::Document doc;
    const auto [a, b] = stripPair(doc, 3);
    dn::CheckRequest q;
    q.ids = {a, b};
    q.checks = {"continuity", "reflection"};
    q.level = "G2";
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* c = pairResult(r, "continuity");
    CHECK(c && c->get("levels") && near(num(c->get("levels"), "G2"), 1, 0));
    CHECK(flag(&r, "pass"));
    const dn::Info* s = pairResult(r, "reflection");
    const dn::Info* list = s ? s->get("stripes_by_seam") : nullptr;
    CHECK(list && !list->list.empty() && text(&list->list[0], "stripes") == "continuous and smooth");
}

// A box's edge filleted (a rolling ball: G1 to the flat faces, not G2) and one blended (BlendEdge's section has no
// curvature at its ends: G2). list_edges says so edge by edge; list_faces calls the fillet a fillet with its radius.
TEST(surface_quality_fillet_and_blend)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(20, 0, 0), P(20, 10, 0), P(0, 10, 0), P(0, 0, 8), P(20, 0, 8), P(20, 10, 8), P(0, 10, 8)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    // The edge along x at y 0, z 8.
    int top = -1;
    for (int i = 0; i < box->m_E.Count(); ++i) {
        const ON_3dPoint m = box->m_E[i].PointAt(box->m_E[i].Domain().Mid());
        if (near(m.x, 10, 1e-6) && near(m.y, 0, 1e-6) && near(m.z, 8, 1e-6)) top = i;
    }
    CHECK(top >= 0);
    for (const bool blend : {false, true}) {
        dn::FilletResult f = blend ? dn::blendEdges(*box, {top}, 2, 0.001) : dn::filletEdges(*box, {top}, 2, 0.001);
        CHECK(f.brep != nullptr);
        if (!f.brep) continue;
        dn::Document doc;
        const auto id = doc.add(*f.brep);
        const dn::Object* o = doc.find(id);
        const dn::Info edges = dn::listEdges(doc, *o);
        int g1 = 0, g2 = 0, g0 = 0;
        for (const auto& e : edges.get("edges")->list) {
            const std::string lv = text(&e, "continuity");
            (lv == "G2" ? g2 : lv == "G1" ? g1 : lv == "G0" ? g0 : g0)++;
        }
        if (!blend) {
            CHECK(g1 == 2);  // the fillet's two sides
            const dn::Info faces = dn::listFaces(doc, *o);
            bool found = false;
            for (const auto& fr : faces.get("faces")->list)
                if (flag(&fr, "fillet")) found = (text(&fr, "type") == "fillet" || text(&fr, "type") == "cylinder") && near(num(&fr, "radius"), 2, 0.02);
            CHECK(found);
        } else {
            CHECK(g2 >= 2);  // the blend's two sides
        }
        dn::CheckRequest q;
        q.ids = {id};
        q.checks = {"continuity"};
        const dn::Info r = dn::runChecks(doc, q);
        const dn::Info* row = result(r, "continuity");
        CHECK(row && row->get("levels"));
        if (row && row->get("levels")) CHECK(near(num(row->get("levels"), "G1"), blend ? 0 : 2, 0));
    }
}

// A sphere: convex, Gaussian 1 / r^2 and mean 1 / r everywhere, smallest radius r. A saddle: Gaussian negative.
TEST(surface_quality_curvature)
{
    dn::Document doc;
    std::unique_ptr<ON_Brep> sphere(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const auto s = doc.add(*sphere);
    dn::CheckRequest q;
    q.ids = {s};
    q.checks = {"curvature"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* c = result(r, "curvature");
    CHECK(text(c, "shape") == "convex");
    CHECK(text(c, "gaussian_sign") == "positive");
    CHECK(c && near(c->get("gaussian")->list[0].number, 1.0 / 25, 1e-4) && near(c->get("gaussian")->list[1].number, 1.0 / 25, 1e-4));
    CHECK(c && near(c->get("mean")->list[0].number, 0.2, 1e-4) && near(c->get("mean")->list[1].number, 0.2, 1e-4));
    CHECK(near(num(c, "radius_min"), 5, 1e-3));
    CHECK(near(num(c, "sign_changes"), 0, 0));
    // A bending limit: radius 5 is tighter than 6.
    q.minRadius = 6;
    const dn::Info tight = dn::runChecks(doc, q);
    CHECK(!flag(&tight, "pass"));
    q.minRadius = 4;
    const dn::Info loose = dn::runChecks(doc, q);
    CHECK(flag(&loose, "pass"));

    // z = x^2 - y^2 over [-1, 1]^2 (Bernstein heights 1, -1, 1 each way).
    const double a[3] = {1, -1, 1};
    const auto saddle = brepOf(patch(3, 3, -1, 1, -1, 1, [&](int i, int j) { return a[i] - a[j]; }));
    const auto sd = doc.add(*saddle);
    dn::CheckRequest qs;
    qs.ids = {sd};
    qs.checks = {"curvature"};
    const dn::Info rs = dn::runChecks(doc, qs);
    const dn::Info* cs = result(rs, "curvature");
    CHECK(text(cs, "shape") == "saddle");
    CHECK(text(cs, "gaussian_sign") == "negative");
    CHECK(cs && cs->get("gaussian")->list[1].number < 0);
    // list_faces gives a free-form face its curvature.
    const dn::Info faces = dn::listFaces(doc, *doc.find(sd));
    const dn::Info* k = faces.get("faces")->list[0].get("curvature");
    CHECK(k && text(k, "shape") == "saddle" && text(k, "gaussian_sign") == "negative");
}

// Acceptance row 2: a wavy surface has inflections; rebuilt with fewer points it has fewer, and less variation.
TEST(surface_quality_fairness)
{
    dn::Document doc;
    // 12 x 4 control points, heights alternating along u.
    ON_NurbsSurface* wavy = new ON_NurbsSurface(3, false, 4, 4, 12, 4);
    wavy->MakeClampedUniformKnotVector(0, 1.0);
    wavy->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < 4; ++j) wavy->SetCV(i, j, P(i * 10, j * 10, (i % 2 ? 3 : -3) * (i > 0 && i < 11 ? 1 : 0)));
    const auto w = doc.add(*brepOf(wavy));
    dn::CheckRequest q;
    q.ids = {w};
    q.checks = {"fairness"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* f = result(r, "fairness");
    const double before = num(f, "inflections"), varBefore = num(f, "variation");
    CHECK(before >= 9);  // each u-section waves up and down
    CHECK(num(f, "most_in_one_section") >= 6);
    double dev = 0;
    std::string why;
    const ON_Surface& s = *ON_Brep::Cast(doc.find(w)->geometry.get())->m_F[0].SurfaceOf();
    const auto smooth = dn::rebuildSurface(s, 5, 4, 3, 3, dev, why);
    CHECK(smooth != nullptr);
    if (smooth) {
        const auto w2 = doc.add(*brepOf(smooth->Duplicate()));
        q.ids = {w2};
        const dn::Info r2 = dn::runChecks(doc, q);
        const dn::Info* f2 = result(r2, "fairness");
        CHECK(num(f2, "inflections") < before);
        CHECK(num(f2, "variation") < varBefore);
        // Before against after: how far the rebuild moved it.
        dn::CheckRequest d;
        d.ids = {w};
        d.against = {w2};
        d.checks = {"deviation"};
        const dn::Info rd = dn::runChecks(doc, d);
        const dn::Info* dv = result(rd, "deviation");
        CHECK(num(dv, "max") > 0.1 && num(dv, "max") <= dev * 1.5 + 0.5);
    }
    // A plane is perfectly fair.
    const auto flat = doc.add(*brepOf(patch(2, 2, 0, 10, 0, 10, [](int, int) { return 0.0; })));
    q.ids = {flat};
    const dn::Info rf = dn::runChecks(doc, q);
    CHECK(near(num(result(rf, "fairness"), "inflections"), 0, 0) && near(num(result(rf, "fairness"), "variation"), 0, 1e-9));
    // A curve too: a wavy curve has inflections, max_inflections fails it.
    ON_NurbsCurve crv(3, false, 4, 10);
    crv.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 10; ++i) crv.SetCV(i, P(i * 10, (i % 2 ? 4 : -4) * (i > 0 && i < 9 ? 1 : 0)));
    const auto ci = doc.add(crv);
    dn::CheckRequest qc;
    qc.ids = {ci};
    qc.checks = {"fairness"};
    qc.maxInflections = 1;
    const dn::Info rc = dn::runChecks(doc, qc);
    CHECK(num(result(rc, "fairness"), "inflections") >= 6 && !flag(&rc, "pass"));
}

// Seams of a capped cylinder: the side's own seam is G2, the rims G0; draft of a box: walls 0 degrees.
TEST(surface_quality_seams_and_draft)
{
    dn::Document doc;
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 5), 10);
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, true, true));
    const auto id = doc.add(*b);
    dn::QualityLimits lim;
    lim.size = 20;
    const auto seams = dn::polysurfaceSeams(*ON_Brep::Cast(doc.find(id)->geometry.get()), lim);
    int g0 = 0, g2 = 0;
    for (const auto& s : seams) (s.level == "G0" ? g0 : s.level == "G2" ? g2 : g0)++;
    CHECK(g0 == 2 && g2 == 1);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"draft"};
    q.minDraft = 1;
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* d = result(r, "draft");
    CHECK(near(num(d, "min_draft_degrees"), 0, 1e-6) && near(num(d, "max_draft_degrees"), 90, 1e-6));
    CHECK(!flag(&r, "pass"));
    // Pulled sideways (along x): the caps are walls now, the side still has 0 at its far left and right.
    q.direction = ON_3dVector(1, 0, 0);
    q.minDraft.reset();
    const dn::Info r2 = dn::runChecks(doc, q);
    CHECK(flag(&r2, "pass") && near(num(result(r2, "draft"), "min_draft_degrees"), 0, 1e-6));
}

// get_object: a surface's structure and the object's colour.
TEST(surface_quality_object_structure)
{
    dn::Document doc;
    const auto w = doc.add(*brepOf(patch(6, 4, 0, 50, 0, 30, [](int i, int j) { return double(i * j % 3); })));
    const dn::Info d = dn::objectDetails(doc, *doc.find(w));
    const dn::Info* s = d.get("surface");
    CHECK(s && s->get("degree")->list[0].number == 5 && s->get("degree")->list[1].number == 3 && s->get("control_points")->list[0].number == 6 &&
          s->get("control_points")->list[1].number == 4);
    CHECK(s && !flag(s, "rational") && !flag(s, "trimmed") && num(s, "kinks") == 0);
    CHECK(d.get("colour") && d.get("colour")->text.size() == 7 && d.get("colour")->text[0] == '#');
    CHECK(text(&d, "colour_from") == "layer");
    doc.setObjectColor(w, ON_Color(255, 0, 0));
    const dn::Info d2 = dn::objectDetails(doc, *doc.find(w));
    CHECK(text(&d2, "colour") == "#ff0000" && text(&d2, "colour_from") == "object");
    // A kink: a degree-1 direction has a kink at every interior knot where it bends.
    ON_NurbsSurface* k = new ON_NurbsSurface(3, false, 2, 2, 3, 2);
    k->MakeClampedUniformKnotVector(0, 1.0);
    k->MakeClampedUniformKnotVector(1, 1.0);
    k->SetCV(0, 0, P(0, 0, 0)), k->SetCV(1, 0, P(10, 0, 0)), k->SetCV(2, 0, P(20, 0, 10));
    k->SetCV(0, 1, P(0, 10, 0)), k->SetCV(1, 1, P(10, 10, 0)), k->SetCV(2, 1, P(20, 10, 10));
    const auto kid = doc.add(*brepOf(k));
    const dn::Info dk = dn::objectDetails(doc, *doc.find(kid));
    CHECK(dk.get("surface") && num(dk.get("surface"), "kinks") == 1);
}

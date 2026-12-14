// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59D2 (docs/commands/batch59_curved_architecture.md, "59D2 补修：曲面风格图标干净"): the curved styles' masses made
// clean. ShellRoof as a height field trimmed by arched edges (supports are corners of the trim, not squeezed patch
// corners); Hadid late (and the main file) one swept volume, not a band over a box; Ma Yansong a peak with strata;
// Hadid early's blades one solid with flat faces; Gehry a cluster of a few big billowing panels; curved forms drawn
// with weighted lines (silhouette heavy, folds lighter, seams faint), box styles as before.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/SubDShape.h"
#include "core/UrbanPlan.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassFlow.h"
#include "core/arch/MassForm.h"
#include "core/arch/StyleSheet.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
namespace st = dn::arch::style;
namespace fl = dn::flow;
using bld::Pt;
using bld::Region;

Region rect(double x0, double y0, double x1, double y1, double m) { return Region{{Pt(x0 * m, y0 * m), Pt(x1 * m, y0 * m), Pt(x1 * m, y1 * m), Pt(x0 * m, y1 * m)}, {}}; }

// A library style's mass on a W x D x H block.
ms::Form styleMass(const std::string& id, double m, double W = 40, double D = 26, double H = 21)
{
    st::Json style;
    std::string why;
    ms::Form F;
    if (!st::resolve(id, style, why)) {
        F.why = why;
        return F;
    }
    bld::Rules r;
    st::toRules(style, r, [](const std::string&) { return false; });
    ms::Request rq;
    rq.m = m, rq.tol = 1e-3 * m;
    rq.plan = rect(0, 0, W, D, m), rq.height = H * m, rq.storeys = std::max(1, int(std::lround(H / 3.3)));
    for (const auto& op : r.massing)
        if (ms::isFormOp(op.op)) rq.ops.push_back(op);
    rq.form = r.form;
    return ms::makeForm(rq);
}

int nakedEdges(const ON_Brep& b)
{
    int n = 0;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].TrimCount() == 1) ++n;
    return n;
}

int shown(const ms::Form& F, const std::string& kind)
{
    int n = 0;
    for (const auto& p : F.pieces) n += p.brep && p.shown && p.kind == kind ? 1 : 0;
    return n;
}

double sectionArea(const ms::Form& F, double z)
{
    Region r;
    return F.planAt(z, r) ? std::fabs(dn::urban::signedArea(r.outer)) : 0;
}

}  // namespace

// What was wrong with 59D's Ito tile (reported, not checked): the shell's pieces as they are made now.
TEST(styles_59d2_diagnose)
{
    for (const char* id : {"toyo-ito", "oscar-niemeyer", "zaha-hadid-early", "frank-gehry", "zaha-hadid-late", "expressionism"}) {
        const ms::Form F = styleMass(id, 1);
        std::printf("  %s: ok %d %s\n", id, F.ok, F.why.c_str());
        for (const auto& n : F.notes) std::printf("    note: %s\n", n.c_str());
        for (const auto& p : F.pieces) {
            if (!p.brep) continue;
            fl::QualityOptions qo;
            qo.fairness = std::string(id) == "expressionism";
            const fl::Quality Q = fl::checkQuality(*p.brep, qo, 1e-3);
            if (qo.fairness) std::printf("    concave %.4f, dents %zu\n", Q.concave, Q.dents.size());
            std::printf("    %s: faces %d valid %d solid %d naked %d; %s\n", p.kind.c_str(), p.brep->m_F.Count(), p.brep->IsValid(), p.brep->IsSolid(),
                        nakedEdges(*p.brep), Q.text().c_str());
            for (const auto& c : Q.crossings) std::printf("      crossing at %.2f %.2f %.2f\n", c.x, c.y, c.z);
            for (size_t i = 0; i < std::min<size_t>(4, Q.sharp.size()); ++i) std::printf("      tight at %.2f %.2f %.2f\n", Q.sharp[i].x, Q.sharp[i].y, Q.sharp[i].z);
        }
    }
}

TEST(styles_59d2_shell_roof_trimmed_by_arches)
{
    // Eight supports round a 40 x 26 m plan (Ito) and four at its corners (Niemeyer), metres and millimetres: one
    // surface trimmed by n arched edges, thickened to a closed solid of n + 2 faces, crossing nowhere.
    for (double m : {1.0, 1000.0})
        for (int k : {8, 4, 3}) {
            std::vector<ON_3dPoint> sup;
            for (int i = 0; i < k; ++i) {
                const double a = 2 * ON_PI * (i + 0.5) / k;
                sup.push_back(ON_3dPoint((20 + 21 * std::cos(a)) * m, (13 + 13.6 * std::sin(a)) * m, 0));
            }
            fl::ShellRoofOptions o;
            o.height = 17 * m;
            o.edgeRise = k == 4 ? 0.85 : 0.45;
            o.nudge = 0.5;
            o.thickness = 0.3 * m;
            o.metersPerUnit = 1 / m;
            const auto r = fl::shellRoof(sup, o, 1e-3 * m);
            std::printf("  %d supports (m %g): %s; p90 %.3f -> %.3f; %.0f ms\n", k, m, r.quality.text().c_str(), r.p90Before, r.p90After, r.ms);
            for (const auto& n : r.notes) std::printf("    note: %s\n", n.c_str());
            CHECK(r.error.empty() && r.brep && r.surface);
            if (!r.brep || !r.surface) continue;
            CHECK(r.surface->m_F.Count() == 1 && r.surface->m_E.Count() == k && nakedEdges(*r.surface) == k);
            CHECK(r.brep->IsSolid() && r.brep->m_F.Count() == k + 2);
            CHECK(!r.quality.selfIntersects && r.quality.problems.empty());
            CHECK(r.p90After >= 0 && r.p90After <= r.p90Before + 1e-9);
            // The edges are the arches: down at the supports, up at their middles to about the edge rise.
            for (int e = 0; e < r.surface->m_E.Count(); ++e) {
                const ON_BrepEdge& ed = r.surface->m_E[e];
                const double z0 = ed.PointAtStart().z, z1 = ed.PointAtEnd().z, zm = ed.PointAt(ed.Domain().Mid()).z;
                CHECK(std::fabs(z0) < 0.15 * m && std::fabs(z1) < 0.15 * m);  // the grid fit near a support: centimetres
                CHECK(std::fabs(zm - o.edgeRise * o.height) < 0.15 * o.height);  // the nudge moves the edges half as far as the inside
            }
            // The top near the height.
            CHECK(std::fabs(r.surface->BoundingBox().m_max.z - o.height) < 0.15 * o.height);
        }
}

TEST(styles_59d2_hadid_swept_volume)
{
    for (double m : {1.0, 1000.0}) {
        // Late: one volume (no band over a glass box), rising out of the ground at one end: its section half way up is
        // much shorter than the plan.
        const ms::Form late = styleMass("zaha-hadid-late", m);
        CHECK(late.ok);
        if (!late.ok) std::printf("    late: %s\n", late.why.c_str());
        CHECK(shown(late, "mass") == 1 && shown(late, "skin") == 0 && shown(late, "glass") == 0);
        for (const auto& p : late.pieces)
            if (p.brep) CHECK(p.brep->IsSolid() && p.brep->m_F.Count() <= 4);  // roof, floor, two end caps
        const double foot = sectionArea(late, 0.02 * late.height), mid = sectionArea(late, 0.5 * late.height);
        CHECK(foot > 0.8 * 40 * 26 * m * m && mid < 0.7 * foot);
        // The main file on the same low block: the same language.
        const ms::Form main = styleMass("zaha-hadid", m);
        CHECK(main.ok && shown(main, "mass") == 1 && shown(main, "skin") == 0);
        // On a tower: upright, one smooth volume (no strata drawn on it; see the sheet test).
        const ms::Form tower = styleMass("zaha-hadid", m, 30, 22, 80);
        CHECK(tower.ok && shown(tower, "mass") == 1);
        if (!tower.ok) std::printf("    tower: %s\n", tower.why.c_str());
        for (const auto& n : tower.notes) std::printf("    tower note: %s\n", n.c_str());
    }
}

TEST(styles_59d2_ma_yansong_peak)
{
    // A mountain: a wide foot, a small top; on a tower the top is a fraction of the foot, where Hadid's tower keeps most
    // of its size up to its crown.
    for (double m : {1.0, 1000.0}) {
        const ms::Form low = styleMass("ma-yansong", m);
        CHECK(low.ok && shown(low, "mass") == 1);
        if (!low.ok) std::printf("    ma low: %s\n", low.why.c_str());
        const ms::Form ma = styleMass("ma-yansong", m, 30, 22, 80), za = styleMass("zaha-hadid", m, 30, 22, 80);
        CHECK(ma.ok && za.ok);
        const double maFoot = sectionArea(ma, 0.02 * ma.height), maTop = sectionArea(ma, 0.9 * ma.height);
        const double zaFoot = sectionArea(za, 0.02 * za.height), zaTop = sectionArea(za, 0.75 * za.height);
        std::printf("  m %g: ma top/foot %.2f, hadid %.2f\n", m, maTop / std::max(maFoot, 1e-9), zaTop / std::max(zaFoot, 1e-9));
        CHECK(maFoot > 0 && maTop < 0.2 * maFoot);
        CHECK(zaFoot > 0 && zaTop > 0.35 * zaFoot);
    }
}

TEST(styles_59d2_hadid_early_one_solid)
{
    // The blades made one solid, every face flat (the lean a shear), so their crossings are clean creases.
    for (double m : {1.0, 1000.0}) {
        const ms::Form F = styleMass("zaha-hadid-early", m);
        // One solid where they cross (a blade touching none of the others stands on its own).
        CHECK(F.ok && shown(F, "mass") >= 1 && shown(F, "mass") <= 2);
        for (const auto& p : F.pieces) {
            if (!p.brep) continue;
            CHECK(p.brep->IsSolid());
            int curved = 0;
            for (int f = 0; f < p.brep->m_F.Count(); ++f)
                if (!p.brep->m_F[f].IsPlanar(nullptr, 1e-3 * m)) ++curved;
            CHECK(curved == 0);
        }
        bool said = false;
        for (const auto& n : F.notes) said = said || n.find("made one solid") != std::string::npos;
        CHECK(said);
    }
}

TEST(styles_59d2_gehry_cluster)
{
    // A few volumes each of a few big panels, made one solid: tens of faces, not hundreds of small panels.
    for (double m : {1.0, 1000.0}) {
        const ms::Form F = styleMass("frank-gehry", m);
        CHECK(F.ok);
        if (!F.ok) std::printf("    gehry: %s\n", F.why.c_str());
        int faces = 0, pieces = 0;
        for (const auto& p : F.pieces)
            if (p.brep && p.shown) {
                faces += p.brep->m_F.Count(), ++pieces;
                CHECK(p.brep->IsSolid());
            }
        for (const auto& n : F.notes) std::printf("  gehry: %s (%d faces)\n", n.c_str(), faces);
        CHECK(pieces >= 1 && pieces <= 2 && faces >= 12 && faces <= 80);
        CHECK(shown(F, "panel") == 0);
    }
}

TEST(styles_59d2_weighted_lines)
{
    // A curved style's tile draws three weights of line; a box style's tile draws its lines as before (one weight).
    dn::Document doc;
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),         ON_3dPoint(40000, 0, 0),         ON_3dPoint(40000, 26000, 0),     ON_3dPoint(0, 26000, 0),
                       ON_3dPoint(0, 0, 21000),     ON_3dPoint(40000, 0, 21000),     ON_3dPoint(40000, 26000, 21000), ON_3dPoint(0, 26000, 21000)};
    std::vector<std::shared_ptr<const ON_Geometry>> masses{std::shared_ptr<const ON_Geometry>(ON_BrepBox(c))};
    auto widths = [&](const std::string& style, const std::string& detail) {
        st::SheetResult sr;
        std::string why;
        std::set<double> w;
        if (!st::styleSheet(masses, {style}, &doc, sr, why, detail)) return w;
        dn::DiagramRequest rq;
        rq.steps = sr.steps;
        rq.metersPerUnit = 0.001;
        rq.style = &st::sheetDiagramStyle();
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        for (const auto& t : sh.tiles)
            for (const auto& it : t.items)
                if (it.kind == dn::DiagramItem::Kind::Polyline && it.layer == "line") w.insert(std::round(it.width * 1000) / 1000);
        return w;
    };
    const auto ito = widths("toyo-ito", "mass"), gehry = widths("frank-gehry", "mass");
    const auto box = widths("modernist", "mass"), big = widths("big-bjarke-ingels", "mass"), classical = widths("classical", "simple");
    std::printf("  widths: ito %zu, gehry %zu, modernist %zu, big %zu, classical %zu\n", ito.size(), gehry.size(), box.size(), big.size(), classical.size());
    CHECK(ito.size() >= 2 && gehry.size() >= 2);
    CHECK(box.size() == 1 && big.size() == 1 && classical.size() == 1);
}

TEST(styles_59d2_blob_fair)
{
    // Three blocks of different widths and heights: as a plain SubD the blob pinches where they meet (the fairness guard
    // says so); with softness 1 it is drawn toward a full dome until it has no dent above its foot.
    std::vector<dn::Block> B(3);
    B[0].box = ON_BoundingBox(ON_3dPoint(0, 2, 0), ON_3dPoint(16, 22, 14));
    B[1].box = ON_BoundingBox(ON_3dPoint(12, 6, 0), ON_3dPoint(28, 18, 21));
    B[2].box = ON_BoundingBox(ON_3dPoint(24, 0, 0), ON_3dPoint(40, 26, 11));
    fl::QualityOptions fair;
    fair.fairness = true;
    fl::BlobOptions plain;
    plain.fitSize = false;
    const auto p = fl::flowBlob(B, plain, 1e-3);
    CHECK(p.subd != nullptr);
    fl::BlobOptions soft = plain;
    soft.softness = 1;
    const auto s = fl::flowBlob(B, soft, 1e-3);
    CHECK(s.subd != nullptr);
    if (!p.subd || !s.subd) return;
    const fl::Quality qp = fl::checkQuality(*p.subd, fair, 1e-3), qs = fl::checkQuality(*s.subd, fair, 1e-3);
    std::printf("  plain: concave %.3f (%s)\n  soft: concave %.3f, drawn %.2f toward the dome (%s)\n", qp.concave, qp.ok() ? "fair" : "not fair", qs.concave,
                s.fairShare, qs.ok() ? "fair" : "not fair");
    CHECK(!qp.ok() && qp.concave > 0.01 && !qp.dents.empty());
    CHECK(qs.ok() && qs.concave <= 0.01 && s.fairShare >= 0);
}

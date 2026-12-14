// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77S (docs/commands/batch77_plan.md): why one building style came out otherwise in metres than in millimetres.
// Sections that stayed open (a trim's polygon off its edge on a trapezoid face, a step over a narrow notch, a short piece
// no seed was found for), a cut curve doubled back at its end, blades with warped sides, a plan drawn in to a scrap.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/Contour.h"
#include "core/SolidOrientation.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassForm.h"
#include "testing.h"

namespace {
namespace bld = dn::arch::building;
namespace mass = dn::arch::mass;

mass::Form formOf(const char* style, double m)
{
    dn::json::Value s;
    std::string why;
    CHECK(dn::arch::style::resolve(style, s, why));
    bld::Rules r;
    r.unit = m;
    dn::arch::style::toRules(s, r, [](const std::string&) { return false; });
    mass::Request q;
    for (const bld::Pt& p : {bld::Pt(22, 0), bld::Pt(56, 0), bld::Pt(56, 28), bld::Pt(22, 28)}) q.plan.outer.push_back(p * m);
    q.m = m, q.tol = 1e-3 * m, q.form = r.form;
    q.levels = {0};  // added up as a building's storeys are: the last digits differ from 15.3, which was enough to lose a blade
    for (double h : {4.5, 3.6, 3.6, 3.6}) q.levels.push_back(q.levels.back() + h * m);
    return mass::makeForm(q);
}

ON_Plane level(double z)
{
    ON_Plane p = ON_Plane::World_xy;
    p.origin.z = z;
    p.UpdateEquation();
    return p;
}
}  // namespace

TEST(fixes_77s_shards_sections_close)
{
    for (const char* style : {"daniel-libeskind", "morphosis"}) {
        std::vector<double> areas[2];
        int faces[2] = {0, 0};
        for (int mm = 0; mm < 2; ++mm) {
            const double m = mm ? 1000 : 1;
            const mass::Form f = formOf(style, m);
            CHECK(f.ok && !f.pieces.empty());
            for (const std::string& n : f.notes) CHECK(n.find("left out") == std::string::npos);
            for (const auto& p : f.pieces) faces[mm] += p.brep ? p.brep->m_F.Count() : 0;
            for (double z = 0.5; z < 15.6; z += 0.75) {  // 13.25 and 12.5 (nearly level tops) among them
                for (const auto& p : f.pieces) {
                    if (!p.brep || !p.cut) continue;
                    // Before: open by 0.03 to 14 m at many heights.
                    for (const auto& c : dn::cutWithPlane({p.brep.get()}, level(z * m), f.tol).curves) CHECK(c->IsClosed());
                }
                bld::Region r;
                areas[mm].push_back(f.planAt(z * m, r) ? r.area() / m / m : 0);
            }
        }
        std::printf("  %s: %d faces in m, %d in mm; the plan at 2 m %.2f and %.2f m2\n", style, faces[0], faces[1], areas[0][2], areas[1][2]);
        CHECK(faces[0] == faces[1] && faces[0] > 0);
        for (size_t k = 0; k < areas[0].size(); ++k) CHECK(std::fabs(areas[0][k] - areas[1][k]) < 1e-3 * areas[0][k] + 1e-9);
        CHECK(areas[0][2] > 700);
    }
}

// Every blade joins, whatever the storey heights and the plan. Before: 29 of 120 such buildings lost one or two blades
// (these among them): where two blades meet at a grazing angle the slivers between them are a centimetre or two wide, and
// points within ten times the tolerance became one. Blades are joined to a finer tolerance when the usual one fails.
TEST(fixes_77s_every_blade_joins)
{
    for (int i : {0, 1, 18, 23, 24, 29, 37, 48, 81, 91, 95, 99, 111, 117, 119}) {
        double volume[2] = {0, 0};
        for (int mm = 0; mm < (i < 24 ? 2 : 1); ++mm) {
            const double m = mm ? 1000 : 1, w = i % 2 ? 24 + (i * 7) % 23 : 34, d = i % 2 ? 16 + (i * 5) % 17 : 28;
            dn::json::Value s;
            std::string why;
            CHECK(dn::arch::style::resolve("daniel-libeskind", s, why));
            bld::Rules r;
            r.unit = m;
            dn::arch::style::toRules(s, r, [](const std::string&) { return false; });
            mass::Request q;
            for (const bld::Pt& p : {bld::Pt(22, 0), bld::Pt(22 + w, 0), bld::Pt(22 + w, d), bld::Pt(22, d)}) q.plan.outer.push_back(p * m);
            q.m = m, q.tol = 1e-3 * m, q.form = r.form;
            q.levels = {0, (i ? 4.0 + 0.11 * (i % 11) : 4.5045) * m};
            for (int k = 1; k < (i ? 3 + i % 6 : 4); ++k) q.levels.push_back(q.levels.back() + (i ? 3.0 + 0.0371 * (i % 37) : 3.6036) * m);
            const mass::Form f = mass::makeForm(q);
            CHECK(f.ok && !f.pieces.empty());
            for (const std::string& n : f.notes) CHECK(n.find("left out") == std::string::npos);
            for (const auto& p : f.pieces)
                if (p.brep && p.cut) {
                    CHECK(p.brep->IsValid() && p.brep->IsSolid());
                    volume[mm] += dn::signedSolidVolume(*p.brep) / (m * m * m);
                }
            CHECK(volume[mm] > 0.2 * w * d * q.levels.back() / m);
            if (mm) CHECK(std::fabs(volume[0] - volume[1]) < 1e-3 * volume[0]);
        }
    }
}

TEST(fixes_77s_cluster_one_solid_in_any_unit)
{
    // Before: one solid in millimetres, four loose ones in metres (the cut at the ground failed with the last digits).
    const mass::Form a = formOf("frank-gehry", 1), b = formOf("frank-gehry", 1000);
    CHECK(a.ok && b.ok && a.pieces.size() == 1 && b.pieces.size() == 1);
    if (a.pieces.empty() || !a.pieces[0].brep) return;
    for (double k : {1.0, 2.0, 3.7, 10.0, 304.8, 1000.0}) {
        ON_Brep s(*a.pieces[0].brep);
        s.Transform(ON_Xform::DiagonalTransformation(k, k, k));
        const ON_BoundingBox bb = s.BoundingBox();
        ON_3dPoint c[8];
        for (int i = 0; i < 8; ++i)
            c[i] = ON_3dPoint((i % 4 == 1 || i % 4 == 2 ? bb.m_max.x + k : bb.m_min.x - k), (i % 4 >= 2 ? bb.m_max.y + k : bb.m_min.y - k), i < 4 ? bb.m_min.z - k : 6 * k);
        const std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
        const auto d = dn::booleanSolids(s, *box, dn::BooleanOp::Difference, 1e-3 * k);
        CHECK(d.error.empty() && !d.breps.empty());
        for (const auto& x : d.breps) CHECK(x && x->IsSolid());
    }
}

TEST(fixes_77s_section_of_a_trapezoid_prism)
{
    // Flat trapezoid sides not evenly parametrized, cut by a slanting second solid: the section through both corners closes.
    for (double m : {1.0, 1000.0}) {
        const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0) * m,    ON_3dPoint(30, 0, 0) * m,  ON_3dPoint(28, 6, 0) * m,  ON_3dPoint(3, 6, 0) * m,
                                 ON_3dPoint(4, 2, 12) * m,   ON_3dPoint(24, 2, 12) * m, ON_3dPoint(22, 8, 12) * m, ON_3dPoint(7, 8, 12) * m};
        const ON_3dPoint e[8] = {ON_3dPoint(10, -5, -1) * m, ON_3dPoint(13, -5, -1) * m, ON_3dPoint(19, 20, -1) * m, ON_3dPoint(16, 20, -1) * m,
                                 ON_3dPoint(12, -5, 9) * m,  ON_3dPoint(15, -5, 9) * m,  ON_3dPoint(21, 20, 9) * m,  ON_3dPoint(18, 20, 9) * m};
        const std::unique_ptr<ON_Brep> a(ON_BrepBox(c)), b(ON_BrepBox(e));
        CHECK(a && b);
        const auto u = dn::booleanSolids(*a, *b, dn::BooleanOp::Union, 1e-3 * m);
        CHECK(u.error.empty() && u.breps.size() == 1 && u.breps[0]->IsSolid());
        if (u.breps.empty()) continue;
        for (double z : {0.5, 2.25, 4.0, 6.3, 8.0, 10.0}) {
            const auto s = dn::cutWithPlane({u.breps[0].get()}, level(z * m), 1e-3 * m);
            CHECK(!s.curves.empty());
            for (const auto& k : s.curves) CHECK(k->IsClosed());
        }
    }
}

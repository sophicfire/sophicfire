// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Masks by rule and the mask's operations (docs/commands/sculpt_ai.md, card SCULPT-AI-G, section 9): the card's
// acceptance rows (MaskByNormal's area on a ball against the exact value, Grow then Shrink, the four ways two rules
// combine), each rule against a form whose answer is known, and what is refused.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/Polygroups.h"
#include "core/Sculpt.h"
#include "core/SculptMaskRules.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::rememberedSculpt() = dn::SculptSettings{};
    }
    std::string line(const std::string& text)
    {
        said.clear();
        player.playTyped(text);
        return said;
    }
    const ON_Geometry* geometry(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
    // The object the last line made, selected.
    dn::ObjectId made(const std::string& text)
    {
        line(text);
        const dn::ObjectId id = doc.objects().back().id;
        doc.setSelection({id});
        return id;
    }
    // The share of the object's area its mask covers, and the report.
    dn::MaskReport report(dn::ObjectId id) const
    {
        const auto s = dn::maskSurfaceOf(*geometry(id));
        return s ? dn::maskReport(*s, s->net.mask) : dn::MaskReport{};
    }
    double share(dn::ObjectId id) const
    {
        const dn::MaskReport r = report(id);
        return r.area > 0 ? r.maskedArea / r.area : 0;
    }
    std::vector<float> mask(dn::ObjectId id) const
    {
        const auto s = dn::maskSurfaceOf(*geometry(id));
        return s ? s->net.mask : std::vector<float>{};
    }
};

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
bool near(double got, double want, double relative)
{
    const bool ok = std::abs(got - want) <= relative * std::abs(want);
    if (!ok) std::printf("  got %.6f, wanted %.6f within %.1f%%\n", got, want, 100 * relative);
    return ok;
}
// The share of a ball's area within the polar angle `degrees` of a pole.
double cap(double degrees) { return (1 - std::cos(degrees * ON_PI / 180.0)) / 2; }

// A square grid of n x n quads over [-half, half]^2 with the height z(x, y), facing up.
ON_Mesh grid(double half, int n, const std::function<double(double, double)>& z)
{
    ON_Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const double x = -half + 2 * half * i / n, y = -half + 2 * half * j / n;
            m.SetVertex(m.VertexCount(), P(x, y, z(x, y)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m.SetQuad(m.FaceCount(), a, a + 1, a + n + 2, a + n + 1);
        }
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

// Acceptance: on a ball, the part facing +Z within 30 degrees has the exact share of the area to within 2%.
TEST(sculpt_mask_by_normal_area_on_a_ball)
{
    for (const char* ball : {"MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10", "MeshSphere VerticalFaces=12 AroundFaces=16 0,0,0 10"}) {
        Session s;
        const auto id = s.made(ball);
        const std::string said = s.line("MaskByNormal Direction=0,0,1 Angle=30");
        std::printf("mask: %s: +Z within 30 degrees covers %.4f%% of the area (exact %.4f%%)\n", std::string(ball).substr(0, 41).c_str(), 100 * s.share(id), 100 * cap(30));
        CHECK(near(s.share(id), cap(30), 0.02));
        CHECK(has(said, "MaskByNormal Mode=Replace:") && has(said, "points masked") && has(said, "% of the area") && has(said, "the masked part"));
        const dn::MaskReport r = s.report(id);
        CHECK(r.box.IsValid() && r.box.m_min.z > 8 && r.box.m_max.z > 9.99 && std::abs(r.box.m_max.x - 5) < 2.6);
        // Another way of facing, by its word; a wider angle; the whole ball.
        s.line("MaskByNormal Direction=-X Angle=60");
        CHECK(near(s.share(id), cap(60), 0.02));
        CHECK(s.report(id).box.m_max.x < -4);
        s.line("MaskByNormal Direction=1,1,0 Angle=90");
        CHECK(near(s.share(id), 0.5, 0.02));
        s.line("MaskByNormal Direction=Z Angle=180");
        CHECK(near(s.share(id), 1.0, 1e-9));
        // One undo step each.
        CHECK(s.doc.undo());
        CHECK(near(s.share(id), 0.5, 0.02));
    }
    // A mesh of triangles, a SubD and a surface take the rule too.
    Session s;
    const auto tri = s.made("MeshSphere VerticalFaces=24 AroundFaces=48 0,0,0 10");
    s.line("TriangulateMesh");
    s.line("MaskByNormal Direction=0,0,1 Angle=30");
    CHECK(near(s.share(tri), cap(30), 0.02));
    const auto sub = s.made("SubDSphere 30,0,0 10");
    s.line("MaskByNormal Direction=0,0,1 Angle=60");
    std::printf("mask: a SubD ball: +Z within 60 degrees covers %.2f%% of its control net's area (a ball: %.2f%%)\n", 100 * s.share(sub), 100 * cap(60));
    CHECK(s.report(sub).masked > 0 && s.share(sub) > 0.1 && s.share(sub) < 0.45);
    const auto srf = s.made("Sphere 60,0,0 10");
    s.line("MaskByNormal Direction=0,0,1 Angle=60");
    CHECK(s.report(srf).masked > 0 && s.share(srf) > 0.05 && s.share(srf) < 0.6);
    CHECK(dn::hasSculptMask(*s.geometry(srf)) && dn::hasSculptMask(*s.geometry(sub)));
}

// Acceptance: grown and then shrunk by the same distance the mask is what it was, to within the ring of points at its
// border; and each moves the border by that distance.
TEST(sculpt_mask_grow_then_shrink)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=60 AroundFaces=120 0,0,0 10");
    s.line("MaskBySphere Centre=0,0,10 Radius=5");
    const double polar = 2 * std::asin(0.25) * 180 / ON_PI;  // the chord 5 on a radius of 10
    CHECK(near(s.share(id), cap(polar), 0.02));
    const auto before = s.mask(id);
    const std::string grown = s.line("MaskGrow Distance=2");
    std::printf("mask: a cap of %.3f degrees grown by 2: %.4f%% (exact %.4f%%)\n", polar, 100 * s.share(id), 100 * cap(polar + 2.0 / 10 * 180 / ON_PI));
    CHECK(near(s.share(id), cap(polar + 2.0 / 10 * 180 / ON_PI), 0.02));
    CHECK(has(grown, "points changed (before: "));
    s.line("MaskShrink Distance=2");
    CHECK(near(s.share(id), cap(polar), 0.02));
    const auto after = s.mask(id);
    // Only points next to the border may differ, and none changes sides.
    const auto surface = dn::maskSurfaceOf(*s.geometry(id));
    int differ = 0, sides = 0, awayFromBorder = 0;
    double most = 0;
    for (size_t i = 0; i < before.size(); ++i) {
        const double d = std::abs(double(after[i]) - before[i]);
        most = std::max(most, d);
        if (d <= 0.02) continue;
        ++differ;
        sides += (after[i] >= 0.5f) != (before[i] >= 0.5f);
        bool border = before[i] > 0.f && before[i] < 1.f;
        for (int k = surface->net.ringStart[i]; k < surface->net.ringEnd[i] && !border; ++k) {
            const float m = before[size_t(surface->net.ring[size_t(k)])];
            border = (m >= 0.5f) != (before[i] >= 0.5f) || (m > 0.f && m < 1.f);
        }
        awayFromBorder += !border;
    }
    std::printf("mask: grown and shrunk by 2: %d of %zu points differ by more than 0.02 (most %.3f), %d of them away from the border, %d changed sides\n", differ,
                before.size(), most, awayFromBorder, sides);
    CHECK(awayFromBorder == 0);
    CHECK(sides == 0);
    // Shrunk further than its size: nothing left; grown over everything: all of it.
    s.line("MaskShrink Distance=8");
    CHECK(s.report(id).masked == 0);
    CHECK(has(s.line("MaskGrow Distance=1"), "nothing is masked: nothing to grow"));
    s.line("MaskBySphere Centre=0,0,10 Radius=5");
    s.line("MaskGrow Distance=40");
    CHECK(near(s.share(id), 1.0, 1e-6));
}

// Acceptance: the four ways a rule meets the mask there is.
TEST(sculpt_mask_modes)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10");
    const char* upper = "MaskByRange Axis=Z From=0";
    s.line(upper);
    CHECK(near(s.share(id), 0.5, 0.01));
    s.line("MaskByRange Axis=X From=0 Mode=Replace");
    CHECK(near(s.share(id), 0.5, 0.01));
    CHECK(s.report(id).box.m_min.x > -1 && s.report(id).box.m_min.z < -9.9);
    s.line(upper);
    const std::string added = s.line("MaskByRange Axis=X From=0 Mode=Add");
    CHECK(near(s.share(id), 0.75, 0.01));
    CHECK(has(added, "MaskByRange Mode=Add:") && has(added, "(before: 50"));
    s.line(upper);
    s.line("MaskByRange Axis=X From=0 Mode=Subtract");
    CHECK(near(s.share(id), 0.25, 0.02));
    CHECK(s.report(id).box.m_max.x < 1 && s.report(id).box.m_min.z > -1);
    s.line(upper);
    s.line("MaskByRange Axis=X From=0 Mode=Intersect");
    CHECK(near(s.share(id), 0.25, 0.02));
    CHECK(s.report(id).box.m_min.x > -1 && s.report(id).box.m_min.z > -1);
    // Two parts that meet along one line: added they are the whole, with no half-held seam; their common part is nothing.
    s.line(upper);
    s.line("MaskByRange Axis=Z To=0 Mode=Add");
    CHECK(near(s.share(id), 1.0, 1e-6) && s.report(id).partly == 0);
    s.line(upper);
    s.line("MaskByRange Axis=Z To=0 Mode=Intersect");
    CHECK(s.report(id).masked == 0 && s.share(id) < 1e-6);
    s.line(upper);
    s.line("MaskByRange Axis=Z To=0 Mode=Subtract");
    CHECK(near(s.share(id), 0.5, 0.03));
    s.line(upper);
    s.line("MaskByRange Axis=Z From=0 Mode=Subtract");  // the same part taken away: nothing left
    CHECK(s.report(id).masked == 0 && s.share(id) < 1e-6);
    s.line(upper);
    // Invert and Clear, as before, on a mask made by rule.
    s.line("MaskInvert");
    CHECK(near(s.share(id), 0.5, 0.02));
    s.line("MaskClear");
    CHECK(!dn::hasSculptMask(*s.geometry(id)));
}

TEST(sculpt_mask_by_range_box_sphere)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=60 AroundFaces=120 0,0,0 10");
    s.line("MaskByRange Axis=Z From=5");
    CHECK(near(s.share(id), 0.25, 0.01));
    s.line("MaskByRange Axis=Z To=-5");
    CHECK(near(s.share(id), 0.25, 0.01));
    CHECK(s.report(id).box.m_max.z < -4.7);
    s.line("MaskByRange Axis=Y From=-5 To=5");
    CHECK(near(s.share(id), 0.5, 0.01));
    // The distance from a point (the chord from the pole), from a plane (signed), from a curve (the Z axis).
    s.line("MaskByRange Point=0,0,10 To=5");
    CHECK(near(s.share(id), cap(2 * std::asin(0.25) * 180 / ON_PI), 0.02));
    s.line("MaskByRange Plane=0,0,5,0,0,1 From=0");
    CHECK(near(s.share(id), 0.25, 0.01));
    s.line("MaskByRange Plane=0,0,5,0,0,-1 From=0");
    CHECK(near(s.share(id), 0.75, 0.01));
    ON_LineCurve axis(P(0, 0, -20), P(0, 0, 20));
    const auto cid = s.doc.add(axis);
    s.line("MaskByRange Curve=" + std::to_string(cid) + " To=5");
    CHECK(near(s.share(id), 2 * cap(30), 0.02));
    s.line("MaskByRange Curve=" + std::to_string(cid) + " From=5");
    CHECK(near(s.share(id), 1 - 2 * cap(30), 0.02));
    // A box (the octant x, y, z > 0) and a ball.
    s.line("MaskByBox Min=0,0,0 Max=20,20,20");
    CHECK(near(s.share(id), 0.125, 0.02));
    s.line("MaskByBox Min=20,20,20 Max=0,0,-20");  // corners in any order
    CHECK(near(s.share(id), 0.25, 0.02));
    s.line("MaskBySphere Centre=10,0,0 Radius=10");  // the chord 10 on a radius of 10: 60 degrees
    CHECK(near(s.share(id), cap(60), 0.01));
    // Nothing fits: the mask is empty and the answer says so.
    const std::string none = s.line("MaskBySphere Centre=100,0,0 Radius=1");
    CHECK(has(none, "nothing is masked") && !dn::hasSculptMask(*s.geometry(id)));
    // Two objects at once (Id=).
    const auto other = s.made("MeshSphere VerticalFaces=20 AroundFaces=40 30,0,0 10");
    const std::string both = s.line("MaskByRange Axis=Z From=5 Id=" + std::to_string(id) + "," + std::to_string(other));
    CHECK(has(both, "object " + std::to_string(id) + ":") && has(both, "object " + std::to_string(other) + ":"));
    CHECK(near(s.share(id), 0.25, 0.01) && near(s.share(other), 0.25, 0.03));
    CHECK(s.doc.undo());
    CHECK(!dn::hasSculptMask(*s.geometry(id)) && !dn::hasSculptMask(*s.geometry(other)));
}

TEST(sculpt_mask_by_curvature)
{
    // A ball of radius 10 bulges out with that radius everywhere.
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10");
    s.line("MaskByCurvature Kind=Convex Radius=12");
    CHECK(near(s.share(id), 1.0, 0.01));
    s.line("MaskByCurvature Kind=Convex Radius=8");
    CHECK(s.share(id) < 0.01);
    s.line("MaskByCurvature Kind=Flat Radius=8");
    CHECK(near(s.share(id), 1.0, 0.01));
    s.line("MaskByCurvature Kind=Flat Radius=12");
    CHECK(s.share(id) < 0.01);
    s.line("MaskByCurvature Kind=Concave Radius=1000");
    CHECK(s.share(id) < 0.01);

    // A bump on a flat sheet: z = exp(-r^2 / 8) (height 1, sigma 2): at the top it bulges out with radius 4 both ways;
    // round r = 3.46 it is hollow along the slope with radius about 9; far out it is flat.
    Session t;
    const auto bump = t.doc.add(grid(12, 96, [](double x, double y) { return std::exp(-(x * x + y * y) / 8.0); }));
    t.doc.setSelection({bump});
    const auto surface = dn::maskSurfaceOf(*t.geometry(bump));
    auto at = [&](double x, double y) {
        size_t best = 0;
        for (size_t i = 0; i < surface->net.S.size(); ++i)
            if (surface->net.S[i].DistanceTo(P(x, y, surface->net.S[i].z)) < surface->net.S[best].DistanceTo(P(x, y, surface->net.S[best].z))) best = i;
        return best;
    };
    const size_t top = at(0, 0), slope = at(3.46, 0), slopeB = at(0, -3.46), far = at(9, 9), mid = at(1.9, 0);
    t.line("MaskByCurvature Kind=Convex Radius=5");
    auto m = t.mask(bump);
    CHECK(m[top] == 1.f && m[slope] == 0.f && m[far] == 0.f);
    CHECK(t.report(bump).box.IsValid() && t.report(bump).box.Diagonal().x < 4.5 && t.report(bump).box.Diagonal().x > 1);
    t.line("MaskByCurvature Kind=Convex Radius=3");  // tighter than the top bends: nothing
    CHECK(t.report(bump).masked == 0);
    t.line("MaskByCurvature Kind=Concave Radius=10");
    m = t.mask(bump);
    CHECK(m[slope] == 1.f && m[slopeB] == 1.f && m[top] == 0.f && m[far] == 0.f);
    t.line("MaskByCurvature Kind=Flat Radius=20");
    m = t.mask(bump);
    CHECK(m[far] == 1.f && m[top] == 0.f && m[slope] == 0.f && m[mid] == 0.f);
    CHECK(has(t.line("MaskByCurvature Kind=Round Radius=3"), "Kind is Convex, Concave or Flat"));
    CHECK(has(t.line("MaskByCurvature Kind=Flat Radius=0"), "Radius is a length over 0"));
}

TEST(sculpt_mask_by_group)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10");
    CHECK(has(s.line("MaskByGroup Group=1"), "has no face groups"));
    {
        ON_Mesh m(*ON_Mesh::Cast(s.geometry(id)));
        std::vector<int> groups(size_t(m.FaceCount()));
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& mf = m.m_F[f];
            const ON_3dPoint c = (ON_3dPoint(m.m_V[mf.vi[0]]) + ON_3dPoint(m.m_V[mf.vi[1]]) + ON_3dPoint(m.m_V[mf.vi[2]])) / 3.0;
            groups[size_t(f)] = c.z > 0 ? 1 : c.x > 0 ? 2 : 3;
        }
        dn::setMeshPolygroups(m, groups);
        CHECK(s.doc.replace(id, m));
    }
    s.line("MaskByGroup Group=1");
    CHECK(near(s.share(id), 0.5, 0.01));
    CHECK(s.report(id).box.m_min.z > -1);
    s.line("MaskByGroup Group=2,3");
    CHECK(near(s.share(id), 0.5, 0.01));
    CHECK(s.report(id).box.m_max.z < 1);
    s.line("MaskByGroup Group=1");
    s.line("MaskByGroup Group=2 Mode=Add");
    CHECK(near(s.share(id), 0.75, 0.01));
    const size_t steps = s.doc.undoCount();
    const std::string none = s.line("MaskByGroup Group=9");
    CHECK(has(none, "it has no such group; its groups are 1, 2, 3") && has(none, "Nothing was changed"));
    CHECK(near(s.share(id), 0.75, 0.01) && s.doc.undoCount() == steps);
    // The groups stay on the mesh.
    CHECK(dn::meshPolygroups(*ON_Mesh::Cast(s.geometry(id))).size() == size_t(ON_Mesh::Cast(s.geometry(id))->FaceCount()));
}

TEST(sculpt_mask_feather_and_sharpen)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=60 AroundFaces=120 0,0,0 10");
    s.line("MaskByRange Axis=Z From=0");
    const dn::MaskReport sharp = s.report(id);
    const std::string feathered = s.line("MaskFeather Width=4");
    const dn::MaskReport soft = s.report(id);
    CHECK(near(soft.maskedArea, sharp.maskedArea, 0.01));
    CHECK(soft.partly > 3 * sharp.partly + 100);
    CHECK(has(feathered, "points partly (the border)"));
    // The ramp: half at the border, a quarter 1 beyond it, three quarters 1 inside, 0 and 1 from 2 away.
    const auto surface = dn::maskSurfaceOf(*s.geometry(id));
    double worst = 0;
    for (size_t i = 0; i < surface->net.S.size(); ++i) {
        const double arc = 10 * std::asin(std::clamp(surface->net.S[i].z / 10, -1.0, 1.0));  // along the surface from the equator
        const double want = std::clamp(0.5 + arc / 4, 0.0, 1.0);
        worst = std::max(worst, std::abs(double(surface->net.mask[i]) - want));
    }
    std::printf("mask: feathered over 4: the values differ from the ramp by at most %.3f\n", worst);
    CHECK(worst < 0.04);
    s.line("MaskSharpen");
    const dn::MaskReport again = s.report(id);
    CHECK(near(again.maskedArea, sharp.maskedArea, 0.01));
    CHECK(again.partly < soft.partly / 3);
    CHECK(again.masked == sharp.masked);
    // A width the points cannot show is said.
    CHECK(has(s.line("MaskFeather Width=0.3"), "under two of the object's edges"));
}

TEST(sculpt_mask_extract)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=60 AroundFaces=120 0,0,0 10");
    CHECK(has(s.line("MaskExtract Thickness=0.5"), "nothing is masked"));
    s.line("MaskByNormal Direction=0,0,1 Angle=40");
    const size_t count = s.doc.objects().size();
    const auto shown = s.mask(id);
    const std::string said = s.line("MaskExtract Thickness=0.5");
    CHECK(s.doc.objects().size() == count + 1);
    const auto shell = s.doc.objects().back().id;
    const ON_Mesh* m = ON_Mesh::Cast(s.geometry(shell));
    CHECK(m && m->IsClosed() && m->IsValid());
    // Its volume: the masked faces' area times the thickness, a little more for the outer layer being larger.
    const double area = cap(40) * 4 * ON_PI * 100;
    const double volume = m ? dn::meshVolume(*m) : 0;
    std::printf("mask: the part within 40 degrees made 0.5 thick: volume %.3f (the cap's area x 0.5 x 1.05 = %.3f)\n", volume, area * 0.5 * 1.05);
    CHECK(volume > 0 && near(volume, area * 0.5 * 1.05, 0.08));
    CHECK(has(said, "made from the masked part of object " + std::to_string(id)) && has(said, "closed, volume") && has(said, "thickness 0.5"));
    CHECK(m && m->BoundingBox().m_max.z > 10.49 && m->BoundingBox().m_max.z < 10.51);
    CHECK(s.mask(id) == shown);  // the object itself is as it was
    // Inwards.
    s.doc.setSelection({id});
    s.line("MaskExtract Thickness=-0.5");
    const ON_Mesh* in = ON_Mesh::Cast(s.geometry(s.doc.objects().back().id));
    CHECK(in && in->IsClosed() && dn::meshVolume(*in) > 0 && in->BoundingBox().m_max.z < 10.01 && in->BoundingBox().m_max.z > 9.99);
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().size() == count + 1);
    // Not a mesh.
    const auto sub = s.made("SubDSphere 30,0,0 10");
    s.line("MaskByNormal Direction=0,0,1 Angle=60");
    CHECK(has(s.line("MaskExtract Thickness=0.5"), "from a mesh"));
    CHECK(has(s.line("MaskExtract Thickness=0"), "not 0"));
    (void)sub;
}

TEST(sculpt_mask_rules_refusals)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=20 AroundFaces=40 0,0,0 10");
    s.line("MaskByRange Axis=Z From=0");
    const auto shown = s.mask(id);
    const size_t steps = s.doc.undoCount();
    auto refused = [&](const std::string& said, const char* part) {
        const bool ok = has(said, part) && s.mask(id) == shown && s.doc.undoCount() == steps && !s.run.active();
        if (!ok) std::printf("mask: expected a refusal with \"%s\", got: %s\n", part, said.c_str());
        return ok;
    };
    CHECK(refused(s.line("MaskByNormal Direction=0,0,0 Angle=30"), "Direction is dx,dy,dz (not zero)"));
    CHECK(refused(s.line("MaskByNormal Direction=0,0,1 Angle=200"), "Angle is in degrees"));
    CHECK(refused(s.line("MaskByNormal Direction=0,0,1 Mode=Xor"), "Mode is Replace, Add, Subtract or Intersect"));
    CHECK(refused(s.line("MaskByRange Axis=Z From=5 To=1"), "From is more than To"));
    CHECK(refused(s.line("MaskByRange Axis=W From=5"), "Axis is X, Y or Z"));
    CHECK(refused(s.line("MaskByRange Curve=" + std::to_string(id) + " To=1"), "is not one"));
    CHECK(refused(s.line("MaskByRange Plane=0,0,0,0,0,0 From=0"), "Plane is ox,oy,oz,nx,ny,nz"));
    CHECK(refused(s.line("MaskByBox Min=0,0 Max=1,1,1"), "Min is x,y,z"));
    CHECK(refused(s.line("MaskBySphere Centre=0,0,0 Radius=-1"), "Radius is a length over 0"));
    CHECK(refused(s.line("MaskGrow Distance=-1"), "Distance is a length over 0"));
    CHECK(refused(s.line("MaskByNormal Direction=0,0,1 Id=99"), "no object with id 99"));
    // Something missing: it waits and says what; Escape leaves everything as it was.
    CHECK(refused(s.line("MaskByRange Axis=Z"), "give From= or To="));
    CHECK(refused(s.line("MaskByRange From=1"), "give one of Axis=X|Y|Z, Point=x,y,z, Curve=<id>, Plane="));
    s.line("MaskGrow");
    CHECK(s.run.active() && s.run.prompt().options.size() == 2);
    s.run.typed("Distance=1");
    s.run.input({dn::Input::Kind::Enter});
    CHECK(!s.run.active() && s.mask(id) != shown);
    CHECK(s.doc.undo());
    CHECK(s.mask(id) == shown);
    // Nothing selected and no Id.
    s.doc.setSelection({});
    CHECK(has(s.line("MaskByNormal Direction=0,0,1"), "select meshes, SubDs or surfaces first, or give Id="));
    ON_LineCurve lineCurve(P(0, 0, 0), P(5, 0, 0));
    const auto cid = s.doc.add(lineCurve);
    CHECK(has(s.line("MaskByNormal Direction=0,0,1 Id=" + std::to_string(cid)), "is not a mesh, SubD, surface or polysurface"));
}

// How long the rules take on a heavy mesh (printed; a loose limit only).
TEST(sculpt_mask_rules_timing)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=500 AroundFaces=1000 0,0,0 10");
    using Clock = std::chrono::steady_clock;
    auto timed = [&](const char* line) {
        const auto t = Clock::now();
        s.line(line);
        return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
    };
    const double normal = timed("MaskByNormal Direction=0,0,1 Angle=60");
    const double curvature = timed("MaskByCurvature Kind=Convex Radius=12 Mode=Intersect");
    const double grow = timed("MaskGrow Distance=2");
    const double feather = timed("MaskFeather Width=1");
    const double extract = timed("MaskExtract Thickness=0.2");
    std::printf("mask rules on %d faces: by normal %.0f ms, by curvature %.0f ms, grow %.0f ms, feather %.0f ms, extract %.0f ms\n",
                ON_Mesh::Cast(s.geometry(id))->FaceCount(), normal, curvature, grow, feather, extract);
    CHECK(normal < 20000 && curvature < 60000 && grow < 60000);
}

// MaskInvert, MaskClear and MaskByCavity take Id= (the objects, with nothing selected) and say what is masked.
TEST(sculpt_mask_old_commands_take_ids)
{
    Session s;
    const auto a = s.made("MeshSphere VerticalFaces=20 AroundFaces=40 0,0,0 10");
    const auto b = s.made("MeshSphere VerticalFaces=20 AroundFaces=40 30,0,0 10");
    s.doc.setSelection({});
    s.line("MaskByRange Axis=Z From=5 Id=" + std::to_string(a));
    const std::string inverted = s.line("MaskInvert Id=" + std::to_string(a));
    CHECK(!s.run.active());
    CHECK(near(s.share(a), 0.75, 0.02) && !dn::hasSculptMask(*s.geometry(b)));
    CHECK(has(inverted, "Mask inverted on 1 object.") && has(inverted, "object " + std::to_string(a) + ":") && has(inverted, "% of the area"));
    const std::string both = s.line("MaskInvert Id=" + std::to_string(a) + "," + std::to_string(b));
    CHECK(has(both, "Mask inverted on 2 objects.") && near(s.share(a), 0.25, 0.02) && near(s.share(b), 1.0, 1e-6));
    CHECK(s.doc.undo());
    CHECK(near(s.share(a), 0.75, 0.02) && !dn::hasSculptMask(*s.geometry(b)));
    const std::string cavity = s.line("MaskByCavity Amount=2 Id=" + std::to_string(b));
    CHECK(!s.run.active() && has(cavity, "Mask made by cavity on 1 object."));
    CHECK(has(s.line("MaskClear Id=" + std::to_string(a)), "Mask cleared on 1 object.") && !dn::hasSculptMask(*s.geometry(a)));
    CHECK(has(s.line("MaskInvert Id=99"), "no object with id 99") && !s.run.active());
    // As before: on the selection, at once.
    s.doc.setSelection({a});
    CHECK(has(s.line("MaskInvert"), "Mask inverted on 1 object.") && near(s.share(a), 1.0, 1e-6));
    // A brush stroke leaves the masked part alone and moves the rest.
    s.line("MaskByRange Axis=X From=0 Id=" + std::to_string(a));
    const ON_Mesh before(*ON_Mesh::Cast(s.geometry(a)));
    s.line("SculptStroke Id=" + std::to_string(a) + " Brush=Inflate Radius=6 Depth=1 Points=0,0,10");
    const ON_Mesh* after = ON_Mesh::Cast(s.geometry(a));
    double heldMoved = 0, freeMoved = 0;
    for (int i = 0; i < before.VertexCount(); ++i) {
        const double d = ON_3dPoint(before.m_V[i]).DistanceTo(ON_3dPoint(after->m_V[i]));
        if (before.m_V[i].x > 1.0) heldMoved = std::max(heldMoved, d);
        if (before.m_V[i].x < -1.0) freeMoved = std::max(freeMoved, d);
    }
    std::printf("mask: an Inflate stroke at the pole with x > 0 masked: the held half moved at most %.4f, the free half %.4f\n", heldMoved, freeMoved);
    CHECK(heldMoved < 1e-6 && freeMoved > 0.3);
}

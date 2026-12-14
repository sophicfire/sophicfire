// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MergeAllCoplanarFaces (docs/commands/merge_coplanar_faces.md).
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/MergeFaces.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> cylinder(const ON_3dPoint& c, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(c, ON_3dVector(0, 0, 1)), r)), ON_3dVector(0, 0, h), true, kTol, why);
}
std::unique_ptr<ON_Brep> unite(std::vector<std::unique_ptr<ON_Brep>> in)
{
    std::vector<const ON_Brep*> ptrs;
    for (auto& b : in) ptrs.push_back(b.get());
    dn::setUnionTidies(false);  // batch 32A: the union's own pieces, for MergeAllCoplanarFaces to merge
    auto r = dn::booleanSets(ptrs, {}, dn::BooleanOp::Union, kTol);
    dn::setUnionTidies(true);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}
bool valid(const ON_Brep& b)
{
    ON_wString s;
    ON_TextLog log(s);
    if (b.IsValid(&log)) return true;
    std::fprintf(stderr, "%ls\n", static_cast<const wchar_t*>(s));
    return false;
}
// Faces lying in the plane z = h (all their vertices there).
int facesAt(const ON_Brep& b, double h)
{
    int n = 0;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BoundingBox bb = b.m_F[i].BoundingBox();
        n += std::abs(bb.m_min.z - h) < 1e-6 && std::abs(bb.m_max.z - h) < 1e-6;
    }
    return n;
}
// Merged: valid, still a closed solid, same volume.
bool sameSolid(const ON_Brep& before, const ON_Brep& after)
{
    const double a = dn::meshVolume(before), b = dn::meshVolume(after);
    const bool ok = valid(after) && after.IsSolid() && std::abs(a - b) < 1e-3 * std::abs(a);
    if (!ok) std::fprintf(stderr, "  volume %.4f -> %.4f, solid %d\n", a, b, after.IsSolid());
    return ok;
}
}  // namespace

TEST(merge_1_stacked_boxes_become_one_box)
{
    std::vector<std::unique_ptr<ON_Brep>> in;
    in.push_back(box(0, 0, 0, 10, 10, 10));
    in.push_back(box(0, 0, 10, 10, 10, 20));
    auto u = unite(std::move(in));
    CHECK(u && u->m_F.Count() == 10);
    if (!u) return;
    auto r = dn::mergeCoplanarFaces(*u, kTol);
    CHECK(r.brep && r.merged == 4);
    CHECK(r.brep && r.brep->m_F.Count() == 6 && r.brep->m_E.Count() == 12 && r.brep->m_V.Count() == 8 && sameSolid(*u, *r.brep));
}

TEST(merge_2_side_by_side_and_offset)
{
    std::vector<std::unique_ptr<ON_Brep>> in;
    in.push_back(box(0, 0, 0, 10, 10, 10));
    in.push_back(box(10, 0, 0, 20, 10, 10));
    auto u = unite(std::move(in));
    auto r = u ? dn::mergeCoplanarFaces(*u, kTol) : dn::MergeFacesResult{};
    CHECK(r.brep && r.brep->m_F.Count() == 6 && r.brep->m_E.Count() == 12 && sameSolid(*u, *r.brep));
    // Offset on top: whatever lies in one plane next to each other merges; still the same solid.
    std::vector<std::unique_ptr<ON_Brep>> in2;
    in2.push_back(box(0, 0, 0, 10, 10, 10));
    in2.push_back(box(5, 5, 10, 15, 15, 20));
    in2.push_back(box(10, 0, 0, 20, 10, 10));
    auto u2 = unite(std::move(in2));
    CHECK(u2 != nullptr);
    if (u2) {
        auto r2 = dn::mergeCoplanarFaces(*u2, kTol);
        // At z = 10: the two lower boxes' tops as one face (up), and the upper box's overhang (down).
        CHECK(r2.brep && r2.merged > 0 && sameSolid(*u2, *r2.brep) && facesAt(*r2.brep, 0) == 1 && facesAt(*r2.brep, 10) == 2);
    }
}

TEST(merge_3_frame_gets_a_hole)
{
    std::vector<std::unique_ptr<ON_Brep>> in;
    in.push_back(box(0, 0, 0, 30, 10, 10));
    in.push_back(box(0, 20, 0, 30, 30, 10));
    in.push_back(box(0, 10, 0, 10, 20, 10));
    in.push_back(box(20, 10, 0, 30, 20, 10));
    auto u = unite(std::move(in));
    CHECK(u != nullptr);
    if (!u) return;
    auto r = dn::mergeCoplanarFaces(*u, kTol);
    CHECK(r.brep && sameSolid(*u, *r.brep) && facesAt(*r.brep, 0) == 1 && facesAt(*r.brep, 10) == 1);
    for (int i = 0; r.brep && i < r.brep->m_F.Count(); ++i) {
        const ON_BoundingBox bb = r.brep->m_F[i].BoundingBox();
        if (std::abs(bb.m_max.z - 10) < 1e-6 && std::abs(bb.m_min.z - 10) < 1e-6) CHECK(r.brep->m_F[i].LoopCount() == 2);
    }
}

TEST(merge_4_nothing_to_merge)
{
    auto bx = box(0, 0, 0, 10, 10, 10);
    auto cyl = cylinder(P(5, 5, -5), 3, 20);
    auto d = dn::booleanSolids(*bx, *cyl, dn::BooleanOp::Difference, kTol);
    CHECK(d.breps.size() == 1);
    if (d.breps.size() == 1) {
        auto r = dn::mergeCoplanarFaces(*d.breps[0], kTol);
        CHECK(!r.brep && r.merged == 0);
    }
}

TEST(merge_5_cylinder_and_box_on_one_floor)
{
    std::vector<std::unique_ptr<ON_Brep>> in;
    in.push_back(cylinder(P(0, 0, 0), 5.29, 11.83));
    in.push_back(box(0.16, 0, 0, 16.26, 15.6, 11.46));
    auto u = unite(std::move(in));
    CHECK(u != nullptr);
    if (!u) return;
    const int before = facesAt(*u, 0);
    auto r = dn::mergeCoplanarFaces(*u, kTol);
    CHECK(before > 1 && r.brep && facesAt(*r.brep, 0) == 1 && sameSolid(*u, *r.brep));
}

TEST(merge_6_7_command_undo_save)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    std::vector<std::unique_ptr<ON_Brep>> in;
    in.push_back(box(0, 0, 0, 10, 10, 10));
    in.push_back(box(0, 0, 10, 10, 10, 20));
    auto u = unite(std::move(in));
    const auto id = doc.add(*u);
    doc.setSelection({id});
    run.typed("MergeAllCoplanarFaces");
    const auto* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(!run.active() && b && b->m_F.Count() == 6 && said.find("4 faces merged") != std::string::npos);
    CHECK(doc.isSelected(id));
    // Saved and read back.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_merge.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* c = back.objects().empty() ? nullptr : ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(c && valid(*c) && c->IsSolid() && c->m_F.Count() == 6);
    std::filesystem::remove(path);
    // Again: nothing more to merge. One undo back to ten faces.
    run.typed("MergeAllCoplanarFaces");
    CHECK(said.find("No coplanar faces to merge") != std::string::npos);
    run.typed("Undo");
    b = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(b && b->m_F.Count() == 10);
}

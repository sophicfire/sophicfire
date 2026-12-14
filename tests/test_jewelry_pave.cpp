// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Jewelry tools, step two (docs/commands/jewelry.md, section 5 rows 9 and 10): Pave, Prongs, Bezel.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/History.h"
#include "core/Jewelry.h"
#include "core/JewelryPave.h"
#include "core/Measure.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::vector<dn::GemInfo> gemInfos(const dn::Document& doc)
{
    std::vector<dn::GemInfo> out;
    for (const auto& o : doc.objects())
        if (o.geometry)
            if (const auto g = dn::gemOf(*o.geometry)) out.push_back(*g);
    return out;
}

std::vector<const ON_Brep*> nonGems(const dn::Document& doc)
{
    std::vector<const ON_Brep*> out;
    for (const auto& o : doc.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && !dn::gemOf(*b)) out.push_back(b);
    return out;
}

dn::ObjectId addSquare(dn::Document& doc, double size)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, size), true);
    ps->SetExtents(1, ON_Interval(0, size), true);
    ON_Surface* s = ps;
    ON_Brep b;
    b.Create(s);
    return doc.add(b);
}

ON_BoundingBox vertexBox(const ON_Brep& b)
{
    ON_BoundingBox box;
    for (int i = 0; i < b.m_V.Count(); ++i) box.Set(b.m_V[i].point, box.IsValid());
    return box;
}

}  // namespace

// Row 9: Pave a 10 x 10 face with 1 to 1.5 mm gems -> filled, nothing overlapping, neighbours at least Gap apart.
TEST(jewelry_9_pave_square)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const dn::ObjectId face = addSquare(doc, 10);
    run.typed("Pave");
    run.typed("MinSize=1");
    run.typed("MaxSize=1.5");
    run.typed("Gap=0.2");
    run.typed("Margin=0.1");
    run.typed("Step=0.05");
    run.typed("Depth=0");
    run.input(dn::Input::pickedFace(face, 0, P(5, 5)));
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto gems = gemInfos(doc);
    CHECK(gems.size() >= 30);
    std::printf("  pave: %zu gems\n", gems.size());
    const double gap = 0.2;
    int bad = 0;
    for (size_t i = 0; i < gems.size(); ++i) {
        const auto& g = gems[i];
        const double r = g.spec.width / 2;
        // Sizes asked for, in steps of 0.05 mm; inside the square with the margin; standing up out of the face.
        if (g.spec.width < 1 - 1e-9 || g.spec.width > 1.5 + 1e-9) ++bad;
        if (std::abs(g.spec.width / 0.05 - std::round(g.spec.width / 0.05)) > 1e-6) ++bad;
        const ON_3dPoint c = g.frame.origin;
        if (c.x - r < 0.1 - 1e-6 || c.y - r < 0.1 - 1e-6 || c.x + r > 9.9 + 1e-6 || c.y + r > 9.9 + 1e-6) ++bad;
        if (std::abs(g.frame.zaxis.z - 1) > 1e-9 || std::abs(c.z) > 1e-9) ++bad;
        for (size_t j = i + 1; j < gems.size(); ++j)
            if (c.DistanceTo(gems[j].frame.origin) < r + gems[j].spec.width / 2 + gap - 1e-6) ++bad;
    }
    CHECK(bad == 0);
    // Packed: nowhere on the face is there room for another gem of MinSize (to within the search grid).
    double most = 0;
    for (double x = 0.6; x <= 9.4; x += 0.05)
        for (double y = 0.6; y <= 9.4; y += 0.05) {
            double room = std::min({x - 0.1, y - 0.1, 9.9 - x, 9.9 - y});
            for (const auto& g : gems) room = std::min(room, P(x, y).DistanceTo(g.frame.origin) - g.spec.width / 2 - gap);
            most = std::max(most, room);
        }
    CHECK(most < 0.5 + 0.05);
    CHECK(said.find("gems paved") != std::string::npos);
    // The same with a boundary curve: a circle of radius 4 in the middle.
    doc.clearSelection();
    const ON_ArcCurve circle(ON_Circle(ON_Plane(P(5, 5), ON_3dVector(0, 0, 1)), 4));
    const dn::ObjectId cid = doc.add(circle);
    const size_t before = gemInfos(doc).size();
    run.typed("Pave");
    run.input(dn::Input::pickedFace(face, 0, P(5, 5)));
    run.input(dn::Input::pickedCurve(cid, P(9, 5)));
    CHECK(!run.active());
    const auto all = gemInfos(doc);
    CHECK(all.size() > before + 10);
    for (size_t i = before; i < all.size(); ++i)
        CHECK(all[i].frame.origin.DistanceTo(P(5, 5)) + all[i].spec.width / 2 <= 4 + 1e-6);
    // A curved face: gems stand on its normal and keep apart in 3D.
    ON_Brep* cyl = ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 8), 10), false, false);
    const dn::ObjectId cylId = doc.add(*cyl);
    delete cyl;
    const auto* cb = ON_Brep::Cast(doc.find(cylId)->geometry.get());
    dn::PaveSettings ps;
    const auto onCyl = dn::paveFace(cb->m_F[0], nullptr, ps, 1);
    CHECK(onCyl.size() > 140);
    std::printf("  pave on a cylinder: %zu gems\n", onCyl.size());
    int badCyl = 0;
    for (size_t i = 0; i < onCyl.size(); ++i) {
        ON_3dVector radial(onCyl[i].at.x, onCyl[i].at.y, 0);
        radial.Unitize();
        if (std::abs(std::abs(onCyl[i].normal * radial) - 1) > 1e-6) ++badCyl;
        for (size_t j = i + 1; j < onCyl.size(); ++j)
            if (onCyl[i].at.DistanceTo(onCyl[j].at) < (onCyl[i].size + onCyl[j].size) / 2 + ps.gap - 1e-6) ++badCyl;
    }
    CHECK(badCyl == 0);
}

// Row 10: Prongs Count=4 -> four prongs, evenly round the gem, their tips over the girdle.
TEST(jewelry_10_prongs)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::GemSpec spec = dn::standardGem(dn::GemCut::Round, 5);
    ON_Plane f = ON_xy_plane;
    const dn::ObjectId gem = doc.add(*dn::gemBrep(spec, f), -1, &f);
    doc.setSelection({gem});
    run.typed("Prongs");
    run.typed("Count=4");
    run.typed("Height=Auto");
    run.typed("Diameter=0.7");
    run.typed("Below=0");
    run.typed("Shape=Round");
    run.typed("Shared=No");
    run.typed("Angle=0");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto prongs = nonGems(doc);
    CHECK(prongs.size() == 4);
    std::vector<double> angles;
    const double girdleTop = dn::gemGirdleTop(spec), r = 2.5;
    for (const ON_Brep* p : prongs) {
        CHECK(p->IsValid() && p->IsSolid());
        ON_BoundingBox box;
        p->GetTightBoundingBox(box);
        const ON_3dPoint c = box.Center();
        angles.push_back(std::atan2(c.y, c.x));
        // The tip above the girdle; the prong reaching in over the girdle's edge; down to the culet.
        CHECK(box.m_max.z > girdleTop + 0.1);
        CHECK(std::hypot(c.x, c.y) - 0.35 < r);
        CHECK(std::hypot(c.x, c.y) + 0.35 > r);
        CHECK(std::abs(box.m_min.z - dn::gemCuletBottom(spec)) < 1e-6);
        // Round: 0.7 across, measured from its axis on its faces.
        double widest = 0;
        for (int fi = 0; fi < p->m_F.Count(); ++fi) {
            const ON_Surface* sf = p->m_F[fi].SurfaceOf();
            for (int i = 0; i <= 40; ++i)
                for (int j = 0; j <= 40; ++j) {
                    const ON_3dPoint q = sf->PointAt(sf->Domain(0).ParameterAt(i / 40.0), sf->Domain(1).ParameterAt(j / 40.0));
                    widest = std::max(widest, std::hypot(q.x - c.x, q.y - c.y));
                }
        }
        CHECK(std::abs(widest - 0.35) < 1e-6);
    }
    std::sort(angles.begin(), angles.end());
    for (size_t i = 0; i < angles.size(); ++i) {
        const double next = i + 1 < angles.size() ? angles[i + 1] : angles[0] + 2 * ON_PI;
        CHECK(std::abs(next - angles[i] - ON_PI / 2) < 1e-6);
    }
    // Six, claws, on a princess (V at its corners): closed, at the corners.
    ON_Plane f2 = ON_xy_plane;
    f2.origin = P(20, 0);
    const dn::GemSpec pr = dn::standardGem(dn::GemCut::Princess, 4);
    const dn::ObjectId princess = doc.add(*dn::gemBrep(pr, f2), -1, &f2);
    doc.setSelection({princess});
    run.typed("Prongs");
    run.typed("Shape=V");
    run.input(dn::Input::enter());
    const auto vs = nonGems(doc);
    CHECK(vs.size() == 8);
    for (size_t i = 4; i < vs.size(); ++i) {
        CHECK(vs[i]->IsSolid());
        const ON_3dPoint c = vertexBox(*vs[i]).Center();
        CHECK(std::abs(std::abs(c.x - 20) - std::abs(c.y)) < 0.3);  // on a diagonal: at a corner
    }
    doc.setSelection({gem});
    run.typed("Prongs");
    run.typed("Shape=Claw");
    run.typed("Count=6");
    run.input(dn::Input::enter());
    CHECK(nonGems(doc).size() == 14);
    for (size_t i = 8; i < 14; ++i) CHECK(nonGems(doc)[i]->IsSolid());
    run.typed("Prongs");
    run.typed("Count=4");
    run.typed("Shape=Round");
    run.input(dn::Input::escape());
}

// Prongs shared in pavé: fewer prongs than four a gem, each between gems, none inside a stone.
TEST(jewelry_prongs_shared)
{
    dn::Document doc;
    const dn::ObjectId face = [&] {
        ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
        ps->SetExtents(0, ON_Interval(0, 8), true);
        ps->SetExtents(1, ON_Interval(0, 8), true);
        ON_Surface* s = ps;
        ON_Brep b;
        b.Create(s);
        return doc.add(b);
    }();
    const auto* fb = ON_Brep::Cast(doc.find(face)->geometry.get());
    dn::PaveSettings ps;
    ps.minSize = ps.maxSize = 1.2;
    const auto paved = dn::paveFace(fb->m_F[0], nullptr, ps, 1);
    std::vector<dn::GemInfo> gems;
    for (const auto& g : paved) gems.push_back({dn::standardGem(dn::GemCut::Round, g.size), dn::gemFrameAt(g.at, g.normal, ON_3dVector(1, 0, 0), 0), 1});
    dn::ProngSettings s;
    s.diameter = 0.4;
    s.shared = true;
    const auto prongs = dn::prongLayout(gems, s);
    CHECK(!prongs.empty());
    CHECK(prongs.size() < 4 * gems.size());
    int sharedCount = 0, inside = 0;
    for (const auto& p : prongs) {
        if (p.gems.size() >= 3) ++sharedCount;
        const ON_3dPoint at(p.base.x, p.base.y, 0);
        for (const auto& g : gems)
            if (at.DistanceTo(g.frame.origin) < g.spec.width / 2 - 0.25 * s.diameter + 1e-6) ++inside;
    }
    CHECK(sharedCount > int(gems.size()) / 2);
    CHECK(inside == 0);
    // Every gem held by at least three prongs.
    for (size_t i = 0; i < gems.size(); ++i) {
        int holding = 0;
        for (const auto& p : prongs)
            if (std::find(p.gems.begin(), p.gems.end(), int(i)) != p.gems.end()) ++holding;
        CHECK(holding >= 3);
    }
    for (const auto& p : prongs) CHECK(dn::prongSolid(p, s, 1) != nullptr);
}

// Bezel: a closed wall round the girdle, its lip over the stone's edge; it follows the gem (History).
TEST(jewelry_bezel)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::historySettings().always = true;
    const dn::GemSpec spec = dn::standardGem(dn::GemCut::Round, 5);
    ON_Plane f = ON_xy_plane;
    const dn::ObjectId gem = doc.add(*dn::gemBrep(spec, f), -1, &f);
    doc.setSelection({gem});
    run.typed("Bezel");
    run.typed("Height=Auto");
    run.typed("Thickness=0.5");
    run.typed("Lip=0.2");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    auto walls = nonGems(doc);
    CHECK(walls.size() == 1);
    if (walls.empty()) return;
    const ON_Brep* b = walls[0];
    CHECK(b->IsValid() && b->IsSolid());
    const dn::BezelSettings s;
    const double zt = dn::bezelTop(spec, s), zb = dn::bezelBottom(spec, s);
    const ON_BoundingBox box = vertexBox(*b);
    CHECK(std::abs(box.m_max.z - zt) < 1e-9 && std::abs(box.m_min.z - zb) < 1e-9);
    CHECK(std::abs(box.m_max.x - 3.0) < 0.01);  // girdle 2.5 + wall 0.5
    CHECK(zt > dn::gemGirdleTop(spec) && zb < -dn::gemGirdleTop(spec));
    // The lip: at the top, the wall's inside reaches in over the girdle by Lip.
    double innerTop = 1e9;
    for (int i = 0; i < b->m_V.Count(); ++i)
        if (std::abs(b->m_V[i].point.z - zt) < 1e-9) innerTop = std::min(innerTop, std::hypot(b->m_V[i].point.x, b->m_V[i].point.y));
    CHECK(innerTop < 2.5 - 0.15);
    CHECK(dn::brepVolume(*b).value > 0);
    // Every cut can have one.
    for (dn::GemCut c : dn::allGemCuts()) CHECK(dn::bezelSolid({dn::standardGem(c, 4), ON_xy_plane, 1}, s) != nullptr);
    // The gem made bigger (Properties): the bezel follows.
    doc.beginUndo("Properties");
    CHECK(dn::changeGem(doc, gem, dn::standardGem(dn::GemCut::Round, 6)));
    doc.endUndo();
    walls = nonGems(doc);
    CHECK(walls.size() == 1 && std::abs(vertexBox(*walls[0]).m_max.x - 3.5) < 0.01);
    // So do prongs made with history.
    doc.setSelection({gem});
    run.typed("Prongs");
    run.typed("Count=4");
    run.input(dn::Input::enter());
    CHECK(nonGems(doc).size() == 5);
    doc.beginUndo("Properties");
    CHECK(dn::changeGem(doc, gem, dn::standardGem(dn::GemCut::Round, 4)));
    doc.endUndo();
    int near = 0;
    for (const ON_Brep* p : nonGems(doc)) {
        const ON_3dPoint c = p->BoundingBox().Center();
        if (std::abs(std::hypot(c.x, c.y) - (2 + 0.25 * 0.7)) < 0.01) ++near;
    }
    CHECK(near == 4);
    dn::historySettings().always = false;
}

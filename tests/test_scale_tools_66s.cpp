// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): the scale-free tools. The scales table; batch 18's
// commands are the Jewelry scale of the new tools (the same gems, prongs, seats); each tool at each of the four scales
// (sizes, gaps and thicknesses from data/scales.json in the model's unit, the method the same); the nodes; the
// commands' answers.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/Jewelry.h"
#include "core/JewelryPave.h"
#include "core/Measure.h"
#include "core/ScaleTools.h"
#include "core/ScaleToolsDoc.h"
#include "core/Scales.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace st = dn::scaletools;
namespace sc = dn::scales;

namespace {

const char* const kScales[] = {"Jewelry", "Product", "Sculpture", "Architecture"};

ON::LengthUnitSystem unitsFor(const sc::Scale& s) { return s.unit == "m" ? ON::LengthUnitSystem::Meters : ON::LengthUnitSystem::Millimeters; }

std::unique_ptr<ON_Brep> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint k[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(k));
}

dn::ObjectId addSquare(dn::Document& doc, double w, double h)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, w), true);
    ps->SetExtents(1, ON_Interval(0, h), true);
    ON_Brep b;
    b.Create(ps);
    return doc.add(b);
}

std::vector<dn::ObjectId> idsAfter(const dn::Document& doc, size_t before)
{
    std::vector<dn::ObjectId> ids;
    for (size_t i = before; i < doc.objects().size(); ++i) ids.push_back(doc.objects()[i].id);
    return ids;
}

double minGap(const std::vector<st::Placement>& p)
{
    double g = ON_DBL_MAX;
    for (size_t i = 0; i < p.size(); ++i)
        for (size_t j = i + 1; j < p.size(); ++j) g = std::min(g, p[i].at.DistanceTo(p[j].at) - 0.5 * (p[i].size + p[j].size));
    return g;
}

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox b;
    g.GetTightBoundingBox(b);
    return b;
}

}  // namespace

// ---------------------------------------------------------------- the scales

TEST(scale66s_scales_table)
{
    const auto& all = sc::all();
    CHECK(all.size() == 4);
    for (size_t i = 0; i < 4 && i < all.size(); ++i) CHECK(all[i].id == kScales[i]);
    const sc::Scale* j = sc::find("jew");
    const sc::Scale* a = sc::find("建筑");
    CHECK(j && j->id == "Jewelry" && a && a->id == "Architecture");
    CHECK(!sc::find("Furniture"));
    // Batch 18's defaults are the Jewelry scale's (Pave 1-1.5 mm, gap 0.2, prongs 0.7, bezel 0.5 / 0.2, cutter 0.05).
    CHECK(j->unit == "mm" && j->size == 1.5 && j->sizeMin == 1.0 && j->gap == 0.2 && j->holder == 0.7 && j->wall == 0.5 && j->lip == 0.2);
    CHECK(j->clearance == 0.05 && j->above == 1.0 && j->through == 3.0 && j->holeRatio == 0.5 && j->piece == "gem");
    CHECK(a->unit == "m" && a->toMm == 1000 && a->keepHeights && a->keep.size() == 3);
    // Each scale's numbers read sensibly in its unit: the gap less than the piece, the clearance less than the gap,
    // the scales growing from jewel to building (in mm).
    double last = 0;
    for (const auto& s : all) {
        CHECK(s.sizeMin > 0 && s.sizeMin < s.size && s.gap > 0 && s.gap < s.size && s.clearance < s.gap && s.minThickness > 0);
        CHECK(s.holder > 0 && s.wall > 0 && s.density > 0 && !s.material.empty() && !s.balanceRule.empty() && !s.keepNames.empty());
        CHECK(s.size * s.toMm > last);
        last = s.size * s.toMm;
    }
    // Into the model's unit: an Architecture gap of 0.06 m is 60 mm in a millimetre model; Jewelry 0.2 mm is 0.0002 m.
    CHECK(std::abs(a->gap * sc::toModel(*a, ON::LengthUnitSystem::Millimeters) - 60) < 1e-9);
    CHECK(std::abs(j->gap * sc::toModel(*j, ON::LengthUnitSystem::Meters) - 0.0002) < 1e-12);
    // Auto: from the size (and the model's unit).
    CHECK(sc::guessFromSize(20).id == "Jewelry" && sc::guessFromSize(300).id == "Product" && sc::guessFromSize(4000).id == "Sculpture");
    CHECK(sc::guessFromSize(4000, true).id == "Architecture" && sc::guessFromSize(40000).id == "Architecture");
    CHECK(sc::gramsToWeightUnit(*a, 2.4e6) == 2.4);
}

// ---------------------------------------------------------------- batch 18 is the Jewelry scale

TEST(scale66s_jewelry_is_batch18)
{
    const sc::Scale& j = sc::jewelry();
    // Pack on a face with the Jewelry defaults gives Pave's gems, where Pave puts them.
    dn::Document doc;
    const auto sq = addSquare(doc, 10, 8);
    const auto* face = ON_Brep::Cast(doc.find(sq)->geometry.get());
    dn::PaveSettings ps;  // Pave's own defaults
    const auto pave = dn::paveFace(face->m_F[0], nullptr, ps, 1);
    st::PackSettings s;
    s.minSize = j.sizeMin, s.maxSize = j.size, s.gap = j.gap, s.margin = j.margin, s.step = j.step;
    st::PackMethod used = st::PackMethod::Front;
    const auto packed = st::pack(*face, 0, nullptr, s, ON_3dVector::XAxis, nullptr, &used);
    CHECK(used == st::PackMethod::Hex);
    CHECK(pave.size() == packed.size() && pave.size() > 20);
    bool same = pave.size() == packed.size();
    for (size_t i = 0; same && i < pave.size(); ++i) same = pave[i].at.DistanceTo(packed[i].at) < 1e-9 && std::abs(pave[i].size - packed[i].size) < 1e-9;
    CHECK(same);
    // PlaceAlong on a circle: GemsOnCurve's layout.
    ON_Circle circle(ON_xy_plane, 9);
    ON_ArcCurve arc(circle);
    st::AlongSettings as;
    as.size = 2, as.gap = j.gap;
    const auto along = st::placeAlong({&arc}, nullptr, as, ON_3dVector::ZAxis, {});
    const dn::CurveLayout lay = dn::layoutOnCurve(2 * ON_PI * 9, true, 2, 2, 0.2, 0, 1);
    CHECK(along.size() == lay.at.size() && along.size() == 25);
    // Hold on a gem: the very prongs Prongs makes; the bezel Bezel makes; CutFor the seat GemCutter makes.
    const dn::GemSpec spec = dn::standardGem(dn::GemCut::Princess, 4);
    dn::GemInfo gi;
    gi.spec = spec, gi.frame = ON_xy_plane, gi.scale = 1;
    st::HoldSettings hs;
    hs.style = st::HoldStyle::Prongs, hs.diameter = j.holder, hs.below = -1;
    const auto prongs = st::hold({st::shapeOfGem(gi)}, hs);
    dn::ProngSettings pset;
    const auto layout = dn::prongLayout({gi}, pset);
    CHECK(prongs.size() == 4 && layout.size() == 4);
    for (size_t i = 0; i < prongs.size() && i < layout.size(); ++i) {
        auto ref = dn::prongSolid(layout[i], pset, 1);
        CHECK(ref && boxOf(*ref).m_min.DistanceTo(boxOf(*prongs[i]).m_min) < 1e-9 && boxOf(*ref).m_max.DistanceTo(boxOf(*prongs[i]).m_max) < 1e-9);
    }
    hs.style = st::HoldStyle::Bezel, hs.wall = j.wall, hs.lip = j.lip;
    const auto bezel = st::hold({st::shapeOfGem(gi)}, hs);
    auto refBezel = dn::bezelSolid(gi, dn::BezelSettings{});
    CHECK(bezel.size() == 1 && refBezel && std::abs(dn::brepVolume(*bezel[0]).value - dn::brepVolume(*refBezel).value) < 1e-9);
    st::CutSettings cs;
    cs.clearance = j.clearance, cs.above = j.above, cs.through = j.through, cs.holeRatio = j.holeRatio;
    const auto cut = st::cutterFor(st::shapeOfGem(gi), cs);
    auto refCut = dn::gemCutter(gi, dn::CutterSpec{});
    CHECK(cut.size() == 1 && refCut && std::abs(dn::brepVolume(*cut[0]).value - dn::brepVolume(*refCut).value) < 1e-9);
}

// ---------------------------------------------------------------- PlaceAlong at each scale

TEST(scale66s_place_along_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        // A curve 40 pieces long in the scale's own unit, the model in that unit.
        dn::Document doc;
        doc.setUnits(unitsFor(s));
        const double L = 40 * (s.size + s.gap);
        const dn::ObjectId line = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(L, 0, 0)));
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        doc.setSelection({line});
        const size_t before = doc.objects().size();
        run.start("PlaceAlong", std::string("Scale=") + id);
        run.input(dn::Input::enter());  // no surface: square to the construction plane
        CHECK(!run.active());
        const auto ids = idsAfter(doc, before);
        if (ids.size() != 40) std::printf("  PlaceAlong %s: %zu pieces: %s\n", id, ids.size(), said.c_str());
        CHECK(ids.size() == 40);
        // Each piece the scale's size across, the default piece of the scale.
        for (dn::ObjectId pid : ids) {
            const ON_BoundingBox b = boxOf(*doc.find(pid)->geometry);
            CHECK(std::abs((b.m_max.y - b.m_min.y) - s.size) < 1e-6 * s.size);
            CHECK(bool(dn::gemOf(*doc.find(pid)->geometry)) == (s.piece == "gem"));
        }
        CHECK(said.find(std::string("Scale=") + id) != std::string::npos);
    }
    // Crossings of a network, a gradient, avoiding.
    ON_LineCurve a(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 20, 0)), b(ON_3dPoint(0, 20, 0), ON_3dPoint(20, 0, 0)), c(ON_3dPoint(0, 10, 0), ON_3dPoint(20, 10, 0));
    st::AlongSettings as;
    as.size = 1, as.gap = 0.5, as.at = st::AlongAt::Crossings;
    const auto x = st::placeAlong({&a, &b, &c}, nullptr, as, ON_3dVector::ZAxis, {});
    CHECK(x.size() == 1 && x[0].at.DistanceTo(ON_3dPoint(10, 10, 0)) < 1e-6);  // all three cross there
    as.at = st::AlongAt::Both;
    const auto both = st::placeAlong({&a, &b, &c}, nullptr, as, ON_3dVector::ZAxis, {});
    CHECK(both.size() > 10 && minGap(both) >= as.gap - 1e-9);
    as.at = st::AlongAt::Along, as.sizeTo = 3;
    const auto grad = st::placeAlong({&c}, nullptr, as, ON_3dVector::ZAxis, {});
    CHECK(grad.size() >= 3 && grad.front().size == 1 && std::abs(grad.back().size - 3) < 1e-9);
    for (size_t i = 1; i < grad.size(); ++i) CHECK(grad[i].size > grad[i - 1].size);
    as.sizeTo = 0;
    auto window = boxBrep(8, 8, -1, 12, 12, 1);
    int left = 0;
    const auto clear = st::placeAlong({&c}, nullptr, as, ON_3dVector::ZAxis, {window.get()}, &left);
    CHECK(left >= 2);
    for (const auto& p : clear) CHECK(p.at.x < 8 - 0.5 - 0.5 + 1e-9 || p.at.x > 12 + 0.5 + 0.5 - 1e-9);
}

// ---------------------------------------------------------------- Pack at each scale

TEST(scale66s_pack_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        dn::Document doc;
        doc.setUnits(unitsFor(s));
        // A surface twelve pieces across (and eight high), with its margins.
        const double w = 12 * (s.size + s.gap) + 2 * s.margin, h = 8 * (s.size + s.gap) + 2 * s.margin;
        const dn::ObjectId sq = addSquare(doc, w, h);
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        doc.setSelection({sq});
        const size_t before = doc.objects().size();
        run.start("Pack", std::string("Scale=") + id);
        CHECK(!run.active());
        const auto ids = idsAfter(doc, before);
        if (ids.size() <= 40) std::printf("  Pack %s: %zu pieces: %s\n", id, ids.size(), said.c_str());
        CHECK(ids.size() > 40);
        std::vector<st::Placement> got;
        for (dn::ObjectId pid : ids) {
            const ON_BoundingBox b = boxOf(*doc.find(pid)->geometry);
            st::Placement p;
            p.at = ON_3dPoint(b.Center().x, b.Center().y, 0), p.size = std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
            got.push_back(p);
            CHECK(p.size <= s.size * (1 + 1e-6) && p.size >= s.sizeMin * (1 - 1e-6));
            CHECK(b.m_min.x >= s.margin - 1e-6 && b.m_max.x <= w - s.margin + 1e-6);
        }
        CHECK(minGap(got) >= s.gap * (1 - 1e-4));
        CHECK(said.find("hexagonal") != std::string::npos);
    }
    // A field: smaller where it is 1 (a ramp along x); mirrored: the same on both sides.
    dn::Document doc;
    const dn::ObjectId sq = addSquare(doc, 30, 10);
    const auto* face = ON_Brep::Cast(doc.find(sq)->geometry.get());
    dn::FieldDef fd;
    dn::FieldLayer ramp = dn::defaultFieldLayer(dn::FieldKind::Linear, face->BoundingBox());
    ramp.start = ON_3dPoint(0, 5, 0), ramp.end = ON_3dPoint(30, 5, 0);
    fd.layers.push_back(ramp);
    st::PackSettings s;
    s.minSize = 0.8, s.maxSize = 2, s.gap = 0.2, s.margin = 0.1, s.step = 0, s.field = &fd;
    st::PackMethod used = st::PackMethod::Hex;
    const auto byField = st::pack(*face, -1, nullptr, s, ON_3dVector::XAxis, nullptr, &used);
    CHECK(used == st::PackMethod::Front && byField.size() > 30);
    double left = 0, right = 0;
    int nl = 0, nr = 0;
    for (const auto& p : byField) (p.at.x < 10 ? (left += p.size, ++nl) : p.at.x > 20 ? (right += p.size, ++nr) : 0);
    CHECK(nl > 0 && nr > 0 && left / nl > 1.3 * (right / nr));
    CHECK(minGap(byField) >= s.gap - 1e-6);
    st::PackSettings m;
    m.minSize = 1, m.maxSize = 1.5, m.gap = 0.2, m.margin = 0.1, m.step = 0.05, m.symmetry = 1, m.mirror = ON_Plane(ON_3dPoint(15, 5, 0), ON_3dVector::XAxis);
    const auto mirrored = st::pack(*face, -1, nullptr, m, ON_3dVector::XAxis);
    CHECK(mirrored.size() > 30 && minGap(mirrored) >= m.gap - 1e-6);
    int matched = 0;
    for (const auto& p : mirrored) {
        const ON_3dPoint q(30 - p.at.x, p.at.y, p.at.z);
        for (const auto& o : mirrored)
            if (o.at.DistanceTo(q) < 0.3 && std::abs(o.size - p.size) < 1e-9) {
                ++matched;
                break;
            }
    }
    CHECK(matched >= int(0.95 * double(mirrored.size())));
    // A mesh (a SubD or mesh is packed from a front too).
    ON_Mesh mesh;
    for (int j = 0; j <= 10; ++j)
        for (int i = 0; i <= 10; ++i) mesh.m_V.Append(ON_3fPoint(float(i), float(j), 0));
    for (int j = 0; j < 10; ++j)
        for (int i = 0; i < 10; ++i) {
            ON_MeshFace f;
            f.vi[0] = j * 11 + i, f.vi[1] = j * 11 + i + 1, f.vi[2] = (j + 1) * 11 + i + 1, f.vi[3] = (j + 1) * 11 + i;
            mesh.m_F.Append(f);
        }
    st::PackSettings ms;
    ms.minSize = 0.8, ms.maxSize = 1, ms.gap = 0.1, ms.margin = 0.05, ms.step = 0;
    const auto onMesh = st::pack(mesh, -1, nullptr, ms, ON_3dVector::XAxis, nullptr, &used);
    CHECK(used == st::PackMethod::Front && onMesh.size() >= 60 && minGap(onMesh) >= ms.gap - 1e-6);
    for (const auto& p : onMesh) CHECK(p.at.x >= 0.5 * p.size + 0.05 - 1e-6 && p.at.x <= 10 - 0.5 * p.size - 0.05 + 1e-6);
}

// ---------------------------------------------------------------- Hold at each scale

TEST(scale66s_hold_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        dn::Document doc;
        doc.setUnits(unitsFor(s));
        // A flat piece five pieces across (a glass panel at Architecture, a lens at Product, a plaque at Sculpture).
        const double w = 5 * s.size, t = 0.4 * s.size;
        auto panel = boxBrep(0, 0, 0, w, w, t);
        const dn::ObjectId pid = doc.add(*panel);
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        for (const char* style : {"Prongs", "Bezel", "Basket", "Seat"}) {
            doc.setSelection({pid});
            const size_t before = doc.objects().size();
            run.start("Hold", std::string("Scale=") + id + " Style=" + style);
            CHECK(!run.active());
            const auto ids = idsAfter(doc, before);
            const size_t want = std::string(style) == "Prongs" ? 4 : std::string(style) == "Basket" ? 5 : std::string(style) == "Seat" ? 2 : 1;
            if (ids.size() != want) std::printf("  %s %s: %zu holders\n", id, style, ids.size());
            CHECK(ids.size() == want);
            for (dn::ObjectId h : ids) {
                const auto* b = ON_Brep::Cast(doc.find(h)->geometry.get());
                CHECK(b && b->IsValid() && b->IsSolid());
            }
            if (std::string(style) == "Prongs")
                for (dn::ObjectId h : ids) {
                    // At a corner, the scale's diameter, over the top.
                    ON_BoundingBox b;  // from points on its surface (a turned surface's box is its control net's)
                    for (const auto& q : st::pointsOf(*doc.find(h)->geometry, 1e-4 * s.holder)) b.Set(q, b.IsValid());
                    if (std::abs((b.m_max.x - b.m_min.x) - s.holder) > 1e-3 * s.holder) std::printf("  %s prong %g across\n", id, b.m_max.x - b.m_min.x);
                    CHECK(std::abs((b.m_max.x - b.m_min.x) - s.holder) < 1e-3 * s.holder);
                    CHECK(b.m_max.z > t);
                    const ON_3dPoint c = b.Center();
                    CHECK(std::min(c.x, w - c.x) < s.holder && std::min(c.y, w - c.y) < s.holder);
                }
        }
        if (said.find("Thinner") != std::string::npos) std::printf("  %s: %s\n", id, said.c_str());
        CHECK(said.find("Thinner") == std::string::npos);
    }
    // Thinner than the standard is said.
    dn::Document doc;
    auto gem = dn::gemBrep(dn::standardGem(dn::GemCut::Round, 3), ON_xy_plane, 1);
    ON_Plane f = ON_xy_plane;
    const dn::ObjectId g = doc.add(*gem, -1, &f);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    doc.setSelection({g});
    run.start("Hold", "Scale=Jewelry Style=Prongs Diameter=0.4");
    if (said.find("(0.6 mm)") == std::string::npos) std::printf("  %s\n", said.c_str());
    CHECK(said.find("Thinner than the scale's standard (0.6 mm)") != std::string::npos);  // prongs: 0.6 mm
}

// ---------------------------------------------------------------- CutFor at each scale

TEST(scale66s_cut_for_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        dn::Document doc;
        doc.setUnits(unitsFor(s));
        // An upright piece (a door leaf at Architecture): thin along y.
        const double w = 3 * s.size, h = 6 * s.size, d = 0.3 * s.size;
        auto piece = boxBrep(0, 0, 0, w, d, h);
        const dn::ObjectId pid = doc.add(*piece);
        const auto shape = st::objectShape(doc, pid, ON_xy_plane);
        CHECK(shape && std::abs(std::abs(shape->frame.zaxis * ON_3dVector::YAxis) - 1) < 1e-9);  // facing along its thin side
        st::CutSettings cs;
        cs.clearance = s.clearance, cs.above = s.above, cs.through = s.through, cs.holeRatio = s.holeRatio;
        const auto cutters = st::cutterFor(*shape, cs);
        const size_t want = s.holeRatio >= 0.999 || s.through <= 0 ? 1 : 2;
        CHECK(cutters.size() == want);
        // The cutter is the piece's outline grown by the clearance all round.
        const ON_BoundingBox b = boxOf(*cutters[0]);
        CHECK(std::abs((b.m_max.x - b.m_min.x) - (w + 2 * s.clearance)) < 1e-6 * w);
        CHECK(std::abs((b.m_max.z - b.m_min.z) - (h + 2 * s.clearance)) < 1e-6 * h);
        for (const auto& c : cutters) CHECK(c->IsValid() && c->IsSolid());
        // Cut into a wall around it at Architecture: one opening through.
        if (std::string(id) == "Architecture") {
            auto wall = boxBrep(-2 * w, -0.1, -1, 3 * w, d + 0.1, 2 * h);
            const dn::ObjectId wid = doc.add(*wall);
            const double v0 = dn::brepVolume(*wall).value;
            dn::CommandRunner run(doc);
            std::string said;
            run.onMessage([&](const std::string& m) { said += m + "\n"; });
            doc.setSelection({pid});
            run.start("CutFor", "Scale=Architecture Cut=Pick");
            doc.setSelection({wid});
            run.input(dn::Input::enter());
            CHECK(!run.active());
            const auto* cutWall = ON_Brep::Cast(doc.find(wid)->geometry.get());
            CHECK(cutWall && cutWall->IsSolid());
            const double hole = (w + 2 * s.clearance) * (h + 2 * s.clearance) * (0.2 + d);
            if (cutWall) CHECK(std::abs(v0 - dn::brepVolume(*cutWall).value - hole) < 1e-6 * v0);
            CHECK(said.find("taken from 1 solid") != std::string::npos);
        }
    }
}

// ---------------------------------------------------------------- ScaleKeep at each scale

TEST(scale66s_scale_keep_each_scale)
{
    // Jewelry: a ring US 7 to US 9, its setting (named) keeping its size, sitting on the shank's top again.
    {
        dn::Document doc;
        const auto rs7 = dn::ringSize("US", "7"), rs9 = dn::ringSize("US", "9");
        ON_Plane ringPlane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);  // normal along the finger (y), up z... (x, z)
        const ON_Circle inner(ringPlane, rs7->diameter / 2);
        const dn::ObjectId circle = doc.add(ON_ArcCurve(inner));
        std::string why;
        dn::ShankSpec spec;
        auto shank = dn::ringShank(inner, spec, 1, nullptr, nullptr, why);
        CHECK(shank != nullptr);
        const dn::ObjectId sh = doc.add(*shank);
        const double top = rs7->diameter / 2 + spec.thickness;
        auto head = boxBrep(-3, -3, top - 0.5, 3, 3, top + 4);
        const dn::ObjectId hd = doc.add(*head);
        doc.setObjectName(hd, "Jewel / head");
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        doc.setSelection({circle, sh, hd});
        run.start("ScaleKeep", "Scale=Jewelry RingSize=9");
        run.input(dn::Input::enter());
        CHECK(!run.active());
        const ON_BoundingBox hb = boxOf(*doc.find(hd)->geometry);
        CHECK(std::abs((hb.m_max.x - hb.m_min.x) - 6) < 1e-9 && std::abs((hb.m_max.z - hb.m_min.z) - 4.5) < 1e-9);  // the setting kept
        const ON_BoundingBox sb = boxOf(*doc.find(sh)->geometry);
        const double f = rs9->diameter / rs7->diameter;
        CHECK(std::abs(sb.m_max.z - f * top) < 0.02);                    // the shank grown to US 9 (its section with it)
        CHECK(std::abs((sb.m_max.y - sb.m_min.y) - spec.width) < 0.02);  // its width along the finger stays
        CHECK(std::abs(hb.m_min.z - f * (top - 0.5)) < 0.02);             // the setting where it sat, on the shank's top
        const ON_BoundingBox cb = boxOf(*doc.find(circle)->geometry);
        CHECK(std::abs((cb.m_max.x - cb.m_min.x) - rs9->diameter) < 1e-6);
        CHECK(said.find("US 9") != std::string::npos && said.find("1 part kept") != std::string::npos);
    }
    // Architecture: a building 1.5 times bigger in plan; its storeys, door and railing heights stay; the door its width.
    {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Meters);
        auto mass = boxBrep(0, 0, 0, 20, 12, 9);
        const dn::ObjectId m = doc.add(*mass);
        auto door = boxBrep(9.5, -0.1, 0, 10.5, 0, 2.1);
        const dn::ObjectId d = doc.add(*door);
        doc.setObjectName(d, "Building / 1F / door");
        auto rail = boxBrep(0, -0.05, 9, 20, 0, 10.1);
        const dn::ObjectId r = doc.add(*rail);
        doc.setObjectName(r, "Building / roof / railing");
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& msg) { said += msg + "\n"; });
        doc.setSelection({m, d, r});
        run.start("ScaleKeep", "Scale=Architecture Factor=1.5");
        run.input(dn::Input::enter());
        const ON_BoundingBox mb = boxOf(*doc.find(m)->geometry), db = boxOf(*doc.find(d)->geometry), rb = boxOf(*doc.find(r)->geometry);
        CHECK(std::abs(mb.m_max.x - mb.m_min.x - 30) < 1e-9 && std::abs(mb.m_max.z - 9) < 1e-9);  // plan grown, height kept
        CHECK(std::abs(db.m_max.x - db.m_min.x - 1) < 1e-9 && std::abs(db.m_max.z - 2.1) < 1e-9);  // the door kept
        CHECK(std::abs(rb.m_max.z - rb.m_min.z - 1.1) < 1e-9 && std::abs(rb.m_min.z - 9) < 1e-9);  // the railing's height kept
        CHECK(std::abs(rb.m_max.x - rb.m_min.x - 30) < 1e-9);                                    // its length along the grown roof
        CHECK(std::abs(0.5 * (db.m_min.x + db.m_max.x) - 10) < 0.05 && std::abs(db.m_max.y + 3) < 0.05);  // in the middle of the facade, on it (moved out to y -3)
        CHECK(said.find("in plan (heights kept)") != std::string::npos && said.find("storey 3 m") != std::string::npos);
    }
    // Sculpture: a figure twice as big, its anchor bolts the same; Product: a housing with its screw bosses kept.
    for (const char* id : {"Sculpture", "Product"}) {
        const sc::Scale& s = *sc::find(id);
        dn::Document doc;
        const double H = std::string(id) == "Sculpture" ? 1800 : 120, bolt = std::string(id) == "Sculpture" ? 16 : 5;
        auto body = boxBrep(-H / 6, -H / 6, 0, H / 6, H / 6, H);
        const dn::ObjectId b = doc.add(*body);
        std::vector<dn::ObjectId> bolts;
        for (int i = 0; i < 2; ++i) {
            const double x = (i ? 1 : -1) * H / 10;
            auto p = boxBrep(x - bolt / 2, -bolt / 2, -3 * bolt, x + bolt / 2, bolt / 2, 0);
            bolts.push_back(doc.add(*p));
            doc.setObjectName(bolts.back(), std::string(id) == "Sculpture" ? "anchor bolt" : "screw boss");
        }
        dn::CommandRunner run(doc);
        doc.setSelection({b, bolts[0], bolts[1]});
        run.start("ScaleKeep", std::string("Scale=") + s.id + " Factor=2");
        run.input(dn::Input::enter());
        const ON_BoundingBox bb = boxOf(*doc.find(b)->geometry);
        CHECK(std::abs(bb.m_max.z - 2 * H) < 1e-6);
        for (int i = 0; i < 2; ++i) {
            const ON_BoundingBox pb = boxOf(*doc.find(bolts[size_t(i)])->geometry);
            CHECK(std::abs(pb.m_max.x - pb.m_min.x - bolt) < 1e-9 && std::abs(pb.m_max.z) < 1e-6);  // its size, still under the base
            CHECK(std::abs(0.5 * (pb.m_min.x + pb.m_max.x) - (i ? 1 : -1) * H / 5) < 1e-3 * H);   // moved out with the base
        }
    }
}

// ---------------------------------------------------------------- Balance at each scale

TEST(scale66s_balance_each_scale)
{
    // Standing: a block leaning over (its top pushed out), at Product, Sculpture and Architecture.
    for (const char* id : {"Product", "Sculpture", "Architecture"}) {
        const sc::Scale& s = *sc::find(id);
        const double u = s.unit == "m" ? 1 : 100;  // a 1 m wide, 3 m tall block in metres; 100 x 300 mm otherwise
        for (double lean : {0.0, 0.25, 0.8}) {
            dn::Document doc;
            doc.setUnits(unitsFor(s));
            // A prism leaning in x: its top moved over by lean x its width.
            const ON_3dPoint k[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(u, 0, 0), ON_3dPoint(u, u, 0), ON_3dPoint(0, u, 0),
                                     ON_3dPoint(2 * lean * u, 0, 3 * u), ON_3dPoint(u + 2 * lean * u, 0, 3 * u), ON_3dPoint(u + 2 * lean * u, u, 3 * u),
                                     ON_3dPoint(2 * lean * u, u, 3 * u)};
            std::unique_ptr<ON_Brep> b(ON_BrepBox(k));
            const dn::ObjectId id0 = doc.add(*b);
            dn::CommandRunner run(doc);
            std::string said;
            run.onMessage([&](const std::string& m) { said += m + "\n"; });
            doc.setSelection({id0});
            run.start("Balance", std::string("Scale=") + id);
            CHECK(!run.active());
            // The centre of mass over x = u/2 + lean*u; it stands while that is inside [0, u].
            const bool stands = lean < 0.5;
            CHECK(said.find(stands ? "It stands" : "It falls") != std::string::npos);
            // The rule of the scale: Architecture's middle third, Sculpture a tenth inside, Product 10 degrees.
            const double margin = u * (0.5 - lean);
            bool ok = stands;
            if (std::string(id) == "Architecture") ok = ok && margin / u >= 0.333;
            if (std::string(id) == "Sculpture") ok = ok && margin / u >= 0.1;
            if (std::string(id) == "Product") ok = ok && std::atan2(margin, 1.5 * u) * 180 / ON_PI >= 10;
            if (said.find(ok ? " - met." : "NOT met.") == std::string::npos) std::printf("  %s lean %g: %s\n", id, lean, said.c_str());
            CHECK(said.find(ok ? " - met." : "NOT met.") != std::string::npos);
            // Marks: the centre, the plumb line, the support.
            int marks = 0;
            for (const auto& o : doc.objects()) marks += o.name.rfind("Balance / ", 0) == 0;
            CHECK(marks == 3);
        }
    }
    // Hanging: a pendant (a disc with a heavy stone off to one side) hangs from its bail and swings.
    {
        dn::Document doc;
        auto plate = boxBrep(-10, -1, -20, 10, 1, 0);
        auto lump = boxBrep(4, -2, -18, 10, 2, -12);
        const dn::ObjectId a = doc.add(*plate), b = doc.add(*lump);
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        doc.setSelection({a, b});
        run.start("Balance", "Scale=Jewelry HangFrom=Pick Apply=Yes");
        run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));
        CHECK(!run.active());
        std::vector<st::MassPart> parts;
        for (dn::ObjectId id : {a, b}) {
            st::MassPart m;
            CHECK(st::objectVolume(doc, id, m.volume, m.centroid));
            m.density = 15.5;
            parts.push_back(m);
        }
        const ON_3dPoint com = st::centreOfMass(parts);
        CHECK(std::abs(com.x) < 1e-6 && com.z < 0);  // turned: the centre straight under the bail
        CHECK(said.find("degrees from the way it is drawn (turned so)") != std::string::npos && said.find("NOT met.") != std::string::npos);
        CHECK(said.find(" g (Gold 18K yellow") != std::string::npos);
    }
}

// ---------------------------------------------------------------- ScaleTo at each scale

TEST(scale66s_scale_to_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        dn::Document doc;
        doc.setUnits(unitsFor(s));
        const double a = s.unit == "m" ? 10 : std::string(id) == "Jewelry" ? 10 : 200;
        auto b = boxBrep(0, 0, 0, a, a, a);
        const dn::ObjectId bid = doc.add(*b);
        // Weight: twice the weight it has (in the scale's unit and material).
        const double cm = ON::UnitScale(unitsFor(s), ON::LengthUnitSystem::Centimeters);
        const double now = sc::gramsToWeightUnit(s, a * a * a * cm * cm * cm * s.density);
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        doc.setSelection({bid});
        char args[128];
        std::snprintf(args, sizeof args, "Scale=%s Target=Weight Value=%.9g", id, 2 * now);
        run.start("ScaleTo", args);
        CHECK(!run.active());
        double v = 0;
        ON_3dPoint c;
        CHECK(st::objectVolume(doc, bid, v, c));
        CHECK(std::abs(v - 2 * a * a * a) < 1e-6 * v);
        CHECK(said.find(s.weightUnit) != std::string::npos && said.find(s.material) != std::string::npos);
        // Footprint: back to a footprint of a x a.
        std::snprintf(args, sizeof args, "Scale=%s Target=Footprint Value=%.9g", id, a * a);
        doc.setSelection({bid});
        run.start("ScaleTo", args);
        const ON_BoundingBox bb = boxOf(*doc.find(bid)->geometry);
        CHECK(std::abs((bb.m_max.x - bb.m_min.x) - a) < 1e-6 * a && std::abs(bb.m_min.z) < 1e-9);
    }
}

// ---------------------------------------------------------------- the nodes

TEST(scale66s_nodes)
{
    using dn::nodes::Value;
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const auto pa = g.add("place.along");
    const auto pk = g.add("pack");
    const auto ho = g.add("hold");
    const auto cf = g.add("cut.for");
    const auto sk = g.add("scale.keep");
    const auto ba = g.add("balance");
    const auto stn = g.add("scale.to");
    std::shared_ptr<const ON_Geometry> line(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0)));
    g.setValue(pa, "Curves", {Value::geometry(line)});
    g.setValue(pa, "Scale", {Value::text("Architecture")});
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 12), true);
    ps->SetExtents(1, ON_Interval(0, 6), true);
    auto facade = std::make_shared<ON_Brep>();
    facade->Create(ps);
    g.setValue(pk, "Surface", {Value::geometry(std::shared_ptr<const ON_Geometry>(facade))});
    std::shared_ptr<const ON_Geometry> glass(boxBrep(0, 0, 0, 1.5, 1.5, 0.012).release());
    g.setValue(ho, "Placed", {Value::geometry(glass)});
    g.setValue(cf, "Placed", {Value::geometry(glass)});
    std::shared_ptr<const ON_Geometry> mass(boxBrep(0, 0, 0, 20, 12, 9).release());
    std::shared_ptr<const ON_Geometry> door(boxBrep(9.5, -0.1, 0, 10.5, 0, 2.1).release());
    g.setValue(sk, "Objects", {Value::geometry(mass)});
    g.setValue(sk, "Keep", {Value::geometry(door)});
    g.setValue(sk, "Factor", {Value::number(1.5)});
    g.setValue(sk, "Scale", {Value::text("Architecture")});
    g.setValue(ba, "Objects", {Value::geometry(mass)});
    g.setValue(stn, "Objects", {Value::geometry(mass)});
    g.setValue(stn, "Target", {Value::text("Footprint")});
    g.setValue(stn, "Value", {Value::number(960)});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    for (auto n : {pa, pk, ho, cf, sk, ba, stn}) {
        const auto* s = g.state(n);
        CHECK(s && s->error.empty());
        if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    }
    if (const auto* s = g.state(pa)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 20);  // 0.9 m discs, 0.06 m apart, 20 m
    if (const auto* s = g.state(pk)) CHECK(!s->outputs.empty() && s->outputs[0].size() > 40);
    if (const auto* s = g.state(ho)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 4);    // four point fixings
    if (const auto* s = g.state(cf)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 1);
    if (const auto* s = g.state(sk); s && s->outputs.size() == 2) {
        CHECK(s->outputs[0].size() == 1 && s->outputs[1].size() == 1);
        const auto* d2 = s->outputs[1][0].asGeometry();
        CHECK(d2 && *d2 && std::abs(boxOf(**d2).m_max.z - 2.1) < 1e-9);
    }
    if (const auto* s = g.state(ba); s && s->outputs.size() == 6) CHECK(s->outputs[2].size() == 1 && s->outputs[2][0].asBoolean() && *s->outputs[2][0].asBoolean());
    if (const auto* s = g.state(stn); s && s->outputs.size() == 2) CHECK(s->outputs[1].size() == 1 && std::abs(*s->outputs[1][0].asNumber() - 2) < 1e-9);
}

// ---------------------------------------------------------------- vent holes through a cover (Pack's discs, then CutFor Cut=Pick)

TEST(scale66s_vents_through_a_cover)
{
    dn::Document doc;
    ON_Cylinder cyl(ON_Circle(ON_Plane(ON_3dPoint(0, 0, 40), ON_3dVector::ZAxis), 45), 2);
    std::unique_ptr<ON_Brep> cover(ON_BrepCylinder(cyl, true, true));
    const dn::ObjectId cid = doc.add(*cover);
    const double v0 = dn::brepVolume(*cover).value;
    // Discs as Pack makes them at Product: 4 mm across, 6 mm tall, half in the surface (z 42).
    st::PieceSource src = st::defaultSource(*sc::find("Product"), 1);
    std::vector<st::Placement> places;
    for (int i = -2; i <= 2; ++i)
        for (int j = -2; j <= 2; ++j) {
            st::Placement p;
            p.at = ON_3dPoint(6.5 * i + (j % 2 ? 3.25 : 0), 5.6 * j, 42), p.size = 4;
            places.push_back(p);
        }
    const auto ids = st::addPieces(doc, src, places, "Pack");
    CHECK(ids.size() == 25);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    doc.setSelection(ids);
    run.start("CutFor", "Scale=Product Cut=Pick");
    doc.setSelection({cid});
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto* cut = ON_Brep::Cast(doc.find(cid)->geometry.get());
    // Each hole: the disc's outline (a polygon round the circle) grown by the 0.2 mm clearance, through the 2 mm cover.
    const double v1 = cut ? dn::brepVolume(*cut).value : v0;
    const double each = (v0 - v1) / 25, round = ON_PI * 2.2 * 2.2 * 2;
    const bool ok = cut && cut->IsSolid() && each > 0.97 * round && each < 1.01 * round;
    if (!ok) std::printf("  each hole %g (round %g): %s\n", each, round, said.c_str());
    CHECK(ok);
}

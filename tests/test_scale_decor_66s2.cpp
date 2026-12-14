// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-2 (docs/commands/batch66_jewelry_language.md, 66S step 3): Ornament, Relief, Lattice, TextOn, Dome and Hinge,
// each at each of the four scales (the defaults from data/scales.json "made", in the model's unit; the method the same),
// the core pieces (the sheet over a surface, seamless tiling, the Voronoi lattice, the dome's profiles), the nodes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Make2D.h"
#include "core/Measure.h"
#include "core/ScaleDecor.h"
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

std::unique_ptr<ON_Brep> squareBrep(double w, double h)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, w), true);
    ps->SetExtents(1, ON_Interval(0, h), true);
    auto b = std::make_unique<ON_Brep>();
    b->Create(ps);
    return b;
}

std::vector<dn::ObjectId> idsAfter(const dn::Document& doc, size_t before)
{
    std::vector<dn::ObjectId> ids;
    for (size_t i = before; i < doc.objects().size(); ++i) ids.push_back(doc.objects()[i].id);
    return ids;
}

// From points on it (a turned surface's box is its control net's).
ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox b;
    const double size = g.BoundingBox().Diagonal().Length();
    for (const auto& q : st::pointsOf(g, 1e-4 * size, 20000)) b.Set(q, b.IsValid());
    return b;
}

double volumeOf(const ON_Geometry* g)
{
    const auto* b = ON_Brep::Cast(g);
    return b && b->IsSolid() ? std::abs(dn::brepVolume(*b).value) : 0;
}

// Letters as the window gives them: each a rectangle 0.6 h wide (an O with a hole), 0.8 h apart.
std::optional<dn::TextRequest> fakeLetters(const dn::TextGiven& g)
{
    dn::TextRequest r;
    const double h = g.height ? *g.height : 1;
    double x = 0;
    for (char ch : g.text) {
        if (ch != ' ') {
            ON_Polyline p;
            p.Append(ON_3dPoint(x, 0, 0)), p.Append(ON_3dPoint(x + 0.6 * h, 0, 0)), p.Append(ON_3dPoint(x + 0.6 * h, h, 0)), p.Append(ON_3dPoint(x, h, 0));
            p.Append(p[0]);
            r.loops.push_back(std::make_shared<ON_PolylineCurve>(p));
            if (ch == 'O') {
                ON_Polyline q;
                q.Append(ON_3dPoint(x + 0.2 * h, 0.25 * h, 0)), q.Append(ON_3dPoint(x + 0.2 * h, 0.75 * h, 0)), q.Append(ON_3dPoint(x + 0.4 * h, 0.75 * h, 0));
                q.Append(ON_3dPoint(x + 0.4 * h, 0.25 * h, 0)), q.Append(q[0]);
                r.loops.push_back(std::make_shared<ON_PolylineCurve>(q));
            }
        }
        x += 0.8 * h;
    }
    return r;
}

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    explicit Run(const sc::Scale& s)
    {
        doc.setUnits(unitsFor(s));
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setTextMaker([](const dn::TextGiven& g) { return fakeLetters(g); });
    }
};

}  // namespace

// ---------------------------------------------------------------- the scales' new defaults

TEST(scale66s2_scales_made)
{
    for (const char* id : kScales) {
        const sc::Scale* s = sc::find(id);
        CHECK(s != nullptr);
        if (!s) continue;
        const auto& m = s->made;
        // Each reads sensibly in its unit: bars at least the scale's thinnest wall, under the cell; engraving shallower
        // than raised letters; the pin inside the knuckle; the play under the gap.
        CHECK(st::motifNamed(m.motif).has_value());
        CHECK(m.reliefDepth > 0 && m.reliefTile > 10 * m.reliefDepth);
        CHECK(m.frame >= s->minWall - 1e-12 && m.frame < 0.5 * m.cell && m.panel > 0 && m.smooth > 0 && m.smooth <= 1);
        CHECK(m.textHeight > 2 * m.textRaise && m.textDepth < m.textRaise && m.textDepth > 0);
        CHECK(m.domeRise > 0 && m.domeRise <= 0.6 && m.domeShell >= 0);
        CHECK(m.pin < 0.6 * m.knuckle && m.play < 0.2 * m.pin && m.knuckleGap > 0 && m.knuckles % 2 == 1);
    }
    // The Jewelry milgrain bead is batch 66S-1's bead (0.5 mm); Architecture's egg-and-dart is 0.12 m across.
    CHECK(sc::find("Jewelry")->made.motif == "Milgrain" && sc::find("Architecture")->made.motif == "EggDart");
    CHECK(std::abs(sc::find("Architecture")->bead * st::motifAcross(st::Motif::EggDart) - 0.12) < 1e-12);
    CHECK(sc::find("Architecture")->made.hingeLength > 0 && sc::find("Jewelry")->made.hingeLength == 0);
}

// ---------------------------------------------------------------- Ornament at each scale

TEST(scale66s2_ornament_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        Run r(s);
        // A circle 60 beads round, in the scale's unit.
        const double R = 60 * s.bead / (2 * ON_PI) * 3;
        const dn::ObjectId c = r.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, R)));
        r.doc.setSelection({c});
        const size_t before = r.doc.objects().size();
        r.run.start("Ornament", std::string("Scale=") + id);
        r.run.input(dn::Input::enter());  // no base surface
        CHECK(!r.run.active());
        const auto ids = idsAfter(r.doc, before);
        if (ids.empty()) std::printf("  Ornament %s: %s\n", id, r.said.c_str());
        CHECK(!ids.empty());
        CHECK(r.said.find(s.made.motif) != std::string::npos && r.said.find(std::string("Scale=") + id) != std::string::npos);
        // Across: the scale's bead times the motif's share.
        const st::Motif m = *st::motifNamed(s.made.motif);
        const double across = s.bead * st::motifAcross(m);
        ON_BoundingBox all;
        for (auto i : ids) all.Union(boxOf(*r.doc.find(i)->geometry));
        const double ring = 0.5 * (all.m_max.x - all.m_min.x) - R;  // how far it reaches out past the curve
        CHECK(ring > 0.2 * across && ring < 1.2 * across);
        for (auto i : ids) {
            const auto* b = ON_Brep::Cast(r.doc.find(i)->geometry.get());
            CHECK(b && b->IsValid());
        }
    }
    // Every motif at the Jewelry scale, on an open arc and on a ring with its band as the base.
    const sc::Scale& j = *sc::find("Jewelry");
    for (const char* motif : {"Milgrain", "Rope", "Beads", "Moulding", "EggDart", "Dentil", "Band"}) {
        Run r(j);
        const dn::ObjectId c = r.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_xy_plane, 9), ON_Interval(0, 2.5))));
        r.doc.setSelection({c});
        const size_t before = r.doc.objects().size();
        r.run.start("Ornament", std::string("Scale=Jewelry Motif=") + motif);
        r.run.input(dn::Input::enter());
        const auto ids = idsAfter(r.doc, before);
        bool solid = !ids.empty();
        for (auto i : ids) solid = solid && volumeOf(r.doc.find(i)->geometry.get()) > 0;
        if (!solid) std::printf("  Ornament %s: %zu pieces: %s\n", motif, ids.size(), r.said.c_str());
        CHECK(solid);
    }
    // Milgrain: whole beads round a closed ring, each the bead across, as many as fit touching.
    {
        ON_ArcCurve circle(ON_Circle(ON_xy_plane, 9));
        st::OrnamentSettings os;
        os.motif = st::Motif::Milgrain, os.size = 0.5;
        auto o = st::ornament(circle, os, [](const ON_3dPoint&, const ON_3dVector&) { return ON_3dVector::ZAxis; });
        CHECK(o.count == int(std::lround(2 * ON_PI * 9 / 0.5)) && int(o.pieces.size()) == o.count);
        CHECK(std::abs(o.pitch * o.count - 2 * ON_PI * 9) < 1e-6);
        // A surface's normal as up: beads round a ring's outside stand out radially (centred on the curve).
        const auto bb = boxOf(*o.pieces.front());
        CHECK(std::abs((bb.m_max.z - bb.m_min.z) - 0.5) < 1e-6);
    }
    // A picked object repeated (a batch 47 tracery piece is one), its own size kept.
    {
        Run r(j);
        const dn::ObjectId c = r.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0)));
        auto piece = boxBrep(0, 0, 0, 1, 0.6, 0.4);
        const dn::ObjectId p = r.doc.add(*piece);
        r.doc.setSelection({c});
        const size_t before = r.doc.objects().size();
        r.run.start("Ornament", "Scale=Jewelry Motif=Pick");
        r.doc.setSelection({p});
        r.run.input(dn::Input::enter());  // the motif
        r.run.input(dn::Input::enter());  // no base
        const auto ids = idsAfter(r.doc, before);
        CHECK(ids.size() == 17);  // 20 / (1 x 1.15)
        if (!ids.empty()) CHECK(std::abs(boxOf(*r.doc.find(ids[0])->geometry).Diagonal().Length() - ON_3dVector(1, 0.6, 0.4).Length()) < 1e-6);
    }
}

// ---------------------------------------------------------------- Relief at each scale

TEST(scale66s2_relief_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        Run r(s);
        const double tile = s.made.reliefTile;
        auto sq = squareBrep(3 * tile, 2 * tile);
        const dn::ObjectId t = r.doc.add(*sq);
        r.doc.setSelection({t});
        const size_t before = r.doc.objects().size();
        r.run.start("Relief", std::string("Scale=") + id + " Image=Hammered Samples=16");
        CHECK(!r.run.active());
        const auto ids = idsAfter(r.doc, before);
        CHECK(ids.size() == 1);
        if (ids.empty()) {
            std::printf("  Relief %s: %s\n", id, r.said.c_str());
            continue;
        }
        const auto* m = ON_Mesh::Cast(r.doc.find(ids[0])->geometry.get());
        CHECK(m && m->VertexCount() == (3 * 16 + 1) * (2 * 16 + 1));
        if (m) {
            const ON_BoundingBox b = boxOf(*m);
            // White stands the scale's depth out of the face; the face's size kept.
            CHECK(b.m_max.z <= s.made.reliefDepth * 1.0001 && b.m_max.z > 0.9 * s.made.reliefDepth && b.m_min.z >= -1e-9);
            CHECK(std::abs(b.m_max.x - 3 * tile) < 1e-5 * tile);  // the mesh keeps floats
        }
    }
    // Seamless: Blend and Mirror meet themselves across a tile's edge; None does not (Hammered is seamless itself, so a
    // picture that is not: a ramp).
    dn::GrayImage ramp;
    ramp.width = ramp.height = 32;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) ramp.values.push_back(float(x / 31.0));
    for (auto seam : {st::Seamless::Blend, st::Seamless::Mirror}) {
        const double a = st::tiledValue(ramp, 0.9999, 0.37, 1, seam), b = st::tiledValue(ramp, 1.0001, 0.37, 1, seam);
        CHECK(std::abs(a - b) < 0.02);
    }
    CHECK(std::abs(st::tiledValue(ramp, 0.9999, 0.37, 1, st::Seamless::None) - st::tiledValue(ramp, 1.0001, 0.37, 1, st::Seamless::None)) > 0.9);
    for (const auto& name : st::builtinPictures()) {
        const auto img = st::builtinPicture(name, 128);
        CHECK(img && img->width == 128);
        if (name == "Weave" || name == "Scales") continue;  // steps inside them by design (over and under, one scale on the next)
        // The smooth built-ins repeat: the left column runs on into the right, the top into the bottom.
        double worst = 0;
        for (int k = 0; k < 128; ++k) worst = std::max({worst, double(std::abs(img->at(0, k) - img->at(127, k))), double(std::abs(img->at(k, 0) - img->at(k, 127)))});
        CHECK(worst < 0.25);
    }
    // Round a closed surface the tiles fit a whole number of times; the outlines of Dots traced: 25 a tile.
    {
        ON_Cylinder cyl(ON_Circle(ON_xy_plane, 10), 8);
        std::shared_ptr<const ON_Surface> srf(cyl.RevSurfaceForm());
        const auto map = st::SheetMap::fit(srf, false);
        CHECK(map.closedX != map.closedY);
        CHECK(std::abs(std::max(map.lengthX, map.lengthY) - 2 * ON_PI * 10) < 1e-2);
        const auto dots = st::builtinPicture("Dots", 128);
        const auto outlines = st::traceOutlines(*dots, 0.5, 8, {}, 0.001);
        CHECK(outlines.size() == 25);
    }
    // Output=Curves without a surface: the picture's outlines flat, one tile across.
    {
        Run r(*sc::find("Product"));
        r.run.start("Relief", "Scale=Product Image=Dots Output=Curves");
        r.run.input(dn::Input::enter());
        CHECK(!r.run.active() && r.doc.objects().size() == 25);
    }
}

// ---------------------------------------------------------------- Lattice at each scale

TEST(scale66s2_lattice_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        for (const char* pattern : {"Voronoi", "Hex"}) {
            Run r(s);
            const double W = 10 * s.made.cell, H = 6 * s.made.cell;
            ON_Polyline rect;
            rect.Append(ON_3dPoint(0, 0, 0)), rect.Append(ON_3dPoint(W, 0, 0)), rect.Append(ON_3dPoint(W, H, 0)), rect.Append(ON_3dPoint(0, H, 0));
            rect.Append(rect[0]);
            const dn::ObjectId c = r.doc.add(ON_PolylineCurve(rect));
            r.doc.setSelection({c});
            const size_t before = r.doc.objects().size();
            r.run.start("Lattice", std::string("Scale=") + id + " Pattern=" + pattern);
            CHECK(!r.run.active());
            const auto ids = idsAfter(r.doc, before);
            CHECK(ids.size() == 1);
            if (ids.empty()) {
                std::printf("  Lattice %s %s: %s\n", id, pattern, r.said.c_str());
                continue;
            }
            const double v = volumeOf(r.doc.find(ids[0])->geometry.get());
            const double full = W * H * s.made.panel;
            // A sheet the scale's thickness, a good share open (cells less a bar), and about one opening a cell.
            CHECK(v > 0.2 * full && v < 0.75 * full);
            int openings = 0;
            if (const auto at = r.said.find(" openings"); at != std::string::npos) {
                size_t b = r.said.rfind(' ', at - 1);
                openings = std::atoi(r.said.c_str() + b + 1);
            }
            CHECK(openings >= 25 && openings <= 100);  // 60 cells, and the part cells at the rim
            const ON_BoundingBox b = boxOf(*r.doc.find(ids[0])->geometry);
            CHECK(std::abs((b.m_max.z - b.m_min.z) - s.made.panel) < 1e-6 * s.made.panel);
        }
    }
    // Round a closed surface (a lamp shade): one closed band, the seam a bar.
    {
        Run r(*sc::find("Product"));
        ON_Cylinder cyl(ON_Circle(ON_xy_plane, 60), 80);
        std::unique_ptr<ON_Brep> shade(ON_BrepCylinder(cyl, false, false));
        const dn::ObjectId t = r.doc.add(*shade);
        r.doc.setSelection({t});
        const size_t before = r.doc.objects().size();
        r.run.start("Lattice", "Scale=Product Pattern=Hex Cell=12");
        const auto ids = idsAfter(r.doc, before);
        CHECK(ids.size() == 1);
        if (!ids.empty()) {
            const ON_BoundingBox b = boxOf(*r.doc.find(ids[0])->geometry);
            CHECK(b.m_max.x > 60 && b.m_max.x < 60 + 2.5 && b.m_max.z > 79 && b.m_max.z < 80.5);
        } else {
            std::printf("  Lattice on a shade: %s\n", r.said.c_str());
        }
    }
    // The cells: shrunk by half a bar, inside the region, rounded loops closed.
    {
        st::LatticeSettings ls;
        ls.cell = 10, ls.frame = 2, ls.kind = st::LatticeKind::Hex;
        const std::vector<ON_2dPoint> region{ON_2dPoint(2, 2), ON_2dPoint(98, 2), ON_2dPoint(98, 58), ON_2dPoint(2, 58)};
        const auto cells = st::latticeCells(region, ls, false, 0);
        CHECK(cells.size() > 40);
        for (const auto& c : cells)
            for (const auto& p : c) CHECK(p.x >= 2 - 1e-9 && p.x <= 98 + 1e-9 && p.y >= 2 - 1e-9 && p.y <= 58 + 1e-9);
        auto loop = st::roundedLoop(cells.front(), 0.4);
        CHECK(loop && loop->IsClosed() && loop->IsPeriodic());
    }
}

// ---------------------------------------------------------------- TextOn at each scale

TEST(scale66s2_text_on_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        for (const char* mode : {"Raised", "Engraved"}) {
            Run r(s);
            const double h = s.made.textHeight;
            // A plate (a name pendant, a plinth, a facade panel) 8 letters long, 3 tall.
            auto plate = boxBrep(0, 0, -2 * h, 8 * h, 3 * h, 0);
            const double v0 = std::abs(dn::brepVolume(*plate).value);
            const dn::ObjectId t = r.doc.add(*plate);
            r.doc.setSelection({t});
            r.run.start("TextOn", std::string("Scale=") + id + " Mode=" + mode + " Text=\"NO 1\"");
            CHECK(r.run.active());
            r.run.input(dn::Input::picked(ON_3dPoint(4 * h, 1.5 * h, 0)));  // the middle of the top
            CHECK(!r.run.active());
            const double v1 = volumeOf(r.doc.find(t)->geometry.get());
            // N, O (with its hole) and 1: 3 letters, 0.6 h x h, the O less 0.2 h x 0.5 h.
            const double area = 3 * 0.6 * h * h - 0.1 * h * h;
            const double want = std::string(mode) == "Raised" ? area * s.made.textRaise : -area * s.made.textDepth;
            const bool ok = std::abs((v1 - v0) - want) < 0.02 * std::abs(want);
            if (!ok) std::printf("  TextOn %s %s: %g (want %g): %s\n", id, mode, v1 - v0, want, r.said.c_str());
            CHECK(ok);
        }
    }
    // On a ring: the letters follow the band round (each piece's middle on the curved face, standing out radially).
    {
        Run r(*sc::find("Jewelry"));
        ON_Cylinder band(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -1.5), ON_3dVector::ZAxis), 9.5), 3);
        std::unique_ptr<ON_Brep> ring(ON_BrepCylinder(band, true, true));
        const dn::ObjectId t = r.doc.add(*ring);
        r.doc.setSelection({t});
        r.run.start("TextOn", "Scale=Jewelry Join=No Height=2 Text=\"OOOOOO\"");
        const size_t before = r.doc.objects().size();
        r.run.input(dn::Input::picked(ON_3dPoint(9.5, 0, 0)));
        const auto ids = idsAfter(r.doc, before);
        CHECK(ids.size() == 6);
        for (auto i : ids) {
            const ON_BoundingBox b = boxOf(*r.doc.find(i)->geometry);
            const ON_3dPoint m = b.Center();
            const double rad = std::hypot(m.x, m.y);
            CHECK(rad > 9.5 && rad < 9.5 + 0.5 && std::abs(m.z) < 0.2);
            // Upright on the band (its axis along z): the letters 2 tall along z.
            CHECK(std::abs((b.m_max.z - b.m_min.z) - 2) < 0.05);
        }
    }
}

// Card 58E: Enter writes on the largest face facing the view (a box's top and bottom are as large: the top, where the
// letters can be seen; seen from below, the bottom).
TEST(scale66s2_text_on_enter_top_face)
{
    for (const char* view : {"", "Top", "Bottom"}) {
        Run r(*sc::find("Product"));
        if (*view) r.run.setViewLookup([view](const std::string&) { return std::optional<dn::Make2DView>(dn::Make2DView::standard(view)); });
        auto plate = boxBrep(0, 0, -20, 80, 30, 0);
        const dn::ObjectId t = r.doc.add(*plate);
        r.doc.setSelection({t});
        r.run.start("TextOn", "Join=No Height=8 Text=\"NO 1\"");
        const size_t before = r.doc.objects().size();
        r.run.input(dn::Input::enter());
        CHECK(!r.run.active());
        const auto ids = idsAfter(r.doc, before);
        CHECK(!ids.empty());
        ON_BoundingBox all;
        for (auto i : ids) all.Union(boxOf(*r.doc.find(i)->geometry));
        const bool bottom = std::string(view) == "Bottom";
        // Raised letters stand out of the face written on (sunk a little into it to join): mostly above z 0 on the top,
        // below z -20 on the bottom.
        const double mid = 0.5 * (all.m_min.z + all.m_max.z);
        const bool ok = all.IsValid() && (bottom ? mid < -20 && all.m_max.z < -19.5 : mid > 0 && all.m_min.z > -0.5);
        if (!ok) std::printf("  TextOn Enter (view %s): letters z %g..%g: %s\n", *view ? view : "none", all.m_min.z, all.m_max.z, r.said.c_str());
        CHECK(ok);
    }
}

// ---------------------------------------------------------------- Dome at each scale

TEST(scale66s2_dome_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        Run r(s);
        // A base 20 shells (or 20 beads) across.
        const double span = 40 * std::max(s.made.domeShell, s.bead);
        const dn::ObjectId c = r.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, span / 2)));
        r.doc.setSelection({c});
        const size_t before = r.doc.objects().size();
        r.run.start("Dome", std::string("Scale=") + id);
        CHECK(!r.run.active());
        const auto ids = idsAfter(r.doc, before);
        CHECK(ids.size() == 1);
        if (ids.empty()) {
            std::printf("  Dome %s: %s\n", id, r.said.c_str());
            continue;
        }
        const ON_Geometry* g = r.doc.find(ids[0])->geometry.get();
        const ON_BoundingBox b = boxOf(*g);
        CHECK(std::abs(b.m_max.z - s.made.domeRise * span) < 1e-6 * span);
        const double v = volumeOf(g);
        // A spheroid cap of the round profile: 2/3 pi r^2 h solid; a shell is the outer less the inner.
        const double R = span / 2, H = s.made.domeRise * span, t = s.made.domeShell;
        const double want = t > 0 ? 2.0 / 3 * ON_PI * (R * R * H - (R - t) * (R - t) * (H - t)) : 2.0 / 3 * ON_PI * R * R * H;
        const bool ok = std::abs(v - want) < 0.01 * want;
        if (!ok) std::printf("  Dome %s: volume %g want %g: %s\n", id, v, want, r.said.c_str());
        CHECK(ok);
    }
    // Every profile on a rounded rectangle (a skylight), solid and as a shell; a picked profile.
    for (const char* prof : {"Round", "Low", "Pointed", "Onion"})
        for (double shell : {0.0, 0.2}) {
            ON_Circle circ(ON_xy_plane, 3);
            ON_ArcCurve base(circ);
            st::DomeSettings ds;
            ds.profile = *st::domeProfileNamed(prof), ds.rise = 0.4, ds.shell = shell;
            auto d = st::dome(base, ON_3dVector::ZAxis, ds);
            const bool ok = d.brep && d.brep->IsSolid() && std::abs(d.height - 2.4) < 1e-9;
            if (!ok) std::printf("  Dome %s shell %g: %s\n", prof, shell, d.why.c_str());
            CHECK(ok);
        }
    {
        ON_ArcCurve base(ON_Circle(ON_xy_plane, 5));
        // Drawn in Front: up the side, then in to the top (a cylinder with a cone on it).
        ON_Polyline pl;
        pl.Append(ON_3dPoint(5, 0, 0)), pl.Append(ON_3dPoint(5, 0, 2)), pl.Append(ON_3dPoint(0, 0, 4));
        ON_PolylineCurve prof(pl);
        st::DomeSettings ds;
        ds.profile = st::DomeProfile::Pick, ds.height = 4;
        auto d = st::dome(base, ON_3dVector::ZAxis, ds, &prof);
        const double want = ON_PI * 25 * 2 + ON_PI * 25 * 2 / 3;
        CHECK(d.brep && d.brep->IsSolid() && std::abs(volumeOf(d.brep.get()) - want) < 0.01 * want);
    }
}

// Card 58E: Pointed has a point at every rise (at the architecture scale's 0.5 it was a hemisphere): near the top the
// dome falls away at least 0.4 x the distance from the axis (a round one: almost level); the command raises a pointed
// dome 1.4 x the scale's rise.
TEST(scale66s2_dome_pointed_reads)
{
    // The height of the dome surface at a distance d from the axis (a circle base round the origin).
    auto heightAt = [](const ON_Brep& b, double d) {
        double best = -1, zBest = 0;
        for (int si = 0; si < b.m_S.Count(); ++si) {
            const ON_Surface* s = b.m_S[si];
            const ON_Interval U = s->Domain(0), V = s->Domain(1);
            for (int i = 0; i <= 40; ++i)
                for (int j = 0; j <= 2000; ++j) {
                    const ON_3dPoint q = s->PointAt(U.ParameterAt(i / 40.0), V.ParameterAt(j / 2000.0));
                    if (std::abs(std::hypot(q.x, q.y) - d) < 0.02 * d && q.z > best) best = q.z, zBest = q.z;
                }
        }
        return zBest;
    };
    for (double rise : {0.3, 0.5, 0.7, 0.9}) {
        const double R = 5, H = rise * 2 * R;
        ON_ArcCurve base(ON_Circle(ON_xy_plane, R));
        st::DomeSettings ds;
        ds.profile = st::DomeProfile::Pointed, ds.rise = rise;
        auto d = st::dome(base, ON_3dVector::ZAxis, ds);
        CHECK(d.brep && d.brep->IsSolid() && std::abs(d.height - H) < 1e-9);
        if (!d.brep) continue;
        const double drop = H - heightAt(*d.brep, 0.1 * R);
        const bool ok = drop > 0.4 * 0.1 * R * (H / R) * 0.9;  // at least about half the straight line's slope
        if (!ok) std::printf("  Dome Pointed rise %g: %g below the top at 0.1 R (want > %g)\n", rise, drop, 0.4 * 0.1 * H);
        CHECK(ok);
        // And not under the cone from the top to the base: it bulges out.
        CHECK(heightAt(*d.brep, 0.5 * R) > 0.5 * H + 1e-6);
    }
    {
        ON_ArcCurve base(ON_Circle(ON_xy_plane, 5));
        st::DomeSettings ds;
        ds.profile = st::DomeProfile::Round, ds.rise = 0.5;
        auto d = st::dome(base, ON_3dVector::ZAxis, ds);
        CHECK(d.brep && 5 - heightAt(*d.brep, 0.5) < 0.05);  // round: almost level near the top
    }
    {
        const sc::Scale& s = *sc::find("Architecture");
        Run r(s);
        const double span = 12;
        const dn::ObjectId c = r.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, span / 2)));
        r.doc.setSelection({c});
        const size_t before = r.doc.objects().size();
        r.run.start("Dome", "Scale=Architecture Profile=Pointed");
        const auto ids = idsAfter(r.doc, before);
        CHECK(ids.size() == 1);
        if (!ids.empty()) {
            const ON_BoundingBox b = boxOf(*r.doc.find(ids[0])->geometry);
            CHECK(std::abs(b.m_max.z - 1.4 * s.made.domeRise * span) < 1e-3 * span);
        }
        r.run.start("Dome", "Profile=Round");  // the profile is remembered: back to Round for later runs
        r.run.input(dn::Input::escape());
    }
}

// ---------------------------------------------------------------- Hinge at each scale

TEST(scale66s2_hinge_each_scale)
{
    for (const char* id : kScales) {
        const sc::Scale& s = *sc::find(id);
        Run r(s);
        // A box and its lid (a locket, a case, a crate, a facade panel and its neighbour), side by side with a gap.
        const double k = s.made.knuckle, L = s.made.hingeLength > 0 ? 20 * s.made.hingeLength : 12 * k, D = 4 * k, T = 3 * k;
        const double gap = 2 * s.made.knuckleGap;
        auto a = boxBrep(0, 0, 0, L, D, T), b = boxBrep(0, D + gap, 0, L, 2 * D + gap, T);
        const double va = std::abs(dn::brepVolume(*a).value), vb = std::abs(dn::brepVolume(*b).value);
        const dn::ObjectId ia = r.doc.add(*a), ib = r.doc.add(*b);
        r.doc.setSelection({ia, ib});
        const size_t before = r.doc.objects().size();
        r.run.start("Hinge", std::string("Scale=") + id);
        CHECK(r.run.active());
        r.run.input(dn::Input::enter());  // Auto axis
        CHECK(!r.run.active());
        const auto ids = idsAfter(r.doc, before);
        const bool joined = r.said.find("joined to both parts") != std::string::npos;
        if (!joined) std::printf("  Hinge %s: %s\n", id, r.said.c_str());
        CHECK(joined);
        // The pins: one a hinge; the parts still solids and grown by their knuckles (less the clearances).
        const int sets = s.made.hingeLength > 0 ? std::max(2, int(std::lround(L / (7.5 * s.made.hingeLength)))) : 1;
        CHECK(int(ids.size()) == sets);
        const double v2a = volumeOf(r.doc.find(ia)->geometry.get()), v2b = volumeOf(r.doc.find(ib)->geometry.get());
        CHECK(v2a > 0 && v2b > 0 && std::abs(v2a - va) < 0.2 * va && std::abs(v2b - vb) < 0.2 * vb);
        // Card 77L: the pin's hole goes through both parts: nothing of the pin is inside them.
        for (const dn::ObjectId pid : ids)
            for (const dn::ObjectId part : {ia, ib}) {
                const ON_Brep* pin = ON_Brep::Cast(r.doc.find(pid)->geometry.get());
                const ON_Brep* body = ON_Brep::Cast(r.doc.find(part)->geometry.get());
                CHECK(pin && body);
                if (!pin || !body) continue;
                const ON_BoundingBox pb = pin->BoundingBox();
                for (double f : {0.01, 0.1, 0.3, 0.5, 0.7, 0.9, 0.99})
                    CHECK(!dn::insideSolid(*body, ON_3dPoint(pb.m_min.x + f * (pb.m_max.x - pb.m_min.x), pb.Center().y, pb.Center().z)));
            }
        // The axis on top, in the gap: the knuckles stand up above the parts by about half a knuckle.
        const ON_BoundingBox bb = boxOf(*r.doc.find(ia)->geometry);
        CHECK(bb.m_max.z > T + 0.4 * k && bb.m_max.z < T + 0.6 * k);
        // Open it 90 degrees again: the lid turns up about the axis.
        r.doc.setSelection({ib});
        r.run.start("Hinge", "Open=90");
        CHECK(!r.run.active() && r.said.find("Turned to 90") != std::string::npos);
        const ON_BoundingBox ob = boxOf(*r.doc.find(ib)->geometry);
        CHECK(ob.m_max.z > T + 0.9 * D);
    }
    // The core: alternating knuckles, the first part's at the ends; sleeves round the other's; one pin.
    {
        st::HingeSettings hs;
        hs.knuckle = 2, hs.pin = 0.8, hs.play = 0.05, hs.gap = 0.1, hs.knuckles = 5;
        st::HingeParts hp;
        hp.dirA = -ON_3dVector::YAxis, hp.dirB = ON_3dVector::YAxis, hp.midA = ON_3dPoint(5, -3, 0), hp.midB = ON_3dPoint(5, 3, 0);
        auto h = st::hinge(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), hp, hs);
        CHECK(h.knucklesA.size() == 3 && h.knucklesB.size() == 2 && h.sleevesA.size() == 2 && h.sleevesB.size() == 3 && h.pins.size() == 1);
        for (const auto& kn : h.knucklesA) CHECK(kn && kn->IsSolid());
        CHECK(h.blanksA.size() == 3 && h.blanksB.size() == 2);
    }
}

// ---------------------------------------------------------------- the nodes

TEST(scale66s2_nodes)
{
    using dn::nodes::Value;
    dn::Document doc;
    dn::nodes::Graph g;
    const auto orn = g.add("ornament");
    const auto rel = g.add("relief");
    const auto lat = g.add("lattice");
    const auto txt = g.add("text_on");
    const auto dom = g.add("dome");
    const auto hin = g.add("hinge");
    std::shared_ptr<const ON_Geometry> circle(new ON_ArcCurve(ON_Circle(ON_xy_plane, 9)));
    g.setValue(orn, "Curve", {Value::geometry(circle)});
    g.setValue(orn, "Scale", {Value::text("Jewelry")});
    std::shared_ptr<const ON_Geometry> plate(squareBrep(40, 20).release());
    g.setValue(rel, "Surface", {Value::geometry(plate)});
    g.setValue(rel, "Scale", {Value::text("Product")});
    g.setValue(lat, "Shape", {Value::geometry(circle)});
    g.setValue(lat, "Scale", {Value::text("Jewelry")});
    std::shared_ptr<const ON_Geometry> slab(boxBrep(0, 0, -2, 30, 10, 0).release());
    g.setValue(txt, "Surface", {Value::geometry(slab)});
    auto letters = fakeLetters([] {
        dn::TextGiven tg;
        tg.text = "AB", tg.height = 5;
        return tg;
    }());
    std::vector<Value> lv;
    for (const auto& l : letters->loops) lv.push_back(Value::geometry(std::shared_ptr<const ON_Geometry>(l->DuplicateCurve())));
    g.setValue(txt, "Letters", lv);
    g.setValue(dom, "Base", {Value::geometry(circle)});
    std::shared_ptr<const ON_Geometry> a(boxBrep(0, 0, 0, 24, 8, 6).release()), b(boxBrep(0, 8.6, 0, 24, 16.6, 6).release());
    g.setValue(hin, "A", {Value::geometry(a)});
    g.setValue(hin, "B", {Value::geometry(b)});
    g.setValue(hin, "Scale", {Value::text("Product")});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    for (auto n : {orn, rel, lat, txt, dom, hin}) {
        const auto* s = g.state(n);
        CHECK(s && s->error.empty() && !s->outputs.empty() && !s->outputs[0].empty());
        if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    }
    if (const auto* s = g.state(orn)) CHECK(!s->outputs.empty() && s->outputs[0].size() == size_t(std::lround(2 * ON_PI * 9 / 0.5)));
    if (const auto* s = g.state(txt)) CHECK(!s->outputs.empty() && s->outputs[0].size() == 2);
    if (const auto* s = g.state(hin)) CHECK(s->outputs.size() == 4 && s->outputs[0].size() == 3 && s->outputs[1].size() == 2);
}

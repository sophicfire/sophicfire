// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Terrain (docs/commands/terrain.md, section 5): one test per acceptance row, and a few more.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/PatchDrape.h"
#include "core/Picking.h"
#include "core/Terrain.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

dn::Input drag(int phase, double x, double y)
{
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = phase;
    in.point = P(x, y);
    return in;
}

std::optional<dn::Terrain> terrainIn(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o && o->geometry ? dn::terrainOf(*o->geometry) : std::nullopt;
}

dn::ObjectId onlyObject(const dn::Document& doc) { return doc.objects().size() == 1 ? doc.objects()[0].id : 0; }

// A terrain of `cells` x `cells` 1 m cells from the origin, heights from f(x, y), added to the document.
template <class F>
dn::ObjectId addTerrain(dn::Document& doc, int cells, F f)
{
    dn::Terrain t = dn::flatTerrain(0, 0, *dn::terrainGrid(cells, cells, 1), 0);
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) t.at(i, j) = f(t.x0 + i * t.dx, t.y0 + j * t.dy);
    return doc.add(dn::terrainMesh(t));
}

// Runs a brush command on the terrain with these options, then one drag through `path`.
void brushDrag(dn::CommandRunner& run, dn::Document& doc, dn::ObjectId id, const char* command, const std::vector<std::string>& options,
               const std::vector<std::pair<double, double>>& path)
{
    doc.setSelection({id});
    run.typed(command);
    for (const auto& o : options) run.typed(o);
    for (size_t k = 0; k < path.size(); ++k) run.input(drag(k == 0 ? 0 : 1, path[k].first, path[k].second));
    run.input(drag(2, path.back().first, path.back().second));
}

}  // namespace

// Row 1: Terrain 100 x 100 m, 1 m cells -> a flat 101 x 101 grid, one object.
TEST(terrain_1_flat_grid)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Terrain");
    run.typed("Resolution=1");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(100, 100)));
    CHECK(!run.active());
    CHECK(doc.objects().size() == 1);
    const auto t = terrainIn(doc, onlyObject(doc));
    CHECK(t && t->nx == 101 && t->ny == 101 && t->cells() == 10000);
    CHECK(t && std::all_of(t->z.begin(), t->z.end(), [](double z) { return z == 0; }));
    const auto* m = ON_Mesh::Cast(doc.objects()[0].geometry.get());
    CHECK(m && m->VertexCount() == 101 * 101 && m->FaceCount() == 100 * 100 && m->QuadCount() == 100 * 100);
    CHECK(doc.canUndo());
    // A side length typed for the other corner: a square; the first point's height is the ground's.
    run.typed("Terrain");
    run.input(dn::Input::picked(P(200, 0, 3)));
    run.typed("50");
    const auto t2 = doc.objects().size() == 2 ? dn::terrainOf(*doc.objects()[1].geometry) : std::nullopt;
    CHECK(t2 && t2->nx == 51 && t2->ny == 51 && std::abs(t2->at(10, 10) - 3) < 1e-9);
    // Too many cells: refused with a hint, the command waits for another corner.
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("Terrain");
    run.typed("Resolution=0.5");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(1000, 1000)));
    CHECK(run.active() && said.find("larger Resolution") != std::string::npos);
    run.input(dn::Input::escape());
    run.typed("Terrain");
    run.typed("Resolution=1");
    run.input(dn::Input::escape());
}

// Row 2: Raise dragged across the middle: a bump, lower further out, soft at the edge (Falloff); one undo step back to flat.
TEST(terrain_2_raise_one_undo)
{
    dn::Document doc;
    const dn::ObjectId id = addTerrain(doc, 100, [](double, double) { return 0.0; });
    dn::CommandRunner run(doc);
    const size_t steps = doc.undoNames().size();
    brushDrag(run, doc, id, "TerrainSculpt", {"Brush=Raise", "Size=20", "Strength=0.5", "Falloff=0.5"},
              {{45, 50}, {47, 50}, {50, 50}, {53, 50}, {55, 50}});
    CHECK(run.active());  // the brush stays for the next drag
    const auto t = terrainIn(doc, id);
    CHECK(t.has_value());
    if (t) {
        const double mid = t->heightAt(50, 50);
        CHECK(mid > 0.5);
        // Lower further out across the stroke, and nothing beyond the brush's reach.
        CHECK(t->heightAt(50, 58) <= mid + 1e-9);
        CHECK(t->heightAt(50, 64) < t->heightAt(50, 58));
        CHECK(t->heightAt(50, 68) < t->heightAt(50, 64));
        CHECK(t->heightAt(50, 71) == 0 && t->heightAt(5, 5) == 0);
        // The edge eases out (Falloff 0.5: a hard core of half the radius, then down to nothing).
        CHECK(t->heightAt(50, 69) < 0.1 * mid);
    }
    CHECK(doc.undoNames().size() == steps + 1 && doc.undoName() == "TerrainSculpt");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.undo());
    const auto back = terrainIn(doc, id);
    CHECK(back && std::all_of(back->z.begin(), back->z.end(), [](double z) { return z == 0; }));
    // Shift turns Raise round (the window says it is held).
    run.setHeldKeys([] { return unsigned(dn::CommandContext::HeldShift); });
    brushDrag(run, doc, id, "TerrainSculpt", {"Brush=Raise"}, {{50, 50}, {51, 50}});
    run.input(dn::Input::enter());
    const auto low = terrainIn(doc, id);
    CHECK(low && low->heightAt(50, 50) < 0);
    run.setHeldKeys({});
    // [ and ] (typed by the window as BrushSmaller / BrushLarger) change the size.
    doc.setSelection({id});
    run.typed("TerrainSculpt");
    run.typed("Size=10");
    run.typed("BrushLarger");
    CHECK(run.promptLine().find("Size=12.5") != std::string::npos);
    run.typed("BrushSmaller");
    CHECK(run.promptLine().find("Size=10 ") != std::string::npos);
    run.input(dn::Input::escape());
}

// Row 3: Smooth on a spike: rounder and lower.
TEST(terrain_3_smooth_spike)
{
    dn::Terrain t = dn::flatTerrain(0, 0, *dn::terrainGrid(40, 40, 1), 0);
    t.at(20, 20) = 10;
    dn::BrushSettings s;
    s.kind = dn::TerrainBrush::Smooth;
    s.radius = 5, s.strength = 0.5, s.falloff = 0.3;
    const auto r = dn::sculptDab(t, s, 20, 20, 0, false);
    CHECK(!r.empty());
    CHECK(t.at(20, 20) < 10 && t.at(20, 20) > 0);
    CHECK(t.at(21, 20) > 0 && t.at(20, 21) > 0 && t.at(21, 21) > 0);  // the neighbours rose: rounder
    CHECK(t.at(21, 20) < t.at(20, 20));
    const double peak = t.at(20, 20);
    dn::sculptDab(t, s, 20, 20, 0, false);
    CHECK(t.at(20, 20) < peak);  // again: lower still
    // Through the command too.
    dn::Document doc;
    const dn::ObjectId id = addTerrain(doc, 40, [](double x, double y) { return x == 20 && y == 20 ? 10.0 : 0.0; });
    dn::CommandRunner run(doc);
    brushDrag(run, doc, id, "TerrainSculpt", {"Brush=Smooth", "Size=5", "Strength=1"}, {{20, 20}, {20.2, 20}});
    run.input(dn::Input::enter());
    const auto after = terrainIn(doc, id);
    CHECK(after && after->at(20, 20) < 5 && after->at(21, 20) > 0);
}

// Row 4: Flatten pressed on a slope and dragged: the ground dragged over goes to the height where it was pressed.
TEST(terrain_4_flatten_to_press_height)
{
    dn::Document doc;
    const dn::ObjectId id = addTerrain(doc, 100, [](double x, double) { return 0.2 * x; });
    dn::CommandRunner run(doc);
    brushDrag(run, doc, id, "TerrainSculpt", {"Brush=Flatten", "Size=6", "Strength=1", "Falloff=0.5"},
              {{30, 50}, {40, 50}, {50, 50}, {60, 50}});
    run.input(dn::Input::enter());
    const auto t = terrainIn(doc, id);
    CHECK(t.has_value());
    if (t) {
        bool flat = true;
        for (int x = 30; x <= 60; ++x) flat = flat && std::abs(t->at(x, 50) - 6.0) < 1e-4;
        CHECK(flat);
        CHECK(std::abs(t->at(80, 50) - 16.0) < 1e-6);  // beyond the stroke: as it was
    }
}

// Row 5: five contours at 0, 2, 4, 6, 8 m -> a terrain through each (within half a cell).
TEST(terrain_5_from_contours)
{
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    const double radii[] = {40, 32, 24, 16, 8};
    for (int k = 0; k < 5; ++k) {
        ON_Circle c(ON_Plane(P(50, 50, 2.0 * k), ON_3dVector::ZAxis), radii[k]);
        ON_NurbsCurve nc;
        c.GetNurbForm(nc);
        ids.push_back(doc.add(nc));
    }
    doc.setSelection(ids);
    dn::CommandRunner run(doc);
    run.typed("TerrainFromContours");
    run.typed("Resolution=1");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == 6);
    const auto t = dn::terrainOf(*doc.objects().back().geometry);
    CHECK(t.has_value());
    if (t) {
        // Over the contours' extent, nothing beyond.
        CHECK(std::abs(t->x0 - 10) < 0.05 && std::abs(t->width() - 80) < 0.05 && std::abs(t->length() - 80) < 0.05);
        double worst = 0;
        for (int k = 0; k < 5; ++k)
            for (int s = 0; s < 48; ++s) {
                const double a = 2 * ON_PI * s / 48;
                const double x = 50 + radii[k] * std::cos(a), y = 50 + radii[k] * std::sin(a);
                worst = std::max(worst, std::abs(t->heightAt(x, y) - 2.0 * k));
            }
        CHECK(worst < 0.5);
        CHECK(std::abs(t->heightAt(50, 50) - 8) < 0.5);  // inside the top contour
    }
}

// Row 6: a 256 x 256 grey picture, 0-50 m: white is 50 m, black 0 m.
TEST(terrain_6_from_heightmap)
{
    dn::GrayImage img;
    img.width = img.height = 256;
    img.values.resize(256 * 256);
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x) img.values[size_t(y) * 256 + size_t(x)] = x < 128 ? 0.f : (y < 128 ? 1.f : 0.5f);
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.setImageReader({}, [&](const std::string&) -> std::optional<dn::GrayImage> { return img; });
    run.start("TerrainFromHeightmap", "test.png");
    run.typed("Low=0");
    run.typed("High=50");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 1);
    const auto t = terrainIn(doc, onlyObject(doc));
    CHECK(t && t->nx == 256 && t->ny == 256);
    if (t) {
        // Picture row 0 is the far edge (largest y).
        CHECK(t->at(200, 255) == 50);   // white (top right of the picture)
        CHECK(t->at(10, 100) == 0);     // black
        CHECK(std::abs(t->at(200, 10) - 25) < 1e-9);  // grey, half way
        CHECK(t->lowest() == 0 && t->highest() == 50);
    }
}

// Row 7: TerrainFlatten with a closed rectangle at 10 m: all 10 m inside, meeting the ground at 30 degrees outside.
TEST(terrain_7_flatten_to_curve)
{
    dn::Document doc;
    const dn::ObjectId id = addTerrain(doc, 100, [](double x, double) { return 0.15 * x; });
    ON_Polyline rect;
    for (const auto& p : {P(40, 40, 10), P(60, 40, 10), P(60, 60, 10), P(40, 60, 10), P(40, 40, 10)}) rect.Append(p);
    const dn::ObjectId curve = doc.add(ON_PolylineCurve(rect));
    dn::CommandRunner run(doc);
    doc.setSelection({id});
    run.typed("TerrainFlatten");
    run.typed("Width=0");
    run.typed("Slope=30");
    CHECK(run.active() && run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(curve, P(40, 50, 10)));
    CHECK(!run.active());
    const auto t = terrainIn(doc, id);
    CHECK(t.has_value());
    if (!t) return;
    const double tan30 = std::tan(30 * ON_PI / 180);
    bool inside = true, slope = true, kept = true;
    for (int j = 0; j < t->ny; ++j)
        for (int i = 0; i < t->nx; ++i) {
            const double x = i, y = j, z = t->at(i, j), was = 0.15 * x;
            const double dx = std::max({40 - x, 0.0, x - 60}), dy = std::max({40 - y, 0.0, y - 60});
            const double d = std::hypot(dx, dy);
            // (Heights are kept as the mesh's points: single precision.)
            if (d == 0) inside = inside && std::abs(z - 10) < 1e-9;
            else {
                slope = slope && std::abs(z - 10) <= d * tan30 + 1e-5;  // never steeper than 30 degrees from the edge
                // Only pulled as far as needed: either the old ground or exactly on the 30 degree slope.
                kept = kept && (std::abs(z - was) < 1e-5 || std::abs(std::abs(z - 10) - d * tan30) < 1e-5);
            }
        }
    CHECK(inside);
    CHECK(slope);
    CHECK(kept);
    CHECK(std::abs(t->at(35, 50) - (10 - 5 * tan30)) < 1e-6);  // the old ground (5.25) was too low there
    CHECK(std::abs(t->at(95, 50) - 0.15 * 95) < 1e-5);          // far away: untouched
    CHECK(doc.undoName() == "TerrainFlatten");
    // An open curve with a Width: a road at the curve's height.
    ON_Polyline road;
    road.Append(P(10, 10, 3));
    road.Append(P(10, 90, 3));
    const dn::ObjectId roadId = doc.add(ON_PolylineCurve(road));
    doc.setSelection({id});
    run.typed("TerrainFlatten");
    run.typed("Width=4");
    run.typed("Transition=Blend");
    run.typed("Blend=6");
    run.input(dn::Input::pickedCurve(roadId, P(10, 50, 3)));
    const auto r = terrainIn(doc, id);
    CHECK(r && std::abs(r->at(10, 30) - 3) < 1e-9 && std::abs(r->at(12, 30) - 3) < 1e-9);
    CHECK(r && std::abs(r->at(30, 30) - 0.15 * 30) < 1e-5);
    run.typed("TerrainFlatten");  // put the remembered settings back
    run.typed("Width=0");
    run.typed("Slope=30");
    run.input(dn::Input::escape());
}

// Row 8: TerrainPaint a patch of road grey: only the cells brushed change colour; kept through saving and opening.
TEST(terrain_8_paint_saved)
{
    dn::Document doc;
    const dn::ObjectId id = addTerrain(doc, 40, [](double, double) { return 0.0; });
    dn::CommandRunner run(doc);
    brushDrag(run, doc, id, "TerrainPaint", {"Color=Road", "Size=3"}, {{20, 20}, {21, 20}});
    run.input(dn::Input::enter());
    const auto t = terrainIn(doc, id);
    CHECK(t && !t->paint.empty() && t->palette.size() == 1);
    if (!t || t->paint.empty()) return;
    const ON_Color road = dn::terrainPaintColours()[2].colour;
    CHECK(t->palette[0] == road);
    int painted = 0;
    bool right = true;
    for (int cj = 0; cj < t->ny - 1; ++cj)
        for (int ci = 0; ci < t->nx - 1; ++ci) {
            const double cx = ci + 0.5, cy = cj + 0.5;
            // Within the brush of some dab between (20, 20) and (21, 20).
            const double d = cx < 20 ? std::hypot(cx - 20, cy - 20) : cx > 21 ? std::hypot(cx - 21, cy - 20) : std::abs(cy - 20);
            const bool in = t->paintAt(ci, cj) != 0;
            painted += in;
            if (d < 2.9 && !in) right = false;
            if (d > 3.01 && in) right = false;
        }
    CHECK(right && painted > 20 && painted < 60);
    CHECK(doc.undoName() == "TerrainPaint");
    // Drawn as a piece a colour (and the rest).
    CHECK(dn::terrainColourPieces(doc.find(id)->geometry).size() == 2);
    // Saved and opened again.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_terrain.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    const auto t2 = again.objects().size() == 1 ? dn::terrainOf(*again.objects()[0].geometry) : std::nullopt;
    CHECK(t2 && t2->paint == t->paint && t2->palette.size() == 1 && t2->palette[0] == road);
    // Shift wipes it off.
    run.setHeldKeys([] { return unsigned(dn::CommandContext::HeldShift); });
    brushDrag(run, doc, id, "TerrainPaint", {"Size=10"}, {{20, 20}, {21, 20}});
    run.input(dn::Input::enter());
    run.setHeldKeys({});
    const auto t3 = terrainIn(doc, id);
    CHECK(t3 && std::all_of(t3->paint.begin(), t3->paint.end(), [](std::uint8_t v) { return v == 0; }));
    run.typed("TerrainPaint");
    run.typed("Color=Grass");
    run.input(dn::Input::escape());
}

// Row 9: sculpting a 500,000-cell terrain: each move of the drag (the brush, the object replaced, its display mesh and
// outline made again) under 30 ms.
TEST(terrain_9_sculpt_500k_cells_fast)
{
    dn::Document doc;
    const dn::ObjectId id = addTerrain(doc, 707, [](double x, double y) { return 0.01 * x + 0.02 * y; });  // 499,849 cells
    dn::CommandRunner run(doc);
    doc.setSelection({id});
    run.typed("TerrainSculpt");
    run.typed("Brush=Raise");
    run.typed("Size=15");
    run.input(drag(0, 300, 300));
    using clock = std::chrono::steady_clock;
    double worst = 0, total = 0;
    const int moves = 30;
    for (int k = 1; k <= moves; ++k) {
        const auto a = clock::now();
        run.input(drag(1, 300 + 2.0 * k, 300 + 1.0 * k));
        const auto a1 = clock::now();
        const dn::Object* o = doc.find(id);
        const auto mesh = dn::cachedMesh(o->geometry);    // what the viewport shades
        const auto a2 = clock::now();
        const auto wire = dn::cachedOutline(o->geometry);  // and its outline
        const double ms = std::chrono::duration<double, std::milli>(clock::now() - a).count();
        if (k == 3)
            std::printf("  input %.1f, display mesh %.1f, outline %.1f ms\n", std::chrono::duration<double, std::milli>(a1 - a).count(),
                        std::chrono::duration<double, std::milli>(a2 - a1).count(), std::chrono::duration<double, std::milli>(clock::now() - a2).count());
        CHECK(mesh && wire);
        worst = std::max(worst, ms), total += ms;
    }
    run.input(drag(2, 360, 330));
    run.input(dn::Input::enter());
    std::printf("  terrain sculpt 500k cells: %.1f ms a move on average, %.1f ms at worst\n", total / moves, worst);
    CHECK(total / moves < 30);
    const auto t = terrainIn(doc, id);
    CHECK(t && t->heightAt(330, 315) > 0.01 * 330 + 0.02 * 315 + 0.1);
    CHECK(doc.undoName() == "TerrainSculpt");
}

// Row 10: saved, the file holds a plain mesh (what Rhino opens): no DNURBS-only object, only user text on it.
TEST(terrain_10_plain_mesh_in_file)
{
    dn::Document doc;
    addTerrain(doc, 20, [](double x, double y) { return std::sin(x / 3) + y / 10; });
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_terrain_plain.3dm").string();
    CHECK(dn::write3dm(doc, path));
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int meshes = 0, others = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const ON_Geometry* g = mg ? mg->Geometry(nullptr) : nullptr;
        const auto* m = ON_Mesh::Cast(g);
        if (m && m->IsValid() && m->VertexCount() == 21 * 21 && m->QuadCount() == 400) ++meshes;
        else ++others;
        ON_wString mark;
        CHECK(g && g->GetUserString(L"dnurbs.terrain", mark) && !mark.IsEmpty());
    }
    CHECK(meshes == 1 && others == 0);
    // TerrainToMesh: a plain mesh without the mark.
    dn::CommandRunner run(doc);
    doc.setSelection({doc.objects()[0].id});
    run.typed("TerrainToMesh");
    CHECK(!run.active() && !dn::isTerrain(*doc.objects()[0].geometry) && ON_Mesh::Cast(doc.objects()[0].geometry.get()));
}

// More: from points over their extent; the mouse ray's hit; the grid's limit.
TEST(terrain_more_points_hit_limits)
{
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    for (const auto& p : {P(0, 0, 1), P(30, 0, 2), P(30, 20, 4), P(0, 20, 3), P(15, 10, 6)}) ids.push_back(doc.add(ON_Point(p)));
    doc.setSelection(ids);
    dn::CommandRunner run(doc);
    run.typed("TerrainFromPoints");
    run.typed("Resolution=1");
    run.input(dn::Input::enter());
    const auto t = dn::terrainOf(*doc.objects().back().geometry);
    CHECK(t && t->nx == 31 && t->ny == 21);
    CHECK(t && std::abs(t->heightAt(15, 10) - 6) < 1e-3 && std::abs(t->heightAt(30, 20) - 4) < 1e-3);
    if (t) {
        const auto hit = t->hit(ON_Line(P(15, 10, 100), P(15, 10, 0)));
        CHECK(hit && std::abs(hit->z - 6) < 1e-3);
        const auto slant = t->hit(ON_Line(P(-20, 10, 30), P(15, 10, 6)));
        CHECK(slant && slant->DistanceTo(P(15, 10, 6)) < 1e-3);
        CHECK(!t->hit(ON_Line(P(100, 100, 10), P(200, 100, 10))));
    }
    std::string why;
    CHECK(!dn::terrainGrid(2000, 2000, 1, &why) && why.find("Resolution") != std::string::npos);
    CHECK(dn::terrainGrid(1000, 1000, 1).has_value());
    CHECK(dn::brushWeight(0, 10, 0.5) == 1 && dn::brushWeight(10, 10, 0.5) == 0 && dn::brushWeight(7.5, 10, 0.5) > 0.4);
}

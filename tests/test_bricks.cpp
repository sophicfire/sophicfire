// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Bricks (docs/commands/bricks.md, batch 23): the layout is valid (every cell covered once, no overlaps, one colour a
// brick, standard sizes), staggering joins the layers up, cells come out of meshes with their colours, the solids are
// closed, the parts list adds up, and the three commands work (one undo step, layers, parts, steps).
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>
#include <set>
#include <string>
#include <vector>

#include "core/Bricks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/QuadRemesh.h"
#include "testing.h"

namespace {

// A ball of cells, radius r (cells), the top half colour 1, the bottom colour 0.
dn::BrickGrid ball(int r)
{
    const int n = 2 * r + 1;
    dn::BrickGrid g(n, n, n);
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const double x = i - r, y = j - r, z = k - r;
                if (x * x + y * y + z * z <= r * r + 0.5) g.set(i, j, k, k > r ? 1 : 0);
            }
    return g;
}

// A straight wall one colour: `len` long, 2 deep, `h` high.
dn::BrickGrid wall(int len, int h)
{
    dn::BrickGrid g(len, 2, h);
    for (auto& c : g.cells) c = 0;
    return g;
}

std::string userString(const dn::Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

TEST(bricks_layout_valid_ball)
{
    const dn::BrickGrid g = ball(7);
    for (int iterations : {0, 400}) {
        dn::BrickLayoutSettings s;
        s.iterations = iterations;
        const auto bricks = dn::layoutBricks(g, s);
        CHECK(!bricks.empty());
        const std::string why = dn::checkLayout(g, bricks);
        CHECK(why.empty());
        if (!why.empty()) std::printf("  layout: %s\n", why.c_str());
        // Every cell covered: the bricks' studs add up to the cells.
        size_t studs = 0;
        for (const auto& b : bricks) studs += size_t(b.w * b.d);
        CHECK(studs == g.filled());
        // Large bricks used, not only 1x1.
        CHECK(bricks.size() < g.filled() / 2);
    }
}

TEST(bricks_check_layout_finds_faults)
{
    dn::BrickGrid g = wall(4, 1);
    std::vector<dn::Brick> ok = {{0, 0, 0, 4, 2, 0}};
    CHECK(dn::checkLayout(g, ok).empty());
    std::vector<dn::Brick> overlap = {{0, 0, 0, 4, 2, 0}, {0, 0, 0, 1, 1, 0}};
    CHECK(!dn::checkLayout(g, overlap).empty());
    std::vector<dn::Brick> missing = {{0, 0, 0, 2, 2, 0}};
    CHECK(!dn::checkLayout(g, missing).empty());
    std::vector<dn::Brick> odd = {{0, 0, 0, 3, 2, 0}, {3, 0, 0, 1, 2, 0}};  // 2x3 is a standard size
    CHECK(dn::checkLayout(g, odd).empty());
    std::vector<dn::Brick> squares = {{0, 0, 0, 2, 2, 0}, {2, 0, 0, 2, 2, 0}};
    CHECK(dn::checkLayout(g, squares).empty());
    dn::BrickGrid five = wall(5, 1);
    std::vector<dn::Brick> notStandard = {{0, 0, 0, 5, 1, 0}, {0, 1, 0, 5, 1, 0}};  // 1x5 is not a standard size
    CHECK(!dn::checkLayout(five, notStandard).empty());
    std::vector<dn::Brick> fiveLong = {{0, 0, 0, 4, 1, 0}, {0, 1, 0, 4, 1, 0}};
    CHECK(dn::checkLayout(g, fiveLong).empty());
    g.set(3, 1, 0, 1);  // one cell another colour
    CHECK(!dn::checkLayout(g, ok).empty());
}

TEST(bricks_stagger_joins_the_wall)
{
    const dn::BrickGrid g = wall(16, 6);
    dn::BrickLayoutSettings plain;
    plain.stagger = false;
    plain.iterations = 0;
    const auto straight = dn::layoutBricks(g, plain);
    CHECK(dn::checkLayout(g, straight).empty());
    const auto s0 = dn::brickStability(g, straight);
    dn::BrickLayoutSettings stag;
    stag.iterations = 0;
    const auto greedy = dn::layoutBricks(g, stag);
    CHECK(dn::checkLayout(g, greedy).empty());
    const auto s1 = dn::brickStability(g, greedy);
    stag.iterations = 500;
    const auto improved = dn::layoutBricks(g, stag);
    CHECK(dn::checkLayout(g, improved).empty());
    const auto s2 = dn::brickStability(g, improved);
    std::printf("  wall: straight %d pieces %zu links; staggered %d pieces %zu links; improved %d pieces %zu links %d weak\n", s0.parts,
                s0.links, s1.parts, s1.links, s2.parts, s2.links, s2.weak);
    // Joints carried straight up: two separate columns. Staggered: one piece, more links.
    CHECK(s0.parts == 2);
    CHECK(s1.parts == 1);
    CHECK(s1.links > s0.links);
    CHECK(s2.parts == 1);
    CHECK(dn::brickLayoutCost(s2, improved.size()) <= dn::brickLayoutCost(s1, greedy.size()));
}

TEST(bricks_improvement_pass_never_worse)
{
    const dn::BrickGrid g = ball(6);
    dn::BrickLayoutSettings s;
    s.iterations = 0;
    const auto greedy = dn::layoutBricks(g, s);
    s.iterations = 800;
    const auto better = dn::layoutBricks(g, s);
    CHECK(dn::checkLayout(g, better).empty());
    const auto a = dn::brickStability(g, greedy), b = dn::brickStability(g, better);
    std::printf("  ball: greedy %d pieces %d weak %zu links %zu bricks; improved %d pieces %d weak %zu links %zu bricks\n", a.parts, a.weak,
                a.links, greedy.size(), b.parts, b.weak, b.links, better.size());
    CHECK(dn::brickLayoutCost(b, better.size()) <= dn::brickLayoutCost(a, greedy.size()));
    CHECK(b.parts <= a.parts);
    CHECK(b.parts == 1 && b.weak < a.weak);  // loose cells at the equator joined in; fewer weak spots
}

TEST(bricks_floating_and_weak_found)
{
    // A tower of 1x1 cells on a 2x2 base, and a cell floating above, apart.
    dn::BrickGrid g(4, 4, 4);
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) g.set(i, j, 0, 0);
    g.set(0, 0, 1, 0);
    g.set(0, 0, 2, 0);
    g.set(3, 3, 3, 0);
    const auto bricks = dn::layoutBricks(g);
    CHECK(dn::checkLayout(g, bricks).empty());
    const auto s = dn::brickStability(g, bricks);
    CHECK(s.parts == 2);
    CHECK(s.floating == 1);
    CHECK(s.floatingBricks.size() == 1);
    CHECK(s.weak == 2);  // the base to the first 1x1, the first 1x1 to the second
}

TEST(bricks_cells_from_a_sphere)
{
    // A ball 80 mm across in bricks (8 mm across, 9.6 mm up): about its volume, solid, its colour snapped.
    ON_Brep* b = ON_BrepSphere(ON_Sphere(ON_3dPoint(5, 3, 40), 40));
    const ON_Mesh m = dn::meshForRemesh(*b);
    delete b;
    dn::BrickPlacement place;
    place.pitch = 8;
    place.layer = 9.6;
    std::string why;
    const auto& pal = dn::standardBrickColours();
    const dn::BrickGrid g = dn::bricksFromMeshes({{&m, ON_Color(200, 20, 20)}}, pal, place, &why);
    CHECK(why.empty());
    CHECK(g.nx >= 9 && g.nx <= 11 && g.ny >= 9 && g.ny <= 11 && g.nz >= 8 && g.nz <= 9);
    const double vol = double(g.filled()) * 8 * 8 * 9.6, sphere = 4.0 / 3.0 * ON_PI * 40 * 40 * 40;
    std::printf("  sphere: %d x %d x %d cells, %zu filled, volume %.0f of %.0f\n", g.nx, g.ny, g.nz, g.filled(), vol, sphere);
    CHECK(std::abs(vol - sphere) / sphere < 0.15);
    // Standing on its lowest point; one colour, the red.
    CHECK(std::abs(place.origin.z - 0) < 1e-6);
    int red = -1;
    for (size_t i = 0; i < pal.size(); ++i)
        if (pal[i].name == "Red") red = int(i);
    std::set<int> colours;
    for (auto c : g.cells)
        if (c >= 0) colours.insert(c);
    CHECK(colours.size() == 1 && *colours.begin() == red);
    // Solid: the middle is filled.
    CHECK(g.at(g.nx / 2, g.ny / 2, g.nz / 2) >= 0);
}

TEST(bricks_cells_take_vertex_colours)
{
    // A box mesh 40 x 40 x 48 whose top vertices are blue and bottom ones yellow (dense enough to sample).
    ON_Mesh m;
    const int n = 10;
    auto vertex = [&](const ON_3dPoint& p) {
        const int i = m.VertexCount();
        m.SetVertex(i, p);
        m.m_C.Append(p.z > 24 ? ON_Color(10, 85, 190) : ON_Color(245, 205, 50));
        return i;
    };
    // Six faces, each an n x n grid of quads (outward).
    const ON_3dPoint o(0, 0, 0);
    const ON_3dVector X(40, 0, 0), Y(0, 40, 0), Z(0, 0, 48);
    const std::vector<std::array<ON_3dVector, 3>> sides = {
        {ON_3dVector(0, 0, 0), Y, X}, {Z, X, Y}, {ON_3dVector(0, 0, 0), X, Z}, {Y, Z, X}, {ON_3dVector(0, 0, 0), Z, Y}, {X, Y, Z}};
    for (const auto& s : sides) {
        std::vector<int> idx;
        for (int b = 0; b <= n; ++b)
            for (int a = 0; a <= n; ++a) idx.push_back(vertex(o + s[0] + s[1] * (double(a) / n) + s[2] * (double(b) / n)));
        for (int b = 0; b < n; ++b)
            for (int a = 0; a < n; ++a)
                m.SetQuad(m.FaceCount(), idx[size_t(b * (n + 1) + a)], idx[size_t(b * (n + 1) + a + 1)], idx[size_t((b + 1) * (n + 1) + a + 1)],
                          idx[size_t((b + 1) * (n + 1) + a)]);
    }
    m.Compact();
    dn::BrickPlacement place;
    std::string why;
    const auto& pal = dn::standardBrickColours();
    const dn::BrickGrid g = dn::bricksFromMeshes({{&m, ON_Color(255, 255, 255)}}, pal, place, &why);
    CHECK(why.empty());
    CHECK(g.nx == 5 && g.ny == 5 && g.nz == 5);
    if (g.nz != 5) return;
    CHECK(pal[size_t(g.at(2, 2, 4))].name == "Blue");
    CHECK(pal[size_t(g.at(0, 0, 0))].name == "Yellow");
    CHECK(pal[size_t(g.at(2, 2, 0))].name == "Yellow");
}

TEST(bricks_solid_is_closed)
{
    const dn::BrickDims d;
    for (auto [w, l, plate] : {std::tuple{2, 4, false}, std::tuple{1, 1, true}, std::tuple{1, 3, false}}) {
        auto b = dn::brickSolid(w, l, plate, d, ON_3dPoint(16, 8, 9.6));
        CHECK(b && b->IsValid());
        CHECK(b && b->IsSolid());
        if (!b) continue;
        const double h = plate ? d.plateH : d.brickH;
        const double expect = (w * d.pitch - d.gap) * (l * d.pitch - d.gap) * h + w * l * ON_PI * d.studD * d.studD / 4 * d.studH;
        const auto mp = dn::brepVolume(*b);
        std::printf("  %dx%d %s: %d faces, volume %.2f of %.2f\n", w, l, plate ? "plate" : "brick", b->m_F.Count(), mp.value, expect);
        CHECK(std::abs(mp.value - expect) / expect < 0.01);
        const ON_BoundingBox box = b->BoundingBox();
        CHECK(std::abs(box.m_min.x - (16 + d.gap / 2)) < 1e-6 && std::abs(box.m_max.z - (9.6 + h + d.studH)) < 1e-6);
    }
    const ON_Mesh m = dn::brickMesh(2, 2, false, d, ON_3dPoint::Origin);
    CHECK(m.FaceCount() == 6 + 4 * 8 * 2);
}

TEST(bricks_parts_list)
{
    const auto& pal = dn::standardBrickColours();
    std::vector<dn::Brick> bricks = {{0, 0, 0, 4, 2, 2}, {0, 0, 1, 2, 4, 2}, {0, 0, 2, 1, 1, 0}, {0, 0, 3, 1, 1, 0}, {0, 0, 4, 1, 1, 2}};
    const auto parts = dn::countParts(bricks, pal, false);
    CHECK(parts.size() == 3);
    CHECK(parts[0].w == 2 && parts[0].d == 4 && parts[0].count == 2 && parts[0].colour == pal[2].name);
    int total = 0;
    for (const auto& p : parts) total += p.count;
    CHECK(total == 5);
    const auto back = dn::decodeParts(dn::encodeParts(parts));
    CHECK(back.size() == parts.size());
    for (size_t i = 0; i < back.size() && i < parts.size(); ++i)
        CHECK(back[i].w == parts[i].w && back[i].d == parts[i].d && back[i].count == parts[i].count && back[i].colour == parts[i].colour &&
              back[i].rgb == parts[i].rgb && back[i].plate == parts[i].plate);
    const std::string csv = dn::partsCsv(parts);
    CHECK(csv.rfind("Count,Size,Kind,Color,Hex\n", 0) == 0);
    CHECK(csv.find("2,2x4,Brick," + pal[2].name + ",") != std::string::npos);
    // Two-word names survive the user string.
    const auto two = dn::decodeParts(dn::encodeParts({{1, 2, true, "Dark Blue", ON_Color(15, 50, 95), 3}}));
    CHECK(two.size() == 1 && two[0].colour == "Dark Blue" && two[0].plate && two[0].count == 3);
}

TEST(bricks_commands_build_parts_steps_undo)
{
    dn::Document doc;  // millimetres
    dn::CommandRunner run(doc);
    ON_Brep* b = ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 30), 30));
    const dn::ObjectId sid = doc.add(*b);
    delete b;
    doc.setSelection({sid});
    const size_t objectsBefore = doc.objects().size(), layersBefore = doc.layers().size(), undoBefore = doc.undoCount();
    run.typed("Bricks");
    CHECK(run.active());  // the layout shown, waiting for Enter
    for (const char* t : {"Mode=Bricks", "Studs=Model", "Units=Real", "Palette=All", "Iterations=200", "Output=Solid", "DeleteInput=No"}) run.typed(t);
    run.input(dn::Input::enter());
    CHECK(!run.active());
    std::vector<const dn::Object*> bricks;
    for (const auto& o : doc.objects())
        if (!userString(o, dn::kBrickPartsKey).empty()) bricks.push_back(&o);
    CHECK(bricks.size() > 20);
    CHECK(doc.objects().size() == objectsBefore + bricks.size());
    // On Bricks::Layer NN, one group, closed solids, steps from 1 up.
    std::set<int> steps;
    std::set<std::string> layerNames;
    for (const auto* o : bricks) {
        steps.insert(std::atoi(userString(*o, dn::kBrickStepKey).c_str()));
        const auto& l = doc.layers()[size_t(o->layer)];
        CHECK(l.parent >= 0 && doc.layers()[size_t(l.parent)].name == "Bricks");
        layerNames.insert(l.name);
        const auto* brep = ON_Brep::Cast(o->geometry.get());
        CHECK(brep && brep->IsSolid());
        CHECK(o->groups.size() == 1);
    }
    CHECK(*steps.begin() == 1 && steps.size() == layerNames.size() && layerNames.count("Layer 01"));
    // One undo step takes it all back.
    CHECK(doc.undoCount() == undoBefore + 1);
    // BricksParts: the counts add up to the bricks.
    std::string table;
    int rows = 0;
    run.setTableWindow([&](const std::string&, const std::vector<std::string>& cols, const std::vector<std::vector<std::string>>& r,
                           const std::string& csv) {
        CHECK(cols.size() == 5);
        rows = int(r.size());
        table = csv;
    });
    std::vector<dn::ObjectId> ids;
    for (const auto* o : bricks) ids.push_back(o->id);
    doc.setSelection(ids);
    run.typed("BricksParts");
    CHECK(!run.active());
    int total = 0;
    for (const auto& p : dn::decodeParts([&] {
             std::string all;
             for (const auto* o : bricks) all += userString(*o, dn::kBrickPartsKey) + ";";
             return all;
         }()))
        total += p.count;
    CHECK(total == int(bricks.size()));
    CHECK(rows >= 2 && table.rfind("Count,Size,Kind,Color,Hex\n", 0) == 0);
    // BricksSteps: step 1 shows the bottom layer, the rest hidden; Next fades the first.
    run.typed("BricksSteps");
    CHECK(run.active());
    size_t shown = 0, hidden = 0;
    for (const auto* o : bricks) (doc.isVisible(*o) ? shown : hidden) += 1;
    CHECK(shown > 0 && hidden > 0);
    run.typed("Next");
    size_t faded = 0;
    for (const auto* o : bricks) faded += doc.fadedForBlockEdit(*o) ? 1 : 0;
    CHECK(faded == shown);
    run.input(dn::Input::escape());
    CHECK(!run.active());
    for (const auto* o : bricks) CHECK(doc.isVisible(*o) && !doc.fadedForBlockEdit(*o));
    CHECK(doc.undoCount() == undoBefore + 1);  // the viewer made no undo step
    run.typed("Undo");
    CHECK(doc.objects().size() == objectsBefore);
    CHECK(doc.layers().size() == layersBefore);
}

TEST(bricks_command_plates_and_meshes)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_Brep* b = ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 1));
    const dn::ObjectId sid = doc.add(*b);
    delete b;
    doc.setSelection({sid});
    run.typed("Bricks");
    for (const char* t : {"Plates", "Studs=8", "Units=Real", "Output=Mesh", "Iterations=50", "DeleteInput=No"}) run.typed(t);
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    int meshes = 0, plates = 0, steps = 0;
    for (const auto& o : doc.objects()) {
        if (userString(o, dn::kBrickPartsKey).empty()) continue;
        ++meshes;
        CHECK(ON_Mesh::Cast(o.geometry.get()) != nullptr);
        for (const auto& p : dn::decodeParts(userString(o, dn::kBrickPartsKey))) plates += p.plate ? p.count : 0;
        steps = std::max(steps, std::atoi(userString(o, dn::kBrickStepKey).c_str()));
    }
    CHECK(meshes > 0 && plates > meshes);
    // 8 studs across a ball: about 8 * 8 / 3.2 = 20 plates high.
    CHECK(steps >= 18 && steps <= 22);
}

TEST(bricks_solid_block_is_one_piece)
{
    for (auto [nx, ny, nz] : {std::tuple{9, 10, 23}, std::tuple{10, 9, 12}, std::tuple{5, 3, 8}, std::tuple{11, 11, 6}}) {
        dn::BrickGrid g(nx, ny, nz);
        for (auto& c : g.cells) c = 0;
        for (int iterations : {0, 100}) {
            dn::BrickLayoutSettings s;
            s.iterations = iterations;
            const auto bricks = dn::layoutBricks(g, s);
            CHECK(dn::checkLayout(g, bricks).empty());
            const auto st = dn::brickStability(g, bricks);
            if (st.parts != 1) std::printf("  block %dx%dx%d it %d: %d pieces\n", nx, ny, nz, iterations, st.parts);
            CHECK(st.parts == 1);
        }
    }
}

TEST(bricks_random_shapes_always_valid)
{
    // Random lumps of three colours: whatever the shape, every cell is covered once by a standard brick of its colour.
    unsigned seed = 7;
    auto next = [&] { return (seed = seed * 1103515245u + 12345u) >> 16; };
    for (int t = 0; t < 12; ++t) {
        dn::BrickGrid g(3 + int(next() % 12), 3 + int(next() % 12), 2 + int(next() % 8));
        for (auto& c : g.cells) c = std::int16_t(next() % 4 == 0 ? -1 : int(next() % 3));
        dn::BrickLayoutSettings s;
        s.iterations = 150;
        s.seed = unsigned(t);
        const auto bricks = dn::layoutBricks(g, s);
        const std::string why = dn::checkLayout(g, bricks);
        if (!why.empty()) std::printf("  random %d: %s\n", t, why.c_str());
        CHECK(why.empty());
    }
}

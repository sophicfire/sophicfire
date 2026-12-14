// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Voxel objects (docs/commands/voxel.md, section 5): one test per acceptance row, and a few more.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Import.h"
#include "core/Meshing.h"
#include "core/Voxel.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A click in VoxelEdit: the mouse ray from `from` to `to`, a press and a release (`right`: the right button).
void click(dn::CommandRunner& run, const ON_3dPoint& from, const ON_3dPoint& to, bool right = false)
{
    run.setCursorRay(ON_Line(from, to), {});
    for (int phase : {0, 2}) {
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = phase;
        in.point = to;
        if (right) in.text = "right";
        run.input(in);
    }
}
// Straight down onto the middle of column (i, j) of 1-unit cells.
void clickDown(dn::CommandRunner& run, int i, int j, bool right = false)
{
    click(run, P(i + 0.5, j + 0.5, 100), P(i + 0.5, j + 0.5, 0), right);
}

std::optional<dn::VoxelGrid> voxelsIn(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o && o->geometry ? dn::voxelOf(*o->geometry) : std::nullopt;
}

std::vector<dn::ObjectId> voxelObjects(const dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    for (const auto& o : doc.objects())
        if (o.geometry && dn::isVoxel(*o.geometry)) ids.push_back(o.id);
    return ids;
}

// A single-colour 3 x 3 x 3 voxel object at the origin, added to the document.
dn::ObjectId addCube(dn::Document& doc, int n = 3, double cell = 1)
{
    dn::VoxelGrid g;
    g.toWorld = ON_Xform::DiagonalTransformation(cell);
    const auto c = g.colourIndex(ON_Color(200, 100, 50));
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) g.set(i, j, k, c);
    return doc.add(dn::voxelObjectMesh(g));
}

double meshVolume(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        auto tri = [&](int a, int b, int c) {
            const ON_3dPoint p = m.Vertex(a), q = m.Vertex(b), r = m.Vertex(c);
            v += ON_DotProduct(ON_3dVector(p), ON_CrossProduct(ON_3dVector(q), ON_3dVector(r))) / 6;
        };
        tri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.IsQuad()) tri(F.vi[0], F.vi[2], F.vi[3]);
    }
    return v;
}

// The cube of rows 1 to 3, built with VoxelEdit (27 clicks: the plate for the bottom layer, then on top twice).
dn::ObjectId buildCubeByClicks(dn::Document& doc, dn::CommandRunner& run)
{
    run.typed("VoxelEdit");
    run.typed("CellSize=1");
    run.typed("Mode=Place");
    run.typed("Color=#c86432");
    run.input(dn::Input::enter());  // nothing selected: a new object
    for (int layer = 0; layer < 3; ++layer)
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) clickDown(run, i, j);
    run.input(dn::Input::enter());
    const auto ids = voxelObjects(doc);
    return ids.size() == 1 ? ids[0] : 0;
}

}  // namespace

// Row 1: VoxelEdit places a 3 x 3 x 3 on the base plate: 27 blocks; one Undo takes one away.
TEST(voxel_1_edit_place_cube_undo_one)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const size_t steps = doc.undoNames().size();
    const dn::ObjectId id = buildCubeByClicks(doc, run);
    CHECK(!run.active());
    CHECK(id != 0);
    const auto g = voxelsIn(doc, id);
    CHECK(g && g->size() == 27);
    int lo[3], hi[3];
    CHECK(g && g->bounds(lo, hi) && lo[0] == 0 && lo[1] == 0 && lo[2] == 0 && hi[0] == 2 && hi[1] == 2 && hi[2] == 2);
    CHECK(g && g->palette.size() == 1 && g->palette[0] == ON_Color(200, 100, 50));
    // Each click its own step.
    CHECK(doc.undoNames().size() == steps + 27 && doc.undoName() == "VoxelEdit");
    CHECK(doc.undo());
    const auto u = voxelObjects(doc).empty() ? std::nullopt : voxelsIn(doc, voxelObjects(doc)[0]);
    CHECK(u && u->size() == 26 && !u->has(2, 2, 2));  // the last block placed (on top of the far corner) is gone
    // Every click undone: no object at all.
    while (doc.canUndo()) doc.undo();
    CHECK(voxelObjects(doc).empty());
}

// Right click removes; Remove and Paint modes; a Box fills a 3 x 3 x 2 at once (one step); Move shifts chosen blocks.
TEST(voxel_1b_edit_remove_paint_box_move)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = addCube(doc);
    doc.setSelection({id});
    run.typed("VoxelEdit");
    CHECK(run.active());
    // A right click on the top of column (0, 0) removes its top block.
    clickDown(run, 0, 0, true);
    CHECK(voxelsIn(doc, id)->size() == 26 && !voxelsIn(doc, id)->has(0, 0, 2));
    // Paint the top of column (1, 1).
    run.typed("Mode=Paint");
    run.typed("Color=0,0,255");
    clickDown(run, 1, 1);
    {
        const auto g = voxelsIn(doc, id);
        CHECK(g && g->colourOf(*g->at(1, 1, 2)) == ON_Color(0, 0, 255) && g->colourOf(*g->at(2, 2, 2)) == ON_Color(200, 100, 50));
    }
    // Remove mode: the top of column (2, 2).
    run.typed("Mode=Remove");
    clickDown(run, 2, 2);
    CHECK(voxelsIn(doc, id)->size() == 25);
    run.input(dn::Input::enter());
    CHECK(doc.undoName() == "VoxelEdit");
    // Box: on the plate from cell (5, 0) to (7, 2), two high: 18 blocks in one step.
    const size_t steps = doc.undoNames().size();
    doc.setSelection({id});
    run.typed("VoxelEdit");
    run.typed("Mode=Box");
    run.typed("BoxHeight=2");
    run.setCursorRay(ON_Line(P(5.5, 0.5, 100), P(5.5, 0.5, 0)), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = 0;
    run.input(in);
    run.setCursorRay(ON_Line(P(7.5, 2.5, 100), P(7.5, 2.5, 0)), {});
    in.part = 1;
    run.input(in);
    in.part = 2;
    run.input(in);
    CHECK(voxelsIn(doc, id)->size() == 25 + 18);
    CHECK(doc.undoNames().size() == steps + 1);
    // Move: choose the box's blocks (a drag over its top from (5, 0) to (7, 2), BoxHeight 2 deep), then drag one of them
    // 3 cells along y.
    run.typed("Mode=Move");
    run.setCursorRay(ON_Line(P(5.5, 0.5, 100), P(5.5, 0.5, 0)), {});
    in.part = 0;
    run.input(in);
    run.setCursorRay(ON_Line(P(7.5, 2.5, 100), P(7.5, 2.5, 0)), {});
    in.part = 1;
    run.input(in);
    in.part = 2;
    run.input(in);
    run.setCursorRay(ON_Line(P(6.5, 1.5, 100), P(6.5, 1.5, 0)), {});
    in.part = 0;
    run.input(in);
    run.setCursorRay(ON_Line(P(6.5, 4.5, 100), P(6.5, 4.5, 0)), {});
    in.part = 1;
    run.input(in);
    in.part = 2;
    run.input(in);
    run.input(dn::Input::enter());
    const auto g = voxelsIn(doc, id);
    CHECK(g && g->size() == 43 && g->has(5, 3, 0) && g->has(7, 5, 1) && !g->has(5, 0, 0) && !g->has(7, 2, 1));
}

// Row 2: VoxelHollow on the 3 x 3 x 3: 26 blocks (the middle one removed).
TEST(voxel_2_hollow)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = buildCubeByClicks(doc, run);
    doc.setSelection({id});
    run.typed("VoxelHollow");
    CHECK(!run.active());
    const auto g = voxelsIn(doc, id);
    CHECK(g && g->size() == 26 && !g->has(1, 1, 1));
    CHECK(doc.undoName() == "VoxelHollow");
    // Hollowing again finds nothing closed in.
    doc.setSelection({id});
    run.typed("VoxelHollow");
    CHECK(voxelsIn(doc, id)->size() == 26);
}

// Row 3: VoxelFill after hollowing: back to 27.
TEST(voxel_3_fill)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = buildCubeByClicks(doc, run);
    doc.setSelection({id});
    run.typed("VoxelHollow");
    doc.setSelection({id});
    run.typed("VoxelFill");
    CHECK(!run.active());
    const auto g = voxelsIn(doc, id);
    CHECK(g && g->size() == 27 && g->has(1, 1, 1));
    CHECK(doc.undoName() == "VoxelFill");
    // An open cup is not filled (its inside reaches the outside).
    dn::VoxelGrid cup;
    const auto c = cup.colourIndex(ON_Color::White);
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
                if (!(i == 1 && j == 1 && k > 0)) cup.set(i, j, k, c);
    CHECK(dn::voxelFill(cup, c) == 0 && cup.size() == 25);
}

// The polysurface is closed and valid, its faces planar.
bool closedSolid(const ON_Brep& b)
{
    ON_wString log;
    ON_TextLog tl(log);
    const bool valid = b.IsValid(&tl);
    if (!valid) std::printf("  brep not valid: %ls\n", static_cast<const wchar_t*>(log));
    return valid && b.IsSolid() && b.IsManifold();
}
double brepVolume(const ON_Brep& b)
{
    return meshVolume(dn::closedMesh(b, dn::MeshSettings()));  // planar faces: their mesh is exact
}

// Row 4 (as changed 2026-11-17: solids by default): VoxelToMesh Blocky of a single-colour 3 x 3 x 3: one closed solid of
// six planar faces; Output=Mesh: six quads, closed.
TEST(voxel_4_to_solid_blocky)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const dn::ObjectId id = addCube(doc);
    // The object's own mesh is the Blocky one (what Rhino sees).
    const auto* own = ON_Mesh::Cast(doc.find(id)->geometry.get());
    CHECK(own && own->FaceCount() == 6 && own->QuadCount() == 6 && own->IsClosed());
    doc.setSelection({id});
    run.typed("VoxelToMesh");
    CHECK(run.prompt().options.size() >= 2 && run.prompt().options[0].value == "Solid");  // the default
    run.typed("Style=Blocky");
    run.typed("ByColor=Objects");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == 2);
    {
        const dn::Object& made = doc.objects().back();
        const auto* b = ON_Brep::Cast(made.geometry.get());
        CHECK(b && b->m_F.Count() == 6 && closedSolid(*b));
        CHECK(b && std::abs(brepVolume(*b) - 27) < 1e-6);
        CHECK(made.color == ON_Color(200, 100, 50));
    }
    // Output=Mesh: the Blocky mesh as before.
    doc.setSelection({id});
    run.typed("VoxelToMesh");
    run.typed("Output=Mesh");
    run.input(dn::Input::enter());
    const auto* m = ON_Mesh::Cast(doc.objects().back().geometry.get());
    CHECK(m && !dn::isVoxel(*m) && m->FaceCount() == 6 && m->QuadCount() == 6 && m->IsClosed());
    CHECK(m && std::abs(meshVolume(*m) - 27) < 1e-6);
    run.typed("VoxelToMesh");
    run.typed("Output=Solid");
    run.input(dn::Input::escape());
    // Smooth is no longer a style.
    run.typed("VoxelToMesh");
    run.typed("Style=Smooth");
    // Batch 27B (docs/commands/mcp_ai_modeling.md): Style=Smooth is tried on Style's values, which come round again
    // without it.
    CHECK(said.find("Style cannot be Smooth.") != std::string::npos);
    run.input(dn::Input::escape());
    // Two colours by layers: Voxel::<colour> layers, a solid each.
    dn::VoxelGrid two;
    two.set(0, 0, 0, two.colourIndex(ON_Color(255, 0, 0)));
    two.set(1, 0, 0, two.colourIndex(ON_Color(0, 255, 0)));
    const dn::ObjectId tid = doc.add(dn::voxelObjectMesh(two));
    doc.setSelection({tid});
    run.typed("VoxelToMesh");
    run.typed("Output=Solid");
    run.typed("ByColor=Layers");
    run.input(dn::Input::enter());
    int voxelLayers = 0;
    for (const auto& l : doc.layers())
        if (l.parent >= 0 && doc.layers()[size_t(l.parent)].name == "Voxel" && (l.name == "#ff0000" || l.name == "#00ff00")) ++voxelLayers;
    CHECK(voxelLayers == 2);
    run.typed("VoxelToMesh");
    run.typed("ByColor=Objects");
    run.input(dn::Input::escape());
    // Blocky solids: one for each connected piece of one colour, each closed; merged faces split where neighbours meet.
    {
        const auto sols = dn::voxelBlockySolids(two);
        CHECK(sols.size() == 2);
        for (const auto& sol : sols) CHECK(sol.brep->m_F.Count() == 6 && closedSolid(*sol.brep));
        // An L of one colour: 8 faces (an L-shaped side merged as two rectangles each), closed, volume 3.
        dn::VoxelGrid ell;
        const auto c = ell.colourIndex(ON_Color::Black);
        ell.set(0, 0, 0, c), ell.set(1, 0, 0, c), ell.set(0, 1, 0, c);
        const auto l = dn::voxelBlockySolids(ell);
        CHECK(l.size() == 1 && closedSolid(*l[0].brep) && std::abs(brepVolume(*l[0].brep) - 3) < 1e-9);
        // Blocks touching only along an edge, joined through others: still closed (that edge doubled).
        dn::VoxelGrid diag;
        for (int k = 0; k < 2; ++k) diag.set(0, 0, k, c);
        diag.set(1, 0, 1, c), diag.set(1, 1, 1, c), diag.set(1, 1, 0, c);  // a ring through the top layer back down
        // (0,0,0) and (1,1,0) touch only along the edge x = 1, y = 1, z 0..1, with (1,0,0) and (0,1,0) empty.
        const auto d = dn::voxelBlockySolids(diag);
        CHECK(d.size() == 1 && closedSolid(*d[0].brep) && std::abs(brepVolume(*d[0].brep) - 5) < 1e-9);
        // A hollowed 5 x 5 x 5 (an inner cavity): one closed solid with an inner shell, volume 124.
        dn::VoxelGrid shell;
        for (int k = 0; k < 5; ++k)
            for (int j = 0; j < 5; ++j)
                for (int i = 0; i < 5; ++i)
                    if (!(i == 2 && j == 2 && k == 2)) shell.set(i, j, k, c);
        const auto sh = dn::voxelBlockySolids(shell);
        CHECK(sh.size() == 1 && closedSolid(*sh[0].brep) && std::abs(brepVolume(*sh[0].brep) - 124) < 1e-6);
        // Moved, turned, scaled and mirrored: still closed, facing out.
        dn::VoxelGrid placed = ell;
        placed.toWorld = ON_Xform::TranslationTransformation(5, 6, 7) * ON_Xform::DiagonalTransformation(-2, 2, 2);
        const auto pl = dn::voxelBlockySolids(placed);
        CHECK(pl.size() == 1 && closedSolid(*pl[0].brep) && std::abs(brepVolume(*pl[0].brep) - 24) < 1e-6);
    }
}

// Row 5 (as changed 2026-11-17): VoxelToMesh Style=Cubes of a 3 x 3 x 3: 27 closed boxes, grouped, each in its colour.
TEST(voxel_5_to_solid_cubes)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = addCube(doc);
    doc.setSelection({id});
    run.typed("VoxelToMesh");
    run.typed("Output=Solid");
    run.typed("ByColor=Objects");
    run.typed("Style=Cubes");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == 28);
    int boxes = 0;
    std::set<int> groups;
    for (const auto& o : doc.objects()) {
        const auto* b = ON_Brep::Cast(o.geometry.get());
        if (!b) continue;
        ++boxes;
        CHECK(b->m_F.Count() == 6 && closedSolid(*b) && std::abs(brepVolume(*b) - 1) < 1e-9);
        CHECK(o.color == ON_Color(200, 100, 50));
        CHECK(o.groups.size() == 1);
        if (!o.groups.empty()) groups.insert(o.groups[0].id);
    }
    CHECK(boxes == 27 && groups.size() == 1);
    CHECK(dn::voxelCubeSolids(*voxelsIn(doc, id)).size() == 27);
    // Many cubes are asked about first: Enter again goes on.
    dn::Document big;
    dn::CommandRunner bigRun(big);
    std::string bigSaid;
    bigRun.onMessage([&](const std::string& m) { bigSaid += m + "\n"; });
    const dn::ObjectId bid = addCube(big, 18);  // 5,832 blocks
    big.setSelection({bid});
    bigRun.typed("VoxelToMesh");
    bigRun.typed("Output=Solid");
    bigRun.typed("Style=Cubes");
    bigRun.input(dn::Input::enter());
    CHECK(bigRun.active() && big.objects().size() == 1);
    CHECK(bigSaid.find("Press Enter again") != std::string::npos);
    bigRun.input(dn::Input::enter());  // yes: made, grouped, left unselected
    CHECK(!bigRun.active() && big.objects().size() == 1 + 5832 && big.selected().empty());
    CHECK(bigSaid.find("Left unselected") != std::string::npos);
    bigRun.typed("VoxelToMesh");
    bigRun.typed("Style=Blocky");
    bigRun.input(dn::Input::escape());
}

// Row 6: VoxelFromImage of a round picture, Shape=Round: thick in the middle, thin at the edge; no more colours than Colors.
TEST(voxel_6_from_image_round)
{
    // 80 x 80, a white background, a disc of radius 34 shaded from red to yellow (many colours).
    dn::RgbaImage img;
    img.width = img.height = 80;
    img.pixels.assign(80 * 80, 0xffffffffu);
    for (int y = 0; y < 80; ++y)
        for (int x = 0; x < 80; ++x) {
            const double dx = x + 0.5 - 40, dy = y + 0.5 - 40;
            if (dx * dx + dy * dy > 34 * 34) continue;
            const unsigned g = unsigned(40 + 200 * x / 80);
            img.pixels[size_t(y) * 80 + size_t(x)] = 0xff000000u | (230u << 16) | (g << 8) | 30u;
        }
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.setColourImageReader([&](const std::string& path) -> std::optional<dn::RgbaImage> {
        if (path == "circle.png") return img;
        return std::nullopt;
    });
    run.typed("VoxelFromImage");
    run.input(dn::Input::typed("circle.png"));
    run.typed("Shape=Round");
    run.typed("Resolution=40");
    run.typed("Thickness=10");
    run.typed("Colors=5");
    run.typed("Centered=Yes");
    run.typed("CellSize=1");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto ids = voxelObjects(doc);
    CHECK(ids.size() == 1);
    const auto g = ids.empty() ? std::nullopt : voxelsIn(doc, ids[0]);
    CHECK(g && !g->empty());
    if (!g) return;
    CHECK(g->palette.size() >= 2 && g->palette.size() <= 5);
    std::set<std::uint16_t> used;
    for (const auto& [k, c] : g->cells) used.insert(c);
    CHECK(used.size() <= 5);
    // Thickness: blocks through (along y) in the middle column and near the rim.
    auto through = [&](int i, int k) {
        int n = 0;
        for (int j = -20; j <= 20; ++j) n += g->has(i, j, k) ? 1 : 0;
        return n;
    };
    int lo[3], hi[3];
    g->bounds(lo, hi);
    const int midK = (lo[2] + hi[2]) / 2;
    const int middle = through(0, midK), rim = through(hi[0], midK);
    CHECK(middle >= 9 && middle <= 11);  // the full thickness (centred: an odd count)
    CHECK(rim >= 1 && rim < middle / 2);
    // The background (white) left out; about a disc of 40 across.
    CHECK(hi[0] - lo[0] + 1 >= 32 && hi[0] - lo[0] + 1 <= 36);
    // Flat: everywhere the same; Relief: by brightness.
    dn::VoxelImageSettings s;
    s.shape = dn::VoxelImageShape::Flat;
    s.resolution = 40;
    s.thickness = 4;
    s.centered = false;
    const auto flat = dn::voxelsFromImage(img, s);
    int flo[3], fhi[3];
    flat.bounds(flo, fhi);
    CHECK(fhi[1] - flo[1] + 1 == 4);
    CHECK(dn::medianCut({ON_Color(0, 0, 0), ON_Color(255, 255, 255), ON_Color(250, 250, 250), ON_Color(5, 5, 5)}, 2).size() == 2);
    // Nothing but background: nothing made, said why.
    dn::RgbaImage blank;
    blank.width = blank.height = 10;
    blank.pixels.assign(100, 0xff336699u);
    std::string why;
    CHECK(dn::voxelsFromImage(blank, s, &why).empty() && !why.empty());
}

// Row 7: VoxelFromObjects of a sphere, CellSize=0.1: solid; its volume within 3 % of the sphere's.
TEST(voxel_7_from_objects_sphere)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_Brep* b = ON_BrepSphere(ON_Sphere(P(0.3, -0.2, 0.7), 1.0));
    const dn::ObjectId sid = doc.add(*b);
    delete b;
    CHECK(sid != 0);
    doc.setSelection({sid});
    run.typed("VoxelFromObjects");
    run.typed("CellSize=0.1");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto ids = voxelObjects(doc);
    CHECK(ids.size() == 1);
    const auto g = ids.empty() ? std::nullopt : voxelsIn(doc, ids[0]);
    CHECK(g && !g->empty());
    if (!g) return;
    const double vol = double(g->size()) * 0.001, sphere = 4.0 / 3.0 * ON_PI;
    CHECK(std::abs(vol - sphere) / sphere < 0.03);
    // Solid: the middle's cell is in; nothing hollow (filling adds nothing).
    const ON_3dPoint mid = g->toLocal(P(0.3, -0.2, 0.7));
    CHECK(g->has(int(std::floor(mid.x)), int(std::floor(mid.y)), int(std::floor(mid.z))));
    dn::VoxelGrid copy = *g;
    CHECK(dn::voxelFill(copy, 0) == 0);
    CHECK(std::abs(g->cellSize() - 0.1) < 1e-12);
    // Its colour (card 58E): an object with none of its own on the default black layer gives light grey blocks (black
    // ones read as a silhouette); a colour the user gave it is kept.
    CHECK(g->palette.size() == 1 && g->palette[0] == ON_Color(206, 206, 200));
    CHECK(doc.setObjectColor(sid, ON_Color(200, 40, 30)));
    doc.setSelection({sid});
    run.typed("VoxelFromObjects");
    run.typed("CellSize=0.5");
    run.input(dn::Input::enter());
    const auto more = voxelObjects(doc);
    const auto c = more.size() == 2 ? voxelsIn(doc, more[0] == ids[0] ? more[1] : more[0]) : std::nullopt;
    CHECK(c && c->palette.size() == 1 && c->palette[0] == ON_Color(200, 40, 30));
}

// Row 8: a DONG VOXEL project imported: the same blocks and colours.
TEST(voxel_8_import_dong_voxel_json)
{
    // As DONG VOXEL saves it (y up), three blocks in two colours and an unused palette colour.
    const std::string json = R"({
  "format": "dong-voxel",
  "version": 1,
  "created": "2026-03-02T10:00:00.000Z",
  "palette": [
    {"r": 230, "g": 57, "b": 70, "hex": "#e63946"},
    {"r": 69, "g": 123, "b": 157, "hex": "#457b9d"},
    {"r": 255, "g": 255, "b": 255, "hex": "#ffffff"}
  ],
  "gap": 0.06,
  "voxels": [
    {"x": 0, "y": 0, "z": 0, "r": 230, "g": 57, "b": 70, "hex": "#e63946"},
    {"x": 1, "y": 0, "z": 0, "r": 230, "g": 57, "b": 70, "hex": "#e63946"},
    {"x": 0, "y": 1, "z": -2, "r": 69, "g": 123, "b": 157, "hex": "#457b9d"},
    {"x": 0, "y": 0, "z": 0, "r": 1, "g": 2, "b": 3, "hex": "#010203"}
  ]
})";
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_dong_voxel.json").string();
    {
        std::ofstream f(path, std::ios::binary);
        f << json;
    }
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importFile(doc, path, ON_Xform::IdentityTransformation, ids, report));
    CHECK(ids.size() == 1);
    const auto g = ids.empty() ? std::nullopt : voxelsIn(doc, ids[0]);
    CHECK(g && g->size() == 3);  // the repeated place counted once
    if (!g) return;
    std::set<std::string> colours;
    for (const auto& [k, c] : g->cells) {
        const ON_Color col = g->colourOf(c);
        char buf[8];
        std::snprintf(buf, sizeof buf, "#%02x%02x%02x", col.Red(), col.Green(), col.Blue());
        colours.insert(buf);
    }
    CHECK(colours == std::set<std::string>({"#e63946", "#457b9d"}));
    CHECK(g->palette.size() == 3 && std::abs(g->gap - 0.06) < 1e-12);
    // Its y up is the model's z: the blue block one up, two towards the back (its -z is the model's +y).
    CHECK(g->has(0, 2, 1) && g->colourOf(*g->at(0, 2, 1)) == ON_Color(69, 123, 157));
    // Written back in its format and read again: the same.
    const auto again = dn::readDongVoxel(dn::writeDongVoxel(*g));
    CHECK(again && again->size() == 3 && again->has(0, 2, 1));
    // Not a project: refused, said why.
    std::string why;
    CHECK(!dn::readDongVoxel("{\"format\": \"other\", \"voxels\": []}", &why) && !why.empty());
    CHECK(!dn::readDongVoxel("{\"format\": ", &why));
    std::filesystem::remove(path);
}

// Row 9: saved and opened again: still voxels in DNURBS; a plain coloured mesh of the same shape to anything else.
// Moved, the cells go along.
TEST(voxel_9_save_open_and_move)
{
    dn::Document doc;
    const dn::ObjectId id = addCube(doc);
    // Moved 10 along x (as Move does: the geometry transformed).
    {
        const dn::Object* o = doc.find(id);
        std::unique_ptr<ON_Geometry> moved(o->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(10, 0, 0);
        moved->Transform(xf);
        CHECK(doc.replace(id, *moved, &xf));
    }
    const auto g = voxelsIn(doc, id);
    CHECK(g && g->size() == 27 && g->toModel(P(0, 0, 0)).DistanceTo(P(10, 0, 0)) < 1e-9);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_voxel.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    CHECK(again.objects().size() == 1);
    const auto g2 = again.objects().empty() ? std::nullopt : dn::voxelOf(*again.objects()[0].geometry);
    CHECK(g2 && g2->size() == 27 && g2->toModel(P(0, 0, 0)).DistanceTo(P(10, 0, 0)) < 1e-9 && g2->palette == g->palette);
    // What another program reads: the mesh (openNURBS on its own), coloured, the blocks' shape.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int meshes = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const auto* m = mg ? ON_Mesh::Cast(mg->Geometry(nullptr)) : nullptr;
        if (!m) continue;
        ++meshes;
        const ON_BoundingBox b = m->BoundingBox();
        CHECK(b.m_min.DistanceTo(P(10, 0, 0)) < 1e-6 && b.m_max.DistanceTo(P(13, 3, 3)) < 1e-6);
        CHECK(m->FaceCount() == 6 && m->HasVertexColors() && m->m_C[0] == ON_Color(200, 100, 50));
    }
    CHECK(meshes == 1);
    std::filesystem::remove(path);
    // Edited as a plain mesh (a vertex more), it is no longer taken for voxels.
    ON_Mesh plain(*ON_Mesh::Cast(doc.find(id)->geometry.get()));
    plain.SetVertex(plain.VertexCount(), P(0, 0, 0));
    CHECK(!dn::isVoxel(plain));
}

// Row 10: 100,000 blocks: the drawing made once (one mesh a colour), then nothing per frame; a quick check of the time.
// The frame time itself is checked in the app with --bench-orbit (docs/commands/voxel.md, section 6).
TEST(voxel_10_hundred_thousand_blocks)
{
    dn::VoxelGrid g;
    g.gap = 0.06;
    const std::uint16_t a = g.colourIndex(ON_Color(200, 80, 40)), b = g.colourIndex(ON_Color(40, 120, 200));
    // A 47 x 47 x 46 block with a checker of two colours on it: 101,614 blocks.
    for (int k = 0; k < 46; ++k)
        for (int j = 0; j < 47; ++j)
            for (int i = 0; i < 47; ++i) g.set(i, j, k, ((i / 4 + j / 4 + k / 4) & 1) ? a : b);
    CHECK(g.size() > 100000);
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    const ON_Mesh m = dn::voxelObjectMesh(g);
    const auto t1 = clock::now();
    auto geometry = std::make_shared<const ON_Mesh>(m);
    const auto pieces = dn::voxelDisplayPieces(geometry);
    const auto t2 = clock::now();
    const auto again = dn::voxelDisplayPieces(geometry);  // a frame: the cached pieces
    const auto t3 = clock::now();
    CHECK(pieces.size() == 2 && again.size() == 2 && again[0].second == pieces[0].second);
    size_t quads = 0;
    for (const auto& [c, dm] : pieces) quads += dm->faces.size();
    // Only the blocks showing are drawn (each whole, for the gap): far fewer than six faces a block.
    CHECK(quads < 6 * 20000);
    const double make = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double draw = std::chrono::duration<double, std::milli>(t2 - t1).count();
    const double frame = std::chrono::duration<double, std::milli>(t3 - t2).count();
    std::printf("  voxel 100k: object mesh %.1f ms, display pieces %.1f ms, a frame's lookup %.3f ms, %zu quads\n", make, draw,
                frame, quads);
    CHECK(frame < testing::loadScaled(0.001) * 1000);  // card 56A: load-scaled
    CHECK(make < testing::loadScaled(3) * 1000 && draw < testing::loadScaled(3) * 1000);
    // With DNURBS_VOXEL_BENCH_FILE set, the object is saved there too (for the app's --bench-orbit check).
    if (const char* f = std::getenv("DNURBS_VOXEL_BENCH_FILE")) {
        dn::Document doc;
        doc.add(m);
        CHECK(dn::write3dm(doc, f));
    }
    // Picking along a line of sight through 100k blocks is quick too.
    const auto t4 = clock::now();
    const auto hit = dn::voxelRayHit(g, ON_Line(P(20.5, 20.5, 100), P(20.5, 20.5, 0)), 24);
    CHECK(hit && !hit->onPlate && hit->cell[2] == 45 && hit->normal[2] == 1);
    const double pick = std::chrono::duration<double, std::milli>(clock::now() - t4).count();
    CHECK(pick < testing::loadScaled(0.005) * 1000);
}

// The line of sight finds the face it comes through, and the plate where it misses.
TEST(voxel_ray_hit_faces_and_plate)
{
    dn::VoxelGrid g;
    g.set(0, 0, 0, g.colourIndex(ON_Color::White));
    auto h = dn::voxelRayHit(g, ON_Line(P(-10, 0.5, 0.5), P(0, 0.5, 0.5)), 24);
    CHECK(h && !h->onPlate && h->normal[0] == -1);
    int c[3];
    if (h) h->placeCell(c);
    CHECK(h && c[0] == -1 && c[1] == 0 && c[2] == 0);
    h = dn::voxelRayHit(g, ON_Line(P(5.5, 5.5, 10), P(5.5, 5.5, 0)), 24);
    CHECK(h && h->onPlate && h->cell[0] == 5 && h->cell[1] == 5 && h->cell[2] == 0);
    CHECK(!dn::voxelRayHit(g, ON_Line(P(50.5, 5.5, 10), P(50.5, 5.5, 0)), 24));  // beyond the plate
    // A placed object's own space: cells of 2 on a turned plane.
    ON_Plane pl(P(100, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0));
    g.toWorld = dn::voxelPlacement(pl, 2);
    CHECK(std::abs(g.cellSize() - 2) < 1e-12 && g.toModel(P(1, 0, 0)).DistanceTo(P(100, 2, 0)) < 1e-9);
}

// Fix 2026-11-17 (the user: the base plate's grid showed through the blocks; a panel like Sculpt's). The plate grid is a
// ground guide (drawn with the model, hidden behind faces), not a guide drawn on top; the panel's buttons are VoxelEdit's
// options, and the panel reads voxelEditState.
TEST(voxel_fix_plate_hidden_and_panel_options)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = addCube(doc);
    doc.setSelection({id});
    run.typed("VoxelEdit");
    CHECK(run.active() && run.prompt().brushDrag && run.prompt().rightDrag);
    {
        const dn::Preview pv = run.preview(P(0.5, 0.5, 3));
        CHECK(!pv.groundGuides.empty() && pv.groundGuides.size() == 2 * 25);
        CHECK(pv.guides.empty());  // nothing drawn over the blocks but the cursor's cube
    }
    // The panel's state.
    run.typed("GridSize=16");
    run.typed("Mode=Paint");
    run.typed("Color=#112233");
    const dn::VoxelEditState& s = dn::voxelEditState();
    CHECK(s.mode == 2 && s.gridSize == 16 && s.blocks == 27 && s.cellSizeFixed && std::abs(s.cellSize - 1) < 1e-12);
    CHECK(s.colour == ON_Color(0x11, 0x22, 0x33));
    // A colour not in the object's palette is kept among the user's own; AddColor adds and picks one.
    CHECK(std::any_of(s.own.begin(), s.own.end(), [](const ON_Color& c) { return c == ON_Color(0x11, 0x22, 0x33); }));
    run.typed("AddColor=#00ff80");
    CHECK(dn::voxelEditState().colour == ON_Color(0, 255, 128));
    CHECK(std::any_of(dn::voxelEditState().own.begin(), dn::voxelEditState().own.end(), [](const ON_Color& c) { return c == ON_Color(0, 255, 128); }));
    CHECK(std::any_of(dn::voxelEditState().palette.begin(), dn::voxelEditState().palette.end(), [](const ON_Color& c) { return c == ON_Color(200, 100, 50); }));
    // Hollow and Fill from the panel: one step each, the edit still running.
    const size_t steps = doc.undoNames().size();
    run.typed("Hollow");
    CHECK(run.active() && voxelsIn(doc, id)->size() == 26 && dn::voxelEditState().blocks == 26);
    CHECK(doc.undoNames().size() == steps + 1 && doc.undoName() == "VoxelHollow");
    run.typed("Fill");
    CHECK(run.active() && voxelsIn(doc, id)->size() == 27);
    CHECK(voxelsIn(doc, id)->colourOf(*voxelsIn(doc, id)->at(1, 1, 1)) == ON_Color(0, 255, 128));  // the current colour
    CHECK(doc.undoName() == "VoxelFill");
    // Undo inside the edit: the command reads the object again.
    CHECK(doc.undo());
    run.typed("Mode=Place");
    CHECK(dn::voxelEditState().blocks == 26);
    // ToMesh: the edit ends with the object selected, ready for VoxelToMesh.
    run.typed("ToMesh");
    CHECK(!run.active());
    CHECK(doc.selected() == std::vector<dn::ObjectId>{id});
    run.typed("VoxelToMesh");
    run.typed("Style=Blocky");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() >= 2);
}

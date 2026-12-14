// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): one-click recipes as node kinds in the
// Architecture category, group Recipes. This file: tiling by adjacency rules (Tile by Rules, our own wave function
// collapse in core/Wfc.h, with two built-in sets drawn here: facade modules and landscape paving) and terrain presets
// (hills, valley, island, river valley on the 45D terrain). The physics recipes are in KindsRecipesPhysics.cpp.
// Ideas from public descriptions of procedural shelf tools; the design, code, names and words are ours.
#include <algorithm>
#include <cmath>
#include <map>

#include "core/Interrupt.h"
#include "core/Terrain.h"
#include "core/TerrainField.h"
#include "core/Tr.h"
#include "core/Wfc.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Json.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/RecipeMesh.h"
#include "core/nodes/StyleInput.h"  // card 49A

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
using dn::nodes::recipe::MeshBuilder;
namespace tf = dn::tfield;

constexpr const char* kCat = "Architecture";
constexpr const char* kGroup = "Recipes";

Port listPort(const char* name, Type t)
{
    Port p = out(name, t);
    p.list = true;
    return p;
}

bool sane(RunArgs& a, std::initializer_list<std::pair<size_t, const char*>> inputs, std::string& error)
{
    for (const auto& [i, name] : inputs) {
        if (i >= a.in.size()) continue;
        for (const Value& v : a.in[i])
            if (const double* d = v.asNumber(); d && (!std::isfinite(*d) || std::fabs(*d) > 1e12)) {
                error = tr("%1 must be a finite number.", name);
                return false;
            }
    }
    return true;
}

ON_Color rgb(int r, int g, int b) { return ON_Color(r, g, b); }

// A frame from local (x across, y into the wall / across the ground, z up) to the plane's place. Facades: the plane's x
// along the facade, its y up, its normal outwards. Ground: the plane's x, y, normal as they are.
ON_Xform facadeFrame(const ON_Plane& p)
{
    ON_Xform x(1);
    const ON_3dVector X = p.xaxis, Y = -p.zaxis, Z = p.yaxis;
    for (int r = 0; r < 3; ++r) x.m_xform[r][0] = X[r], x.m_xform[r][1] = Y[r], x.m_xform[r][2] = Z[r], x.m_xform[r][3] = p.origin[r];
    return x;
}
ON_Xform groundFrame(const ON_Plane& p)
{
    ON_Xform x(1);
    for (int r = 0; r < 3; ++r)
        x.m_xform[r][0] = p.xaxis[r], x.m_xform[r][1] = p.yaxis[r], x.m_xform[r][2] = p.zaxis[r], x.m_xform[r][3] = p.origin[r];
    return x;
}
ON_Xform moved(const ON_Xform& f, double dx, double dy, double dz)
{
    return f * ON_Xform::TranslationTransformation(dx, dy, dz);
}

// ---------------------------------------------------------------- facade modules
// Local: x across the bay (0..w), z up the storey (0..h), y into the wall (the face at 0, 0.3 deep); things that stand
// out (balconies, canopies) at negative y. Proportions after ordinary housing and offices: sills at 0.9 m, heads at
// 2.5 m in a 3.2 m storey, balconies 1.5 m deep with a 1.1 m rail.
const ON_Color kWall = rgb(238, 233, 224), kGlass = rgb(78, 98, 114), kFrame = rgb(58, 58, 60), kSlab = rgb(246, 246, 244),
               kRail = rgb(168, 186, 196), kBase = rgb(176, 168, 156), kShopFrame = rgb(44, 44, 46);
constexpr double kDepth = 0.3;

// A wall with an opening (x0..x1, z0..z1) framed and glazed.
void wallWithOpening(MeshBuilder& m, const ON_Xform& f, double w, double h, double x0, double x1, double z0, double z1,
                     const ON_Color& wall, const ON_Color& frame, double frameW = 0.06, int mullions = 0, double transom = -1)
{
    m.current = "wall";
    if (x0 > 0) m.box(f, {0, 0, 0}, {x0, kDepth, h}, wall);
    if (x1 < w) m.box(f, {x1, 0, 0}, {w, kDepth, h}, wall);
    if (z0 > 0) m.box(f, {x0, 0, 0}, {x1, kDepth, z0}, wall);
    if (z1 < h) m.box(f, {x0, 0, z1}, {x1, kDepth, h}, wall);
    m.current = "glass";
    m.box(f, {x0, 0.12, z0}, {x1, 0.14, z1}, kGlass);
    m.current = "frame";
    const double y0 = 0.08, y1 = 0.16;
    m.box(f, {x0, y0, z0}, {x0 + frameW, y1, z1}, frame);
    m.box(f, {x1 - frameW, y0, z0}, {x1, y1, z1}, frame);
    m.box(f, {x0, y0, z0}, {x1, y1, z0 + frameW}, frame);
    m.box(f, {x0, y0, z1 - frameW}, {x1, y1, z1}, frame);
    for (int k = 1; k <= mullions; ++k) {
        const double x = x0 + (x1 - x0) * k / (mullions + 1);
        m.box(f, {x - frameW / 2, y0, z0}, {x + frameW / 2, y1, z1}, frame);
    }
    if (transom > z0 && transom < z1) m.box(f, {x0, y0, transom - frameW / 2}, {x1, y1, transom + frameW / 2}, frame);
    if (z0 > 0.05) {  // a sill standing out a little
        m.current = "sill";
        m.box(f, {x0 - 0.04, -0.05, z0 - 0.05}, {x1 + 0.04, 0.1, z0}, kSlab);
    }
}

void railing(MeshBuilder& m, const ON_Xform& f, double x0, double x1, double y, double z)
{
    m.current = "railing";
    m.box(f, {x0, y - 0.02, z + 0.12}, {x1, y + 0.02, z + 1.0}, kRail);   // a glass panel
    m.box(f, {x0, y - 0.04, z + 1.0}, {x1, y + 0.04, z + 1.08}, kFrame);  // the handrail
}

void facadeTile(MeshBuilder& m, const ON_Xform& f, const std::string& name, double w, double h)
{
    if (name == "window") {
        wallWithOpening(m, f, w, h, w * 0.27, w * 0.73, std::min(0.9, h * 0.3), std::min(h - 0.5, h * 0.78), kWall, kFrame, 0.06, 1);
    } else if (name == "french_window") {
        wallWithOpening(m, f, w, h, w * 0.3, w * 0.7, 0.0, std::min(h - 0.5, h * 0.8), kWall, kFrame, 0.06, 1);
        railing(m, f, w * 0.3, w * 0.7, -0.08, 0.0);
    } else if (name == "pier") {
        m.current = "wall";
        m.box(f, {0, 0, 0}, {w, kDepth, h}, kWall);
    } else if (name == "balcony_left" || name == "balcony_right") {
        const bool left = name == "balcony_left";
        wallWithOpening(m, f, w, h, w * 0.22, w * 0.78, 0.0, std::min(h - 0.5, h * 0.8), kWall, kFrame, 0.06, 1);
        const double bx0 = left ? 0.25 : 0.0, bx1 = left ? w : w - 0.25, d = 1.5;
        m.current = "balcony";
        m.box(f, {bx0, -d, 0.0}, {bx1, 0.0, 0.2}, kSlab);
        railing(m, f, bx0, bx1, -d + 0.05, 0.2);
        m.current = "railing";
        if (left) m.box(f, {bx0, -d, 0.32}, {bx0 + 0.04, 0, 1.28}, kFrame);
        else m.box(f, {bx1 - 0.04, -d, 0.32}, {bx1, 0, 1.28}, kFrame);
        // the return panels at the open ends
        if (left) m.box(f, {bx0, -d + 0.05, 0.32}, {bx0 + 0.02, -0.05, 1.2}, kRail);
        else m.box(f, {bx1 - 0.02, -d + 0.05, 0.32}, {bx1, -0.05, 1.2}, kRail);
    } else if (name == "ribbon_left") {
        wallWithOpening(m, f, w, h, w * 0.18, w, std::min(0.9, h * 0.3), std::min(h - 0.6, h * 0.76), kWall, kFrame, 0.06, 2);
    } else if (name == "ribbon_right") {
        wallWithOpening(m, f, w, h, 0.0, w * 0.82, std::min(0.9, h * 0.3), std::min(h - 0.6, h * 0.76), kWall, kFrame, 0.06, 2);
    } else if (name == "shopfront") {
        const double top = h - 0.9;
        wallWithOpening(m, f, w, h, 0.18, w - 0.18, 0.0, top, kBase, kShopFrame, 0.08, 1, top - 0.7);
        m.current = "fascia";
        m.box(f, {0, -0.06, top}, {w, 0.0, top + 0.5}, kShopFrame);
    } else if (name == "entrance") {
        const double top = std::min(2.8, h - 1.2);
        wallWithOpening(m, f, w, h, w * 0.25, w * 0.75, 0.0, top, kBase, kShopFrame, 0.08, 1, top - 0.6);
        m.current = "canopy";
        m.box(f, {w * 0.12, -1.3, top + 0.25}, {w * 0.88, 0.0, top + 0.37}, kSlab);
        m.current = "step";
        m.box(f, {w * 0.2, -0.6, 0.0}, {w * 0.8, 0.0, 0.15}, kSlab);
    } else if (name == "base") {
        m.current = "wall";
        m.box(f, {0, 0, 0}, {w, kDepth, h}, kBase);
        m.current = "groove";
        for (double z = 0.6; z < h - 0.3; z += 0.6) m.box(f, {0, -0.01, z}, {w, 0.0, z + 0.02}, rgb(150, 142, 132));
    } else {  // a module of the user's rules without geometry: a plain panel with its outline
        m.current = "wall";
        m.box(f, {0.02, 0, 0.02}, {w - 0.02, kDepth, h - 0.02}, kWall);
    }
}

// ---------------------------------------------------------------- paving
const ON_Color kStone = rgb(214, 206, 192), kStone2 = rgb(200, 192, 178), kGreen = rgb(118, 152, 88), kGreen2 = rgb(104, 140, 78),
               kSoil = rgb(110, 92, 74), kTrunk = rgb(96, 78, 62), kLeaf = rgb(92, 132, 76), kKerb = rgb(170, 166, 158);

// The corners' materials of a paving variant, NE, NW, SW, SE (from its north and south labels).
std::array<char, 4> cornersOf(const dn::wfc::Variant& v)
{
    const std::string& n = v.sides[dn::wfc::North];
    const std::string& s = v.sides[dn::wfc::South];
    if (n.size() != 2 || s.size() != 2) return {'s', 's', 's', 's'};
    return {n[0], n[1], s[0], s[1]};
}

// The planting part of a cell (0..c square) from its corners, by marching squares (a bed's edge cuts across halfway),
// and the stone part: both convex.
void pavingSplit(const std::array<char, 4>& g, double c, std::vector<ON_2dPoint>& green, std::vector<ON_2dPoint>& stone)
{
    // corners in anticlockwise order from SW: SW, SE, NE, NW
    const ON_2dPoint P[4] = {ON_2dPoint(0, 0), ON_2dPoint(c, 0), ON_2dPoint(c, c), ON_2dPoint(0, c)};
    const bool G[4] = {g[2] == 'g', g[3] == 'g', g[0] == 'g', g[1] == 'g'};
    green.clear(), stone.clear();
    for (int k = 0; k < 4; ++k) {
        const ON_2dPoint a = P[k], b = P[(k + 1) % 4];
        (G[k] ? green : stone).push_back(a);
        if (G[k] != G[(k + 1) % 4]) {
            const ON_2dPoint mid = 0.5 * (a + b);
            green.push_back(mid);
            stone.push_back(mid);
        }
    }
}

void pavers(MeshBuilder& m, const ON_Xform& f, double c, bool alongX, std::uint64_t tint)
{
    // Two slabs a cell long and half a cell wide, a 10 mm joint, laid one way or the other cell by cell (a basket weave).
    const double j = std::min(0.012, c * 0.01);
    for (int k = 0; k < 2; ++k) {
        const ON_Color col = ((tint >> k) & 1) ? kStone : kStone2;
        m.current = "paver";
        if (alongX) m.box(f, {j, k * c / 2 + j, 0}, {c - j, (k + 1) * c / 2 - j, 0.08}, col);
        else m.box(f, {k * c / 2 + j, j, 0}, {(k + 1) * c / 2 - j, c - j, 0.08}, col);
    }
}

void tree(MeshBuilder& m, const ON_Xform& f, double x, double y, double size, std::uint64_t seed)
{
    // Card 46C: the shared low-poly tree (a trunk, a smooth crown and lobes), a little smaller than a park tree.
    const double s = size * (0.85 + 0.3 * double(seed % 97) / 97.0);
    const std::string before = m.current;
    dn::nodes::recipe::tree3d(m, f * ON_Xform::TranslationTransformation(ON_3dVector(x, y, 0)), 0.8 * s, 0, seed * 2654435761ULL + 17);
    for (size_t i = m.part.size(); i-- > 0 && (m.part[i] == "trunk" || m.part[i] == "canopy");) m.part[i] = "tree";  // the part names it had
    m.current = before;
}

void pavingTile(MeshBuilder& m, const ON_Xform& f, const dn::wfc::Variant& v, const std::string& name, double c, int i, int j)
{
    const std::uint64_t h = std::uint64_t(i) * 73856093ULL ^ std::uint64_t(j) * 19349663ULL;
    if (name == "paver") return pavers(m, f, c, (i + j) % 2 == 0, h);
    if (name == "tree_pit") {
        const double pit = c * 0.62, o = (c - pit) / 2;
        m.current = "paver";
        m.box(f, {0.01, 0.01, 0}, {c - 0.01, o, 0.08}, kStone);
        m.box(f, {0.01, c - o, 0}, {c - 0.01, c - 0.01, 0.08}, kStone);
        m.box(f, {0.01, o, 0}, {o, c - o, 0.08}, kStone2);
        m.box(f, {c - o, o, 0}, {c - 0.01, c - o, 0.08}, kStone2);
        m.current = "soil";
        m.box(f, {o, o, 0}, {c - o, c - o, 0.03}, kSoil);
        tree(m, f, c / 2, c / 2, std::max(1.0, c / 1.2), h);
        return;
    }
    std::vector<ON_2dPoint> green, stone;
    pavingSplit(cornersOf(v), c, green, stone);
    if (green.size() >= 3) {
        m.current = "planting";
        m.prism(f, green, 0, 0.04, (h & 1) ? kGreen : kGreen2);
    }
    if (stone.size() >= 3) {
        if (green.size() >= 3) {
            // the paved part as one slab, a kerb along the bed's edge (between the two points both parts share)
            m.current = "paver";
            m.prism(f, stone, 0, 0.08, (i + j) % 2 ? kStone : kStone2);
            std::vector<ON_2dPoint> cut;  // the edge's two midpoints: the only points both parts have
            for (const ON_2dPoint& q : stone)
                for (const ON_2dPoint& g2 : green)
                    if (q.DistanceTo(g2) < 1e-9) cut.push_back(q);
            if (cut.size() >= 2) {
                const ON_2dPoint a0 = cut[0], a1 = cut[1];
                ON_2dVector d = a1 - a0;
                const double len = d.Length();
                if (len > 1e-9) {
                    d = d / len;
                    const ON_2dVector n(-d.y, d.x);
                    const double w = 0.06 * c / 1.2;
                    const std::vector<ON_2dPoint> kerb = {a0 - n * w, a1 - n * w, a1 + n * w, a0 + n * w};
                    m.current = "kerb";
                    m.prism(f, kerb, 0, 0.14, kKerb);
                }
            }
        } else {
            pavers(m, f, c, (i + j) % 2 == 0, h);
        }
    }
    // A shrub now and then on the lawn.
    if (name == "lawn" && (h >> 3) % 7 == 0) {
        m.current = "shrub";
        m.ellipsoid(f, ON_3dPoint(c * 0.5, c * 0.5, 0.3 * c), 0.45 * c, 0.42 * c, 0.32 * c, 10, 5, kLeaf);  // card 46C: smooth
    }
}

// ---------------------------------------------------------------- paving: the diagram's plan
// Card 46C (45G: the paving's stone outlines drew a 36 m court as a black block in a diagram): the paving simplified for
// diagrams, on the ground (local z 0): joints as long lines (the cell grid between stone and stone, the field's outline,
// kerbs, the tree pits; not each stone's own), the planting as one flat mesh, a point at each tree. Each carries its
// diagram role in its user text ("Diagram.Role": joint, landscape, tree), so a bake of it draws straight away.
Value withRole(std::unique_ptr<ON_Geometry> g, const char* role)
{
    model::Attrs a;
    a.userText = std::vector<std::pair<std::string, std::string>>{{"Diagram.Role", role}};  // core/Diagram.h kDiagramRoleKey
    model::putAttrs(*g, a);
    return geometry(std::move(g));
}

std::vector<Value> pavingPlan(const ON_Xform& frame, const dn::wfc::Rules& rules, const dn::wfc::Result& res, int cols, int rows, double c)
{
    std::vector<Value> out;
    // The material at each grid point (s stone, g planting), from the cells' corners.
    std::vector<char> at(size_t((cols + 1) * (rows + 1)), 's');
    auto P = [&](int i, int j) -> char& { return at[size_t(j * (cols + 1) + i)]; };
    auto variant = [&](int i, int j) -> const dn::wfc::Variant* {
        if (res.cells.empty()) return nullptr;
        const int idx = res.cells[size_t(j * cols + i)];
        return idx >= 0 ? &res.variants[size_t(idx)] : nullptr;
    };
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i)
            if (const auto* v = variant(i, j)) {
                const std::array<char, 4> g = cornersOf(*v);  // NE, NW, SW, SE
                P(i + 1, j + 1) = g[0], P(i, j + 1) = g[1], P(i, j) = g[2], P(i + 1, j) = g[3];
            }
    // Joint runs along grid lines, merged where they meet end to end.
    std::map<std::pair<int, long long>, std::vector<std::pair<double, double>>> runs;  // (0 along x / 1 along y, line) -> spans
    auto addRun = [&](int dir, double line, double a, double b) { runs[{dir, std::llround(line / c * 2)}].push_back({std::min(a, b), std::max(a, b)}); };
    for (int j = 0; j <= rows; ++j)  // lines along x at y = j c: each half cell by the grid point it starts from
        for (int i = 0; i < cols; ++i) {
            const bool edge = j == 0 || j == rows;
            if (edge || P(i, j) == 's') addRun(0, j * c, i * c, i * c + c / 2);
            if (edge || P(i + 1, j) == 's') addRun(0, j * c, i * c + c / 2, (i + 1) * c);
        }
    for (int i = 0; i <= cols; ++i)
        for (int j = 0; j < rows; ++j) {
            const bool edge = i == 0 || i == cols;
            if (edge || P(i, j) == 's') addRun(1, i * c, j * c, j * c + c / 2);
            if (edge || P(i, j + 1) == 's') addRun(1, i * c, j * c + c / 2, (j + 1) * c);
        }
    auto line = [&](const ON_3dPoint& a, const ON_3dPoint& b) { return withRole(std::make_unique<ON_LineCurve>(frame * a, frame * b), "joint"); };
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i) {
            const auto* v = variant(i, j);
            if (!v) continue;
            const std::string& name = rules.tiles[size_t(v->tile)].name;
            const double x0 = i * c, y0 = j * c;
            if (name == "paver") {  // the stones' own joints left out: the diagram shows the grid, not each stone
            } else if (name == "tree_pit") {
                const double o = (c - c * 0.62) / 2;
                auto pit = std::make_unique<ON_PolylineCurve>();
                ON_3dPointArray pts;
                for (const auto& q : {ON_2dPoint(o, o), ON_2dPoint(c - o, o), ON_2dPoint(c - o, c - o), ON_2dPoint(o, c - o), ON_2dPoint(o, o)})
                    pts.Append(frame * ON_3dPoint(x0 + q.x, y0 + q.y, 0));
                out.push_back(withRole(std::make_unique<ON_PolylineCurve>(pts), "joint"));
                out.push_back(withRole(std::make_unique<ON_Point>(frame * ON_3dPoint(x0 + c / 2, y0 + c / 2, 0)), "tree"));
            } else {
                std::vector<ON_2dPoint> green, stone;
                pavingSplit(cornersOf(*v), c, green, stone);
                if (green.size() >= 3 && stone.size() >= 3) {  // the kerb between the bed and the stone
                    std::vector<ON_2dPoint> cut;
                    for (const ON_2dPoint& q : stone)
                        for (const ON_2dPoint& g2 : green)
                            if (q.DistanceTo(g2) < 1e-9) cut.push_back(q);
                    if (cut.size() >= 2) out.push_back(line(ON_3dPoint(x0 + cut[0].x, y0 + cut[0].y, 0), ON_3dPoint(x0 + cut[1].x, y0 + cut[1].y, 0)));
                }
            }
        }
    for (auto& [key, spans] : runs) {
        std::sort(spans.begin(), spans.end());
        const double l = key.second * c / 2;
        double a = spans[0].first, b = spans[0].second;
        auto flush = [&] {
            out.push_back(key.first == 0 ? line(ON_3dPoint(a, l, 0), ON_3dPoint(b, l, 0)) : line(ON_3dPoint(l, a, 0), ON_3dPoint(l, b, 0)));
        };
        for (size_t k = 1; k < spans.size(); ++k) {
            if (spans[k].first <= b + 1e-9 * c) b = std::max(b, spans[k].second);
            else flush(), a = spans[k].first, b = spans[k].second;
        }
        flush();
    }
    // The planting: one flat mesh (no seams drawn between its cells: a flat tint has no edges).
    ON_Mesh bed;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i) {
            const auto* v = variant(i, j);
            if (!v) continue;
            std::vector<ON_2dPoint> green, stone;
            pavingSplit(cornersOf(*v), c, green, stone);
            if (green.size() < 3) continue;
            const int first = bed.m_V.Count();
            for (const ON_2dPoint& q : green) bed.m_V.Append(ON_3fPoint(frame * ON_3dPoint(i * c + q.x, j * c + q.y, 0)));
            for (size_t k = 1; k + 1 < green.size(); ++k) {
                ON_MeshFace f;
                f.vi[0] = first, f.vi[1] = first + int(k), f.vi[2] = first + int(k) + 1, f.vi[3] = f.vi[2];
                bed.m_F.Append(f);
            }
        }
    if (bed.m_F.Count() > 0) {
        bed.CombineIdenticalVertices(true, true);  // one piece, not loose triangles
        bed.ComputeFaceNormals();
        bed.ComputeVertexNormals();
        out.push_back(withRole(std::make_unique<ON_Mesh>(std::move(bed)), "landscape"));
    }
    return out;
}

// ---------------------------------------------------------------- custom rules (JSON)
bool rulesFromJson(const std::string& text, dn::wfc::Rules& r, std::string& error)
{
    std::string why;
    const auto j = dn::json::parse(text, &why);
    if (!j || !j->isObject()) return error = tr("Rules: not a tile set name (facade, paving) nor JSON: %1", why), false;
    r = {};
    r.reverseMatch = j->flag("reverse", false);
    const auto* tiles = j->get("tiles");
    if (!tiles || !tiles->isArray() || tiles->items.empty()) return error = tr("Rules: \"tiles\" is a list of tiles."), false;
    for (const auto& t : tiles->items) {
        dn::wfc::Tile tile;
        tile.name = t.str("name");
        tile.weight = t.num("weight", 1);
        tile.rotate = t.flag("rotate", false);
        const auto* s = t.get("sides");
        if (tile.name.empty() || !s || !s->isArray() || s->items.size() != 4)
            return error = tr("Rules: every tile needs a \"name\" and four \"sides\" (east, north, west, south)."), false;
        for (size_t k = 0; k < 4; ++k) tile.sides[k] = s->items[k].s;
        if (!(tile.weight > 0)) return error = tr("Rules: a tile's weight must be more than 0."), false;
        r.tiles.push_back(tile);
    }
    if (const auto* b = j->get("border"); b && b->isObject()) {
        r.border[dn::wfc::East] = b->str("east");
        r.border[dn::wfc::North] = b->str("north");
        r.border[dn::wfc::West] = b->str("west");
        r.border[dn::wfc::South] = b->str("south");
    }
    return true;
}

std::vector<dn::wfc::Fixed> fixedFrom(const std::string& text)
{
    // "column,row,tile; ..." (columns and rows from 1)
    std::vector<dn::wfc::Fixed> out;
    size_t from = 0;
    while (from < text.size()) {
        size_t end = text.find(';', from);
        if (end == std::string::npos) end = text.size();
        const std::string part = text.substr(from, end - from);
        int c = 0, r = 0;
        char name[128] = "";
        if (std::sscanf(part.c_str(), " %d , %d , %127[^;]", &c, &r, name) == 3) {
            std::string n = name;
            while (!n.empty() && std::isspace(static_cast<unsigned char>(n.back()))) n.pop_back();
            out.push_back({c - 1, r - 1, n});
        }
        from = end + 1;
    }
    return out;
}

NodeKind tileByRules()
{
    NodeKind k = kind("tile.wfc", "Tile by Rules", kCat);
    k.group = kGroup;
    k.inputs = {in("Rules", Type::Text, text("facade")), in("Columns", Type::Integer, integer(10)), in("Rows", Type::Integer, integer(6)),
                in("Width", Type::Number, num(-1)),      in("Height", Type::Number, num(-1)),   in("Seed", Type::Integer, integer(1)),
                maybe(in("Plane", Type::Plane)),           maybe(in("Fixed", Type::Text)),         maybe(whole("Modules", Type::Geometry))};
    k.outputs = {out("Geometry", Type::Geometry), listPort("Tiles", Type::Text), out("Solved", Type::Boolean), out("Report", Type::Text),
                 listPort("Cells", Type::Geometry), listPort("Plan", Type::Geometry)};
    k.outputs[5].aside = true;  // card 46C: for diagrams; previewed and baked only by itself
    k.run = [](RunArgs& a, std::string& error) {
        if (!sane(a, {{3, "Width"}, {4, "Height"}}, error)) return false;
        const std::string which = words(a.in[0]);
        std::string low = which;
        for (char& ch : low) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        const bool facade = low == "facade", paving = low == "paving";
        dn::wfc::Rules rules;
        if (facade) rules = dn::wfc::facadeRules();
        else if (paving) rules = dn::wfc::pavingRules();
        else if (!rulesFromJson(which, rules, error)) return false;
        const long long cols = integerOf(a.in[1]), rows = integerOf(a.in[2]);
        if (cols < 1 || rows < 1 || cols > 200 || rows > 200 || cols * rows > 10000)
            return error = tr("Columns and Rows are 1 to 200, at most 10000 cells."), false;
        double w = number(a.in[3]), h = number(a.in[4]);
        if (const auto* style = styleNow(); style && facade) styleFacadeTiles(*style, rules, w, h);  // card 49A
        if (!(w > 0)) w = facade ? 3.0 : paving ? 1.2 : 1.0;
        if (!(h > 0)) h = facade ? 3.2 : paving ? w : 1.0;
        dn::wfc::Settings s;
        s.columns = int(cols), s.rows = int(rows);
        s.seed = unsigned(integerOf(a.in[5]));
        if (!a.in[7].empty()) s.fixed = fixedFrom(words(a.in[7]));
        const dn::wfc::Result res = dn::wfc::solve(rules, s);

        ON_Plane plane = facade ? ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis) : ON_Plane::World_xy;
        if (!a.in[6].empty()) plane = planeOf(a.in[6]);
        ON_Xform frame = facade ? facadeFrame(plane) : groundFrame(plane);
        // Card 45G: the built-in modules are drawn in metres (a 3 m bay, 0.2 m reveals, a ground storey 1 m taller), so
        // with Width 3600 in a millimetre model they were paper-thin and the ground storey 1 mm taller. Drawn at their own
        // scale and scaled to the cell instead: the same at the default sizes.
        const double k = facade ? w / 3.0 : paving ? w / 1.2 : 1.0;
        if (k != 1.0) {
            w /= k, h /= k;
            frame = frame * ON_Xform::DiagonalTransformation(k);
        }
        const double groundH = facade ? h + 1.0 : h;  // a facade's lowest storey is taller (shops, a lobby)
        auto rowZ = [&](int r) { return r == 0 ? 0.0 : groundH + (r - 1) * h; };
        auto rowH = [&](int r) { return r == 0 ? groundH : h; };

        // Modules of the user's own rules: one geometry per tile, drawn in a cell from (0,0) to (Width, Height).
        std::vector<GeomPtr> modules;
        if (a.in.size() > 8)
            for (const Value& v : a.in[8])
                if (const auto* g = v.asGeometry(); g && *g) modules.push_back(*g);

        MeshBuilder mb;
        std::vector<int> faceCell;
        std::vector<std::string> names;
        for (int r = 0; r < s.rows; ++r)
            for (int c = 0; c < s.columns; ++c) {
                const int idx = res.cells.empty() ? -1 : res.cells[size_t(r * s.columns + c)];
                const std::string name = idx >= 0 ? rules.tiles[size_t(res.variants[size_t(idx)].tile)].name : std::string();
                names.push_back(name);
                const double x0 = c * w, z0 = rowZ(r), ch = rowH(r);
                ON_PolylineCurve* cell = nullptr;
                {
                    ON_3dPointArray pts;
                    for (const auto& q : {ON_2dPoint(0, 0), ON_2dPoint(w, 0), ON_2dPoint(w, ch), ON_2dPoint(0, ch), ON_2dPoint(0, 0)})
                        pts.Append(facade ? frame * ON_3dPoint(x0 + q.x, kDepth + 0.01, z0 + q.y) : frame * ON_3dPoint(x0 + q.x, z0 + q.y, -0.01));  // under the tiles
                    cell = new ON_PolylineCurve(pts);
                }
                a.out[4].push_back(geometry(cell));
                if (idx < 0) continue;
                const dn::wfc::Variant& v = res.variants[size_t(idx)];
                const size_t before = mb.part.size();
                if (facade) {
                    facadeTile(mb, moved(frame, x0, 0, z0), name, w, ch);
                } else if (paving) {
                    pavingTile(mb, moved(frame, x0, z0, 0), v, name, w, c, r);
                } else if (size_t(v.tile) < modules.size()) {
                    // turned about the cell's centre
                    ON_Xform turn;
                    turn.Rotation(v.turns * ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint(w / 2, h / 2, 0));
                    ON_Xform place = moved(frame, x0, z0, 0) * turn;
                    Value out;
                    std::string why;
                    if (transformValue(Value::geometry(modules[size_t(v.tile)]), place, out, why)) a.out[0].push_back(out);
                } else {
                    MeshBuilder& m = mb;
                    m.current = name;
                    m.box(moved(frame, x0, z0, 0), {0.03 * w, 0.03 * h, 0}, {0.97 * w, 0.97 * h, 0.05 * std::min(w, h)},
                          ON_Color(120 + int(v.tile * 53 % 120), 120 + int(v.tile * 97 % 120), 120 + int(v.tile * 31 % 120)));
                }
                faceCell.resize(mb.part.size(), r * s.columns + c);
                (void)before;
            }
        if (facade && res.solved) {
            // Floor bands, a parapet with its coping, and the wall returning at both ends.
            const double W = s.columns * w, top = rowZ(s.rows - 1) + rowH(s.rows - 1);
            mb.current = "band";
            for (int r = 1; r < s.rows; ++r) mb.box(frame, {0, -0.08, rowZ(r) - 0.1}, {W, 0.0, rowZ(r) + 0.1}, kSlab);
            mb.current = "parapet";
            mb.box(frame, {0, 0, top}, {W, kDepth, top + 0.9}, kWall);
            mb.box(frame, {-0.05, -0.12, top + 0.9}, {W + 0.05, kDepth + 0.05, top + 1.0}, kSlab);
            faceCell.resize(mb.part.size(), -1);
        }
        if (mb.mesh.m_F.Count() > 0) {
            mb.finish();
            auto mesh = std::make_shared<ON_Mesh>(std::move(mb.mesh));
            auto attrs = std::make_shared<Attributes>();
            std::shared_ptr<const Attributes> cur = attrs;
            auto part = makeColumn("part", Domain::Face, AType::Text, mb.part.size());
            part->txt = mb.part;
            auto cell = makeColumn("cell", Domain::Face, AType::Integer, faceCell.size());
            for (size_t i = 0; i < faceCell.size(); ++i) cell->ints[i] = faceCell[i];
            auto tile = makeColumn("tile", Domain::Face, AType::Text, faceCell.size());
            for (size_t i = 0; i < faceCell.size(); ++i) tile->txt[i] = faceCell[i] >= 0 ? names[size_t(faceCell[i])] : std::string("trim");
            cur = cur->with(part)->with(cell)->with(tile);
            a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(mesh), cur)));
        }
        for (const std::string& n : names) a.out[1].push_back(Value::text(n));
        a.out[2].push_back(Value::boolean(res.solved));
        a.out[3].push_back(Value::text(res.report));
        if (paving)  // card 46C: the plan for diagrams (faint joints, the beds, the trees)
            for (Value& v : pavingPlan(frame, rules, res, s.columns, s.rows, w)) a.out[5].push_back(std::move(v));
        if (!res.solved) a.warnings.push_back(res.report);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "A grid tiled by adjacency rules (wave function collapse): each cell gets a tile whose sides fit its neighbours'. Rules: facade (window, balcony, ribbon, pier, shop and entrance modules, storey over storey), paving (stone and planting beds, tree pits) or your own as JSON with Modules; the same Seed gives the same tiling, and when no tiling exists it says where it ran out"));
    withLengths(k, {LengthMode::WorkInMetres, {{"Width"}, {"Height"}}, {}, {}});  // card 46A
    withStyleInput(k);  // card 49A
    return k;
}

// ---------------------------------------------------------------- terrain presets
// Each preset is a shape made from a few smooth bumps and channels, then fractal noise and a little erosion so it reads
// as ground, not as a formula. Size is the side of the square; Height the highest point above the lowest.
double smoothstep(double e0, double e1, double x)
{
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// A river's centre line across the square: a gentle meander along y (x as a function of y), centred.
double riverX(double y, double size, unsigned seed)
{
    const double ph = double(seed % 1000) * 0.0137;
    return size * (0.5 + 0.12 * std::sin(2 * ON_PI * y / size * 1.3 + ph) + 0.05 * std::sin(2 * ON_PI * y / size * 2.9 + 2 * ph));
}

bool presetTerrain(const std::string& kindName, double x0, double y0, double size, double height, double cell, unsigned seed, Terrain& t,
                   std::vector<double>& water, std::string& error)
{
    std::string why;
    auto base = tf::plane(x0, y0, size, size, cell, 0, 0, 0, &why);
    if (!base) return error = why, false;
    t = *base;
    water.assign(t.z.size(), 0);
    const double cx = x0 + size / 2, cy = y0 + size / 2;
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
            const double u = (x - cx) / size, v = (y - cy) / size;  // -0.5 .. 0.5
            double z = 0;
            if (kindName == "hills") {
                // three soft hills of different heights
                const double hs[3][4] = {{-0.18, 0.12, 0.22, 1.0}, {0.2, -0.1, 0.18, 0.75}, {0.05, 0.3, 0.14, 0.5}};
                for (const auto& hh : hs) z += hh[3] * std::exp(-((u - hh[0]) * (u - hh[0]) + (v - hh[1]) * (v - hh[1])) / (hh[2] * hh[2]));
                z *= height;
            } else if (kindName == "valley") {
                // a U-shaped valley along y, its floor sloping gently down to the south
                const double d = std::fabs(u) / 0.5;
                z = height * (0.08 + 0.92 * std::pow(smoothstep(0.08, 1.0, d), 1.3)) + height * 0.08 * v;
            } else if (kindName == "island") {
                // land rising from the sea in the middle; water where the ground is below 0
                const double r = std::sqrt(u * u + v * v) / 0.5;
                const double wob = 0.08 * std::sin(5 * std::atan2(v, u) + seed % 7);
                z = height * (1.1 * std::exp(-(r * r) / (0.42 + wob)) - 0.25);
            } else {  // river valley
                const double rx = x0 + riverX(y - y0, size, seed);
                const double d = std::fabs(x - rx) / size;
                z = height * (0.02 + 0.98 * std::pow(smoothstep(0.03, 0.48, d), 1.15)) + height * 0.05 * v;
            }
            t.at(i, j) = z;
        }
    tf::addNoise(t, height * (kindName == "island" ? 0.06 : 0.08), size / 4, 4, seed);
    tf::ErodeSettings es;
    es.droplets = std::clamp(int(t.z.size() / 4), 2000, 40000);
    es.seed = seed;
    tf::erode(t, es);
    tf::smooth(t, 1, 0.5);
    // Water: the sea below 0 (island), the river along its line (river valley).
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
            double& z = t.at(i, j);
            if (kindName == "island") {
                if (z < 0) water[t.index(i, j)] = 1;
            } else if (kindName == "river") {
                const double half = std::max(size * 0.025, 2 * cell);
                const double d = std::fabs(x - x0 - riverX(y - y0, size, seed));
                if (d < half * 1.6) {  // the channel cut in, the banks eased
                    const double bed = height * 0.02 - half * 0.15;
                    const double k = smoothstep(half * 1.6, half * 0.7, d);
                    z = z * (1 - k) + bed * k;
                    if (d < half) water[t.index(i, j)] = 1;
                }
            }
        }
    // Paint: water blue, a sandy shore beside it, grass elsewhere (a display colour; Terrain Paint's palette).
    t.palette = {ON_Color(132, 176, 208), ON_Color(214, 200, 160), ON_Color(150, 178, 112), ON_Color(128, 140, 108)};
    t.paint.assign(size_t(t.cells()), 3);
    for (int j = 0; j + 1 < t.ny; ++j)
        for (int i = 0; i + 1 < t.nx; ++i) {
            int wet = 0;
            double zmax = -1e300;
            for (int dj = 0; dj < 2; ++dj)
                for (int di = 0; di < 2; ++di) {
                    wet += water[t.index(i + di, j + dj)] > 0 ? 1 : 0;
                    zmax = std::max(zmax, t.at(i + di, j + dj));
                }
            std::uint8_t p = 3;
            if (wet >= 3) p = 1;
            else if (wet >= 1 || (kindName == "island" && zmax < height * 0.06)) p = 2;
            else if (zmax > height * 0.72) p = 4;
            t.paint[size_t(j) * size_t(t.nx - 1) + size_t(i)] = p;
        }
    return true;
}

NodeKind terrainPreset()
{
    NodeKind k = kind("terrain.preset", "Terrain Preset", kCat);
    k.group = kGroup;
    k.inputs = {in("Preset", Type::Text, text("hills")), in("Size", Type::Number, num(200)), in("Height", Type::Number, num(24)),
                in("Cell", Type::Number, num(2)),       in("Seed", Type::Integer, integer(1)), in("Contours", Type::Number, num(2)),
                in("Corner", Type::Point, point(0, 0, 0))};
    k.outputs = {out("Terrain", Type::Geometry), listPort("Contours", Type::Geometry), listPort("Water", Type::Geometry),
                 out("Water Surface", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!sane(a, {{1, "Size"}, {2, "Height"}, {3, "Cell"}, {5, "Contours"}}, error)) return false;
        std::string p = words(a.in[0]);
        for (char& ch : p) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (p == "hill") p = "hills";
        if (p == "river valley" || p == "river_valley" || p == "rivervalley") p = "river";
        if (p != "hills" && p != "valley" && p != "island" && p != "river")
            return error = tr("Preset is hills, valley, island or river."), false;
        const double size = number(a.in[1]), height = number(a.in[2]), cell = number(a.in[3]);
        if (!(size > 0) || !(height > 0) || !(cell > 0)) return error = tr("Size, Height and Cell must be more than 0."), false;
        if (size / cell > 1000) return error = tr("Size / Cell is at most 1000 (a grid of a million points)."), false;
        Terrain t;
        std::vector<double> water;
        const ON_3dPoint corner = pointOf(a.in[6]);
        if (farOut(corner)) return error = tr("Corner is too far out."), false;
        if (!presetTerrain(p, corner.x, corner.y, size, height, cell, unsigned(integerOf(a.in[4])), t, water, error)) return false;
        if (corner.z != 0)
            for (double& z : t.z) z += corner.z;
        if ((a.ctx.cancel && a.ctx.cancel->load()) || dn::interrupted()) return error = tr("Stopped."), false;
        // The terrain with height, slope and aspect on its points (as the 45D nodes pass it) and the water mask.
        auto mesh = std::make_shared<ON_Mesh>(terrainMesh(t));
        // its paint as point colours too, so the node preview shows it (a point takes the cells round it: water wins,
        // then shore, then the higher ground)
        if (mesh->m_V.Count() == t.nx * t.ny) {
            mesh->m_C.SetCount(0);
            for (int j = 0; j < t.ny; ++j)
                for (int i = 0; i < t.nx; ++i) {
                    int best = 3;
                    for (int dj = -1; dj <= 0; ++dj)
                        for (int di = -1; di <= 0; ++di) {
                            const int ci = i + di, cj = j + dj;
                            if (ci < 0 || cj < 0 || ci >= t.nx - 1 || cj >= t.ny - 1) continue;
                            const int p2 = t.paint[size_t(cj) * size_t(t.nx - 1) + size_t(ci)];
                            if (p2 == 1 || (p2 == 2 && best != 1) || (p2 == 4 && best == 3)) best = p2;
                        }
                    mesh->m_C.Append(t.palette[size_t(best - 1)]);
                }
        }
        std::vector<double> slope, aspect;
        tf::slopeAspect(t, slope, aspect);
        std::shared_ptr<const Attributes> cur = std::make_shared<Attributes>();
        auto col = [&](const char* name, const std::vector<double>& v) {
            auto c = makeColumn(name, Domain::Point, AType::Number, v.size());
            c->num = v;
            cur = cur->with(c);
        };
        col("height", t.z), col("slope", slope), col("aspect", aspect), col("water", water);
        a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(mesh), cur)));
        const double interval = number(a.in[5]);
        if (interval > 0) {
            std::vector<double> levels;
            const auto lines = tf::contours(t, interval, corner.z, levels);
            for (size_t i = 0; i < lines.size(); ++i) {
                auto* c = new ON_PolylineCurve(lines[i]);
                auto g = std::shared_ptr<const ON_Geometry>(c);
                auto la = std::make_shared<Attributes>();
                auto lv = makeColumn("level", Domain::Detail, AType::Number, 1);
                lv->num[0] = levels[i];
                auto mj = makeColumn("major", Domain::Detail, AType::Integer, 1);
                mj->ints[0] = std::fabs(std::remainder(levels[i], interval * 5)) < interval * 0.01 ? 1 : 0;
                a.out[1].push_back(Value::geometry(withAttributes(g, la->with(lv)->with(mj))));
            }
        }
        // Water outlines at the water's level (the sea at 0; the river along its bed).
        const auto shore = tf::fieldLines(t, water, 0.5, 0, true);
        for (const auto& l : shore) a.out[2].push_back(geometry(new ON_PolylineCurve(l)));
        // The water itself, flat: the sea a sheet over the whole square at the corner's height, the river over its wet
        // cells a little above its bed.
        if (p == "island" || p == "river") {
            MeshBuilder wb;
            wb.current = "water";
            const ON_Color blue(120, 168, 204);
            if (p == "island") {
                wb.quad(ON_3dPoint(t.x0, t.y0, corner.z), ON_3dPoint(t.x0 + t.width(), t.y0, corner.z),
                        ON_3dPoint(t.x0 + t.width(), t.y0 + t.length(), corner.z), ON_3dPoint(t.x0, t.y0 + t.length(), corner.z), blue);
            } else {
                double bed = 1e300;
                for (size_t i = 0; i < water.size(); ++i)
                    if (water[i] > 0) bed = std::min(bed, t.z[i]);
                const double level = bed + std::max(0.3, 0.012 * number(a.in[2]));
                for (int j = 0; j + 1 < t.ny; ++j)
                    for (int i = 0; i + 1 < t.nx; ++i) {
                        bool wet = false;
                        for (int dj = 0; dj < 2; ++dj)
                            for (int di = 0; di < 2; ++di) wet = wet || water[t.index(i + di, j + dj)] > 0;
                        if (!wet) continue;
                        const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
                        wb.quad(ON_3dPoint(x, y, level), ON_3dPoint(x + t.dx, y, level), ON_3dPoint(x + t.dx, y + t.dy, level), ON_3dPoint(x, y + t.dy, level), blue);
                    }
            }
            if (wb.mesh.m_F.Count()) {
                wb.finish();
                a.out[3].push_back(Value::geometry(std::make_shared<const ON_Mesh>(std::move(wb.mesh))));
            }
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "A ready-made landscape in one node: hills, valley, island or river (a meandering river in its valley), Size across and Height high, with noise and a little erosion so it reads as real ground, painted (water, shore, grass, high ground), with contours every Contours and the water's outline"));
    withLengths(k, {LengthMode::Model, {{"Size", 200, 1, 1, 0, "a terrain"}, {"Height", 24}, {"Cell", 2, 1, 0.05, 0, "a terrain cell"}, {"Contours", 2}}});  // card 46A
    return k;
}

std::vector<NodeKind> recipeKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(tileByRules());
    ks.push_back(terrainPreset());
    return ks;
}

}  // namespace

[[maybe_unused]] const bool recipeKindsAdded = addKindSource([] { return recipeKinds(); });

}  // namespace dn::nodes::kindlib

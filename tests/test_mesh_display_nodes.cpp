// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card M (docs/commands/mesh_display_nodes.md): the Colour value, colour spaces, point patterns (hulls,
// Voronoi, metaballs, trees, proximity, substrate, faceted domes), the new Mesh and Display node kinds, the display
// tags drawn by the preview and turned into object colours by Bake.
#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <set>

#include "core/Command.h"
#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/PointPatterns.h"
#include "core/PolyMesh.h"
#include "core/nodes/Bake.h"
#include "core/nodes/ColourSpaces.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;

namespace {

Data N(double d) { return {Value::number(d)}; }
Data I(long long i) { return {Value::integer(i)}; }
Data B(bool b) { return {Value::boolean(b)}; }
Data T(const char* s) { return {Value::text(s)}; }
Data P(double x, double y, double z) { return {Value::point(ON_3dPoint(x, y, z))}; }
Data V(double x, double y, double z) { return {Value::vector(ON_3dVector(x, y, z))}; }
Data C(int r, int g, int b) { return {Value::colour(ON_Color(r, g, b))}; }
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }

Data points(const std::vector<ON_3dPoint>& pts)
{
    Data d;
    for (const ON_3dPoint& p : pts) d.push_back(Value::point(p));
    return d;
}

std::vector<ON_3dPoint> randomPoints(int n, double size, bool flat, unsigned seed = 7)
{
    std::mt19937 g(seed);
    std::uniform_real_distribution<double> u(0, size);
    std::vector<ON_3dPoint> out;
    for (int i = 0; i < n; ++i) out.push_back(ON_3dPoint(u(g), u(g), flat ? 0 : u(g)));
    return out;
}

ON_Mesh* boxMesh(double x0, double y0, double z0, double s)
{
    std::array<ON_3dPoint, 8> c = {ON_3dPoint(x0, y0, z0),         ON_3dPoint(x0 + s, y0, z0),         ON_3dPoint(x0 + s, y0 + s, z0),
                                   ON_3dPoint(x0, y0 + s, z0),     ON_3dPoint(x0, y0, z0 + s),         ON_3dPoint(x0 + s, y0, z0 + s),
                                   ON_3dPoint(x0 + s, y0 + s, z0 + s), ON_3dPoint(x0, y0 + s, z0 + s)};
    return new ON_Mesh(meshFromPoly(polyFromMesh(*meshBox(c, 1, 1, 1))));
}

double polygonArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
    return a / 2;
}

struct Run {
    std::unique_ptr<Graph> g;
    NodeId id = 0;
    const NodeState* state() const { return g->state(id); }
    const Data& out(size_t i) const { return state()->outputs[i]; }
};

std::set<std::string>& ran()
{
    static std::set<std::string> s;
    return s;
}

Run run(const char* key, const std::map<std::string, Data>& set, bool expectOk = true)
{
    Run r;
    r.g = std::make_unique<Graph>();
    Document model;
    EvalContext ctx;
    ctx.model = &model;
    Evaluator ev(*r.g);
    r.id = r.g->add(key);
    CHECK(r.id);
    ran().insert(key);
    for (const auto& [n, d] : set) CHECK(r.g->setValue(r.id, n, d));
    ev.runAll(ctx);
    const NodeState* s = r.g->state(r.id);
    if (expectOk && s && !s->error.empty()) std::printf("  %s: %s\n", key, s->error.c_str());
    CHECK(s && (s->error.empty() == expectOk));
    return r;
}

const ON_Mesh* meshOut(const Run& r, size_t o = 0, size_t i = 0)
{
    const Data& d = r.out(o);
    if (d.size() <= i) return nullptr;
    const auto* g = d[i].asGeometry();
    return g && *g ? ON_Mesh::Cast(g->get()) : nullptr;
}

}  // namespace

TEST(mesh_display_1_colour_value)
{
    auto c = readColour("#ff8000");
    CHECK(c && c->Red() == 255 && c->Green() == 128 && c->Blue() == 0 && c->Alpha() == 0);
    c = readColour("#f80");
    CHECK(c && c->Red() == 255 && c->Green() == 136 && c->Blue() == 0);
    c = readColour("10, 20, 30, 128");
    CHECK(c && c->Red() == 10 && c->Blue() == 30 && 255 - c->Alpha() == 128);
    CHECK(colourText(*c) == "#0a141e80");
    c = readColour("Orange");
    CHECK(c && c->Red() == 255 && c->Green() == 128);
    CHECK(!readColour("#12345") && !readColour("300,0,0") && !readColour("nope"));
    // Conversions: text <-> colour, integer 0xRRGGBB <-> colour.
    auto v = convert(Value::text("#00ff00"), Type::Colour);
    CHECK(v && v->asColour() && v->asColour()->Green() == 255);
    CHECK(toText(Value::colour(ON_Color(1, 2, 3))) == "#010203");
    v = convert(Value::colour(ON_Color(1, 2, 3)), Type::Integer);
    CHECK(v && *v->asInteger() == 0x010203);
    v = convert(Value::integer(0x102030), Type::Colour);
    CHECK(v && v->asColour()->Red() == 0x10 && v->asColour()->Blue() == 0x30);
    CHECK(!convert(Value::point(ON_3dPoint(1, 2, 3)), Type::Colour));
    CHECK(std::string(typeName(Type::Colour)) == "Colour" && Value::colour(ON_Color(0, 0, 0)).type() == Type::Colour);
    // A colour set on a node goes to the file and back.
    Graph g;
    const NodeId sw = g.add("colour.swatch");
    CHECK(sw && g.setValue(sw, "Colour", C(12, 34, 56)));
    Graph back;
    std::string why;
    CHECK(readGraph(writeGraph(g), back, &why));
    const Data d = back.inputData(sw, "Colour");
    CHECK(d.size() == 1 && d[0].asColour() && d[0].asColour()->Green() == 34);
}

TEST(mesh_display_2_colour_spaces)
{
    using namespace dn::nodes::colours;
    auto near = [](const RGB& a, const RGB& b, double t = 1e-3) {
        return std::abs(a[0] - b[0]) < t && std::abs(a[1] - b[1]) < t && std::abs(a[2] - b[2]) < t;
    };
    CHECK(near(fromHSV(0, 1, 1), {1, 0, 0}) && near(fromHSV(1.0 / 3, 1, 1), {0, 1, 0}) && near(fromHSV(0.5, 0, 0.5), {0.5, 0.5, 0.5}));
    CHECK(near(fromHSL(2.0 / 3, 1, 0.5), {0, 0, 1}) && near(fromHSL(0, 0, 1), {1, 1, 1}));
    for (const RGB& c : {RGB{0.2, 0.4, 0.6}, RGB{0.9, 0.1, 0.3}, RGB{0.5, 0.5, 0.1}}) {
        const auto hsl = toHSL(c), hsv = toHSV(c), lab = toLab(c), xyz = toXYZ(c);
        CHECK(near(fromHSL(hsl[0], hsl[1], hsl[2]), c) && near(fromHSV(hsv[0], hsv[1], hsv[2]), c));
        CHECK(near(fromLab(lab[0], lab[1], lab[2]), c) && near(fromXYZ(xyz[0], xyz[1], xyz[2]), c));
    }
    const auto white = toLab({1, 1, 1});
    CHECK(std::abs(white[0] - 100) < 0.01 && std::abs(white[1]) < 0.01 && std::abs(white[2]) < 0.01);
    const auto wx = toXYZ({1, 1, 1});
    CHECK(std::abs(wx[0] - 0.9505) < 1e-3 && std::abs(wx[1] - 1) < 1e-3 && std::abs(wx[2] - 1.089) < 2e-3);
    CHECK(near(fromCMYK(0, 1, 1, 0), {1, 0, 0}) && near(fromCMYK(0, 0, 0, 1), {0, 0, 0}));
    CHECK(near(fromLCH(53.24, 0, 0), fromLab(53.24, 0, 0)));
    const ON_Color mid = gradientAt({{0, ON_Color(0, 0, 0)}, {1, ON_Color(200, 100, 50)}}, 0.5);
    CHECK(mid.Red() == 100 && mid.Green() == 50 && mid.Blue() == 25);
    CHECK(gradientAt({{0, ON_Color(1, 1, 1)}, {1, ON_Color(9, 9, 9)}}, -3).Red() == 1);
    // The nodes.
    const Run rgb = run("colour.rgb", {{"Red", I(10)}, {"Green", I(20)}, {"Blue", I(30)}, {"Alpha", I(255)}});
    CHECK(rgb.out(0)[0].asColour()->Red() == 10 && rgb.out(0)[0].asColour()->Alpha() == 0);
    run("colour.rgb", {{"Red", I(300)}}, false);
    const Run split = run("colour.split_argb", {{"Colour", C(255, 0, 51)}});
    CHECK(std::abs(*split.out(0)[0].asNumber() - 1) < 1e-9 && std::abs(*split.out(3)[0].asNumber() - 0.2) < 1e-9);
    const Run hsv = run("colour.split_ahsv", {{"Colour", C(0, 255, 0)}});
    CHECK(std::abs(*hsv.out(1)[0].asNumber() - 1.0 / 3) < 1e-9);
    const Run hsl = run("colour.split_ahsl", {{"Colour", C(0, 0, 255)}});
    CHECK(std::abs(*hsl.out(3)[0].asNumber() - 0.5) < 1e-9);
    for (const char* k : {"colour.swatch", "colour.rgb_f", "colour.hsl", "colour.hsv", "colour.cmyk", "colour.xyz", "colour.lab", "colour.lch"}) run(k, {});
    const Run grad = run("colour.gradient", {{"Parameter", N(5)}, {"Lower Limit", N(0)}, {"Upper Limit", N(10)},
                                             {"Colours", {Value::colour(ON_Color(0, 0, 0)), Value::colour(ON_Color(200, 200, 200))}}});
    CHECK(grad.out(0)[0].asColour()->Red() == 100);
    run("colour.gradient", {{"Preset", I(2)}});
    run("colour.gradient", {{"Preset", I(9)}}, false);
}

TEST(mesh_display_3_point_patterns)
{
    // Hulls.
    std::vector<ON_2dPoint> sq = {ON_2dPoint(0, 0), ON_2dPoint(2, 0), ON_2dPoint(2, 2), ON_2dPoint(0, 2), ON_2dPoint(1, 1), ON_2dPoint(1, 0)};
    const auto h = convexHull2D(sq);
    CHECK(h.size() == 4 && polygonArea({sq[size_t(h[0])], sq[size_t(h[1])], sq[size_t(h[2])], sq[size_t(h[3])]}) > 3.99);
    std::vector<ON_3dPoint> cube;
    for (int k = 0; k < 8; ++k) cube.push_back(ON_3dPoint(k & 1, (k >> 1) & 1, (k >> 2) & 1));
    for (const ON_3dPoint& p : randomPoints(50, 1, false)) cube.push_back(ON_3dPoint(0.05 + p.x * 0.9, 0.05 + p.y * 0.9, 0.05 + p.z * 0.9));
    const auto tris = convexHull3D(cube);
    CHECK(tris.size() == 12);
    double vol = 0;
    for (const auto& t : tris)
        vol += ON_DotProduct(ON_3dVector(cube[size_t(t[0])]), ON_CrossProduct(ON_3dVector(cube[size_t(t[1])]), ON_3dVector(cube[size_t(t[2])]))) / 6;
    CHECK(std::abs(vol - 1) < 1e-9);
    CHECK(convexHull3D({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(1, 1, 0)}).empty());
    // Voronoi: the cells fill the boundary.
    std::vector<ON_2dPoint> pts;
    for (const ON_3dPoint& p : randomPoints(200, 10, true)) pts.push_back(ON_2dPoint(p.x, p.y));
    const std::vector<ON_2dPoint> bound = {ON_2dPoint(-1, -1), ON_2dPoint(11, -1), ON_2dPoint(11, 11), ON_2dPoint(-1, 11)};
    const auto cells = voronoi2D(pts, bound, 0);
    double area = 0;
    for (const auto& c : cells) area += polygonArea(c);
    CHECK(cells.size() == 200 && std::abs(area - 144) < 1e-6);
    // Each cell holds its own point.
    for (size_t i = 0; i < cells.size(); i += 17) {
        bool in = true;
        for (size_t k = 0; k < cells[i].size(); ++k) {
            const ON_2dPoint& a = cells[i][k];
            const ON_2dPoint& b = cells[i][(k + 1) % cells[i].size()];
            in = in && (b.x - a.x) * (pts[i].y - a.y) - (b.y - a.y) * (pts[i].x - a.x) >= -1e-9;
        }
        CHECK(in);
    }
    const auto limited = voronoi2D(pts, bound, 0.3);
    for (const auto& c : limited) CHECK(polygonArea(c) <= 3.1462 * 0.09);  // within a 48-gon round the circle
    // 3D: the cells fill the box.
    const ON_BoundingBox box(ON_3dPoint(0, 0, 0), ON_3dPoint(4, 4, 4));
    const auto cells3 = voronoi3D(randomPoints(60, 4, false, 3), box);
    double v3 = 0;
    for (const auto& c : cells3) {
        const ON_Mesh m = cellMesh(c);
        CHECK(m.IsClosed());
        v3 += meshSignedVolume(m);
    }
    CHECK(std::abs(v3 - 64) < 1e-6);
    // Metaballs: one charge q gives a circle of radius sqrt(q / t).
    const auto rings = metaballOutlines({ON_2dPoint(0, 0)}, {4}, 1, 0.02);
    CHECK(rings.size() == 1);
    for (const ON_2dPoint& p : rings[0]) CHECK(std::abs(p.DistanceTo(ON_2dPoint(0, 0)) - 2) < 0.02);
    CHECK(rings[0].front().DistanceTo(rings[0].back()) < 1e-9);
    CHECK(metaballOutlines({ON_2dPoint(0, 0), ON_2dPoint(10, 0)}, {}, 1, 0.05).size() == 2);
    // Trees and neighbours.
    const TreeCells2D qt = quadTree(pts, true, 4);
    CHECK(qt.cells.size() >= 50 && std::none_of(qt.cellOf.begin(), qt.cellOf.end(), [](int c) { return c < 0; }));
    std::map<int, int> perCell;
    for (int c : qt.cellOf) ++perCell[c];
    for (const auto& [c, n] : perCell) CHECK(n <= 4);
    const TreeCells3D ot = ocTree(randomPoints(100, 5, false), false, 2);
    CHECK(ot.cells.size() >= 50);
    const auto near = proximity({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(3, 0, 0), ON_3dPoint(10, 0, 0)}, 2, 0, 5);
    CHECK(near[0] == std::vector<int>({1, 2}) && near[3].empty() && near[2] == std::vector<int>({1, 0}));
    // Substrate: the cracks stay inside the square and none crosses another.
    const auto cracks = substrate(bound, 40, {90}, 2, 5);
    CHECK(cracks.size() == 40);
    for (const auto& c : cracks)
        for (const ON_2dPoint& p : c) CHECK(p.x > -1 - 1e-6 && p.x < 11 + 1e-6 && p.y > -1 - 1e-6 && p.y < 11 + 1e-6);
    CHECK(substrate(bound, 40, {90}, 2, 5)[7][0] == cracks[7][0]);  // seeded: the same each time
    // Facet dome: a facet per point on the upper half.
    std::vector<ON_3dPoint> sphere;
    for (int i = 0; i < 40; ++i) {
        const double z = 1 - (i + 0.5) / 40.0, r = std::sqrt(1 - z * z), a = i * 2.39996;
        sphere.push_back(ON_3dPoint(r * std::cos(a), r * std::sin(a), z));
    }
    const auto facets = facetDome(sphere, ON_3dPoint::Origin, 5, ON_3dVector::ZAxis);
    CHECK(facets.size() == 40);
    for (const auto& f : facets)
        for (const ON_3dPoint& p : f) CHECK(p.z > -1e-9 && p.DistanceTo(ON_3dPoint::Origin) >= 5 - 1e-6);
}

TEST(mesh_display_4_mesh_kinds)
{
    ON_Mesh* box = boxMesh(0, 0, 0, 2);
    const Data boxD = G(box);
    // Closest point and evaluating at its parameter give the same point.
    const Run cp = run("mesh.closest_point", {{"Point", P(1, 1, 5)}, {"Mesh", boxD}});
    CHECK(cp.out(0)[0].asPoint()->DistanceTo(ON_3dPoint(1, 1, 2)) < 1e-9 && std::abs(*cp.out(3)[0].asNumber() - 3) < 1e-9);
    const Run ev = run("mesh.eval", {{"Mesh", boxD}, {"Parameter", {cp.out(2)[0]}}});
    CHECK(ev.out(0)[0].asPoint()->DistanceTo(ON_3dPoint(1, 1, 2)) < 1e-6 && ev.out(1)[0].asVector()->z > 0.99);
    run("mesh.eval", {{"Mesh", boxD}, {"Parameter", T("x")}}, false);
    CHECK(*run("mesh.inclusion", {{"Mesh", boxD}, {"Point", P(1, 1, 1)}}).out(0)[0].asBoolean());
    CHECK(!*run("mesh.inclusion", {{"Mesh", boxD}, {"Point", P(3, 1, 1)}}).out(0)[0].asBoolean());
    CHECK(!*run("mesh.inclusion", {{"Mesh", boxD}, {"Point", P(1, 1, 2)}, {"Strict", B(true)}}).out(0)[0].asBoolean());
    // Faces as indices.
    const Run df = run("mesh.deconstruct_face", {{"Face", T("4,5,6")}});
    CHECK(*df.out(3)[0].asInteger() == 6);
    CHECK(*run("mesh.quad_face", {}).out(0)[0].asText() == "0,1,2,3");
    CHECK(run("mesh.face_boundaries", {{"Mesh", boxD}}).out(0).size() == 6);
    const Run fc = run("mesh.face_circles", {{"Mesh", boxD}});
    CHECK(fc.out(0).size() == 6 && std::abs(*fc.out(2)[0].asNumber() - 2 * (2 - std::sqrt(2.0)) / std::sqrt(2.0)) < 1e-6);
    const Run ek = run("mesh.edge_kinds", {{"Mesh", boxD}});
    CHECK(ek.out(0).empty() && ek.out(1).size() == 12 && ek.out(2).empty());
    // Primitives.
    const Run pl = run("mesh.plane", {{"Width Count", I(3)}, {"Height Count", I(2)}});
    CHECK(meshOut(pl) && meshOut(pl)->m_F.Count() == 6 && std::abs(*pl.out(1)[0].asNumber() - 100) < 1e-9);
    const Run sp = run("mesh.sphere", {{"U Count", I(8)}, {"V Count", I(4)}});
    CHECK(meshOut(sp) && meshOut(sp)->m_V.Count() == 2 + 8 * 3 && meshOut(sp)->IsClosed() && meshSignedVolume(*meshOut(sp)) > 0);
    const Run qs = run("mesh.sphere_quad", {{"Count", I(3)}});
    CHECK(meshOut(qs) && meshOut(qs)->m_F.Count() == 54 && meshOut(qs)->IsClosed() && meshSignedVolume(*meshOut(qs)) > 0);
    // Colours.
    const Run mc = run("mesh.colours", {{"Mesh", boxD}, {"Colours", {Value::colour(ON_Color(255, 0, 0)), Value::colour(ON_Color(0, 0, 255))}}});
    CHECK(meshOut(mc) && meshOut(mc)->m_C.Count() == 8 && meshOut(mc)->m_C[1] == ON_Color(0, 0, 255));
    const Data colouredD = {mc.out(0)[0]};
    CHECK(run("mesh.vertex_colours", {{"Mesh", colouredD}}).out(0).size() == 8);
    const Run bl = run("mesh.blur", {{"Mesh", colouredD}, {"Iterations", I(3)}});
    CHECK(meshOut(bl) && meshOut(bl)->m_C[0] != ON_Color(255, 0, 0));
    const Run spr = run("mesh.spray", {{"Mesh", boxD}, {"Points", P(0, 0, 0)}, {"Colours", C(0, 200, 0)}});
    CHECK(meshOut(spr) && meshOut(spr)->m_C[0] == ON_Color(0, 200, 0));
    // Editing.
    CHECK(meshOut(run("mesh.cull_faces", {{"Mesh", boxD}, {"Pattern", {Value::boolean(true), Value::boolean(false)}}}))->m_F.Count() == 3);
    CHECK(meshOut(run("mesh.delete_faces", {{"Mesh", boxD}, {"Indices", {Value::integer(0), Value::integer(5)}}}))->m_F.Count() == 4);
    const Run dvRun = run("mesh.delete_vertices", {{"Mesh", boxD}, {"Indices", I(0)}});
    const ON_Mesh* dv = meshOut(dvRun);
    CHECK(dv && dv->m_F.Count() == 3 && dv->m_V.Count() == 7);
    CHECK(meshOut(run("mesh.cull_vertices", {{"Mesh", boxD}, {"Pattern", B(false)}}))->m_F.Count() == 6);
    ON_Mesh two(*box);
    two.Append(*boxMesh(5, 0, 0, 1));
    const Run dj = run("mesh.disjoint", {{"Mesh", G(new ON_Mesh(two))}});
    CHECK(dj.out(0).size() == 2);
    PolyMesh flipped = polyFromMesh(*box);
    std::reverse(flipped.f[2].begin(), flipped.f[2].end());
    const Run un = run("mesh.unify", {{"Mesh", G(new ON_Mesh(meshFromPoly(flipped)))}});
    CHECK(*un.out(1)[0].asInteger() == 1 && meshSignedVolume(*meshOut(un)) > 0);
    ON_Plane mid = ON_Plane::World_xy;
    mid.origin = ON_3dPoint(0, 0, 0.5);
    mid.UpdateEquation();
    const Run sl = run("mesh.split_plane", {{"Mesh", boxD}, {"Plane", {Value::plane(mid)}}});
    CHECK(meshOut(sl, 0) && meshOut(sl, 1) && polyFromMesh(*meshOut(sl, 0)).f.size() == 5 && polyFromMesh(*meshOut(sl, 1)).f.size() == 5);
    ON_Mesh jitter(*box);
    jitter.Append(*boxMesh(0.001, 0, 0, 2));
    const Run al = run("mesh.align_vertices", {{"Mesh", G(new ON_Mesh(jitter))}, {"Tolerance", N(0.01)}});
    CHECK(*al.out(1)[0].asInteger() == 16);
    // Rays: a plate under a smaller blocker.
    const Run plate = run("mesh.plane", {{"Width Count", I(4)}, {"Height Count", I(4)}});
    const Data plateD = {plate.out(0)[0]};
    const Run ex = run("mesh.exposure", {{"Mesh", plateD}, {"Rays", V(0, 0, -1)}, {"Obstructions", G(boxMesh(-1, -1, 3, 2))}});
    double lo = 1e9, hi = -1e9;
    for (const Value& v : ex.out(0)) lo = std::min(lo, *v.asNumber()), hi = std::max(hi, *v.asNumber());
    CHECK(ex.out(0).size() == 25 && std::abs(lo) < 1e-9 && std::abs(hi - 1) < 1e-9);
    const Run oc = run("mesh.occlusion", {{"Samples", points({ON_3dPoint(0, 0, 0), ON_3dPoint(4, 4, 0)})}, {"Obstructions", G(boxMesh(-1, -1, 3, 2))}});
    CHECK(*oc.out(0)[0].asInteger() == 1 && *oc.out(0)[1].asInteger() == 0);
    const Run sh = run("mesh.shadow", {{"Mesh", boxD}, {"Light", V(0, 0, -1)}});
    CHECK(sh.out(0).size() == 1);
    // Meshing surfaces.
    ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 2, 0), ON_3dPoint(0, 2, 0),
                             ON_3dPoint(0, 0, 2), ON_3dPoint(2, 0, 2), ON_3dPoint(2, 2, 2), ON_3dPoint(0, 2, 2)};
    const Data brep = G(ON_BrepBox(corners));
    const Run simple = run("mesh.simple", {{"Geometry", brep}});
    CHECK(meshOut(simple) && meshOut(simple)->m_F.Count() == 12 && meshOut(simple)->IsClosed() && std::abs(meshSignedVolume(*meshOut(simple)) - 8) < 1e-9);
    CHECK(meshOut(run("mesh.from_brep", {{"Geometry", brep}})));
    CHECK(meshOut(run("mesh.surface_uv", {{"Surface", brep}, {"U Count", I(2)}, {"V Count", I(3)}}))->m_F.Count() == 6);
    const Run tr = run("mesh.tri_remesh", {{"Geometry", boxD}, {"Length", N(0.5)}});
    CHECK(meshOut(tr) && meshOut(tr)->m_F.Count() > 50 && meshOut(tr, 1));
    CHECK(meshOut(run("mesh.quad_remesh", {{"Geometry", G(boxMesh(0, 0, 0, 2))}, {"Target Count", I(200)}})));
}

TEST(mesh_display_5_triangulation_kinds)
{
    const auto flat = randomPoints(40, 10, true);
    const Run dm = run("mesh.delaunay", {{"Points", points(flat)}});
    CHECK(meshOut(dm) && meshOut(dm)->m_F.Count() > 40);
    const Run de = run("mesh.delaunay_edges", {{"Points", points(flat)}});
    CHECK(de.out(0).size() == 40 && de.out(1).size() > 60);
    const Run h2 = run("mesh.convex_hull_2d", {{"Points", points(flat)}});
    CHECK(h2.out(0).size() == 1 && h2.out(2).size() >= 4);
    const Run h3 = run("mesh.convex_hull_3d", {{"Points", points(randomPoints(80, 5, false))}});
    CHECK(meshOut(h3) && meshOut(h3)->IsClosed() && meshSignedVolume(*meshOut(h3)) > 0);
    run("mesh.convex_hull_3d", {{"Points", points(flat)}}, false);
    const Run vo = run("mesh.voronoi", {{"Points", points(flat)}});
    CHECK(vo.out(0).size() == 40);
    const Run v3 = run("mesh.voronoi_3d", {{"Points", points(randomPoints(20, 5, false))}});
    CHECK(v3.out(0).size() == 20 && v3.out(1).size() == 1);
    CHECK(meshOut(run("mesh.voronoi_cell", {{"Point", P(0, 0, 0)}, {"Neighbours", points({ON_3dPoint(2, 0, 0), ON_3dPoint(-2, 0, 0)})}})));
    const Run vg = run("mesh.voronoi_groups", {{"Generation 1", points({ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)})},
                                               {"Generation 2", points({ON_3dPoint(5, 5, 0), ON_3dPoint(5, -5, 0)})}});
    CHECK(vg.out(0).size() == 2 && vg.out(1).size() == 4 && vg.out(2).empty());
    const Run mb = run("mesh.metaball", {{"Points", points({ON_3dPoint(0, 0, 0), ON_3dPoint(3, 0, 0)})}, {"Threshold", N(0.5)}});
    CHECK(mb.out(0).size() == 1);  // the two blobs merge at this threshold
    const Run mp = run("mesh.metaball_point", {{"Points", points({ON_3dPoint(0, 0, 0)})}, {"Point", P(2, 0, 0)}});
    CHECK(std::abs(*mp.out(1)[0].asNumber() - 0.25) < 1e-9 && mp.out(0).size() == 1);
    const Run qt = run("mesh.quadtree", {{"Points", points(flat)}, {"Group", I(3)}});
    CHECK(!qt.out(0).empty() && qt.out(1).size() == 40);
    const Run ot = run("mesh.octree", {{"Points", points(randomPoints(30, 5, false))}});
    CHECK(ot.out(0).size() >= 8 && ot.out(1).size() == 30);
    const Run p2 = run("mesh.proximity_2d", {{"Points", points(flat)}, {"Group", I(2)}});
    CHECK(p2.out(1).size() == 40 && p2.out(0).size() >= 40);
    CHECK(run("mesh.proximity_3d", {{"Points", points(flat)}}).out(1).size() == 40);
    ON_Polyline sq;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(0, 0, 0)}) sq.Append(p);
    const Run su = run("mesh.substrate", {{"Border", G(new ON_PolylineCurve(sq))}, {"Count", I(30)}});
    CHECK(su.out(0).size() == 30);
    std::vector<ON_3dPoint> dome;
    for (int i = 0; i < 30; ++i) {
        const double z = 1 - (i + 0.5) / 30.0, r = std::sqrt(1 - z * z), a = i * 2.39996;
        dome.push_back(ON_3dPoint(r * std::cos(a), r * std::sin(a), z));
    }
    const Run fd = run("mesh.facet_dome", {{"Points", points(dome)}});
    CHECK(fd.out(0).size() == 30 && meshOut(fd, 1));
}

TEST(mesh_display_6_display_kinds_preview_bake)
{
    // Random points -> Voronoi -> Area -> Gradient by area -> Custom Preview; a legend beside; Bake keeps the colours.
    Document model;
    EvalContext ctx;
    ctx.model = &model;
    Graph g;
    Evaluator ev(g);
    const NodeId vo = g.add("mesh.voronoi"), area = g.add("srf.area"), bounds = g.add("math.bounds"), grad = g.add("colour.gradient"),
                 cp = g.add("disp.custom_preview"), lg = g.add("disp.legend");
    CHECK(vo && area && bounds && grad && cp && lg);
    for (const char* k : {"mesh.voronoi", "colour.gradient", "disp.custom_preview", "disp.legend"}) ran().insert(k);
    CHECK(g.setValue(vo, "Points", points(randomPoints(12, 10, true, 11))));
    CHECK(g.connect(vo, "Cells", area, "Geometry"));
    CHECK(g.connect(area, "Area", bounds, "Numbers"));
    CHECK(g.connect(bounds, "Start", grad, "Lower Limit") && g.connect(bounds, "End", grad, "Upper Limit"));
    CHECK(g.connect(area, "Area", grad, "Parameter"));
    CHECK(g.connect(vo, "Cells", cp, "Geometry") && g.connect(grad, "Colour", cp, "Colour"));
    CHECK(g.setValue(lg, "Colours", {Value::colour(ON_Color(40, 60, 200)), Value::colour(ON_Color(220, 40, 30))}));
    CHECK(g.setValue(lg, "Tags", {Value::text("small"), Value::text("large")}));
    ev.runAll(ctx);
    for (NodeId id : {vo, area, bounds, grad, cp, lg}) {
        if (!g.state(id)->error.empty()) std::printf("  node %d: %s\n", int(id), g.state(id)->error.c_str());
        CHECK(g.state(id)->error.empty());
    }
    const auto shown = g.geometryOf(cp);
    CHECK(shown.size() == 24);  // each cell's curve and its fill
    std::set<unsigned> colours;
    for (const auto& s : shown) {
        ON_Color c;
        CHECK(display::colourOf(*s, c));
        colours.insert(unsigned(c));
    }
    CHECK(colours.size() >= 6);
    // The preview draws each in its colour; the legend goes to the overlay.
    Preview pv;
    display::DisplayOverlay ov;
    for (const auto& s : shown) CHECK(display::displayPreview(s, false, ON_Color(240, 136, 26), pv, ov));
    for (const auto& s : g.geometryOf(lg)) CHECK(display::displayPreview(s, false, ON_Color(240, 136, 26), pv, ov));
    // A legend row with no words (fewer tags than colours) is drawn too.
    const Run bare = run("disp.legend", {{"Colours", C(1, 2, 3)}});
    for (const auto& s : bare.g->geometryOf(bare.id)) CHECK(display::displayPreview(s, false, ON_Color(0, 0, 0), pv, ov));
    CHECK(ov.legend.size() == 3 && ov.legend[2].text.empty());
    ov.legend.pop_back();
    CHECK(pv.marks.size() == 24 && pv.meshes.size() >= 12 && ov.legend.size() == 2 && ov.legend[1].text == "large");
    // Bake: 24 objects in their colours; the legend makes none.
    const auto ids = bake(g, {cp, lg}, model);
    CHECK(ids.size() == 24 && model.objects().size() == 24);
    std::set<unsigned> baked;
    for (const Object& o : model.objects()) {
        CHECK(o.color != ON_Color::UnsetColor);
        baked.insert(unsigned(o.color));
        ON_wString tag;
        CHECK(!o.geometry->GetUserString(L"dnurbs.display_colour", tag));
    }
    CHECK(baked == colours);

    // Every other display kind runs and draws.
    auto draws = [](const Run& r, size_t o = 0) {
        Preview p;
        display::DisplayOverlay overlay;
        int n = 0;
        for (const auto& s : r.g->geometryOf(r.id)) n += display::displayPreview(s, false, ON_Color(240, 136, 26), p, overlay) ? 1 : 0;
        (void)o;
        return std::make_pair(n, overlay);
    };
    ON_Polyline sq;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(4, 0, 0), ON_3dPoint(4, 4, 0), ON_3dPoint(0, 4, 0), ON_3dPoint(0, 0, 0)}) sq.Append(p);
    const Data square = G(new ON_PolylineCurve(sq));
    const Data line = G(new ON_LineCurve(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0))));
    CHECK(draws(run("disp.curve_preview", {{"Curve", line}, {"Thickness", N(4)}})).first == 1);
    const auto dot = draws(run("disp.dot", {{"Point", P(1, 2, 3)}}));
    CHECK(dot.second.symbols.size() == 1 && dot.second.symbols[0].style == 0);
    CHECK(draws(run("disp.cloud", {})).second.symbols[0].style == int(display::SymbolStyle::Blob));
    const auto sym = draws(run("disp.symbol", {{"Shape", I(6)}, {"Edge", C(0, 0, 0)}}));
    CHECK(sym.second.symbols[0].style == 6 && sym.second.symbols[0].hasEdge);
    run("disp.symbol", {{"Shape", I(12)}}, false);
    const auto tags = draws(run("disp.point_list", {{"Points", points({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(2, 0, 0)})}}));
    CHECK(tags.second.tags.size() == 3 && tags.second.tags[2].text == "2" && !tags.second.tags[2].boxed);
    CHECK(draws(run("disp.point_order", {{"Points", points({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(2, 1, 0)})}})).first == 6);
    CHECK(draws(run("disp.vector", {{"Vector", V(0, 0, 5)}})).first == 3);
    const auto dim = draws(run("disp.dim_line", {{"Line", line}, {"Size", N(2)}}));
    CHECK(dim.first == 1 && dim.second.tags.size() == 1 && dim.second.tags[0].text == "10.00");
    CHECK(draws(run("disp.dim_line", {{"Line", line}, {"Text", T("width")}})).second.tags[0].text == "width");
    CHECK(draws(run("disp.dim_aligned", {})).first == 1);
    CHECK(draws(run("disp.dim_serial", {{"Line", line}, {"Points", points({ON_3dPoint(0, 1, 0), ON_3dPoint(3, 2, 0), ON_3dPoint(10, -1, 0)})}})).first == 2);
    const auto ang = draws(run("disp.dim_angular", {}));
    CHECK(ang.first == 1 && ang.second.tags.size() == 1 && ang.second.tags[0].text.find("90") != std::string::npos);
    CHECK(draws(run("disp.dim_arc", {{"Arc", G(new ON_ArcCurve(ON_Arc(ON_Circle(ON_3dPoint::Origin, 5), ON_PI / 2)))}})).first == 1);
    CHECK(draws(run("disp.dim_circular", {{"Circle", G(new ON_ArcCurve(ON_Circle(ON_3dPoint::Origin, 5)))}})).first == 1);
    CHECK(draws(run("disp.dim_mesh_angles", {{"Mesh", G(boxMesh(0, 0, 0, 1))}})).first == 24);
    CHECK(draws(run("disp.dim_marker", {{"Line", line}, {"Text", T("here")}})).first == 1);
    CHECK(draws(run("disp.hatch_pattern", {{"Boundaries", square}, {"Pattern", I(2)}})).first == 1);
    const Run gh = run("disp.hatch_gradient", {{"Boundaries", square}, {"Axis", line}});
    Preview gp;
    display::DisplayOverlay go;
    CHECK(display::displayPreview(gh.g->geometryOf(gh.id)[0], false, ON_Color(0, 0, 0), gp, go) && gp.meshes.size() >= 10);
    ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 2, 0), ON_3dPoint(0, 2, 0),
                             ON_3dPoint(0, 0, 2), ON_3dPoint(2, 0, 2), ON_3dPoint(2, 2, 2), ON_3dPoint(0, 2, 2)};
    const Run m2 = run("disp.make2d", {{"Geometry", G(ON_BrepBox(corners))}, {"Standard View", T("Front")}});
    CHECK(m2.out(0).size() >= 4);
    run("disp.make2d", {{"Geometry", G(ON_BrepBox(corners))}, {"Standard View", T("Sideways")}}, false);
    CHECK(run("disp.make2d", {{"Geometry", G(ON_BrepBox(corners))}, {"Perspective", B(true)}, {"Hidden Lines", B(true)}, {"View", {Value::plane(ON_Plane(ON_3dPoint(1, 1, 12), ON_3dVector::ZAxis))}}}).out(0).size() >= 4);
    // A vertex-coloured mesh is drawn in groups of its colours.
    const Run mc = run("mesh.colours", {{"Mesh", G(boxMesh(0, 0, 0, 1))}, {"Colours", {Value::colour(ON_Color(255, 0, 0)), Value::colour(ON_Color(0, 0, 255))}}});
    Preview mp;
    display::DisplayOverlay mo;
    CHECK(display::displayPreview(mc.g->geometryOf(mc.id)[0], false, ON_Color(0, 0, 0), mp, mo) && mp.meshes.size() >= 1);
    // Baking dimensions and hatches gives dimensions and hatches, in their colours.
    Document m3;
    Graph g3;
    const NodeId d3 = g3.add("disp.dim_line"), h3 = g3.add("disp.hatch_pattern");
    g3.setValue(d3, "Line", line);
    g3.setValue(d3, "Colour", C(200, 0, 0));
    g3.setValue(h3, "Boundaries", square);
    g3.setValue(h3, "Colour", C(0, 100, 0));
    Evaluator e3(g3);
    EvalContext c3;
    c3.model = &m3;
    e3.runAll(c3);
    CHECK(bake(g3, {d3, h3}, m3).size() == 2);
    CHECK(ON_DimLinear::Cast(m3.objects()[0].geometry.get()) && m3.objects()[0].color == ON_Color(200, 0, 0));
    CHECK(ON_Hatch::Cast(m3.objects()[1].geometry.get()) && m3.objects()[1].color == ON_Color(0, 100, 0));
}

TEST(mesh_display_7_every_kind_ran_and_described)
{
    // Every kind this card adds ran in the tests above and has a sentence for the library. The suite also runs in parts
    // (DNURBS_TEST_SLICE), and a part may begin between those tests and this one: those not run here are run first.
    if (!ran().count("colour.swatch")) mesh_display_1_colour_value();
    if (!ran().count("colour.rgb")) mesh_display_2_colour_spaces();
    if (!ran().count("mesh.eval")) mesh_display_4_mesh_kinds();
    if (!ran().count("mesh.delaunay")) mesh_display_5_triangulation_kinds();
    if (!ran().count("disp.legend")) mesh_display_6_display_kinds_preview_bake();
    int ours = 0;
    for (const NodeKind& k : nodeKinds()) {
        const bool mine = k.key.rfind("colour.", 0) == 0 || k.key.rfind("disp.", 0) == 0 ||
                          (k.key.rfind("mesh.", 0) == 0 && k.category == "Mesh" && !kindDescription(k.key).empty() && ran().count(k.key));
        if (!mine) continue;
        ++ours;
        if (!ran().count(k.key)) std::printf("  not run: %s\n", k.key.c_str());
        CHECK(ran().count(k.key));
        CHECK(!kindDescription(k.key).empty());
    }
    CHECK(ours >= 80);
    CHECK(std::find(basicCategories().begin(), basicCategories().end(), "Display") != basicCategories().end());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS (docs/commands/three_js_scripts.md): where the ES2016 three.js module is, three.js meshes made into
// openNURBS meshes, and the reference and examples describe_script_api name=three gives. The script side (the lazy
// global THREE, dn.addThree walking a scene) is JavaScript in code/CodeApi.cpp's prelude; the engine's native functions
// (three, threeMeshes) are in code/CodeEngine.cpp.
#include "code/CodeThree.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "opennurbs.h"

namespace dn::code {

QString threeModulePath()
{
    static const QString file = QStringLiteral("build-es2016/three.core.es2016.mjs");
    QStringList roots;
#ifdef DNURBS_SOURCE_DIR
    roots << QStringLiteral(DNURBS_SOURCE_DIR "/third_party/three");  // a build run from its sources, the tests
#endif
    if (QCoreApplication::instance()) {
        const QString app = QCoreApplication::applicationDirPath();
        roots << app + QStringLiteral("/../Resources/render/three")  // the Mac app (copied there with the render window's)
              << app + QStringLiteral("/render/three");              // beside the program (Windows, later)
    }
    for (const QString& r : roots) {
        const QString p = QDir::cleanPath(r + u'/' + file);
        if (QFileInfo(p).isFile()) return p;
    }
    return {};
}

namespace {
QLoggingCategory::CategoryFilter previousFilter = nullptr;
void threeFilter(QLoggingCategory* c)
{
    if (previousFilter) previousFilter(c);
    if (qstrcmp(c->categoryName(), "qt.qml.usedbeforedeclared") == 0) c->setEnabled(QtWarningMsg, false);
}
}  // namespace

void quietThreeWarnings()
{
    // Compiling the module warns 155 times that three.js's own constants are used before their declaration (harmless:
    // they are read later, when functions run); only that category, once per process, the filter before it kept.
    static const bool once = [] {
        previousFilter = QLoggingCategory::installFilter(threeFilter);
        return true;
    }();
    (void)once;
}

namespace {

struct Key {
    std::array<std::uint32_t, 6> bits{};
    bool operator==(const Key& o) const { return bits == o.bits; }
};
struct KeyHash {
    size_t operator()(const Key& k) const
    {
        std::uint64_t h = 1469598103934665603ull;
        for (std::uint32_t b : k.bits) h = (h ^ b) * 1099511628211ull;
        return size_t(h);
    }
};

std::uint32_t bitsOf(float f)
{
    if (f == 0.0f) f = 0.0f;  // -0 and +0 are one place
    std::uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace

ThreeMeshMade meshFromThree(const ThreeMeshData& in, bool yUp, double scale)
{
    ThreeMeshMade out;
    const qsizetype count = in.positions.size() / 12;
    if (count < 3) {
        out.why = QStringLiteral("fewer than 3 vertices");
        return out;
    }
    const float* pos = reinterpret_cast<const float*>(in.positions.constData());
    const bool haveNormals = in.normals.size() == in.positions.size();
    const float* nor = haveNormals ? reinterpret_cast<const float*>(in.normals.constData()) : nullptr;
    const qsizetype corners = in.index.isEmpty() ? count - count % 3 : (in.index.size() / 4) - (in.index.size() / 4) % 3;
    const std::uint32_t* idx = in.index.isEmpty() ? nullptr : reinterpret_cast<const std::uint32_t*>(in.index.constData());

    // three.js's frame to the model's: Y-up to Z-up is (x, y, z) -> (x, -z, y), a turn (no mirror), then the scale.
    auto place = [&](const float* v) {
        const double x = v[0], y = v[1], z = v[2];
        return yUp ? ON_3dPoint(x * scale, -z * scale, y * scale) : ON_3dPoint(x * scale, y * scale, z * scale);
    };
    auto turn = [&](const float* v) {
        const double x = v[0], y = v[1], z = v[2];
        ON_3dVector n = yUp ? ON_3dVector(x, -z, y) : ON_3dVector(x, y, z);
        return n;
    };

    auto mesh = std::make_unique<ON_Mesh>(int(corners / 3), int(std::min<qsizetype>(count, corners)), haveNormals, false);
    std::unordered_map<Key, int, KeyHash> seen;
    seen.reserve(size_t(corners));
    auto vertexOf = [&](std::uint32_t i) {
        Key k;
        for (int c = 0; c < 3; ++c) k.bits[size_t(c)] = bitsOf(pos[3 * i + c]);
        if (nor)
            for (int c = 0; c < 3; ++c) k.bits[size_t(3 + c)] = bitsOf(nor[3 * i + c]);
        auto [it, fresh] = seen.emplace(k, mesh->m_V.Count());
        if (fresh) {
            mesh->m_V.Append(ON_3fPoint(place(pos + 3 * i)));
            if (nor) {
                ON_3dVector n = turn(nor + 3 * i);
                if (!n.IsValid() || !n.Unitize()) n = ON_3dVector::ZeroVector;
                mesh->m_N.Append(ON_3fVector(n));
            }
        }
        return it->second;
    };
    bool badNormal = false;
    for (qsizetype t = 0; t + 2 < corners; t += 3) {
        std::uint32_t c[3];
        bool ok = true;
        for (int j = 0; j < 3; ++j) {
            c[j] = idx ? idx[t + j] : std::uint32_t(t + j);
            if (qsizetype(c[j]) >= count) ok = false;
        }
        if (ok)
            for (int j = 0; j < 3 && ok; ++j)
                for (int k = 0; k < 3; ++k)
                    if (!std::isfinite(pos[3 * c[j] + k])) ok = false;
        if (ok) {
            const ON_3dPoint a = place(pos + 3 * c[0]), b = place(pos + 3 * c[1]), d = place(pos + 3 * c[2]);
            const ON_3dVector e1 = b - a, e2 = d - a;
            const double area2 = ON_CrossProduct(e1, e2).Length();
            const double longest = std::max({e1.Length(), e2.Length(), d.DistanceTo(b)});
            if (!(longest > 0) || !(area2 > 1e-12 * longest * longest)) ok = false;
        }
        if (!ok) {
            ++out.dropped;
            continue;
        }
        int v[3] = {vertexOf(c[0]), vertexOf(c[1]), vertexOf(c[2])};
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) {  // two corners at one place (with one normal): no area
            ++out.dropped;
            continue;
        }
        if (in.flip) std::swap(v[1], v[2]);
        mesh->SetTriangle(mesh->m_F.Count(), v[0], v[1], v[2]);
        ++out.triangles;
    }
    if (out.triangles == 0) {
        out.why = QStringLiteral("no triangle with an area");
        return out;
    }
    for (int i = 0; i < mesh->m_N.Count() && !badNormal; ++i)
        if (mesh->m_N[i].IsZero()) badNormal = true;
    if (!nor || badNormal || mesh->m_N.Count() != mesh->m_V.Count()) {
        mesh->m_N.Destroy();
        mesh->ComputeVertexNormals();
    }
    mesh->ComputeFaceNormals();
    mesh->BoundingBox();
    if (!mesh->IsValid()) {
        mesh->m_N.Destroy();
        mesh->ComputeVertexNormals();
        if (!mesh->IsValid()) {
            out.why = QStringLiteral("the mesh made is not valid");
            return out;
        }
    }
    out.mesh = std::move(mesh);
    return out;
}

namespace {

const ThreeExample kExamples[] = {
    {"lathe_vase", "A vase turned on a lathe (LatheGeometry), as a mesh",
     "// A profile (radius, height) turned round three.js's up axis: Y there, Z in the model.\n"
     "const pts = [new THREE.Vector2(0, 0)];\n"
     "for (let i = 0; i <= 20; i++) {\n"
     "  const t = i / 20;\n"
     "  pts.push(new THREE.Vector2(30 + 18 * Math.sin(t * Math.PI * 1.6) - 10 * t, t * 120));\n"
     "}\n"
     "const vase = new THREE.Mesh(new THREE.LatheGeometry(pts, 48));\n"
     "// as: 'mesh': three.js's triangles (the default 'auto' revolves the profile as a NURBS solid).\n"
     "return dn.addThree(vase, { as: 'mesh', name: 'Vase', color: [196, 120, 80] });"},
    {"torus_knot", "A torus knot with a coloured material: a NURBS solid, a circle swept along the knot's curve",
     "const knot = new THREE.Mesh(\n"
     "  new THREE.TorusKnotGeometry(40, 12, 160, 20, 2, 3),\n"
     "  new THREE.MeshStandardMaterial({ color: 0x2f7fd0 }));\n"
     "knot.position.set(0, 60, 0);  // 60 up: three.js's Y is the model's Z\n"
     "// Rebuilt the way it is generated, and measured against three.js's own vertices (parts[0].deviation).\n"
     "// as: 'mesh' gives three.js's triangles.\n"
     "const r = dn.addThree(knot, { name: 'Knot' });\n"
     "return [r.id, r.parts[0].kind, r.parts[0].deviation];"},
    {"holed_plate", "A rounded plate with four holes, extruded with a bevel (ExtrudeGeometry), as a mesh",
     "const w = 120, d = 80, r = 8;\n"
     "const s = new THREE.Shape();\n"
     "s.moveTo(-w / 2 + r, -d / 2);\n"
     "s.lineTo(w / 2 - r, -d / 2); s.absarc(w / 2 - r, -d / 2 + r, r, -Math.PI / 2, 0, false);\n"
     "s.lineTo(w / 2, d / 2 - r); s.absarc(w / 2 - r, d / 2 - r, r, 0, Math.PI / 2, false);\n"
     "s.lineTo(-w / 2 + r, d / 2); s.absarc(-w / 2 + r, d / 2 - r, r, Math.PI / 2, Math.PI, false);\n"
     "s.lineTo(-w / 2, -d / 2 + r); s.absarc(-w / 2 + r, -d / 2 + r, r, Math.PI, 1.5 * Math.PI, false);\n"
     "for (const [x, y] of [[-35, -20], [35, -20], [-35, 20], [35, 20]]) {\n"
     "  const h = new THREE.Path();\n"
     "  h.absarc(x, y, 7, 0, Math.PI * 2, true);\n"
     "  s.holes.push(h);\n"
     "}\n"
     "const g = new THREE.ExtrudeGeometry(s, { depth: 10, bevelEnabled: true, bevelThickness: 2, bevelSize: 2, bevelSegments: 3, curveSegments: 16 });\n"
     "// three.js extrudes along its Z; yUp: false keeps its axes as the model's, so the plate lies on XY, 10 thick up Z.\n"
     "// as: 'mesh' keeps three.js's triangles; leave it out (the default 'auto') for a NURBS solid with the bevel rounded.\n"
     "return dn.addThree(g, { as: 'mesh', name: 'Plate', yUp: false });"},
    {"tube_on_curve", "A tube along a Catmull-Rom curve (TubeGeometry), as a mesh",
     "const c = new THREE.CatmullRomCurve3([\n"
     "  new THREE.Vector3(0, 0, 0), new THREE.Vector3(60, 40, 20),\n"
     "  new THREE.Vector3(120, 10, -30), new THREE.Vector3(180, 60, 0)]);\n"
     "const tube = new THREE.Mesh(new THREE.TubeGeometry(c, 80, 6, 16, false),\n"
     "  new THREE.MeshStandardMaterial({ color: '#c8a040' }));\n"
     "return dn.addThree(tube, { as: 'mesh', name: 'Rail' });  // the default 'auto': a NURBS pipe"},
    {"group_row", "A Group of spheres, turned as one, on a layer and in a group (NURBS spheres: the default as 'auto')",
     "const row = new THREE.Group();\n"
     "for (let i = 0; i < 5; i++) {\n"
     "  const m = new THREE.Mesh(new THREE.SphereGeometry(10, 24, 16));\n"
     "  m.position.set(i * 30, 10, 0);\n"
     "  row.add(m);\n"
     "}\n"
     "row.rotation.y = Math.PI / 6;  // about three.js's up axis: the model's Z\n"
     "const r = dn.addThree(row, { layer: 'Spheres', group: 'Row' });\n"
     "return r.ids.length;"},
    // Card THREE-JS2: as: 'nurbs', add-ons, fonts.
    {"svg_logo_nurbs", "An SVG logo (SVGLoader) extruded as NURBS solids, its curves exact",
     "const { SVGLoader } = dn.three.addon('loaders/SVGLoader');\n"
     "// The SVG as text (a file: dn.readText('/path/logo.svg'), Full permission only).\n"
     "const svg = `<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 100\">\n"
     "  <path fill=\"#d03a2a\" d=\"M10 90 L50 10 L90 90 Z M50 40 L35 75 L65 75 Z\"/>\n"
     "  <circle cx=\"145\" cy=\"50\" r=\"40\" fill=\"#2a62c8\"/>\n"
     "  <path fill=\"#f0c020\" d=\"M120 50 C120 20 170 20 170 50 C170 80 120 80 120 50 Z\"/>\n"
     "</svg>`;\n"
     "const data = new SVGLoader().parse(svg);\n"
     "const logo = new THREE.Group();\n"
     "data.paths.forEach((p, i) => {\n"
     "  for (const shape of p.toShapes()) {\n"
     "    const g = new THREE.ExtrudeGeometry(shape, { depth: 6 + 4 * i, bevelEnabled: false });\n"
     "    logo.add(new THREE.Mesh(g, new THREE.MeshStandardMaterial({ color: p.color })));\n"
     "  }\n"
     "});\n"
     "logo.scale.y = -1;  // SVG's y runs down the page\n"
     "// yUp false: the logo lies on the XY plane, its depth up Z; as 'nurbs': lines, arcs and Bezier curves as they are.\n"
     "const r = dn.addThree(logo, { as: 'nurbs', yUp: false, name: 'Logo' });\n"
     "return r.parts.map(p => [p.geometry, p.kind, p.exact]);"},
    {"nurbs_solids", "A rounded box, a lathe vase and a plate with a hole, as NURBS solids",
     "const { RoundedBoxGeometry } = dn.three.addon('geometries/RoundedBoxGeometry');\n"
     "const box = new THREE.Mesh(new RoundedBoxGeometry(60, 40, 60, 4, 8));\n"
     "box.position.set(-90, 20, 0);\n"
     "// A lathe from a smooth profile: give the curve as userData.profile (or {profile}) and it is revolved exactly.\n"
     "const profile = new THREE.SplineCurve([[0, 0], [28, 0], [34, 30], [18, 70], [24, 100], [0, 100]].map(p => new THREE.Vector2(...p)));\n"
     "const lathe = new THREE.LatheGeometry(profile.getPoints(60), 48);\n"
     "lathe.userData.profile = profile;\n"
     "const vase = new THREE.Mesh(lathe);\n"
     "const plate = new THREE.Shape();\n"
     "plate.moveTo(0, 0); plate.lineTo(80, 0); plate.lineTo(80, 50); plate.lineTo(0, 50); plate.closePath();\n"
     "const hole = new THREE.Path(); hole.absarc(40, 25, 14, 0, Math.PI * 2, true); plate.holes.push(hole);\n"
     "const slab = new THREE.Mesh(new THREE.ExtrudeGeometry(plate, { depth: 12, bevelEnabled: true, bevelThickness: 3, bevelSize: 3, bevelSegments: 1 }));\n"
     "slab.rotation.x = -Math.PI / 2;  // lie flat: three.js's Shape is in its XY plane\n"
     "slab.position.set(60, 0, 25);\n"
     "const scene = new THREE.Group(); scene.add(box, vase, slab);\n"
     "const r = dn.addThree(scene, { as: 'nurbs' });\n"
     "return r.parts.map(p => p.geometry + ': ' + p.as + ' ' + p.kind + (p.note ? ' (' + p.note + ')' : ''));"},
    {"nurbs_surface", "A NURBSSurface (the add-on) as a NURBS surface, its knots and weights as they are",
     "const { NURBSSurface } = dn.three.addon('curves/NURBSSurface');\n"
     "const pts = [];\n"
     "for (let i = 0; i < 5; i++) {\n"
     "  const row = [];\n"
     "  for (let j = 0; j < 4; j++) row.push(new THREE.Vector4(i * 30, 20 * Math.sin(i + j), j * 30, j === 1 ? 2 : 1));\n"
     "  pts.push(row);\n"
     "}\n"
     "const s = new NURBSSurface(3, 3, [0, 0, 0, 0, 0.5, 1, 1, 1, 1], [0, 0, 0, 0, 1, 1, 1, 1], pts);\n"
     "const r = dn.addThree(s, { name: 'Canopy' });\n"
     "return [r.parts[0].kind, dn.get(r.id).family];"},
    {"text_font", "3D text with a system font (TextGeometry and dn.three.font), as exact NURBS letters",
     "const { TextGeometry } = dn.three.addon('geometries/TextGeometry');\n"
     "const font = dn.three.font('Helvetica', { weight: 700 });\n"
     "const g = new TextGeometry('Sophicfire', { font, size: 30, depth: 8, bevelEnabled: false });\n"
     "g.center();\n"
     "const r = dn.addThree(new THREE.Mesh(g, new THREE.MeshStandardMaterial({ color: 0x303840 })), { as: 'nurbs', name: 'Title', group: 'Title' });\n"
     "return r.made.length;"},
    {"parametric_surface", "ParametricGeometry rebuilt as a NURBS surface through its function's points, with how far off it is",
     "const { ParametricGeometry } = dn.three.addon('geometries/ParametricGeometry');\n"
     "// A smooth function of u, v (0..1): a surface through its points, checked against other points of the function.\n"
     "const wave = (u, v, target) => target.set(120 * u, 10 * Math.sin(2 * Math.PI * u) * Math.cos(Math.PI * v), 80 * v);\n"
     "const a = dn.addThree(new THREE.Mesh(new ParametricGeometry(wave, 20, 10)), { name: 'Wave' });\n"
     "// three.js's klein has a crease: no smooth surface follows it within the tolerance. 'auto' keeps the mesh and\n"
     "// says why (meshed); as: 'nurbs' makes the surface and gives the deviation.\n"
     "const { klein } = dn.three.addon('geometries/ParametricFunctions');\n"
     "const g = new ParametricGeometry(klein, 60, 30);\n"
     "g.scale(4, 4, 4); g.translate(200, 0, 0);\n"
     "const b = dn.addThree(new THREE.Mesh(g), { as: 'nurbs', name: 'Klein' });\n"
     "return [a.parts[0].as, a.parts[0].deviation, b.parts[0].as, b.parts[0].deviation];"},
    {"rebuild_from_triangles", "A mesh with no way of generating it (vertices moved by hand) made NURBS from its triangles",
     "const g = new THREE.SphereGeometry(20, 48, 32), p = g.getAttribute('position');\n"
     "for (let i = 0; i < p.count; i++) p.setX(i, p.getX(i) * (1 + 0.3 * Math.sin(p.getY(i) / 6)));\n"
     "// as: 'rebuild': exact forms and forms with a way of generating them as 'nurbs' makes them; a mesh like this one\n"
     "// by QuadRemesh -> a SubD fitted back onto the mesh -> its NURBS. parts[0].deviation: how far the mesh's vertices\n"
     "// lie from the result. For a mesh already in the model: dn.rebuildMesh(mesh, {quads}).\n"
     "const r = dn.addThree(new THREE.Mesh(g), { as: 'rebuild', quads: 300, name: 'Blob' });\n"
     "return [r.parts[0].kind, r.parts[0].deviation, r.fromTriangles];"},
};

}  // namespace

const ThreeExample* threeExamples(int& count)
{
    count = int(sizeof(kExamples) / sizeof(kExamples[0]));
    return kExamples;
}


// Card THREE-JS2: the add-ons offered. Each one was loaded in the engine as three.js ships it (import 'three' answered by
// the core already loaded, registered as the module "three"); those needing WebGL, a canvas, workers, WebAssembly or a
// library that is not vendored (SimplifyModifier: meshoptimizer's WebAssembly; TTFLoader: opentype.js from the network)
// are not offered.
namespace {
struct Addon {
    const char* name;
    const char* about;
};
const Addon kAddons[] = {
    {"curves/NURBSCurve", "NURBSCurve(degree, knots, controlPoints (Vector4: x, y, z, weight), startKnot, endKnot): dn.addThree(curve) makes it exactly"},
    {"curves/NURBSSurface", "NURBSSurface(degreeU, degreeV, knotsU, knotsV, controlPoints[u][v] (Vector4)): dn.addThree(surface) makes it exactly"},
    {"curves/NURBSUtils", "B-spline and NURBS maths: calcBSplinePoint, calcNURBSDerivatives, calcSurfacePoint ..."},
    {"curves/NURBSVolume", "a trivariate NURBS volume (points only)"},
    {"curves/CurveExtras", "classic curves: GrannyKnot, HeartCurve, VivianiCurve, KnotCurve, HelixCurve, TrefoilKnot, TorusKnot, CinquefoilKnot ... (fitted through points)"},
    {"geometries/ParametricGeometry", "ParametricGeometry(func(u, v, target), slices, stacks): dn.addThree rebuilds it as a NURBS surface through the function's points"},
    {"geometries/ParametricFunctions", "klein, mobius, mobius3d, plane functions for ParametricGeometry"},
    {"geometries/RoundedBoxGeometry", "RoundedBoxGeometry(width, height, depth, segments, radius): as: 'nurbs' gives a box with its edges filleted"},
    {"geometries/ConvexGeometry", "ConvexGeometry(points): the convex hull as a mesh"},
    {"geometries/TextGeometry", "TextGeometry(text, {font, size, depth, curveSegments, bevelEnabled ...}): font from dn.three.font(); as: 'nurbs' gives exact letters"},
    {"geometries/LoftGeometry", "LoftGeometry(sections of points, {capStart, capEnd}): a mesh (dn.loft lofts curves as NURBS)"},
    {"geometries/TeapotGeometry", "TeapotGeometry(size, segments, bottom, lid, body, fitLid, blinn): a mesh"},
    {"geometries/BoxLineGeometry", "BoxLineGeometry: grid lines (lines are left out by dn.addThree)"},
    {"geometries/DecalGeometry", "DecalGeometry(mesh, position, orientation, size): a decal projected on a mesh"},
    {"math/ConvexHull", "ConvexHull().setFromPoints(points): faces, vertices"},
    {"math/ImprovedNoise", "ImprovedNoise().noise(x, y, z): Perlin noise"},
    {"math/SimplexNoise", "SimplexNoise().noise(x, y), noise3d, noise4d"},
    {"math/Capsule", "Capsule(start, end, radius) with intersections"},
    {"math/OBB", "OBB: oriented bounding boxes and their tests"},
    {"math/Lut", "Lut colour maps (rainbow, cooltowarm, blackbody, grayscale): getColor(value); createCanvas needs a page (not here)"},
    {"math/MeshSurfaceSampler", "MeshSurfaceSampler(mesh).build().sample(position, normal): points scattered on a mesh's surface"},
    {"math/Octree", "Octree for collision tests"},
    {"math/ColorConverter", "colour conversions (HSV)"},
    {"modifiers/TessellateModifier", "TessellateModifier(maxEdgeLength, maxIterations).modify(geometry)"},
    {"modifiers/EdgeSplitModifier", "EdgeSplitModifier().modify(geometry, cutOffAngle)"},
    {"utils/BufferGeometryUtils", "mergeGeometries, mergeVertices, toTrianglesDrawMode, computeMikkTSpaceTangents ..."},
    {"utils/GeometryUtils", "hilbert2D, hilbert3D, gosper: points of space-filling curves"},
    {"utils/SceneUtils", "createMeshesFromInstancedMesh, traverseGenerator, reduceVertices ..."},
    {"utils/SortUtils", "radixSort"},
    {"loaders/SVGLoader", "new SVGLoader().parse(svgText).paths: ShapePaths; path.toShapes() -> Shapes (y down: flip with scale.y -1); "
                          "paths, rect, circle, ellipse, polygon, line, use, transforms (CSS <style> class rules are not read)"},
    {"loaders/FontLoader", "Font (dn.three.font makes one from a system font) and FontLoader().parse(typefaceJson)"},
    {"loaders/OBJLoader", "new OBJLoader().parse(objText): a Group of meshes"},
    {"loaders/STLLoader", "new STLLoader().parse(text or ArrayBuffer): a BufferGeometry (ASCII or binary)"},
    {"loaders/PLYLoader", "new PLYLoader().parse(text or ArrayBuffer): a BufferGeometry"},
    {"loaders/PCDLoader", "new PCDLoader().parse(ArrayBuffer): Points (point clouds are left out by dn.addThree; read .geometry)"},
    {"loaders/XYZLoader", "new XYZLoader().parse(text): a BufferGeometry of points"},
    {"loaders/VOXLoader", "new VOXLoader().parse(ArrayBuffer): MagicaVoxel chunks; buildMesh(chunk) gives a mesh"},
    {"loaders/GCodeLoader", "new GCodeLoader().parse(text): a Group of lines (tool paths; read their points)"},
};

QString addonKey(QString n)
{
    n = n.trimmed();
    n.replace(u'\\', u'/');
    for (const char* p : {"three/addons/", "three/examples/jsm/", "examples/jsm/", "addons/", "./", "/"})
        if (n.startsWith(QLatin1String(p))) n = n.mid(int(qstrlen(p)));
    if (n.endsWith(QStringLiteral(".js"))) n.chop(3);
    return n;
}
}  // namespace

QJsonArray threeAddonList()
{
    QJsonArray out;
    for (const Addon& a : kAddons) out.append(QJsonObject{{"name", a.name}, {"about", a.about}});
    return out;
}

QString threeAddonPath(const QString& nameIn, QString& why)
{
    const QString n = addonKey(nameIn);
    const Addon* found = nullptr;
    for (const Addon& a : kAddons) {
        const QString full = QString::fromLatin1(a.name);
        if (full.compare(n, Qt::CaseInsensitive) == 0 || full.section(u'/', 1).compare(n, Qt::CaseInsensitive) == 0) found = &a;
    }
    if (!found) {
        why = QStringLiteral("dn.three.addon: %1 is not one of the add-ons offered (dn.three.addons() lists them; those needing WebGL, a page, "
                             "workers, WebAssembly or the network are not)").arg(nameIn);
        return {};
    }
    const QString core = threeModulePath();
    if (core.isEmpty()) {
        why = QStringLiteral("dn.three.addon: three.js is not installed with this Sophicfire");
        return {};
    }
    const QString p = QDir::cleanPath(QFileInfo(core).absolutePath() + QStringLiteral("/../examples/jsm/") + QString::fromLatin1(found->name) + QStringLiteral(".js"));
    if (!QFileInfo(p).isFile()) {
        why = QStringLiteral("dn.three.addon: %1 is not installed with this Sophicfire (%2)").arg(QString::fromLatin1(found->name), p);
        return {};
    }
    return p;
}

QString threeReference()
{
    QStringList out;
    out << QStringLiteral(
        "three.js in run_code (card THREE-JS). Every JavaScript script (run_code, the script.js node, generator scripts, "
        "Script Editor > JavaScript) has the global THREE: three.js r187's core (MIT), loaded the first time a script reads "
        "THREE (about 40 ms, once per run). It is one more library beside dn and the p5-style one, not another language.");
    out << QStringLiteral(
        "\nWhat THREE has: the geometry and the maths. BufferGeometry and every built-in geometry (BoxGeometry, SphereGeometry, "
        "CylinderGeometry, ConeGeometry, TorusGeometry, TorusKnotGeometry, LatheGeometry, ExtrudeGeometry with holes and "
        "bevels, ShapeGeometry, TubeGeometry, PolyhedronGeometry, IcosahedronGeometry, PlaneGeometry, CapsuleGeometry ...); "
        "Shape, Path and the curves (CatmullRomCurve3, CubicBezierCurve3, QuadraticBezierCurve3, LineCurve3, EllipseCurve, "
        "SplineCurve, CurvePath); Vector2/3/4, Matrix3/4, Quaternion, Euler, Box3, Sphere, Plane, Ray, Triangle, MathUtils, "
        "Color; Object3D, Mesh, InstancedMesh, Group, Scene with position / rotation / scale / lookAt and the scene graph; "
        "the materials as plain objects (only their color is read). Geometry methods work (rotateX, translate, scale, "
        "applyMatrix4, computeVertexNormals, toNonIndexed, center ...).");
    out << QStringLiteral(
        "Not there: the WebGL renderer (WebGLRenderer is not in this build), textures and image loading, controls, the DOM "
        "(no document, window, canvas), animation frames, and add-ons that need any of them, workers, WebAssembly or the "
        "network (GLTFLoader, DRACOLoader, KTX2Loader, TTFLoader, SimplifyModifier ...). Nothing reads the network. What needs a "
        "browser (the renderer, lights and shadows, materials and textures, controls, post-processing) is the render window's: "
        "a script asks it with dn.render.open('Daylight'), dn.render.scene(code), dn.render.material(objs, 'copper'), "
        "dn.render.environment(path), dn.render.camera({follow}), dn.render.play('walk'); the window does them after the script "
        "and the run's answer says what it said (describe_script_api name=render).");
    // Card THREE-JS2 (docs/commands/three_js_scripts_2.md).
    out << QStringLiteral(
        "\nAs NURBS (card THREE-JS2): dn.addThree(object, {as: 'nurbs'}) makes each geometry from its own parameters, not "
        "its triangles: BoxGeometry -> a box solid; RoundedBoxGeometry (add-on) -> a box with its 12 edges filleted; "
        "SphereGeometry (also partial phi / theta) -> a revolved sphere; CylinderGeometry / ConeGeometry (openEnded, "
        "theta) -> revolved solids or open surfaces; TorusGeometry (arc, thetaStart / thetaLength) -> a revolved torus; "
        "CircleGeometry / RingGeometry / PlaneGeometry / ShapeGeometry -> planar surfaces (holes kept); LatheGeometry -> "
        "the points revolved as a polyline (give geometry.userData.profile = curve, or {profile: curve}, for the smooth "
        "curve); ExtrudeGeometry and TextGeometry -> planar caps and side faces, holes kept; a bevel of bevelSegments 1 "
        "-> a chamfer, more segments -> the smooth round three.js samples: a quarter ellipse, bevelSize across and "
        "bevelThickness along the depth (three.js's default bevel too; a circle when they are equal), corners mitred as "
        "three.js does (except at corners sharper than 90 degrees, where three.js shortens its bevel: said approximated); "
        "exact (curved outlines grown within the model's tolerance); extrudePath -> a sweep along the path (approximated: three.js's "
        "own frames are followed only at its start); TubeGeometry -> a pipe along its path. The object's position, rotation "
        "and scale (also non-uniform) and the geometry's own translate / rotateX / scale / center / applyMatrix4 are followed "
        "exactly. CapsuleGeometry -> its profile (two quarter circles and a line) revolved, exact. The polyhedra "
        "(Tetrahedron, Octahedron, Dodecahedron, Icosahedron, PolyhedronGeometry, ConvexGeometry) -> flat faces joined into "
        "a solid, triangles in one plane made one face (a dodecahedron: 12 pentagons), exact; with detail above 0 it is a "
        "ball of many small flat faces: 'auto' keeps the mesh, 'nurbs' makes the faces.");
    out << QStringLiteral(
        "Rebuilt, not converted (forms with no exact NURBS are made again the way they are generated, and measured): "
        "TorusKnotGeometry -> a circle of the tube's radius swept along the knot's own curve, a closed solid (p and q with "
        "a common factor: the curve runs over itself, a mesh); ParametricGeometry -> a surface through points of its "
        "function(u, v) (as few as keep it within tolerance of the function's other points; a seam where the function "
        "closes and a pole where a side is one point are found). Each such part has rebuilt: true and deviation: the "
        "farthest that three.js's own vertices (the knot) or other points of the function (the parametric surface) lie "
        "from the NURBS made, in model units. Within the model's tolerance it counts as made; farther off (a function "
        "with a crease or fine ripples), as: 'auto' keeps three.js's mesh and says the deviation in meshed, as: 'nurbs' "
        "makes the surface anyway.");
    out << QStringLiteral(
        "A geometry whose vertices were changed by hand (setX ..., or numbers written into the array, with or without "
        "needsUpdate), a plain BufferGeometry and every geometry not named above have no way of generating them left to "
        "follow: they stay meshes under 'auto' and 'nurbs'. as: 'rebuild' makes those too, from their triangles: "
        "QuadRemesh into quads ({quads}: how many; default a quarter of the triangles, 200 to 2000), a SubD of those "
        "fitted back onto the mesh, the SubD's NURBS; deviation says how far the mesh's vertices lie from the result "
        "(this is an approximation of a smooth form: sharp edges soften unless QuadRemesh finds them; seconds, not "
        "milliseconds). The same for a mesh already in the model: dn.rebuildMesh(mesh, {quads, as: 'nurbs' | 'subd', "
        "keep, fit, hardEdges}).");
    out << QStringLiteral(
        "as: 'auto' (the default) makes NURBS where they are exact or rebuilt within the model's tolerance, meshes "
        "elsewhere; 'nurbs' also makes the approximated ones as NURBS; 'rebuild' also remakes from triangles what would "
        "stay a mesh; 'mesh' makes every Mesh a mesh object. The answer adds parts [{name, geometry, as ('nurbs' / "
        "'mesh'), kind (solid, surface, polysurface, curve, mesh), ids, exact, rebuilt, deviation, note}], meshed (what "
        "stayed a mesh and why) and, with 'rebuild', fromTriangles (what was remade from its triangles and why).");
    out << QStringLiteral(
        "Curves: dn.addThree(curve) makes a curve object, exactly: LineCurve(3) and the Bezier curves as they are (same "
        "parameter), EllipseCurve / ArcCurve as rational NURBS arcs, CatmullRomCurve3 (centripetal, chordal, catmullrom with "
        "tension; closed or open) and SplineCurve as their cubic pieces joined into one NURBS (every point three.js gives "
        "lies on it), CurvePath / Path / Shape as joined curves (a Shape with holes: one closed curve each), ShapePath "
        "(SVGLoader's) as its shapes' curves, NURBSCurve (add-on) with its own knots, weights and start / end knots. A curve "
        "class of your own (only getPoint) is fitted through 200 points (said approximated). dn.addThree(nurbsSurface) "
        "makes a NURBSSurface (add-on) as a NURBS surface.");
    out << QStringLiteral(
        "\nAdd-ons (three.js's examples/jsm): dn.three.addon(name) loads one (once per run) and returns its exports: "
        "const { SVGLoader } = dn.three.addon('loaders/SVGLoader'); the folder may be left out ('SVGLoader'). "
        "dn.three.addons() lists them with what each does. Offered: ");
    {
        QStringList names;
        for (const auto& a : threeAddonList()) names << a.toObject().value(QStringLiteral("name")).toString();
        out.last() += names.join(QStringLiteral(", ")) + QStringLiteral(
            ". import is not available in scripts; these are the add-ons there are. SVGLoader reads paths, rect, circle, "
            "ellipse, polygon, polyline, line, use and transforms (not CSS <style> class rules); SVG's y runs down, so flip "
            "with scale.y = -1. The text loaders (OBJ, STL, PLY, PCD, XYZ, VOX, GCode) take the file's text or bytes.");
    }
    out << QStringLiteral(
        "\nFonts: dn.three.font(family, {weight (400; 700 bold), italic}) makes a three.js Font from a font installed on "
        "this computer (Helvetica when family is empty or '', as Text objects do; another one is used, and said, when the "
        "family is missing); dn.threeFont is the same. Its glyphs are read as a text uses them, with their holes, in units "
        "of 1000. Use it with TextGeometry (add-on) or font.generateShapes(text, size) and ShapeGeometry / ExtrudeGeometry.");
    out << QStringLiteral(
        "\nFiles: dn.readText(path) and dn.readBytes(path) (an ArrayBuffer) read one file (its whole path, /... or ~/..., "
        "at most 50 MB, read only), for the loaders. Only with Full permission (Sophicfire: Tools > MCP Permissions) or in "
        "the user's own Script Editor; at Modeling permission, in script nodes and in code generators they are refused, "
        "and nothing is read: give the file's text in the script instead.");
    out << QStringLiteral(
        "\ndn.addThree(object, {as, yUp, scale, name, layer, color, group}) puts three.js meshes into the model and returns "
        "{id, ids, made, triangles, dropped, skipped}:\n"
        "- object: a Mesh, a Group / Scene / any Object3D (every visible Mesh below it, its world matrix applied; an "
        "InstancedMesh gives one object per instance), or a BufferGeometry alone (one mesh as it is).\n"
        "- With as: 'mesh' each Mesh becomes one mesh object (the default 'auto' makes NURBS where exact or rebuilt within tolerance: below) with three.js's vertex normals; indexed and non-indexed geometry "
        "both work; vertices at one place with one normal are joined (non-indexed geometry is welded so), triangles with "
        "no area are dropped (counted in dropped). Lines, Points and hidden objects are left out (named in skipped).\n"
        "- Units: one three.js unit is one model unit (dn.units()); scale multiplies (e.g. 1000 for metres in a "
        "millimetre model).\n"
        "- Axes: yUp true (the default, three.js's convention) turns three.js's Y-up into the model's Z-up: (x, y, z) -> "
        "(x, -z, y), so three.js's up is the model's +Z and its front (+Z, towards the viewer) is the model's -Y (the Front "
        "view). yUp false copies x, y, z as they are (for geometry you built Z-up yourself).\n"
        "- name: the object's name (a three.js object's own name wins); layer: a layer by name (made when missing); color: "
        "[r, g, b] 0-255, 0xrrggbb, '#rrggbb' or a THREE.Color, otherwise the material's color (three.js's default white "
        "is left unset, so the layer's colour shows); group: a name puts all the new meshes in one group.\n"
        "- Like every dn call it is part of the run's one undo step, and running the script again (a saved script, a code "
        "generator, the script node) makes the same objects again.");
    out << QStringLiteral(
        "\nSyntax: write the JavaScript you would write for a browser. Scripts run in Qt's JavaScript engine (Qt 6.12, "
        "QJSEngine), which takes ES2016 and also ?. and ?? and 1_000; a script it refuses for its syntax is rewritten to "
        "ES2016 first (esbuild, about 25 ms, a note says so): object spread and rest ({...a}), class fields (x = 1 in a "
        "class body, static or #private), static blocks, optional catch binding, ?\?=, ||=, async / await (an async "
        "function gives a Promise; the script's answer does not wait for it, so keep modeling code synchronous). A script "
        "the engine takes as it is runs untouched. Errors are reported at the script's own lines either way, and an error "
        "inside three.js at the line of your script that called it. Library functions added for scripts: Array.flat / "
        "flatMap / at / findLast / findLastIndex, Object.fromEntries / hasOwn, String.replaceAll / at / trimStart / "
        "trimEnd, globalThis. Still not there: BigInt (1n), regex named groups and lookbehind, structuredClone, and "
        "everything a browser gives (document, window, fetch, timers).");
    out << QStringLiteral("\nExamples (each runs as it is in run_code):");
    int n = 0;
    const ThreeExample* ex = threeExamples(n);
    for (int i = 0; i < n; ++i) {
        out << QStringLiteral("\n%1 (%2):").arg(QString::fromUtf8(ex[i].title), QString::fromUtf8(ex[i].name));
        for (const QString& l : QString::fromUtf8(ex[i].code).split(u'\n')) out << QStringLiteral("    ") + l;
    }
    return out.join(u'\n');
}

}  // namespace dn::code

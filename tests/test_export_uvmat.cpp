// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card UVMAT (docs/commands/uv_materials_export.md): texture coordinates and the materials' images go along with an
// export. The coordinates made for a mesh without any (floors in plan, walls unrolled at their real size, a seam where a
// closed wall comes round), a mesh's own kept; the images in a .glb, a .gltf, a .usdz, beside a .usda and beside an
// .obj with its .mtl; read back and compared; what cannot go along is said; the cost on a large mesh. Files go to the
// temporary folder (TMPDIR).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/Assets.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Export.h"
#include "core/ExportUv.h"
#include "core/Gltf.h"
#include "core/Import.h"
#include "core/ImportedMaterials.h"
#include "core/UsdImport.h"
#include "core/LiveExport.h"
#include "core/MaterialLibrary.h"
#include "core/MaterialPatterns.h"
#include "core/SceneExport.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

std::string tmp(const std::string& name)
{
    const auto dir = std::filesystem::temp_directory_path() / "sf_uvmat";
    std::filesystem::create_directories(dir);
    return (dir / std::filesystem::u8path(name)).string();
}
std::string slurp(const std::string& path)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
int count(const std::string& text, const std::string& what)
{
    int n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) ++n;
    return n;
}

// A PNG of w x h in one colour, written to the temporary folder.
std::string png(const std::string& name, int w, int h, int r, int g, int b)
{
    dn::assets::Image im;
    im.width = w, im.height = h;
    im.rgba.resize(size_t(w) * size_t(h) * 4);
    for (size_t k = 0; k < im.rgba.size(); k += 4) im.rgba[k] = std::uint8_t(r), im.rgba[k + 1] = std::uint8_t(g), im.rgba[k + 2] = std::uint8_t(b), im.rgba[k + 3] = 255;
    const std::string path = tmp(name), bytes = dn::assets::encodePng(im);
    std::ofstream out(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    return path;
}

ON_Mesh boxMesh(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_Mesh m;
    const ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                             P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    for (const auto& p : c) m.m_V.Append(ON_3fPoint(p));
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}
// The side of a cylinder about Z (no caps), `n` quads round, closed (the last column is the first).
ON_Mesh tube(double radius, double height, int n)
{
    ON_Mesh m;
    for (int k = 0; k < n; ++k) {
        const double a = 2 * ON_PI * k / n;
        m.m_V.Append(ON_3fPoint(P(radius * std::cos(a), radius * std::sin(a), 0)));
        m.m_V.Append(ON_3fPoint(P(radius * std::cos(a), radius * std::sin(a), height)));
    }
    for (int k = 0; k < n; ++k) {
        const int a = 2 * k, b = 2 * ((k + 1) % n);
        m.SetQuad(k, a, b, b + 1, a + 1);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}
// A grid of nu x nv quads on a sphere (a large mesh for timing).
ON_Mesh sphere(double radius, int nu, int nv)
{
    ON_Mesh m;
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const double a = 2 * ON_PI * i / nu, t = ON_PI * (double(j) / nv - 0.5);
            m.m_V.Append(ON_3fPoint(P(radius * std::cos(t) * std::cos(a), radius * std::cos(t) * std::sin(a), radius * std::sin(t))));
        }
    int f = 0;
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const int a = j * nu + i, b = j * nu + (i + 1) % nu;
            m.SetQuad(f++, a, b, b + nu, a + nu);
        }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

// The largest difference, over every face's edges, between an edge's length in the model (metres) and between its ends'
// texture coordinates: 0 when the coordinates lay the surface out at its real size.
double stretch(const ON_Mesh& m, double metres)
{
    double worst = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& fc = m.m_F[f];
        const int n = fc.IsQuad() ? 4 : 3;
        for (int k = 0; k < n; ++k) {
            const int a = fc.vi[k], b = fc.vi[(k + 1) % n];
            const double d3 = m.Vertex(a).DistanceTo(m.Vertex(b)) * metres;
            const double d2 = std::hypot(double(m.m_T[a].x) - m.m_T[b].x, double(m.m_T[a].y) - m.m_T[b].y);
            worst = std::max(worst, std::abs(d3 - d2));
        }
    }
    return worst;
}

void text(dn::Document& doc, dn::ObjectId id, const std::string& key, const std::string& value)
{
    const dn::Object* o = doc.find(id);
    if (!o) return;
    auto us = o->userStrings;
    bool found = false;
    for (auto& [k, v] : us)
        if (k == key) v = value, found = true;
    if (!found) us.push_back({key, value});
    doc.setObjectUserStrings(id, us);
}

}  // namespace

TEST(uvmat_1_generated_coordinates)
{
    using namespace dn;
    // A floor of 2 x 3 m (the model in millimetres): the plan, in metres; no vertex added.
    {
        ON_Mesh m;
        for (const auto& p : {P(0, 0, 0), P(2000, 0, 0), P(2000, 3000, 0), P(0, 3000, 0)}) m.m_V.Append(ON_3fPoint(p));
        m.SetQuad(0, 0, 1, 2, 3);
        m.ComputeVertexNormals();
        const ON_Mesh u = meshWithUv(m, 0.001);
        CHECK(u.VertexCount() == 4 && u.FaceCount() == 1 && u.m_F[0].IsQuad());
        CHECK(u.m_T.Count() == 4 && uvGenerated(u));
        CHECK(near(u.m_T[2].x, 2, 1e-6) && near(u.m_T[2].y, 3, 1e-6) && near(u.m_T[0].x, 0, 1e-6));
        CHECK(u.m_N.Count() == 4);
    }
    // A wall of 4 x 3 m facing -Y: u along it, v up it, at its real height.
    {
        ON_Mesh m;
        for (const auto& p : {P(1000, 0, 500), P(5000, 0, 500), P(5000, 0, 3500), P(1000, 0, 3500)}) m.m_V.Append(ON_3fPoint(p));
        m.SetQuad(0, 0, 1, 2, 3);
        m.ComputeVertexNormals();
        const ON_Mesh u = meshWithUv(m, 0.001);
        CHECK(u.VertexCount() == 4 && u.m_F[0].IsQuad());
        CHECK(near(u.m_T[1].x - u.m_T[0].x, 4, 1e-5) && near(u.m_T[2].y - u.m_T[1].y, 3, 1e-5));
        CHECK(near(u.m_T[0].y, 0.5, 1e-5) && near(u.m_T[3].y, 3.5, 1e-5));  // the height above the ground
        CHECK(stretch(u, 0.001) < 1e-5);
    }
    // A box with shared corners: the walls unrolled round it (4 m in all for a 1 m box), top and bottom in plan; the
    // corners doubled where two faces want different coordinates; nothing stretched.
    {
        const ON_Mesh m = boxMesh(P(0, 0, 0), P(1000, 1000, 1000));
        const ON_Mesh u = meshWithUv(m, 0.001);
        CHECK(u.FaceCount() == 6 && u.VertexCount() > 8 && u.m_T.Count() == u.VertexCount() && u.m_N.Count() == u.VertexCount());
        CHECK(stretch(u, 0.001) < 1e-5);
        double lo = 1e9, hi = -1e9;
        for (int f = 2; f < 6; ++f)
            for (int k = 0; k < 4; ++k) lo = std::min(lo, double(u.m_T[u.m_F[f].vi[k]].x)), hi = std::max(hi, double(u.m_T[u.m_F[f].vi[k]].x));
        CHECK(near(hi - lo, 4, 1e-4));
        printf("    box: %d vertices -> %d with coordinates, the walls %.3f m round\n", m.VertexCount(), u.VertexCount(), hi - lo);
    }
    // A closed round wall (32 quads, radius 1 m, 2 m high): its length round is the polygon's, one column doubled.
    {
        const ON_Mesh m = tube(1000, 2000, 32);
        const ON_Mesh u = meshWithUv(m, 0.001);
        CHECK(u.VertexCount() == m.VertexCount() + 2);
        CHECK(u.FaceCount() == 32);
        int quads = 0;
        for (int f = 0; f < u.FaceCount(); ++f) quads += u.m_F[f].IsQuad() ? 1 : 0;
        CHECK(quads == 32);
        CHECK(stretch(u, 0.001) < 1e-4);
        double lo = 1e9, hi = -1e9;
        for (int k = 0; k < u.m_T.Count(); ++k) lo = std::min(lo, double(u.m_T[k].x)), hi = std::max(hi, double(u.m_T[k].x));
        const double round = 32 * 2 * std::sin(ON_PI / 32);
        CHECK(near(hi - lo, round, 1e-3));
        printf("    round wall: %.4f m round (the polygon %.4f), %d -> %d vertices\n", hi - lo, round, m.VertexCount(), u.VertexCount());
    }
    // A mesh's own coordinates stay as they are.
    {
        ON_Mesh m = boxMesh(P(0, 0, 0), P(10, 10, 10));
        for (int k = 0; k < 8; ++k) m.m_T.Append(ON_2fPoint(float(k) / 8, 0.25f));
        const ON_Mesh u = meshWithUv(m, 0.001);
        CHECK(u.VertexCount() == 8 && !uvGenerated(u) && near(u.m_T[4].x, 0.5, 1e-6) && near(u.m_T[4].y, 0.25, 1e-6));
    }
    // Placing: one image covers w x h metres, turned and moved as the Render Window does.
    {
        UvPlacement p;
        CHECK(p.identity());
        p.w = 2, p.h = 0.5;
        ON_2dPoint q = placeUv(ON_2dPoint(1, 1), p);
        CHECK(near(q.x, 0.5, 1e-12) && near(q.y, 2, 1e-12));
        p.rotation = 90;
        q = placeUv(ON_2dPoint(1, 1), p);
        CHECK(near(q.x, 0.5, 1e-9) && near(q.y, -2, 1e-9));
        p.rotation = 0, p.offX = 1, p.offY = 0.25;
        q = placeUv(ON_2dPoint(0, 0), p);
        CHECK(near(q.x, 0.5, 1e-12) && near(q.y, 0.5, 1e-12));
    }
}

namespace {

struct Scene {
    dn::Document doc;
    dn::ObjectId wall = 0, own = 0, plain = 0, webp = 0, gone = 0, metal = 0;
    std::string brick, normal, rough;
};
// A model in millimetres: a box with a colour image tiled 0.5 x 0.25 m and a normal image; a mesh with its own
// coordinates and the same colour image; a plain box; a box naming a .webp; one naming a file that is not there; a metal
// with a roughness image.
void build(Scene& s)
{
    using namespace dn;
    s.doc.setUnits(ON::LengthUnitSystem::Millimeters);
    s.brick = png("brick.png", 8, 4, 180, 80, 60);
    s.normal = png("brick normal.png", 4, 4, 128, 128, 255);
    s.rough = png("rough.png", 2, 2, 200, 200, 200);
    ON_3dPoint c[8] = {P(0, 0, 0), P(4000, 0, 0), P(4000, 200, 0), P(0, 200, 0), P(0, 0, 3000), P(4000, 0, 3000), P(4000, 200, 3000), P(0, 200, 3000)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.wall = s.doc.add(*b, 0);
    matlib::setTexture(s.doc, {s.wall}, "Map", s.brick, "");
    matlib::setTexture(s.doc, {s.wall}, "NormalMap", s.normal, "");
    matlib::setTile(s.doc, {s.wall}, 0.5, 0.25);
    ON_Mesh m;
    for (const auto& p : {P(6000, 0, 0), P(7000, 0, 0), P(7000, 0, 1000), P(6000, 0, 1000)}) m.m_V.Append(ON_3fPoint(p));
    m.SetQuad(0, 0, 1, 2, 3);
    m.ComputeVertexNormals();
    for (const auto& t : {ON_2fPoint(0.f, 0.f), ON_2fPoint(1.f, 0.f), ON_2fPoint(1.f, 0.75f), ON_2fPoint(0.f, 0.75f)}) m.m_T.Append(t);
    s.own = s.doc.add(m, 0);
    matlib::setTexture(s.doc, {s.own}, "Map", s.brick, "");
    matlib::setTile(s.doc, {s.own}, 3, 3);  // a mesh's own coordinates are not placed by the tile
    s.plain = s.doc.add(boxMesh(P(9000, 0, 0), P(9500, 500, 500)), 0);
    s.webp = s.doc.add(boxMesh(P(11000, 0, 0), P(11500, 500, 500)), 0);
    {
        const std::string f = tmp("stone.webp");
        std::ofstream(std::filesystem::u8path(f), std::ios::binary) << "RIFF....WEBP";
        text(s.doc, s.webp, "material.Map", f);
    }
    s.gone = s.doc.add(boxMesh(P(13000, 0, 0), P(13500, 500, 500)), 0);
    text(s.doc, s.gone, "material.Map", tmp("not there.png"));
    s.metal = s.doc.add(boxMesh(P(15000, 0, 0), P(15500, 500, 500)), 0);
    matlib::setTexture(s.doc, {s.metal}, "RoughnessMap", s.rough, "");
    text(s.doc, s.metal, "material.Metallic", "1");
}
std::vector<dn::ObjectId> all(const Scene& s) { return {s.wall, s.own, s.plain, s.webp, s.gone, s.metal}; }

}  // namespace

TEST(uvmat_2_glb)
{
    using namespace dn;
    Scene s;
    build(s);
    const std::string path = tmp("scene.glb");
    const SceneExportResult r = exportScene(s.doc, all(s), path);
    printf("    %s\n", r.report.c_str());
    CHECK(r.ok);
    CHECK(r.differences.empty());
    CHECK(r.uvMeshes == 6);
    CHECK(r.images == 2);  // brick and its normal; the roughness image is left out of the metal
    CHECK(r.notes.size() == 3);
    CHECK(r.report.find("stone.webp") != std::string::npos && r.report.find("not there.png") != std::string::npos && r.report.find("rough.png") != std::string::npos);
    const GltfCheck c = checkGltf(path);
    for (const auto& p : c.problems) printf("    glTF rule: %s\n", p.c_str());
    CHECK(c.ok && c.problems.empty());
    CHECK(c.uvMeshes == 6 && c.images == 2 && c.textures == 2);
    CHECK(c.textureUses == 3);  // the wall's colour and normal, the own mesh's colour
    // read back: the wall's coordinates are metres over the tile (4 m / 0.5 m = 8 images along, 3 m / 0.25 m = 12 up).
    std::vector<GltfMesh> back;
    std::string err;
    CHECK(readGltf(path, back, &err));
    CHECK(back.size() == 6);
    if (back.size() == 6) {
        const ON_Mesh& w = back[0].mesh;
        CHECK(w.m_T.Count() == w.VertexCount());
        double uLo = 1e9, uHi = -1e9, vLo = 1e9, vHi = -1e9;
        for (int k = 0; k < w.m_T.Count(); ++k)
            if (std::abs(w.m_V[k].y) < 1e-6) {  // read back in metres, Z up: the corners at y 0 (the front face among them)
                uLo = std::min(uLo, double(w.m_T[k].x)), uHi = std::max(uHi, double(w.m_T[k].x));
                vLo = std::min(vLo, double(w.m_T[k].y)), vHi = std::max(vHi, double(w.m_T[k].y));
            }
        printf("    the wall's front: %.3f images along, %.3f up\n", uHi - uLo, vHi - vLo);
        // the front face is 4 m x 3 m over a tile of 0.5 x 0.25 m: 8 images along and 12 up (the ends, 0.2 m, add to "along")
        CHECK(uHi - uLo >= 8 - 1e-3 && near(vHi - vLo, 12, 1e-3));
        // the mesh with its own coordinates: as they were (0..1, 0..0.75), not divided by its tile of 3 m
        const ON_Mesh& o = back[1].mesh;
        CHECK(o.m_T.Count() == 4);
        if (o.m_T.Count() == 4) {
            CHECK(near(o.m_T[2].x, 1, 1e-6) && near(o.m_T[2].y, 0.75, 1e-6) && near(o.m_T[0].x, 0, 1e-6) && near(o.m_T[0].y, 0, 1e-6));
        }
    }
    // the file's own words: the wall's material names both images; the metal has no roughness image
    const std::string bytes = slurp(path);
    CHECK(count(bytes, "\"baseColorTexture\"") == 2 && count(bytes, "\"normalTexture\"") == 1 && count(bytes, "\"metallicRoughnessTexture\"") == 0);
    CHECK(count(bytes, "\"image/png\"") == 2 && count(bytes, "\"wrapS\":10497") == 1);

    // Textures=No: as before the card.
    SceneExportOptions off;
    off.textures = false;
    const std::string plainPath = tmp("scene_plain.glb");
    const SceneExportResult q = exportScene(s.doc, all(s), plainPath, off);
    CHECK(q.ok && q.differences.empty() && q.uvMeshes == 0 && q.images == 0 && q.notes.empty());
    const GltfCheck pc = checkGltf(plainPath);
    CHECK(pc.ok && pc.uvMeshes == 0 && pc.images == 0);
    CHECK(count(slurp(plainPath), "TEXCOORD_0") == 0);
    printf("    with textures %lld bytes, without %lld\n", r.bytes, q.bytes);

    // a roughness image goes along where the material is no metal
    text(s.doc, s.metal, "material.Metallic", "0");
    const SceneExportResult r2 = exportScene(s.doc, {s.metal}, tmp("rough.glb"));
    CHECK(r2.ok && r2.differences.empty() && r2.images == 1 && r2.notes.empty());
    CHECK(count(slurp(tmp("rough.glb")), "\"metallicRoughnessTexture\"") == 1);
}

TEST(uvmat_3_gltf_usd)
{
    using namespace dn;
    Scene s;
    build(s);
    // .gltf: the images in the .bin beside it.
    {
        const std::string path = tmp("scene.gltf");
        const SceneExportResult r = exportScene(s.doc, all(s), path);
        CHECK(r.ok && r.differences.empty() && r.uvMeshes == 6 && r.images == 2);
        const GltfCheck c = checkGltf(path);
        for (const auto& p : c.problems) printf("    glTF rule: %s\n", p.c_str());
        CHECK(c.ok && c.images == 2 && c.textureUses == 3);
    }
    // .usda: the images in a folder beside it.
    {
        const std::string path = tmp("scene.usda");
        const SceneExportResult r = exportScene(s.doc, all(s), path);
        printf("    %s\n", r.report.c_str());
        CHECK(r.ok);
        for (const auto& d : r.differences) printf("    difference: %s\n", d.c_str());
        CHECK(r.differences.empty());
        CHECK(r.uvMeshes == 6 && r.images == 3);  // USD takes the roughness image of the metal too
        CHECK(r.notes.size() == 2);
        const std::string t = slurp(path);
        CHECK(count(t, "texCoord2f[] primvars:st") == 6);
        CHECK(count(t, "\"UsdUVTexture\"") == 4);  // wall: colour, normal; own: colour; metal: roughness
        CHECK(count(t, "\"UsdPrimvarReader_float2\"") == 3);
        CHECK(t.find("asset inputs:file = @./scene_textures/brick.png@") != std::string::npos);
        CHECK(t.find("@./scene_textures/brick_normal.png@") != std::string::npos);
        CHECK(std::filesystem::exists(std::filesystem::u8path(tmp("scene_textures/brick.png"))));
        CHECK(slurp(tmp("scene_textures/brick_normal.png")) == slurp(s.normal));
        UsdRead u;
        std::string err;
        CHECK(readUsd(path, u, &err));
        CHECK(u.images.size() == 3 && u.missingImages.empty());
        int withUv = 0;
        int apart = 0;
        for (const auto& g : u.gprims) {
            withUv += g.type == "Mesh" && g.uvs > 0 && g.uvOk() ? 1 : 0;
            apart += g.uvIndices >= 0 ? 1 : 0;
        }
        CHECK(withUv == 6);
        CHECK(apart == 5);  // coordinates made here are numbered apart from the points; the mesh with its own: one a point
        // the points stay welded: a box of 8 corners keeps 8 points (its coordinates are 16)
        for (const auto& g : u.gprims)
            if (g.type == "Mesh" && g.triangles == 12 && g.points == 8) {
                CHECK(g.uvs > 8 && g.uvIndices == 24);
                break;
            }
        CHECK(count(t, "interpolation = \"faceVarying\"") == 5 && count(t, "int[] primvars:st:indices") == 5);
    }
    // .usdz: the images in the package, every file stored and aligned.
    {
        const std::string path = tmp("scene.usdz");
        const SceneExportResult r = exportScene(s.doc, all(s), path);
        printf("    %s\n", r.report.c_str());
        CHECK(r.ok);
        for (const auto& d : r.differences) printf("    difference: %s\n", d.c_str());
        CHECK(r.differences.empty() && r.images == 3);
        UsdRead u;
        std::string err;
        CHECK(readUsd(path, u, &err));
        CHECK(u.usdz && u.packageProblems.empty());
        CHECK(u.packageFiles.size() == 4);
        if (u.packageFiles.size() == 4) CHECK(u.packageFiles[0] == "scene.usda" && u.packageFiles[1] == "textures/brick.png");
        CHECK(u.images.size() == 3 && u.missingImages.empty());
        // the system's own unzip lists the same files (macOS and Linux have one; skipped where there is none)
        const std::string listing = tmp("usdz_list.txt");
        if (std::system(("unzip -l '" + path + "' > '" + listing + "' 2>/dev/null").c_str()) == 0) {
            const std::string l = slurp(listing);
            CHECK(l.find("textures/brick.png") != std::string::npos && l.find("textures/rough.png") != std::string::npos && l.find("scene.usda") != std::string::npos);
        }
    }
    // SubD=Cage keeps the control cage without coordinates; Textures=No writes none at all.
    {
        SceneExportOptions off;
        off.textures = false;
        const std::string path = tmp("scene_plain.usda");
        const SceneExportResult r = exportScene(s.doc, all(s), path, off);
        CHECK(r.ok && r.differences.empty() && r.uvMeshes == 0 && r.images == 0);
        const std::string t = slurp(path);
        CHECK(count(t, "primvars:st") == 0 && count(t, "UsdUVTexture") == 0);
    }
}

TEST(uvmat_4_obj)
{
    using namespace dn;
    Scene s;
    build(s);
    const std::string path = tmp("scene.obj");
    std::string report;
    CHECK(exportFile(s.doc, all(s), path, 1, report));
    printf("    %s\n", report.c_str());
    const std::string t = slurp(path), mtl = slurp(tmp("scene.mtl"));
    // the points stay welded (v and vn as the meshes have them); the coordinates are numbered apart and are more
    CHECK(count(t, "\nv ") == count(t, "\nvn ") && count(t, "\nvt ") > count(t, "\nv ") && count(t, "\nv ") > 0);
    printf("    %d points, %d coordinates, %d faces\n", count(t, "\nv "), count(t, "\nvt "), count(t, "\nf "));
    CHECK(count(t, "mtllib scene.mtl") == 1 && count(t, "\nusemtl ") == 6);
    CHECK(count(t, "\nf ") > 0 && t.find("//") == std::string::npos);  // every face names position / coordinate / normal
    CHECK(count(mtl, "newmtl ") >= 4);
    CHECK(count(mtl, "map_Kd scene_textures/brick.png") == 2);  // the wall (with its normal image) and the mesh with its own coordinates
    CHECK(count(mtl, "norm scene_textures/brick_normal.png") == 1 && count(mtl, "map_Pr scene_textures/rough.png") == 1);
    CHECK(slurp(tmp("scene_textures/brick.png")) == slurp(s.brick));
    CHECK(report.find("stone.webp") != std::string::npos && report.find("not there.png") != std::string::npos);
    // read back through Import: the coordinates come in with the meshes.
    Document in;
    in.setUnits(ON::LengthUnitSystem::Millimeters);
    std::string why;
    std::vector<ObjectId> ids;
    const bool ok = importFile(in, path, ON_Xform::IdentityTransformation, ids, why);
    printf("    %s\n", why.c_str());
    CHECK(ok);
    int withUv = 0, meshes = 0;
    for (const auto& o : in.objects())
        if (const ON_Mesh* m = ON_Mesh::Cast(o.geometry.get())) ++meshes, withUv += m->HasTextureCoordinates() ? 1 : 0;
    CHECK(meshes == 6 && withUv == 6);
}

TEST(uvmat_5_large)
{
    using namespace dn;
    // A mesh of 320,000 quads (640,000 triangles) with a colour image: what the coordinates cost.
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    const ObjectId id = doc.add(sphere(5000, 800, 400), 0);
    matlib::setTexture(doc, {id}, "Map", png("large.png", 16, 16, 90, 120, 160), "");
    auto timed = [&](const std::string& name, bool textures, bool check) {
        SceneExportOptions o;
        o.textures = textures, o.check = check;
        const auto t0 = std::chrono::steady_clock::now();
        const SceneExportResult r = exportScene(doc, {id}, tmp(name), o);
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.ok && r.differences.empty());
        printf("    %-18s textures %-3s: %lld triangles, %.1f MB, %.3f s%s\n", name.c_str(), textures ? "yes" : "no", r.triangles, r.bytes / 1048576.0, sec, check ? " with the read-back" : "");
        return sec;
    };
    const double a = timed("large_plain.glb", false, false);
    const double b = timed("large_uv.glb", true, false);   // the coordinates made here (the first time for this mesh)
    const double c = timed("large_uv2.glb", true, false);  // again: the mesh with coordinates is kept
    const double d = timed("large_uv.usda", true, false);
    const double e = timed("large_uv_check.glb", true, true);
    (void)a, (void)c, (void)d, (void)e;
    CHECK(b < 5);
    const auto t0 = std::chrono::steady_clock::now();
    const ON_Mesh big = sphere(5000, 800, 400);
    const ON_Mesh u = meshWithUv(big, 0.001);
    printf("    meshWithUv alone: %d -> %d vertices, %d faces -> %d, %.3f s\n", big.VertexCount(), u.VertexCount(), big.FaceCount(), u.FaceCount(),
           std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    CHECK(u.m_T.Count() == u.VertexCount());
    // Batch 3: the same files read in again with their image and coordinates, and written out once more.
    for (const char* name : {"large_uv.glb", "large_uv.usda"}) {
        Document in;
        in.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<ObjectId> ids;
        std::string report;
        auto t1 = std::chrono::steady_clock::now();
        CHECK(importFile(in, tmp(name), ON_Xform::IdentityTransformation, ids, report) && ids.size() == 1);
        const double read = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
        if (ids.size() != 1) continue;
        const Object* o = in.find(ids[0]);
        bool hasMap = false;
        for (const auto& [k, v] : o->userStrings) hasMap = hasMap || k == "material.Map";
        const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
        CHECK(hasMap && m && m->HasTextureCoordinates());
        SceneExportOptions eo;
        eo.check = false;
        t1 = std::chrono::steady_clock::now();
        const SceneExportResult r = exportScene(in, ids, tmp(std::string("again_") + name), eo);
        const double write = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
        CHECK(r.ok && r.images == 1);
        printf("    %-14s read in with its image %.3f s (%d vertices), written again %.3f s, %.1f MB\n", name, read, m ? m->VertexCount() : 0, write, r.bytes / 1048576.0);
    }
}

TEST(uvmat_6_live_folder)
{
    using namespace dn;
    // Live sync (card 71B) carries them too: coordinates in each object's layer, the images once in textures/.
    Scene s;
    build(s);
    const std::string dir = tmp("live");
    std::filesystem::remove_all(std::filesystem::u8path(dir));
    LiveExportSettings st;
    st.folder = dir;
    st.usd = true;
    st.scope = LiveScope::All;
    LiveExport live;
    std::string why;
    CHECK(live.start(s.doc, st, why));
    live.sync(s.doc);
    int images = 0;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dir) / "textures", ec)) images += e.is_regular_file() ? 1 : 0;
    CHECK(images == 3);
    UsdRead u;
    std::string err;
    CHECK(readUsd((std::filesystem::u8path(dir) / "sophicfire.usda").string(), u, &err));
    int withUv = 0;
    for (const auto& g : u.gprims) withUv += g.type == "Mesh" && g.uvs > 0 && g.uvOk() ? 1 : 0;
    CHECK(withUv == 6);
    // each object's layer names its images beside objects/, and they are there
    int named = 0, there = 0;
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dir) / "objects", ec)) {
        const std::string t = slurp(e.path().string());
        for (size_t at = t.find("inputs:file = @"); at != std::string::npos; at = t.find("inputs:file = @", at + 1)) {
            const size_t a = at + 15, b = t.find('@', a);
            const std::string ref = t.substr(a, b - a);
            ++named;
            there += std::filesystem::exists(e.path().parent_path() / std::filesystem::u8path(ref), ec) ? 1 : 0;
            CHECK(ref.rfind("./../textures/", 0) == 0);
        }
    }
    printf("    live folder: %d images in textures/, %d named by the objects' layers, %d of them there\n", images, named, there);
    CHECK(named == 4 && there == 4);
    // a second round writes nothing again
    const LiveSyncRound r2 = live.sync(s.doc);
    CHECK(r2.written == 0);
    live.stop();
}

TEST(uvmat_7_patterns)
{
    using namespace dn;
    // Batch 2: every built-in material that draws a pattern in the render window draws it here too, as images. With
    // UVMAT_DUMP=<folder> each is also written there (a .png to look at, a .raw to compare with the page's own drawing:
    // tools/eval/pattern_compare.mjs).
    const char* dump = std::getenv("UVMAT_DUMP");
    const std::vector<std::string> names = matlib::patternPresets();
    CHECK(names.size() == 65);
    int maps = 0, roughs = 0, holes = 0;
    double total = 0, slowest = 0;
    std::string slowestName;
    for (const std::string& name : names) {
        const auto t0 = std::chrono::steady_clock::now();
        const matlib::Pattern p = matlib::drawPattern(name);
        const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        total += dt;
        if (dt > slowest) slowest = dt, slowestName = name;
        CHECK(p.any() && p.w > 0 && p.h > 0 && !p.key.empty());
        maps += p.map.empty() ? 0 : 1, roughs += p.roughness.empty() ? 0 : 1, holes += p.alpha.empty() ? 0 : 1;
        // every material of the table: its name is one the library has
        bool known = false;
        for (const auto& pr : matlib::presets()) known = known || name == pr.id;
        if (!known) printf("    not in the library: %s\n", name.c_str());
        CHECK(known);
        for (const auto* im : {&p.map, &p.roughness, &p.alpha}) {
            if (im->empty()) continue;
            CHECK(im->data.size() == size_t(im->width) * size_t(im->height) * size_t(im->channels));
            const std::string bytes = matlib::patternPng(*im);
            CHECK(bytes.size() > 100 && bytes.compare(1, 3, "PNG") == 0);
            if (dump) {
                std::string stem = name + (im == &p.map ? ".map" : im == &p.roughness ? ".roughness" : ".alpha");
                for (char& c : stem)
                    if (c == ' ') c = '_';
                const auto folder = std::filesystem::u8path(dump);
                std::filesystem::create_directories(folder);
                std::ofstream(folder / (stem + ".png"), std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
                std::ofstream raw(folder / (stem + ".raw"), std::ios::binary);
                const matlib::Preset* pr = matlib::preset(name);
                raw << im->width << " " << im->height << " " << im->channels << " " << p.w << " " << p.h << " " << (p.ownColours && pr ? pr->colour : "-") << "\n";
                raw.write(reinterpret_cast<const char*>(im->data.data()), std::streamsize(im->data.size()));
            }
        }
    }
    printf("    %zu materials draw a pattern: %d colour images, %d roughness images, %d with holes\n", names.size(), maps, roughs, holes);
    printf("    drawing them all: %.3f s, %.1f ms each on average, the slowest %s %.1f ms\n", total, total / double(names.size()) * 1000, slowestName.c_str(), slowest * 1000);
    CHECK(slowest < 2.0);
    CHECK(matlib::drawPattern("plaster").any() == false && matlib::drawPattern("  Red Brick ").key == "brick");
    // a brick is a brick: 0.9 m across holds 4 bricks of 225 mm, and the joint's colour is at the image's corner
    {
        const matlib::Pattern b = matlib::drawPattern("brick");
        CHECK(b.map.width == 512 && b.map.channels == 3 && near(b.w, 0.9, 1e-12));
        CHECK(b.map.data[0] == 0xc9 && b.map.data[1] == 0xc3 && b.map.data[2] == 0xb8);
    }
    // the files: drawn once, the same path the second time, materials of one drawing share the file
    const matlib::PatternFiles a = matlib::patternFiles("red brick"), b = matlib::patternFiles("dark brick"), s = matlib::patternFiles("brushed steel");
    CHECK(!a.map.empty() && a.map == b.map && a.roughnessMap.empty() && !a.cutout);
    CHECK(std::filesystem::file_size(std::filesystem::u8path(a.map)) > 1000);
    CHECK(s.map.empty() && !s.roughnessMap.empty() && !s.roughnessPacked.empty() && near(s.w, 0.5, 1e-12));
    const matlib::PatternFiles h = matlib::patternFiles("perforated metal");
    CHECK(h.cutout && !h.map.empty());
}

TEST(uvmat_8_patterns_exported)
{
    using namespace dn;
    // A brick wall, a brushed steel post, a perforated screen and a plain plaster box, by the Materials panel's call:
    // the patterns go along in every format, at their real size.
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    auto preset = [&](const char* id) -> const matlib::Preset& {
        for (const auto& p : matlib::presets())
            if (std::string(p.id) == id) return p;
        return matlib::presets().front();
    };
    ON_3dPoint c[8] = {P(0, 0, 0), P(3600, 0, 0), P(3600, 200, 0), P(0, 200, 0), P(0, 0, 2700), P(3600, 0, 2700), P(3600, 200, 2700), P(0, 200, 2700)};
    std::unique_ptr<ON_Brep> wallBrep(ON_BrepBox(c));
    const ObjectId wall = doc.add(*wallBrep, 0);
    const ObjectId post = doc.add(boxMesh(P(5000, 0, 0), P(5200, 200, 2700)), 0);
    const ObjectId screen = doc.add(boxMesh(P(7000, 0, 0), P(9000, 20, 2000)), 0);
    const ObjectId plain = doc.add(boxMesh(P(11000, 0, 0), P(11500, 500, 500)), 0);
    matlib::assign(doc, {wall}, preset("red brick"));
    matlib::assign(doc, {post}, preset("brushed steel"));
    matlib::assign(doc, {screen}, preset("perforated metal"));
    matlib::assign(doc, {plain}, preset("plaster"));
    const std::vector<ObjectId> ids{wall, post, screen, plain};
    {
        const std::string path = tmp("patterns.glb");
        const SceneExportResult r = exportScene(doc, ids, path);
        printf("    %s\n", r.report.c_str());
        CHECK(r.ok && r.differences.empty() && r.notes.empty());
        CHECK(r.images == 3);  // the bricks, the steel's roughness (packed), the screen's holes
        const GltfCheck g = checkGltf(path);
        for (const auto& p : g.problems) printf("    glTF rule: %s\n", p.c_str());
        CHECK(g.ok && g.images == 3 && g.textureUses == 3);
        const std::string bytes = slurp(path);
        CHECK(count(bytes, "\"baseColorTexture\"") == 2 && count(bytes, "\"metallicRoughnessTexture\"") == 1);
        CHECK(count(bytes, "\"alphaMode\":\"MASK\"") == 1 && count(bytes, "\"alphaCutoff\":0.5") == 1);
        // rust has colours of its own: on white while the object has the material's own colour, tinted once it is changed
        {
            Document rust;
            rust.setUnits(ON::LengthUnitSystem::Millimeters);
            const ObjectId a = rust.add(boxMesh(P(0, 0, 0), P(1000, 1000, 1000)), 0), b = rust.add(boxMesh(P(2000, 0, 0), P(3000, 1000, 1000)), 0);
            matlib::assign(rust, {a, b}, preset("corten steel"));
            const ExportMaterial own = exportMaterialOf(rust, *rust.find(a), "");
            CHECK(near(own.r, 1, 1e-9) && near(own.g, 1, 1e-9) && near(own.b, 1, 1e-9) && !own.map.empty() && near(own.place.w, 1.2, 1e-12));
            rust.setObjectColor(b, ON_Color(40, 90, 200));
            const ExportMaterial tinted = exportMaterialOf(rust, *rust.find(b), "");
            // (this is the .mtl's material: the changed colour is worked into an image of its own, under white)
            CHECK(tinted.tintBaked && near(tinted.r, 1, 1e-9) && tinted.map.find("paint_corten_285ac8.png") != std::string::npos && !own.tintBaked);
        }
        CHECK(bytes.find("\"roughnessFactor\":1,") != std::string::npos || bytes.find("\"roughnessFactor\":1}") != std::string::npos);  // brushed steel: 0.4 x 2.5
        // the wall read back: 3.6 m of bricks 0.9 m an image is 4 images along, 2.7 m is 3 up
        std::vector<GltfMesh> back;
        std::string err;
        CHECK(readGltf(path, back, &err) && back.size() == 4);
        if (back.size() == 4) {
            const ON_Mesh& w = back[0].mesh;
            double uLo = 1e9, uHi = -1e9, vLo = 1e9, vHi = -1e9;
            for (int k = 0; k < w.m_T.Count(); ++k)
                if (std::abs(w.m_V[k].y) < 1e-6 && std::abs(w.m_V[k].x) > -1) {
                    uLo = std::min(uLo, double(w.m_T[k].x)), uHi = std::max(uHi, double(w.m_T[k].x));
                    vLo = std::min(vLo, double(w.m_T[k].y)), vHi = std::max(vHi, double(w.m_T[k].y));
                }
            printf("    the brick wall's front: %.3f images along, %.3f up\n", uHi - uLo, vHi - vLo);
            CHECK(uHi - uLo >= 4 - 1e-3 && near(vHi - vLo, 3, 1e-3));
        }
    }
    {
        const std::string path = tmp("patterns.usdz");
        const SceneExportResult r = exportScene(doc, ids, path);
        for (const auto& d : r.differences) printf("    difference: %s\n", d.c_str());
        CHECK(r.ok && r.differences.empty() && r.images == 3);
        UsdRead u;
        std::string err;
        CHECK(readUsd(path, u, &err) && u.packageProblems.empty() && u.missingImages.empty() && u.images.size() == 3);
        const std::string t = slurp(path);
        CHECK(count(t, "inputs:opacityThreshold = 0.5") == 1 && count(t, "ColourImage.outputs:a>") == 1);
        CHECK(t.find("@./textures/brick.png@") != std::string::npos && t.find("@./textures/brushed.png@") != std::string::npos);
    }
    {
        std::string report;
        CHECK(exportFile(doc, ids, tmp("patterns.obj"), 1, report));
        const std::string mtl = slurp(tmp("patterns.mtl"));
        // a .mtl cannot tint an image: the brick image has the wall's red worked into it, under a white Kd
        printf("    %s\n", report.c_str());
        CHECK(count(mtl, "map_Kd patterns_textures/brick_a3482f.png") == 1 && count(mtl, "map_Pr patterns_textures/brushed.png") == 1 && count(mtl, "map_d ") == 1);
        CHECK(count(mtl, "Kd 1.0000 1.0000 1.0000") == 2 && count(mtl, "map_Kd patterns_textures/dots_perforated_holes_c2c5c8.png") == 1);
        CHECK(std::filesystem::exists(std::filesystem::u8path(tmp("patterns_textures/brick_a3482f.png"))));
        // the red in the image: a brick's pixel is the grey of the drawing times the wall's colour, in linear light
        {
            const matlib::Pattern b = matlib::drawPattern("red brick");
            const size_t at = (size_t(20) * 512 + 100) * 3;  // inside a brick
            auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
            auto srgb = [](double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; };
            const double want = srgb(lin(b.map.data[at] / 255.0) * lin(0xa3 / 255.0)) * 255;
            printf("    a brick's grey %d under red 0xa3: %.1f in the image for the .mtl\n", int(b.map.data[at]), want);
            CHECK(b.map.data[at] > 150 && want > 100 && want < 0xa3 + 1);
        }
    }
    // the live sync folder: the drawn patterns in textures/, named by the objects' layers
    {
        const std::string dir = tmp("live_patterns");
        std::filesystem::remove_all(std::filesystem::u8path(dir));
        LiveExportSettings st;
        st.folder = dir;
        st.usd = true;
        st.scope = LiveScope::All;
        LiveExport live;
        std::string why;
        CHECK(live.start(doc, st, why));
        live.sync(doc);
        int images = 0, named = 0, there = 0;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dir) / "textures", ec)) images += e.is_regular_file() ? 1 : 0;
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dir) / "objects", ec)) {
            const std::string text = slurp(e.path().string());
            for (size_t at = text.find("inputs:file = @"); at != std::string::npos; at = text.find("inputs:file = @", at + 1)) {
                const size_t a = at + 15, b = text.find('@', a);
                ++named;
                there += std::filesystem::exists(e.path().parent_path() / std::filesystem::u8path(text.substr(a, b - a)), ec) ? 1 : 0;
            }
        }
        printf("    live folder: %d pattern images in textures/, %d named, %d there\n", images, named, there);
        CHECK(images == 3 && named == 3 && there == 3);
        live.stop();
    }
    // Textures=No: plain colours as before
    {
        SceneExportOptions off;
        off.textures = false;
        const SceneExportResult r = exportScene(doc, ids, tmp("patterns_plain.glb"), off);
        CHECK(r.ok && r.images == 0 && count(slurp(tmp("patterns_plain.glb")), "baseColorTexture") == 0);
    }
}

// ---- batch 3: what comes in with a file goes out again
namespace {

std::string userText(const dn::Object* o, const std::string& key)
{
    if (!o) return {};
    for (const auto& [k, v] : o->userStrings)
        if (k == key) return v;
    return {};
}
const dn::Object* named(const dn::Document& doc, const std::vector<dn::ObjectId>& ids, const std::string& name)
{
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = doc.find(id); o && o->name.find(name) != std::string::npos) return o;
    return nullptr;
}
bool sameFile(const std::string& a, const std::string& b) { return !a.empty() && slurp(a) == slurp(b) && !slurp(a).empty(); }
std::string base64(const std::string& in)
{
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < in.size(); i += 3) {
        const unsigned a = static_cast<unsigned char>(in[i]), b = i + 1 < in.size() ? static_cast<unsigned char>(in[i + 1]) : 0, c = i + 2 < in.size() ? static_cast<unsigned char>(in[i + 2]) : 0;
        out += k[a >> 2], out += k[((a & 3) << 4) | (b >> 4)];
        out += i + 1 < in.size() ? k[((b & 15) << 2) | (c >> 6)] : '=';
        out += i + 2 < in.size() ? k[c & 63] : '=';
    }
    return out;
}
// The scene with names, so that the objects are found again after a round through a file.
void buildNamed(Scene& s)
{
    build(s);
    s.doc.setObjectName(s.wall, "wall"), s.doc.setObjectName(s.own, "own"), s.doc.setObjectName(s.plain, "plain");
    s.doc.setObjectName(s.webp, "webp"), s.doc.setObjectName(s.gone, "gone"), s.doc.setObjectName(s.metal, "metal");
}

}  // namespace

TEST(uvmat_9_import_gltf)
{
    using namespace dn;
    Scene s;
    buildNamed(s);
    const std::string dir = tmp("in_gltf");
    std::filesystem::remove_all(std::filesystem::u8path(dir));
    std::filesystem::create_directories(std::filesystem::u8path(dir));
    const std::string first = dir + "/first.glb";
    const SceneExportResult r1 = exportScene(s.doc, all(s), first);
    CHECK(r1.ok && r1.images == 2);
    // in: the images inside the .glb become files beside it, the materials sit on the objects
    Document in;
    in.setUnits(ON::LengthUnitSystem::Millimeters);
    std::vector<ObjectId> ids;
    std::string report;
    CHECK(importFile(in, first, ON_Xform::IdentityTransformation, ids, report));
    printf("    %s\n", report.c_str());
    CHECK(ids.size() == 6 && report.find("materials and textures are not read") == std::string::npos);
    const Object* wall = named(in, ids, "wall");
    const Object* own = named(in, ids, "own");
    const Object* plain = named(in, ids, "plain");
    CHECK(wall && own && plain);
    if (wall && own && plain) {
        const std::string map = userText(wall, "material.Map"), normal = userText(wall, "material.NormalMap");
        CHECK(map.find("first_textures") != std::string::npos && sameFile(map, s.brick) && sameFile(normal, s.normal));
        CHECK(userText(own, "material.Map") == map);  // one image, one file
        CHECK(userText(plain, "material.Map").empty());
        CHECK(wall->color == ON_Color(255, 255, 255));
        const ON_Mesh* wm = ON_Mesh::Cast(wall->geometry.get());
        const ON_Mesh* om = ON_Mesh::Cast(own->geometry.get());
        CHECK(wm && wm->HasTextureCoordinates() && !uvGenerated(*wm));
        // the quad's own coordinates as they were: 0..1 along, 0..0.75 up
        CHECK(om && om->m_T.Count() == 4);
        if (om && om->m_T.Count() == 4) {
            double uHi = 0, vHi = 0, uLo = 9, vLo = 9;
            for (int k = 0; k < 4; ++k) uHi = std::max(uHi, double(om->m_T[k].x)), vHi = std::max(vHi, double(om->m_T[k].y)), uLo = std::min(uLo, double(om->m_T[k].x)), vLo = std::min(vLo, double(om->m_T[k].y));
            CHECK(near(uLo, 0, 1e-6) && near(uHi, 1, 1e-6) && near(vLo, 0, 1e-6) && near(vHi, 0.75, 1e-6));
        }
    }
    // out again: the same images, the same coordinates
    const std::string second = dir + "/second.glb";
    const SceneExportResult r2 = exportScene(in, ids, second);
    for (const auto& n : r2.notes) printf("    left out: %s\n", n.c_str());
    CHECK(r2.ok && r2.differences.empty() && r2.images == 2 && r2.notes.empty());
    const GltfCheck g2 = checkGltf(second);
    CHECK(g2.ok && g2.images == 2 && g2.uvMeshes == 6);
    std::vector<GltfMesh> a, b;
    std::string err;
    CHECK(readGltf(first, a, &err) && readGltf(second, b, &err) && a.size() == b.size());
    double worst = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        CHECK(a[i].mesh.m_T.Count() == b[i].mesh.m_T.Count() && a[i].mesh.m_T.Count() > 0);
        for (int k = 0; k < a[i].mesh.m_T.Count() && k < b[i].mesh.m_T.Count(); ++k)
            worst = std::max({worst, std::abs(double(a[i].mesh.m_T[k].x - b[i].mesh.m_T[k].x)), std::abs(double(a[i].mesh.m_T[k].y - b[i].mesh.m_T[k].y))});
    }
    printf("    coordinates after a round through .glb: at most %.2g apart\n", worst);
    CHECK(worst < 1e-5);
    // a second import of the same file writes no second copy of the images
    {
        Document again;
        again.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<ObjectId> ids2;
        CHECK(importFile(again, first, ON_Xform::IdentityTransformation, ids2, report));
        int files = 0;
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dir) / "first_textures")) files += e.is_regular_file() ? 1 : 0;
        CHECK(files == 2);
    }
    // A .gltf written by hand: one node, two primitives of two materials (two objects); an image as a file beside it,
    // one as a data: URI; a packed roughness image on a metal; a texture transform (said, not read).
    {
        float pos[18] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 2, 0, 0, 3, 0, 0, 2, 1, 0};
        float uv[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
        std::string buf(reinterpret_cast<const char*>(pos), sizeof pos);
        buf.append(reinterpret_cast<const char*>(uv), sizeof uv);
        std::filesystem::copy_file(std::filesystem::u8path(s.brick), std::filesystem::u8path(dir + "/beside.png"), std::filesystem::copy_options::overwrite_existing);
        const std::string hand = dir + "/hand.gltf";
        std::ofstream(std::filesystem::u8path(hand))
            << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"part","mesh":0}],)"
            << R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":2},"material":0},{"attributes":{"POSITION":1,"TEXCOORD_0":3},"material":1}]}],)"
            << R"("materials":[{"name":"painted","pbrMetallicRoughness":{"baseColorFactor":[1,0.5,0.5,1],"metallicFactor":0,"roughnessFactor":0.7,)"
            << R"("baseColorTexture":{"index":0,"extensions":{"KHR_texture_transform":{"scale":[2,2]}}}}},)"
            << R"({"name":"steel","pbrMetallicRoughness":{"metallicFactor":1,"roughnessFactor":0.4,"metallicRoughnessTexture":{"index":1}}}],)"
            << R"("textures":[{"source":0},{"source":1}],"images":[{"uri":"beside.png"},{"name":"orm","uri":"data:image/png;base64,)" << base64(slurp(s.rough)) << R"("}],)"
            << R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":0,"byteOffset":36,"componentType":5126,"count":3,"type":"VEC3","min":[2,0,0],"max":[3,1,0]},)"
            << R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":1,"byteOffset":24,"componentType":5126,"count":3,"type":"VEC2"}],)"
            << R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":72},{"buffer":0,"byteOffset":72,"byteLength":48}],)"
            << R"("buffers":[{"byteLength":120,"uri":"data:application/octet-stream;base64,)" << base64(buf) << R"("}]})";
        Document h;
        h.setUnits(ON::LengthUnitSystem::Meters);
        std::vector<ObjectId> hid;
        CHECK(importFile(h, hand, ON_Xform::IdentityTransformation, hid, report));
        printf("    %s\n", report.c_str());
        CHECK(hid.size() == 2 && report.find("texture transform") != std::string::npos);
        const Object* painted = named(h, hid, "part (painted)");
        const Object* steel = named(h, hid, "part (steel)");
        CHECK(painted && steel);
        if (painted && steel) {
            // the file beside the .gltf is used where it is; the one inside becomes a file
            CHECK(std::filesystem::equivalent(std::filesystem::u8path(userText(painted, "material.Map")), std::filesystem::u8path(dir + "/beside.png")));
            CHECK(painted->color.Red() == 255 && painted->color.Green() == 188 && userText(painted, "material.Roughness") == "0.7");
            const std::string orm = userText(steel, "material.RoughnessMap");
            CHECK(orm.find("hand_textures") != std::string::npos && orm.find("orm.png") != std::string::npos && sameFile(orm, s.rough));
            CHECK(userText(steel, "material.RoughnessPacked") == "1" && userText(steel, "material.Metallic") == "1" && roughnessPacked(*steel));
            // out: the packed image goes on the metal as it came (the user's own grey image there is left out, batch 1)
            const SceneExportResult ro = exportScene(h, hid, dir + "/hand_out.glb");
            CHECK(ro.ok && ro.notes.empty() && ro.images == 2);
            CHECK(count(slurp(dir + "/hand_out.glb"), "\"metallicRoughnessTexture\"") == 1);
            const SceneExportResult ru = exportScene(h, hid, dir + "/hand_out.usda");
            CHECK(ru.ok && ru.differences.empty() && count(slurp(dir + "/hand_out.usda"), "RoughnessImage.outputs:g>") == 1);
        }
    }
}

TEST(uvmat_10_import_obj)
{
    using namespace dn;
    Scene s;
    buildNamed(s);
    const std::string dir = tmp("in_obj");
    std::filesystem::remove_all(std::filesystem::u8path(dir));
    std::filesystem::create_directories(std::filesystem::u8path(dir));
    std::string report;
    CHECK(exportFile(s.doc, all(s), dir + "/first.obj", 1, report));
    Document in;
    in.setUnits(ON::LengthUnitSystem::Millimeters);
    std::vector<ObjectId> ids;
    CHECK(importFile(in, dir + "/first.obj", ON_Xform::IdentityTransformation, ids, report));
    printf("    %s\n", report.c_str());
    // (an .obj names its groups by layer and number, in the order written: the wall 1, the plain box 3, the metal 6)
    const Object* wall = named(in, ids, "_1 (");
    const Object* metal = named(in, ids, "_6 (");
    const Object* plain = named(in, ids, "_3 (");
    CHECK(ids.size() == 6 && wall && metal && plain);
    if (wall && metal && plain) {
        // the images beside the .obj are used where they are
        CHECK(sameFile(userText(wall, "material.Map"), s.brick) && userText(wall, "material.Map").find("first_textures") != std::string::npos);
        CHECK(sameFile(userText(wall, "material.NormalMap"), s.normal));
        CHECK(sameFile(userText(metal, "material.RoughnessMap"), s.rough) && userText(metal, "material.Metallic") == "1");
        CHECK(userText(plain, "material.Map").empty() && wall->color == ON_Color(255, 255, 255));
        const ON_Mesh* wm = ON_Mesh::Cast(wall->geometry.get());
        CHECK(wm && wm->HasTextureCoordinates() && !uvGenerated(*wm));
    }
    // out again
    CHECK(exportFile(in, ids, dir + "/second.obj", 1, report));
    const std::string mtl1 = slurp(dir + "/first.mtl"), mtl2 = slurp(dir + "/second.mtl");
    CHECK(count(mtl2, "map_Kd ") == count(mtl1, "map_Kd ") && count(mtl2, "norm ") == count(mtl1, "norm ") && count(mtl2, "map_Pr ") == count(mtl1, "map_Pr "));
    CHECK(count(mtl1, "map_Kd ") == 2 && count(slurp(dir + "/second.obj"), "\nvt ") == count(slurp(dir + "/first.obj"), "\nvt "));
    // A .mtl as other programs write it: options before the name, a name with a blank, Kd 0.8 beside an image, map_Bump,
    // an image that is not there, a kind that is not taken.
    {
        std::filesystem::create_directories(std::filesystem::u8path(dir + "/tex"));
        std::filesystem::copy_file(std::filesystem::u8path(s.brick), std::filesystem::u8path(dir + "/tex/my brick.png"), std::filesystem::copy_options::overwrite_existing);
        std::filesystem::copy_file(std::filesystem::u8path(s.normal), std::filesystem::u8path(dir + "/tex/n.png"), std::filesystem::copy_options::overwrite_existing);
        std::ofstream(std::filesystem::u8path(dir + "/other.obj")) << "mtllib other.mtl\no tri\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nusemtl a\nf 1/1 2/2 3/3\n"
                                                                      "o tri2\nv 2 0 0\nv 3 0 0\nv 2 1 0\nusemtl b\nf 4/1 5/2 6/3\n";
        std::ofstream(std::filesystem::u8path(dir + "/other.mtl"))
            << "newmtl a\nKd 0.8 0.8 0.8\nd 0.5\nmap_Kd -s 1 1 1 -o 0 0 0 -clamp off tex\\my brick.png\nmap_Bump -bm 1.0 tex/n.png\nmap_d tex/alpha.png\n"
               "newmtl b\nKd 0.2 0.4 0.6\nPr 0.3\nmap_Kd tex/gone.png\n";
        Document o;
        std::vector<ObjectId> oid;
        CHECK(importFile(o, dir + "/other.obj", ON_Xform::IdentityTransformation, oid, report));
        printf("    %s\n", report.c_str());
        const Object* a = named(o, oid, "tri (a)");
        const Object* b = named(o, oid, "tri2 (b)");
        CHECK(a && b);
        if (a && b) {
            CHECK(sameFile(userText(a, "material.Map"), s.brick) && sameFile(userText(a, "material.NormalMap"), s.normal));
            CHECK(a->color == ON_Color(255, 255, 255) && userText(a, "material.Opacity") == "0.5");
            CHECK(userText(b, "material.Map").empty() && b->color == ON_Color(51, 102, 153) && userText(b, "Roughness") == "0.3");
        }
        CHECK(report.find("gone.png") != std::string::npos && report.find("the file is not found") != std::string::npos && report.find("map_d") != std::string::npos);
    }
    // Reading kept to a folder (a Sophicfire started with --files): an image outside it is not taken
    {
        const std::string outside = tmp("outside_of_in_obj");
        std::filesystem::create_directories(std::filesystem::u8path(outside));
        std::filesystem::copy_file(std::filesystem::u8path(s.brick), std::filesystem::u8path(outside + "/secret.png"), std::filesystem::copy_options::overwrite_existing);
        std::ofstream(std::filesystem::u8path(dir + "/reach.obj")) << "mtllib reach.mtl\no tri\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nusemtl a\nf 1/1 2/2 3/3\n";
        std::ofstream(std::filesystem::u8path(dir + "/reach.mtl")) << "newmtl a\nmap_Kd " << outside << "/secret.png\n";
        setUsdReadFolders({dir});
        Document o;
        std::vector<ObjectId> oid;
        CHECK(importFile(o, dir + "/reach.obj", ON_Xform::IdentityTransformation, oid, report));
        setUsdReadFolders({});
        CHECK(oid.size() == 1 && userText(o.find(oid[0]), "material.Map").empty() && report.find("outside the folders") != std::string::npos);
    }
    // Kept to folders, the other way: an image named by hand on an object and lying outside them is not written into an
    // export; and a file's inner images are kept only in a folder writing is allowed in.
    {
        const std::string outside = tmp("outside_of_in_obj");
        Document d;
        d.setUnits(ON::LengthUnitSystem::Millimeters);
        const ObjectId box = d.add(boxMesh(P(0, 0, 0), P(500, 500, 500)), 0);
        text(d, box, "material.Map", outside + "/secret.png");
        setUsdReadFolders({dir});
        const SceneExportResult r = exportScene(d, {box}, dir + "/reach.glb");
        setUsdReadFolders({});
        CHECK(r.ok && r.images == 0 && r.notes.size() == 1 && r.notes[0].find("outside the folders") != std::string::npos);
        // a .glb in a folder that may be read and not written: its image goes into the folder that may be written
        Scene s2;
        buildNamed(s2);
        const std::string readOnly = tmp("in_obj_read_only"), writable = tmp("in_obj_writable");
        std::filesystem::remove_all(std::filesystem::u8path(readOnly));
        std::filesystem::remove_all(std::filesystem::u8path(writable));
        std::filesystem::create_directories(std::filesystem::u8path(readOnly));
        std::filesystem::create_directories(std::filesystem::u8path(writable));
        CHECK(exportScene(s2.doc, all(s2), readOnly + "/scene.glb").ok);
        setImportedImageFolders({writable});
        Document in;
        in.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<ObjectId> ids;
        CHECK(importFile(in, readOnly + "/scene.glb", ON_Xform::IdentityTransformation, ids, report));
        setImportedImageFolders({});
        const Object* wall = named(in, ids, "wall");
        CHECK(wall && !std::filesystem::exists(std::filesystem::u8path(readOnly + "/scene_textures")));
        const std::string kept = std::filesystem::weakly_canonical(std::filesystem::u8path(userText(wall, "material.Map"))).string();
        const std::string under = std::filesystem::weakly_canonical(std::filesystem::u8path(writable) / "imported_textures").string();
        CHECK(kept.rfind(under, 0) == 0 && sameFile(kept, s2.brick) && report.find("not one this Sophicfire may write to") != std::string::npos);
    }
}

TEST(uvmat_11_import_usd)
{
    using namespace dn;
    Scene s;
    buildNamed(s);
    const std::string dir = tmp("in_usd");
    std::filesystem::remove_all(std::filesystem::u8path(dir));
    std::filesystem::create_directories(std::filesystem::u8path(dir));
    for (const char* ext : {"usda", "usdz"}) {
        const std::string first = dir + "/first." + ext;
        const SceneExportResult r1 = exportScene(s.doc, all(s), first);
        CHECK(r1.ok && r1.images == 3);
        Document in;
        in.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<ObjectId> ids;
        std::string report;
        CHECK(importFile(in, first, ON_Xform::IdentityTransformation, ids, report));
        printf("    %s\n", report.c_str());
        const Object* wall = named(in, ids, "wall");
        const Object* metal = named(in, ids, "metal");
        const Object* own = named(in, ids, "own");
        CHECK(ids.size() == 6 && wall && metal && own);
        if (!(wall && metal && own)) continue;
        const std::string map = userText(wall, "material.Map");
        // a .usda's images are beside it already; a package's become files beside the package
        CHECK(sameFile(map, s.brick) && map.find("first_textures") != std::string::npos);
        CHECK(sameFile(userText(wall, "material.NormalMap"), s.normal) && sameFile(userText(metal, "material.RoughnessMap"), s.rough));
        CHECK(userText(metal, "material.Metallic") == "1" && userText(metal, "material.RoughnessPacked").empty());
        CHECK(wall->color == ON_Color(255, 255, 255) && userText(own, "material.Map") == map);
        const ON_Mesh* wm = ON_Mesh::Cast(wall->geometry.get());
        CHECK(wm && wm->HasTextureCoordinates() && !uvGenerated(*wm));
        CHECK(report.find("no colour was brought in") == std::string::npos && report.find("3 images of the materials kept on 3 objects") != std::string::npos);
        // out again
        const std::string second = dir + "/second." + ext;
        const SceneExportResult r2 = exportScene(in, ids, second);
        for (const auto& n : r2.notes) printf("    left out: %s\n", n.c_str());
        for (const auto& d : r2.differences) printf("    difference: %s\n", d.c_str());
        CHECK(r2.ok && r2.differences.empty() && r2.images == 3 && r2.notes.empty());
        UsdRead u1, u2;
        std::string err;
        CHECK(readUsd(first, u1, &err) && readUsd(second, u2, &err));
        CHECK(u1.images.size() == u2.images.size() && u2.missingImages.empty());
        int uv1 = 0, uv2 = 0;
        for (const auto& g : u1.gprims) uv1 += g.uvs > 0 && g.uvOk() ? 1 : 0;
        for (const auto& g : u2.gprims) uv2 += g.uvs > 0 && g.uvOk() ? 1 : 0;
        CHECK(uv1 == 6 && uv2 == 6);
    }
    // The built-in materials' patterns survive a round too: out as images, in as images, out again
    {
        Document doc;
        doc.setUnits(ON::LengthUnitSystem::Millimeters);
        const ObjectId wall = doc.add(boxMesh(P(0, 0, 0), P(3600, 200, 2700)), 0);
        doc.setObjectName(wall, "brickwall");
        for (const auto& p : matlib::presets())
            if (std::string(p.id) == "red brick") matlib::assign(doc, {wall}, p);
        const SceneExportResult r1 = exportScene(doc, {wall}, dir + "/pattern.glb");
        CHECK(r1.ok && r1.images == 1);
        Document in;
        in.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<ObjectId> ids;
        std::string report;
        CHECK(importFile(in, dir + "/pattern.glb", ON_Xform::IdentityTransformation, ids, report));
        CHECK(ids.size() == 1);
        if (ids.size() == 1) {
            const Object* o = in.find(ids[0]);
            CHECK(userText(o, "material.Map").find("pattern_textures") != std::string::npos && o->color == ON_Color(0xa3, 0x48, 0x2f));
            const SceneExportResult r2 = exportScene(in, ids, dir + "/pattern2.glb");
            CHECK(r2.ok && r2.images == 1 && r2.notes.empty());
        }
    }
    // Holes: a perforated sheet's image cuts by its alpha; that is kept through each format and written out again
    for (const char* ext : {"glb", "usdz", "usda", "obj"}) {
        Document doc;
        doc.setUnits(ON::LengthUnitSystem::Millimeters);
        const ObjectId sheet = doc.add(boxMesh(P(0, 0, 0), P(1000, 3, 1000)), 0);
        for (const auto& p : matlib::presets())
            if (std::string(p.id) == "perforated metal") matlib::assign(doc, {sheet}, p);
        const std::string first = dir + "/holes." + ext;
        std::string report;
        if (std::string(ext) == "obj") CHECK(exportFile(doc, {sheet}, first, 1, report));
        else CHECK(exportScene(doc, {sheet}, first).ok);
        Document in;
        in.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<ObjectId> ids;
        CHECK(importFile(in, first, ON_Xform::IdentityTransformation, ids, report) && ids.size() == 1);
        if (ids.size() != 1) continue;
        const Object* o = in.find(ids[0]);
        if (userText(o, "material.Cutout") != "1") printf("    %s: %s\n", ext, report.c_str());
        CHECK(userText(o, "material.Cutout") == "1" && cutout(*o) && !userText(o, "material.Map").empty());
        CHECK(report.find("map_d") == std::string::npos);
        const SceneExportResult g = exportScene(in, ids, dir + "/holes_again_" + ext + ".glb");
        CHECK(g.ok && count(slurp(dir + "/holes_again_" + ext + ".glb"), "\"MASK\"") == 1);
        const SceneExportResult u = exportScene(in, ids, dir + "/holes_again_" + ext + ".usda");
        CHECK(u.ok && u.differences.empty() && count(slurp(dir + "/holes_again_" + ext + ".usda"), "opacityThreshold") == 1);
        CHECK(exportFile(in, ids, dir + "/holes_again_" + ext + ".obj", 1, report) && count(slurp(dir + "/holes_again_" + ext + ".mtl"), "map_d ") == 1);
    }
}

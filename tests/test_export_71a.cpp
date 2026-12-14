// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71A (docs/commands/batch71_blender_unreal.md, "71A"): ExportGltf and ExportUsd. A scene of a box, a cylinder, a
// SubD, a mesh, a curve, a block with 3 instances and a 62E cloner on 2 layers, written as .glb, .gltf, .usda and .usdz:
// the glTF follows the specification's structural rules, reading it back matches (counts, boxes, triangles, names),
// instances share their meshes, units are metres and the axis is turned; the USD text has the prims, upAxis,
// metersPerUnit, instanceable and the cage's subdivisionScheme; an empty selection, unicode names and a large mesh are
// handled; the export mesh cache makes each mesh once. Files go to the temporary folder (TMPDIR).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/Blocks.h"
#include "core/Cloner.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Gltf.h"
#include "core/SceneExport.h"
#include "core/SubD.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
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

std::string tmp(const std::string& name)
{
    const auto dir = std::filesystem::temp_directory_path() / "sf71a";
    std::filesystem::create_directories(dir);
    return (dir / std::filesystem::u8path(name)).string();
}

std::string slurp(const std::string& path)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

size_t countOf(const std::string& s, const std::string& what)
{
    size_t n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
}

// The test scene. Layers "Mass" (red) and "构件 Parts" (blue, a sublayer of Mass).
struct Scene {
    dn::Document doc;
    dn::ObjectId boxId = 0, cyl = 0, subd = 0, mesh = 0, curve = 0, cloner = 0;
    std::vector<dn::ObjectId> instances;
    std::vector<dn::ObjectId> all;
    Scene()
    {
        doc.beginUndo("scene");
        dn::Layer a;
        a.name = "Mass";
        a.color = ON_Color(255, 0, 0);
        const int la = doc.addLayer(a);
        dn::Layer b;
        b.name = "构件 Parts";
        b.color = ON_Color(0, 0, 255);
        b.parent = la;
        const int lb = doc.addLayer(b);
        boxId = doc.add(*box(P(0, 0, 0), P(100, 200, 300)), la);
        doc.setObjectName(boxId, "Box");
        doc.setObjectUserStrings(boxId, {{"Storey", "L2"}, {"Part", "core wall"}});
        ON_Cylinder c(ON_Circle(ON_Plane(P(500, 0, 0), ON_3dVector::ZAxis), 50), 200);
        std::unique_ptr<ON_Brep> cb(ON_BrepCylinder(c, true, true));
        cyl = doc.add(*cb, la);
        doc.setObjectName(cyl, "楼梯 一");
        std::unique_ptr<ON_SubD> sd = dn::subdFromMesh(boxMesh(P(800, 0, 0), P(900, 100, 100)), false);
        subd = doc.add(*sd, lb);
        doc.setObjectName(subd, "Pebble");
        mesh = doc.add(boxMesh(P(0, 500, 0), P(50, 550, 50)), lb);
        doc.setObjectName(mesh, "Scan");
        doc.setObjectColor(mesh, ON_Color(0, 255, 0));
        ON_LineCurve line(P(0, -100, 0), P(300, -100, 0));
        curve = doc.add(line, la);
        doc.setObjectName(curve, "Axis");
        // A block of one small box, 3 instances.
        const dn::ObjectId member = doc.add(*box(P(0, 0, 0), P(10, 10, 10)), lb);
        const dn::ObjectId first = dn::makeBlock(doc, {member}, P(0, 0, 0), "Chair");
        instances.push_back(first);
        const auto* def = doc.blockNamed("Chair");
        instances.push_back(dn::addInstance(doc, def->id, ON_Xform::TranslationTransformation(0, 1000, 0), lb));
        ON_Xform rot;
        rot.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        ON_Xform turned = ON_Xform::TranslationTransformation(200, 1000, 0) * rot;
        instances.push_back(dn::addInstance(doc, def->id, turned, lb));
        // A 62E cloner: one source, 4 clones in a line.
        const dn::ObjectId src = doc.add(*box(P(-5, -5, 0), P(5, 5, 20)), la);
        dn::ClonerDef d = dn::defaultCloner(dn::ClonerMode::Linear);
        std::string why;
        dn::setClonerParam(d, "Count", "4", &doc, why);
        dn::setClonerParam(d, "Spacing", "50", &doc, why);
        dn::setClonerParam(d, "Origin", "0,2000,0", &doc, why);
        cloner = dn::addCloner(doc, d, {src}, true, false, &why, "Fence");
        if (!cloner) std::printf("    addCloner: %s\n", why.c_str());
        doc.endUndo();
        all = {boxId, cyl, subd, mesh, curve, instances[0], instances[1], instances[2], cloner};
    }
};

const dn::GltfCheck::Node* nodeNamed(const dn::GltfCheck& c, const std::string& n)
{
    for (const auto& x : c.meshNodeList)
        if (x.name == n) return &x;
    return nullptr;
}

}  // namespace

TEST(export_71a_1_glb_scene)
{
    Scene s;
    CHECK(s.cloner != 0);
    const std::string path = tmp("scene.glb");
    const dn::SceneExportResult r = dn::exportScene(s.doc, s.all, path);
    std::printf("    %s\n", r.report.c_str());
    CHECK(r.ok);
    CHECK(r.objects == 8);  // the curve left out (glTF)
    CHECK(r.skipped == 1);
    CHECK(r.meshNodes == 4 + 3 + 4);  // box, cylinder, SubD, mesh; 3 chairs; 4 clones
    CHECK(r.differences.empty());
    for (const auto& d : r.differences) std::printf("    difference: %s\n", d.c_str());
    const dn::GltfCheck c = dn::checkGltf(path);
    for (const auto& p : c.problems) std::printf("    glTF problem: %s\n", p.c_str());
    CHECK(c.ok);
    CHECK(c.meshNodes == 11);
    // Instances share: the chair's mesh used by 3 nodes, the clone's by 4.
    CHECK(c.sharedMeshes >= 2);
    CHECK(c.maxMeshUses == 4);
    CHECK(c.meshes == 4 + 2);
    // Metres, Y up: the box 100 x 200 x 300 mm is x 0..0.1, y (its height) 0..0.3, z -0.2..0.
    CHECK(c.up == "Y" && c.units == "metres");
    const auto* b = nodeNamed(c, "Box");
    CHECK(b != nullptr);
    if (b) {
        CHECK(near(b->min.x, 0, 1e-6) && near(b->max.x, 0.1, 1e-6));
        CHECK(near(b->min.y, 0, 1e-6) && near(b->max.y, 0.3, 1e-6));
        CHECK(near(b->min.z, -0.2, 1e-6) && near(b->max.z, 0, 1e-6));
    }
    // Read back by 39N's reader (turned to Z up again): the names and the boxes in metres.
    std::vector<dn::GltfMesh> back;
    CHECK(dn::readGltf(path, back));
    CHECK(back.size() == 11);
    bool stair = false;
    for (const auto& g : back) {
        if (g.name == "楼梯 一") {
            stair = true;
            const ON_BoundingBox bb = g.mesh.BoundingBox();
            CHECK(near(bb.m_min.x, 0.45, 1e-4) && near(bb.m_max.z, 0.2, 1e-4));
        }
    }
    CHECK(stair);
    // Extras: the layer path, user text; materials: the mesh's own green, the box's layer red, as linear PBR.
    const std::string text = slurp(path);
    CHECK(text.find("\"Storey\":\"L2\"") != std::string::npos);
    CHECK(text.find("\"layer\":\"Mass::构件 Parts\"") != std::string::npos);
    CHECK(text.find("\"block\":\"Chair\"") != std::string::npos);
    CHECK(text.find("\"cloner\":\"yes\"") != std::string::npos);
    CHECK(text.find("\"baseColorFactor\":[0,1,0,1]") != std::string::npos);
    CHECK(text.find("\"baseColorFactor\":[1,0,0,1]") != std::string::npos);
    CHECK(text.find("\"metallicFactor\":0") != std::string::npos && text.find("\"roughnessFactor\":0.5") != std::string::npos);
}

TEST(export_71a_2_gltf_text_unicode_path)
{
    Scene s;
    const std::string path = tmp("导出 场景.gltf");
    const dn::SceneExportResult r = dn::exportScene(s.doc, s.all, path);
    CHECK(r.ok && r.differences.empty());
    const auto bin = std::filesystem::u8path(tmp("导出 场景.bin"));
    CHECK(std::filesystem::exists(bin));
    CHECK(r.bytes == (long long)(std::filesystem::file_size(std::filesystem::u8path(path)) + std::filesystem::file_size(bin)));
    const dn::GltfCheck c = dn::checkGltf(path);
    for (const auto& p : c.problems) std::printf("    glTF problem: %s\n", p.c_str());
    CHECK(c.ok);
    CHECK(slurp(path).find("%E5%AF%BC") != std::string::npos);  // the .bin's name percent-encoded in its uri
}

TEST(export_71a_3_usda)
{
    Scene s;
    const std::string path = tmp("scene.usda");
    dn::SceneExportOptions o;
    o.curves = true;
    const dn::SceneExportResult r = dn::exportScene(s.doc, s.all, path, o);
    std::printf("    %s\n", r.report.c_str());
    for (const auto& d : r.differences) std::printf("    difference: %s\n", d.c_str());
    CHECK(r.ok && r.differences.empty());
    CHECK(r.objects == 9 && r.skipped == 0);
    const std::string t = slurp(path);
    CHECK(t.rfind("#usda 1.0", 0) == 0);
    CHECK(t.find("upAxis = \"Z\"") != std::string::npos);
    CHECK(t.find("metersPerUnit = 1\n") != std::string::npos);
    CHECK(t.find("defaultPrim = \"Sophicfire\"") != std::string::npos);
    CHECK(countOf(t, "instanceable = true") == 3 + 1 + 4);  // the chairs, the cloner, its clones (nested)
    CHECK(countOf(t, "subdivisionScheme = \"catmullClark\"") == 1);
    CHECK(t.find("class Scope \"SophicfireBlocks\"") != std::string::npos);
    CHECK(t.find("def BasisCurves") != std::string::npos);
    CHECK(t.find("info:id = \"UsdPreviewSurface\"") != std::string::npos);
    CHECK(t.find("custom string userProperties:Storey = \"L2\"") != std::string::npos);
    CHECK(t.find("custom string userProperties:name = \"楼梯 一\"") != std::string::npos);
    CHECK(t.find("def Xform \"Mass\"") != std::string::npos);
    dn::UsdRead u;
    std::string err;
    CHECK(dn::readUsd(path, u, &err));
    CHECK(u.upAxis == "Z" && u.metersPerUnit == 1);
    CHECK(u.instanceable == 8);
    int meshes = 0, curves = 0, cages = 0, inInstances = 0;
    for (const auto& g : u.gprims) {
        meshes += g.type == "Mesh";
        curves += g.type == "BasisCurves";
        cages += g.subdivisionScheme == "catmullClark" && g.type == "Mesh";
        inInstances += g.underInstance;
    }
    CHECK(meshes == 11 && curves == 1 && cages == 1 && inInstances == 7);
    // The box in metres, Z up.
    for (const auto& g : u.gprims)
        if (g.name == "Box") CHECK(near(g.box.m_max.x, 0.1, 1e-6) && near(g.box.m_max.y, 0.2, 1e-6) && near(g.box.m_max.z, 0.3, 1e-6));
    // SubD=Mesh: no cage.
    o.subdCage = false;
    const std::string p2 = tmp("scene_mesh.usda");
    const auto r2 = dn::exportScene(s.doc, s.all, p2, o);
    CHECK(r2.ok && r2.differences.empty());
    CHECK(countOf(slurp(p2), "catmullClark") == 0);
}

TEST(export_71a_4_usdz)
{
    Scene s;
    const std::string path = tmp("scene.usdz");
    const auto r = dn::exportScene(s.doc, s.all, path);
    for (const auto& d : r.differences) std::printf("    difference: %s\n", d.c_str());
    CHECK(r.ok && r.differences.empty());
    dn::UsdRead u;
    CHECK(dn::readUsd(path, u));
    CHECK(u.usdz && u.packageProblems.empty());
    const std::string z = slurp(path);
    const unsigned nameLen = unsigned((unsigned char)z[26]) | (unsigned((unsigned char)z[27]) << 8);
    const unsigned extraLen = unsigned((unsigned char)z[28]) | (unsigned((unsigned char)z[29]) << 8);
    CHECK((30 + nameLen + extraLen) % 64 == 0);
    CHECK(z[8] == 0 && z[9] == 0);  // stored
}

TEST(export_71a_5_empty_and_refused)
{
    Scene s;
    auto r = dn::exportScene(s.doc, {}, tmp("empty.glb"));
    CHECK(!r.ok && r.report.find("Nothing to export") != std::string::npos);
    r = dn::exportScene(s.doc, {s.curve}, tmp("curve.glb"));  // only a curve: nothing glTF writes
    CHECK(!r.ok && r.report.find("Nothing to export") != std::string::npos);
    r = dn::exportScene(s.doc, {s.boxId}, tmp("box.fbx"));
    CHECK(!r.ok && r.report.find(".glb") != std::string::npos);
    r = dn::exportScene(s.doc, {s.boxId}, tmp("no_such_folder/box.glb"));
    CHECK(!r.ok && r.report.find("no folder") != std::string::npos);
    // Only the curve, in USD with Curves=Yes: written.
    dn::SceneExportOptions o;
    o.curves = true;
    r = dn::exportScene(s.doc, {s.curve}, tmp("curve.usda"), o);
    CHECK(r.ok && r.meshNodes == 0);
}

TEST(export_71a_6_large)
{
    dn::Document doc;
    ON_Mesh m;
    const int n = 400;  // 400 x 400 quads: 320 000 triangles
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m.m_V.Append(ON_3fPoint(float(i * 10), float(j * 10), float(std::sin(i * 0.05) * std::cos(j * 0.05) * 100)));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) m.SetQuad(m.FaceCount(), j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1, (j + 1) * (n + 1) + i);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    doc.beginUndo("big");
    const dn::ObjectId id = doc.add(m);
    doc.endUndo();
    for (const char* name : {"large.glb", "large.usda"}) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = dn::exportScene(doc, {id}, tmp(name));
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    %s: %lld triangles, %.1f MB, write %.2f s, read back %.2f s (total %.2f s)\n", name, r.triangles, r.bytes / 1048576.0, r.seconds,
                    r.checkSeconds, sec);
        CHECK(r.ok && r.differences.empty());
        CHECK(r.triangles == 320000);
    }
    CHECK(dn::checkGltf(tmp("large.glb")).ok);
}

TEST(export_71a_7_mesh_cache)
{
    Scene s;
    dn::exportScene(s.doc, s.all, tmp("cache1.glb"));
    const size_t made = dn::exportMeshesMade();
    CHECK(dn::exportMeshCacheEntries() >= 6);
    dn::exportScene(s.doc, s.all, tmp("cache2.usda"));
    dn::exportScene(s.doc, s.all, tmp("cache3.glb"));
    CHECK(dn::exportMeshesMade() == made);  // the same meshes, made once (USD's cage is not a mesh of the cache)
    // The object is untouched: still a brep.
    CHECK(ON_Brep::Cast(s.doc.find(s.boxId)->geometry.get()) != nullptr);
    // Another quality: made again.
    dn::SceneExportOptions o;
    o.quality = 2;
    dn::exportScene(s.doc, {s.cyl}, tmp("cache4.glb"), o);
    CHECK(dn::exportMeshesMade() == made + 1);
}

TEST(export_71a_8_commands)
{
    Scene s;
    std::string said;
    dn::CommandRunner run{s.doc};
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    s.doc.setSelection({});
    const std::string glb = tmp("cmd.glb");
    std::filesystem::remove(std::filesystem::u8path(glb));
    run.start("ExportGltf", glb);
    CHECK(said.find("Nothing selected") != std::string::npos);
    CHECK(!std::filesystem::exists(std::filesystem::u8path(glb)));
    s.doc.setSelection(s.all);
    said.clear();
    run.start("ExportGltf", "Quality=Coarse " + glb);
    CHECK(std::filesystem::exists(std::filesystem::u8path(glb)));
    CHECK(said.find("match") != std::string::npos);
    // Asked step by step: the path at the prompt, options typed Name=Value first.
    said.clear();
    const std::string usd = tmp("cmd.usda");
    run.start("ExportUsd", "");
    run.input(dn::Input::typed("SubD=Mesh"));
    run.input(dn::Input::typed("Curves=Yes"));
    run.input(dn::Input::typed(usd));
    CHECK(!run.active());
    const std::string t = slurp(usd);
    CHECK(t.find("catmullClark") == std::string::npos && t.find("BasisCurves") != std::string::npos);
    // A wrong ending is said, the prompt stays.
    run.start("ExportUsd", "");
    run.input(dn::Input::typed(tmp("x.glb")));
    CHECK(run.active());
    run.input(dn::Input::escape());
    run.start("ExportUsd", "SubD=Cage Curves=No");  // back to the defaults for later tests
    run.input(dn::Input::escape());
    run.start("ExportGltf", "Quality=Medium");
    run.input(dn::Input::escape());
}

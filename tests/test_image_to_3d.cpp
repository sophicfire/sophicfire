// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card I3D (docs/commands/image_to_3d_launcher.md): a mesh made on an image-to-3D platform brought back as a reference.
// A chair-like mesh made here (a seat, four legs, a back) stands in for a generated one: written as a GLB and as an
// OBJ the way such platforms write them (+Y up, metres in the GLB), turned 30 degrees about its up, moved off the
// origin. Imported with the Image to 3D window's options (Import AsReference=Yes Orient=Yes Layer="Image to 3D"
// Height=800), it stands on the ground with +Z up, 800 tall, its mirror plane on x = 0, marked a reference, on the
// layer "Image to 3D" (made once, used again); the window's line reads the faces, size, turn, scale and mirror plane;
// one undo takes it all back, the new layer too.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ImageTo3D.h"
#include "testing.h"

namespace {

std::string scratchFile(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_test_i3d";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

struct Tri {
    std::vector<ON_3dPoint> v;
    std::vector<int> q;  // quads, 4 indices each
};

// An axis-aligned box (mm, +Z up) added as 6 quads facing out.
void addBox(Tri& t, double x0, double y0, double z0, double x1, double y1, double z1)
{
    const int b = int(t.v.size());
    for (int k = 0; k < 8; ++k) t.v.emplace_back(k & 1 ? x1 : x0, k & 2 ? y1 : y0, k & 4 ? z1 : z0);
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto& q : f)
        for (int k : q) t.q.push_back(b + k);
}

// The chair in its own frame (mirror plane x = 0, 870 tall), turned 30 degrees about z and moved off the origin.
Tri chair()
{
    Tri t;
    addBox(t, -200, -200, 430, 200, 200, 470);  // seat
    for (double sx : {-1.0, 1.0})
        for (double sy : {-1.0, 1.0}) addBox(t, sx * 185 - 15, sy * 185 - 15, 0, sx * 185 + 15, sy * 185 + 15, 430);  // legs
    addBox(t, -200, 170, 470, 200, 200, 870);  // back
    ON_Xform rot, mv;
    rot.Rotation(30 * ON_PI / 180, ON_3dVector(0, 0, 1), ON_3dPoint(0, 0, 0));
    mv = ON_Xform::TranslationTransformation(ON_3dVector(500, 300, 200));
    for (auto& p : t.v) p.Transform(mv * rot);
    return t;
}

// +Z up (mm) to the platforms' +Y up: (x, y, z) -> (x, z, -y).
ON_3dPoint yUp(const ON_3dPoint& p) { return ON_3dPoint(p.x, p.z, -p.y); }

std::string writeGlb(const Tri& t)
{
    std::string bin;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& p : t.v) {
        const ON_3dPoint g = yUp(p);
        const float f[3] = {float(g.x / 1000), float(g.y / 1000), float(g.z / 1000)};  // metres
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], f[k]), hi[k] = std::max(hi[k], f[k]);
        bin.append(reinterpret_cast<const char*>(f), sizeof f);
    }
    const size_t posBytes = bin.size();
    std::vector<std::uint32_t> idx;
    for (size_t i = 0; i < t.q.size(); i += 4) {
        const int* q = &t.q[i];
        for (int k : {q[0], q[1], q[2], q[0], q[2], q[3]}) idx.push_back(std::uint32_t(k));
    }
    bin.append(reinterpret_cast<const char*>(idx.data()), idx.size() * 4);
    auto fl = [](float v) {
        char b[32];
        std::snprintf(b, sizeof b, "%.6g", double(v));
        return std::string(b);
    };
    std::string json = "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"chair\",\"mesh\":0}],"
                       "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],"
                       "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":" + std::to_string(t.v.size()) +
                       ",\"type\":\"VEC3\",\"min\":[" + fl(lo[0]) + "," + fl(lo[1]) + "," + fl(lo[2]) + "],\"max\":[" + fl(hi[0]) + "," +
                       fl(hi[1]) + "," + fl(hi[2]) + "]},{\"bufferView\":1,\"componentType\":5125,\"count\":" + std::to_string(idx.size()) +
                       ",\"type\":\"SCALAR\"}],\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":" + std::to_string(posBytes) +
                       "},{\"buffer\":0,\"byteOffset\":" + std::to_string(posBytes) + ",\"byteLength\":" + std::to_string(idx.size() * 4) +
                       "}],\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}]}";
    while (json.size() % 4) json += ' ';
    while (bin.size() % 4) bin += '\0';
    auto u32 = [](std::string& s, std::uint32_t v) {
        for (int k = 0; k < 4; ++k) s += char((v >> (8 * k)) & 0xff);
    };
    std::string out = "glTF";
    u32(out, 2);
    u32(out, std::uint32_t(12 + 8 + json.size() + 8 + bin.size()));
    u32(out, std::uint32_t(json.size()));
    u32(out, 0x4E4F534Au);
    out += json;
    u32(out, std::uint32_t(bin.size()));
    u32(out, 0x004E4942u);
    out += bin;
    const std::string path = scratchFile("chair generated.glb");  // a space in the name, as downloads often have
    std::ofstream(path, std::ios::binary) << out;
    return path;
}

std::string writeObj(const Tri& t)
{
    const std::string path = scratchFile("chair generated.obj");
    std::ofstream f(path);
    f << "# a generated mesh, +Y up\no chair\n";
    for (const auto& p : t.v) {
        const ON_3dPoint g = yUp(p);
        f << "v " << g.x << " " << g.y << " " << g.z << "\n";
    }
    for (size_t i = 0; i < t.q.size(); i += 4) f << "f " << t.q[i] + 1 << " " << t.q[i + 1] + 1 << " " << t.q[i + 2] + 1 << " " << t.q[i + 3] + 1 << "\n";
    return path;
}

int layerNamed(const dn::Document& doc, const std::string& name)
{
    for (size_t k = 0; k < doc.layers().size(); ++k)
        if (doc.layers()[k].name == name) return int(k);
    return -1;
}

// One import the way the window does it; checks it, then undoes it.
void importChecked(const std::string& path, const char* what)
{
    std::printf("    %s\n", what);
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const size_t layersBefore = doc.layers().size(), undoBefore = doc.undoCount();
    run.start("Import", dn::imageTo3DImportArgs(path, 800));
    CHECK(!run.active());
    std::printf("    %s", said.c_str());
    CHECK(doc.objects().size() == 1);
    if (doc.objects().empty()) return;
    const dn::Object& o = doc.objects().front();
    const ON_BoundingBox b = o.geometry->BoundingBox();
    CHECK(std::abs(b.m_min.z) < 0.5);                    // on the ground
    CHECK(std::abs(b.m_max.z - 800) < 1);                // 800 tall
    CHECK(std::abs(b.m_min.x + b.m_max.x) < 2);          // its mirror plane on x = 0
    CHECK(std::abs((b.m_max.x - b.m_min.x) - 400 * 800 / 870.0) < 4);  // the seat's width across x: turned back square
    CHECK(o.reference);                                  // marked a reference
    const int layer = layerNamed(doc, dn::kImageTo3DLayer);
    CHECK(layer >= 0 && o.layer == layer);               // on "Image to 3D"
    CHECK(doc.layers().size() == layersBefore + 1);
    CHECK(doc.undoCount() == undoBefore + 1);            // one undo step

    // The window's line.
    const dn::ImageTo3DResult r = dn::imageTo3DResult(doc, {o.id}, said);
    const std::string line = dn::imageTo3DLine(r);
    std::printf("    line: %s\n", line.c_str());
    CHECK(r.objects == 1 && r.faces == 6 * 6 * (path.size() > 4 && path.substr(path.size() - 4) == ".glb" ? 2 : 1));
    CHECK(std::abs(r.sz - 800) < 1);
    CHECK(r.scale > 0.8 && r.scale < 0.95);  // 800 / 870 (and metres to mm in the GLB, before)
    CHECK(!r.turned.empty());
    CHECK(!r.mirror.empty() && r.mirrorAligned);
    CHECK(std::abs(std::abs(r.mirrorTurn) - 30) < 1.5 || std::abs(std::abs(r.mirrorTurn) - 60) < 1.5);

    // A second import uses the same layer.
    run.start("Import", dn::imageTo3DImportArgs(path, 0));
    CHECK(doc.objects().size() == 2 && doc.layers().size() == layersBefore + 1);
    CHECK(doc.objects().back().layer == layer && doc.objects().back().reference);
    CHECK(doc.undo());
    // One undo takes the first one back, the new layer with it.
    CHECK(doc.undo());
    CHECK(doc.objects().empty());
    CHECK(doc.layers().size() == layersBefore && layerNamed(doc, dn::kImageTo3DLayer) < 0);
}

}  // namespace

TEST(i3d_import_args)
{
    CHECK(dn::imageTo3DImportArgs("/a b/c.glb", 800) == "\"/a b/c.glb\" AsReference=Yes Orient=Yes Layer=\"Image to 3D\" Height=800");
    CHECK(dn::imageTo3DImportArgs("/x.obj", 0) == "\"/x.obj\" AsReference=Yes Orient=Yes Layer=\"Image to 3D\"");
}

TEST(i3d_import_glb_and_obj)
{
    dn::initOpenNurbs();
    const Tri t = chair();
    importChecked(writeGlb(t), "GLB (+Y up, metres, turned 30 degrees, off the origin)");
    importChecked(writeObj(t), "OBJ (+Y up, mm, turned 30 degrees, off the origin)");
}

TEST(i3d_line_from_report)
{
    const std::string report =
        "Imported 1 mesh (10 faces, 8 vertices) from x.glb: size 1 x 2 x 3. Put right (Orient): turned +y up to +z: 90 degrees about x; "
        "scaled by 0.5 (its height now 800). Now from (0, 0, 0) to (1, 1, 1), size 1 x 1 x 1. Mirror plane: a clear mirror (mirrored "
        "surface off by 0.1 on average, 0.2% of its size; at most 1), was through (1, 2, 0) across (0.8, 0.5, 0); turned -30 degrees about "
        "z and moved so it is x = 0 (Symmetry=X in QuadRemesh and the SubD tools use it). On layer \"Image to 3D\".";
    dn::Document doc;
    const dn::ImageTo3DResult r = dn::imageTo3DResult(doc, {}, report);
    CHECK(r.turned == "+y up to +z: 90 degrees about x");
    CHECK(std::abs(r.scale - 0.5) < 1e-9);
    CHECK(r.mirror == "a clear mirror");
    CHECK(r.mirrorAligned && std::abs(r.mirrorTurn + 30) < 1e-9);
    const dn::ImageTo3DResult none = dn::imageTo3DResult(doc, {}, "Imported 1 mesh. Put right (Orient): turned none (+z is up already); not scaled. "
                                                                  "No mirror plane looked for (Mirror works on meshes).");
    CHECK(none.turned == "none (+z is up already)" && none.scale == 0 && none.mirror.empty());
    CHECK(dn::imageTo3DLine(none).find("not scaled; mirror plane: none found") != std::string::npos);
}

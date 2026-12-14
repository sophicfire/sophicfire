// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39N (docs/commands/batch39_plan.md): a mesh as a reference mass. glTF read with its nodes' transforms and in
// metres; the reference state (left out of ExportAll, kept in the file, undone); AlignReference's turn, size and place in
// one step; MeshFit's plane, cylinder, sphere and cone on a noisy mesh made here (box + cylinder + sphere) within 2 %;
// MeshRegions lists the three. Every model and file is made here.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Gltf.h"
#include "core/Import.h"
#include "core/MeshFit.h"
#include "testing.h"

namespace {

// A repeatable noise in -1..1 from an integer.
double noise(std::uint32_t i)
{
    i ^= i >> 16, i *= 0x7feb352dU, i ^= i >> 15, i *= 0x846ca68bU, i ^= i >> 16;
    return double(i) / double(0xffffffffU) * 2 - 1;
}

struct Builder {
    ON_Mesh m;
    double amp = 0;
    std::uint32_t seed = 1;
    int vertex(const ON_3dPoint& p, const ON_3dVector& n)
    {
        m.m_V.Append(ON_3fPoint(p + amp * noise(seed++) * n));
        return m.m_V.Count() - 1;
    }
    void quad(int a, int b, int c, int d) { m.SetQuad(m.FaceCount(), a, b, c, d); }
    void tri(int a, int b, int c) { m.SetTriangle(m.FaceCount(), a, b, c); }
    // A box face: a grid of n x n quads from `o` along u and v (outward normal u x v).
    void grid(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, int n)
    {
        ON_3dVector nrm = ON_CrossProduct(u, v);
        nrm.Unitize();
        std::vector<int> id;
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) id.push_back(vertex(o + (double(i) / n) * u + (double(j) / n) * v, nrm));
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) quad(id[size_t(j * (n + 1) + i)], id[size_t(j * (n + 1) + i + 1)], id[size_t((j + 1) * (n + 1) + i + 1)], id[size_t((j + 1) * (n + 1) + i)]);
    }
    void box(const ON_3dPoint& a, const ON_3dPoint& b, int n)
    {
        const ON_3dVector X(b.x - a.x, 0, 0), Y(0, b.y - a.y, 0), Z(0, 0, b.z - a.z);
        grid(a, Y, X, n);            // bottom (-z)
        grid(a + Z, X, Y, n);        // top
        grid(a, X, Z, n);            // front (-y)
        grid(a + Y, Z, X, n);        // back
        grid(a, Z, Y, n);            // left (-x)
        grid(a + X, Y, Z, n);        // right
    }
    // A cylinder standing on `base`: side rings (shared round) and fan caps.
    void cylinder(const ON_3dPoint& base, double r, double h, int around, int up)
    {
        std::vector<int> id;
        for (int j = 0; j <= up; ++j)
            for (int i = 0; i < around; ++i) {
                const double t = 2 * ON_PI * i / around;
                const ON_3dVector n(std::cos(t), std::sin(t), 0);
                id.push_back(vertex(base + r * n + ON_3dVector(0, 0, h * j / up), n));
            }
        for (int j = 0; j < up; ++j)
            for (int i = 0; i < around; ++i) {
                const int i1 = (i + 1) % around;
                quad(id[size_t(j * around + i)], id[size_t(j * around + i1)], id[size_t((j + 1) * around + i1)], id[size_t((j + 1) * around + i)]);
            }
        const int top = vertex(base + ON_3dVector(0, 0, h), ON_3dVector(0, 0, 1)), bottom = vertex(base, ON_3dVector(0, 0, -1));
        for (int i = 0; i < around; ++i) {
            const int i1 = (i + 1) % around;
            tri(id[size_t(up * around + i)], id[size_t(up * around + i1)], top);
            tri(id[size_t(i1)], id[size_t(i)], bottom);
        }
    }
    void sphere(const ON_3dPoint& c, double r, int around, int rows)
    {
        std::vector<int> id;
        for (int j = 1; j < rows; ++j)
            for (int i = 0; i < around; ++i) {
                const double phi = ON_PI * j / rows - ON_PI / 2, t = 2 * ON_PI * i / around;
                const ON_3dVector n(std::cos(phi) * std::cos(t), std::cos(phi) * std::sin(t), std::sin(phi));
                id.push_back(vertex(c + r * n, n));
            }
        for (int j = 0; j + 1 < rows - 1; ++j)
            for (int i = 0; i < around; ++i) {
                const int i1 = (i + 1) % around;
                quad(id[size_t(j * around + i)], id[size_t(j * around + i1)], id[size_t((j + 1) * around + i1)], id[size_t((j + 1) * around + i)]);
            }
        const int south = vertex(c - ON_3dVector(0, 0, r), ON_3dVector(0, 0, -1)), north = vertex(c + ON_3dVector(0, 0, r), ON_3dVector(0, 0, 1));
        const int last = (rows - 2) * around;
        for (int i = 0; i < around; ++i) {
            const int i1 = (i + 1) % around;
            tri(id[size_t(i1)], id[size_t(i)], south);
            tri(id[size_t(last + i)], id[size_t(last + i1)], north);
        }
    }
};

// The card's test mass: a box 120 x 80 x 40, a cylinder r 20 h 60 standing on it, a sphere r 25 beside, noise 0.3.
ON_Mesh testMass()
{
    Builder b;
    b.amp = 0.3;
    b.box(ON_3dPoint(0, 0, 0), ON_3dPoint(120, 80, 40), 12);
    b.cylinder(ON_3dPoint(40, 40, 40), 20, 60, 48, 12);
    b.sphere(ON_3dPoint(200, 40, 25), 25, 48, 24);
    b.m.ComputeVertexNormals();
    return b.m;
}

bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::max(std::abs(b), 1e-9); }

std::string scratch(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_test_39n";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

// A small GLB: one triangle-pair square (1 x 1 m in glTF's XZ plane, facing +Y) under a parent node moved by
// (2, 0, 0) and a child scaled 0.5 and moved (0, 1, 0).
std::string writeGlb(bool withMatrix)
{
    const float pos[] = {0, 0, 0, 1, 0, 0, 1, 0, -1, 0, 0, -1};
    const std::uint16_t idx[] = {0, 1, 2, 0, 2, 3};
    std::string bin(reinterpret_cast<const char*>(pos), sizeof pos);
    bin.append(reinterpret_cast<const char*>(idx), sizeof idx);
    while (bin.size() % 4) bin += '\0';
    std::string json =
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"parent\",\"translation\":[2,0,0],\"children\":[1]},";
    json += withMatrix ? "{\"name\":\"plate\",\"mesh\":0,\"matrix\":[0.5,0,0,0, 0,0.5,0,0, 0,0,0.5,0, 0,1,0,1]}],"
                       : "{\"name\":\"plate\",\"mesh\":0,\"translation\":[0,1,0],\"scale\":[0.5,0.5,0.5]}],";
    json += "\"meshes\":[{\"name\":\"m\",\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],"
            "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[0,0,-1],\"max\":[1,0,0]},"
            "{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
            "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":48,\"byteLength\":12}],"
            "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}]}";
    while (json.size() % 4) json += ' ';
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
    const std::string path = scratch(withMatrix ? "plate_matrix.glb" : "plate.glb");
    std::ofstream(path, std::ios::binary) << out;
    return path;
}

}  // namespace

TEST(n39_gltf_nodes_and_units)
{
    for (bool matrix : {false, true}) {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(dn::importFile(doc, writeGlb(matrix), ON_Xform::IdentityTransformation, ids, report));
        std::printf("    %s\n", report.c_str());
        CHECK(ids.size() == 1);
        if (ids.empty()) continue;
        const ON_Mesh* m = ON_Mesh::Cast(doc.find(ids[0])->geometry.get());
        CHECK(m && m->FaceCount() == 2);
        const ON_BoundingBox b = m->BoundingBox();
        // glTF: x 2..2.5, y 1 (the plate's plane), z -0.5..0 (metres) -> +Z up: x 2000..2500, y 0..500, z 1000 (mm).
        CHECK(std::abs(b.m_min.x - 2000) < 1e-3 && std::abs(b.m_max.x - 2500) < 1e-3);
        CHECK(std::abs(b.m_min.y - 0) < 1e-3 && std::abs(b.m_max.y - 500) < 1e-3);
        CHECK(std::abs(b.m_min.z - 1000) < 1e-3 && std::abs(b.m_max.z - 1000) < 1e-3);
        CHECK(doc.find(ids[0])->name == "plate");
        CHECK(report.find("scaled by 1000") != std::string::npos);
    }
    // A .gltf with its buffer in a data URI reads the same.
    dn::Document doc;
    const std::string glb = writeGlb(false);
    std::vector<dn::GltfMesh> meshes;
    std::string error;
    CHECK(dn::readGltf(glb, meshes, &error) && meshes.size() == 1);
    // A broken file says why.
    const std::string bad = scratch("bad.gltf");
    std::ofstream(bad) << "{\"asset\":{\"version\":\"2.0\"},\"meshes\":[]}";
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(!dn::importFile(doc, bad, ON_Xform::IdentityTransformation, ids, report));
    CHECK(report.find("no meshes") != std::string::npos);
}

TEST(n39_reference_state)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = doc.add(testMass());
    const dn::ObjectId other = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    run.start("SetReference", "Id=" + std::to_string(id));
    CHECK(doc.find(id)->reference && doc.find(id)->locked);
    CHECK(!doc.isSelectable(*doc.find(id)));
    const auto shown = dn::shownObjects(doc);
    CHECK(shown.size() == 1 && shown[0] == other);
    // Kept in the file.
    const std::string path = scratch("reference.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int refs = 0;
    for (const dn::Object& o : back.objects()) refs += o.reference && o.locked && o.userStrings.empty();
    CHECK(refs == 1);
    // Turned off by id.
    run.start("SetReference", "Reference=No Id=" + std::to_string(id));
    CHECK(!doc.find(id)->reference && !doc.find(id)->locked);
    CHECK(run.lastEnded().message.find("No longer a reference") != std::string::npos);
}

TEST(n39_align_turn_size_place)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // The mass lying on its side as glTF's +Y-up would leave it unturned: its up is -y here, 3x too big, far away.
    ON_Mesh m = testMass();
    ON_Xform rot;
    rot.Rotation(ON_3dVector(0, 0, 1), ON_3dVector(0, -1, 0), ON_3dPoint::Origin);
    m.Transform(ON_Xform::TranslationTransformation(500, 300, -70) * ON_Xform::DiagonalTransformation(3.0) * rot);
    const dn::ObjectId id = doc.add(m);
    doc.setReference(id, true);
    run.start("AlignReference", "Up=-y Height=400");
    std::printf("    %s\n", run.lastEnded().message.c_str());
    const ON_BoundingBox b = doc.find(id)->geometry->BoundingBox();
    CHECK(std::abs(b.m_max.z - b.m_min.z - 400) < 1e-3);
    CHECK(std::abs(b.m_min.z) < 1e-3);  // a mesh keeps float vertices
    CHECK(std::abs(0.5 * (b.m_min.x + b.m_max.x)) < 1e-3 && std::abs(0.5 * (b.m_min.y + b.m_max.y)) < 1e-3);
    CHECK(doc.find(id)->reference);  // still a reference
    CHECK(run.lastEnded().message.find("90 degrees about x") != std::string::npos);
    CHECK(run.lastEnded().message.find("scaled by") != std::string::npos);
}

TEST(n39_fit_box_cylinder_sphere_within_2_percent)
{
    const ON_Mesh m = testMass();
    // The box's top (faces facing up whose middles lie below 41: not the cylinder's top).
    std::vector<int> top;
    for (int f : dn::meshFacesFacing(m, ON_3dVector(0, 0, 1), 20))
        if (m.m_V[m.m_F[f].vi[0]].z < 41) top.push_back(f);
    const dn::ShapeFit plane = dn::fitMeshRegion(m, top, dn::FitShape::Plane);
    std::printf("    %s\n", dn::fitText(plane).c_str());
    CHECK(plane.valid && std::abs(plane.axis.z) > 0.999 && std::abs(plane.origin.z - 40) < 0.02 * 40);
    // The cylinder's side, grown from a point on it.
    const auto side = dn::meshGrowRegion(m, ON_3dPoint(60, 40, 70), 20);
    const auto fits = dn::fitMeshRegionAll(m, side);
    std::printf("    %s\n", dn::fitText(fits[0]).c_str());
    CHECK(fits[0].shape == dn::FitShape::Cylinder);
    CHECK(near(fits[0].radius, 20, 0.02) && std::abs(fits[0].axis.z) > 0.999);
    CHECK(fits[0].centre.DistanceTo(ON_3dPoint(40, 40, 70)) < 0.02 * 60);
    CHECK(near(fits[0].to - fits[0].from, 60, 0.02));
    // The sphere, grown from its side.
    const auto ball = dn::meshGrowRegion(m, ON_3dPoint(225, 40, 25), 20);
    const auto sf = dn::fitMeshRegionAll(m, ball);
    std::printf("    %s\n", dn::fitText(sf[0]).c_str());
    CHECK(sf[0].shape == dn::FitShape::Sphere);
    CHECK(near(sf[0].radius, 25, 0.02) && sf[0].origin.DistanceTo(ON_3dPoint(200, 40, 25)) < 0.02 * 25);
    // Asked for a sphere on the cylinder: it is not like one, and says so through the command.
    const dn::ShapeFit wrong = dn::fitMeshRegion(m, side, dn::FitShape::Sphere);
    CHECK(std::string(dn::fitQuality(wrong)) == "poor");
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = doc.add(m);
    run.start("MeshFit", "Id=" + std::to_string(id) + " Grow=60,40,70 Shape=Sphere");
    std::printf("    %s\n", run.lastEnded().message.c_str());
    CHECK(run.lastEnded().message.find("not like a sphere") != std::string::npos);
    CHECK(run.lastEnded().message.find("next best is cylinder") != std::string::npos);
    // Create=Yes makes the cylinder as a closed solid.
    const size_t before = doc.objects().size();
    run.start("MeshFit", "Id=" + std::to_string(id) + " Grow=60,40,70 Create=Yes");
    CHECK(doc.objects().size() == before + 1);
    if (doc.objects().size() == before + 1) {
        const ON_Brep* b = ON_Brep::Cast(doc.objects().back().geometry.get());
        CHECK(b && b->IsSolid());
        if (b) {
            const ON_BoundingBox bb = b->BoundingBox();
            CHECK(near(bb.m_max.x - bb.m_min.x, 40, 0.02) && near(bb.m_max.z - bb.m_min.z, 60, 0.02));
        }
    }
}

TEST(n39_fit_cone)
{
    // A cone frustum: radius 30 at z 0 to 10 at z 40 (apex at z 60), noise 0.2.
    Builder b;
    b.amp = 0.2;
    std::vector<int> id;
    const int around = 48, up = 16;
    const double tanA = 30.0 / 60.0, cosA = std::cos(std::atan(tanA)), sinA = std::sin(std::atan(tanA));
    for (int j = 0; j <= up; ++j)
        for (int i = 0; i < around; ++i) {
            const double z = 40.0 * j / up, r = 30 - z * tanA, t = 2 * ON_PI * i / around;
            id.push_back(b.vertex(ON_3dPoint(r * std::cos(t), r * std::sin(t), z), ON_3dVector(cosA * std::cos(t), cosA * std::sin(t), sinA)));
        }
    for (int j = 0; j < up; ++j)
        for (int i = 0; i < around; ++i)
            b.quad(id[size_t(j * around + i)], id[size_t(j * around + (i + 1) % around)], id[size_t((j + 1) * around + (i + 1) % around)], id[size_t((j + 1) * around + i)]);
    std::vector<int> all(size_t(b.m.FaceCount()));
    for (int i = 0; i < b.m.FaceCount(); ++i) all[size_t(i)] = i;
    const auto fits = dn::fitMeshRegionAll(b.m, all);
    std::printf("    %s\n", dn::fitText(fits[0]).c_str());
    CHECK(fits[0].shape == dn::FitShape::Cone);
    CHECK(near(fits[0].halfAngle, std::atan(tanA) * 180 / ON_PI, 0.02));
    CHECK(fits[0].origin.DistanceTo(ON_3dPoint(0, 0, 60)) < 0.02 * 60);
    CHECK(near(std::max(fits[0].radius, fits[0].radius2), 30, 0.02));
    CHECK(dn::brepOfFit(fits[0]) != nullptr);
}

TEST(n39_regions_list_the_three)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = doc.add(testMass());
    run.start("MeshRegions", "Id=" + std::to_string(id));
    const std::string t = run.lastEnded().message;
    std::printf("%s\n", t.c_str());
    // Area order: box bottom 9600 (the top is cut by nothing: 9600 too), the box's long sides 4800, cylinder side 7540, sphere 7854.
    const size_t sphere = t.find("sphere (good)"), cylinder = t.find("cylinder (good)"), plane = t.find("plane (good)");
    CHECK(sphere != std::string::npos && cylinder != std::string::npos && plane != std::string::npos);
    CHECK(plane < sphere && sphere < cylinder);  // 9600 > 7854 > 7540
    CHECK(t.find("1. plane") != std::string::npos);
    CHECK(t.find("free-form") == std::string::npos);
}

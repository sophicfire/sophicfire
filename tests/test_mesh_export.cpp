// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Mesh and Export (docs/commands/mesh_and_export.md, section 6).
#include <cmath>
#include <cstdio>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Export.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
};

double meshVolume(const ON_Mesh& m)
{
    double v = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        auto tri = [&](int a, int b, int c) {
            v += ON_DotProduct(ON_3dVector(m.Vertex(a)), ON_CrossProduct(ON_3dVector(m.Vertex(b)), ON_3dVector(m.Vertex(c)))) / 6;
        };
        tri(f.vi[0], f.vi[1], f.vi[2]);
        if (f.IsQuad()) tri(f.vi[0], f.vi[2], f.vi[3]);
    }
    return v;
}
}  // namespace

namespace {
const ON_Mesh* meshOf(const Session& s, dn::ObjectId id) { return ON_Mesh::Cast(s.doc.find(id)->geometry.get()); }

// Every edge of the mesh (positions welded) used by exactly two faces.
bool closed(const ON_Mesh& m) { return m.IsClosed() && m.IsManifold(); }

void defaults(Session& s)
{
    // Quality is kept from the last mesh made: make one at Medium.
    Session t;
    t.type({"Box", "0,0", "1,1", "1", "SelAll", "Mesh", "Medium", ""});
    (void)s;
}

dn::ObjectId meshIt(Session& s, dn::ObjectId id, const char* quality = "Medium")
{
    s.doc.setSelection({id});
    s.type({"Mesh", quality, ""});
    return s.doc.selected().empty() ? 0 : s.doc.selected()[0];
}

// Binary STL: the triangles' corners.
std::vector<std::array<ON_3dPoint, 3>> readStl(const std::string& path)
{
    std::vector<std::array<ON_3dPoint, 3>> out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    char header[80];
    uint32_t n = 0;
    if (std::fread(header, 1, 80, f) != 80 || std::fread(&n, 4, 1, f) != 1) {
        std::fclose(f);
        return out;
    }
    for (uint32_t i = 0; i < n; ++i) {
        float v[12];
        uint16_t attr;
        if (std::fread(v, 4, 12, f) != 12 || std::fread(&attr, 2, 1, f) != 1) break;
        out.push_back({ON_3dPoint(v[3], v[4], v[5]), ON_3dPoint(v[6], v[7], v[8]), ON_3dPoint(v[9], v[10], v[11])});
    }
    std::fclose(f);
    return out;
}
}  // namespace

TEST(meshexport_1_box)
{
    Session s;
    defaults(s);
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    const auto m = meshIt(s, box);
    CHECK(m && meshOf(s, m) && s.doc.objects().size() == 2 && s.doc.find(box));
    const ON_Mesh* mesh = meshOf(s, m);
    CHECK(mesh && closed(*mesh) && std::abs(meshVolume(*mesh) - 1000) < 1e-9 && mesh->FaceCount() == 12);
    CHECK(s.said.find("Made 1 mesh, 12 faces.") != std::string::npos);
    CHECK(s.doc.find(m)->layer == s.doc.find(box)->layer);
}

TEST(meshexport_2_cylinder_and_sphere_three_qualities)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto cyl = s.last();
    s.type({"Sphere", "30,0,0", "5"});
    const auto sph = s.last();
    const double cylV = 250 * ON_PI, sphV = 4.0 / 3 * ON_PI * 125;
    int lastFaces[2] = {0, 0};
    double lastErr[2] = {1e300, 1e300};
    const char* q[3] = {"Coarse", "Medium", "Fine"};
    for (int k = 0; k < 3; ++k) {
        for (int j = 0; j < 2; ++j) {
            const auto id = j == 0 ? cyl : sph;
            const auto m = meshIt(s, id, q[k]);
            const ON_Mesh* mesh = meshOf(s, m);
            CHECK(mesh && closed(*mesh));
            if (!mesh) continue;
            const double err = std::abs(meshVolume(*mesh) - (j == 0 ? cylV : sphV));
            CHECK(mesh->FaceCount() > lastFaces[j] && err < lastErr[j]);
            lastFaces[j] = mesh->FaceCount();
            lastErr[j] = err;
            // Within the allowed distance of the surface: corners on it, triangle middles no farther than twice it.
            const double allowed = dn::meshQuality(*s.brep(id), k).maxDeviation;
            double worst = 0;
            for (int f = 0; f < mesh->FaceCount(); ++f) {
                const ON_MeshFace& fc = mesh->m_F[f];
                const ON_3dPoint c = (ON_3dPoint(mesh->Vertex(fc.vi[0])) + mesh->Vertex(fc.vi[1]) + mesh->Vertex(fc.vi[2])) / 3;
                const double d = j == 0 ? std::abs(std::hypot(c.x, c.y) - 5) * (c.z > 1e-9 && c.z < 10 - 1e-9 ? 1 : 0)
                                        : std::abs(c.DistanceTo(P(30, 0)) - 5);
                worst = std::max(worst, d);
            }
            CHECK(worst <= 2 * allowed);
        }
    }
    defaults(s);
}

TEST(meshexport_3_filleted_and_boolean_solids_closed)
{
    Session s;
    defaults(s);
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    std::vector<int> all;
    for (int i = 0; i < s.brep(box)->m_E.Count(); ++i) all.push_back(i);
    s.type({"FilletEdge", "Radius", "1"});
    for (int e : all) s.run.input(dn::Input::pickedEdge(box, e, ON_3dPoint::UnsetPoint));
    s.type({""});  // previewed as the edges are picked (docs/commands/fillet_drag.md): one Enter makes it
    CHECK(s.brep(box)->m_F.Count() == 26);
    const ON_Mesh* rounded = meshOf(s, meshIt(s, box));
    CHECK(rounded && closed(*rounded) && std::abs(meshVolume(*rounded) - (1000 - 96 * (1 - ON_PI / 4) - 8 * (1 - ON_PI / 6))) < 0.5);
    s.type({"Box", "20,0", "30,10", "10"});
    const auto a = s.last();
    s.type({"Cylinder", "30,5,0", "3", "10"});
    const auto b = s.last();
    s.doc.setSelection({a, b});
    s.type({"BooleanUnion"});
    const auto u = s.doc.selected().empty() ? s.last() : s.doc.selected()[0];
    CHECK(s.brep(u) && s.brep(u)->IsSolid());
    const ON_Mesh* joined = meshOf(s, meshIt(s, u));
    CHECK(joined && closed(*joined));
}

TEST(meshexport_4_open_surface)
{
    Session s;
    defaults(s);
    s.type({"SrfPt", "0,0", "10,0", "10,10,3", "0,10"});
    const auto srf = s.last();
    const ON_Mesh* m = meshOf(s, meshIt(s, srf));
    CHECK(m && !m->IsClosed() && m->FaceCount() > 0);
    // Its open edge runs along the surface's edges: every boundary vertex is on one of them.
    const ON_Brep* b = s.brep(srf);
    const ON_MeshTopology& top = m->Topology();
    double worst = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        if (top.m_tope[e].m_topf_count != 1) continue;
        const ON_3dPoint p = m->Vertex(top.m_topv[top.m_tope[e].m_topvi[0]].m_vi[0]);
        double best = 1e300;
        for (int i = 0; i < b->m_E.Count(); ++i) {
            // The straight edges of this surface: distance to the segment.
            const ON_3dPoint a = b->m_E[i].PointAtStart(), c = b->m_E[i].PointAtEnd();
            ON_Line ln(a, c);
            double t;
            ln.ClosestPointTo(p, &t);
            best = std::min(best, ln.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(p));
        }
        worst = std::max(worst, best);
    }
    CHECK(worst < 1e-9);
}

TEST(meshexport_5_6_skips_undo_quality_kept)
{
    Session s;
    defaults(s);
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    const auto line = s.doc.add(ON_LineCurve(P(0, 20), P(5, 20)));
    s.doc.setSelection({box, line});
    s.type({"Mesh", ""});
    CHECK(s.doc.objects().size() == 3 && s.said.find("1 not a surface or polysurface, skipped") != std::string::npos);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2);
    s.doc.setSelection({box});
    s.type({"Mesh", "Fine", ""});
    s.type({"Mesh"});
    CHECK(s.run.prompt().options[0].value == "Fine");
    s.run.input(dn::Input::escape());
    defaults(s);
}

TEST(meshexport_7_8_9_export_stl_obj)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    s.type({"Sphere", "30,0,0", "5"});
    const auto sph = s.last();
    const auto line = s.doc.add(ON_LineCurve(P(0, 20), P(5, 20)));
    const std::string stl = (std::filesystem::temp_directory_path() / "dnurbs_test_export.stl").string();
    const std::string obj = (std::filesystem::temp_directory_path() / "dnurbs_test_export.obj").string();
    s.doc.setSelection({box, sph, line});
    s.type({"-Export", stl.c_str()});
    CHECK(s.said.find("Exported 2 objects") != std::string::npos && s.said.find("1 object is not a surface or mesh") != std::string::npos);
    const ON_Mesh mb = dn::exportMesh(*s.doc.find(box)->geometry, 1), ms = dn::exportMesh(*s.doc.find(sph)->geometry, 1);
    const auto tris = readStl(stl);
    CHECK(int(tris.size()) == mb.TriangleCount() + 2 * mb.QuadCount() + ms.TriangleCount() + 2 * ms.QuadCount());
    double worst = 0;
    for (const auto& t : tris)
        for (const auto& p : t) {
            const bool onBox = p.x < 15;
            const double d = onBox ? std::min({std::abs(p.x), std::abs(p.x - 10), std::abs(p.y), std::abs(p.y - 10), std::abs(p.z), std::abs(p.z - 10)})
                                   : std::abs(p.DistanceTo(P(30, 0)) - 5);
            worst = std::max(worst, d);
        }
    CHECK(worst < 1e-5);  // floats
    s.doc.setSelection({box, sph});
    s.type({"-Export", obj.c_str()});
    std::ifstream in(obj);
    int g = 0, v = 0, vn = 0, f = 0;
    for (std::string l; std::getline(in, l);) {
        g += l.rfind("g ", 0) == 0;
        v += l.rfind("v ", 0) == 0;
        vn += l.rfind("vn ", 0) == 0;
        f += l.rfind("f ", 0) == 0;
    }
    CHECK(g == 2 && v == mb.VertexCount() + ms.VertexCount() && vn == v && f == int(tris.size()));
    in.close();  // (Windows removes no file that is open)
    std::filesystem::remove(stl);
    std::filesystem::remove(obj);
    // A name with another ending is refused, and the endings there are said (card 77N: glTF and USD too).
    s.type({"-Export", "/tmp/whatever.txt"});
    CHECK(s.said.find("Export writes .step / .stp and .igs / .iges (exact surfaces), .ifc (a building's elements), .stl, .obj, .skp") != std::string::npos);  // cards STEP-IGES, IFC
}


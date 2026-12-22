// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Export.h"

#include "core/IfcExport.h"
#include "core/SceneExport.h"
#include "core/Skp.h"
#include "core/SubD.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "core/Meshing.h"

namespace dn {

namespace {

bool endsWith(std::string s, const char* tail)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    const size_t n = std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

const char* unitName(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    default: return "model units";
    }
}

// The triangles of a mesh (a quad as two).
template <class F> void triangles(const ON_Mesh& m, F f)
{
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& q = m.m_F[i];
        f(q.vi[0], q.vi[1], q.vi[2]);
        if (q.IsQuad()) f(q.vi[0], q.vi[2], q.vi[3]);
    }
}

}  // namespace

ON_Mesh exportMesh(const ON_Geometry& g, int quality)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        ON_Mesh out(*m);
        if (!out.HasVertexNormals()) out.ComputeVertexNormals();
        return out;
    }
    if (const auto* b = ON_Brep::Cast(&g)) return closedMesh(*b, meshQuality(*b, quality));
    if (const auto* s = ON_SubD::Cast(&g)) return subdSurfaceMesh(*s);  // its smooth surface (docs/commands/subd_basics.md)
    return {};
}

bool exportFile(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality, std::string& report)
{
    const bool stl = endsWith(path, ".stl"), obj = endsWith(path, ".obj");
    // Card 77N: the endings the window's file box offers, typed as a path (Export /x.glb, ExportAll /x.usda).
    for (const char* ext : {".glb", ".gltf", ".usda", ".usdz"})
        if (endsWith(path, ext)) {
            const SceneExportResult r = exportScene(doc, ids, path);
            report = r.report;
            return r.ok;
        }
    if (endsWith(path, ".ifc")) return exportIfc(doc, ids, path, quality, report);
    if (endsWith(path, ".skp")) return saveSkp(doc, ids, path, quality, report);  // docs/commands/skp.md
    if (!stl && !obj) {
        report = "Export writes .stl, .obj, .skp, .ifc, .glb, .gltf, .usda and .usdz files; give the file one of those endings (a .3dm: SaveACopy "
                 "for the whole model, ExportWithOrigin for the selected objects).";
        return false;
    }
    std::vector<std::pair<const Object*, ON_Mesh>> meshes;
    int skipped = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        ON_Mesh m = exportMesh(*o->geometry, quality);
        if (m.FaceCount() == 0) {
            ++skipped;
            continue;
        }
        meshes.push_back({o, std::move(m)});
    }
    if (meshes.empty()) {
        report = "Nothing to export: pick surfaces, polysurfaces or meshes.";
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        report = "The file could not be written: " + path;
        return false;
    }
    long tris = 0;
    for (const auto& [o, m] : meshes) triangles(m, [&](int, int, int) { ++tris; });
    if (stl) {
        // Binary STL: an 80-byte header, the triangle count, then per triangle its normal, three
        // corners (little-endian floats) and two unused bytes.
        char header[80] = {};
        std::snprintf(header, sizeof header, "Sophicfire binary STL, %s", unitName(doc.units()));
        out.write(header, 80);
        const uint32_t n = uint32_t(tris);
        out.write(reinterpret_cast<const char*>(&n), 4);
        for (const auto& [o, m] : meshes)
            triangles(m, [&, &m = m](int a, int b, int c) {
                const ON_3dPoint A = m.Vertex(a), B = m.Vertex(b), C = m.Vertex(c);
                ON_3dVector nrm = ON_CrossProduct(B - A, C - A);
                nrm.Unitize();
                const float f[12] = {float(nrm.x), float(nrm.y), float(nrm.z), float(A.x), float(A.y), float(A.z),
                                     float(B.x),   float(B.y),   float(B.z),   float(C.x), float(C.y), float(C.z)};
                out.write(reinterpret_cast<const char*>(f), sizeof f);
                const uint16_t attr = 0;
                out.write(reinterpret_cast<const char*>(&attr), 2);
            });
    } else {
        // OBJ: one group per object (its layer's name and a number), positions, normals, faces.
        out << "# Sophicfire OBJ, " << unitName(doc.units()) << "\n";
        long base = 0;
        int k = 0;
        for (const auto& [o, m] : meshes) {
            ++k;
            std::string name = o->layer >= 0 && o->layer < int(doc.layers().size()) ? doc.layers()[size_t(o->layer)].name : "object";
            for (char& c : name)
                if (c == ' ') c = '_';
            out << "g " << name << "_" << k << "\n";
            char buf[160];
            for (int i = 0; i < m.VertexCount(); ++i) {
                const ON_3dPoint p = m.Vertex(i);
                std::snprintf(buf, sizeof buf, "v %.9g %.9g %.9g\n", p.x, p.y, p.z);
                out << buf;
            }
            const bool normals = m.HasVertexNormals();
            for (int i = 0; normals && i < m.VertexCount(); ++i) {
                const ON_3fVector& nv = m.m_N[i];
                std::snprintf(buf, sizeof buf, "vn %.6g %.6g %.6g\n", nv.x, nv.y, nv.z);
                out << buf;
            }
            triangles(m, [&](int a, int b, int c) {
                if (normals)
                    std::snprintf(buf, sizeof buf, "f %ld//%ld %ld//%ld %ld//%ld\n", base + a + 1, base + a + 1, base + b + 1,
                                  base + b + 1, base + c + 1, base + c + 1);
                else std::snprintf(buf, sizeof buf, "f %ld %ld %ld\n", base + a + 1, base + b + 1, base + c + 1);
                out << buf;
            });
            base += m.VertexCount();
        }
    }
    out.close();
    if (!out) {
        report = "The file could not be written: " + path;
        return false;
    }
    report = "Exported " + std::to_string(meshes.size()) + (meshes.size() == 1 ? " object" : " objects") + ", " +
             std::to_string(tris) + " triangles";
    if (stl) report += std::string(" (STL keeps no units: these are ") + unitName(doc.units()) + ")";
    report += ".";
    if (skipped)
        report += " " + std::to_string(skipped) + (skipped == 1 ? " object is" : " objects are") +
                  " not a surface or mesh and was not exported.";
    return true;
}

}  // namespace dn

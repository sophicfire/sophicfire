// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Export.h"

#include "core/CadExchange.h"
#include "core/IfcExchange.h"
#include "core/SceneExport.h"
#include "core/Skp.h"
#include "core/SubD.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iterator>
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
    if (endsWith(path, ".skp")) return saveSkp(doc, ids, path, quality, report);  // docs/commands/skp.md
    if (isCadFile(path)) {  // card STEP-IGES (docs/commands/step_iges.md): exact surfaces, read back and compared
        const CadExportResult r = exportCad(doc, ids, path);
        report = r.report;
        return r.ok;
    }
    if (isIfcFile(path)) {  // card IFC (docs/commands/ifc.md): a building's elements, read back and compared
        IfcWriteOptions o;
        o.quality = quality;
        const IfcExportResult r = exportIfc(doc, ids, path, o);
        report = r.report;
        return r.ok;
    }
    if (!stl && !obj) {
        report = "Export writes .step / .stp and .igs / .iges (exact surfaces), .ifc (a building's elements), .stl, .obj, .skp, .glb, .gltf, .usda and .usdz files; give the file one of "
                 "those endings (a .3dm: SaveACopy for the whole model, ExportWithOrigin for the selected objects).";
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
    std::vector<std::string> notes;  // card UVMAT: images left out and why
    int images = 0, uvMeshes = 0;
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
        // Card UVMAT (docs/commands/uv_materials_export.md): texture coordinates (vt; a mesh's own, else made in metres by
        // the render window's rule and placed by the material's tile), and a .mtl beside the file with each object's
        // colour, values and images, the images copied into a folder beside it.
        const auto objPath = std::filesystem::u8path(path);
        const std::string stem = objPath.stem().string();
        const double metres = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
        // `uvs`: each mesh with coordinates; `sources`: its vertices as the mesh's own (the points stay welded: v and vn
        // are the mesh's, vt is numbered apart from them).
        std::vector<ON_Mesh> uvs;
        std::vector<std::vector<int>> sources;
        for (const auto& [o, m] : meshes) {
            sources.emplace_back();
            uvs.push_back(meshWithUv(m, metres > 0 ? metres : 1, &sources.back()));
        }
        struct Mtl {
            ExportMaterial m;
            std::string name;
        };
        std::vector<Mtl> mtls;
        std::vector<int> mtlOf;
        for (const auto& [o, m] : meshes) {
            ExportMaterial e = exportMaterialOf(doc, *o, std::string());
            for (const std::string& n : e.notes)
                if (std::find(notes.begin(), notes.end(), n) == notes.end()) notes.push_back(n);
            auto same = [&](const Mtl& x) {
                return x.m.r == e.r && x.m.g == e.g && x.m.b == e.b && x.m.opacity == e.opacity && x.m.metallic == e.metallic && x.m.roughness == e.roughness &&
                       x.m.map == e.map && x.m.normalMap == e.normalMap && x.m.roughnessMap == e.roughnessMap;
            };
            auto it = std::find_if(mtls.begin(), mtls.end(), same);
            if (it == mtls.end()) {
                char nm[48];
                std::snprintf(nm, sizeof nm, "Colour_%02X%02X%02X_%d", int(std::lround(e.r * 255)), int(std::lround(e.g * 255)), int(std::lround(e.b * 255)), int(mtls.size()) + 1);
                mtls.push_back({e, nm});
                it = std::prev(mtls.end());
            }
            mtlOf.push_back(int(it - mtls.begin()));
        }
        // The .mtl and the images beside it.
        {
            std::vector<std::pair<std::string, std::string>> copied;  // name in the folder, the file
            const std::string folder = stem + "_textures";
            auto image = [&](const std::string& file) -> std::string {
                if (file.empty()) return {};
                for (const auto& [name, from] : copied)
                    if (from == file) return folder + "/" + name;
                const auto fp = std::filesystem::u8path(file);
                std::string base = fp.stem().string(), ext = fp.extension().string(), name = base + ext;
                for (char& c : base)
                    if (c == ' ') c = '_';
                name = base + ext;
                for (int n = 2; std::any_of(copied.begin(), copied.end(), [&](const auto& e) { return e.first == name; }); ++n) name = base + "_" + std::to_string(n) + ext;
                std::error_code ec;
                std::filesystem::create_directories(objPath.parent_path() / std::filesystem::u8path(folder), ec);
                std::filesystem::copy_file(fp, objPath.parent_path() / std::filesystem::u8path(folder) / std::filesystem::u8path(name),
                                           std::filesystem::copy_options::overwrite_existing, ec);
                if (ec) {
                    notes.push_back("image " + fp.filename().string() + ": could not be copied beside the file");
                    return {};
                }
                copied.push_back({name, file});
                return folder + "/" + name;
            };
            std::ofstream mtl(objPath.parent_path() / std::filesystem::u8path(stem + ".mtl"), std::ios::binary | std::ios::trunc);
            mtl << "# Sophicfire materials for " << stem << ".obj\n";
            char buf[200];
            for (const Mtl& x : mtls) {
                mtl << "newmtl " << x.name << "\n";
                std::snprintf(buf, sizeof buf, "Kd %.4f %.4f %.4f\nd %.4f\nPr %.4f\nPm %.4f\n", x.m.r, x.m.g, x.m.b, x.m.opacity, x.m.roughness, x.m.metallic);
                mtl << buf;
                if (const std::string f = image(x.m.map); !f.empty()) {
                    mtl << "map_Kd " << f << "\n";
                    if (x.m.cutout) mtl << "map_d " << f << "\n";  // holes: the image's alpha
                }
                if (const std::string f = image(x.m.normalMap); !f.empty()) mtl << "norm " << f << "\n";
                if (const std::string f = image(x.m.roughnessMap); !f.empty()) mtl << "map_Pr " << f << "\n";
                if (!x.m.aoMap.empty()) notes.push_back("occlusion image " + std::filesystem::u8path(x.m.aoMap).filename().string() + ": a .mtl has no place for it");
                mtl << "\n";
            }
            images = int(copied.size());
            if (!mtl) {
                report = "The .mtl beside the file could not be written.";
                return false;
            }
        }
        out << "# Sophicfire OBJ, " << unitName(doc.units()) << "\n";
        out << "mtllib " << stem << ".mtl\n";
        long base = 0, uvBase = 0;
        int k = 0;
        for (const auto& [o, m] : meshes) {
            ++k;
            std::string name = o->layer >= 0 && o->layer < int(doc.layers().size()) ? doc.layers()[size_t(o->layer)].name : "object";
            for (char& c : name)
                if (c == ' ') c = '_';
            out << "g " << name << "_" << k << "\n";
            out << "usemtl " << mtls[size_t(mtlOf[size_t(k - 1)])].name << "\n";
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
            const ON_Mesh& um = uvs[size_t(k - 1)];
            const std::vector<int>& src = sources[size_t(k - 1)];
            const bool coords = um.HasTextureCoordinates();
            if (coords) {
                const ExportMaterial& em = mtls[size_t(mtlOf[size_t(k - 1)])].m;
                const bool placed = uvGenerated(um);
                const bool textured = !em.map.empty() || !em.normalMap.empty() || !em.roughnessMap.empty();
                for (int i = 0; i < um.VertexCount(); ++i) {
                    ON_2dPoint c(um.m_T[i].x, um.m_T[i].y);
                    if (placed && textured) c = placeUv(c, em.place);
                    std::snprintf(buf, sizeof buf, "vt %.6g %.6g\n", c.x, c.y);
                    out << buf;
                }
                ++uvMeshes;
            }
            // Faces from the mesh with coordinates (a quad the seam runs through is two triangles there); a corner names
            // the mesh's own point and normal and its coordinate.
            triangles(um, [&](int a, int b, int c) {
                const long ta = uvBase + a + 1, tb = uvBase + b + 1, tc = uvBase + c + 1;
                const long A = base + (src.empty() ? a : src[size_t(a)]) + 1, B = base + (src.empty() ? b : src[size_t(b)]) + 1, C = base + (src.empty() ? c : src[size_t(c)]) + 1;
                if (normals && coords) std::snprintf(buf, sizeof buf, "f %ld/%ld/%ld %ld/%ld/%ld %ld/%ld/%ld\n", A, ta, A, B, tb, B, C, tc, C);
                else if (normals) std::snprintf(buf, sizeof buf, "f %ld//%ld %ld//%ld %ld//%ld\n", A, A, B, B, C, C);
                else if (coords) std::snprintf(buf, sizeof buf, "f %ld/%ld %ld/%ld %ld/%ld\n", A, ta, B, tb, C, tc);
                else std::snprintf(buf, sizeof buf, "f %ld %ld %ld\n", A, B, C);
                out << buf;
            });
            base += m.VertexCount();
            if (coords) uvBase += um.VertexCount();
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
    if (obj) {  // card UVMAT
        report += " Texture coordinates on " + std::to_string(uvMeshes) + (uvMeshes == 1 ? " mesh" : " meshes") + ", materials in the .mtl beside it";
        if (images) report += ", " + std::to_string(images) + (images == 1 ? " image" : " images") + " copied beside it";
        report += ".";
        if (!notes.empty()) {
            report += " Left out: ";
            for (size_t k = 0; k < notes.size() && k < 6; ++k) report += (k ? "; " : "") + notes[k];
            report += ".";
        }
    }
    if (skipped)
        report += " " + std::to_string(skipped) + (skipped == 1 ? " object is" : " objects are") +
                  " not a surface or mesh and was not exported.";
    return true;
}

}  // namespace dn

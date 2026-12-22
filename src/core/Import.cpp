// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Import.h"
#include "core/Pattern.h"  // card 63A: DONG WEINKLE projects

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/Balloon.h"
#include "core/DwgConvert.h"  // card DWG-A
#include "core/File3dm.h"
#include "core/Blocks.h"
#include "core/Skp.h"
#include "core/NamedViews.h"
#include "core/Gltf.h"  // card 39N
#include "core/IfcImport.h"
#include "core/Voxel.h"  // batch 18, voxel card: DONG VOXEL projects

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool endsWith(const std::string& s, const char* tail)
{
    const std::string l = lower(s);
    const size_t n = std::strlen(tail);
    return l.size() >= n && l.compare(l.size() - n, n, tail) == 0;
}

// The unit our own writers name in a header line ("DNURBS binary STL, inches"); None when it is not ours.
ON::LengthUnitSystem unitsInHeader(const std::string& line)
{
    const std::string l = lower(line);
    if (l.find("dnurbs") == std::string::npos && l.find("sophicfire") == std::string::npos) return ON::LengthUnitSystem::None;
    if (l.find("millimeters") != std::string::npos) return ON::LengthUnitSystem::Millimeters;
    if (l.find("centimeters") != std::string::npos) return ON::LengthUnitSystem::Centimeters;
    if (l.find("meters") != std::string::npos) return ON::LengthUnitSystem::Meters;
    if (l.find("inches") != std::string::npos) return ON::LengthUnitSystem::Inches;
    if (l.find("feet") != std::string::npos) return ON::LengthUnitSystem::Feet;
    return ON::LengthUnitSystem::None;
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

// Builds a mesh from triangles given as corner positions, joining corners at exactly the same place.
class Welder {
public:
    void triangle(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
    {
        const int i = index(a), j = index(b), k = index(c);
        if (i == j || j == k || i == k) return;  // a degenerate triangle
        m_faces.push_back({i, j, k});
    }
    ON_Mesh mesh() const
    {
        ON_Mesh m(int(m_faces.size()), int(m_points.size()), false, false);
        for (const auto& p : m_points) m.m_V.Append(ON_3fPoint(p));
        for (const auto& f : m_faces) {
            ON_MeshFace& mf = m.m_F.AppendNew();
            mf.vi[0] = f[0], mf.vi[1] = f[1], mf.vi[2] = f[2], mf.vi[3] = f[2];
        }
        m.ComputeVertexNormals();
        return m;
    }
    bool empty() const { return m_faces.empty(); }

private:
    std::map<std::array<float, 3>, int> m_index;
    std::vector<ON_3dPoint> m_points;
    std::vector<std::array<int, 3>> m_faces;
    int index(const ON_3dPoint& p)
    {
        const std::array<float, 3> key{float(p.x), float(p.y), float(p.z)};
        auto [it, fresh] = m_index.emplace(key, int(m_points.size()));
        if (fresh) m_points.push_back(ON_3dPoint(key[0], key[1], key[2]));
        return it->second;
    }
};

// A layer of `src` in `doc`: the one of the same name, or a copy made (its parent found the same way).
int mergedLayer(Document& doc, const Document& src, int i, std::map<int, int>& done)
{
    if (auto it = done.find(i); it != done.end()) return it->second;
    if (i < 0 || i >= int(src.layers().size())) return doc.currentLayer();
    const Layer& want = src.layers()[size_t(i)];
    for (size_t k = 0; k < doc.layers().size(); ++k)
        if (doc.layers()[k].name == want.name) return done[i] = int(k);
    Layer copy = want;
    copy.parent = want.parent >= 0 && want.parent != i ? mergedLayer(doc, src, want.parent, done) : -1;
    copy.linetype = -1;
    return done[i] = doc.addLayer(copy);
}

std::unique_ptr<ON_Geometry> placed(const ON_Geometry& g, const ON_Xform& xf)
{
    std::unique_ptr<ON_Geometry> out(ON_Geometry::Cast(g.Duplicate()));
    if (out && !xf.IsIdentity()) out->Transform(xf);
    return out;
}

}  // namespace

bool readStl(const std::string& path, ON_Mesh& mesh, ON::LengthUnitSystem* units, std::string* error)
{
    if (units) *units = ON::LengthUnitSystem::None;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "the file could not be opened";
        return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Welder w;
    bool binary = false;
    if (bytes.size() >= 84) {
        uint32_t n = 0;
        std::memcpy(&n, bytes.data() + 80, 4);
        binary = bytes.size() == 84 + size_t(n) * 50;
        if (binary) {
            if (units) *units = unitsInHeader(std::string(bytes.data(), strnlen(bytes.data(), 80)));
            for (uint32_t t = 0; t < n; ++t) {
                float f[12];
                std::memcpy(f, bytes.data() + 84 + size_t(t) * 50, sizeof f);
                w.triangle(ON_3dPoint(f[3], f[4], f[5]), ON_3dPoint(f[6], f[7], f[8]), ON_3dPoint(f[9], f[10], f[11]));
            }
        }
    }
    if (!binary) {
        // Text STL: "solid name", then "vertex x y z" lines three to a facet.
        std::istringstream ss(bytes);
        std::string line;
        std::vector<ON_3dPoint> corners;
        bool first = true;
        while (std::getline(ss, line)) {
            if (first && units) *units = unitsInHeader(line);
            first = false;
            std::istringstream ls(line);
            std::string word;
            ls >> word;
            if (lower(word) != "vertex") continue;
            double x = 0, y = 0, z = 0;
            if (!(ls >> x >> y >> z)) continue;
            corners.emplace_back(x, y, z);
            if (corners.size() == 3) {
                w.triangle(corners[0], corners[1], corners[2]);
                corners.clear();
            }
        }
    }
    if (w.empty()) {
        if (error) *error = "no triangles were found in it";
        return false;
    }
    mesh = w.mesh();
    return true;
}

bool readObj(const std::string& path, std::vector<std::pair<std::string, ON_Mesh>>& meshes, ON::LengthUnitSystem* units,
             std::string* error)
{
    std::vector<ObjPart> parts;
    if (!readObjParts(path, parts, units, error)) return false;
    for (ObjPart& p : parts) meshes.emplace_back(p.name, std::move(p.mesh));
    return true;
}

bool readObjParts(const std::string& path, std::vector<ObjPart>& out, ON::LengthUnitSystem* units, std::string* error)
{
    if (units) *units = ON::LengthUnitSystem::None;
    std::ifstream in(path);
    if (!in) {
        if (error) *error = "the file could not be opened";
        return false;
    }
    std::vector<ON_3dPoint> v;  // every vertex of the file, in order (faces count from 1, or back from -1)
    std::vector<ON_2dPoint> vt;  // card 54C: texture coordinates
    struct Part {
        std::string name, material;
        std::vector<std::vector<int>> faces;   // indices into v
        std::vector<std::vector<int>> tfaces;  // indices into vt (-1: none), corner by corner
    };
    std::vector<Part> parts(1);
    std::map<std::string, ON_Color> kd;  // card 54C: materials' diffuse colours (from the mtllib files)
    auto readMtl = [&](const std::string& name) {
        const std::string dir = path.find_last_of("/\\") == std::string::npos ? std::string() : path.substr(0, path.find_last_of("/\\") + 1);
        std::ifstream mf(dir + name);
        std::string ml, current;
        while (std::getline(mf, ml)) {
            if (!ml.empty() && ml.back() == '\r') ml.pop_back();
            std::istringstream ms(ml);
            std::string w;
            ms >> w;
            if (w == "newmtl") std::getline(ms >> std::ws, current);
            else if (w == "Kd" && !current.empty()) {
                double r = 0, g = 0, b = 0;
                ms >> r >> g >> b;
                auto c = [](double x) { return int(std::lround(std::clamp(x, 0.0, 1.0) * 255)); };
                kd[current] = ON_Color(c(r), c(g), c(b));
            }
        }
    };
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first && units && !line.empty() && line[0] == '#') *units = unitsInHeader(line);
        first = false;
        std::istringstream ls(line);
        std::string word;
        ls >> word;
        if (word == "v") {
            double x = 0, y = 0, z = 0;
            ls >> x >> y >> z;
            v.emplace_back(x, y, z);
        } else if (word == "vt") {
            double s = 0, t = 0;
            ls >> s >> t;
            vt.emplace_back(s, t);
        } else if (word == "mtllib") {
            std::string name;
            std::getline(ls >> std::ws, name);
            readMtl(name);
        } else if (word == "usemtl") {
            std::string name;
            std::getline(ls >> std::ws, name);
            if (!parts.back().faces.empty()) {
                const std::string keep = parts.back().name;
                parts.emplace_back();
                parts.back().name = keep;
            }
            parts.back().material = name;
        } else if (word == "o" || word == "g") {
            std::string name;
            std::getline(ls >> std::ws, name);
            const std::string material = parts.back().material;
            if (!parts.back().faces.empty()) parts.emplace_back();
            parts.back().name = name;
            parts.back().material = material;
        } else if (word == "f") {
            std::vector<int> face, tface;
            std::string corner;
            while (ls >> corner) {
                const int k = std::atoi(corner.c_str());  // "7", "7/2", "7//3", "7/2/3": the vertex is first
                const int i = k > 0 ? k - 1 : k < 0 ? int(v.size()) + k : -1;
                if (i < 0 || i >= int(v.size())) {
                    face.clear();
                    break;
                }
                face.push_back(i);
                int ti = -1;  // card 54C: the texture coordinate after the first '/'
                const auto slash = corner.find('/');
                if (slash != std::string::npos && slash + 1 < corner.size() && corner[slash + 1] != '/') {
                    const int kt = std::atoi(corner.c_str() + slash + 1);
                    ti = kt > 0 ? kt - 1 : kt < 0 ? int(vt.size()) + kt : -1;
                    if (ti >= int(vt.size())) ti = -1;
                }
                tface.push_back(ti);
            }
            if (face.size() >= 3) {
                parts.back().faces.push_back(std::move(face));
                parts.back().tfaces.push_back(std::move(tface));
            }
        }
    }
    for (const Part& p : parts) {
        if (p.faces.empty()) continue;
        bool textured = false;
        for (const auto& tf : p.tfaces)
            for (int t : tf) textured = textured || t >= 0;
        std::map<std::pair<int, int>, int> local;  // (point, texture coordinate) -> vertex
        ON_Mesh m;
        std::vector<ON_2fPoint> T;
        auto at = [&](const std::vector<int>& f, const std::vector<int>& tf, size_t c) {
            const int i = f[c], t = textured ? tf[c] : -1;
            auto [it, fresh] = local.emplace(std::make_pair(i, t), m.m_V.Count());
            if (fresh) {
                m.m_V.Append(ON_3fPoint(v[size_t(i)]));
                T.push_back(t >= 0 ? ON_2fPoint(vt[size_t(t)]) : ON_2fPoint(0, 0));
            }
            return it->second;
        };
        for (size_t fi = 0; fi < p.faces.size(); ++fi) {
            const auto& f = p.faces[fi];
            const auto& tf = p.tfaces[fi];
            if (f.size() == 3 || f.size() == 4) {
                ON_MeshFace& mf = m.m_F.AppendNew();
                mf.vi[0] = at(f, tf, 0), mf.vi[1] = at(f, tf, 1), mf.vi[2] = at(f, tf, 2), mf.vi[3] = f.size() == 4 ? at(f, tf, 3) : mf.vi[2];
            } else {  // more corners: a fan of triangles
                for (size_t k = 1; k + 1 < f.size(); ++k) {
                    ON_MeshFace& mf = m.m_F.AppendNew();
                    mf.vi[0] = at(f, tf, 0), mf.vi[1] = at(f, tf, k), mf.vi[2] = at(f, tf, k + 1), mf.vi[3] = mf.vi[2];
                }
            }
        }
        if (textured) {
            m.m_T.SetCount(0);
            for (const ON_2fPoint& t : T) m.m_T.Append(t);
        }
        m.ComputeVertexNormals();
        ObjPart part;
        part.name = p.name;
        part.material = p.material;
        if (auto it = kd.find(p.material); it != kd.end()) part.colour = it->second;
        part.mesh = std::move(m);
        out.push_back(std::move(part));
    }
    if (out.empty()) {
        if (error) *error = "no faces were found in it";
        return false;
    }
    return true;
}

int mendMeshFaces(ON_Mesh& m, int* mended)
{
    if (mended) *mended = 0;
    const int nv = m.m_V.Count();
    // The corners as the mesh stores them (single precision unless it keeps double points too).
    auto at = [&](int i) { return m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]); };
    auto valid = [&](const ON_MeshFace& f) {
        return m.HasDoublePrecisionVertices() ? f.IsValid(nv, m.m_dV.Array()) : f.IsValid(nv, m.m_V.Array());
    };
    bool any = false;
    for (int f = 0; f < m.m_F.Count() && !any; ++f) any = !valid(m.m_F[f]);
    if (!any) return 0;
    ON_SimpleArray<ON_MeshFace> kept(m.m_F.Count());
    int dropped = 0, made = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        if (valid(F)) {
            kept.Append(F);
            continue;
        }
        bool inRange = true;
        for (int k = 0; k < 4; ++k) inRange = inRange && F.vi[k] >= 0 && F.vi[k] < nv;
        if (inRange && F.vi[2] != F.vi[3]) {
            // A quad: the corners left when one of two at one place goes; a triangle of them if it is a sound one.
            for (int drop = 0; drop < 4; ++drop) {
                const int nx = F.vi[(drop + 1) % 4];
                if (!(at(F.vi[drop]) == at(nx))) continue;
                ON_MeshFace t;
                int k = 0;
                for (int c = 0; c < 4; ++c)
                    if (c != drop) t.vi[k++] = F.vi[c];
                t.vi[3] = t.vi[2];
                if (valid(t)) {
                    kept.Append(t);
                    ++made;
                    inRange = false;  // taken care of
                }
                break;
            }
            if (!inRange) continue;
        }
        ++dropped;
    }
    const bool normals = m.HasFaceNormals();
    m.m_F = kept;
    m.m_FN.SetCount(0);
    m.DestroyTopology();
    m.CullUnusedVertices();
    if (normals) m.ComputeFaceNormals();
    if (m.HasVertexNormals() || normals) m.ComputeVertexNormals();
    if (mended) *mended = made;
    return dropped;
}

double unitScale(ON::LengthUnitSystem from, ON::LengthUnitSystem to)
{
    if (from == ON::LengthUnitSystem::None || to == ON::LengthUnitSystem::None || from == ON::LengthUnitSystem::Unset ||
        to == ON::LengthUnitSystem::Unset || from == to)
        return 1;
    const double s = ON::UnitScale(from, to);
    return std::isfinite(s) && s > 0 ? s : 1;
}

void addDocumentObjects(Document& doc, const Document& src, const ON_Xform& xf, std::vector<ObjectId>& ids)
{
    std::map<int, int> layers;
    // The blocks its instances show come along under their ids (one already here is used as it is), renamed when a name is
    // taken; the table is set once (修正 2026-12-21: they were left behind, so imported instances showed nothing).
    if (!src.blocks().empty()) {
        std::set<std::string> names;
        auto same = [](std::string s) {
            for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
            return s;
        };
        for (const BlockDefinition& b : doc.blocks()) names.insert(same(b.name));
        std::vector<BlockDefinition> table = doc.blocks();
        const size_t before = table.size();
        for (const BlockDefinition& b : src.blocks()) {
            if (doc.block(b.id)) continue;
            BlockDefinition copy = b;
            for (int k = 2; !names.insert(same(copy.name)).second; ++k) copy.name = b.name + (k < 10 ? " 0" : " ") + std::to_string(k);
            for (BlockMember& m : copy.members) {
                m.object.layer = mergedLayer(doc, src, m.object.layer, layers);
                m.object.linetype = -1;  // the file's linetype table is not brought along
            }
            table.push_back(std::move(copy));
        }
        if (table.size() > before) doc.setBlocks(std::move(table));
    }
    // Groups read together become new groups of this model.
    std::map<int, GroupRef> groups;
    for (const Object& o : src.objects()) {
        auto g = placed(*o.geometry, xf);
        if (!g) continue;
        const ON_Plane frame = transformedFrame(o.frame, xf);
        const ObjectId id = doc.add(*g, mergedLayer(doc, src, o.layer, layers), &frame, o.broken);
        if (!id) continue;
        if (!o.name.empty()) doc.setObjectName(id, o.name);
        if (o.color != ON_Color::UnsetColor) doc.setObjectColor(id, o.color);
        if (o.printWidth != 0) doc.setObjectPrintWidth(id, o.printWidth);  // docs/commands/files_print.md
        if (o.printColor != ON_Color::UnsetColor) doc.setObjectPrintColor(id, o.printColor);
        if (o.meshPrecision) doc.setObjectMeshPrecision(id, o.meshPrecision);  // docs/commands/render_leftovers.md
        if (!o.groups.empty()) {
            std::vector<GroupRef> gs;
            for (const GroupRef& gr : o.groups) {
                auto it = groups.find(gr.id);
                if (it == groups.end()) it = groups.emplace(gr.id, GroupRef{doc.newGroupId(), gr.name}).first;
                gs.push_back(it->second);
            }
            doc.setGroups(id, gs);
        }
        if (o.hidden || o.locked) doc.setState(id, o.hidden, o.locked);
        if (o.reference) doc.setReference(id, true);  // card 39N
        ids.push_back(id);
    }
}

// ---- card 39N (docs/commands/batch39_plan.md): glTF 2.0 (.glb / .gltf), as image-to-3D services export meshes: each node's
// mesh one object, placed by its nodes, from metres to the model's units, turned from +Y up to +Z up.
static bool importGltf(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report)
{
    const std::string file = std::filesystem::path(path).filename().string();
    std::vector<GltfMesh> meshes;
    std::string error;
    if (!readGltf(path, meshes, &error)) {
        report = "Could not read " + file + ": " + error + ".";
        return false;
    }
    const double s = unitScale(ON::LengthUnitSystem::Meters, doc.units());
    const ON_Xform xf = place * ON_Xform::DiagonalTransformation(s);
    size_t faces = 0, vertices = 0;
    ON_BoundingBox box;
    int dropped = 0;
    for (auto& [name, m] : meshes) {
        if (!xf.IsIdentity()) m.Transform(xf);
        dropped += mendMeshFaces(m);  // card 39T3: a bad face costs only itself
        const ObjectId id = m.m_F.Count() > 0 ? doc.add(m) : ObjectId(0);
        if (!id) continue;
        if (!name.empty()) doc.setObjectName(id, name);
        faces += size_t(m.FaceCount());
        vertices += size_t(m.VertexCount());
        box.Union(m.BoundingBox());
        ids.push_back(id);
    }
    if (ids.empty()) {
        report = "Could not add the meshes of " + file + ".";
        return false;
    }
    char buf[400];
    const ON_3dVector d = box.Diagonal();
    std::snprintf(buf, sizeof buf,
                  "Imported %zu %s (%zu faces, %zu vertices) from %s: size %g x %g x %g, from (%g, %g, %g) to (%g, %g, %g). "
                  "glTF is in meters with +Y up: scaled by %g to %s and turned +Z up; materials and textures are not read.",
                  ids.size(), ids.size() == 1 ? "mesh" : "meshes", faces, vertices, file.c_str(), d.x, d.y, d.z, box.m_min.x,
                  box.m_min.y, box.m_min.z, box.m_max.x, box.m_max.y, box.m_max.z, s, unitName(doc.units()));
    report = buf;
    if (dropped > 0) report += " Left out " + std::to_string(dropped) + (dropped == 1 ? " face" : " faces") + " with two corners at one place or no area.";
    return true;
}

bool importFile(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids,
                std::string& report, bool only3dm)
{
    const std::string file = std::filesystem::path(path).filename().string();
    const bool is3dm = endsWith(path, ".3dm"), isStl = endsWith(path, ".stl"), isObj = endsWith(path, ".obj");
    // Batch 18: a .json is one of the user's own tools' files: a DONG VOXEL project (voxel card, docs/commands/voxel.md) or a
    // DONG BALLOON LAB scene (balloon card, docs/commands/balloon.md).
    const bool isJson = endsWith(path, ".json");
    const bool isGltf = endsWith(path, ".glb") || endsWith(path, ".gltf");  // card 39N
    const bool isDrawing = endsWith(path, ".dxf") || endsWith(path, ".dwg");  // card DWG-A (docs/commands/dwg_import.md)
    const bool isSkp = endsWith(path, ".skp");  // docs/commands/skp.md
    const bool isIfc = endsWith(path, ".ifc");
    if (only3dm ? !is3dm : !(is3dm || isStl || isObj || isJson || isGltf || isDrawing || isSkp || isIfc)) {
        report = only3dm ? "Insert reads .3dm files."
                         : "Import reads .3dm, .skp (SketchUp), .dxf, .dwg (through a converter you install), .stl, .obj, .glb / .gltf, .ifc, and DONG "
                           "VOXEL, DONG BALLOON LAB or DONG WEINKLE .json files.";
        return false;
    }
    if (isGltf) return importGltf(doc, path, place, ids, report);
    if (isIfc) return importIfc(doc, path, place, ids, report);
    if (isSkp) {
        Document src;
        if (!loadSkp(src, path, doc.units(), report)) return false;
        addDocumentObjects(doc, src, place, ids);
        // Its scenes as named views, beside the model's own (a name taken gets a number).
        if (!src.namedViews().empty()) {
            auto views = doc.namedViews();
            for (NamedView v : src.namedViews()) {
                const std::string name = v.name;
                for (int k = 2; namedViewIndex(views, v.name) >= 0; ++k) v.name = name + " " + std::to_string(k);
                v.view.m_name = ON_wString(v.name.c_str());
                views.push_back(std::move(v));
            }
            doc.setNamedViews(std::move(views));
        }
        report = "Imported " + report;
        return !ids.empty();
    }
    if (isDrawing) {
        DxfOptions o;
        o.place = place;
        return importDrawing(doc, path, o, ids, report) && !ids.empty();
    }
    if (isJson) {
        if (!std::filesystem::exists(std::filesystem::u8path(path))) {
            report = "There is no file " + path + ".";
            return false;
        }
        // Import places nothing (`place` is Insert's, and Insert reads .3dm only). A DONG VOXEL project is read further down.
        std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        if (looksLikeWeinkle(text.str())) {  // card 63A: a DONG WEINKLE project (pattern pieces, seams, pins, supports)
            WeinkleImport w;
            const bool ok = importWeinkle(doc, text.str(), w);
            ids = w.ids;
            report = w.report;
            return ok;
        }
        if (!looksLikeDongVoxel(text.str())) return importDongBalloons(doc, path, ids, report);
    }
    if (!std::filesystem::exists(std::filesystem::u8path(path))) {
        report = "There is no file " + path + ".";
        return false;
    }
    ON::LengthUnitSystem fileUnits = ON::LengthUnitSystem::None;
    std::string error;
    auto scaleNote = [&](double s) {
        if (s == 1) return std::string();
        char buf[160];
        std::snprintf(buf, sizeof buf, " The file is in %s: scaled by %g to %s.", unitName(fileUnits), s, unitName(doc.units()));
        return std::string(buf);
    };
    if (is3dm) {
        Document src;
        int skipped = 0, invalid = 0;
        if (!read3dm(src, path, &error, &skipped, &invalid)) {
            report = "Could not read " + file + ": " + error;
            return false;
        }
        fileUnits = src.units();
        const double s = unitScale(fileUnits, doc.units());
        const ON_Xform xf = place * ON_Xform::DiagonalTransformation(s);
        const size_t layersBefore = doc.layers().size();
        addDocumentObjects(doc, src, xf, ids);
        const size_t newLayers = doc.layers().size() - layersBefore;
        report = (only3dm ? "Inserted " : "Imported ") + std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") +
                 " from " + file;
        if (newLayers) report += ", " + std::to_string(newLayers) + (newLayers == 1 ? " new layer" : " new layers");
        report += ".";
        if (skipped) report += " " + std::to_string(skipped) + " objects of kinds Sophicfire cannot read were skipped.";
        report += scaleNote(s);
        return !ids.empty() || src.objects().empty();
    }
    if (isJson) {
        // ---- batch 18, voxel card (docs/commands/voxel.md): a DONG VOXEL project as one voxel object (no units: as they are).
        std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        if (!looksLikeDongVoxel(text.str())) {
            report = "Could not read " + file + ": Import reads DONG VOXEL projects (\"format\": \"dong-voxel\") among .json files.";
            return false;
        }
        auto g = readDongVoxel(text.str(), &error);
        if (!g || g->empty()) {
            report = "Could not read " + file + ": " + (error.empty() ? std::string("it has no blocks.") : error);
            return false;
        }
        g->toWorld = place * g->toWorld;
        const ObjectId id = doc.add(voxelObjectMesh(*g));
        if (!id) {
            report = "Could not make a voxel object of " + file + ".";
            return false;
        }
        ids.push_back(id);
        report = "Imported a voxel object of " + std::to_string(g->size()) + " blocks in " + std::to_string(g->palette.size()) +
                 " colours from " + file + ".";
        return true;
    }
    std::vector<std::pair<std::string, ON_Mesh>> meshes;
    std::vector<ON_Color> colours;  // card 54C: per mesh, its material's colour (unset: the layer's)
    int textured = 0;
    std::set<std::string> materials;
    if (isStl) {
        ON_Mesh m;
        if (readStl(path, m, &fileUnits, &error)) meshes.emplace_back(std::string(), std::move(m));
    } else {
        std::vector<ObjPart> parts;
        readObjParts(path, parts, &fileUnits, &error);
        for (ObjPart& p : parts) {
            std::string name = p.name;
            if (!p.material.empty()) {
                name = name.empty() ? p.material : name + " (" + p.material + ")";
                materials.insert(p.material);
            }
            textured += p.mesh.HasTextureCoordinates() ? 1 : 0;
            colours.push_back(p.colour);
            meshes.emplace_back(name, std::move(p.mesh));
        }
    }
    if (meshes.empty()) {
        report = "Could not read " + file + ": " + error;
        return false;
    }
    const double s = unitScale(fileUnits, doc.units());
    const ON_Xform xf = place * ON_Xform::DiagonalTransformation(s);
    size_t vertices = 0;
    int dropped = 0, mended = 0, notAdded = 0;
    for (size_t mi = 0; mi < meshes.size(); ++mi) {
        auto& [name, m] = meshes[mi];
        if (!xf.IsIdentity()) m.Transform(xf);
        // Card 39T3: a face that cannot be kept (two corners at one place, no area) costs only that face, not the mesh
        // (39T: a remeshed OBJ with a few such faces came in as "Imported 0 meshes").
        int made = 0;
        dropped += mendMeshFaces(m, &made);
        mended += made;
        const ObjectId id = m.m_F.Count() > 0 ? doc.add(m) : ObjectId(0);
        if (!id) {
            ++notAdded;
            continue;
        }
        if (!name.empty()) doc.setObjectName(id, name);
        if (mi < colours.size() && colours[mi] != ON_Color::UnsetColor) doc.setObjectColor(id, colours[mi]);  // card 54C
        vertices += size_t(m.VertexCount());
        ids.push_back(id);
    }
    report = "Imported " + std::to_string(ids.size()) + (ids.size() == 1 ? " mesh" : " meshes") + " (" + std::to_string(vertices) +
             " vertices) from " + file + ".";
    if (!materials.empty())  // card 54C
        report += " " + std::to_string(materials.size()) + " material(s): their names in the objects' names, their colours (Kd) as the objects' colours.";
    if (textured > 0) report += " " + std::to_string(textured) + " mesh(es) with texture coordinates (vt).";
    if (dropped > 0 || mended > 0) {
        report += " Left out " + std::to_string(dropped) + (dropped == 1 ? " face" : " faces") +
                  " with two corners at one place or no area";
        if (mended > 0) report += " and made " + std::to_string(mended) + (mended == 1 ? " quad a triangle" : " quads triangles");
        report += "; the rest of the mesh is as in the file.";
    }
    if (notAdded > 0)
        report += " " + std::to_string(notAdded) + (notAdded == 1 ? " mesh" : " meshes") + " could not be added even so (no sound faces).";
    report += scaleNote(s);
    return !ids.empty();
}

ON_Xform insertTransform(const ON_3dPoint& at, double scale, double degrees, const ON_Plane& cplane)
{
    const ON_3dPoint o = ON_3dPoint::Origin;
    const ON_Xform s = ON_Xform::ScaleTransformation(o, scale);
    ON_Xform r;
    r.Rotation(degrees * ON_PI / 180.0, cplane.zaxis, o);
    const ON_Xform t = ON_Xform::TranslationTransformation(at - o);
    return t * r * s;
}

std::vector<ObjectId> shownObjects(const Document& doc)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (doc.isVisible(o) && !o.reference) out.push_back(o.id);  // card 39N: a reference is not exported
    return out;
}

bool revertToSaved(Document& doc, const std::string& path, const std::function<bool()>& confirm, std::string& report)
{
    if (path.empty()) {
        report = "This model has not been saved to a file yet: there is nothing to go back to.";
        return false;
    }
    if (!std::filesystem::exists(std::filesystem::u8path(path))) {
        report = "The saved file is not there any more: " + path;
        return false;
    }
    if (confirm && !confirm()) {
        report = "RevertToSaved: the model is kept as it is.";
        return false;
    }
    std::string error;
    if (!read3dm(doc, path, &error)) {
        report = "Could not read " + path + ": " + error;
        return false;
    }
    report = "Reverted to " + std::filesystem::path(path).filename().string() + " as last saved.";
    return true;
}

size_t closeInTurn(size_t count, const std::function<bool(size_t)>& modified, const std::function<SaveAnswer(size_t)>& ask,
                   const std::function<bool(size_t)>& save, const std::function<void(size_t)>& close)
{
    size_t closed = 0;
    for (size_t i = 0; i < count; ++i) {
        if (modified(i)) {
            const SaveAnswer a = ask(i);
            if (a == SaveAnswer::Cancel) break;
            if (a == SaveAnswer::Save && !save(i)) break;
        }
        close(i);
        ++closed;
    }
    return closed;
}

}  // namespace dn

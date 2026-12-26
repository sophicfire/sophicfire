// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71A: glTF 2.0 and USD (.usda, .usdz) written by our own code (see SceneExport.h). Written from the glTF 2.0
// specification (Khronos) and the public USD documentation (the text format, UsdGeom, UsdShade's UsdPreviewSurface, the
// usdz package rules); no exporter or USD library code is used.
#include "SceneExport.h"

#include <algorithm>
#include <array>
#include <tuple>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>

#include "core/Blocks.h"
#include "core/CacheRegistry.h"
#include "core/Cloner.h"
#include "core/Gltf.h"
#include "core/Meshing.h"
#include "core/PartNames.h"
#include "core/SubD.h"
#include "core/arch/ArchObject.h"
#include "core/nodes/Json.h"
#include "core/ExportUv.h"
#include "core/MaterialLibrary.h"
#include "core/MaterialPatterns.h"
#include "core/ImportedMaterials.h"
#include "core/UsdImport.h"  // readAllowedByFolders

namespace dn {

// ---------------------------------------------------------------------------------------------------- the mesh cache
namespace {

using ExportKey = std::pair<const ON_Geometry*, int>;
using ExportMap = std::map<ExportKey, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ON_Mesh>>>;
std::pair<std::mutex, ExportMap>& exportCache()
{
    static std::pair<std::mutex, ExportMap> c;
    return c;
}
size_t g_made = 0;
const bool kExportCacheRegistered = registerCache([](bool s) {
    auto& c = exportCache();
    return sweepWeakMap("export meshes (71A)", c.first, c.second, s,
                        [](const std::shared_ptr<const ON_Mesh>& m) { return m ? size_t(m->SizeOf()) : size_t(0); });
});

ON_Mesh makeExportMesh(const ON_Geometry& g, int quality)
{
    ON_Mesh out;
    if (const auto* m = ON_Mesh::Cast(&g)) out = *m;
    else if (const auto* s = ON_SubD::Cast(&g)) out = subdSurfaceMesh(*s, std::min(quality + 1, std::max(1, subdDisplayLevels(*s))));
    else if (const auto* b = ON_Brep::Cast(&g)) out = closedMesh(*b, meshQuality(*b, quality));
    else if (ON_Surface::Cast(&g) || ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(g.BrepForm());
        if (b) out = closedMesh(*b, meshQuality(*b, quality));
    }
    if (out.FaceCount() && (!out.HasVertexNormals() || out.m_N.Count() != out.VertexCount())) out.ComputeVertexNormals();
    return out;
}

}  // namespace

std::shared_ptr<const ON_Mesh> exportMeshCached(const std::shared_ptr<const ON_Geometry>& g, int quality)
{
    if (!g) return nullptr;
    quality = std::clamp(quality, 0, 2);
    auto& [mx, map] = exportCache();
    const ExportKey key{g.get(), quality};
    {
        std::lock_guard<std::mutex> lock(mx);
        auto it = map.find(key);
        if (it != map.end() && !it->second.first.expired()) return it->second.second;
    }
    ON_Mesh m = makeExportMesh(*g, quality);
    std::shared_ptr<const ON_Mesh> made = m.FaceCount() ? std::make_shared<const ON_Mesh>(std::move(m)) : nullptr;
    std::lock_guard<std::mutex> lock(mx);
    ++g_made;
    map[key] = {g, made};
    return made;
}

// Card UVMAT: the export mesh with texture coordinates, by the same key and the unit it was made for.
namespace {
using UvKey = std::tuple<const ON_Geometry*, int, long long>;
using UvMap = std::map<UvKey, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ExportUvMesh>>>;
std::pair<std::mutex, UvMap>& uvCache()
{
    static std::pair<std::mutex, UvMap> c;
    return c;
}
const bool kUvCacheRegistered = registerCache([](bool s) {
    auto& c = uvCache();
    return sweepWeakMap("export meshes with texture coordinates (UVMAT)", c.first, c.second, s, [](const std::shared_ptr<const ExportUvMesh>& m) {
        return m ? size_t(m->mesh.SizeOf()) + m->source.capacity() * sizeof(int) : size_t(0);
    });
});
}  // namespace

std::shared_ptr<const ExportUvMesh> exportMeshUvCached(const std::shared_ptr<const ON_Geometry>& g, int quality, double metresPerUnit)
{
    const auto plain = exportMeshCached(g, quality);
    if (!plain) return nullptr;
    quality = std::clamp(quality, 0, 2);
    auto& [mx, map] = uvCache();
    const UvKey key{g.get(), quality, std::llround(metresPerUnit * 1e9)};
    {
        std::lock_guard<std::mutex> lock(mx);
        auto it = map.find(key);
        if (it != map.end() && !it->second.first.expired()) return it->second.second;
    }
    auto fresh = std::make_shared<ExportUvMesh>();
    fresh->mesh = meshWithUv(*plain, metresPerUnit, &fresh->source);
    std::shared_ptr<const ExportUvMesh> made = std::move(fresh);
    std::lock_guard<std::mutex> lock(mx);
    map[key] = {g, made};
    return made;
}

size_t exportMeshCacheEntries()
{
    auto& [mx, map] = exportCache();
    std::lock_guard<std::mutex> lock(mx);
    size_t n = 0;
    for (const auto& [k, v] : map) n += v.first.expired() ? 0 : 1;
    return n;
}

size_t exportMeshesMade()
{
    std::lock_guard<std::mutex> lock(exportCache().first);
    return g_made;
}

std::optional<SceneFormat> sceneFormatOf(const std::string& path)
{
    std::string ext = std::filesystem::u8path(path).extension().string();
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".glb") return SceneFormat::Glb;
    if (ext == ".gltf") return SceneFormat::Gltf;
    if (ext == ".usda" || ext == ".usd") return SceneFormat::Usda;
    if (ext == ".usdz") return SceneFormat::Usdz;
    return std::nullopt;
}

const char* sceneFormatName(SceneFormat f)
{
    switch (f) {
    case SceneFormat::Glb: return "glb";
    case SceneFormat::Gltf: return "gltf";
    case SceneFormat::Usda: return "usda";
    case SceneFormat::Usdz: return "usdz";
    }
    return "";
}

// ------------------------------------------------------------------------------------------------- the scene, built
namespace {

std::string lowerOf(std::string s);

struct Material {
    double r = 0.8, g = 0.8, b = 0.8, opacity = 1, metallic = 0, roughness = 0.5;
    std::string name;
    // Card UVMAT: the images (files found, of a kind the format can hold; empty: none) and how they lie on the surface.
    std::string map, normalMap, roughnessMap, aoMap;
    // Batch 2, a built-in material's drawn pattern: its roughness with blue 255 (the form glTF reads beside a metal
    // value), and whether the colour image's alpha is holes (perforated metal).
    std::string roughnessPacked;
    bool cutout = false;
    std::string patternOf;  // the built-in material whose drawn pattern the colour image is
    // Batch 3: the roughness image came in packed as glTF does it (roughness in green, metallic in blue: user text
    // material.RoughnessPacked): glTF takes it as it is, on a metal too; USD reads its green.
    bool roughnessGreen = false;
    UvPlacement place;
    bool textured() const { return !map.empty() || !normalMap.empty() || !roughnessMap.empty() || !aoMap.empty(); }
    auto key() const
    {
        return std::tuple(std::lround(r * 1000), std::lround(g * 1000), std::lround(b * 1000), std::lround(opacity * 1000), std::lround(metallic * 1000),
                          std::lround(roughness * 1000), map, normalMap, roughnessMap, aoMap, cutout, roughnessGreen, std::llround(place.w * 1e6), std::llround(place.h * 1e6),
                          std::llround(place.rotation * 1e4), std::llround(place.offX * 1e6), std::llround(place.offY * 1e6));
    }
};
// The placement that counts for a mesh's coordinates: a material without images leaves them in metres.
inline UvPlacement placementOf(const Material* m) { return m && m->textured() ? m->place : UvPlacement(); }
inline std::string imageMime(const std::string& path)
{
    const std::string e = lowerOf(std::filesystem::u8path(path).extension().string());
    return e == ".png" ? "image/png" : e == ".jpg" || e == ".jpeg" ? "image/jpeg" : "";
}
inline bool slurpFile(const std::string& path, std::string& bytes)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !bytes.empty();
}

// Material values in an object's user text: Metallic, Roughness, Opacity (0..1) or Transparency, with or without a
// "material." prefix.
void materialValues(Material& m, const std::vector<std::pair<std::string, std::string>>& user)
{
    for (const auto& [k0, v] : user) {
        std::string k = lowerOf(k0);
        for (const char* pre : {"dnurbs.material.", "material."})
            if (k.rfind(pre, 0) == 0) k = k.substr(std::strlen(pre));
        char* end = nullptr;
        const double x = std::strtod(v.c_str(), &end);
        if (end == v.c_str() || !std::isfinite(x)) continue;
        if (k == "metallic") m.metallic = std::clamp(x, 0.0, 1.0);
        else if (k == "roughness") m.roughness = std::clamp(x, 0.0, 1.0);
        else if (k == "opacity") m.opacity = std::clamp(x, 0.0, 1.0);
        else if (k == "transparency") m.opacity = std::clamp(1 - x, 0.0, 1.0);
    }
}

double srgbToLinear(int c);

// The object's images (card THREE-TEX's material.Map ... in its user text) into `m`; `note`: one left out and why.
void materialImages(Material& m, const Object& o, const std::string& docFolder, const std::function<void(const std::string&)>& note)
{
    const matlib::Textures t = matlib::textures(o);
    auto text = [&](const char* key) {
        for (const auto& [k, v] : o.userStrings)
            if (lowerOf(k) == key) return v;
        return std::string();
    };
    if (!t.any()) {
        // Batch 2: no image of the user's; a built-in material (material.Name) that draws a pattern by formula in the
        // render window carries that pattern, drawn as images (core/MaterialPatterns.h), at its real size.
        std::string name = text("material.name");
        if (name.empty()) name = text("dnurbs.material.name");
        if (name.empty()) return;
        const matlib::PatternFiles f = matlib::patternFiles(name);
        if (!f.any()) return;
        m.map = f.map, m.roughnessMap = f.roughnessMap, m.roughnessPacked = f.roughnessPacked, m.cutout = f.cutout;
        if (!f.map.empty()) m.patternOf = name;
        m.place = UvPlacement();
        m.place.w = f.w, m.place.h = f.h;
        // A roughness image multiplies, as in the render window: brushed steel is 0.4 in the panel and 1 x its image.
        if (!f.roughnessMap.empty()) m.roughness = std::min(1.0, m.roughness * 2.5);
        // A picture with colours of its own (rust, terrazzo ...) under the colour the material gave the object with it:
        // as it is, on white; a colour the user changed tints it (the render window: runtime.js panelMaterialOf).
        if (const matlib::Preset* p = f.ownColours ? matlib::preset(name) : nullptr) {
            const unsigned long v = std::strtoul(p->colour + (p->colour[0] == '#' ? 1 : 0), nullptr, 16);
            const double pr = srgbToLinear(int((v >> 16) & 255)), pg = srgbToLinear(int((v >> 8) & 255)), pb = srgbToLinear(int(v & 255));
            if (std::abs(m.r - pr) < 1e-6 && std::abs(m.g - pg) < 1e-6 && std::abs(m.b - pb) < 1e-6) m.r = m.g = m.b = 1;
        }
        return;
    }
    auto found = [&](const std::string& stored, const char* relativeKey, const char* what) -> std::string {
        if (stored.empty()) return {};
        const std::string file = matlib::resolveTexture(stored, text(relativeKey), docFolder);
        const std::string shown = std::filesystem::u8path(stored).filename().string();
        if (file.empty()) return note(std::string(what) + " " + shown + ": the file is not found"), std::string();
        // A Sophicfire kept to folders (headless, --files) writes no file from outside them into an export.
        if (!readAllowedByFolders(file)) return note(std::string(what) + " " + shown + ": outside the folders this Sophicfire reads files from"), std::string();
        if (imageMime(file).empty()) return note(std::string(what) + " " + shown + ": only .png and .jpg images are written into the file"), std::string();
        return file;
    };
    m.map = found(t.map, "material.maprelative", "colour image");
    m.normalMap = found(t.normalMap, "material.normalmaprelative", "normal image");
    m.roughnessMap = found(t.roughnessMap, "material.roughnessmaprelative", "roughness image");
    if (!m.roughnessMap.empty() && roughnessPacked(o)) m.roughnessGreen = true, m.roughnessPacked = m.roughnessMap;
    if (!m.map.empty() && cutout(o)) m.cutout = true;  // batch 3: the image's alpha cuts holes (it came in so)
    m.aoMap = found(t.aoMap, "material.aomaprelative", "occlusion image");
    m.place.w = t.tileW, m.place.h = t.tileH, m.place.rotation = t.rotation;
    const std::string off = text("material.tileoffset");
    if (!off.empty()) {
        char* end = nullptr;
        const double x = std::strtod(off.c_str(), &end);
        while (end && *end && (*end == ',' || *end == ' ' || *end == ';' || *end == 'x')) ++end;
        const double y = end && *end ? std::strtod(end, nullptr) : 0;
        if (std::isfinite(x) && std::isfinite(y)) m.place.offX = x, m.place.offY = y;
    }
}

enum class K { Group, Mesh, Cage, Curve, Instance };

struct XNode {
    std::string name;
    K kind = K::Group;
    std::vector<int> kids;
    ON_Xform xf = ON_Xform::IdentityTransformation;  // local, model units (instances only)
    std::shared_ptr<const ON_Geometry> geom;
    int material = -1;  // -1: from the instance it is drawn for
    int proto = -1;     // Instance: its block's prototype
    std::vector<std::pair<std::string, std::string>> extras;
};

struct Proto {
    ON_UUID id = ON_nil_uuid;
    std::string name;
    int root = -1;  // a Group node (not in the tree) whose kids are the members
};

double srgbToLinear(int c)
{
    const double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

struct Builder {
    const Document& doc;
    SceneFormat fmt;
    SceneExportOptions opt;
    std::vector<XNode> nodes;
    std::vector<Proto> protos;
    std::vector<Material> materials;
    std::map<decltype(Material().key()), int> materialIndex;
    std::map<int, int> layerNodes;
    int skipped = 0, skippedCurves = 0, written = 0;
    std::vector<int> objectNodes;  // card 71B: each written object's node, in the order given

    bool usd() const { return fmt == SceneFormat::Usda || fmt == SceneFormat::Usdz; }

    int add(XNode n)
    {
        nodes.push_back(std::move(n));
        return int(nodes.size()) - 1;
    }

    // Card UVMAT
    std::vector<std::string> notes;   // images left out and why, each once
    std::set<std::string> imagesUsed; // image files written
    void note(const std::string& s)
    {
        if (std::find(notes.begin(), notes.end(), s) == notes.end()) notes.push_back(s);
    }
    std::shared_ptr<const ON_Mesh> meshOf(const std::shared_ptr<const ON_Geometry>& g, double metresPerUnit) const
    {
        if (!opt.textures) return exportMeshCached(g, opt.quality);
        const auto uv = exportMeshUvCached(g, opt.quality, metresPerUnit);
        return uv ? std::shared_ptr<const ON_Mesh>(uv, &uv->mesh) : nullptr;
    }
    void images(Material& m, const Object& o)
    {
        materialImages(m, o, opt.docFolder, [this](const std::string& s) { note(s); });
    }

    int material(const ON_Color& c, const std::vector<std::pair<std::string, std::string>>* user, const Object* object = nullptr)
    {
        Material m;
        m.r = srgbToLinear(c.Red()), m.g = srgbToLinear(c.Green()), m.b = srgbToLinear(c.Blue());
        if (c.Alpha() > 0 && c != ON_Color::UnsetColor) m.opacity = std::clamp(1.0 - c.Alpha() / 255.0, 0.0, 1.0);
        // Material values in the object's user text (65D / 66C / 70E fill these; a user can type them): Metallic,
        // Roughness, Opacity (0..1) or Transparency, with or without a "material." prefix.
        if (user) materialValues(m, *user);
        if (object && opt.textures) images(m, *object);  // after the values: a drawn roughness image scales the value
        auto key = m.key();
        if (auto it = materialIndex.find(key); it != materialIndex.end()) return it->second;
        char name[64];
        std::snprintf(name, sizeof name, "Colour_%02X%02X%02X", c.Red(), c.Green(), c.Blue());
        m.name = name;
        if (m.metallic != 0 || m.roughness != 0.5 || m.opacity != 1 || m.textured()) m.name += "_" + std::to_string(materials.size());
        materials.push_back(m);
        materialIndex[key] = int(materials.size()) - 1;
        return int(materials.size()) - 1;
    }

    std::string layerPath(int li) const
    {
        std::string p;
        for (int guard = 0; li >= 0 && li < int(doc.layers().size()) && guard < 64; ++guard) {
            const Layer& l = doc.layers()[size_t(li)];
            p = p.empty() ? l.name : l.name + "::" + p;
            li = l.parent;
        }
        return p;
    }

    int layerNode(int li)
    {
        if (li < 0 || li >= int(doc.layers().size())) return 0;
        if (auto it = layerNodes.find(li); it != layerNodes.end()) return it->second;
        const Layer& l = doc.layers()[size_t(li)];
        const int parent = l.parent >= 0 && l.parent != li ? layerNode(l.parent) : 0;
        XNode n;
        n.name = l.name.empty() ? "Layer" : l.name;
        n.extras.push_back({"layer", layerPath(li)});
        const int i = add(std::move(n));
        nodes[size_t(parent)].kids.push_back(i);
        layerNodes[li] = i;
        return i;
    }

    static std::string kindWord(const ON_Geometry& g)
    {
        if (ON_Mesh::Cast(&g)) return "Mesh";
        if (ON_SubD::Cast(&g)) return "SubD";
        if (const auto* b = ON_Brep::Cast(&g)) return b->m_F.Count() == 1 ? "Surface" : "Polysurface";
        if (ON_Extrusion::Cast(&g)) return "Extrusion";
        if (ON_Surface::Cast(&g)) return "Surface";
        if (ON_Curve::Cast(&g)) return "Curve";
        return "Object";
    }

    void objectExtras(const Object& o, XNode& n)
    {
        n.extras.push_back({"sophicfire_id", std::to_string(o.id)});
        if (o.uuid != ON_nil_uuid) {
            char u[64];
            ON_UuidToString(o.uuid, u);
            n.extras.push_back({"uuid", u});
        }
        n.extras.push_back({"layer", layerPath(o.layer)});
        if (!o.tags.empty()) {
            std::string t;
            for (const auto& s : o.tags) t += (t.empty() ? "" : ", ") + s;
            n.extras.push_back({"tags", t});
        }
        if (!o.url.empty()) n.extras.push_back({"url", o.url});
        for (const auto& [k, v] : o.userStrings) n.extras.push_back({k, v});
        // Architecture objects (35A): the kind, the level and the other parameters, other objects by their names.
        if (auto d = arch::dataOf(o)) {
            n.extras.push_back({"arch_kind", arch::kindName(d->kind)});
            if (d->params.isObject())
                for (const auto& [k, v] : d->params.fields) {
                    std::string text;
                    if (v.isNumber()) text = num(v.n);
                    else if (v.isString()) {
                        text = v.s;
                        if (const Object* other = arch::byKey(doc, v.s)) text = other->name.empty() ? arch::kindNameOf(*other) + " " + std::to_string(other->id) : other->name;
                    } else if (v.isBool()) text = v.b ? "true" : "false";
                    else continue;
                    n.extras.push_back({"arch_" + k, text});
                }
        }
        // 60A's lasting face names, when kept (not worked out here).
        if (o.partNames && !o.partNames->faces.empty()) {
            std::string f;
            for (const auto& fn : o.partNames->faces) f += (f.empty() ? "" : ", ") + fn.alias;
            n.extras.push_back({"face_names", f});
        }
    }

    // The node for one object (a model object or a block member); -1 when it is not written.
    int objectNode(const Object& o, const std::string& fallbackName, int depth, bool member, bool colourByParent)
    {
        if (!o.geometry) return -1;
        const ON_Geometry& g = *o.geometry;
        XNode n;
        n.geom = o.geometry;
        ON_Color colour = o.color;
        if (colour == ON_Color::UnsetColor) colour = o.layer >= 0 && o.layer < int(doc.layers().size()) ? doc.layers()[size_t(o.layer)].color : ON_Color(200, 200, 200);
        if (const auto* ref = ON_InstanceRef::Cast(&g)) {
            const int p = proto(ref->m_instance_definition_uuid, depth + 1);
            if (p < 0) return -1;
            n.kind = K::Instance;
            n.proto = p;
            n.xf = ref->m_xform;
            n.name = !o.name.empty() ? o.name : protos[size_t(p)].name + (member ? std::string() : " " + std::to_string(o.id));
            n.extras.push_back({"block", protos[size_t(p)].name});
            if (isCloner(g)) n.extras.push_back({"cloner", "yes"});
        } else if (ON_Curve::Cast(&g)) {
            if (!usd() || !opt.curves) return -1;
            n.kind = K::Curve;
        } else if (ON_SubD::Cast(&g)) {
            n.kind = usd() && opt.subdCage ? K::Cage : K::Mesh;
        } else if (ON_Mesh::Cast(&g) || ON_Brep::Cast(&g) || ON_Surface::Cast(&g) || ON_Extrusion::Cast(&g)) {
            n.kind = K::Mesh;
            if (!exportMeshCached(o.geometry, opt.quality)) return -1;
        } else
            return -1;
        if (n.name.empty()) n.name = !o.name.empty() ? o.name : fallbackName.empty() ? kindWord(g) : fallbackName;
        n.material = colourByParent ? -1 : material(colour, &o.userStrings, &o);
        if (!member) objectExtras(o, n);
        else {
            n.extras.push_back({"layer", layerPath(o.layer)});
            for (const auto& [k, v] : o.userStrings) n.extras.push_back({k, v});
        }
        return add(std::move(n));
    }

    int proto(const ON_UUID& id, int depth)
    {
        for (size_t i = 0; i < protos.size(); ++i)
            if (protos[i].id == id) return protos[i].root < 0 ? -1 : int(i);  // root -1: being built (a block using itself)
        const BlockDefinition* b = doc.block(id);
        if (!b || depth > 16) return -1;
        protos.push_back({id, b->name.empty() ? std::string("Block") : b->name, -1});
        const int pi = int(protos.size()) - 1;
        XNode r;
        r.name = protos[size_t(pi)].name;
        std::vector<int> kids;
        for (const BlockMember& m : b->members) {
            const int k = objectNode(m.object, std::string(), depth, true, m.colorByParent);
            if (k >= 0) kids.push_back(k);
        }
        r.kids = kids;
        protos[size_t(pi)].root = add(std::move(r));
        return pi;
    }

    void build(const std::vector<ObjectId>& ids)
    {
        XNode root;
        root.name = "Sophicfire";
        add(std::move(root));
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o || !o->geometry) continue;
            const bool curve = ON_Curve::Cast(o->geometry.get()) != nullptr;
            const int k = objectNode(*o, kindWord(*o->geometry) + " " + std::to_string(o->id), 0, false, false);
            if (k < 0) {
                ++skipped;
                if (curve) ++skippedCurves;
                continue;
            }
            ++written;
            objectNodes.push_back(k);
            nodes[size_t(layerNode(o->layer))].kids.push_back(k);
        }
    }
};

// ---- what the written file should read back as (in the walk order a reader follows): name, box (metres, Z up), triangles
using Expected = ExportedGprim;

long long polygonTriangles(const ON_Mesh& m)
{
    long long t = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const int a = f.vi[0], b = f.vi[1], c = f.vi[2], d = f.vi[3];
        auto ok = [](int x, int y, int z) { return x != y && y != z && x != z; };
        t += ok(a, b, c) ? 1 : 0;
        if (f.IsQuad()) t += ok(a, c, d) ? 1 : 0;
    }
    return t;
}

struct SubDCage {
    std::vector<ON_3dPoint> points;
    std::vector<int> counts, indices, creases;  // creases: vertex index pairs
};
SubDCage cageOf(const ON_SubD& s)
{
    SubDCage c;
    std::unordered_map<unsigned, int> index;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) {
        index[v->m_id] = int(c.points.size());
        c.points.push_back(v->ControlNetPoint());
    }
    ON_SubDFaceIterator fit(s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        const unsigned n = f->EdgeCount();
        if (n < 3) continue;
        c.counts.push_back(int(n));
        for (unsigned i = 0; i < n; ++i) c.indices.push_back(f->Vertex(i) ? index[f->Vertex(i)->m_id] : 0);
    }
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
        if (e->IsCrease() && e->Vertex(0) && e->Vertex(1)) {
            c.creases.push_back(index[e->Vertex(0)->m_id]);
            c.creases.push_back(index[e->Vertex(1)->m_id]);
        }
    return c;
}

std::vector<ON_3dPoint> curvePoints(const ON_Curve& c)
{
    std::vector<ON_3dPoint> out;
    ON_SimpleArray<ON_3dPoint> pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) out.push_back(pl[i]);
        return out;
    }
    const int n = std::clamp(c.SpanCount() * 16, 16, 2000);
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(d.ParameterAt(double(i) / n)));
    return out;
}

// ------------------------------------------------------------------------------------------------------------- glTF
std::string percentEncode(const std::string& s)
{
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            out += b;
        }
    }
    return out;
}

struct GltfWriter {
    Builder& B;
    double s;
    ON_Xform C, Cinv;  // model units Z up -> metres Y up, and back
    std::string bin;
    json::Value accessors = json::Value::array(), views = json::Value::array(), meshes = json::Value::array(), gnodes = json::Value::array();
    std::map<const ON_Geometry*, std::array<int, 3>> geomAccessors;  // POSITION, NORMAL, indices
    // Card UVMAT: TEXCOORD_0 by geometry and placement; the images, textures and the one sampler.
    std::map<std::pair<const ON_Geometry*, std::array<long long, 5>>, int> uvAccessors;
    json::Value images = json::Value::array(), textures = json::Value::array();
    std::map<std::string, int> textureIndex;  // by file
    int uvMeshes = 0;
    std::map<std::pair<const ON_Geometry*, int>, int> meshIndex;
    std::vector<int> meshUses;
    std::vector<Expected> expected;
    long long triangles = 0;
    int instances = 0, meshNodes = 0;
    std::vector<bool> materialUsed;
    int top = 0;  // the node written as the scene's root (card 71B: one object's node, for its own file)

    GltfWriter(Builder& b, double scale) : B(b), s(scale)
    {
        C = ON_Xform::ZeroTransformation;
        C.m_xform[0][0] = s, C.m_xform[1][2] = s, C.m_xform[2][1] = -s, C.m_xform[3][3] = 1;
        Cinv = ON_Xform::ZeroTransformation;
        Cinv.m_xform[0][0] = 1 / s, Cinv.m_xform[1][2] = -1 / s, Cinv.m_xform[2][1] = 1 / s, Cinv.m_xform[3][3] = 1;
        materialUsed.assign(B.materials.size() + 1, false);
    }

    int view(size_t offset, size_t length, int target)
    {
        json::Value v = json::Value::object();
        v.set("buffer", json::Value::number(0));
        v.set("byteOffset", json::Value::number(double(offset)));
        v.set("byteLength", json::Value::number(double(length)));
        if (target > 0) v.set("target", json::Value::number(target));  // an image's view has none
        views.push(std::move(v));
        return int(views.items.size()) - 1;
    }
    void put(const void* p, size_t n) { bin.append(static_cast<const char*>(p), n); }

    std::array<int, 3> geometryAccessors(const ON_Geometry* g, const ON_Mesh& m)
    {
        if (auto it = geomAccessors.find(g); it != geomAccessors.end()) return it->second;
        const int nv = m.VertexCount();
        // positions
        const size_t pOff = bin.size();
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (int i = 0; i < nv; ++i) {
            ON_3dPoint p = m.Vertex(i);
            p.Transform(C);
            const float f[3] = {float(p.x), float(p.y), float(p.z)};
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], f[k]), hi[k] = std::max(hi[k], f[k]);
            put(f, 12);
        }
        const int pv = view(pOff, bin.size() - pOff, 34962);
        // normals: turned only
        const size_t nOff = bin.size();
        for (int i = 0; i < nv; ++i) {
            ON_3dVector n = i < m.m_N.Count() ? ON_3dVector(m.m_N[i]) : ON_3dVector::ZAxis;
            ON_3dVector t(n.x, n.z, -n.y);
            if (!t.Unitize()) t = ON_3dVector::YAxis;
            const float f[3] = {float(t.x), float(t.y), float(t.z)};
            put(f, 12);
        }
        const int nvw = view(nOff, bin.size() - nOff, 34962);
        // indices
        const size_t iOff = bin.size();
        size_t count = 0;
        auto tri = [&](int a, int b, int c) {
            if (a == b || b == c || a == c) return;
            const std::uint32_t t[3] = {std::uint32_t(a), std::uint32_t(b), std::uint32_t(c)};
            put(t, 12);
            count += 3;
        };
        for (int i = 0; i < m.FaceCount(); ++i) {
            const ON_MeshFace& f = m.m_F[i];
            tri(f.vi[0], f.vi[1], f.vi[2]);
            if (f.IsQuad()) tri(f.vi[0], f.vi[2], f.vi[3]);
        }
        const int iv = view(iOff, bin.size() - iOff, 34963);
        auto acc = [&](int v, int comp, size_t n, const char* type, bool bounds) {
            json::Value a = json::Value::object();
            a.set("bufferView", json::Value::number(v));
            a.set("componentType", json::Value::number(comp));
            a.set("count", json::Value::number(double(n)));
            a.set("type", json::Value::string(type));
            if (bounds) {
                json::Value mn = json::Value::array(), mx = json::Value::array();
                for (int k = 0; k < 3; ++k) mn.push(json::Value::number(lo[k])), mx.push(json::Value::number(hi[k]));
                a.set("min", std::move(mn));
                a.set("max", std::move(mx));
            }
            accessors.push(std::move(a));
            return int(accessors.items.size()) - 1;
        };
        std::array<int, 3> r{acc(pv, 5126, size_t(nv), "VEC3", true), acc(nvw, 5126, size_t(nv), "VEC3", false), acc(iv, 5125, count, "SCALAR", false)};
        geomAccessors[g] = r;
        return r;
    }

    // Card UVMAT: the mesh's texture coordinates as glTF wants them (the image's origin at its upper left: v turned
    // over). Coordinates made here are in metres and placed by the material's tile; a mesh's own go out as they are.
    int uvAccessor(const ON_Geometry* g, const ON_Mesh& m, const UvPlacement& place)
    {
        const bool placed = uvGenerated(m);
        const std::array<long long, 5> pk = placed ? std::array<long long, 5>{std::llround(place.w * 1e6), std::llround(place.h * 1e6), std::llround(place.rotation * 1e4),
                                                                              std::llround(place.offX * 1e6), std::llround(place.offY * 1e6)}
                                                   : std::array<long long, 5>{0, 0, 0, 0, 0};
        const auto key = std::make_pair(g, pk);
        if (auto it = uvAccessors.find(key); it != uvAccessors.end()) return it->second;
        const int nv = m.VertexCount();
        const size_t off = bin.size();
        for (int i = 0; i < nv; ++i) {
            ON_2dPoint c(m.m_T[i].x, m.m_T[i].y);
            if (placed) c = placeUv(c, place);
            const float f[2] = {float(c.x), float(1 - c.y)};
            put(f, 8);
        }
        const int v = view(off, bin.size() - off, 34962);
        json::Value a = json::Value::object();
        a.set("bufferView", json::Value::number(v));
        a.set("componentType", json::Value::number(5126));
        a.set("count", json::Value::number(double(nv)));
        a.set("type", json::Value::string("VEC2"));
        accessors.push(std::move(a));
        return uvAccessors[key] = int(accessors.items.size()) - 1;
    }
    // The texture for an image file (-1: it cannot be read): its bytes go into the buffer, once.
    int texture(const std::string& file)
    {
        if (file.empty()) return -1;
        if (auto it = textureIndex.find(file); it != textureIndex.end()) return it->second;
        std::string bytes;
        if (!slurpFile(file, bytes)) {
            B.note("image " + std::filesystem::u8path(file).filename().string() + ": the file could not be read");
            return textureIndex[file] = -1;
        }
        while (bin.size() % 4) bin += '\0';
        const size_t off = bin.size();
        bin += bytes;
        const int v = view(off, bytes.size(), 0);
        while (bin.size() % 4) bin += '\0';
        json::Value im = json::Value::object();
        im.set("name", json::Value::string(std::filesystem::u8path(file).stem().string()));
        im.set("bufferView", json::Value::number(v));
        im.set("mimeType", json::Value::string(imageMime(file)));
        images.push(std::move(im));
        json::Value tx = json::Value::object();
        tx.set("source", json::Value::number(double(images.items.size()) - 1));
        tx.set("sampler", json::Value::number(0));
        textures.push(std::move(tx));
        B.imagesUsed.insert(file);
        return textureIndex[file] = int(textures.items.size()) - 1;
    }

    int mesh(const XNode& n, const ON_Mesh& m, int material)
    {
        const std::pair<const ON_Geometry*, int> key{n.geom.get(), material};
        if (auto it = meshIndex.find(key); it != meshIndex.end()) return it->second;
        const auto acc = geometryAccessors(n.geom.get(), m);
        json::Value prim = json::Value::object();
        json::Value attrs = json::Value::object();
        attrs.set("POSITION", json::Value::number(acc[0]));
        attrs.set("NORMAL", json::Value::number(acc[1]));
        bool ownUv = false;
        if (B.opt.textures && m.HasTextureCoordinates()) {
            const Material* mat = material >= 0 && material < int(B.materials.size()) ? &B.materials[size_t(material)] : nullptr;
            attrs.set("TEXCOORD_0", json::Value::number(uvAccessor(n.geom.get(), m, placementOf(mat))));
            ++uvMeshes;
            ownUv = !uvGenerated(m);
        }
        prim.set("attributes", std::move(attrs));
        prim.set("indices", json::Value::number(acc[2]));
        const int mat = material < 0 ? int(B.materials.size()) : material;  // the last: a plain grey
        materialUsed[size_t(mat)] = true;
        prim.set("material", json::Value::number(mat));
        prim.set("mode", json::Value::number(4));
        json::Value mj = json::Value::object();
        mj.set("name", json::Value::string(n.name));
        // Batch 3: the coordinates are the mesh's own (it came in with them), not made here in metres: the render window
        // uses them as they are instead of making its own.
        if (ownUv) {
            json::Value ex = json::Value::object();
            ex.set("own_uv", json::Value::boolean(true));
            mj.set("extras", std::move(ex));
        }
        json::Value prims = json::Value::array();
        prims.push(std::move(prim));
        mj.set("primitives", std::move(prims));
        meshes.push(std::move(mj));
        meshUses.push_back(0);
        meshIndex[key] = int(meshes.items.size()) - 1;
        return int(meshes.items.size()) - 1;
    }

    static json::Value extrasOf(const XNode& n)
    {
        json::Value e = json::Value::object();
        for (const auto& [k, v] : n.extras)
            if (!e.get(k)) e.set(k, json::Value::string(v));
        return e;
    }

    // A node and what is under it; `world` in model units; `inherited` the material an instance gives its members.
    int emit(int ni, const ON_Xform& parentWorld, int inherited)
    {
        const XNode& n = B.nodes[size_t(ni)];
        json::Value j = json::Value::object();
        j.set("name", json::Value::string(n.name));
        ON_Xform world = parentWorld;
        int material = n.material >= 0 ? n.material : inherited;
        if (n.kind == K::Instance) {
            ++instances;
            world = parentWorld * n.xf;
            const ON_Xform local = C * n.xf * Cinv;
            if (!local.IsIdentity()) {
                json::Value mat = json::Value::array();
                for (int c = 0; c < 4; ++c)
                    for (int r = 0; r < 4; ++r) mat.push(json::Value::number(std::abs(local.m_xform[r][c]) < 1e-15 ? 0.0 : local.m_xform[r][c]));
                j.set("matrix", std::move(mat));
            }
        }
        if (n.kind == K::Mesh) {
            const auto m = B.meshOf(n.geom, s);
            if (m) {
                const int mi = mesh(n, *m, material);
                ++meshUses[size_t(mi)];
                j.set("mesh", json::Value::number(mi));
                ++meshNodes;
                Expected e;
                e.name = n.name;
                ON_Xform sw = ON_Xform::DiagonalTransformation(s) * world;
                m->GetTightBoundingBox(e.box, false, &sw);
                e.triangles = polygonTriangles(*m);
                triangles += e.triangles;
                expected.push_back(e);
            }
        }
        if (!n.extras.empty()) j.set("extras", extrasOf(n));
        const int self = int(gnodes.items.size());
        gnodes.push(std::move(j));
        std::vector<int> kids;
        const std::vector<int>& childList = n.kind == K::Instance ? B.nodes[size_t(B.protos[size_t(n.proto)].root)].kids : n.kids;
        for (int k : childList) kids.push_back(emit(k, world, material));
        if (!kids.empty()) {
            json::Value c = json::Value::array();
            for (int k : kids) c.push(json::Value::number(k));
            gnodes.items[size_t(self)].set("children", std::move(c));
        }
        return self;
    }

    // The glTF JSON (nodes from `top` down); `path` names the .bin beside a .gltf.
    std::string documentText(const std::string& path, bool glb, const std::string& sourceUnits)
    {
        emit(top, ON_Xform::IdentityTransformation, -1);
        json::Value root = json::Value::object();
        json::Value asset = json::Value::object();
        asset.set("version", json::Value::string("2.0"));
        asset.set("generator", json::Value::string("Sophicfire glTF writer (card 71A)"));
        json::Value ax = json::Value::object();
        ax.set("units", json::Value::string("metres"));
        ax.set("up", json::Value::string("Y"));
        ax.set("source_units", json::Value::string(sourceUnits));
        asset.set("extras", std::move(ax));
        root.set("asset", std::move(asset));
        root.set("scene", json::Value::number(0));
        json::Value scenes = json::Value::array(), sc = json::Value::object(), sn = json::Value::array();
        sn.push(json::Value::number(0));
        sc.set("name", json::Value::string("Sophicfire"));
        sc.set("nodes", std::move(sn));
        scenes.push(std::move(sc));
        root.set("scenes", std::move(scenes));
        root.set("nodes", std::move(gnodes));
        if (!meshes.items.empty()) {
            root.set("meshes", std::move(meshes));
            json::Value mats = json::Value::array();
            std::vector<Material> all = B.materials;
            Material grey;
            grey.name = "Default";
            all.push_back(grey);
            for (const Material& m : all) {
                json::Value mj = json::Value::object();
                mj.set("name", json::Value::string(m.name));
                json::Value pbr = json::Value::object(), base = json::Value::array();
                for (double v : {m.r, m.g, m.b, m.opacity}) base.push(json::Value::number(std::round(v * 1e6) / 1e6));
                pbr.set("baseColorFactor", std::move(base));
                pbr.set("metallicFactor", json::Value::number(m.metallic));
                pbr.set("roughnessFactor", json::Value::number(m.roughness));
                // Card UVMAT: the material's images.
                auto ref = [&](int index) {
                    json::Value r = json::Value::object();
                    r.set("index", json::Value::number(index));
                    return r;
                };
                if (const int tx = texture(m.map); tx >= 0) pbr.set("baseColorTexture", ref(tx));
                if (!m.roughnessMap.empty()) {
                    // glTF reads roughness from the green and metal from the blue of one image; a grey roughness image
                    // serves as it is only where the metal value is 0 (blue times 0).
                    if (!m.roughnessPacked.empty()) {
                        if (const int tx = texture(m.roughnessPacked); tx >= 0) pbr.set("metallicRoughnessTexture", ref(tx));
                    } else if (m.metallic == 0) {
                        if (const int tx = texture(m.roughnessMap); tx >= 0) pbr.set("metallicRoughnessTexture", ref(tx));
                    } else
                        B.note("roughness image " + std::filesystem::u8path(m.roughnessMap).filename().string() +
                               ": left out of a metal material (glTF would read the same image as the metal value)");
                }
                mj.set("pbrMetallicRoughness", std::move(pbr));
                if (const int tx = texture(m.normalMap); tx >= 0) mj.set("normalTexture", ref(tx));
                if (const int tx = texture(m.aoMap); tx >= 0) mj.set("occlusionTexture", ref(tx));
                if (m.cutout && !m.map.empty()) {  // holes: the colour image's alpha, cut at a half
                    mj.set("alphaMode", json::Value::string("MASK"));
                    mj.set("alphaCutoff", json::Value::number(0.5));
                } else if (m.opacity < 1)
                    mj.set("alphaMode", json::Value::string("BLEND"));
                mj.set("doubleSided", json::Value::boolean(true));
                mats.push(std::move(mj));
            }
            root.set("materials", std::move(mats));
            if (!textures.items.empty()) {
                json::Value samplers = json::Value::array(), sm = json::Value::object();
                sm.set("magFilter", json::Value::number(9729));
                sm.set("minFilter", json::Value::number(9987));
                sm.set("wrapS", json::Value::number(10497));  // repeat: a tile
                sm.set("wrapT", json::Value::number(10497));
                samplers.push(std::move(sm));
                root.set("samplers", std::move(samplers));
                root.set("images", std::move(images));
                root.set("textures", std::move(textures));
            }
            root.set("accessors", std::move(accessors));
            root.set("bufferViews", std::move(views));
            json::Value bufs = json::Value::array(), b = json::Value::object();
            b.set("byteLength", json::Value::number(double(bin.size())));
            const auto p = std::filesystem::u8path(path);
            const std::string binName = p.stem().string() + ".bin";
            if (!glb) b.set("uri", json::Value::string(percentEncode(binName)));
            bufs.push(std::move(b));
            root.set("buffers", std::move(bufs));
        }
        return json::write(root);
    }

    // The .glb's bytes: the 12-byte header, the JSON chunk (padded with spaces), the BIN chunk (padded with zeros).
    bool glbBytes(std::string text, std::string& z, std::string& why) const
    {
        while (text.size() % 4) text += ' ';
        std::string data = bin;
        while (data.size() % 4) data += '\0';
        const unsigned long long total = 12ull + 8 + text.size() + (data.empty() ? 0 : 8 + data.size());
        if (total > 0xffffffffull) return why = "the .glb would be over 4 GB (the format's limit): export fewer objects, or a coarser Quality", false;
        z.clear();
        z.reserve(size_t(total));
        auto u32 = [&](std::uint32_t v) {
            const char b[4] = {char(v & 0xff), char((v >> 8) & 0xff), char((v >> 16) & 0xff), char(v >> 24)};
            z.append(b, 4);
        };
        z.append("glTF", 4);
        u32(2);
        u32(std::uint32_t(total));
        u32(std::uint32_t(text.size()));
        u32(0x4E4F534Au);
        z += text;
        if (!data.empty()) {
            u32(std::uint32_t(data.size()));
            u32(0x004E4942u);
            z += data;
        }
        return true;
    }

    bool write(const std::string& path, bool glb, std::string& why, std::string sourceUnits)
    {
        const std::string text = documentText(path, glb, sourceUnits);
        const auto p = std::filesystem::u8path(path);
        std::string z;
        if (glb && !glbBytes(text, z, why)) return false;
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (!out) return why = "the file could not be written: " + path, false;
        if (glb) {
            out.write(z.data(), std::streamsize(z.size()));
        } else {
            out.write(text.data(), std::streamsize(text.size()));
            if (!bin.empty()) {
                std::ofstream b(p.parent_path() / std::filesystem::u8path(p.stem().string() + ".bin"), std::ios::binary | std::ios::trunc);
                if (!b) return why = "the .bin beside it could not be written", false;
                b.write(bin.data(), std::streamsize(bin.size()));
                if (!b) return why = "the .bin beside it could not be written", false;
            }
        }
        out.close();
        if (!out) return why = "the file could not be written: " + path, false;
        return true;
    }
};

// -------------------------------------------------------------------------------------------------------------- USD
std::string usdString(const std::string& s)
{
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += c;
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else o += c;
    }
    return o + "\"";
}

// A USD prim name: letters, digits and _ (not starting with a digit). Other characters (and every non-ASCII byte: older
// USD versions read only ASCII names) become _; the real name is kept in userProperties:name.
std::string usdIdent(const std::string& s)
{
    std::string o;
    for (unsigned char c : s) o += std::isalnum(c) && c < 128 ? char(c) : '_';
    std::string squeezed;
    for (char c : o)
        if (!(c == '_' && !squeezed.empty() && squeezed.back() == '_')) squeezed += c;
    while (squeezed.size() > 1 && squeezed.back() == '_') squeezed.pop_back();
    if (squeezed.empty() || squeezed == "_") squeezed = "Item";
    if (std::isdigit(static_cast<unsigned char>(squeezed[0]))) squeezed = "_" + squeezed;
    return squeezed;
}

struct UsdWriter {
    Builder& B;
    double s;
    std::string out;
    std::vector<Expected> expected;
    long long triangles = 0;
    int instances = 0, meshNodes = 0, prototypesUsedTwice = 0;
    std::map<int, int> protoUses;
    // Card UVMAT: the images the materials use, written beside the layer (a .usda) or into the package (a .usdz) under
    // `imageFolder`; empty: no place for files (one object's layer for the live link), so no images.
    std::string imageFolder;
    bool nameByPath = false;  // the live folder: many layers share one textures folder, so a name says which file it is
    std::vector<std::pair<std::string, std::string>> files;  // name under imageFolder, the file it is copied from
    int uvMeshes = 0;

    UsdWriter(Builder& b, double scale) : B(b), s(scale) {}

    // The asset path of an image (empty: not written), each file once, under a name safe in a path.
    std::string asset(const std::string& file)
    {
        if (file.empty() || imageFolder.empty()) return {};
        for (const auto& [name, from] : files)
            if (from == file) return "./" + imageFolder + "/" + name;
        const auto fp = std::filesystem::u8path(file);
        const std::string ext = lowerOf(fp.extension().string());
        std::string stem = usdIdent(fp.stem().string());
        if (nameByPath) {
            char h[24];
            std::snprintf(h, sizeof h, "_%08x", unsigned(std::hash<std::string>{}(file) & 0xffffffffu));
            stem += h;
        }
        std::string name = stem + ext;
        for (int k = 2; std::any_of(files.begin(), files.end(), [&](const auto& e) { return e.first == name; }); ++k) name = stem + "_" + std::to_string(k) + ext;
        files.push_back({name, file});
        B.imagesUsed.insert(file);
        return "./" + imageFolder + "/" + name;
    }

    void ind(int d) { out.append(size_t(d) * 4, ' '); }
    void f(double v)
    {
        char b[32];
        if (!std::isfinite(v)) v = 0;
        const int n = std::snprintf(b, sizeof b, "%.7g", std::abs(v) < 1e-30 ? 0.0 : v);
        out.append(b, size_t(n));
    }
    void i(long long v)
    {
        char b[24];
        const int n = std::snprintf(b, sizeof b, "%lld", v);
        out.append(b, size_t(n));
    }
    void p3(const ON_3dPoint& p)
    {
        out += '(';
        f(p.x), out += ", ", f(p.y), out += ", ", f(p.z);
        out += ')';
    }
    void points(int d, const char* decl, const std::vector<ON_3dPoint>& pts)
    {
        ind(d);
        out += decl;
        out += " = [";
        for (size_t k = 0; k < pts.size(); ++k) {
            if (k) out += ", ";
            p3(pts[k]);
        }
        out += "]\n";
    }
    void ints(int d, const char* decl, const std::vector<int>& v)
    {
        ind(d);
        out += decl;
        out += " = [";
        for (size_t k = 0; k < v.size(); ++k) {
            if (k) out += ", ";
            i(v[k]);
        }
        out += "]\n";
    }
    void extent(int d, const std::vector<ON_3dPoint>& pts)
    {
        ON_BoundingBox b;
        for (const auto& p : pts) b.Set(p, true);
        if (!b.IsValid()) return;
        ind(d);
        out += "float3[] extent = [";
        p3(b.m_min), out += ", ", p3(b.m_max);
        out += "]\n";
    }

    void userProps(int d, const XNode& n)
    {
        std::set<std::string> seen;
        auto one = [&](const std::string& k, const std::string& v) {
            std::string key = usdIdent(k);
            if (!seen.insert(key).second) return;
            ind(d);
            out += "custom string userProperties:" + key + " = " + usdString(v) + "\n";
        };
        one("name", n.name);
        for (const auto& [k, v] : n.extras) one(k, v);
    }

    void materialPrim(int d, int mi, const std::string& scopePath)
    {
        const Material& m = B.materials[size_t(mi)];
        const std::string name = usdIdent(m.name);
        ind(d), out += "def Material " + usdString(name) + "\n";
        ind(d), out += "{\n";
        ind(d + 1), out += "token outputs:surface.connect = <" + scopePath + "/" + name + "/Surface.outputs:surface>\n";
        // Card UVMAT: the images as UsdUVTexture shaders reading the mesh's "st"; the colour tints its image.
        const std::string self = scopePath + "/" + name;
        const std::string colour = asset(m.map), normal = asset(m.normalMap), rough = asset(m.roughnessMap), ao = asset(m.aoMap);
        ind(d + 1), out += "def Shader \"Surface\"\n";
        ind(d + 1), out += "{\n";
        ind(d + 2), out += "uniform token info:id = \"UsdPreviewSurface\"\n";
        if (!colour.empty()) ind(d + 2), out += "color3f inputs:diffuseColor.connect = <" + self + "/ColourImage.outputs:rgb>\n";
        else ind(d + 2), out += "color3f inputs:diffuseColor = ", p3(ON_3dPoint(m.r, m.g, m.b)), out += "\n";
        ind(d + 2), out += "float inputs:metallic = ", f(m.metallic), out += "\n";
        if (!normal.empty()) ind(d + 2), out += "normal3f inputs:normal.connect = <" + self + "/NormalImage.outputs:rgb>\n";
        if (!ao.empty()) ind(d + 2), out += "float inputs:occlusion.connect = <" + self + "/OcclusionImage.outputs:r>\n";
        if (m.cutout && !colour.empty()) {  // holes: the colour image's alpha, cut at a half
            ind(d + 2), out += "float inputs:opacity.connect = <" + self + "/ColourImage.outputs:a>\n";
            ind(d + 2), out += "float inputs:opacityThreshold = 0.5\n";
        } else
            ind(d + 2), out += "float inputs:opacity = ", f(m.opacity), out += "\n";
        if (!rough.empty()) ind(d + 2), out += "float inputs:roughness.connect = <" + self + "/RoughnessImage.outputs:" + (m.roughnessGreen ? "g" : "r") + ">\n";
        else ind(d + 2), out += "float inputs:roughness = ", f(m.roughness), out += "\n";
        ind(d + 2), out += "token outputs:surface\n";
        ind(d + 1), out += "}\n";
        if (!colour.empty() || !normal.empty() || !rough.empty() || !ao.empty()) {
            ind(d + 1), out += "def Shader \"Coordinates\"\n";
            ind(d + 1), out += "{\n";
            ind(d + 2), out += "uniform token info:id = \"UsdPrimvarReader_float2\"\n";
            ind(d + 2), out += "string inputs:varname = \"st\"\n";
            ind(d + 2), out += "float2 outputs:result\n";
            ind(d + 1), out += "}\n";
            auto image = [&](const char* prim, const std::string& file, bool isColour, bool isNormal, double scale) {
                if (file.empty()) return;
                ind(d + 1), out += std::string("def Shader \"") + prim + "\"\n";
                ind(d + 1), out += "{\n";
                ind(d + 2), out += "uniform token info:id = \"UsdUVTexture\"\n";
                ind(d + 2), out += "asset inputs:file = @" + file + "@\n";
                ind(d + 2), out += std::string("token inputs:sourceColorSpace = \"") + (isColour ? "sRGB" : "raw") + "\"\n";
                ind(d + 2), out += "float2 inputs:st.connect = <" + self + "/Coordinates.outputs:result>\n";
                ind(d + 2), out += "token inputs:wrapS = \"repeat\"\n";
                ind(d + 2), out += "token inputs:wrapT = \"repeat\"\n";
                if (isColour) {
                    ind(d + 2), out += "float4 inputs:scale = (", f(m.r), out += ", ", f(m.g), out += ", ", f(m.b), out += ", 1)\n";
                } else if (isNormal) {
                    ind(d + 2), out += "float4 inputs:scale = (2, 2, 2, 1)\n";
                    ind(d + 2), out += "float4 inputs:bias = (-1, -1, -1, 0)\n";
                } else if (scale != 1) {
                    ind(d + 2), out += "float4 inputs:scale = (", f(scale), out += ", ", f(scale), out += ", ", f(scale), out += ", 1)\n";
                }
                if (isColour && m.cutout) ind(d + 2), out += "float outputs:a\n";
                const bool green = m.roughnessGreen && std::string(prim) == "RoughnessImage";
                ind(d + 2), out += isColour || isNormal ? "float3 outputs:rgb\n" : green ? "float outputs:g\n" : "float outputs:r\n";
                ind(d + 1), out += "}\n";
            };
            image("ColourImage", colour, true, false, 1);
            image("NormalImage", normal, false, true, 1);
            image("RoughnessImage", rough, false, false, m.roughness);  // the value multiplies the image, as in the render window
            image("OcclusionImage", ao, false, false, 1);
        }
        ind(d), out += "}\n";
    }

    // The materials bound under node `ni` (not inside other blocks' prototypes: those carry their own).
    void materialsUnder(int ni, std::set<int>& used, bool top)
    {
        const XNode& n = B.nodes[size_t(ni)];
        if (n.material >= 0) used.insert(n.material);
        if (n.kind == K::Instance && !top) return;
        for (int k : n.kids) materialsUnder(k, used, false);
    }

    void looks(int d, const std::set<int>& used, const std::string& scopePath)
    {
        if (used.empty()) return;
        ind(d), out += "def Scope \"Looks\"\n";
        ind(d), out += "{\n";
        for (int mi : used) materialPrim(d + 1, mi, scopePath);
        ind(d), out += "}\n";
    }

    void matrix(int d, const ON_Xform& M0)
    {
        // Metres: the translation scaled. USD's matrices act on row vectors: the transpose of openNURBS's.
        ON_Xform M = M0;
        for (int r = 0; r < 3; ++r) M.m_xform[r][3] *= s;
        ind(d);
        out += "matrix4d xformOp:transform = ( ";
        for (int c = 0; c < 4; ++c) {
            if (c) out += ", ";
            out += '(';
            for (int r = 0; r < 4; ++r) {
                if (r) out += ", ";
                f(std::abs(M.m_xform[r][c]) < 1e-15 ? 0.0 : M.m_xform[r][c]);
            }
            out += ')';
        }
        out += " )\n";
        ind(d), out += "uniform token[] xformOpOrder = [\"xformOp:transform\"]\n";
    }

    // Writes node `ni` as a prim. `world`: model units; `walk`: whether this prim is drawn (not a prototype), so that the
    // expected read-back follows the instances; `looksPath`: where its materials are.
    void prim(int ni, int d, std::set<std::string>& siblings, const std::string& looksPath)
    {
        const XNode& n = B.nodes[size_t(ni)];
        std::string id = usdIdent(n.name);
        for (int k = 2; !siblings.insert(id).second; ++k) id = usdIdent(n.name) + "_" + std::to_string(k);
        const char* type = n.kind == K::Mesh || n.kind == K::Cage ? "Mesh" : n.kind == K::Curve ? "BasisCurves" : "Xform";
        ind(d);
        out += std::string("def ") + type + " " + usdString(id);
        std::vector<std::string> meta;
        if (n.kind == K::Instance) {
            ++instances;
            ++protoUses[n.proto];
            meta.push_back("instanceable = true");
            meta.push_back("prepend references = </SophicfireBlocks/" + usdIdent(B.protos[size_t(n.proto)].name) + "_" + std::to_string(n.proto) + ">");
        }
        if (n.material >= 0) meta.push_back("prepend apiSchemas = [\"MaterialBindingAPI\"]");
        if (!meta.empty()) {
            out += " (\n";
            for (const auto& m : meta) ind(d + 1), out += m + "\n";
            ind(d), out += ")";
        }
        out += "\n";
        ind(d), out += "{\n";
        if (n.material >= 0) {
            ind(d + 1);
            out += "rel material:binding = <" + looksPath + "/" + usdIdent(B.materials[size_t(n.material)].name) + ">\n";
            const Material& m = B.materials[size_t(n.material)];
            ind(d + 1), out += "color3f[] primvars:displayColor = [", p3(ON_3dPoint(m.r, m.g, m.b)), out += "] (\n";
            ind(d + 2), out += "interpolation = \"constant\"\n";
            ind(d + 1), out += ")\n";
            if (m.opacity < 1) {
                ind(d + 1), out += "float[] primvars:displayOpacity = [", f(m.opacity), out += "] (\n";
                ind(d + 2), out += "interpolation = \"constant\"\n";
                ind(d + 1), out += ")\n";
            }
        }
        if (n.kind == K::Instance && !n.xf.IsIdentity()) matrix(d + 1, n.xf);
        if (n.kind == K::Mesh) {
            // Card UVMAT: the points stay the export mesh's (welded); coordinates made here are numbered apart from them
            // (faceVarying with indices), so a seam doubles a coordinate and not a point.
            const auto uv = B.opt.textures ? exportMeshUvCached(n.geom, B.opt.quality, s) : nullptr;
            const auto plain = exportMeshCached(n.geom, B.opt.quality);
            const bool apart = uv && !uv->source.empty() && plain;
            const ON_Mesh* m = apart ? plain.get() : uv ? &uv->mesh : plain.get();  // points and normals
            const ON_Mesh* fm = uv ? &uv->mesh : m;                                 // faces (and coordinates)
            if (m) {
                std::vector<ON_3dPoint> pts(size_t(m->VertexCount()));
                for (int k = 0; k < m->VertexCount(); ++k) pts[size_t(k)] = ON_3dPoint(m->Vertex(k)) * s;
                std::vector<int> counts, idx, stIdx;
                for (int k = 0; k < fm->FaceCount(); ++k) {
                    const ON_MeshFace& fc = fm->m_F[k];
                    const int t[4] = {fc.vi[0], fc.vi[1], fc.vi[2], fc.vi[3]};  // corners in the mesh with coordinates
                    int v[4];
                    for (int q = 0; q < 4; ++q) v[q] = apart ? uv->source[size_t(t[q])] : t[q];
                    int c = fc.IsQuad() ? 4 : 3;
                    if (c == 4 && (v[0] == v[1] || v[1] == v[2] || v[2] == v[3] || v[3] == v[0] || v[0] == v[2] || v[1] == v[3])) {
                        // A quad with a repeated corner: its triangles as glTF writes them.
                        for (auto tr : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}})
                            if (v[tr[0]] != v[tr[1]] && v[tr[1]] != v[tr[2]] && v[tr[0]] != v[tr[2]]) {
                                counts.push_back(3);
                                for (int q : tr) idx.push_back(v[q]), stIdx.push_back(t[q]);
                            }
                        continue;
                    }
                    if (c == 3 && (v[0] == v[1] || v[1] == v[2] || v[0] == v[2])) continue;
                    counts.push_back(c);
                    idx.insert(idx.end(), v, v + c);
                    stIdx.insert(stIdx.end(), t, t + c);
                }
                extent(d + 1, pts);
                ints(d + 1, "int[] faceVertexCounts", counts);
                ints(d + 1, "int[] faceVertexIndices", idx);
                ind(d + 1), out += "normal3f[] normals = [";
                for (int k = 0; k < m->VertexCount(); ++k) {
                    if (k) out += ", ";
                    ON_3dVector nv = k < m->m_N.Count() ? ON_3dVector(m->m_N[k]) : ON_3dVector::ZAxis;
                    p3(ON_3dPoint(nv.x, nv.y, nv.z));
                }
                out += "] (\n";
                ind(d + 2), out += "interpolation = \"vertex\"\n";
                ind(d + 1), out += ")\n";
                points(d + 1, "point3f[] points", pts);
                if (B.opt.textures && fm->HasTextureCoordinates()) {
                    // "st", the image's origin at its lower left; made here: metres placed by the material's tile.
                    const bool placed = uvGenerated(*fm);
                    const UvPlacement place = placementOf(n.material >= 0 ? &B.materials[size_t(n.material)] : nullptr);
                    ind(d + 1), out += "texCoord2f[] primvars:st = [";
                    for (int k = 0; k < fm->VertexCount(); ++k) {
                        if (k) out += ", ";
                        ON_2dPoint c(fm->m_T[k].x, fm->m_T[k].y);
                        if (placed) c = placeUv(c, place);
                        out += '(', f(c.x), out += ", ", f(c.y), out += ')';
                    }
                    out += "] (\n";
                    ind(d + 2), out += apart ? "interpolation = \"faceVarying\"\n" : "interpolation = \"vertex\"\n";
                    ind(d + 1), out += ")\n";
                    if (apart) ints(d + 1, "int[] primvars:st:indices", stIdx);
                    ++uvMeshes;
                }
                ind(d + 1), out += "uniform token subdivisionScheme = \"none\"\n";
                ind(d + 1), out += "uniform bool doubleSided = 1\n";
            }
        } else if (n.kind == K::Cage) {
            const SubDCage c = cageOf(*ON_SubD::Cast(n.geom.get()));
            std::vector<ON_3dPoint> pts;
            for (const auto& p : c.points) pts.push_back(p * s);
            extent(d + 1, pts);
            ints(d + 1, "int[] faceVertexCounts", c.counts);
            ints(d + 1, "int[] faceVertexIndices", c.indices);
            if (!c.creases.empty()) {
                ints(d + 1, "int[] creaseIndices", c.creases);
                ints(d + 1, "int[] creaseLengths", std::vector<int>(c.creases.size() / 2, 2));
                ind(d + 1), out += "float[] creaseSharpnesses = [";
                for (size_t k = 0; k < c.creases.size() / 2; ++k) out += k ? ", 10" : "10";
                out += "]\n";
            }
            ind(d + 1), out += "token interpolateBoundary = \"edgeAndCorner\"\n";
            points(d + 1, "point3f[] points", pts);
            ind(d + 1), out += "uniform token subdivisionScheme = \"catmullClark\"\n";
        } else if (n.kind == K::Curve) {
            const auto* crv = ON_Curve::Cast(n.geom.get());
            std::vector<ON_3dPoint> pts;
            for (const auto& p : curvePoints(*crv)) pts.push_back(p * s);
            ON_BoundingBox b;
            for (const auto& p : pts) b.Set(p, true);
            const double w = std::max(0.0005, 0.002 * (b.IsValid() ? b.Diagonal().Length() : 1));
            extent(d + 1, pts);
            ints(d + 1, "int[] curveVertexCounts", {int(pts.size())});
            points(d + 1, "point3f[] points", pts);
            ind(d + 1), out += "uniform token type = \"linear\"\n";
            ind(d + 1), out += "float[] widths = [", f(w), out += "] (\n";
            ind(d + 2), out += "interpolation = \"constant\"\n";
            ind(d + 1), out += ")\n";
        }
        userProps(d + 1, n);
        if (ni == 0) looks(d + 1, rootLooks, "/Sophicfire/Looks");
        std::set<std::string> kids;
        if (ni == 0) kids.insert("Looks");
        if (n.kind != K::Instance)
            for (int k : n.kids) prim(k, d + 1, kids, looksPath);
        ind(d), out += "}\n";
    }

    // What a reader walking the drawn prims should find (instances followed into their prototypes), in walk order.
    void expect(int ni, const ON_Xform& world)
    {
        const XNode& n = B.nodes[size_t(ni)];
        ON_Xform w = n.kind == K::Instance ? world * n.xf : world;
        const ON_Xform sw = ON_Xform::DiagonalTransformation(s) * w;
        if (n.kind == K::Mesh) {
            if (auto m = exportMeshCached(n.geom, B.opt.quality)) {
                Expected e;
                e.name = n.name;
                m->GetTightBoundingBox(e.box, false, &sw);
                e.triangles = polygonTriangles(*m);
                ++meshNodes;
                triangles += e.triangles;
                expected.push_back(e);
            }
        } else if (n.kind == K::Cage) {
            const SubDCage c = cageOf(*ON_SubD::Cast(n.geom.get()));
            Expected e;
            e.name = n.name;
            for (auto p : c.points) p.Transform(sw), e.box.Set(p, true);
            for (int k : c.counts) e.triangles += k - 2;
            ++meshNodes;
            triangles += e.triangles;
            expected.push_back(e);
        }
        const std::vector<int>& kids = n.kind == K::Instance ? B.nodes[size_t(B.protos[size_t(n.proto)].root)].kids : n.kids;
        for (int k : kids) expect(k, w);
    }

    std::set<int> rootLooks;

    void header(const std::string& defaultPrim, const std::string& sourceUnits)
    {
        out += "#usda 1.0\n(\n";
        out += "    defaultPrim = \"" + defaultPrim + "\"\n";
        out += "    doc = \"Sophicfire USD writer (card 71A); source units " + sourceUnits + ", written in metres\"\n";
        out += "    metersPerUnit = 1\n";
        out += "    upAxis = \"Z\"\n";
        out += ")\n\n";
    }

    void write(const std::string& sourceUnits)
    {
        materialsUnder(0, rootLooks, true);
        // Instances' own bindings (by-parent members inherit them) are in the main tree too.
        header("Sophicfire", sourceUnits);
        std::set<std::string> top;
        prim(0, 0, top, "/Sophicfire/Looks");
        prototypes();
        expect(0, ON_Xform::IdentityTransformation);
        for (const auto& [p, uses] : protoUses) prototypesUsedTwice += uses > 1 ? 1 : 0;
    }

    // Card 71B: one object's own layer: defaultPrim "Object" holding its Looks and the object's prim (a root layer
    // references it; bindings inside the referenced prim are remapped with it), the blocks' prototypes beside it.
    void writeObject(int on, const std::string& sourceUnits)
    {
        std::set<int> used;
        materialsUnder(on, used, true);
        header("Object", sourceUnits);
        out += "def Xform \"Object\"\n{\n";
        looks(1, used, "/Object/Looks");
        std::set<std::string> kids{"Looks"};
        prim(on, 1, kids, "/Object/Looks");
        out += "}\n";
        prototypes();
        expect(on, ON_Xform::IdentityTransformation);
    }

    void prototypes()
    {
        if (!B.protos.empty()) {
            // The blocks' prototypes: class prims (not drawn themselves), referenced by the instanceable prims. Each
            // carries the materials its members use, so its bindings point inside it (references remap only those).
            out += "\nclass Scope \"SophicfireBlocks\"\n{\n";
            for (size_t p = 0; p < B.protos.size(); ++p) {
                const Proto& pr = B.protos[p];
                if (pr.root < 0) continue;
                const std::string id = usdIdent(pr.name) + "_" + std::to_string(p);
                const std::string path = "/SophicfireBlocks/" + id;
                out += "    def Xform " + usdString(id) + "\n    {\n";
                ind(2), out += "custom string userProperties:block = " + usdString(pr.name) + "\n";
                std::set<int> used;
                for (int k : B.nodes[size_t(pr.root)].kids) materialsUnder(k, used, true);
                looks(2, used, path + "/Looks");
                std::set<std::string> kids{"Looks"};
                for (int k : B.nodes[size_t(pr.root)].kids) prim(k, 2, kids, path + "/Looks");
                out += "    }\n";
            }
            out += "}\n";
        }
    }
};

// The materials an instance in the main tree binds live in /Sophicfire/Looks: those are found by materialsUnder from the
// root (instances' own materials included, their prototypes' not).

// ------------------------------------------------------------------------------------------------------------ usdz
std::uint32_t crc32(const std::string& d)
{
    static std::uint32_t table[256];
    static bool made = [] {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return true;
    }();
    (void)made;
    std::uint32_t c = 0xffffffffu;
    for (unsigned char b : d) c = table[(c ^ b) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

// A usdz: an uncompressed zip whose first file is the USD layer, each file's data starting at a multiple of 64 bytes
// from the start of the package (padding in the local header's extra field).
// Card UVMAT: more files after the layer (the materials' images), each (name in the package, its bytes).
std::string usdzPackage(const std::vector<std::pair<std::string, std::string>>& entries)
{
    std::string z;
    auto u16 = [&](std::uint16_t v) { z += char(v & 0xff), z += char(v >> 8); };
    auto u32 = [&](std::uint32_t v) { u16(std::uint16_t(v & 0xffff)), u16(std::uint16_t(v >> 16)); };
    const std::uint16_t date = (0 << 9) | (1 << 5) | 1;  // 1980-01-01
    std::vector<std::uint32_t> offsets, crcs;
    for (const auto& [name, data] : entries) {
        const std::uint32_t crc = crc32(data);
        offsets.push_back(std::uint32_t(z.size()));
        crcs.push_back(crc);
        const size_t pad = (64 - (z.size() + 30 + name.size() + 4) % 64) % 64;
        u32(0x04034b50), u16(20), u16(0), u16(0), u16(0), u16(date), u32(crc), u32(std::uint32_t(data.size())), u32(std::uint32_t(data.size()));
        u16(std::uint16_t(name.size())), u16(std::uint16_t(4 + pad));
        z += name;
        u16(0x1986), u16(std::uint16_t(pad));  // a padding extra field
        z.append(pad, '\0');
        z += data;
    }
    const std::uint32_t cd = std::uint32_t(z.size());
    for (size_t k = 0; k < entries.size(); ++k) {
        const auto& [name, data] = entries[k];
        u32(0x02014b50), u16(20), u16(20), u16(0), u16(0), u16(0), u16(date), u32(crcs[k]), u32(std::uint32_t(data.size())), u32(std::uint32_t(data.size()));
        u16(std::uint16_t(name.size())), u16(0), u16(0), u16(0), u16(0), u32(0), u32(offsets[k]);
        z += name;
    }
    const std::uint32_t cdSize = std::uint32_t(z.size()) - cd;
    u32(0x06054b50), u16(0), u16(0), u16(std::uint16_t(entries.size())), u16(std::uint16_t(entries.size())), u32(cdSize), u32(cd), u16(0);
    return z;
}

std::string sizeText(long long b)
{
    char buf[32];
    if (b < 1024) std::snprintf(buf, sizeof buf, "%lld bytes", b);
    else if (b < 1024 * 1024) std::snprintf(buf, sizeof buf, "%.1f KB", b / 1024.0);
    else std::snprintf(buf, sizeof buf, "%.1f MB", b / (1024.0 * 1024.0));
    return buf;
}

std::string boxText(const ON_BoundingBox& b)
{
    if (!b.IsValid()) return "(none)";
    char buf[160];
    std::snprintf(buf, sizeof buf, "(%.4g, %.4g, %.4g)-(%.4g, %.4g, %.4g)", b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
    return buf;
}

// Compares what was written with what was read back; at most a dozen lines.
void compare(const std::vector<Expected>& want, const std::vector<Expected>& got, std::vector<std::string>& diff)
{
    if (want.size() != got.size())
        diff.push_back("objects with a mesh: " + std::to_string(want.size()) + " written, " + std::to_string(got.size()) + " read back");
    long long tw = 0, tg = 0;
    for (const auto& e : want) tw += e.triangles;
    for (const auto& e : got) tg += e.triangles;
    if (tw != tg) diff.push_back("triangles: " + std::to_string(tw) + " written, " + std::to_string(tg) + " read back");
    ON_BoundingBox all;
    for (const auto& e : want) all.Union(e.box);
    const double tol = 1e-5 * std::max(1.0, all.IsValid() ? all.Diagonal().Length() : 1.0) + 1e-6;
    int shown = 0;
    for (size_t k = 0; k < std::min(want.size(), got.size()) && shown < 10; ++k) {
        const Expected &w = want[k], &g = got[k];
        if (w.name != g.name) {
            diff.push_back("object " + std::to_string(k + 1) + ": named \"" + w.name + "\", read back as \"" + g.name + "\"");
            ++shown;
            continue;
        }
        const bool boxOk = w.box.IsValid() == g.box.IsValid() &&
                           (!w.box.IsValid() || (w.box.m_min.DistanceTo(g.box.m_min) <= tol + 1e-6 * w.box.m_min.DistanceTo(ON_3dPoint::Origin) &&
                                                  w.box.m_max.DistanceTo(g.box.m_max) <= tol + 1e-6 * w.box.m_max.DistanceTo(ON_3dPoint::Origin)));
        if (!boxOk) {
            diff.push_back("\"" + w.name + "\": box " + boxText(w.box) + " m written, " + boxText(g.box) + " read back");
            ++shown;
        }
        if (w.triangles != g.triangles && shown < 10) {
            diff.push_back("\"" + w.name + "\": " + std::to_string(w.triangles) + " triangles written, " + std::to_string(g.triangles) + " read back");
            ++shown;
        }
    }
}

}  // namespace

SceneExportResult exportScene(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, const SceneExportOptions& opt)
{
    SceneExportResult r;
    const auto t0 = std::chrono::steady_clock::now();
    const auto fmt = sceneFormatOf(path);
    if (!fmt) {
        r.report = "ExportGltf writes .glb or .gltf, ExportUsd .usda or .usdz: give the file one of those endings.";
        return r;
    }
    if (ids.empty()) {
        r.report = "Nothing to export: no objects chosen.";
        return r;
    }
    const auto fsPath = std::filesystem::u8path(path);
    if (fsPath.has_parent_path() && !std::filesystem::is_directory(fsPath.parent_path())) {
        r.report = "There is no folder " + fsPath.parent_path().string() + ".";
        return r;
    }
    Builder b{doc, *fmt, opt};
    b.build(ids);
    r.objects = b.written;
    r.skipped = b.skipped;
    if (b.written == 0) {
        r.report = "Nothing to export: none of the " + std::to_string(ids.size()) +
                   (ids.size() == 1 ? " object is" : " objects are") + " a surface, polysurface, mesh, SubD or block" +
                   (b.usd() ? " (curves are written with Curves=Yes)." : ".");
        return r;
    }
    const double s = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    const std::string units = exportUnitsWord(doc);
    std::vector<Expected> expected;
    std::string why;
    if (!b.usd()) {
        GltfWriter w(b, s > 0 ? s : 1);
        if (!w.write(path, *fmt == SceneFormat::Glb, why, units)) {
            r.report = "Could not export: " + why;
            return r;
        }
        expected = w.expected;
        r.meshNodes = w.meshNodes;
        r.instances = w.instances;
        r.triangles = w.triangles;
        r.uvMeshes = w.uvMeshes;
        for (int u : w.meshUses) r.sharedMeshes += u > 1 ? 1 : 0;
        r.bytes = (long long)std::filesystem::file_size(fsPath);
        if (*fmt == SceneFormat::Gltf) {
            std::error_code ec;
            const auto binPath = fsPath.parent_path() / std::filesystem::u8path(fsPath.stem().string() + ".bin");
            r.bytes += (long long)std::filesystem::file_size(binPath, ec);
        }
    } else {
        UsdWriter w(b, s > 0 ? s : 1);
        // Card UVMAT: the images go into the package, or into a folder beside a .usda.
        w.imageFolder = *fmt == SceneFormat::Usdz ? std::string("textures") : usdIdent(fsPath.stem().string()) + "_textures";
        w.write(units);
        std::vector<std::pair<std::string, std::string>> imageBytes;  // name under the folder, bytes
        for (const auto& [name, from] : w.files) {
            std::string bytes;
            if (slurpFile(from, bytes)) imageBytes.push_back({name, std::move(bytes)});
            else b.note("image " + std::filesystem::u8path(from).filename().string() + ": the file could not be read"), b.imagesUsed.erase(from);
        }
        if (*fmt == SceneFormat::Usda && !imageBytes.empty()) {
            std::error_code ec;
            const auto folder = fsPath.parent_path() / std::filesystem::u8path(w.imageFolder);
            std::filesystem::create_directories(folder, ec);
            for (const auto& [name, bytes] : imageBytes) {
                std::ofstream im(folder / std::filesystem::u8path(name), std::ios::binary | std::ios::trunc);
                im.write(bytes.data(), std::streamsize(bytes.size()));
                if (!im) {
                    r.report = "Could not export: an image beside the file could not be written: " + name;
                    return r;
                }
            }
        }
        std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            r.report = "Could not export: the file could not be written: " + path;
            return r;
        }
        if (*fmt == SceneFormat::Usdz) {
            std::vector<std::pair<std::string, std::string>> entries{{usdIdent(fsPath.stem().string()) + ".usda", w.out}};
            for (auto& [name, bytes] : imageBytes) entries.push_back({w.imageFolder + "/" + name, std::move(bytes)});
            const std::string z = usdzPackage(entries);
            out.write(z.data(), std::streamsize(z.size()));
        } else
            out.write(w.out.data(), std::streamsize(w.out.size()));
        out.close();
        if (!out) {
            r.report = "Could not export: the file could not be written: " + path;
            return r;
        }
        expected = w.expected;
        r.meshNodes = w.meshNodes;
        r.instances = w.instances;
        r.triangles = w.triangles;
        r.uvMeshes = w.uvMeshes;
        r.sharedMeshes = w.prototypesUsedTwice;
        r.bytes = (long long)std::filesystem::file_size(fsPath);
    }
    const auto t1 = std::chrono::steady_clock::now();
    r.seconds = std::chrono::duration<double>(t1 - t0).count();
    r.ok = true;
    r.images = int(b.imagesUsed.size());  // card UVMAT
    // ---- read back and compare
    if (opt.check) {
        std::vector<Expected> got;
        if (!b.usd()) {
            r.checkedWith = "Sophicfire's glTF reader (39N)";
            std::vector<GltfMesh> back;
            std::string err;
            if (readGltf(path, back, &err))
                for (const auto& g : back) {
                    Expected e;
                    e.name = g.name;
                    e.box = g.mesh.BoundingBox();
                    e.triangles = g.mesh.FaceCount();
                    got.push_back(e);
                }
            else r.differences.push_back("read back: " + err);
            const GltfCheck c = checkGltf(path);
            for (size_t k = 0; k < c.problems.size() && k < 6; ++k) r.differences.push_back("glTF rule: " + c.problems[k]);
            // Card UVMAT: every image written is in the file read back.
            if (opt.textures && c.images != r.images) r.differences.push_back(std::to_string(r.images) + " images written, " + std::to_string(c.images) + " read back");
        } else {
            r.checkedWith = "Sophicfire's minimal .usda reader (71A)";
            UsdRead u;
            std::string err;
            if (readUsd(path, u, &err)) {
                for (const auto& g : u.gprims)
                    if (g.type == "Mesh") got.push_back({g.name, g.box, g.triangles});
                if (u.upAxis != "Z") r.differences.push_back("upAxis reads \"" + u.upAxis + "\", not Z");
                if (std::abs(u.metersPerUnit - 1) > 1e-12) r.differences.push_back("metersPerUnit reads " + num(u.metersPerUnit) + ", not 1");
                for (const auto& p : u.packageProblems) r.differences.push_back("usdz rule: " + p);
                // Card UVMAT: a pair of coordinates a point, and every image the materials name is there.
                for (const auto& g : u.gprims)
                    if (g.type == "Mesh" && !g.uvOk()) {
                        r.differences.push_back("\"" + g.name + "\": its texture coordinates do not fit its points and faces");
                        break;
                    }
                for (const auto& im : u.missingImages) r.differences.push_back("image " + im + " is named and not there");
                if (opt.textures && int(u.images.size()) != int(b.imagesUsed.size()))
                    r.differences.push_back(std::to_string(b.imagesUsed.size()) + " images written, " + std::to_string(u.images.size()) + " read back");
            } else
                r.differences.push_back("read back: " + err);
        }
        if (r.differences.empty() || got.size()) compare(expected, got, r.differences);
        r.checkSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
    }
    // ---- the report
    const char* kind = *fmt == SceneFormat::Glb ? "glTF binary" : *fmt == SceneFormat::Gltf ? "glTF with a .bin" : *fmt == SceneFormat::Usda ? "USD text" : "USDZ";
    char head[256];
    std::snprintf(head, sizeof head, " (%s, metres, %s): ", kind, b.usd() ? "Z up" : "Y up");
    r.report = "Exported " + std::to_string(r.objects) + (r.objects == 1 ? " object" : " objects") + " to " + path + head +
               std::to_string(r.meshNodes) + (r.meshNodes == 1 ? " mesh" : " meshes") + " placed";
    if (r.instances)
        r.report += " (" + std::to_string(r.instances) + (r.instances == 1 ? " block instance" : " block instances") +
                    (b.usd() ? ", instanceable" : ", sharing their meshes") + ")";
    r.report += ", " + std::to_string(r.triangles) + " triangles, " + sizeText(r.bytes);
    char t[64];
    std::snprintf(t, sizeof t, ", %.2f s.", r.seconds);
    r.report += t;
    if (b.usd() && opt.subdCage) r.report += " SubD as control cages (catmullClark).";
    // Card UVMAT
    r.images = int(b.imagesUsed.size());
    r.notes = b.notes;
    if (opt.textures && r.uvMeshes) {
        r.report += " Texture coordinates on " + std::to_string(r.uvMeshes) + (r.uvMeshes == 1 ? " mesh" : " meshes");
        if (r.images) r.report += ", " + std::to_string(r.images) + (r.images == 1 ? " image" : " images") + " written with it";
        r.report += ".";
    }
    if (!r.notes.empty()) {
        r.report += " Left out: ";
        for (size_t k = 0; k < r.notes.size() && k < 6; ++k) r.report += (k ? "; " : "") + r.notes[k];
        if (r.notes.size() > 6) r.report += "; and " + std::to_string(r.notes.size() - 6) + " more";
        r.report += ".";
    }
    if (opt.check) {
        if (r.differences.empty())
            r.report += " Read back with " + r.checkedWith + ": objects, boxes, triangles and names match.";
        else {
            r.report += " Read back with " + r.checkedWith + ": " + std::to_string(r.differences.size()) + " difference(s): ";
            for (size_t k = 0; k < r.differences.size() && k < 4; ++k) r.report += (k ? "; " : "") + r.differences[k];
            r.report += ".";
        }
    }
    if (r.skipped) {
        r.report += " Left out: " + std::to_string(r.skipped) + (r.skipped == 1 ? " object" : " objects");
        if (b.skippedCurves) r.report += b.usd() ? std::string(" (curves: Curves=Yes writes them)") : std::string(" (curves are written to USD only)");
        r.report += ".";
    }
    return r;
}

// ------------------------------------------------------------------------------------- card 71B: one object's own file
std::string exportUnitsWord(const Document& doc)
{
    switch (doc.units()) {
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    default: return "model units";
    }
}

std::string usdPrimName(const std::string& s) { return usdIdent(s); }
std::string usdQuoted(const std::string& s) { return usdString(s); }

std::vector<std::string> compareExported(const std::vector<ExportedGprim>& want, const std::vector<ExportedGprim>& got)
{
    std::vector<std::string> diff;
    compare(want, got, diff);
    return diff;
}

ObjectFile exportObjectFile(const Document& doc, ObjectId id, SceneFormat f, const SceneExportOptions& opt)
{
    ObjectFile r;
    if (f != SceneFormat::Usda && f != SceneFormat::Glb) {
        r.why = "an object's own file is .usda or .glb";
        return r;
    }
    const Object* o = doc.find(id);
    if (!o || !o->geometry) {
        r.why = "there is no object " + std::to_string(id);
        return r;
    }
    Builder b{doc, f, opt};
    b.build({id});
    if (b.objectNodes.empty()) {
        r.why = std::string("not written: a ") + Builder::kindWord(*o->geometry) + " (" +
                (f == SceneFormat::Glb ? "glTF takes surfaces, polysurfaces, meshes, SubD and blocks" : "USD takes surfaces, polysurfaces, meshes, SubD, blocks and, with Curves=Yes, curves") + ")";
        return r;
    }
    const int on = b.objectNodes.front();
    r.name = b.nodes[size_t(on)].name;
    const double sc = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    const double s = sc > 0 ? sc : 1;
    if (f == SceneFormat::Usda) {
        UsdWriter w(b, s);
        w.imageFolder = "../textures", w.nameByPath = true;  // card UVMAT
        w.writeObject(on, exportUnitsWord(doc));
        r.images = std::move(w.files);
        r.bytes = std::move(w.out);
        r.expected = std::move(w.expected);
        r.triangles = w.triangles;
    } else {
        GltfWriter w(b, s);
        w.top = on;
        if (!w.glbBytes(w.documentText(std::string(), true, exportUnitsWord(doc)), r.bytes, r.why)) return r;
        r.expected = std::move(w.expected);
        r.triangles = w.triangles;
    }
    r.ok = true;
    return r;
}

ExportMaterial exportMaterialOf(const Document& doc, const Object& o, const std::string& docFolder)
{
    ExportMaterial e;
    ON_Color c = o.color;
    if (c == ON_Color::UnsetColor) c = o.layer >= 0 && o.layer < int(doc.layers().size()) ? doc.layers()[size_t(o.layer)].color : ON_Color(200, 200, 200);
    Material m;
    if (c.Alpha() > 0 && c != ON_Color::UnsetColor) m.opacity = std::clamp(1.0 - c.Alpha() / 255.0, 0.0, 1.0);
    materialValues(m, o.userStrings);
    m.r = srgbToLinear(c.Red()), m.g = srgbToLinear(c.Green()), m.b = srgbToLinear(c.Blue());
    materialImages(m, o, docFolder, [&](const std::string& s) {
        if (std::find(e.notes.begin(), e.notes.end(), s) == e.notes.end()) e.notes.push_back(s);
    });
    e.r = c.Red() / 255.0, e.g = c.Green() / 255.0, e.b = c.Blue() / 255.0;
    if (m.r == 1 && m.g == 1 && m.b == 1) e.r = e.g = e.b = 1;  // a picture with colours of its own: on white
    // .mtl has no "image times colour" (a reader takes the image alone, or multiplies: both are met by a white Kd and the
    // colour in the image): a drawn pattern under a colour gets an image of its own for that colour.
    if (!m.patternOf.empty() && !(e.r == 1 && e.g == 1 && e.b == 1)) {
        if (const std::string tinted = matlib::patternFileTinted(m.patternOf, c.Red(), c.Green(), c.Blue()); !tinted.empty()) {
            m.map = tinted;
            e.r = e.g = e.b = 1;
            e.tintBaked = true;
        }
    }
    e.opacity = m.opacity, e.metallic = m.metallic, e.roughness = m.roughness;
    e.map = m.map, e.normalMap = m.normalMap, e.roughnessMap = m.roughnessMap, e.aoMap = m.aoMap;
    e.cutout = m.cutout;
    e.place = m.place;
    return e;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT2: see MaterialLibrary.h.
#include "core/MaterialLibrary.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>

namespace dn::matlib {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    return s;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", v);
    return b;
}

// The key's value in `us` (with or without the "material." prefix, any case of the first letter).
const std::string* value(const std::vector<std::pair<std::string, std::string>>& us, const std::string& field)
{
    for (const auto& [k, v] : us)
        if (lower(k) == "material." + lower(field)) return &v;
    for (const auto& [k, v] : us)
        if (lower(k) == lower(field)) return &v;
    return nullptr;
}

// Paths as UTF-8 both ways (C++20's u8string is char8_t).
std::filesystem::path fromUtf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const std::filesystem::path& p)
{
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
std::string genericUtf8(const std::filesystem::path& p)
{
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

void put(std::vector<std::pair<std::string, std::string>>& us, const std::string& key, const std::string& v)
{
    for (auto& kv : us)
        if (kv.first == key) {
            kv.second = v;
            return;
        }
    us.push_back({key, v});
}

}  // namespace

const std::vector<Preset>& presets()
{
    // Values as the render window's materials.js makes them (its glass tints written as the colour seen). Card THREE-MAT3:
    // 108 in 12 groups; the same ids in the same order as materials.js's presets (a core test compares them).
    static const std::vector<Preset> p = {
        {"clear glass", "Glass", "Clear glass", "#ffffff", 0, 0.02, 0.2, 1, false, ""},
        {"glass", "Glass", "Glass", "#f1f7f6", 0, 0.02, 0.25, 1, false, ""},
        {"low-iron glass", "Glass", "Low-iron glass", "#fbfdfd", 0, 0.01, 0.15, 1, false, ""},
        {"green glass", "Glass", "Low-E green glass", "#b9d6c4", 0, 0.02, 0.35, 1, false, ""},
        {"grey glass", "Glass", "Grey glass", "#8e9396", 0, 0.02, 0.5, 1, false, ""},
        {"bronze glass", "Glass", "Bronze glass", "#9c8166", 0, 0.02, 0.5, 1, false, ""},
        {"tinted glass", "Glass", "Tinted glass", "#89adb3", 0, 0.02, 0.45, 1, false, ""},
        {"reflective glass", "Glass", "Reflective glass", "#9fb1ba", 0.85, 0.04, 0.6, 1, false, ""},
        {"fritted glass", "Glass", "Fritted glass", "#f4f6f5", 0, 0.05, 0.3, 1, false, "dots"},
        {"frosted glass", "Glass", "Frosted glass", "#ffffff", 0, 0.45, 0.5, 1, false, ""},
        {"channel glass", "Glass", "U-profile channel glass", "#e2efe9", 0, 0.3, 0.45, 1, false, "stripes"},
        {"glass block", "Glass", "Glass block", "#dfeeee", 0, 0.15, 0.45, 1, false, "grid"},
        {"steel", "Metal", "Steel", "#c9ccd0", 1, 0.28, 1, 0, false, ""},
        {"brushed steel", "Metal", "Brushed steel", "#c9ccd0", 1, 0.4, 1, 0, false, "brushed"},
        {"polished metal", "Metal", "Polished metal", "#e3e4e6", 1, 0.06, 1, 0, false, ""},
        {"stainless steel", "Metal", "Stainless steel", "#d4d6d9", 1, 0.18, 1, 0, false, ""},
        {"brushed stainless steel", "Metal", "Brushed stainless steel", "#d4d6d9", 1, 0.36, 1, 0, false, "brushed"},
        {"mirror stainless steel", "Metal", "Mirror stainless steel", "#e6e8ea", 1, 0.02, 1, 0, false, ""},
        {"aluminium", "Metal", "Aluminium", "#d7dadd", 1, 0.32, 1, 0, false, ""},
        {"anodised aluminium", "Metal", "Anodised aluminium", "#c4c6c8", 1, 0.36, 1, 0, false, ""},
        {"black anodised aluminium", "Metal", "Black anodised aluminium", "#2b2c2e", 1, 0.38, 1, 0, false, ""},
        {"champagne anodised aluminium", "Metal", "Champagne anodised aluminium", "#c9b48e", 1, 0.34, 1, 0, false, ""},
        {"powder coat white", "Metal", "White powder coat", "#efefeb", 0, 0.45, 1, 0, false, ""},
        {"powder coat grey", "Metal", "Grey powder coat", "#5b5f64", 0, 0.45, 1, 0, false, ""},
        {"powder coat black", "Metal", "Black powder coat", "#1e1f21", 0, 0.45, 1, 0, false, ""},
        {"dark metal", "Metal", "Dark metal", "#3e4246", 0.8, 0.4, 1, 0, false, ""},
        {"corten steel", "Metal", "Corten (weathering steel)", "#8a4a2b", 0.25, 0.85, 1, 0, false, "noise"},
        {"zinc", "Metal", "Zinc", "#8e9499", 0.9, 0.5, 1, 0, false, "noise"},
        {"copper", "Metal", "Copper", "#d48a62", 1, 0.25, 1, 0, false, ""},
        {"copper patina", "Metal", "Copper patina", "#6fa58f", 0.15, 0.7, 1, 0, false, "noise"},
        {"bronze", "Metal", "Bronze", "#a8714a", 1, 0.35, 1, 0, false, ""},
        {"brass", "Metal", "Brass", "#d6b25e", 1, 0.22, 1, 0, false, ""},
        {"gold", "Metal", "Gold", "#f2c96b", 1, 0.15, 1, 0, false, ""},
        {"titanium", "Metal", "Titanium", "#9b9da1", 1, 0.3, 1, 0, false, ""},
        {"galvanised steel", "Metal", "Galvanised steel", "#aeb2b5", 0.9, 0.45, 1, 0, false, "speckle"},
        {"perforated metal", "Metal", "Perforated metal", "#c2c5c8", 1, 0.4, 1, 0, false, "holes"},
        {"expanded metal mesh", "Metal", "Expanded metal mesh", "#9ea1a4", 1, 0.45, 1, 0, false, "mesh"},
        {"corrugated metal", "Metal", "Corrugated metal", "#b9bdc1", 0.9, 0.4, 1, 0, false, "stripes"},
        {"concrete", "Concrete", "Concrete", "#c4bfb6", 0, 0.92, 1, 0, false, "noise"},
        {"smooth concrete", "Concrete", "Smooth concrete", "#cfcbc4", 0, 0.7, 1, 0, false, "noise"},
        {"board-formed concrete", "Concrete", "Board-formed concrete", "#bdb8af", 0, 0.85, 1, 0, false, "boards"},
        {"polished concrete", "Concrete", "Polished concrete floor", "#b8b5af", 0, 0.25, 1, 0, false, "speckle"},
        {"precast concrete", "Concrete", "Precast concrete", "#d8d4cc", 0, 0.75, 1, 0, false, "noise"},
        {"exposed aggregate concrete", "Concrete", "Exposed aggregate concrete", "#bcb2a3", 0, 0.9, 1, 0, false, "speckle"},
        {"grc", "Concrete", "GRC (glass-fibre concrete)", "#e6e2da", 0, 0.7, 1, 0, false, "noise"},
        {"stone", "Stone", "Stone", "#d9d2c4", 0, 0.65, 1, 0, false, "veins"},
        {"marble", "Stone", "Marble", "#f0ede8", 0, 0.18, 1, 0, false, "veins"},
        {"veined white marble", "Stone", "Veined white marble", "#f3f2ef", 0, 0.15, 1, 0, false, "veins"},
        {"travertine", "Stone", "Travertine", "#d8c9ac", 0, 0.6, 1, 0, false, "bands"},
        {"limestone", "Stone", "Limestone", "#e0d8c6", 0, 0.7, 1, 0, false, "noise"},
        {"light granite", "Stone", "Light granite", "#cbc7c2", 0, 0.45, 1, 0, false, "speckle"},
        {"dark granite", "Stone", "Dark granite", "#3e3d3e", 0, 0.3, 1, 0, false, "speckle"},
        {"slate", "Stone", "Slate", "#4b4f53", 0, 0.7, 1, 0, false, "bands"},
        {"terrazzo", "Stone", "Terrazzo", "#e4e0d8", 0, 0.3, 1, 0, false, "speckle"},
        {"basalt", "Stone", "Basalt", "#3a3a3c", 0, 0.8, 1, 0, false, "speckle"},
        {"wood", "Wood", "Wood", "#b07d4f", 0, 0.62, 1, 0, false, "wood"},
        {"oak", "Wood", "Oak", "#c49b6d", 0, 0.6, 1, 0, false, "wood"},
        {"walnut", "Wood", "Walnut", "#6b4a33", 0, 0.5, 1, 0, false, "wood"},
        {"larch", "Wood", "Larch", "#c8955c", 0, 0.7, 1, 0, false, "wood"},
        {"cedar", "Wood", "Cedar", "#b9774a", 0, 0.7, 1, 0, false, "wood"},
        {"charred timber", "Wood", "Charred timber", "#1d1b1a", 0, 0.9, 1, 0, false, "grid"},
        {"bamboo", "Wood", "Bamboo", "#d3b37b", 0, 0.55, 1, 0, false, "stripes"},
        {"plywood", "Wood", "Plywood", "#dcc296", 0, 0.65, 1, 0, false, "wood"},
        {"clt", "Wood", "CLT (cross-laminated timber)", "#ddc398", 0, 0.68, 1, 0, false, "boards"},
        {"teak decking", "Wood", "Teak decking", "#9a6a43", 0, 0.6, 1, 0, false, "boards"},
        {"brick", "Masonry & tile", "Brick", "#b0583a", 0, 0.88, 1, 0, false, "brick"},
        {"red brick", "Masonry & tile", "Red brick", "#a3482f", 0, 0.88, 1, 0, false, "brick"},
        {"white brick", "Masonry & tile", "White brick", "#e7e1d5", 0, 0.85, 1, 0, false, "brick"},
        {"grey brick", "Masonry & tile", "Grey brick", "#8d8a86", 0, 0.88, 1, 0, false, "brick"},
        {"dark brick", "Masonry & tile", "Dark brick", "#433a34", 0, 0.85, 1, 0, false, "brick"},
        {"clay tile", "Masonry & tile", "Terracotta floor tile", "#b8653f", 0, 0.75, 1, 0, false, "grid"},
        {"ceramic tile", "Masonry & tile", "Ceramic tile", "#ebe9e4", 0, 0.3, 1, 0, false, "grid"},
        {"glazed tile", "Masonry & tile", "Glazed tile", "#2f6f8f", 0, 0.08, 1, 0, false, "grid"},
        {"plaster", "Plaster & paint", "Plaster", "#ece9e2", 0, 0.85, 1, 0, false, ""},
        {"lime plaster", "Plaster & paint", "Lime plaster", "#e9e3d6", 0, 0.9, 1, 0, false, "noise"},
        {"stucco", "Plaster & paint", "Stucco", "#e4dccb", 0, 0.95, 1, 0, false, "speckle"},
        {"microcement", "Plaster & paint", "Microcement", "#c9c4bc", 0, 0.5, 1, 0, false, "noise"},
        {"matte paint", "Plaster & paint", "Matte paint", "#f2f1ee", 0, 0.9, 1, 0, false, ""},
        {"gloss paint", "Plaster & paint", "Gloss paint", "#f2f1ee", 0, 0.15, 1, 0, false, ""},
        {"roof", "Roofing", "Roof", "#5d6166", 0, 0.72, 1, 0, false, ""},
        {"clay roof tile", "Roofing", "Clay roof tile", "#a9532f", 0, 0.75, 1, 0, false, "rows"},
        {"standing seam metal", "Roofing", "Standing seam metal", "#7e8287", 0.8, 0.4, 1, 0, false, "stripes"},
        {"green roof", "Roofing", "Green roof", "#5b7a3a", 0, 0.95, 1, 0, false, "noise"},
        {"gravel roof", "Roofing", "Gravel roof", "#a39d93", 0, 0.95, 1, 0, false, "speckle"},
        {"slate roof", "Roofing", "Slate roof", "#44484c", 0, 0.65, 1, 0, false, "rows"},
        {"asphalt", "Ground & landscape", "Asphalt", "#3b3c3e", 0, 0.9, 1, 0, false, "speckle"},
        {"concrete pavers", "Ground & landscape", "Concrete pavers", "#b4afa6", 0, 0.85, 1, 0, false, "grid"},
        {"granite setts", "Ground & landscape", "Granite setts", "#78787b", 0, 0.75, 1, 0, false, "grid"},
        {"grass", "Ground & landscape", "Grass", "#5e8a3a", 0, 0.95, 1, 0, false, "noise"},
        {"gravel", "Ground & landscape", "Gravel", "#b3aa9a", 0, 0.95, 1, 0, false, "speckle"},
        {"sand", "Ground & landscape", "Sand", "#d9c8a1", 0, 0.95, 1, 0, false, "noise"},
        {"soil", "Ground & landscape", "Soil", "#5c4735", 0, 0.98, 1, 0, false, "noise"},
        {"snow", "Ground & landscape", "Snow", "#f4f6f8", 0, 0.6, 1, 0, false, "noise"},
        {"water", "Water", "Water", "#3f8a94", 0, 0.04, 0.6, 0.7, false, ""},
        {"pool water", "Water", "Pool water", "#4fb5c9", 0, 0.03, 0.6, 0.85, false, ""},
        {"sea water", "Water", "Sea water", "#2d5c6b", 0, 0.06, 0.8, 0.4, false, ""},
        {"plastic", "Plastics & membranes", "Plastic", "#eeeeee", 0, 0.35, 1, 0, false, ""},
        {"acrylic", "Plastics & membranes", "Acrylic", "#fbfdff", 0, 0.02, 0.3, 1, false, ""},
        {"twin-wall polycarbonate", "Plastics & membranes", "Twin-wall polycarbonate", "#eef2f2", 0, 0.3, 0.55, 1, false, "stripes"},
        {"etfe cushion", "Plastics & membranes", "ETFE cushion", "#eef6fa", 0, 0.08, 0.35, 1, false, ""},
        {"ptfe membrane", "Plastics & membranes", "PTFE membrane", "#f5f3ee", 0, 0.6, 0.6, 1, false, ""},
        {"rubber", "Plastics & membranes", "Rubber", "#26282a", 0, 0.95, 1, 0, false, ""},
        {"epdm", "Plastics & membranes", "EPDM membrane", "#202123", 0, 0.9, 1, 0, false, ""},
        {"light", "Light", "Light", "#fff4e0", 0, 0.5, 1, 0, true, ""},
        {"warm light", "Light", "Warm light", "#ffd9a0", 0, 0.5, 1, 0, true, ""},
        {"cool light", "Light", "Cool light", "#e4ecff", 0, 0.5, 1, 0, true, ""},
        {"led strip", "Light", "LED strip", "#ffffff", 0, 0.4, 1, 0, true, ""},
        {"neon", "Light", "Neon", "#ff4fa0", 0, 0.4, 1, 0, true, ""},
    };
    return p;
}

const std::vector<std::string>& groups()
{
    static const std::vector<std::string> g = {"Glass", "Metal", "Concrete", "Stone", "Wood", "Masonry & tile", "Plaster & paint",
                                               "Roofing", "Ground & landscape", "Water", "Plastics & membranes", "Light"};
    return g;
}

bool matchesSearch(const Preset& p, const std::string& query, const std::string& translated)
{
    const std::string hay = lower(std::string(p.id) + " " + p.name + " " + p.group) + " " + translated;
    std::string word;
    auto has = [&](const std::string& w) { return w.empty() || hay.find(w) != std::string::npos; };
    for (char c : lower(query) + " ") {
        if (c == ' ' || c == ',') {
            if (!has(word)) return false;
            word.clear();
        } else word += c;
    }
    return true;
}

const Preset* preset(const std::string& idOrName)
{
    const std::string want = lower(idOrName);
    for (const Preset& p : presets())
        if (want == p.id) return &p;
    return nullptr;
}

std::string hexOf(const ON_Color& c)
{
    char b[8];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

ON_Color colourOf(const std::string& hex)
{
    std::string s = hex;
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6) return ON_Color(160, 160, 160);
    const long v = std::strtol(s.c_str(), nullptr, 16);
    return ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
}

std::optional<Assigned> assigned(const Document& doc, const Object& o)
{
    const std::string* n = value(o.userStrings, "Name");
    if (!n || n->empty()) return std::nullopt;
    Assigned a;
    a.name = *n;
    if (const std::string* v = value(o.userStrings, "Metallic")) a.metallic = std::atof(v->c_str());
    if (const std::string* v = value(o.userStrings, "Roughness")) a.roughness = std::atof(v->c_str());
    if (const std::string* v = value(o.userStrings, "Opacity")) a.opacity = std::atof(v->c_str());
    a.colour = doc.displayColor(o);
    return a;
}

int assign(Document& doc, const std::vector<ObjectId>& ids, const Preset& p)
{
    const int n = assignValues(doc, ids, p.id, colourOf(p.colour), p.metallic, p.roughness, p.opacity);
    // Card THREE-TEX: with a colour image the colour stays white (the image is the colour).
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && value(o->userStrings, "Map")) doc.setObjectColor(id, ON_Color(255, 255, 255));
    return n;
}

int assignValues(Document& doc, const std::vector<ObjectId>& ids, const std::string& name, const ON_Color& colour, double metallic,
                 double roughness, double opacity)
{
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        auto us = o->userStrings;
        // The colour it had before its first material (or "layer"): Remove gives it back.
        if (!value(us, "Name")) put(us, kPrevious, o->color == ON_Color::UnsetColor ? std::string("layer") : hexOf(o->color));
        put(us, kName, name);
        put(us, kMetallic, num(std::clamp(metallic, 0.0, 1.0)));
        put(us, kRoughness, num(std::clamp(roughness, 0.0, 1.0)));
        put(us, kOpacity, num(std::clamp(opacity, 0.0, 1.0)));
        doc.setObjectColor(id, colour);
        doc.setObjectUserStrings(id, us);
        ++n;
    }
    return n;
}

std::string nearestPreset(double metallic, double roughness, double opacity)
{
    if (opacity < 0.7) return roughness > 0.3 ? "frosted glass" : "glass";
    if (metallic >= 0.5) return roughness < 0.12 ? "polished metal" : "steel";
    if (roughness < 0.4) return "plastic";
    return "plaster";
}

int remove(Document& doc, const std::vector<ObjectId>& ids)
{
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        auto us = o->userStrings;
        const auto was = us.size();
        if (const std::string* prev = value(us, "PreviousColour"))
            doc.setObjectColor(id, *prev == "layer" ? ON_Color(ON_Color::UnsetColor) : colourOf(*prev));
        us.erase(std::remove_if(us.begin(), us.end(), [](const auto& kv) { return lower(kv.first).rfind("material.", 0) == 0; }), us.end());
        if (us.size() == was) continue;
        doc.setObjectUserStrings(id, us);
        ++n;
    }
    return n;
}

int setValue(Document& doc, const std::vector<ObjectId>& ids, const std::string& key, double v)
{
    const std::string k = lower(key);
    const char* full = k == "metallic" ? kMetallic : k == "roughness" ? kRoughness : k == "opacity" ? kOpacity : nullptr;
    if (!full) return 0;
    v = std::clamp(v, 0.0, 1.0);
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !assigned(doc, *o)) continue;
        auto us = o->userStrings;
        put(us, full, num(v));
        doc.setObjectUserStrings(id, us);
        ++n;
    }
    return n;
}

int setColour(Document& doc, const std::vector<ObjectId>& ids, const ON_Color& c)
{
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !assigned(doc, *o)) continue;
        doc.setObjectColor(id, c);
        ++n;
    }
    return n;
}

std::vector<ObjectId> onLayer(const Document& doc, int layer)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (o.layer == layer) out.push_back(o.id);
    return out;
}

std::string summary(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::string s;
    bool first = true;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const auto a = assigned(doc, *o);
        const std::string here = a ? a->name : std::string("none");
        if (first) s = here, first = false;
        else if (here != s) return "mixed";
    }
    return s;
}

const std::vector<std::string>& textureKinds()
{
    static const std::vector<std::string> k = {"Map", "NormalMap", "RoughnessMap", "AoMap"};
    return k;
}

Textures textures(const Object& o)
{
    Textures t;
    auto get = [&](const char* f) { const std::string* v = value(o.userStrings, f); return v ? *v : std::string(); };
    t.map = get("Map");
    t.normalMap = get("NormalMap");
    t.roughnessMap = get("RoughnessMap");
    t.aoMap = get("AoMap");
    const std::string size = get("TileSize");
    if (!size.empty()) {
        char* end = nullptr;
        const double w = std::strtod(size.c_str(), &end);
        while (end && *end && (*end == ',' || *end == ' ' || *end == 'x' || *end == ';')) ++end;
        const double h = end && *end ? std::strtod(end, nullptr) : w;
        if (w > 0) t.tileW = w;
        if (h > 0) t.tileH = h;
    }
    const std::string rot = get("TileRotation");
    if (!rot.empty()) t.rotation = std::atof(rot.c_str());
    return t;
}

std::string relativeInside(const std::string& path, const std::string& folder)
{
    namespace fs = std::filesystem;
    if (path.empty() || folder.empty()) return {};
    std::error_code ec;
    const fs::path p = fs::weakly_canonical(fromUtf8(path), ec);
    const fs::path f = fs::weakly_canonical(fromUtf8(folder), ec);
    const fs::path rel = p.lexically_relative(f);
    const std::string r = genericUtf8(rel);  // the native string is wide on Windows
    if (rel.empty() || r.rfind("..", 0) == 0 || rel.is_absolute()) return {};
    return r;
}

int setTexture(Document& doc, const std::vector<ObjectId>& ids, const std::string& kind, const std::string& path, const std::string& docFolder)
{
    bool known = false;
    for (const auto& k : textureKinds()) known = known || k == kind;
    if (!known) return 0;
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (!path.empty() && !value(o->userStrings, "Name")) {
            const Preset* plaster = preset("plaster");
            assignValues(doc, {id}, plaster->id, doc.displayColor(*o), plaster->metallic, plaster->roughness, plaster->opacity);
            o = doc.find(id);
        }
        auto us = o->userStrings;
        const std::string key = std::string("material.") + kind, relKey = key + "Relative";
        if (path.empty()) {
            us.erase(std::remove_if(us.begin(), us.end(), [&](const auto& kv) { return kv.first == key || kv.first == relKey; }), us.end());
        } else {
            put(us, key, path);
            const std::string rel = relativeInside(path, docFolder);
            if (!rel.empty()) put(us, relKey, rel);
            else us.erase(std::remove_if(us.begin(), us.end(), [&](const auto& kv) { return kv.first == relKey; }), us.end());
            if (kind == "Map") doc.setObjectColor(id, ON_Color(255, 255, 255));
        }
        doc.setObjectUserStrings(id, us);
        ++n;
    }
    return n;
}

int setTile(Document& doc, const std::vector<ObjectId>& ids, double w, double h)
{
    if (!(w > 0) || !(h > 0)) return 0;
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !textures(*o).any()) continue;
        auto us = o->userStrings;
        put(us, "material.TileSize", num(w) + "," + num(h));
        doc.setObjectUserStrings(id, us);
        ++n;
    }
    return n;
}

int setTileRotation(Document& doc, const std::vector<ObjectId>& ids, double degrees)
{
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !textures(*o).any()) continue;
        auto us = o->userStrings;
        put(us, "material.TileRotation", num(degrees));
        doc.setObjectUserStrings(id, us);
        ++n;
    }
    return n;
}

std::vector<std::pair<std::string, std::string>> textureReferences(const Document& doc)
{
    std::vector<std::pair<std::string, std::string>> out;
    std::set<std::string> seen;
    for (const Object& o : doc.objects())
        for (const auto& kind : textureKinds()) {
            const std::string* v = value(o.userStrings, kind);
            if (!v || v->empty() || !seen.insert(*v).second) continue;
            const std::string* r = value(o.userStrings, kind + "Relative");
            out.push_back({*v, r ? *r : std::string()});
        }
    return out;
}

std::string resolveTexture(const std::string& stored, const std::string& relative, const std::string& docFolder)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    auto file = [&](const fs::path& p) { return fs::is_regular_file(p, ec) ? utf8(p.lexically_normal()) : std::string(); };  // one kind of slash on Windows
    const fs::path s = fromUtf8(stored);
    if (s.is_absolute()) {
        if (auto f = file(s); !f.empty()) return f;
    }
    if (docFolder.empty()) return {};
    const fs::path folder = fromUtf8(docFolder);
    if (!relative.empty())
        if (auto f = file(folder / fromUtf8(relative)); !f.empty()) return f;
    if (!s.is_absolute())
        if (auto f = file(folder / s); !f.empty()) return f;
    if (s.has_filename()) return file(folder / s.filename());
    return {};
}

int updateRelativePaths(Document& doc, const std::string& folder)
{
    std::vector<ObjectId> ids;
    for (const Object& o : doc.objects()) ids.push_back(o.id);
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        auto us = o->userStrings;
        bool changed = false;
        for (const auto& kind : textureKinds()) {
            const std::string* v = value(us, kind);
            const std::string relKey = std::string("material.") + kind + "Relative";
            const std::string rel = v ? relativeInside(*v, folder) : std::string();
            const std::string* had = value(us, kind + "Relative");
            if (!rel.empty() && (!had || *had != rel)) put(us, relKey, rel), changed = true;
            else if (rel.empty() && had) {
                us.erase(std::remove_if(us.begin(), us.end(), [&](const auto& kv) { return lower(kv.first) == lower(relKey); }), us.end());
                changed = true;
            }
        }
        if (changed && doc.setObjectUserStrings(id, us)) ++n;
    }
    return n;
}

std::string servedImage(const Document& doc, const std::string& docFolder, const std::string& sceneCode, const std::string& requested)
{
    namespace fs = std::filesystem;
    if (requested.empty()) return {};
    const std::string ext = lower(utf8(fromUtf8(requested).extension()));
    static const std::set<std::string> images = {".png", ".jpg", ".jpeg", ".webp", ".hdr", ".exr"};
    if (!images.count(ext)) return {};
    for (const auto& [stored, relative] : textureReferences(doc))
        if (requested == stored || (!relative.empty() && requested == relative)) return resolveTexture(stored, relative, docFolder);
    // Named in the scene code: between quotes of one kind.
    for (char q : {'\'', '"', '`'})
        if (sceneCode.find(q + requested + q) != std::string::npos) return resolveTexture(requested, std::string(), docFolder);
    return {};
}

std::vector<std::string> missingTextures(const Document& doc, const std::string& docFolder)
{
    std::vector<std::string> out;
    for (const auto& [stored, relative] : textureReferences(doc))
        if (resolveTexture(stored, relative, docFolder).empty()) out.push_back(stored);
    return out;
}

}  // namespace dn::matlib

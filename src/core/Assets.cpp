// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E: the asset library (Assets.h): records, the three sources, finding, placing, saving. Thumbnails and the ray
// test are in AssetThumbs.cpp.
#include "core/Assets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "core/Blocks.h"
#include "core/File3dm.h"
#include "core/FormStyle.h"
#include "core/NamedItems.h"
#include "core/SceneExport.h"
#include "core/arch/Placement.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/Subnet.h"
#include "core/Provenance.h"  // card PROV

namespace dn::assets {

namespace fs = std::filesystem;

namespace {

const std::map<std::string, std::string> kBuiltin = {
#include "core/AssetsData.inc"
};

std::vector<KindInfo>& kindTable()
{
    static std::vector<KindInfo> k = {
        {"object", "Object", "物体", "placed as plain objects, their bottom middle at the point, standing on the face below", "", false},
        {"block", "Block", "图块", "placed as an instance of its block (the block made once per document), standing on the face below", "", false},
        {"node_group", "Node group", "节点组", "becomes a subnet node in the node editor (drag it there; MCP place adds it)", "", false},
        {"style", "Style", "风格", "applied to the object below (FormStyle / ArchStyle with this style)", "", true},
        {"component", "Component", "构件", "placed on the face below by real lengths (on a wall: facade; on a roof: plan), its opening cut", "", true},
        {"material", "Material", "材质", "given to the object below: its colour, and material values its export turns into PBR", "", true},
        // Card 71F: a node graph saved as a tool (core/NodeTools.h).
        {"node_tool", "Node tool", "节点工具", "a command made from a node graph: placing it runs the command (on the object below, when it takes objects)", "", false},
        {"pose", "Pose", "姿势", "a figure's pose", "batch 70B", false},
        {"pattern", "Pattern piece", "版片", "a garment or shoe pattern piece", "batches 63 and 68", false},
    };
    return k;
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string slurp(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

bool spill(const fs::path& p, const std::string& text)
{
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << text;
    return bool(out);
}

std::uint64_t fnv(const std::string& s)
{
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

Json strings(const std::vector<std::string>& v)
{
    Json a = Json::array();
    for (const auto& s : v) a.push(Json::string(s));
    return a;
}

std::vector<std::string> stringsOf(const Json* v)
{
    std::vector<std::string> out;
    if (v && v->isArray())
        for (const Json& i : v->items)
            if (i.isString() && !i.s.empty()) out.push_back(i.s);
    return out;
}

// "#rrggbb" -> colour (black when it is not one).
ON_Color colourOf(const std::string& hex, ON_Color fallback = ON_Color(160, 160, 160))
{
    if (hex.size() != 7 || hex[0] != '#') return fallback;
    const unsigned long v = std::strtoul(hex.c_str() + 1, nullptr, 16);
    return ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
}

std::string hexOf(const ON_Color& c)
{
    char b[8];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

}  // namespace

// ---------------------------------------------------------------- kinds and records

const char* sourceName(Source s)
{
    switch (s) {
    case Source::User: return "user";
    case Source::Document: return "document";
    default: return "builtin";
    }
}

std::optional<Source> sourceNamed(const std::string& text)
{
    const std::string s = lower(text);
    if (s == "builtin" || s == "built-in" || s == "built_in" || s == "library" || s == "自带") return Source::Builtin;
    if (s == "user" || s == "mine" || s == "own" || s == "我的") return Source::User;
    if (s == "document" || s == "doc" || s == "本文档" || s == "文档") return Source::Document;
    return std::nullopt;
}

const std::vector<KindInfo>& kinds() { return kindTable(); }

const KindInfo* kind(const std::string& id)
{
    for (const KindInfo& k : kindTable())
        if (k.id == id) return &k;
    return nullptr;
}

void registerKind(const KindInfo& k)
{
    for (KindInfo& o : kindTable())
        if (o.id == k.id) {
            o = k;
            return;
        }
    kindTable().push_back(k);
}

std::string Asset::shownName(bool chinese) const
{
    if (chinese) return nameZh.empty() ? name : nameZh;
    return name.empty() ? nameZh : name;
}

bool readAsset(const std::string& text, Asset& out, std::string* why)
{
    std::string err;
    const auto v = json::parse(text, &err);
    if (!v || !v->isObject()) {
        if (why) *why = "not JSON (" + err + ")";
        return false;
    }
    if (v->str("format") != kFormat) {
        if (why) *why = std::string("not an asset record (\"format\" is not \"") + kFormat + "\")";
        return false;
    }
    if (v->num("version", 1) > 1) {
        if (why) *why = "an asset record of a newer version (" + num(v->num("version")) + ")";
        return false;
    }
    Asset a;
    a.kind = v->str("kind");
    a.id = v->str("id");
    a.name = v->str("name");
    a.nameZh = v->str("name_zh");
    if (a.kind.empty() || a.id.empty() || (a.name.empty() && a.nameZh.empty())) {
        if (why) *why = "an asset needs \"kind\", \"id\" and a name (\"name\" or \"name_zh\")";
        return false;
    }
    a.category = v->str("category");
    a.categoryZh = v->str("category_zh");
    a.tags = stringsOf(v->get("tags"));
    a.description = v->str("description");
    a.descriptionZh = v->str("description_zh");
    a.thumbnail = v->str("thumbnail");
    a.author = v->str("author");
    a.source = v->str("source");
    if (const Json* p = v->get("payload"); p && p->isObject()) a.payload = *p;
    out = std::move(a);
    return true;
}

std::string writeAsset(const Asset& a)
{
    Json o = Json::object();
    o.set("format", Json::string(kFormat));
    o.set("version", Json::number(1));
    o.set("kind", Json::string(a.kind));
    o.set("id", Json::string(a.id));
    o.set("name", Json::string(a.name));
    o.set("name_zh", Json::string(a.nameZh));
    o.set("category", Json::string(a.category));
    o.set("category_zh", Json::string(a.categoryZh));
    o.set("tags", strings(a.tags));
    o.set("description", Json::string(a.description));
    o.set("description_zh", Json::string(a.descriptionZh));
    o.set("thumbnail", Json::string(a.thumbnail));
    o.set("author", Json::string(a.author));
    o.set("source", Json::string(a.source));
    o.set("payload", a.payload.isObject() ? a.payload : Json::object());
    return json::write(o, 1);
}

std::string makeId(const std::string& name)
{
    std::string out;
    bool other = false;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 128 && std::isalnum(u)) out += char(std::tolower(u));
        else if (u < 128 && !out.empty() && out.back() != '-') out += '-';
        else if (u >= 128) other = true;
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    if (out.size() > 40) out.resize(40);
    if (other || out.empty()) {
        char b[12];
        std::snprintf(b, sizeof b, "%08x", unsigned(fnv(name) & 0xffffffffu));
        out += (out.empty() ? std::string("asset-") : std::string("-")) + b;
    }
    return out;
}

// ---------------------------------------------------------------- the library

const Asset* Library::find(const std::string& keyOrId) const
{
    for (const Asset& a : assets)
        if (a.key() == keyOrId) return &a;
    for (const Asset& a : assets)
        if (a.id == keyOrId) return &a;
    const std::string l = lower(keyOrId);
    for (const Asset& a : assets)
        if (lower(a.name) == l || a.nameZh == keyOrId) return &a;
    return nullptr;
}

std::vector<std::string> Library::categories(const std::string& k) const
{
    std::vector<std::string> out;
    for (const Asset& a : assets)
        if ((k.empty() || a.kind == k) && std::find(out.begin(), out.end(), a.category) == out.end()) out.push_back(a.category);
    return out;
}

const std::map<std::string, std::string>& builtinFiles() { return kBuiltin; }

namespace {

// The document's own: saved assets, block definitions, form and architecture styles.
void documentAssets(const Document& doc, Library& lib)
{
    for (const auto& [k, v] : doc.named().documentText) {
        if (k.rfind(kDocumentPrefix, 0) != 0 || v.empty()) continue;
        Asset a;
        std::string why;
        if (!readAsset(v, a, &why)) {
            lib.problems.push_back("document text " + k + ": " + why);
            continue;
        }
        a.origin = Source::Document;
        lib.assets.push_back(std::move(a));
    }
    for (const BlockDefinition& b : doc.blocks()) {
        if (b.name.empty() || b.members.empty()) continue;
        Asset a;
        a.kind = "block";
        a.id = "block-" + makeId(b.name);
        a.name = b.name;
        a.category = "This document's blocks";
        a.categoryZh = "本文档的图块";
        a.tags = {"block", "图块"};
        a.description = b.description.empty() ? "A block of this document (" + std::to_string(b.members.size()) + " objects)." : b.description;
        a.author = "this document";
        a.source = "the document's block table";
        a.payload.set("doc_block", Json::string(b.name));
        a.origin = Source::Document;
        lib.assets.push_back(std::move(a));
    }
    for (const auto& [prefix, library] : {std::pair<std::string, std::string>{"FormStyle.", "form"}, {"ArchStyle.", "arch"}}) {
        for (const auto& [k, v] : doc.named().documentText) {
            if (k.rfind(prefix, 0) != 0 || v.empty()) continue;
            const auto s = json::parse(v);
            if (!s || !s->isObject() || s->str("id").empty()) continue;
            const Json* about = s->get("about");
            Asset a;
            a.kind = "style";
            a.id = "style-" + s->str("id");
            a.name = about ? about->str("name", s->str("id")) : s->str("id");
            a.nameZh = about ? about->str("name_zh") : std::string();
            a.category = library == "form" ? "This document's form languages" : "This document's architecture styles";
            a.categoryZh = library == "form" ? "本文档的造型语言" : "本文档的建筑风格";
            a.tags = {"style", "风格", library};
            a.description = about ? about->str("summary") : std::string();
            a.descriptionZh = about ? about->str("summary_zh") : std::string();
            a.author = "this document";
            a.source = "the document's own " + std::string(library == "form" ? "form language" : "architecture style");
            a.payload.set("library", Json::string(library));
            a.payload.set("style", Json::string(s->str("id")));
            a.origin = Source::Document;
            lib.assets.push_back(std::move(a));
        }
    }
}

}  // namespace

Library load(const std::string& userFolder, const Document* doc)
{
    Library lib;
    for (const auto& [path, text] : kBuiltin) {
        if (path.size() < 5 || path.compare(path.size() - 5, 5, ".json") != 0) continue;
        Asset a;
        std::string why;
        if (!readAsset(text, a, &why)) {
            lib.problems.push_back("data/assets/" + path + ": " + why);
            continue;
        }
        a.origin = Source::Builtin;
        const size_t slash = path.rfind('/');
        a.folder = slash == std::string::npos ? std::string() : path.substr(0, slash);
        lib.assets.push_back(std::move(a));
    }
    if (!userFolder.empty()) {
        std::error_code ec;
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(fs::u8path(userFolder), ec))
            if (e.is_regular_file() && e.path().extension() == ".json") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        for (const fs::path& p : files) {
            Asset a;
            std::string why;
            if (!readAsset(slurp(p), a, &why)) {
                lib.problems.push_back(p.string() + ": " + why);
                continue;
            }
            a.origin = Source::User;
            a.folder = userFolder;
            lib.assets.push_back(std::move(a));
        }
    }
    if (doc) documentAssets(*doc, lib);
    return lib;
}

// ---------------------------------------------------------------- finding

namespace {

std::vector<std::string> words(const std::string& text)
{
    std::vector<std::string> out;
    std::string w;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == ',' || c == ';' || c == '\n') {
            if (!w.empty()) out.push_back(lower(w));
            w.clear();
        } else w += c;
    }
    if (!w.empty()) out.push_back(lower(w));
    // Chinese punctuation as spaces too: "，" "、" "。"
    std::vector<std::string> split;
    for (const std::string& x : out) {
        std::string rest = x;
        for (const char* p : {"，", "、", "。", "；"}) {
            size_t at;
            while ((at = rest.find(p)) != std::string::npos) rest.replace(at, std::char_traits<char>::length(p), " ");
        }
        std::string piece;
        for (char c : rest) {
            if (c == ' ') {
                if (!piece.empty()) split.push_back(piece);
                piece.clear();
            } else piece += c;
        }
        if (!piece.empty()) split.push_back(piece);
    }
    return split;
}

bool hasWide(const std::string& s)
{
    for (char c : s)
        if (static_cast<unsigned char>(c) >= 128) return true;
    return false;
}

// How well one word matches the asset (0: not at all).
double wordScore(const Asset& a, const std::string& w, std::string& why)
{
    const KindInfo* k = kind(a.kind);
    struct Field {
        std::string text;
        double whole, part;
        const char* name;
    };
    std::vector<Field> fields = {{lower(a.name), 10, 6, "name"},       {a.nameZh, 10, 6, "name"},          {lower(a.id), 8, 4, "id"},
                                 {lower(a.category), 4, 3, "category"}, {a.categoryZh, 4, 3, "category"},
                                 {k ? lower(k->name) : lower(a.kind), 3, 2, "kind"}, {k ? k->nameZh : std::string(), 3, 2, "kind"},
                                 {lower(a.description), 0, 1.5, "description"}, {a.descriptionZh, 0, 1.5, "description"}};
    for (const std::string& t : a.tags) fields.push_back({lower(t), 6, 4, "tag"});
    double best = 0;
    for (const Field& f : fields) {
        if (f.text.empty()) continue;
        double s = 0;
        if (f.text == w && f.whole > 0) s = f.whole;
        else if (f.text.find(w) != std::string::npos) s = f.part;
        // A Chinese word holding the field ("木头长凳" holds the tag "长凳"): a weaker match.
        // Two characters at least, so "松树" does not take every asset tagged "树".
        else if (hasWide(w) && hasWide(f.text) && w.find(f.text) != std::string::npos && f.text.size() >= 6) s = f.part * 0.6;
        if (s > best) {
            best = s;
            why = std::string(f.name) + (std::string(f.name) == "tag" ? " " + f.text : std::string());
        }
    }
    return best;
}

}  // namespace

std::vector<Hit> search(const Library& lib, const std::string& text, const std::string& kindFilter, const std::string& sourceFilter)
{
    const std::vector<std::string> ws = words(text);
    const auto src = sourceFilter.empty() ? std::nullopt : sourceNamed(sourceFilter);
    std::vector<Hit> out;
    for (const Asset& a : lib.assets) {
        if (!kindFilter.empty() && a.kind != kindFilter) continue;
        if (src && a.origin != *src) continue;
        Hit h{&a, ws.empty() ? 1.0 : 0.0, {}};
        bool all = true;
        for (const std::string& w : ws) {
            std::string why;
            const double s = wordScore(a, w, why);
            if (s <= 0) {
                all = false;
                break;
            }
            if (h.why.empty()) h.why = why;
            h.score += s;
        }
        if (all) out.push_back(h);
    }
    std::stable_sort(out.begin(), out.end(), [](const Hit& x, const Hit& y) { return x.score > y.score; });
    return out;
}

// ---------------------------------------------------------------- the objects an object or block asset holds

namespace {

struct Piece {
    std::shared_ptr<ON_Geometry> geometry;
    std::string name;
    ON_Color colour = ON_Color::UnsetColor;
    std::vector<std::pair<std::string, std::string>> userStrings;
};

// One recipe item: {"box": [x0, y0, z0, x1, y1, z1]} | {"cylinder": [cx, cy, z0, radius, height]} |
// {"sphere": [cx, cy, cz, radius]} | {"cone": [cx, cy, z0, radius, height]} (mm), "colour", "name".
std::shared_ptr<ON_Geometry> recipeGeometry(const Json& item, double s)
{
    auto arr = [&](const char* k, size_t n, std::vector<double>& v) {
        const Json* a = item.get(k);
        if (!a || !a->isArray() || a->items.size() != n) return false;
        v.clear();
        for (const Json& x : a->items) v.push_back(x.n * s);
        return true;
    };
    std::vector<double> v;
    if (arr("box", 6, v)) {
        ON_3dPoint c[8] = {ON_3dPoint(v[0], v[1], v[2]), ON_3dPoint(v[3], v[1], v[2]), ON_3dPoint(v[3], v[4], v[2]), ON_3dPoint(v[0], v[4], v[2]),
                           ON_3dPoint(v[0], v[1], v[5]), ON_3dPoint(v[3], v[1], v[5]), ON_3dPoint(v[3], v[4], v[5]), ON_3dPoint(v[0], v[4], v[5])};
        return std::shared_ptr<ON_Geometry>(ON_BrepBox(c));
    }
    if (arr("cylinder", 5, v)) {
        ON_Circle circle(ON_Plane(ON_3dPoint(v[0], v[1], v[2]), ON_3dVector::ZAxis), v[3]);
        return std::shared_ptr<ON_Geometry>(ON_BrepCylinder(ON_Cylinder(circle, v[4]), true, true));
    }
    if (arr("sphere", 4, v)) return std::shared_ptr<ON_Geometry>(ON_BrepSphere(ON_Sphere(ON_3dPoint(v[0], v[1], v[2]), v[3])));
    if (arr("cone", 5, v)) {
        // The apex up: the cone's plane at the apex, pointing down.
        ON_Plane pl(ON_3dPoint(v[0], v[1], v[2] + v[4]), -ON_3dVector::ZAxis);
        return std::shared_ptr<ON_Geometry>(ON_BrepCone(ON_Cone(pl, v[4], v[3]), true));
    }
    return nullptr;
}

double mmScale(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()); }

// The pieces an object or block asset holds, in `doc`'s units. Empty and `why` when it holds none.
std::vector<Piece> piecesOf(const Document& doc, const Asset& a, std::string& why)
{
    std::vector<Piece> out;
    const Json& p = a.payload;
    if (const Json* r = p.get("recipe"); r && r->isArray()) {
        const std::string u = p.str("units", "mm");
        const ON::LengthUnitSystem from = u == "m" ? ON::LengthUnitSystem::Meters : u == "cm" ? ON::LengthUnitSystem::Centimeters
                                                                              : ON::LengthUnitSystem::Millimeters;
        const double s = ON::UnitScale(from, doc.units());
        for (const Json& item : r->items) {
            Piece pc;
            pc.geometry = recipeGeometry(item, s);
            if (!pc.geometry) continue;
            pc.name = item.str("name");
            if (const std::string c = item.str("colour"); !c.empty()) pc.colour = colourOf(c);
            out.push_back(std::move(pc));
        }
        if (out.empty()) why = "its recipe makes nothing";
        return out;
    }
    if (const std::string file = p.str("file"); !file.empty() && a.origin == Source::User) {
        Document src;
        std::string err;
        const fs::path path = fs::u8path(a.folder) / fs::u8path(file);
        if (!read3dm(src, path.string(), &err)) {
            why = "its file " + path.string() + " cannot be read (" + err + ")";
            return out;
        }
        const double s = ON::UnitScale(src.units(), doc.units());
        const ON_Xform xs = ON_Xform::DiagonalTransformation(s);
        for (const Object& o : src.objects()) {
            if (!o.geometry) continue;
            Piece pc;
            pc.geometry.reset(o.geometry->Duplicate());
            if (!pc.geometry) continue;
            if (s != 1) pc.geometry->Transform(xs);
            pc.name = o.name;
            pc.colour = src.displayColor(o);
            pc.userStrings = o.userStrings;
            out.push_back(std::move(pc));
        }
        if (out.empty()) why = "its file holds no objects";
        return out;
    }
    if (const Json* ids = p.get("objects"); ids && ids->isArray()) {
        for (const Json& u : ids->items) {
            const ON_UUID id = ON_UuidFromString(u.s.c_str());
            if (ON_UuidIsNil(id)) continue;
            const Object* o = doc.findUuid(id);
            if (!o || !o->geometry) continue;
            Piece pc;
            pc.geometry.reset(o->geometry->Duplicate());
            if (!pc.geometry) continue;
            pc.name = o->name;
            pc.colour = doc.displayColor(*o);
            pc.userStrings = o->userStrings;
            out.push_back(std::move(pc));
        }
        if (out.empty()) why = "the objects it names are no longer in the document";
        return out;
    }
    why = "it holds no objects (payload recipe, file or objects)";
    return out;
}

ON_BoundingBox boxOf(const std::vector<Piece>& ps)
{
    ON_BoundingBox b;
    for (const Piece& p : ps) b.Union(p.geometry->BoundingBox());
    return b;
}

// Bottom middle to the origin, then up turned to `normal`, then to `point`.
ON_Xform seatXform(const ON_BoundingBox& box, const Spot& at)
{
    const ON_3dPoint base(0.5 * (box.m_min.x + box.m_max.x), 0.5 * (box.m_min.y + box.m_max.y), box.m_min.z);
    ON_Xform toOrigin = ON_Xform::TranslationTransformation(-ON_3dVector(base));
    ON_Xform turn = ON_Xform::IdentityTransformation;
    ON_3dVector n = at.normal;
    if (n.Unitize() && ON_3dVector::ZAxis * n < 1 - 1e-9) {
        if (ON_3dVector::ZAxis * n < -1 + 1e-9) turn.Rotation(ON_PI, ON_3dVector::XAxis, ON_3dPoint::Origin);
        else turn.Rotation(ON_3dVector::ZAxis, n, ON_3dPoint::Origin);
    }
    const ON_Xform toPoint = ON_Xform::TranslationTransformation(ON_3dVector(at.point));
    return toPoint * turn * toOrigin;
}

}  // namespace

// ---------------------------------------------------------------- placing

std::string nodeGroupText(const Asset& a)
{
    if (a.kind != "node_group") return {};
    if (const Json* n = a.payload.get("node"); n && n->isObject()) return json::write(*n, 1);
    if (const std::string file = a.payload.str("file"); !file.empty()) {
        if (a.origin == Source::Builtin) {
            const auto it = kBuiltin.find(a.folder.empty() ? file : a.folder + "/" + file);
            return it == kBuiltin.end() ? std::string() : it->second;
        }
        if (a.origin == Source::User) return slurp(fs::u8path(a.folder) / fs::u8path(file));
    }
    return {};
}

std::uint64_t addNodeGroup(dn::nodes::Graph& g, const Asset& a, double x, double y, std::string* why)
{
    namespace dnn = dn::nodes;
    const std::string text = nodeGroupText(a);
    dnn::SubnetAsset s;
    if (text.empty() || !dnn::readAssetFile(text, s, why)) {
        if (why && why->empty()) *why = "the asset holds no node group";
        if (text.empty() && why) *why = "the asset holds no node group";
        return 0;
    }
    dnn::Graph inner;
    if (!dnn::readGraph(s.graph, inner, why)) return 0;
    const dnn::NodeId id = g.add(dnn::kSubnetKind, x, y);
    if (!id) {
        if (why) *why = "no subnet node could be added";
        return 0;
    }
    g.setProp(id, "name", a.shownName(false).empty() ? s.name : a.name, false);
    g.setProp(id, "asset.library", a.key(), false);
    dnn::setInnerGraph(g, id, inner, true);
    return id;
}

Placed place(Document& doc, const Asset& a, const Spot& at, const Library*)
{
    Placed r;
    const KindInfo* k = kind(a.kind);
    if (!k) return r.why = "assets of kind \"" + a.kind + "\" cannot be placed by this version (it does not know the kind)", r;
    if (!k->waitsFor.empty()) return r.why = k->name + " assets come with " + k->waitsFor + "; none can be placed yet", r;
    if (!at.point.IsValid()) return r.why = "no point to place it at", r;
    if (k->needsFace && !at.host) return r.why = std::string("a ") + lower(k->name) + " goes onto an object: give a point on a face (or drop it onto one)", r;
    const std::string label = a.shownName(false);

    if (a.kind == "node_group") {
        r.nodeAsset = nodeGroupText(a);
        if (r.nodeAsset.empty()) return r.why = "the asset holds no node group", r;
        r.ok = true;
        r.said = "Node group " + label + " for the node editor.";
        return r;
    }
    if (a.kind == "material") {
        const Object* host = doc.find(at.host);
        if (!host) return r.why = "the object to give it to is gone", r;
        const ON_Color c = colourOf(a.payload.str("colour", "#a0a0a0"));
        doc.setObjectColor(host->id, c);
        auto us = host->userStrings;
        auto put = [&](const std::string& key, const std::string& value) {
            for (auto& kv : us)
                if (kv.first == key) {
                    kv.second = value;
                    return;
                }
            us.push_back({key, value});
        };
        put("material.Name", label);
        for (const char* f : {"metallic", "roughness", "opacity"})
            if (const Json* v = a.payload.get(f); v && v->isNumber()) {
                std::string key = std::string("material.") + char(std::toupper(static_cast<unsigned char>(f[0]))) + (f + 1);
                put(key, num(v->n));
            }
        doc.setObjectUserStrings(host->id, us);
        r.ok = true;
        r.ids = {host->id};
        r.host = host->id;
        r.said = "Material " + label + " given to object " + std::to_string(host->id) + " (colour " + hexOf(c) + ").";
        return r;
    }
    if (a.kind == "node_tool") {  // card 71F: the window runs the command (the object below selected first)
        const Json* t = a.payload.get("tool");
        const std::string command = t ? t->str("command") : std::string();
        if (command.empty()) return r.why = "the asset holds no node tool", r;
        r.ok = true;
        r.host = at.host;
        if (at.host) r.ids = {at.host};
        r.command = command;
        r.said = "Node tool " + label + ": runs " + command + (at.host ? " on object " + std::to_string(at.host) : std::string()) + ".";
        return r;
    }
    if (a.kind == "style") {
        const std::string library = a.payload.str("library", "form"), style = a.payload.str("style");
        if (style.empty()) return r.why = "the style asset names no style", r;
        std::string command;
        if (library == "form") command = "FormStyle";
        else if (library == "arch") command = "ArchStyle";
        else return r.why = "styles of the library \"" + library + "\" cannot be applied by this version", r;
        r.ok = true;
        r.host = at.host;
        r.ids = {at.host};
        r.command = command + " Style=" + style;
        r.said = "Style " + label + ": " + r.command + " on object " + std::to_string(at.host) + ".";
        return r;
    }
    if (a.kind == "component") {
        const std::string type = a.payload.str("type");
        if (type.empty()) return r.why = "the component asset names no component type", r;
        place::Request q;
        q.type = type;
        q.host = at.host;
        ON_3dVector n = at.normal;
        n.Unitize();
        q.at.mode = std::abs(n.z) > 0.7 ? place::Mode::Plan : place::Mode::Facade;
        q.near = at.point;
        if (const Json* s = a.payload.get("sizes"); s && s->isObject()) {
            const double mm = mmScale(doc);
            for (const auto& [key, v] : s->fields)
                q.sizes.set(key, v.isNumber() ? Json::number(v.n * mm) : v);
        }
        const place::Result res = place::place(doc, q);
        if (!res.ok) return r.why = res.why + (res.nearest.empty() ? std::string() : " (nearest that fits: " + res.nearest + ")"), r;
        r.ok = true;
        r.ids = {res.id};
        r.host = at.host;
        r.said = "Component " + label + " placed on object " + std::to_string(at.host) + (res.said.empty() ? "." : ": " + res.said);
        return r;
    }
    if (a.kind == "object" || a.kind == "block") {
        // A block of this document: an instance of it.
        if (const std::string docBlock = a.payload.str("doc_block"); !docBlock.empty()) {
            const BlockDefinition* b = doc.blockNamed(docBlock);
            if (!b) return r.why = "the block \"" + docBlock + "\" is no longer in the document", r;
            ON_BoundingBox box = blockBox(doc, b->id, ON_Xform::IdentityTransformation);
            if (!box.IsValid()) box = ON_BoundingBox(ON_3dPoint::Origin, ON_3dPoint::Origin);
            const ObjectId id = addInstance(doc, b->id, seatXform(box, at));
            if (!id) return r.why = "the instance could not be added", r;
            r.ok = true;
            r.ids = {id};
            r.host = at.host;
            r.said = "Block " + docBlock + " placed (instance " + std::to_string(id) + ").";
            return r;
        }
        std::string why;
        std::vector<Piece> ps = piecesOf(doc, a, why);
        if (ps.empty()) return r.why = why, r;
        const ON_BoundingBox box = boxOf(ps);
        const ON_Xform xf = seatXform(box, at);
        if (a.kind == "block") {
            std::string bname = a.payload.str("block", label);
            const BlockDefinition* b = doc.blockNamed(bname);
            ON_UUID bid = b ? b->id : ON_nil_uuid;
            if (!b) {
                // The block's members with its bottom middle at the base point (the origin).
                Document src;
                src.setUnits(doc.units());
                const ON_3dPoint base(0.5 * (box.m_min.x + box.m_max.x), 0.5 * (box.m_min.y + box.m_max.y), box.m_min.z);
                const ON_Xform toOrigin = ON_Xform::TranslationTransformation(-ON_3dVector(base));
                for (Piece& p : ps) {
                    p.geometry->Transform(toOrigin);
                    const ObjectId id = src.add(*p.geometry);
                    if (!p.name.empty()) src.setObjectName(id, p.name);
                    if (p.colour != ON_Color::UnsetColor) src.setObjectColor(id, p.colour);
                    if (!p.userStrings.empty()) src.setObjectUserStrings(id, p.userStrings);
                }
                bid = blockFromDocument(doc, src, uniqueBlockName(doc, bname));
                if (ON_UuidIsNil(bid)) return r.why = "the block could not be made", r;
                if (const BlockDefinition* made = doc.block(bid)) bname = made->name;
            }
            const ON_BoundingBox bb = blockBox(doc, bid, ON_Xform::IdentityTransformation);
            const ObjectId id = addInstance(doc, bid, seatXform(bb.IsValid() ? bb : ON_BoundingBox(ON_3dPoint::Origin, ON_3dPoint::Origin), at));
            if (!id) return r.why = "the instance could not be added", r;
            r.ok = true;
            r.ids = {id};
            r.host = at.host;
            r.said = "Block " + bname + " placed (instance " + std::to_string(id) + ")" + (at.host ? " on object " + std::to_string(at.host) : std::string()) + ".";
            return r;
        }
        for (Piece& p : ps) {
            p.geometry->Transform(xf);
            const ObjectId id = doc.add(*p.geometry);
            if (!id) continue;
            if (!p.name.empty()) doc.setObjectName(id, p.name);
            if (p.colour != ON_Color::UnsetColor) doc.setObjectColor(id, p.colour);
            if (!p.userStrings.empty()) doc.setObjectUserStrings(id, p.userStrings);
            r.ids.push_back(id);
        }
        if (r.ids.empty()) return r.why = "none of its objects could be added", r;
        r.ok = true;
        r.host = at.host;
        r.said = label + ": " + std::to_string(r.ids.size()) + " object" + (r.ids.size() == 1 ? "" : "s") + " placed" +
                 (at.host ? " on object " + std::to_string(at.host) : std::string()) + ".";
        return r;
    }
    return r.why = "assets of kind \"" + a.kind + "\" cannot be placed", r;
}

// ---------------------------------------------------------------- saving

std::optional<Asset> save(Document& doc, const SaveRequest& q, const std::string& userFolder, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<Asset> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (q.name.empty() && q.nameZh.empty()) return fail("give the asset a name");
    if (!kind(q.kind)) return fail("unknown kind \"" + q.kind + "\" (object, block, node_group, style, component, material)");
    if (!kind(q.kind)->waitsFor.empty()) return fail(kind(q.kind)->name + " assets come with " + kind(q.kind)->waitsFor);
    if (!q.toDocument && userFolder.empty()) return fail("no folder for your own assets");
    Asset a;
    a.kind = q.kind;
    a.name = q.name;
    a.nameZh = q.nameZh;
    a.category = q.category.empty() ? std::string("Mine") : q.category;
    a.categoryZh = q.categoryZh.empty() && q.category.empty() ? std::string("我的") : q.categoryZh;
    a.tags = q.tags;
    a.description = q.description;
    a.descriptionZh = q.descriptionZh;
    a.author = q.author.empty() ? std::string("me") : q.author;
    a.origin = q.toDocument ? Source::Document : Source::User;
    a.folder = q.toDocument ? std::string() : userFolder;
    // An id no other asset of that place has.
    const Library have = load(q.toDocument ? std::string() : userFolder, q.toDocument ? &doc : nullptr);
    const std::string base = makeId(q.name.empty() ? q.nameZh : q.name);
    a.id = base;
    for (int n = 2;; ++n) {
        bool taken = false;
        for (const Asset& o : have.assets)
            if (o.origin == a.origin && o.id == a.id) taken = true;
        if (!taken) break;
        a.id = base + "-" + std::to_string(n);
    }

    std::vector<const Object*> objs;
    for (ObjectId id : q.ids)
        if (const Object* o = doc.find(id); o && o->geometry) objs.push_back(o);
    if (a.kind == "object" || a.kind == "block") {
        if (objs.empty()) return fail("select the objects to save as the asset");
        if (q.toDocument) {
            Json ids = Json::array();
            for (const Object* o : objs) {
                char u[48];
                ON_UuidToString(o->uuid, u);
                ids.push(Json::string(u));
            }
            a.payload.set("objects", ids);
        } else {
            Document copy;
            copy.setUnits(doc.units());
            ON_BoundingBox box;
            for (const Object* o : objs) box.Union(o->geometry->BoundingBox());
            const ON_3dPoint base3(0.5 * (box.m_min.x + box.m_max.x), 0.5 * (box.m_min.y + box.m_max.y), box.m_min.z);
            const ON_Xform toOrigin = ON_Xform::TranslationTransformation(-ON_3dVector(base3));
            for (const Object* o : objs) {
                std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
                if (!g) continue;
                g->Transform(toOrigin);
                const ObjectId id = copy.add(*g);
                if (!o->name.empty()) copy.setObjectName(id, o->name);
                copy.setObjectColor(id, doc.displayColor(*o));
                if (!o->userStrings.empty()) copy.setObjectUserStrings(id, o->userStrings);
            }
            std::error_code ec;
            fs::create_directories(fs::u8path(userFolder), ec);
            const fs::path file = fs::u8path(userFolder) / fs::u8path(a.id + ".3dm");
            std::string err;
            if (!write3dm(copy, file.string(), &err)) return fail("could not write " + file.string() + " (" + err + ")");
            a.payload.set("file", Json::string(a.id + ".3dm"));
        }
        if (a.kind == "block") a.payload.set("block", Json::string(q.name.empty() ? q.nameZh : q.name));
    } else if (a.kind == "material") {
        if (objs.empty() && !q.payload.isObject()) return fail("select an object whose colour the material takes");
        if (q.payload.isObject() && q.payload.get("colour")) a.payload = q.payload;
        else {
            const Object* o = objs.front();
            a.payload.set("colour", Json::string(hexOf(doc.displayColor(*o))));
            for (const auto& [k, v] : o->userStrings)
                for (const char* f : {"Metallic", "Roughness", "Opacity"})
                    if (k == std::string("material.") + f || k == f) {
                        std::string lowerKey = f;
                        lowerKey[0] = char(std::tolower(static_cast<unsigned char>(lowerKey[0])));
                        a.payload.set(lowerKey, Json::number(std::atof(v.c_str())));
                    }
        }
    } else if (a.kind == "node_group") {
        const auto n = json::parse(q.nodeText);
        dn::nodes::SubnetAsset s;
        std::string err;
        if (!n || !dn::nodes::readAssetFile(q.nodeText, s, &err)) return fail("the node group is not a saved subnet node (" + err + ")");
        a.payload.set("node", *n);
    } else {
        if (!q.payload.isObject() || q.payload.fields.empty()) return fail("give the asset's payload");
        a.payload = q.payload;
    }
    a.source = q.toDocument ? "saved into this document" : "saved by the user";
    const std::string text = writeAsset(a);
    if (q.toDocument) {
        doc.changeDocumentText(kDocumentPrefix + a.id, text, "Save as asset");
    } else {
        std::error_code ec;
        fs::create_directories(fs::u8path(userFolder), ec);
        const fs::path file = fs::u8path(userFolder) / fs::u8path(a.id + ".json");
        if (!spill(file, provenance::stampJson(text))) return fail("could not write " + file.string());  // card PROV: the writer stamp
    }
    return a;
}

namespace {
std::optional<Asset> readUserAsset(const std::string& userFolder, const std::string& id, fs::path& file, std::string* why)
{
    const auto fail = [&](const std::string& w) -> std::optional<Asset> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (userFolder.empty() || id.empty() || id.find_first_of("/\\") != std::string::npos || id[0] == '.') return fail("no asset " + id + " of yours");
    file = fs::u8path(userFolder) / fs::u8path(id + ".json");
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return fail("no asset " + id + " of yours (only your own assets can be renamed or removed)");
    Asset a;
    std::string w;
    if (!readAsset(slurp(file), a, &w)) return fail(file.string() + ": " + w);
    a.origin = Source::User;
    a.folder = userFolder;
    return a;
}
}  // namespace

bool renameUserAsset(const std::string& userFolder, const std::string& id, const std::string& name, const std::string& nameZh, std::string* why)
{
    fs::path file;
    auto a = readUserAsset(userFolder, id, file, why);
    if (!a) return false;
    if (name.empty() && nameZh.empty()) {
        if (why) *why = "give the new name (name= or name_zh=)";
        return false;
    }
    if (!name.empty()) a->name = name;
    if (!nameZh.empty()) a->nameZh = nameZh;
    if (!spill(file, provenance::stampJson(writeAsset(*a)))) {
        if (why) *why = "could not write " + file.string();
        return false;
    }
    return true;
}

bool removeUserAsset(const std::string& userFolder, const std::string& id, std::string* why)
{
    fs::path file;
    auto a = readUserAsset(userFolder, id, file, why);
    if (!a) return false;
    const fs::path bin = fs::u8path(userFolder) / "removed";
    std::error_code ec;
    fs::create_directories(bin, ec);
    std::vector<std::string> files{a->id + ".json"};
    if (const std::string f = a->payload.str("file"); !f.empty()) files.push_back(f);
    if (!a->thumbnail.empty()) files.push_back(a->thumbnail);
    for (const std::string& f : files) {
        if (f.find_first_of("/\\") != std::string::npos) continue;  // only files beside the record
        const fs::path from = fs::u8path(userFolder) / fs::u8path(f);
        if (!fs::exists(from, ec)) continue;
        fs::path to = bin / fs::u8path(f);
        for (int n = 2; fs::exists(to, ec); ++n) to = bin / fs::u8path(std::to_string(n) + "-" + f);  // an earlier one kept
        fs::rename(from, to, ec);
        if (ec && f == files.front()) {
            if (why) *why = "could not move " + from.string() + ": " + ec.message();
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------- what a thumbnail draws

namespace detail {

namespace {

void addGeometry(std::vector<Shape>& out, const std::shared_ptr<const ON_Geometry>& g, const ON_Xform& xf, const ON_Color& c)
{
    if (!g) return;
    if (auto m = exportMeshCached(g, 0)) out.push_back({m, xf, c == ON_Color::UnsetColor ? ON_Color(160, 160, 160) : c});
}

void addObject(std::vector<Shape>& out, const Document& doc, const Object& o, const ON_Xform& xf = ON_Xform::IdentityTransformation)
{
    if (instanceRef(o)) {
        for (const BlockPiece& p : blockPieces(doc, o)) addGeometry(out, p.geometry, xf * p.xf, p.color);
        return;
    }
    addGeometry(out, o.geometry, xf, doc.displayColor(o));
}

std::shared_ptr<const ON_Geometry> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1)
{
    Json j = Json::object();
    Json a = Json::array();
    for (double v : {x0, y0, z0, x1, y1, z1}) a.push(Json::number(v));
    j.set("box", a);
    return recipeGeometry(j, 1);
}

std::string styleColour(const Json& style, const char* part, const char* fallback)
{
    if (const Json* m = style.get("materials"))
        if (const Json* p = m->get(part)) return p->str("colour", fallback);
    return fallback;
}

}  // namespace

std::vector<Shape> shapesOf(const Document* doc, const Asset& a)
{
    std::vector<Shape> out;
    Document scratch;  // millimetres
    if (a.kind == "object" || a.kind == "block") {
        if (const std::string db = a.payload.str("doc_block"); !db.empty()) {
            if (!doc) return out;
            const BlockDefinition* b = doc->blockNamed(db);
            if (!b) return out;
            for (const BlockMember& m : b->members) {
                if (instanceRef(m.object)) addObject(out, *doc, m.object);
                else addGeometry(out, m.object.geometry, ON_Xform::IdentityTransformation, doc->displayColor(m.object));
            }
            return out;
        }
        if (a.payload.get("objects") && !doc) return out;
        std::string why;
        for (Piece& p : piecesOf(doc ? *doc : scratch, a, why)) addGeometry(out, p.geometry, ON_Xform::IdentityTransformation, p.colour);
        return out;
    }
    if (a.kind == "material") {
        addGeometry(out, std::shared_ptr<const ON_Geometry>(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 500))), ON_Xform::IdentityTransformation,
                    colourOf(a.payload.str("colour", "#a0a0a0")));
        // A floor tile under it, light grey, so the ball reads as standing.
        addGeometry(out, boxBrep(-650, -650, -520, 650, 650, -500), ON_Xform::IdentityTransformation, ON_Color(225, 225, 222));
        return out;
    }
    if (a.kind == "style") {
        const std::string library = a.payload.str("library", "form");
        Json style = Json::object();
        std::string why;
        if (const dn::style::Library* lib = dn::style::libraryOf(library)) lib->resolve(a.payload.str("style"), style, why);
        if (library == "arch") {
            // A little building in the style's colours: a plinth, the walls with bands of glass, the roof.
            const ON_Color base = colourOf(styleColour(style, "base", styleColour(style, "wall", "#d8d4cc").c_str()));
            const ON_Color wall = colourOf(styleColour(style, "wall", "#e8e6e0"));
            const ON_Color glass = colourOf(styleColour(style, "glass", "#3a4650"));
            const ON_Color roof = colourOf(styleColour(style, "roof", "#8c9094"));
            addGeometry(out, boxBrep(-1200, -800, 0, 1200, 800, 300), ON_Xform::IdentityTransformation, base);
            addGeometry(out, boxBrep(-1100, -700, 300, 1100, 700, 2100), ON_Xform::IdentityTransformation, wall);
            for (int i = 0; i < 2; ++i)
                addGeometry(out, boxBrep(-1000, -730, 700 + i * 700, 1000, -690, 1100 + i * 700), ON_Xform::IdentityTransformation, glass);
            for (int i = 0; i < 2; ++i)
                addGeometry(out, boxBrep(-1130, -600, 700 + i * 700, -1090, 600, 1100 + i * 700), ON_Xform::IdentityTransformation, glass);
            addGeometry(out, boxBrep(-1250, -850, 2100, 1250, 850, 2250), ON_Xform::IdentityTransformation, roof);
            return out;
        }
        // A form language: a mass of its family's look (hard surface steel, organic warm, sculpture bronze).
        const std::string family = style.get("about") ? style.get("about")->str("family") : std::string();
        const ON_Color c = family == "sculpture" ? ON_Color(176, 132, 88) : family == "organic-hard-surface" ? ON_Color(214, 196, 170)
                                                                                                           : ON_Color(150, 160, 172);
        ON_Circle circle(ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector::ZAxis), 600);
        addGeometry(out, std::shared_ptr<const ON_Geometry>(ON_BrepCylinder(ON_Cylinder(circle, 900), true, true)), ON_Xform::IdentityTransformation, c);
        addGeometry(out, std::shared_ptr<const ON_Geometry>(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 900), 600))), ON_Xform::IdentityTransformation, c);
        addGeometry(out, boxBrep(-800, -800, -100, 800, 800, 0), ON_Xform::IdentityTransformation, ON_Color(225, 225, 222));
        return out;
    }
    if (a.kind == "component") {
        // On a piece of wall facing the view (south): the wall, then the component and its cut; one that does not go
        // into a wall (a skylight) on a piece of roof. Placed once on a large piece to learn its size, then again on a
        // piece a little larger than it, so the component fills the picture.
        auto tryOn = [&](bool roof, double w, double h, ON_BoundingBox* made) {
            Document d;
            const ObjectId host = roof ? d.add(*boxBrep(0, 0, 0, w, h, 300)) : d.add(*boxBrep(0, 0, 0, w, 300, h));
            d.setObjectColor(host, ON_Color(222, 220, 214));
            Spot at;
            at.point = roof ? ON_3dPoint(0.5 * w, 0.5 * h, 300) : ON_3dPoint(0.5 * w, 0, 300);
            at.normal = roof ? ON_3dVector::ZAxis : -ON_3dVector::YAxis;
            at.host = host;
            d.beginUndo("thumbnail");
            const Placed p = place(d, a, at);
            d.endUndo();
            if (!p.ok) return false;
            if (made) {
                for (ObjectId id : p.ids)
                    if (const Object* o = d.find(id); o && o->geometry) made->Union(o->geometry->BoundingBox());
                return true;
            }
            const size_t from = out.size();
            for (const Object& o : d.objects()) addObject(out, d, o);
            // Parts left in the default layer's black: a frame's dark bronze, so their shapes read.
            for (size_t i = from; i < out.size(); ++i)
                if (out[i].colour == ON_Color(0, 0, 0)) out[i].colour = ON_Color(122, 112, 98);
            return true;
        };
        for (int roof = 0; roof < 2; ++roof) {
            ON_BoundingBox size;
            if (!tryOn(roof, roof ? 5000 : 6000, roof ? 5000 : 6000, &size)) continue;
            const double w = (size.IsValid() ? size.m_max.x - size.m_min.x : 2000) + 1400;
            const double h = (size.IsValid() ? (roof ? size.m_max.y - size.m_min.y : size.m_max.z) : 2000) + (roof ? 1400 : 700);
            if (!tryOn(roof, w, h, nullptr)) tryOn(roof, roof ? 5000 : 6000, roof ? 5000 : 6000, nullptr);
            return out;
        }
        return out;
    }
    return out;
}

}  // namespace detail

// ---------------------------------------------------------------- text

std::string listLine(const Asset& a)
{
    std::string s = a.key() + "  " + a.kind + "  " + a.name;
    if (!a.nameZh.empty()) s += " / " + a.nameZh;
    s += "  [" + a.category + (a.categoryZh.empty() ? std::string() : " / " + a.categoryZh) + "]";
    if (!a.tags.empty()) {
        s += "  ";
        for (size_t i = 0; i < a.tags.size(); ++i) s += (i ? ", " : "") + a.tags[i];
    }
    return s;
}

std::string describe(const Asset& a)
{
    std::ostringstream o;
    o << a.name;
    if (!a.nameZh.empty()) o << " / " << a.nameZh;
    o << "\n" << a.key() << " (" << a.kind;
    if (const KindInfo* k = kind(a.kind)) o << ": " << k->name << " / " << k->nameZh;
    o << ")\n";
    o << "Category: " << a.category << (a.categoryZh.empty() ? "" : " / " + a.categoryZh) << "\n";
    if (!a.tags.empty()) {
        o << "Tags: ";
        for (size_t i = 0; i < a.tags.size(); ++i) o << (i ? ", " : "") << a.tags[i];
        o << "\n";
    }
    if (!a.description.empty()) o << a.description << "\n";
    if (!a.descriptionZh.empty()) o << a.descriptionZh << "\n";
    if (!a.author.empty()) o << "Author: " << a.author << "\n";
    if (!a.source.empty()) o << "Source: " << a.source << "\n";
    if (const KindInfo* k = kind(a.kind)) {
        if (!k->waitsFor.empty()) o << "Placing: comes with " << k->waitsFor << "\n";
        else o << "Placing: " << k->howPlaced << "\n";
    }
    return o.str();
}

}  // namespace dn::assets

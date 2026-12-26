// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71B: the live sync folder (LiveExport.h). Written from the public USD documentation (layers, references, the text
// format) and the glTF 2.0 specification; the object files are card 71A's writers (SceneExport.cpp).
#include "LiveExport.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include "core/Gltf.h"
#include "core/Import.h"
#include "core/nodes/Json.h"

namespace dn {

namespace {

namespace fs = std::filesystem;

const char* kRoot = "sophicfire.usda";
const char* kManifest = "sophicfire_live.json";
const char* kObjects = "objects";

size_t mix(size_t h, size_t v) { return h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2)); }
size_t hs(const std::string& s) { return std::hash<std::string>{}(s); }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string layerPathOf(const Document& doc, int li)
{
    std::string p;
    for (int guard = 0; li >= 0 && li < int(doc.layers().size()) && guard < 64; ++guard) {
        const Layer& l = doc.layers()[size_t(li)];
        p = p.empty() ? l.name : l.name + "::" + p;
        li = l.parent;
    }
    return p;
}

size_t colourHash(const ON_Color& c) { return size_t(static_cast<unsigned int>(c)); }

size_t objectAttributes(const Document& doc, const Object& o, int depth);

// A block's members as they are written: their geometry (shared, so its address says when it changed), names, colours,
// layers and user text; nested blocks too.
size_t blockHash(const Document& doc, const ON_UUID& id, int depth)
{
    const BlockDefinition* b = doc.block(id);
    if (!b || depth > 8) return 0;
    size_t h = hs(b->name);
    for (const BlockMember& m : b->members) {
        h = mix(h, std::hash<const void*>{}(m.object.geometry.get()));
        h = mix(h, objectAttributes(doc, m.object, depth + 1));
        h = mix(h, m.colorByParent ? 1 : 2);
    }
    return h;
}

// Everything besides the geometry that goes into an object's file.
size_t objectAttributes(const Document& doc, const Object& o, int depth)
{
    size_t h = hs(o.name);
    h = mix(h, colourHash(o.color));
    h = mix(h, size_t(o.layer + 1));
    h = mix(h, hs(layerPathOf(doc, o.layer)));
    if (o.layer >= 0 && o.layer < int(doc.layers().size())) h = mix(h, colourHash(doc.layers()[size_t(o.layer)].color));
    for (const auto& [k, v] : o.userStrings) h = mix(mix(h, hs(k)), hs(v));
    for (const auto& t : o.tags) h = mix(h, hs(t));
    h = mix(h, hs(o.url));
    h = mix(h, std::hash<const void*>{}(o.partNames.get()));
    h = mix(h, std::hash<const void*>{}(o.modifiers.get()));
    if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get())) h = mix(h, blockHash(doc, ref->m_instance_definition_uuid, depth));
    return h;
}

std::string clockText(std::chrono::system_clock::time_point t)
{
    const std::time_t tt = std::chrono::system_clock::to_time_t(t);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
#endif
    char b[16];
    std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

bool readText(const fs::path& p, std::string& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// A file name an earlier round of ours could have written (removed only then: the folder may hold the user's own).
bool ourObjectFile(const std::string& rel)
{
    const std::string pre = std::string(kObjects) + "/obj_";
    if (rel.rfind(pre, 0) != 0 || rel.find("..") != std::string::npos) return false;
    const std::string ext = rel.size() > 5 ? rel.substr(rel.size() - 5) : std::string();
    return ext == ".usda" || (rel.size() > 4 && rel.substr(rel.size() - 4) == ".glb");
}

}  // namespace

// ------------------------------------------------------------------------------------------------------ the writing
bool writeFileAtomically(const std::string& path, const std::string& bytes, std::string& why)
{
    static std::atomic<unsigned long long> counter{0};
    const fs::path p = fs::u8path(path);
    const fs::path tmp = p.parent_path() / fs::u8path("." + p.filename().string() + ".tmp" +
                                                      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count() % 1000000007) + "_" +
                                                      std::to_string(counter++));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return why = "could not write " + tmp.string(), false;
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.close();
        if (!out) {
            std::error_code ec;
            fs::remove(tmp, ec);
            return why = "could not write " + tmp.string() + " (is the disk full?)", false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, p, ec);  // POSIX rename: the old file or the new one, never part of one
    if (ec) {
        std::error_code ec2;
        fs::remove(tmp, ec2);
        return why = "could not replace " + path + ": " + ec.message(), false;
    }
    return true;
}

// ------------------------------------------------------------------------------------------------- the live export
std::string LiveExport::rootFile() const
{
    return (fs::u8path(m_settings.folder) / (m_settings.usd ? kRoot : kManifest)).string();
}

std::string LiveExport::manifestFile() const { return (fs::u8path(m_settings.folder) / kManifest).string(); }

std::string LiveExport::objectFile(ObjectId id) const
{
    auto it = m_tracked.find(id);
    if (it == m_tracked.end() || !it->second.written) return {};
    return (fs::u8path(m_settings.folder) / fs::u8path(it->second.file)).string();
}

std::vector<ObjectId> LiveExport::members(const Document& doc) const
{
    std::vector<ObjectId> out;
    if (m_settings.scope == LiveScope::Selected) {
        const std::set<ObjectId> want(m_settings.ids.begin(), m_settings.ids.end());
        for (const Object& o : doc.objects())  // in the document's order, so the root's order is the model's
            if (want.count(o.id) && o.geometry) out.push_back(o.id);
        return out;
    }
    std::set<int> layers;
    if (m_settings.scope == LiveScope::Layer) {
        const std::string want = lower(m_settings.layer);
        for (int i = 0; i < int(doc.layers().size()); ++i)
            if (lower(doc.layers()[size_t(i)].name) == want || lower(layerPathOf(doc, i)) == want) layers.insert(i);
        // and their sublayers
        for (bool grew = true; grew;) {
            grew = false;
            for (int i = 0; i < int(doc.layers().size()); ++i)
                if (!layers.count(i) && layers.count(doc.layers()[size_t(i)].parent)) grew = layers.insert(i).second || grew;
        }
    }
    for (ObjectId id : shownObjects(doc)) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry || o->reference) continue;
        if (m_settings.scope == LiveScope::Layer && !layers.count(o->layer)) continue;
        out.push_back(id);
    }
    return out;
}

bool LiveExport::start(const Document& doc, const LiveExportSettings& s, std::string& why)
{
    stop();
    const fs::path folder = fs::u8path(s.folder);
    if (s.folder.empty() || !folder.is_absolute()) return why = "LiveExport needs the folder's whole path (Folder=/Users/me/sync), not \"" + s.folder + "\".", false;
    std::error_code ec;
    if (fs::exists(folder, ec) && !fs::is_directory(folder, ec)) return why = s.folder + " is a file, not a folder.", false;
    if (!fs::exists(folder, ec)) {
        if (!fs::is_directory(folder.parent_path(), ec)) return why = "There is no folder " + folder.parent_path().string() + " to make " + folder.filename().string() + " in.", false;
        fs::create_directory(folder, ec);
        if (ec) return why = "Could not make the folder " + s.folder + ": " + ec.message(), false;
    }
    fs::create_directories(folder / kObjects, ec);
    if (ec) return why = "Could not make " + (folder / kObjects).string() + ": " + ec.message(), false;
    if (s.scope == LiveScope::Selected && s.ids.empty()) return why = "Nothing selected: select the objects to follow first (or Scope=Layer Layer=name, or Scope=All).", false;
    if (s.scope == LiveScope::Layer) {
        bool found = false;
        for (int i = 0; i < int(doc.layers().size()); ++i)
            found = found || lower(doc.layers()[size_t(i)].name) == lower(s.layer) || lower(layerPathOf(doc, i)) == lower(s.layer);
        if (!found) return why = "There is no layer \"" + s.layer + "\".", false;
    }
    m_settings = s;
    m_settings.folder = folder.lexically_normal().string();
    while (m_settings.folder.size() > 1 && m_settings.folder.back() == '/') m_settings.folder.pop_back();
    m_settings.exportOptions.check = false;
    m_tracked.clear();
    m_order.clear();
    m_expected.clear();
    m_rootText.clear();
    m_staleFiles.clear();
    m_rounds = m_filesWritten = 0;
    m_last = {};
    m_latest = {};
    // The files an earlier sync into this folder listed: removed after the first round unless written again.
    std::string text;
    if (readText(folder / kManifest, text))
        if (auto j = json::parse(text); j && j->isObject()) {
            if (const json::Value* objs = j->get("objects"); objs && objs->isArray())
                for (const auto& o : objs->items)
                    if (ourObjectFile(o.str("file"))) m_staleFiles.push_back(o.str("file"));
            // USD before, glTF now: the old root would reference files that go.
            if (j->str("format") == "usd" && !s.usd) fs::remove(folder / kRoot, ec);
        }
    m_on = true;
    m_seenRevision = doc.revision();
    m_dirty = false;
    m_lastLook = std::chrono::steady_clock::now();
    m_sequence = 0;
    const LiveSyncRound r = sync(doc);
    if (!r.problem.empty()) {
        why = "Live sync could not write: " + r.problem;
        stop();
        return false;
    }
    return true;
}

void LiveExport::stop()
{
    m_on = false;
    m_dirty = false;
    // What it holds is let go (the geometry kept for change detection, the expected boxes).
    m_tracked.clear();
    m_expected.clear();
}

bool LiveExport::tick(const Document& doc, std::chrono::steady_clock::time_point now)
{
    if (!m_on) return false;
    if (doc.revision() != m_seenRevision) {
        m_seenRevision = doc.revision();
        if (!m_dirty) m_firstChange = now;
        m_dirty = true;
        m_lastChange = now;
    }
    if (!m_dirty) {
        // Once a second, a look at each object, for changes that did not move the revision.
        if (now - m_lastLook < std::chrono::seconds(1)) return false;
        m_lastLook = now;
        const LiveSyncRound r = sync(doc);
        return r.written || r.removed || r.rootWritten;
    }
    if (now - m_lastChange < std::chrono::milliseconds(m_settings.settleMs) && now - m_firstChange < std::chrono::milliseconds(m_settings.maxWaitMs))
        return false;
    m_dirty = false;
    m_lastLook = now;
    sync(doc);
    return true;
}

LiveSyncRound LiveExport::sync(const Document& doc)
{
    LiveSyncRound r;
    if (!m_on) return r;
    const auto t0 = std::chrono::steady_clock::now();
    const fs::path folder = fs::u8path(m_settings.folder);
    const std::vector<ObjectId> ids = members(doc);
    const std::set<ObjectId> now(ids.begin(), ids.end());
    std::vector<std::string> toRemove;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        const size_t attrs = objectAttributes(doc, *o, 0);
        auto it = m_tracked.find(id);
        if (it != m_tracked.end() && it->second.geometry == o->geometry && it->second.attributes == attrs) {
            ++r.unchanged;
            continue;
        }
        Tracked t = it != m_tracked.end() ? it->second : Tracked{};
        t.geometry = o->geometry;
        t.attributes = attrs;
        t.layer = o->layer;
        t.layerPath = layerPathOf(doc, o->layer);
        ObjectFile f = exportObjectFile(doc, id, m_settings.usd ? SceneFormat::Usda : SceneFormat::Glb, m_settings.exportOptions);
        if (!f.ok) {
            if (t.written) toRemove.push_back(t.file);
            t.written = false;
            t.expected.clear();
            ++r.skipped;
            m_tracked[id] = std::move(t);
            continue;
        }
        // Card UVMAT: the images this object's materials name, into textures/ beside objects/ (written when it is not
        // there, or is not the size of the file it comes from).
        for (const auto& [imageName, from] : f.images) {
            std::error_code iec;
            const fs::path to = folder / "textures" / fs::u8path(imageName);
            const auto size = fs::file_size(fs::u8path(from), iec);
            if (iec) continue;
            const auto have = fs::file_size(to, iec);
            if (!iec && have == size) continue;
            std::ifstream in(fs::u8path(from), std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            fs::create_directories(to.parent_path(), iec);
            std::string why;
            if (!bytes.empty() && !writeFileAtomically(to.string(), bytes, why) && r.problem.empty()) r.problem = why;
        }
        t.file = std::string(kObjects) + "/obj_" + std::to_string(id) + (m_settings.usd ? ".usda" : ".glb");
        t.name = f.name;
        t.triangles = f.triangles;
        t.expected = std::move(f.expected);
        const size_t h = hs(f.bytes);
        std::error_code ec;
        if (!t.written || h != t.bytesHash || !fs::exists(folder / fs::u8path(t.file), ec)) {
            std::string why;
            if (!writeFileAtomically((folder / fs::u8path(t.file)).string(), f.bytes, why)) {
                if (r.problem.empty()) r.problem = why;
                m_tracked.erase(id);  // tried again next round
                continue;
            }
            ++r.written;
            r.files.push_back(t.file);
        } else
            ++r.unchanged;
        t.bytesHash = h;
        t.written = true;
        m_tracked[id] = std::move(t);
    }
    for (auto it = m_tracked.begin(); it != m_tracked.end();) {
        if (now.count(it->first)) {
            ++it;
            continue;
        }
        if (it->second.written) toRemove.push_back(it->second.file);
        it = m_tracked.erase(it);
    }
    // The root next (it no longer references what is removed below), then the files that went, then the manifest.
    bool rootChanged = false;
    if (m_settings.usd) rootChanged = writeRoot(doc, r);
    else {
        m_order.clear();
        m_expected.clear();
        for (ObjectId id : ids)
            if (auto it = m_tracked.find(id); it != m_tracked.end() && it->second.written) m_order.push_back(id);
    }
    if (m_rounds == 0)
        for (const std::string& f : m_staleFiles)
            if (std::find(toRemove.begin(), toRemove.end(), f) == toRemove.end()) {
                bool rewritten = false;
                for (const auto& [id, t] : m_tracked) rewritten = rewritten || (t.written && t.file == f);
                if (!rewritten) toRemove.push_back(f);
            }
    for (const std::string& f : toRemove) {
        std::error_code ec;
        if (fs::remove(folder / fs::u8path(f), ec)) ++r.removed;
    }
    if (r.written || r.removed || rootChanged || m_rounds == 0) writeManifest(r);
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (r.written || r.removed || r.rootWritten || r.manifestWritten) {
        ++m_rounds;
        m_filesWritten += r.written + (r.rootWritten ? 1 : 0) + (r.manifestWritten ? 1 : 0);
        m_last = r;
        m_lastWrite = std::chrono::system_clock::now();
    }
    m_latest = r;
    return r;
}

// The root layer: the layers as Xform prims (sublayers inside), each object an Xform referencing its own file. Written
// only when its text changes (an object added, removed, renamed or moved to another layer).
bool LiveExport::writeRoot(const Document& doc, LiveSyncRound& r)
{
    struct Node {
        std::string name;    // as shown (a layer's name)
        std::string layerPath;
        ObjectId object = 0;  // 0: a layer
        std::vector<int> kids;
    };
    std::vector<Node> nodes(1);
    nodes[0].name = "Sophicfire";
    std::map<int, int> layerNode;
    std::function<int(int)> layerOf = [&](int li) -> int {
        if (li < 0 || li >= int(doc.layers().size())) return 0;
        if (auto it = layerNode.find(li); it != layerNode.end()) return it->second;
        const Layer& l = doc.layers()[size_t(li)];
        const int parent = l.parent >= 0 && l.parent != li ? layerOf(l.parent) : 0;
        Node n;
        n.name = l.name.empty() ? "Layer" : l.name;
        n.layerPath = layerPathOf(doc, li);
        nodes.push_back(n);
        const int i = int(nodes.size()) - 1;
        nodes[size_t(parent)].kids.push_back(i);
        layerNode[li] = i;
        return i;
    };
    for (const Object& o : doc.objects()) {
        auto it = m_tracked.find(o.id);
        if (it == m_tracked.end() || !it->second.written) continue;
        Node n;
        n.object = o.id;
        n.name = it->second.name;
        const int parent = layerOf(it->second.layer);
        nodes.push_back(n);
        nodes[size_t(parent)].kids.push_back(int(nodes.size()) - 1);
    }
    std::string t;
    t += "#usda 1.0\n(\n";
    t += "    defaultPrim = \"Sophicfire\"\n";
    t += "    doc = \"Sophicfire live sync (card 71B): each object in objects/, referenced here; source units " + exportUnitsWord(doc) + ", written in metres\"\n";
    t += "    metersPerUnit = 1\n";
    t += "    upAxis = \"Z\"\n";
    t += ")\n\n";
    std::vector<ObjectId> order;
    std::vector<ExportedGprim> expected;
    std::function<void(int, int, std::set<std::string>&)> prim = [&](int ni, int d, std::set<std::string>& siblings) {
        const Node& n = nodes[size_t(ni)];
        const std::string pad(size_t(d) * 4, ' ');
        std::string id = usdPrimName(n.name);
        for (int k = 2; !siblings.insert(id).second; ++k) id = usdPrimName(n.name) + "_" + std::to_string(k);
        if (n.object) {
            const Tracked& tr = m_tracked.at(n.object);
            t += pad + "def Xform " + usdQuoted(id) + " (\n";
            t += pad + "    prepend references = @./" + tr.file + "@\n";
            t += pad + ")\n" + pad + "{\n" + pad + "}\n";
            order.push_back(n.object);
            expected.insert(expected.end(), tr.expected.begin(), tr.expected.end());
            return;
        }
        t += pad + "def Xform " + usdQuoted(id) + "\n" + pad + "{\n";
        if (ni != 0) t += pad + "    custom string userProperties:layer = " + usdQuoted(n.layerPath) + "\n";
        std::set<std::string> kids;
        for (int k : n.kids) prim(k, d + 1, kids);
        t += pad + "}\n";
    };
    std::set<std::string> top;
    prim(0, 0, top);
    m_order = std::move(order);
    m_expected = std::move(expected);
    std::error_code ec;
    if (t == m_rootText && fs::exists(fs::u8path(rootFile()), ec)) return false;
    std::string why;
    if (!writeFileAtomically(rootFile(), t, why)) {
        if (r.problem.empty()) r.problem = why;
        return false;
    }
    m_rootText = t;
    r.rootWritten = true;
    r.files.push_back(kRoot);
    return true;
}

bool LiveExport::writeManifest(LiveSyncRound& r)
{
    json::Value m = json::Value::object();
    m.set("generator", json::Value::string("Sophicfire live sync (card 71B)"));
    m.set("format", json::Value::string(m_settings.usd ? "usd" : "gltf"));
    m.set("root", m_settings.usd ? json::Value::string(kRoot) : json::Value());
    m.set("units", json::Value::string("metres"));
    m.set("up", json::Value::string(m_settings.usd ? "Z" : "Y"));
    m.set("sequence", json::Value::number(double(++m_sequence)));
    json::Value changed = json::Value::array();
    for (const auto& f : r.files) changed.push(json::Value::string(f));
    m.set("changed", std::move(changed));
    json::Value objs = json::Value::array();
    for (ObjectId id : m_order) {
        const Tracked& t = m_tracked.at(id);
        json::Value o = json::Value::object();
        o.set("id", json::Value::number(double(id)));
        o.set("name", json::Value::string(t.name));
        o.set("layer", json::Value::string(t.layerPath));
        o.set("file", json::Value::string(t.file));
        o.set("triangles", json::Value::number(double(t.triangles)));
        objs.push(std::move(o));
    }
    m.set("objects", std::move(objs));
    std::string why;
    if (!writeFileAtomically(manifestFile(), json::write(m, 2) + "\n", why)) {
        if (r.problem.empty()) r.problem = why;
        return false;
    }
    r.manifestWritten = true;
    return true;
}

std::string LiveExport::status() const
{
    if (!m_on) return "Live sync is off.";
    std::string s = std::string("Live sync on: ") + (m_settings.usd ? "USD" : "glTF") + " to " + m_settings.folder + ", " +
                    std::to_string(m_order.size()) + (m_order.size() == 1 ? " object" : " objects");
    s += m_settings.scope == LiveScope::Selected ? " (the ones selected)" : m_settings.scope == LiveScope::All ? " (every shown object)" : " (layer " + m_settings.layer + ")";
    if (m_rounds) {
        char b[160];
        const int files = m_last.written + (m_last.rootWritten ? 1 : 0);
        std::snprintf(b, sizeof b, "; last wrote %d %s in %.0f ms at %s", files, files == 1 ? "file" : "files", m_last.seconds * 1000, clockText(m_lastWrite).c_str());
        s += b;
    }
    if (m_dirty) s += "; a change is waiting";
    return s + ".";
}

std::vector<std::string> LiveExport::check() const
{
    std::vector<std::string> out;
    if (!m_on) return {"live sync is off"};
    if (m_settings.usd) {
        UsdRead u;
        std::string err;
        if (!readUsd(rootFile(), u, &err)) return {"read back: " + err};
        for (const auto& m : u.missing) out.push_back("referenced file: " + m);
        for (const auto& p : u.problems) out.push_back(p);
        if (u.upAxis != "Z") out.push_back("upAxis reads \"" + u.upAxis + "\", not Z");
        if (std::abs(u.metersPerUnit - 1) > 1e-12) out.push_back("metersPerUnit reads " + std::to_string(u.metersPerUnit) + ", not 1");
        if (u.layers != 1 + int(m_order.size())) out.push_back("files read: " + std::to_string(u.layers) + ", the root and " + std::to_string(m_order.size()) + " objects expected");
        std::vector<ExportedGprim> got;
        for (const auto& g : u.gprims)
            if (g.type == "Mesh") got.push_back({g.name, g.box, g.triangles});
        for (auto& d : compareExported(m_expected, got)) out.push_back(std::move(d));
        return out;
    }
    for (ObjectId id : m_order) {
        const Tracked& t = m_tracked.at(id);
        const std::string path = (fs::u8path(m_settings.folder) / fs::u8path(t.file)).string();
        std::vector<GltfMesh> back;
        std::string err;
        if (!readGltf(path, back, &err)) {
            out.push_back(t.file + ": read back: " + err);
            continue;
        }
        std::vector<ExportedGprim> got;
        for (const auto& g : back) got.push_back({g.name, g.mesh.BoundingBox(), g.mesh.FaceCount()});
        for (auto& d : compareExported(t.expected, got)) out.push_back(t.file + ": " + d);
        const GltfCheck c = checkGltf(path);
        for (size_t k = 0; k < c.problems.size() && k < 4; ++k) out.push_back(t.file + ": glTF rule: " + c.problems[k]);
    }
    return out;
}

// --------------------------------------------------------------------------------------------- one per document
namespace {
std::map<const Document*, std::unique_ptr<LiveExport>>& registry()
{
    static std::map<const Document*, std::unique_ptr<LiveExport>> r;
    return r;
}
}  // namespace

LiveExport& liveExportOf(const Document& doc)
{
    auto& r = registry()[&doc];
    if (!r) r = std::make_unique<LiveExport>();
    return *r;
}

void forgetLiveExport(const Document* doc) { registry().erase(doc); }

}  // namespace dn

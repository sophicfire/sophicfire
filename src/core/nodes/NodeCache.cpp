// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44B: Cache to Disk (NodeCache.h). Our own file format: a header line, the key, then the output trees value by
// value (geometry as openNURBS objects, attributes in their user strings as on bake).
#include "core/nodes/NodeCache.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/LoopBlocks.h"
#include "core/nodes/NodeFile.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace fs = std::filesystem;

namespace {

constexpr const char* kMagic = "SOPHICFIRE NODE CACHE 1\n";

void putU32(std::string& o, std::uint32_t v) { o.append(reinterpret_cast<const char*>(&v), 4); }
void putU64(std::string& o, std::uint64_t v) { o.append(reinterpret_cast<const char*>(&v), 8); }
void putD(std::string& o, double v) { o.append(reinterpret_cast<const char*>(&v), 8); }
void putS(std::string& o, const std::string& s)
{
    putU64(o, s.size());
    o += s;
}

// One value as bytes: a tag, then what it holds.
bool putValue(std::string& o, const Value& v)
{
    o.push_back(char(v.v.index()));
    if (const double* d = v.asNumber()) putD(o, *d);
    else if (const long long* i = v.asInteger()) putU64(o, std::uint64_t(*i));
    else if (const bool* b = v.asBoolean()) o.push_back(*b ? 1 : 0);
    else if (const std::string* s = v.asText()) putS(o, *s);
    else if (const ON_3dPoint* p = v.asPoint()) {
        putD(o, p->x), putD(o, p->y), putD(o, p->z);
    } else if (const ON_3dVector* w = v.asVector()) {
        putD(o, w->x), putD(o, w->y), putD(o, w->z);
    } else if (const ON_Plane* pl = v.asPlane()) {
        for (const ON_3dVector& a : {ON_3dVector(pl->origin), pl->xaxis, pl->yaxis, pl->zaxis}) putD(o, a.x), putD(o, a.y), putD(o, a.z);
    } else if (const ON_Color* c = v.asColour()) putU32(o, std::uint32_t(unsigned(*c)));
    else if (const auto* g = v.asGeometry()) {
        if (!*g) {
            putS(o, {});
            return true;
        }
        std::unique_ptr<ON_Geometry> copy((*g)->Duplicate());
        if (!copy) return false;
        const attr::AttrPtr a = attr::attributesOf(*g);
        attr::storeInGeometry(*copy, a && !a->empty() ? a.get() : nullptr);
        ON_Write3dmBufferArchive ar(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
        if (!ar.WriteObject(copy.get())) return false;
        putS(o, std::string(static_cast<const char*>(ar.Buffer()), ar.SizeOfArchive()));
    }
    return true;
}

bool putTree(std::string& o, const Tree& t)
{
    putU32(o, std::uint32_t(t.branches.size()));
    for (const Branch& b : t.branches) {
        putU32(o, std::uint32_t(b.path.size()));
        for (int k : b.path) putU32(o, std::uint32_t(k));
        putU32(o, std::uint32_t(b.items.size()));
        for (const Value& v : b.items)
            if (!putValue(o, v)) return false;
    }
    return true;
}

struct Reader {
    const std::string& s;
    size_t at = 0;
    bool bad = false;
    bool take(void* p, size_t n)
    {
        if (bad || at + n > s.size()) return !(bad = true);
        std::memcpy(p, s.data() + at, n);
        at += n;
        return true;
    }
    std::uint32_t u32()
    {
        std::uint32_t v = 0;
        take(&v, 4);
        return v;
    }
    std::uint64_t u64()
    {
        std::uint64_t v = 0;
        take(&v, 8);
        return v;
    }
    double d()
    {
        double v = 0;
        take(&v, 8);
        return v;
    }
    std::string str()
    {
        const std::uint64_t n = u64();
        if (bad || n > s.size() - at) {
            bad = true;
            return {};
        }
        std::string r = s.substr(at, size_t(n));
        at += size_t(n);
        return r;
    }
};

bool getValue(Reader& r, Value& v)
{
    char tag = 0;
    if (!r.take(&tag, 1)) return false;
    switch (tag) {
    case 0: v = Value{}; break;
    case 1: v = Value::number(r.d()); break;
    case 2: v = Value::integer((long long)r.u64()); break;
    case 3: {
        char b = 0;
        r.take(&b, 1);
        v = Value::boolean(b != 0);
        break;
    }
    case 4: v = Value::text(r.str()); break;
    case 5: {
        const double x = r.d(), y = r.d(), z = r.d();
        v = Value::point(ON_3dPoint(x, y, z));
        break;
    }
    case 6: {
        const double x = r.d(), y = r.d(), z = r.d();
        v = Value::vector(ON_3dVector(x, y, z));
        break;
    }
    case 7: {
        double c[12];
        for (double& x : c) x = r.d();
        ON_Plane p;
        p.origin = ON_3dPoint(c[0], c[1], c[2]);
        p.xaxis = ON_3dVector(c[3], c[4], c[5]);
        p.yaxis = ON_3dVector(c[6], c[7], c[8]);
        p.zaxis = ON_3dVector(c[9], c[10], c[11]);
        p.UpdateEquation();
        v = Value::plane(p);
        break;
    }
    case 8: {
        const std::string bytes = r.str();
        if (r.bad) return false;
        if (bytes.empty()) {
            v = Value::geometry(nullptr);
            break;
        }
        ON_Read3dmBufferArchive ar(bytes.size(), bytes.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
        ON_Object* obj = nullptr;
        if (!ar.ReadObject(&obj) || !obj) return false;
        ON_Geometry* g = ON_Geometry::Cast(obj);
        if (!g) {
            delete obj;
            return false;
        }
        attr::AttrPtr a = attr::loadFromGeometry(*g);
        attr::storeInGeometry(*g, nullptr);
        v = Value::geometry(attr::withAttributes(attr::GeomPtr(g), a));
        break;
    }
    case 9: v = Value::colour(ON_Color(unsigned(r.u32()))); break;
    default: return false;
    }
    return !r.bad;
}

std::uint64_t fnv(const std::string& s, std::uint64_t h)
{
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string hex128(const std::string& bytes)
{
    char b[40];
    std::snprintf(b, sizeof b, "%016llx%016llx", (unsigned long long)fnv(bytes, 1469598103934665603ULL),
                  (unsigned long long)fnv(bytes, 0x9e3779b97f4a7c15ULL));
    return b;
}

std::string innerText(const Node& n) { return n.prop(kSubnetGraphProp) + '\x1e' + n.prop(kSubnetPortsProp); }

bool runCache(RunArgs& a, std::string& error, const NodeKind& self, Graph inner, const SubnetPorts& ports)
{
    if (a.ctx.depth >= 16) {
        error = tr("Subnets inside subnets go too deep: does a saved node hold itself?");
        return false;
    }
    const std::vector<Tree> none;
    const std::vector<Tree>& allIn = a.inTrees ? *a.inTrees : none;
    std::vector<Tree> ins(allIn.size() > 1 ? allIn.begin() + 1 : allIn.end(), allIn.end());
    const std::string key = cacheKey(innerText(a.node) + '\x1d' + a.node.prop(kCacheSaltProp), ins);
    const std::string path = cacheFileOf(a.node);
    const size_t nOut = ports.outputs.size();
    auto status = [&](const std::string& s) {
        if (a.outTrees && a.outTrees->size() > nOut) (*a.outTrees)[nOut] = Tree::list({Value::text(s)});
    };
    {
        std::vector<Tree> trees;
        std::string why;
        if (readCacheFile(path, key, trees, why) && trees.size() == nOut) {
            for (size_t o = 0; o < nOut && a.outTrees && o < a.outTrees->size(); ++o) (*a.outTrees)[o] = std::move(trees[o]);
            status(tr("Read from %1", path));
            return true;
        }
        if (!why.empty()) a.warnings.push_back(tr("The cache file could not be read (%1): computed again.", why));
    }
    std::map<NodeId, Tree> byNode;
    for (size_t i = 0; i < ports.inputs.size(); ++i) byNode[ports.inputs[i].node] = i < ins.size() ? ins[i] : Tree{};
    EvalContext c = a.ctx;
    c.subnetInputs = &byNode;
    c.depth = a.ctx.depth + 1;
    inner.markAllDirty();
    if (a.previousInner) inner.adoptFrozen(*a.previousInner);
    Evaluator ev(inner);
    while (ev.step(c))
        if (blocks::mustStop(a, self.name, ev.progress(), error)) return false;
    std::vector<Tree> outs(nOut);
    for (size_t o = 0; o < nOut; ++o)
        if (inner.node(ports.outputs[o].node)) outs[o] = blocks::outputTree(inner, ports.outputs[o]);
    bool failed = false;
    for (const Node& n : inner.nodes())
        if (const NodeState* s = inner.state(n.id); s && !s->error.empty()) {
            a.warnings.push_back(tr("Inside, %1: %2", blocks::nodeTitle(inner, n), s->error));
            failed = true;
        }
    std::string why;
    if (failed) {
        status(tr("Computed (not written: a node inside failed)"));
    } else if (writeCacheFile(path, key, outs, why)) {
        status(tr("Computed and written to %1", path));
    } else {
        a.warnings.push_back(tr("The cache file could not be written (%1).", why));
        status(tr("Computed (not written)"));
    }
    for (size_t o = 0; o < nOut && a.outTrees && o < a.outTrees->size(); ++o) (*a.outTrees)[o] = std::move(outs[o]);
    if (a.inner) *a.inner = std::make_shared<const Graph>(std::move(inner));
    return true;
}

[[maybe_unused]] const bool kCacheKindsAdded = [] {
    addKindSource([] { return std::vector<NodeKind>{cacheKind(kCacheKind, {})}; });
    registerKindMaker("cache:", [](const Node& n) -> std::optional<NodeKind> { return cacheKind(n.kind, readSubnetPorts(n.prop(kSubnetPortsProp))); });
    addKindDescription(kCacheKind, QT_TRANSLATE_NOOP("DNURBS", "Computes the graph inside once and keeps its outputs in a file; computed again with the same inputs and the same inside, it reads the file and does not compute the inside (for slow work: a repair, many booleans, an analysis). File: where (empty: the cache folder); Status says whether it read or computed. Clear Cache (right-click; MCP: prop cache.salt) makes it compute again."));
    return true;
}();

}  // namespace

std::string cacheKey(const std::string& text, const std::vector<Tree>& inputs)
{
    std::string bytes = text;
    bytes.push_back('\x1f');
    for (const Tree& t : inputs)
        if (!putTree(bytes, t)) bytes += "(unwritable)";
    return hex128(bytes);
}

std::string cacheFolder()
{
    if (const char* s = std::getenv("DNURBS_NODE_CACHE_DIR"); s && *s) return s;
    std::error_code ec;
    return (fs::temp_directory_path(ec) / "sophicfire_node_cache").string();
}

std::string cacheFileOf(const Node& n)
{
    std::string f;
    if (const auto it = n.values.find(kCacheFile); it != n.values.end() && !it->second.empty()) f = toText(it->second.front());
    while (!f.empty() && f.back() == ' ') f.pop_back();
    while (!f.empty() && f.front() == ' ') f.erase(0, 1);
    if (f.empty()) return (fs::path(cacheFolder()) / ("cache_" + hex128(innerText(n)).substr(0, 16) + ".sfcache")).string();
    fs::path p(f);
    if (!p.has_extension()) p += ".sfcache";
    if (p.is_relative()) p = fs::path(cacheFolder()) / p;
    return p.string();
}

bool clearCache(Graph& g, NodeId id)
{
    const Node* n = g.node(id);
    if (!n) return false;
    std::error_code ec;
    const bool removed = fs::remove(cacheFileOf(*n), ec);
    const auto now = std::chrono::system_clock::now().time_since_epoch().count();
    g.setProp(id, kCacheSaltProp, std::to_string((long long)now));
    return removed;
}

bool writeCacheFile(const std::string& path, const std::string& key, const std::vector<Tree>& trees, std::string& error)
{
    std::string o = kMagic;
    o += key + "\n";
    putU32(o, std::uint32_t(trees.size()));
    for (const Tree& t : trees)
        if (!putTree(o, t)) {
            error = "a value could not be written";
            return false;
        }
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    const std::string tmp = path + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            error = "cannot write " + tmp;
            return false;
        }
        f.write(o.data(), std::streamsize(o.size()));
        if (!f) {
            error = "cannot write " + tmp;
            return false;
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    return true;
}

bool readCacheFile(const std::string& path, const std::string& key, std::vector<Tree>& trees, std::string& error)
{
    trees.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const std::string head = kMagic + key + "\n";
    if (s.compare(0, std::strlen(kMagic), kMagic) != 0) {
        error = "not a Sophicfire cache file";
        return false;
    }
    if (s.compare(0, head.size(), head) != 0) return false;  // another key: computed again
    Reader r{s, head.size()};
    const std::uint32_t n = r.u32();
    for (std::uint32_t t = 0; t < n && !r.bad; ++t) {
        Tree tree;
        const std::uint32_t nb = r.u32();
        for (std::uint32_t b = 0; b < nb && !r.bad; ++b) {
            Branch br;
            const std::uint32_t np = r.u32();
            for (std::uint32_t k = 0; k < np && !r.bad; ++k) br.path.push_back(int(r.u32()));
            const std::uint32_t ni = r.u32();
            for (std::uint32_t k = 0; k < ni && !r.bad; ++k) {
                Value v;
                if (!getValue(r, v)) {
                    error = "damaged";
                    trees.clear();
                    return false;
                }
                br.items.push_back(std::move(v));
            }
            tree.branches.push_back(std::move(br));
        }
        trees.push_back(std::move(tree));
    }
    if (r.bad) {
        error = "damaged";
        trees.clear();
        return false;
    }
    return true;
}

NodeKind cacheKind(const std::string& key, const SubnetPorts& p)
{
    NodeKind k = subnetKind(key, p);
    k.name = "Cache to Disk";
    Port file;
    file.name = kCacheFile;
    file.type = Type::Text;
    file.wholeList = true;
    file.optional = true;
    k.inputs.insert(k.inputs.begin(), file);
    Port st;
    st.name = kCacheStatus;
    st.type = Type::Text;
    k.outputs.push_back(st);
    k.run = [](RunArgs& a, std::string& error) {
        Graph inner;
        const std::string text = a.node.prop(kSubnetGraphProp);
        std::string why;
        if (!text.empty() && !readGraph(text, inner, &why)) {
            error = tr("The Cache to Disk's inside cannot be read: %1", why);
            return false;
        }
        const NodeKind* self = findKind(a.node.kind);
        static const NodeKind none;
        return runCache(a, error, self ? *self : none, std::move(inner), readSubnetPorts(a.node.prop(kSubnetPortsProp)));
    };
    return k;
}

}  // namespace dn::nodes

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card USD-IN (docs/commands/usd_import.md): USD layers composed into a stage. See core/UsdStage.h.
#include "core/UsdStage.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>

namespace dn::usd {

const Value* Stage::metaValue(const std::string& key) const
{
    for (const auto& [k, v] : meta)
        if (k == key) return &v;
    return nullptr;
}

const Prim* Stage::at(const std::string& path) const
{
    const auto it = index.find(path);
    return it == index.end() ? nullptr : it->second;
}

namespace {

int arcRank(const std::string& k) { return k == "inherits" ? 0 : k == "references" ? 2 : k == "payload" ? 3 : k == "specializes" ? 4 : -1; }

struct Arc {
    int rank = 0;
    int layer = 0;
    std::string asset, path;
};

struct LayerData {
    std::string file;
    Layer layer;
};

// A prim is put together from places that say something of it: the prim itself, the variants chosen, what it inherits,
// refers to, loads and specializes, and what those do in turn. They form a tree; walked in order it runs from the
// strongest to the weakest: a place, then under it inherits, variants, references, payloads, and last of all
// everything that is specialized. Of two arcs of a kind the one said nearer to the prim (not on a parent) comes first,
// then the one said first.
enum ArcKind { kRoot = -1, kInherit = 0, kVariant, kReference, kPayload, kSpecialize };
struct Node {
    int arc = kRoot;
    int layer = 0;
    std::string path;            // in its layer
    const Prim* spec = nullptr;  // what the layer (or the variant) says there; null when only something under it does
    std::string from, to;        // paths into `from` are paths into `to` for the node above (empty: the same)
    int depth = 0;               // how deep in the namespace the arc was said
    bool direct = false;         // said on this prim, or under what was; not on a parent of it
    std::set<std::string> sets;  // variant sets seen to
    std::vector<Node> kids;
};

std::string fileName(const std::string& file)
{
    const std::string n = std::filesystem::path(file).filename().string();
    return n.empty() ? file : n;
}

std::string lowerExt(const std::string& file)
{
    std::string e = std::filesystem::path(file).extension().string();
    for (char& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

// What a file says of another, as a path from the folder of the file that says it. With / between the folders on every
// system, as USD writes them: the names inside a package ("usdz:/textures/a.png") are compared as text.
std::string resolved(const std::string& dir, const std::string& asset)
{
    // "file.usd:SDF_FORMAT_ARGS:format=usda": what follows is for USD's own reader, not a part of the name.
    std::filesystem::path p = std::filesystem::path(asset.substr(0, asset.find(":SDF_FORMAT_ARGS:")));
    if (!p.is_absolute()) p = std::filesystem::path(dir) / p;
    return p.lexically_normal().generic_string();
}

void fillProperty(Property& d, const Property& q)
{
    if (!d.value && !d.samples) d.value = q.value, d.samples = q.samples;
    if (d.targets.empty()) d.targets = q.targets;
    if (d.type.empty()) d.type = q.type;
    d.custom = d.custom || q.custom;
    for (const auto& m : q.meta)
        if (!d.metaValue(m.first)) d.meta.push_back(m);
}

// `src` under `dst` as written in one layer stack (a sublayer under its layer, a variant under its prim): what both say
// of references and variants is kept, the stronger first.
void mergeSpec(Prim& dst, const Prim& src)
{
    if (dst.spec == "over") dst.spec = src.spec;
    if (dst.type.empty()) dst.type = src.type;
    for (const auto& m : src.meta) dst.meta.push_back(m);
    for (const Property& q : src.props) {
        if (Property* d = dst.prop(q.name)) fillProperty(*d, q);
        else dst.props.push_back(q);
    }
    for (const Prim& k : src.kids) {
        if (Prim* d = dst.kid(k.name)) mergeSpec(*d, k);
        else dst.kids.push_back(k);
    }
    for (const VariantSet& vs : src.variantSets) {
        auto it = std::find_if(dst.variantSets.begin(), dst.variantSets.end(), [&](const VariantSet& x) { return x.name == vs.name; });
        if (it == dst.variantSets.end()) {
            dst.variantSets.push_back(vs);
            continue;
        }
        for (const Variant& v : vs.variants) {
            const auto x = std::find_if(it->variants.begin(), it->variants.end(), [&](const Variant& o) { return o.name == v.name; });
            if (x == it->variants.end()) {
                it->variants.push_back(v);
            } else if (v.body) {
                auto both = std::make_shared<Prim>(x->body ? *x->body : Prim{});
                mergeSpec(*both, *v.body);
                x->body = std::move(both);
            }
        }
    }
}

// Is `path` the prim `root`, or a prim or property under it?
bool within(const std::string& path, const std::string& root)
{
    return path.size() >= root.size() && path.compare(0, root.size(), root) == 0 && (path.size() == root.size() || path[root.size()] == '/' || path[root.size()] == '.');
}

void absolutize(Value& v, const std::string& dir)
{
    if (v.kind == Value::Kind::Asset && !v.text.empty()) v.text = resolved(dir, v.text);
    for (Value& x : v.items) absolutize(x, dir);
}

void absolutize(Prim& p, const std::string& dir)
{
    for (auto& [k, v] : p.meta)
        if (arcRank(k) >= 0) absolutize(v, dir);
    // Card UVMAT, batch 3: a file a property names (a texture's inputs:file) is said from the folder of the layer that
    // says it; once layers are composed nobody knows that folder any more, so the whole path is kept now.
    for (Property& q : p.props)
        if (q.value && q.value->kind == Value::Kind::Asset && !q.value->text.empty()) {
            auto whole = std::make_shared<Value>(*q.value);
            whole->text = resolved(dir, whole->text);
            q.value = std::move(whole);
        }
    for (Prim& k : p.kids) absolutize(k, dir);
    for (VariantSet& vs : p.variantSets)
        for (Variant& v : vs.variants)
            if (v.body) absolutize(*v.body, dir);
}

class Composer {
public:
    Composer(const Files& f, Stage& s) : files(f), out(s) {}
    std::vector<std::unique_ptr<LayerData>> layers;
    std::string rootError;

    // The layer of a file, read once; -1 when it is not there or cannot be read.
    int load(const std::string& file, const std::string* text)
    {
        if (const auto it = byFile.find(file); it != byFile.end()) return it->second;
        byFile[file] = -1;  // while it is read: a file that names itself as a sublayer is not read again
        std::string bytes;
        if (text) {
            bytes = *text;
        } else if (!read(file, bytes)) {
            missing(fileName(file));
            return -1;
        }
        const bool binary = isBinary(bytes);
        if (!isText(bytes) && !binary) {
            if (bytes.compare(0, 2, "PK") == 0) {
                out.needsTool = true;
                if (out.needsWhy.empty()) out.needsWhy = fileName(file) + " is a package inside another file";
                if (!text) note(fileName(file) + ", a package inside another file, was not opened");
            } else if (text) {
                rootError = "it does not start with #usda (not a USD text file)";
            } else {
                note(fileName(file) + " is not a USD file and was not read");
            }
            return -1;
        }
        auto d = std::make_unique<LayerData>();
        d->file = file;
        std::string err;
        if (binary ? !parseBinary(bytes, d->layer, err) : !parseText(bytes, d->layer, err)) {
            if (binary) {  // the USD tool may still know it (an old version of the format)
                out.needsTool = true;
                if (out.needsWhy.empty()) out.needsWhy = fileName(file) + " is a binary USD file that could not be read: " + err;
            }
            if (text) rootError = err;
            else note(fileName(file) + " could not be read: " + err);
            return -1;
        }
        bytes.clear();
        bytes.shrink_to_fit();
        out.prims += d->layer.prims;
        ++out.layers;
        const std::string dir = std::filesystem::path(file).parent_path().generic_string();
        for (Prim& r : d->layer.roots) absolutize(r, dir);
        if (const Value* sub = d->layer.metaValue("subLayers")) {
            std::vector<std::string> names;
            if (sub->kind == Value::Kind::Asset) names.push_back(sub->text);
            for (const Value& x : sub->items)
                if (x.kind == Value::Kind::Asset) names.push_back(x.text);
            for (const std::string& n : names) {
                if (n.empty()) continue;
                const int L = load(resolved(dir, n), nullptr);
                if (L < 0) continue;
                for (const Prim& r : layers[size_t(L)]->layer.roots) {
                    auto it = std::find_if(d->layer.roots.begin(), d->layer.roots.end(), [&](const Prim& x) { return x.name == r.name; });
                    if (it == d->layer.roots.end()) d->layer.roots.push_back(r);
                    else mergeSpec(*it, r);
                }
            }
        }
        layers.push_back(std::move(d));
        return byFile[file] = int(layers.size()) - 1;
    }

    // A root prim of a layer as it is drawn, with all under it.
    std::shared_ptr<const Prim> root(int layer, const std::string& name)
    {
        const std::string path = "/" + name;
        Node n = tree(layer, path);
        if (empty(n)) return nullptr;
        chooseVariants(n);
        return std::make_shared<const Prim>(compose(n, name, path, 0));
    }

private:
    const Files& files;
    Stage& out;
    std::map<std::string, int> byFile;
    std::set<std::string> busy;
    std::map<std::string, Node> trees;        // by layer and path, no variants chosen
    std::map<std::string, Node> chosenTrees;  // the same with the variants chosen as the file itself chooses
    std::set<std::string> chosen, unset;      // variant sets counted, each once
    std::map<std::string, int> protoByKey;

    void note(const std::string& s)
    {
        if (out.notes.size() < 12 && std::find(out.notes.begin(), out.notes.end(), s) == out.notes.end()) out.notes.push_back(s);
    }
    void missing(const std::string& s)
    {
        if (std::find(out.missing.begin(), out.missing.end(), s) == out.missing.end()) out.missing.push_back(s);
    }
    bool read(const std::string& file, std::string& bytes) const
    {
        if (files) return files(file, bytes);
        const std::string e = lowerExt(file);
        if (e != ".usd" && e != ".usda" && e != ".usdc" && e != ".usdz") return false;  // only USD files are opened
        std::ifstream in(std::filesystem::path(file), std::ios::binary);
        if (!in) return false;
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return true;
    }
    static const Prim* specAt(const Layer& layer, const std::string& path)
    {
        if (path.size() < 2 || path[0] != '/') return nullptr;
        const Prim* p = nullptr;
        for (size_t from = 1; from <= path.size();) {
            const size_t to = std::min(path.find('/', from), path.size());
            const std::string name = path.substr(from, to - from);
            if (!p) {
                const auto it = std::find_if(layer.roots.begin(), layer.roots.end(), [&](const Prim& x) { return x.name == name; });
                if (it == layer.roots.end()) return nullptr;
                p = &*it;
            } else {
                p = p->kid(name);
                if (!p) return nullptr;
            }
            from = to + 1;
        }
        return p;
    }
    std::string defaultPrim(int layer) const
    {
        const Layer& l = layers[size_t(layer)]->layer;
        if (const Value* v = l.metaValue("defaultPrim"); v && !v->word().empty()) return "/" + v->word();
        for (const Prim& r : l.roots)
            if (r.spec == "def") return "/" + r.name;
        return std::string();
    }
    static void arcsOfValue(const Value& v, int rank, int layer, std::vector<Arc>& out)
    {
        if (v.kind == Value::Kind::Path) out.push_back({rank, layer, std::string(), v.text});
        else if (v.kind == Value::Kind::Asset) out.push_back({rank, layer, v.text, v.target});
        else if (v.kind == Value::Kind::Texts)
            for (const std::string& t : v.texts) out.push_back({rank, layer, std::string(), t});
        else if (v.kind == Value::Kind::List)
            for (const Value& x : v.items) arcsOfValue(x, rank, layer, out);
    }
    static std::vector<Arc> arcsOf(const Prim& p, int layer)
    {
        std::vector<Arc> arcs;
        for (const auto& [k, v] : p.meta)
            if (const int rank = arcRank(k); rank >= 0) arcsOfValue(v, rank, layer, arcs);
        std::stable_sort(arcs.begin(), arcs.end(), [](const Arc& a, const Arc& b) { return a.rank < b.rank; });
        return arcs;
    }
    static bool empty(const Node& n) { return !n.spec && n.kids.empty(); }
    static std::string keyOf(int layer, const std::string& path) { return std::to_string(layer) + "|" + path; }
    static int depthOf(const std::string& path) { return int(std::count(path.begin(), path.end(), '/')); }

    using Chain = std::vector<std::pair<int, std::string>>;  // the places from the root of a tree down to a node

    static void insert(Node& under, Node&& kid)
    {
        auto at = under.kids.begin();
        while (at != under.kids.end() && (at->arc < kid.arc || (at->arc == kid.arc && at->depth >= kid.depth))) ++at;
        under.kids.insert(at, std::move(kid));
    }

    // What the places named in a node's metadata say, put under it.
    void addArcs(Node& n, Chain& chain)
    {
        if (!n.spec) return;
        const std::vector<Arc> arcs = arcsOf(*n.spec, n.layer);
        if (arcs.empty()) return;
        const std::string here = n.path;
        for (const Arc& a : arcs) {
            int L = a.layer;
            if (!a.asset.empty()) {
                L = load(a.asset, nullptr);
                if (L < 0) continue;
            }
            const std::string target = a.path.empty() ? defaultPrim(L) : a.path;
            if (target.empty()) {
                missing("a default prim in " + fileName(layers[size_t(L)]->file));
                continue;
            }
            // A prim that refers to one of its own parents (or to what leads back there) would go on for ever.
            const auto same = [&](const std::pair<int, std::string>& c) { return c.first == L && within(c.second, target); };
            if (busy.count(keyOf(L, target)) || same({n.layer, here}) || std::any_of(chain.begin(), chain.end(), same)) {
                note(target + " refers to itself");
                continue;
            }
            Node k = tree(L, target);
            if (empty(k)) {
                missing(a.asset.empty() ? target : target + " in " + fileName(a.asset));
                continue;
            }
            k.arc = a.rank;
            k.from = target;
            k.to = here;
            k.depth = depthOf(here);
            setDirect(k);
            insert(n, std::move(k));
        }
    }
    static void setDirect(Node& n)
    {
        n.direct = true;
        for (Node& k : n.kids) setDirect(k);
    }

    // The places of a prim of a layer; a prim below a root prim has those its parents bring as well.
    Node tree(int layer, const std::string& path)
    {
        const std::string key = keyOf(layer, path);
        if (const auto it = trees.find(key); it != trees.end()) return it->second;
        if (path.size() < 2 || path[0] != '/' || depthOf(path) > 200) return {};
        busy.insert(key);
        Node n;
        const size_t slash = path.rfind('/');
        if (slash == 0) {
            n.layer = layer;
            n.path = path;
            n.spec = specAt(layers[size_t(layer)]->layer, path);
            Chain chain;
            addArcs(n, chain);
        } else {
            const std::string up = path.substr(0, slash), upKey = keyOf(layer, up);
            Node made;
            const auto it = chosenTrees.find(upKey);
            if (it == chosenTrees.end()) {
                made = tree(layer, up);
                chooseVariants(made);
            }
            const Node& parent = it == chosenTrees.end() ? made : it->second;
            Chain chain;
            n = kidOf(parent, path.substr(slash + 1), chain);
            if (it == chosenTrees.end() && busy.size() == 1) chosenTrees.emplace(upKey, std::move(made));
        }
        busy.erase(key);
        // Made while something above it was still being made: what refers back there was left out, so it is not kept.
        if (busy.empty()) trees.emplace(key, n);
        return n;
    }

    // The places of a child: those of its parent one step down, and what the child itself refers to.
    Node kidOf(const Node& up, const std::string& name, Chain& chain)
    {
        Node n;
        n.arc = up.arc;
        n.layer = up.layer;
        n.path = up.path + "/" + name;
        n.spec = up.spec ? up.spec->kid(name) : nullptr;
        n.from = up.from;
        n.to = up.to;
        n.depth = up.depth;
        chain.emplace_back(n.layer, n.path);
        for (const Node& k : up.kids) {
            Node c = kidOf(k, name, chain);
            if (!empty(c)) n.kids.push_back(std::move(c));
        }
        chain.pop_back();
        addArcs(n, chain);
        return n;
    }

    // The nodes from the strongest to the weakest.
    template <class Fn>
    static void inOrder(const Node& top, Fn fn)
    {
        std::vector<const Node*> last{&top};
        std::function<void(const Node&)> walk = [&](const Node& n) {
            fn(n);
            for (const Node& k : n.kids) {
                if (k.arc == kSpecialize) last.push_back(&k);
                else walk(k);
            }
        };
        for (size_t i = 0; i < last.size(); ++i) walk(*last[i]);
    }

    // Of each variant set the variant that the strongest place chooses, in every place that has the set.
    void chooseVariants(Node& top)
    {
        for (int guard = 0; guard < 200; ++guard) {
            const Node* at = nullptr;
            const VariantSet* set = nullptr;
            inOrder(top, [&](const Node& n) {
                if (set || !n.spec) return;
                for (const VariantSet& vs : n.spec->variantSets)
                    if (!set && !n.sets.count(vs.name)) at = &n, set = &vs;
            });
            if (!set) return;
            const std::string name = set->name;
            std::string choice;
            inOrder(top, [&](const Node& n) {
                if (!choice.empty() || !n.spec) return;
                for (const auto& [k, v] : n.spec->meta)
                    if (k == "variants" && choice.empty())
                        if (const Value* c = v.entry(name)) choice = c->word();
            });
            const std::string where = keyOf(at->layer, at->path) + "|" + name;
            if (choice.empty()) {
                if (unset.insert(where).second) ++out.variantsUnset;
            } else if (chosen.insert(where + "=" + choice).second) {
                ++out.variantsChosen;
            }
            Chain chain;
            if (!addVariant(top, name, choice, chain) && !choice.empty()) note("variant " + choice + " of " + name + " is not in the file");
        }
        note("more variant sets on one prim than are looked at");
    }
    bool addVariant(Node& n, const std::string& set, const std::string& choice, Chain& chain)
    {
        bool found = false;
        chain.emplace_back(n.layer, n.path);
        const size_t before = n.kids.size();
        for (size_t k = 0; k < before; ++k) found = addVariant(n.kids[k], set, choice, chain) || found;
        chain.pop_back();
        if (!n.spec) return found;
        std::vector<Node> made;
        for (const VariantSet& vs : n.spec->variantSets) {
            if (vs.name != set || !n.sets.insert(set).second || choice.empty()) continue;
            for (const Variant& v : vs.variants) {
                if (v.name != choice || !v.body) continue;
                found = true;
                Node k;
                k.arc = kVariant;
                k.layer = n.layer;
                k.path = n.path;
                k.spec = v.body.get();
                k.depth = depthOf(n.path);
                addArcs(k, chain);
                setDirect(k);
                made.push_back(std::move(k));
            }
        }
        for (Node& k : made) insert(n, std::move(k));
        return found;
    }

    // Everything the places of a prim say of it, the strongest first, and its children.
    Prim compose(const Node& top, const std::string& name, const std::string& path, int depth)
    {
        Prim p;
        p.spec = "over";
        p.name = name;
        std::unordered_map<std::string, size_t> props;
        // A node's paths said for the prim drawn: through the arcs that led to it.
        std::unordered_map<const Node*, const Node*> above;
        std::function<void(const Node&)> link = [&](const Node& n) {
            for (const Node& k : n.kids) above[&k] = &n, link(k);
        };
        link(top);
        const bool moved = top.path != path;
        std::string key, proto;
        inOrder(top, [&](const Node& n) {
            if (n.direct) key += keyOf(n.layer, n.path) + (n.arc == kVariant ? "{" + std::to_string(reinterpret_cast<size_t>(n.spec)) + "};" : ";");
            if (n.direct && proto.empty() && n.arc != kVariant) proto = n.path.substr(n.path.rfind('/') + 1);
            if (!n.spec) return;
            const Prim& s = *n.spec;
            if (p.spec == "over") p.spec = s.spec;
            if (p.type.empty()) p.type = s.type;
            for (const auto& m : s.meta) {
                if (arcRank(m.first) >= 0 || m.first == "variantSets" || m.first == "variants") continue;
                if (!p.metaValue(m.first)) p.meta.push_back(m);
            }
            for (const Property& q : s.props) {
                Property x = q;
                for (std::string& t : x.targets) {
                    for (const Node* a = &n; a; ) {
                        if (!a->from.empty() && within(t, a->from)) t = a->to + t.substr(a->from.size());
                        const auto it = above.find(a);
                        a = it == above.end() ? nullptr : it->second;
                    }
                    if (moved && within(t, top.path)) t = path + t.substr(top.path.size());
                }
                if (const auto [it, first] = props.emplace(q.name, p.props.size()); first) p.props.push_back(std::move(x));
                else fillProperty(p.props[it->second], x);
            }
        });
        const Value* inst = p.metaValue("instanceable");
        const bool isInstance = inst && inst->isTrue() && !key.empty();
        if (isInstance) {
            int index = 0;
            if (const auto it = protoByKey.find(key); it != protoByKey.end()) {
                index = it->second;
            } else {
                index = int(out.protos.size());
                protoByKey[key] = index;
                out.protos.emplace_back();
                out.protos.back().key = key;
                out.protos.back().name = proto.empty() ? name : proto;
                out.protos.back().path = path;
                std::vector<Prim> kids = kidsOf(top, path, depth, true);
                out.protos[size_t(index)].kids = std::move(kids);
            }
            Value v;
            v.kind = Value::Kind::Number;
            v.number = index;
            p.meta.emplace_back(kPrototypeMeta, std::move(v));
        } else {
            p.kids = kidsOf(top, path, depth, false);
        }
        return p;
    }

    // The children any place speaks of, in the order USD gives them: the weakest place's first. Of an instance only what
    // it refers to counts, not what is said on the prim itself.
    std::vector<Prim> kidsOf(const Node& top, const std::string& path, int depth, bool directOnly)
    {
        std::vector<Prim> made;
        if (depth > 200) {
            note("prims are nested too deep at " + path.substr(0, 80));
            return made;
        }
        std::vector<const Node*> nodes;
        inOrder(top, [&](const Node& n) {
            if (n.spec && !n.spec->kids.empty() && (n.direct || !directOnly)) nodes.push_back(&n);
        });
        std::vector<std::string> names;
        std::set<std::string> seen;
        for (auto n = nodes.rbegin(); n != nodes.rend(); ++n)
            for (const Prim& k : (*n)->spec->kids)
                if (seen.insert(k.name).second) names.push_back(k.name);
        Node bare;
        if (directOnly) bare = onlyDirect(top);
        made.reserve(names.size());
        for (const std::string& k : names) {
            Chain chain;
            Node n = kidOf(directOnly ? bare : top, k, chain);
            chooseVariants(n);
            made.push_back(compose(n, k, path + "/" + k, depth + 1));
        }
        return made;
    }
    static Node onlyDirect(const Node& n)
    {
        Node c = n;
        if (!c.direct) c.spec = nullptr;
        c.kids.clear();
        for (const Node& k : n.kids) c.kids.push_back(onlyDirect(k));
        return c;
    }
};

void indexPrims(const Prim& p, const std::string& path, std::unordered_map<std::string, const Prim*>& index)
{
    index.emplace(path, &p);
    for (const Prim& k : p.kids) indexPrims(k, path + "/" + k.name, index);
}

}  // namespace

bool composeStage(const std::string& text, const std::string& file, const Files& files, Stage& out, std::string& error)
{
    Composer c(files, out);
    const int L = c.load(file.empty() ? std::string("layer.usda") : file, &text);
    if (L < 0) {
        error = out.needsTool ? out.needsWhy : c.rootError.empty() ? std::string("it could not be read") : c.rootError;
        return false;
    }
    out.meta = c.layers[size_t(L)]->layer.meta;
    for (const Prim& r : c.layers[size_t(L)]->layer.roots) {
        if (r.spec == "class") continue;
        const auto p = c.root(L, r.name);
        if (p && p->spec == "def") out.roots.push_back(p);  // only spoken of ("over") and defined nowhere: not drawn
    }
    for (const auto& r : out.roots) indexPrims(*r, "/" + r->name, out.index);
    for (const Prototype& pr : out.protos)
        for (const Prim& k : pr.kids) indexPrims(k, pr.path + "/" + k.name, out.index);
    return true;
}

}  // namespace dn::usd

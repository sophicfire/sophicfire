// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71A: the checks of an exported file (SceneExport.h): glTF 2.0's structural rules, and our minimal .usda reader.
// Written from the glTF 2.0 specification (Khronos) and the public USD documentation; no library code is used.
#include "SceneExport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "core/nodes/Json.h"

namespace dn {

namespace {

bool readFile(const std::string& path, std::string& out)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

std::uint32_t le32(const std::string& b, size_t at)
{
    std::uint32_t v = 0;
    for (int k = 3; k >= 0; --k) v = (v << 8) | std::uint8_t(b[at + size_t(k)]);
    return v;
}
std::uint16_t le16(const std::string& b, size_t at) { return std::uint16_t(std::uint8_t(b[at]) | (std::uint8_t(b[at + 1]) << 8)); }

}  // namespace

// ------------------------------------------------------------------------------------------------------- glTF rules
GltfCheck checkGltf(const std::string& path)
{
    GltfCheck c;
    auto bad = [&](const std::string& p) {
        if (c.problems.size() < 40) c.problems.push_back(p);
    };
    std::string bytes;
    if (!readFile(path, bytes)) {
        bad("there is no file " + path);
        return c;
    }
    std::string text, bin;
    bool glb = false;
    if (bytes.size() >= 4 && bytes.compare(0, 4, "glTF") == 0) {
        glb = true;
        if (bytes.size() < 20) return bad("the .glb is shorter than its header"), c;
        if (le32(bytes, 4) != 2) bad(".glb version is not 2");
        if (le32(bytes, 8) != bytes.size()) bad(".glb length " + std::to_string(le32(bytes, 8)) + " is not the file's " + std::to_string(bytes.size()));
        size_t at = 12;
        int chunk = 0;
        while (at + 8 <= bytes.size()) {
            const size_t len = le32(bytes, at);
            const std::uint32_t type = le32(bytes, at + 4);
            if (len % 4) bad("chunk " + std::to_string(chunk) + "'s length is not a multiple of 4");
            if (at + 8 + len > bytes.size()) return bad("a chunk runs past the file's end"), c;
            if (chunk == 0 && type != 0x4E4F534Au) bad("the first chunk is not JSON");
            if (chunk == 0) text = bytes.substr(at + 8, len);
            else if (chunk == 1 && type == 0x004E4942u) bin = bytes.substr(at + 8, len);
            at += 8 + len;
            ++chunk;
        }
    } else
        text = bytes;
    std::string why;
    const auto rootOpt = json::parse(text, &why);
    if (!rootOpt || !rootOpt->isObject()) return bad("the JSON could not be read: " + why), c;
    const json::Value& root = *rootOpt;
    const json::Value* asset = root.get("asset");
    if (!asset || asset->str("version") != "2.0") bad("asset.version is not \"2.0\"");
    if (asset)
        if (const json::Value* ex = asset->get("extras")) c.up = ex->str("up"), c.units = ex->str("units");
    auto arr = [&](const char* k) -> const std::vector<json::Value>& {
        static const std::vector<json::Value> none;
        const json::Value* v = root.get(k);
        return v && v->isArray() ? v->items : none;
    };
    const auto &buffers = arr("buffers"), &views = arr("bufferViews"), &accs = arr("accessors"), &meshes = arr("meshes"), &nodes = arr("nodes"),
               &mats = arr("materials"), &scenes = arr("scenes");
    c.nodes = int(nodes.size()), c.meshes = int(meshes.size()), c.accessors = int(accs.size()), c.materials = int(mats.size()), c.bufferViews = int(views.size());
    // buffers: their data and length
    std::vector<std::string> data;
    for (size_t i = 0; i < buffers.size(); ++i) {
        const json::Value& b = buffers[i];
        if (!b.get("byteLength")) bad("buffer " + std::to_string(i) + " has no byteLength");
        const size_t len = size_t(b.num("byteLength"));
        std::string d;
        const std::string uri = b.str("uri");
        if (uri.empty()) {
            if (!glb || i != 0) bad("buffer " + std::to_string(i) + " has no uri");
            d = bin;
            if (d.size() < len || d.size() > len + 3) bad("the BIN chunk (" + std::to_string(d.size()) + " bytes) does not hold buffer 0's " + std::to_string(len));
        } else {
            std::string file = uri, dec;
            for (size_t k = 0; k < file.size(); ++k)
                if (file[k] == '%' && k + 2 < file.size()) dec += char(std::strtoul(file.substr(k + 1, 2).c_str(), nullptr, 16)), k += 2;
                else dec += file[k];
            const auto p = std::filesystem::u8path(path).parent_path() / std::filesystem::u8path(dec);
            if (!readFile(p.string(), d)) bad("buffer " + std::to_string(i) + "'s file " + dec + " is missing");
            else if (d.size() != len) bad("buffer " + std::to_string(i) + " says " + std::to_string(len) + " bytes, its file has " + std::to_string(d.size()));
        }
        d.resize(std::min(d.size(), len));
        data.push_back(d);
    }
    for (size_t i = 0; i < views.size(); ++i) {
        const json::Value& v = views[i];
        const int b = int(v.num("buffer", -1));
        if (b < 0 || b >= int(buffers.size())) {
            bad("bufferView " + std::to_string(i) + "'s buffer is out of range");
            continue;
        }
        if (!v.get("byteLength")) bad("bufferView " + std::to_string(i) + " has no byteLength");
        if (v.num("byteOffset") + v.num("byteLength") > buffers[size_t(b)].num("byteLength"))
            bad("bufferView " + std::to_string(i) + " runs past its buffer");
    }
    // accessors: in their view, component types and types known; POSITION min / max checked below
    auto compSize = [](int ct) { return ct == 5120 || ct == 5121 ? 1 : ct == 5122 || ct == 5123 ? 2 : ct == 5125 || ct == 5126 ? 4 : 0; };
    auto typeComps = [](const std::string& t) { return t == "SCALAR" ? 1 : t == "VEC2" ? 2 : t == "VEC3" ? 3 : t == "VEC4" ? 4 : t == "MAT4" ? 16 : 0; };
    auto accessorFloats = [&](int ai, std::vector<double>& out, int& comps) -> bool {
        const json::Value& a = accs[size_t(ai)];
        const int vi = int(a.num("bufferView", -1));
        comps = typeComps(a.str("type"));
        const int ct = int(a.num("componentType"));
        if (vi < 0 || vi >= int(views.size()) || !comps || !compSize(ct)) return false;
        const json::Value& v = views[size_t(vi)];
        const int b = int(v.num("buffer", -1));
        if (b < 0 || b >= int(data.size())) return false;
        const size_t count = size_t(a.num("count")), es = size_t(compSize(ct) * comps);
        const size_t stride = v.get("byteStride") ? size_t(v.num("byteStride")) : es;
        const size_t start = size_t(v.num("byteOffset")) + size_t(a.num("byteOffset"));
        if (count && start + stride * (count - 1) + es > data[size_t(b)].size()) return false;
        out.resize(count * size_t(comps));
        for (size_t i = 0; i < count; ++i)
            for (int k = 0; k < comps; ++k) {
                const char* p = data[size_t(b)].data() + start + stride * i + size_t(compSize(ct) * k);
                double x = 0;
                if (ct == 5126) {
                    float f;
                    std::memcpy(&f, p, 4);
                    x = f;
                } else if (ct == 5125) {
                    std::uint32_t u;
                    std::memcpy(&u, p, 4);
                    x = u;
                } else if (ct == 5123) {
                    std::uint16_t u;
                    std::memcpy(&u, p, 2);
                    x = u;
                } else
                    x = std::uint8_t(*p);
                out[i * size_t(comps) + size_t(k)] = x;
            }
        return true;
    };
    for (size_t i = 0; i < accs.size(); ++i) {
        const json::Value& a = accs[i];
        const int ct = int(a.num("componentType")), comps = typeComps(a.str("type"));
        if (!compSize(ct)) bad("accessor " + std::to_string(i) + "'s componentType is not one of glTF's");
        if (!comps) bad("accessor " + std::to_string(i) + "'s type is not one of glTF's");
        if (!a.get("count") || a.num("count") < 1) bad("accessor " + std::to_string(i) + " has no count (at least 1)");
        const int vi = int(a.num("bufferView", -1));
        if (a.get("bufferView") && (vi < 0 || vi >= int(views.size()))) {
            bad("accessor " + std::to_string(i) + "'s bufferView is out of range");
            continue;
        }
        if (vi >= 0 && compSize(ct) && comps) {
            const json::Value& v = views[size_t(vi)];
            const double es = compSize(ct) * comps;
            const double stride = v.get("byteStride") ? v.num("byteStride") : es;
            if (std::fmod(a.num("byteOffset") + v.num("byteOffset"), compSize(ct)) != 0) bad("accessor " + std::to_string(i) + " is not aligned to its component size");
            if (a.num("byteOffset") + stride * (a.num("count") - 1) + es > v.num("byteLength")) bad("accessor " + std::to_string(i) + " runs past its bufferView");
        }
    }
    // meshes
    for (size_t mi = 0; mi < meshes.size(); ++mi) {
        const json::Value* prims = meshes[mi].get("primitives");
        if (!prims || !prims->isArray() || prims->items.empty()) {
            bad("mesh " + std::to_string(mi) + " has no primitives");
            continue;
        }
        for (const json::Value& p : prims->items) {
            const json::Value* at = p.get("attributes");
            const json::Value* pos = at ? at->get("POSITION") : nullptr;
            if (!pos) {
                bad("mesh " + std::to_string(mi) + ": a primitive has no POSITION");
                continue;
            }
            const int pa = int(pos->n);
            if (pa < 0 || pa >= int(accs.size())) {
                bad("mesh " + std::to_string(mi) + ": POSITION is out of range");
                continue;
            }
            const json::Value& A = accs[size_t(pa)];
            const json::Value *mn = A.get("min"), *mx = A.get("max");
            std::vector<double> xyz;
            int comps = 0;
            if (!mn || !mx || mn->items.size() != 3 || mx->items.size() != 3) bad("mesh " + std::to_string(mi) + ": POSITION has no min / max of 3 numbers");
            else if (accessorFloats(pa, xyz, comps) && comps == 3) {
                double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
                for (size_t k = 0; k < xyz.size(); ++k) lo[k % 3] = std::min(lo[k % 3], xyz[k]), hi[k % 3] = std::max(hi[k % 3], xyz[k]);
                for (int k = 0; k < 3; ++k)
                    if (std::abs(float(lo[k]) - float(mn->items[size_t(k)].n)) > 0 || std::abs(float(hi[k]) - float(mx->items[size_t(k)].n)) > 0) {
                        bad("mesh " + std::to_string(mi) + ": POSITION's min / max are not its data's");
                        break;
                    }
            }
            if (const json::Value* na = at->get("NORMAL")) {
                std::vector<double> nv;
                int nc = 0;
                if (int(na->n) < 0 || int(na->n) >= int(accs.size()) || !accessorFloats(int(na->n), nv, nc) || nc != 3) bad("mesh " + std::to_string(mi) + ": NORMAL cannot be read");
                else
                    for (size_t k = 0; k + 2 < nv.size(); k += 3)
                        if (std::abs(std::sqrt(nv[k] * nv[k] + nv[k + 1] * nv[k + 1] + nv[k + 2] * nv[k + 2]) - 1) > 1e-3) {
                            bad("mesh " + std::to_string(mi) + ": a NORMAL is not of unit length");
                            break;
                        }
            }
            // Card UVMAT: texture coordinates, one a vertex, two numbers each, all finite.
            if (const json::Value* ta = at->get("TEXCOORD_0")) {
                std::vector<double> tv;
                int tc = 0;
                if (int(ta->n) < 0 || int(ta->n) >= int(accs.size()) || !accessorFloats(int(ta->n), tv, tc) || tc != 2) bad("mesh " + std::to_string(mi) + ": TEXCOORD_0 cannot be read");
                else {
                    if (double(tv.size() / 2) != A.num("count")) bad("mesh " + std::to_string(mi) + ": TEXCOORD_0 has not one pair a vertex");
                    for (double x : tv)
                        if (!std::isfinite(x)) {
                            bad("mesh " + std::to_string(mi) + ": a TEXCOORD_0 is not a number");
                            break;
                        }
                    ++c.uvMeshes;
                }
            }
            if (const json::Value* ii = p.get("indices")) {
                std::vector<double> idx;
                int ic = 0;
                const int ia = int(ii->n);
                if (ia < 0 || ia >= int(accs.size())) bad("mesh " + std::to_string(mi) + ": indices out of range");
                else {
                    const int ct = int(accs[size_t(ia)].num("componentType"));
                    if (ct != 5121 && ct != 5123 && ct != 5125) bad("mesh " + std::to_string(mi) + ": indices are not unsigned integers");
                    if (accessorFloats(ia, idx, ic)) {
                        const double nv = A.num("count");
                        for (double x : idx)
                            if (x >= nv) {
                                bad("mesh " + std::to_string(mi) + ": an index is past the vertex count");
                                break;
                            }
                        if (int(p.num("mode", 4)) == 4 && idx.size() % 3) bad("mesh " + std::to_string(mi) + ": triangle indices are not a multiple of 3");
                    }
                }
            }
            if (p.get("material") && (int(p.num("material")) < 0 || int(p.num("material")) >= int(mats.size()))) bad("mesh " + std::to_string(mi) + ": material out of range");
        }
    }
    for (size_t i = 0; i < mats.size(); ++i)
        if (const json::Value* pbr = mats[i].get("pbrMetallicRoughness"))
            if (const json::Value* bc = pbr->get("baseColorFactor"))
                for (const auto& v : bc->items)
                    if (v.n < 0 || v.n > 1) bad("material " + std::to_string(i) + "'s baseColorFactor is out of 0..1");
    // Card UVMAT: images in the file and of a kind glTF allows, textures and what the materials point at in range.
    {
        const auto &images = arr("images"), &textures = arr("textures"), &samplers = arr("samplers");
        c.images = int(images.size()), c.textures = int(textures.size());
        for (size_t i = 0; i < images.size(); ++i) {
            const json::Value& im = images[i];
            std::string bytes;
            if (im.get("bufferView")) {
                const int vi = int(im.num("bufferView", -1));
                const std::string mime = im.str("mimeType");
                if (mime != "image/png" && mime != "image/jpeg") bad("image " + std::to_string(i) + "'s mimeType is not image/png or image/jpeg");
                if (vi < 0 || vi >= int(views.size())) {
                    bad("image " + std::to_string(i) + "'s bufferView is out of range");
                    continue;
                }
                const json::Value& v = views[size_t(vi)];
                if (v.get("target")) bad("image " + std::to_string(i) + "'s bufferView has a target (only vertex data has one)");
                const int b = int(v.num("buffer", -1));
                if (b >= 0 && b < int(data.size()) && v.num("byteOffset") + v.num("byteLength") <= double(data[size_t(b)].size()))
                    bytes = data[size_t(b)].substr(size_t(v.num("byteOffset")), size_t(v.num("byteLength")));
            } else if (!im.str("uri").empty()) {
                const auto f = std::filesystem::u8path(path).parent_path() / std::filesystem::u8path(im.str("uri"));
                if (!readFile(f.string(), bytes)) bad("image " + std::to_string(i) + "'s file " + im.str("uri") + " is missing");
            } else
                bad("image " + std::to_string(i) + " has neither a bufferView nor a uri");
            const bool png = bytes.size() > 8 && bytes.compare(0, 4, "\x89PNG") == 0, jpeg = bytes.size() > 3 && std::uint8_t(bytes[0]) == 0xff && std::uint8_t(bytes[1]) == 0xd8;
            if (!bytes.empty() && !png && !jpeg) bad("image " + std::to_string(i) + " is neither a PNG nor a JPEG");
        }
        for (size_t i = 0; i < textures.size(); ++i) {
            const int src = int(textures[i].num("source", -1));
            if (src < 0 || src >= int(images.size())) bad("texture " + std::to_string(i) + "'s source is out of range");
            if (textures[i].get("sampler") && (int(textures[i].num("sampler")) < 0 || int(textures[i].num("sampler")) >= int(samplers.size())))
                bad("texture " + std::to_string(i) + "'s sampler is out of range");
        }
        auto textureRef = [&](const json::Value* holder, const char* key, size_t mi) {
            const json::Value* r = holder ? holder->get(key) : nullptr;
            if (!r) return;
            const int ti = int(r->num("index", -1));
            if (ti < 0 || ti >= int(textures.size())) bad("material " + std::to_string(mi) + "'s " + key + " is out of range");
            else ++c.textureUses;
        };
        for (size_t i = 0; i < mats.size(); ++i) {
            const json::Value* pbr = mats[i].get("pbrMetallicRoughness");
            textureRef(pbr, "baseColorTexture", i);
            textureRef(pbr, "metallicRoughnessTexture", i);
            textureRef(&mats[i], "normalTexture", i);
            textureRef(&mats[i], "occlusionTexture", i);
        }
    }
    // nodes: one parent at most, no cycles, mesh in range
    std::vector<int> parents(nodes.size(), 0);
    std::vector<int> uses(meshes.size(), 0);
    for (size_t i = 0; i < nodes.size(); ++i) {
        const json::Value& n = nodes[i];
        if (const json::Value* m = n.get("mesh")) {
            const int mi = int(m->n);
            if (mi < 0 || mi >= int(meshes.size())) bad("node " + std::to_string(i) + "'s mesh is out of range");
            else ++uses[size_t(mi)], ++c.meshNodes;
        }
        if (const json::Value* m = n.get("matrix"); m && m->items.size() != 16) bad("node " + std::to_string(i) + "'s matrix is not 16 numbers");
        if (const json::Value* kids = n.get("children"))
            for (const auto& k : kids->items) {
                const int ki = int(k.n);
                if (ki < 0 || ki >= int(nodes.size())) bad("node " + std::to_string(i) + " has a child out of range");
                else if (ki == int(i)) bad("node " + std::to_string(i) + " is its own child");
                else ++parents[size_t(ki)];
            }
    }
    for (size_t i = 0; i < parents.size(); ++i)
        if (parents[i] > 1) bad("node " + std::to_string(i) + " has " + std::to_string(parents[i]) + " parents");
    for (int u : uses) {
        c.sharedMeshes += u > 1 ? 1 : 0;
        c.maxMeshUses = std::max(c.maxMeshUses, u);
    }
    if (scenes.empty()) bad("there is no scene");
    // mesh nodes in the walk order (scene roots, children in order), with their POSITION bounds
    std::set<int> onPath;
    std::function<void(int)> walk = [&](int ni) {
        if (ni < 0 || ni >= int(nodes.size()) || onPath.count(ni)) {
            if (onPath.count(ni)) bad("the nodes have a cycle");
            return;
        }
        onPath.insert(ni);
        const json::Value& n = nodes[size_t(ni)];
        if (const json::Value* m = n.get("mesh"); m && int(m->n) >= 0 && int(m->n) < int(meshes.size())) {
            GltfCheck::Node e;
            e.name = n.str("name");
            e.mesh = int(m->n);
            if (const json::Value* prims = meshes[size_t(e.mesh)].get("primitives"); prims && !prims->items.empty())
                if (const json::Value* at = prims->items[0].get("attributes"))
                    if (const json::Value* pos = at->get("POSITION"); pos && int(pos->n) >= 0 && int(pos->n) < int(accs.size())) {
                        const json::Value& A = accs[size_t(pos->n)];
                        if (A.get("min") && A.get("max") && A.get("min")->items.size() == 3 && A.get("max")->items.size() == 3) {
                            e.min = ON_3dPoint(A.get("min")->items[0].n, A.get("min")->items[1].n, A.get("min")->items[2].n);
                            e.max = ON_3dPoint(A.get("max")->items[0].n, A.get("max")->items[1].n, A.get("max")->items[2].n);
                        }
                    }
            c.meshNodeList.push_back(e);
        }
        if (const json::Value* kids = n.get("children"))
            for (const auto& k : kids->items) walk(int(k.n));
        onPath.erase(ni);
    };
    if (!scenes.empty()) {
        const int si = int(root.num("scene", 0));
        if (si < 0 || si >= int(scenes.size())) bad("scene is out of range");
        else if (const json::Value* sn = scenes[size_t(si)].get("nodes"))
            for (const auto& k : sn->items) {
                if (int(k.n) >= 0 && int(k.n) < int(parents.size()) && parents[size_t(k.n)]) bad("a scene root is another node's child");
                walk(int(k.n));
            }
    }
    c.ok = c.problems.empty();
    return c;
}

// ------------------------------------------------------------------------------------------------ the .usda reader
namespace {

struct UValue {
    enum class T { None, Num, Str, Path, Word, Nums, Strs, Dict, Asset } t = T::None;
    double n = 0;
    std::string s;
    std::string target;  // Asset: the prim path after it (@a.usda@</Prim>), empty for the layer's defaultPrim
    std::vector<double> nums;
    std::vector<std::string> strs;
};

struct UPrim {
    std::string spec, type, name;
    std::map<std::string, UValue> attrs;
    std::map<std::string, UValue> meta;
    std::vector<UPrim> kids;
};

class UsdaParser {
public:
    explicit UsdaParser(const std::string& t) : s(t) {}
    std::string error;
    std::map<std::string, UValue> layerMeta;
    std::vector<UPrim> roots;

    bool parse()
    {
        if (s.compare(0, 5, "#usda") != 0) return fail("it does not start with #usda (not a USD text file)");
        i = s.find('\n');
        if (i == std::string::npos) return true;
        space();
        if (peek('(')) {
            ++i;
            if (!metadata(layerMeta)) return false;
        }
        for (;;) {
            space();
            if (i >= s.size()) return true;
            UPrim p;
            if (!prim(p, 0)) return false;
            roots.push_back(std::move(p));
        }
    }

private:
    const std::string& s;
    size_t i = 0;
    bool fail(const std::string& why)
    {
        if (error.empty()) {
            const size_t line = size_t(std::count(s.begin(), s.begin() + std::ptrdiff_t(std::min(i, s.size())), '\n')) + 1;
            error = why + " (line " + std::to_string(line) + ")";
        }
        return false;
    }
    void space()
    {
        for (;;) {
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            if (i < s.size() && s[i] == '#') {
                while (i < s.size() && s[i] != '\n') ++i;
                continue;
            }
            return;
        }
    }
    bool peek(char c) const { return i < s.size() && s[i] == c; }
    std::string word()
    {
        space();
        const size_t b = i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || s[i] == ':' || s[i] == '.' || s[i] == '[' || s[i] == ']'))
            ++i;
        return s.substr(b, i - b);
    }
    bool string(std::string& out)
    {
        space();
        if (!peek('"') && !peek('\'')) return fail("a string was expected");
        const char q = s[i];
        if (s.compare(i, 3, std::string(3, q)) == 0) {
            const size_t e = s.find(std::string(3, q), i + 3);
            if (e == std::string::npos) return fail("a string is not closed");
            out = s.substr(i + 3, e - i - 3);
            i = e + 3;
            return true;
        }
        ++i;
        while (i < s.size() && s[i] != q) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                const char e = s[++i];
                out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
                ++i;
                continue;
            }
            out += s[i++];
        }
        if (!peek(q)) return fail("a string is not closed");
        ++i;
        return true;
    }
    bool skipBalanced(char open, char close)
    {
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                std::string dummy;
                if (!string(dummy)) return false;
                continue;
            }
            if (s[i] == open) ++depth;
            else if (s[i] == close && --depth == 0) return ++i, true;
            ++i;
        }
        return fail("a bracket is not closed");
    }
    bool number(double& out)
    {
        space();
        const char* b = s.c_str() + i;
        char* e = nullptr;
        out = std::strtod(b, &e);
        if (e == b) return fail("a number was expected");
        i += size_t(e - b);
        return true;
    }
    // Numbers in a tuple or nested tuples, appended flat.
    bool tuple(std::vector<double>& out)
    {
        space();
        if (!peek('(')) return fail("a tuple was expected");
        ++i;
        for (;;) {
            space();
            if (peek(')')) return ++i, true;
            if (peek('(')) {
                if (!tuple(out)) return false;
            } else {
                double x;
                if (!number(x)) return false;
                out.push_back(x);
            }
            space();
            if (peek(',')) ++i;
        }
    }
    bool value(UValue& v)
    {
        space();
        if (i >= s.size()) return fail("a value was expected");
        const char c = s[i];
        if (c == '"' || c == '\'') return v.t = UValue::T::Str, string(v.s);
        if (c == '<') {
            const size_t e = s.find('>', i);
            if (e == std::string::npos) return fail("a path is not closed");
            v.t = UValue::T::Path, v.s = s.substr(i + 1, e - i - 1), i = e + 1;
            return true;
        }
        if (c == '@') {  // card 71B: an asset path, @a.usda@ (or @@@a.usda@@@), maybe followed by a prim path
            const bool triple = s.compare(i, 3, "@@@") == 0;
            const size_t from = i + (triple ? 3 : 1);
            const size_t e = s.find(triple ? "@@@" : "@", from);
            if (e == std::string::npos) return fail("an asset path is not closed");
            v.t = UValue::T::Asset, v.s = s.substr(from, e - from), i = e + (triple ? 3 : 1);
            if (peek('<')) {
                const size_t pe = s.find('>', i);
                if (pe == std::string::npos) return fail("a path is not closed");
                v.target = s.substr(i + 1, pe - i - 1), i = pe + 1;
            }
            return true;
        }
        if (c == '(') return v.t = UValue::T::Nums, tuple(v.nums);
        if (c == '{') return v.t = UValue::T::Dict, skipBalanced('{', '}');
        if (c == '[') {
            ++i;
            v.t = UValue::T::Nums;
            for (;;) {
                space();
                if (peek(']')) return ++i, true;
                if (peek('(')) {
                    if (!tuple(v.nums)) return false;
                } else if (peek('"') || peek('\'')) {
                    v.t = UValue::T::Strs;
                    std::string x;
                    if (!string(x)) return false;
                    v.strs.push_back(x);
                } else if (peek('<')) {
                    v.t = UValue::T::Strs;
                    UValue p;
                    if (!value(p)) return false;
                    v.strs.push_back(p.s);
                } else {
                    double x;
                    if (!number(x)) return false;
                    v.nums.push_back(x);
                }
                space();
                if (peek(',')) ++i;
            }
        }
        if (c == '-' || c == '+' || c == '.' || std::isdigit(static_cast<unsigned char>(c))) return v.t = UValue::T::Num, number(v.n);
        v.t = UValue::T::Word;
        v.s = word();
        if (v.s.empty()) return fail("a value was expected");
        return true;
    }
    // ( key = value  [prepend|append|...] key = value  "doc" ) up to and past the ')'.
    bool metadata(std::map<std::string, UValue>& out)
    {
        for (;;) {
            space();
            if (peek(')')) return ++i, true;
            if (peek('"')) {  // a doc string
                UValue v;
                if (!value(v)) return false;
                out["doc"] = v;
                continue;
            }
            std::string k = word();
            if (k == "prepend" || k == "append" || k == "add" || k == "delete" || k == "reorder") k = word();
            if (k.empty()) return fail("metadata was expected");
            space();
            if (!peek('=')) return fail("'=' was expected after " + k);
            ++i;
            UValue v;
            if (!value(v)) return false;
            out[k] = v;
            space();
            if (peek(';')) ++i;
        }
    }
    bool prim(UPrim& p, int depth)
    {
        if (depth > 200) return fail("prims are nested too deep");
        p.spec = word();
        if (p.spec != "def" && p.spec != "class" && p.spec != "over") return fail("def, class or over was expected, not \"" + p.spec + "\"");
        space();
        if (!peek('"')) p.type = word();
        if (!string(p.name)) return false;
        space();
        if (peek('(')) {
            ++i;
            if (!metadata(p.meta)) return false;
        }
        space();
        if (!peek('{')) return fail("'{' was expected for prim " + p.name);
        ++i;
        for (;;) {
            space();
            if (peek('}')) return ++i, true;
            if (i >= s.size()) return fail("prim " + p.name + " is not closed");
            const size_t at = i;
            const std::string first = word();
            if (first == "def" || first == "class" || first == "over") {
                i = at;
                UPrim k;
                if (!prim(k, depth + 1)) return false;
                p.kids.push_back(std::move(k));
                continue;
            }
            if (first == "variantSet") return fail("variant sets are not read by this minimal reader");
            // a property: [custom] [uniform|varying] type name [= value] [( metadata )]  or  [custom] rel name [= value]
            std::string w = first;
            if (w == "custom") w = word();
            if (w == "uniform" || w == "varying" || w == "config") w = word();
            std::string name;
            if (w == "rel") name = word();
            else name = word();
            if (name.empty()) return fail("a property name was expected in prim " + p.name);
            space();
            UValue v;
            if (peek('=')) {
                ++i;
                if (!value(v)) return false;
            }
            space();
            if (peek('(')) {
                ++i;
                std::map<std::string, UValue> m;
                if (!metadata(m)) return false;
            }
            p.attrs[name] = std::move(v);
        }
    }
};

const UPrim* findPath(const std::vector<UPrim>& roots, const std::string& path)
{
    const std::vector<UPrim>* level = &roots;
    const UPrim* hit = nullptr;
    size_t at = 1;
    while (at <= path.size()) {
        size_t e = path.find('/', at);
        if (e == std::string::npos) e = path.size();
        const std::string part = path.substr(at, e - at);
        hit = nullptr;
        for (const UPrim& p : *level)
            if (p.name == part) hit = &p;
        if (!hit) return nullptr;
        level = &hit->kids;
        at = e + 1;
    }
    return hit;
}

void countPrims(const std::vector<UPrim>& ps, UsdRead& out)
{
    for (const UPrim& p : ps) {
        ++out.prims;
        if (auto it = p.meta.find("instanceable"); it != p.meta.end() && it->second.s == "true") ++out.instanceable;
        if (p.type == "Material") ++out.materials;
        if (auto it = p.attrs.find("inputs:file"); it != p.attrs.end() && !it->second.s.empty())  // card UVMAT
            if (std::find(out.images.begin(), out.images.end(), it->second.s) == out.images.end()) out.images.push_back(it->second.s);
        countPrims(p.kids, out);
    }
}

// Card 71B: a layer read, and the folder its references are relative to (empty: references to other files not followed).
struct ULayer {
    std::string text;
    std::unique_ptr<UsdaParser> parser;
    std::string dir;
};

// A layer read from `text`; null with `error` when it cannot be parsed.
std::unique_ptr<ULayer> parseLayer(std::string text, const std::string& dir, std::string& error)
{
    auto L = std::make_unique<ULayer>();
    L->text = std::move(text);
    L->dir = dir;
    L->parser = std::make_unique<UsdaParser>(L->text);
    if (!L->parser->parse()) {
        error = L->parser->error;
        return nullptr;
    }
    return L;
}

bool readLayers(std::unique_ptr<ULayer> rootLayer, UsdRead& out, std::string* error)
{
    UsdaParser& up = *rootLayer->parser;
    out.upAxis = up.layerMeta.count("upAxis") ? up.layerMeta["upAxis"].s : "Y";  // USD's fallback is Y
    out.metersPerUnit = up.layerMeta.count("metersPerUnit") ? up.layerMeta["metersPerUnit"].n : 0.01;  // fallback: centimetres
    out.defaultPrim = up.layerMeta.count("defaultPrim") ? up.layerMeta["defaultPrim"].s : std::string();
    countPrims(up.roots, out);
    const double mpu = out.metersPerUnit;
    // Other files referenced (card 71B), each read once, by their whole path.
    std::map<std::string, std::unique_ptr<ULayer>> others;
    auto otherLayer = [&](const ULayer& from, const std::string& asset) -> const ULayer* {
        if (from.dir.empty()) {
            out.missing.push_back(asset + " (references to other files are followed only from a file read by its path)");
            return nullptr;
        }
        std::error_code ec;
        std::filesystem::path p = std::filesystem::u8path(from.dir) / std::filesystem::u8path(asset);
        p = std::filesystem::weakly_canonical(p, ec).lexically_normal();
        const std::string key = p.string();
        if (auto it = others.find(key); it != others.end()) return it->second.get();
        std::string bytes, why;
        std::unique_ptr<ULayer> L;
        if (!readFile(key, bytes)) why = "there is no file";
        else if (bytes.compare(0, 5, "#usda") != 0) why = "not a USD text file (only .usda is read)";
        else L = parseLayer(std::move(bytes), p.parent_path().string(), why);
        if (L) {
            ++out.layers;
            UsdRead counts;
            countPrims(L->parser->roots, counts);
            out.prims += counts.prims, out.instanceable += counts.instanceable, out.materials += counts.materials;
            const double m = L->parser->layerMeta.count("metersPerUnit") ? L->parser->layerMeta["metersPerUnit"].n : 0.01;
            if (std::abs(m - mpu) > 1e-12) out.problems.push_back(asset + " says metersPerUnit " + std::to_string(m) + ", the root " + std::to_string(mpu));
        } else
            out.missing.push_back(asset + ": " + why);
        return (others[key] = std::move(L)).get();
    };
    std::function<void(const UPrim&, const std::string&, const ON_Xform&, bool, int, const ULayer&)> walk = [&](const UPrim& p, const std::string& path, const ON_Xform& parent, bool inst, int depth, const ULayer& L) {
        if (depth > 64) return;
        const UPrim* ref = nullptr;
        const ULayer* refLayer = &L;
        if (auto it = p.meta.find("references"); it != p.meta.end() && it->second.t == UValue::T::Path) ref = findPath(L.parser->roots, it->second.s);
        else if (it != p.meta.end() && it->second.t == UValue::T::Asset) {
            // Card 71B: another file's prim (its defaultPrim unless a prim path follows); its own references are its file's.
            if ((refLayer = otherLayer(L, it->second.s))) {
                const auto& meta = refLayer->parser->layerMeta;
                const std::string target = !it->second.target.empty() ? it->second.target
                                           : meta.count("defaultPrim") ? "/" + meta.at("defaultPrim").s : std::string();
                ref = target.empty() ? nullptr : findPath(refLayer->parser->roots, target);
                if (!ref) out.missing.push_back(it->second.s + ": no prim " + (target.empty() ? std::string("(no defaultPrim)") : target));
            }
        }
        ON_Xform local = ON_Xform::IdentityTransformation;
        const UValue* m = p.attrs.count("xformOp:transform") ? &p.attrs.at("xformOp:transform") : ref && ref->attrs.count("xformOp:transform") ? &ref->attrs.at("xformOp:transform") : nullptr;
        if (m && m->nums.size() == 16)
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) local.m_xform[r][c] = m->nums[size_t(c * 4 + r)];
        const ON_Xform world = parent * local;
        const bool instance = inst || (p.meta.count("instanceable") && p.meta.at("instanceable").s == "true");
        if (p.type == "Mesh" || p.type == "BasisCurves") {
            UsdRead::Gprim g;
            g.path = path;
            g.type = p.type;
            g.name = p.attrs.count("userProperties:name") ? p.attrs.at("userProperties:name").s : p.name;
            g.underInstance = inst;
            g.subdivisionScheme = p.attrs.count("subdivisionScheme") ? p.attrs.at("subdivisionScheme").s : std::string("catmullClark");  // USD's fallback
            if (auto it = p.attrs.find("points"); it != p.attrs.end())
                for (size_t k = 0; k + 2 < it->second.nums.size(); k += 3) {
                    ON_3dPoint q(it->second.nums[k], it->second.nums[k + 1], it->second.nums[k + 2]);
                    q.Transform(world);
                    g.box.Set(q * mpu, true);
                }
            if (auto it = p.attrs.find("points"); it != p.attrs.end()) g.points = int(it->second.nums.size() / 3);
            // Card UVMAT: coordinates one a point, or numbered apart (primvars:st:indices, one a face corner, each in range).
            if (auto it = p.attrs.find("primvars:st"); it != p.attrs.end()) g.uvs = int(it->second.nums.size() / 2);
            if (auto it = p.attrs.find("primvars:st:indices"); it != p.attrs.end()) {
                g.uvIndices = int(it->second.nums.size());
                for (double c : it->second.nums) g.uvIndexPast = g.uvIndexPast || c < 0 || c >= g.uvs;
            }
            if (auto it = p.attrs.find("faceVertexIndices"); it != p.attrs.end()) g.corners = int(it->second.nums.size());
            if (auto it = p.attrs.find("faceVertexCounts"); it != p.attrs.end())
                for (double c : it->second.nums) g.triangles += std::max(0LL, (long long)c - 2);
            if (auto it = p.attrs.find("creaseLengths"); it != p.attrs.end()) g.creases = int(it->second.nums.size());
            out.gprims.push_back(g);
        }
        if (ref)
            for (const UPrim& k : ref->kids) walk(k, path + "/" + k.name, world, instance, depth + 1, *refLayer);
        for (const UPrim& k : p.kids)
            if (k.spec == "def") walk(k, path + "/" + k.name, world, instance, depth + 1, L);
    };
    for (const UPrim& r : up.roots)
        if (r.spec == "def") walk(r, "/" + r.name, ON_Xform::IdentityTransformation, false, 0, *rootLayer);
    if (!out.missing.empty() && error) *error = "a referenced file could not be read: " + out.missing.front();
    return true;
}

}  // namespace

bool readUsdaText(const std::string& text, UsdRead& out, std::string* error)
{
    std::string why;
    auto L = parseLayer(text, std::string(), why);
    if (!L) {
        out.problems.push_back(why);
        if (error) *error = why;
        return false;
    }
    return readLayers(std::move(L), out, error);
}

namespace {

// A .usda read by its path: references to other files followed from its folder (card 71B).
bool readUsdaFile(std::string text, const std::string& path, UsdRead& out, std::string* error)
{
    std::string why;
    auto L = parseLayer(std::move(text), std::filesystem::u8path(path).parent_path().string(), why);
    if (!L) {
        out.problems.push_back(why);
        if (error) *error = why;
        return false;
    }
    return readLayers(std::move(L), out, error);
}

}  // namespace

bool readUsd(const std::string& path, UsdRead& out, std::string* error)
{
    std::string bytes;
    if (!readFile(path, bytes)) {
        if (error) *error = "there is no file " + path;
        return false;
    }
    if (bytes.size() >= 4 && le32(bytes, 0) == 0x04034b50u) {  // a usdz package (a zip)
        out.usdz = true;
        if (bytes.size() < 30) {
            if (error) *error = "the usdz is cut short";
            return false;
        }
        const std::uint16_t method = le16(bytes, 8), nameLen = le16(bytes, 26), extraLen = le16(bytes, 28);
        const std::uint32_t size = le32(bytes, 18);
        const size_t at = 30 + size_t(nameLen) + extraLen;
        const std::string name = bytes.substr(30, nameLen);
        if (method != 0) out.packageProblems.push_back("its first file is compressed (a usdz stores its files uncompressed)");
        if (at % 64) out.packageProblems.push_back("its first file's data starts at byte " + std::to_string(at) + ", not a multiple of 64");
        const std::string ext = name.size() > 5 ? name.substr(name.rfind('.') + 1) : std::string();
        if (ext != "usda" && ext != "usdc" && ext != "usd") out.packageProblems.push_back("its first file (" + name + ") is not a USD layer");
        if (at + size > bytes.size()) {
            if (error) *error = "the usdz's first file runs past its end";
            return false;
        }
        if (ext == "usdc") {
            if (error) *error = "its layer is binary (usdc), which this minimal reader does not read";
            return false;
        }
        // Card UVMAT: the files after the layer (the materials' images), each stored and 64-byte aligned.
        out.packageFiles.push_back(name);
        for (size_t h = at + size; h + 30 <= bytes.size() && le32(bytes, h) == 0x04034b50u;) {
            const std::uint16_t m = le16(bytes, h + 8), nl = le16(bytes, h + 26), el = le16(bytes, h + 28);
            const std::uint32_t sz = le32(bytes, h + 18);
            const size_t dat = h + 30 + size_t(nl) + el;
            const std::string nm = bytes.substr(h + 30, nl);
            if (dat + sz > bytes.size()) {
                out.packageProblems.push_back("its file " + nm + " runs past the package's end");
                break;
            }
            if (m != 0) out.packageProblems.push_back("its file " + nm + " is compressed (a usdz stores its files uncompressed)");
            if (dat % 64) out.packageProblems.push_back("its file " + nm + "'s data starts at byte " + std::to_string(dat) + ", not a multiple of 64");
            out.packageFiles.push_back(nm);
            h = dat + sz;
        }
        if (!readUsdaText(bytes.substr(at, size), out, error)) return false;
        for (const std::string& im : out.images) {
            const std::string inside = im.rfind("./", 0) == 0 ? im.substr(2) : im;
            if (std::find(out.packageFiles.begin(), out.packageFiles.end(), inside) == out.packageFiles.end()) out.missingImages.push_back(im);
        }
        return true;
    }
    if (!readUsdaFile(std::move(bytes), path, out, error)) return false;
    for (const std::string& im : out.images) {  // card UVMAT: the images beside the file
        std::error_code ec;
        if (!std::filesystem::exists(std::filesystem::u8path(path).parent_path() / std::filesystem::u8path(im), ec)) out.missingImages.push_back(im);
    }
    return true;
}

}  // namespace dn

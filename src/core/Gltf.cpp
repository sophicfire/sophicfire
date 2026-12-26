// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39N: DNURBS's own glTF 2.0 reader (see Gltf.h). Written from the glTF 2.0 specification (Khronos); no code of any
// glTF library is used.
#include "Gltf.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

namespace dn {

namespace {

// ---- a small JSON reader (objects, arrays, numbers, strings, true / false / null)
struct Json {
    enum class T { Null, Bool, Num, Str, Arr, Obj } t = T::Null;
    double num = 0;
    bool b = false;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    const Json* get(const char* k) const
    {
        for (const auto& [n, v] : obj)
            if (n == k) return &v;
        return nullptr;
    }
    double number(const char* k, double fallback) const
    {
        const Json* v = get(k);
        return v && v->t == T::Num ? v->num : fallback;
    }
    int integer(const char* k, int fallback) const { return int(number(k, fallback)); }
    std::string text(const char* k) const
    {
        const Json* v = get(k);
        return v && v->t == T::Str ? v->str : std::string();
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& s) : m_s(s) {}
    bool value(Json& out, int depth = 0)
    {
        if (depth > 64) return false;
        space();
        if (m_i >= m_s.size()) return false;
        const char c = m_s[m_i];
        if (c == '{') {
            out.t = Json::T::Obj;
            ++m_i;
            space();
            if (peek('}')) return ++m_i, true;
            for (;;) {
                space();
                std::string k;
                if (!string(k)) return false;
                space();
                if (!peek(':')) return false;
                ++m_i;
                Json v;
                if (!value(v, depth + 1)) return false;
                out.obj.emplace_back(std::move(k), std::move(v));
                space();
                if (peek(',')) {
                    ++m_i;
                    continue;
                }
                if (peek('}')) return ++m_i, true;
                return false;
            }
        }
        if (c == '[') {
            out.t = Json::T::Arr;
            ++m_i;
            space();
            if (peek(']')) return ++m_i, true;
            for (;;) {
                Json v;
                if (!value(v, depth + 1)) return false;
                out.arr.push_back(std::move(v));
                space();
                if (peek(',')) {
                    ++m_i;
                    continue;
                }
                if (peek(']')) return ++m_i, true;
                return false;
            }
        }
        if (c == '"') {
            out.t = Json::T::Str;
            return string(out.str);
        }
        if (word("true")) return out.t = Json::T::Bool, out.b = true, true;
        if (word("false")) return out.t = Json::T::Bool, out.b = false, true;
        if (word("null")) return out.t = Json::T::Null, true;
        const char* start = m_s.c_str() + m_i;
        char* end = nullptr;
        out.num = std::strtod(start, &end);
        if (end == start) return false;
        out.t = Json::T::Num;
        m_i += size_t(end - start);
        return true;
    }

private:
    const std::string& m_s;
    size_t m_i = 0;
    void space()
    {
        while (m_i < m_s.size() && std::isspace((unsigned char)m_s[m_i])) ++m_i;
    }
    bool peek(char c) const { return m_i < m_s.size() && m_s[m_i] == c; }
    bool word(const char* w)
    {
        const size_t n = std::strlen(w);
        if (m_s.compare(m_i, n, w) != 0) return false;
        m_i += n;
        return true;
    }
    bool string(std::string& out)
    {
        if (!peek('"')) return false;
        ++m_i;
        while (m_i < m_s.size()) {
            const char c = m_s[m_i++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (m_i >= m_s.size()) return false;
            const char e = m_s[m_i++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (m_i + 4 > m_s.size()) return false;
                const unsigned cp = unsigned(std::strtoul(m_s.substr(m_i, 4).c_str(), nullptr, 16));
                m_i += 4;
                if (cp < 0x80) out += char(cp);
                else if (cp < 0x800) out += char(0xc0 | (cp >> 6)), out += char(0x80 | (cp & 0x3f));
                else out += char(0xe0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3f)), out += char(0x80 | (cp & 0x3f));
                break;
            }
            default: out += e;
            }
        }
        return false;
    }
};

std::string base64Decode(const std::string& in)
{
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    std::string out;
    out.reserve(in.size() * 3 / 4);
    unsigned buf = 0;
    int bits = 0;
    for (char c : in) {
        const int v = val(c);
        if (v < 0) continue;
        buf = (buf << 6) | unsigned(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((buf >> bits) & 0xff);
        }
    }
    return out;
}

std::string percentDecode(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) {
            out += char(std::strtoul(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else out += s[i];
    }
    return out;
}

std::uint32_t u32(const std::string& b, size_t at)
{
    std::uint32_t v = 0;
    for (int k = 3; k >= 0; --k) v = (v << 8) | std::uint8_t(b[at + size_t(k)]);
    return v;
}

struct Reader {
    Json root;
    std::vector<std::string> buffers;
    std::string error;

    // An accessor's values as doubles, `comps` per element (normalized integers to 0..1 or -1..1).
    bool accessor(int index, std::vector<double>& out, int& comps)
    {
        const Json* accs = root.get("accessors");
        if (!accs || index < 0 || index >= int(accs->arr.size())) return error = "an accessor is missing", false;
        const Json& a = accs->arr[size_t(index)];
        const std::string type = a.text("type");
        comps = type == "SCALAR" ? 1 : type == "VEC2" ? 2 : type == "VEC3" ? 3 : type == "VEC4" ? 4 : type == "MAT4" ? 16 : 0;
        if (!comps) return error = "an accessor of type " + type + " is not read", false;
        const int ct = a.integer("componentType", 0);
        const size_t csize = ct == 5120 || ct == 5121 ? 1 : ct == 5122 || ct == 5123 ? 2 : ct == 5125 || ct == 5126 ? 4 : 0;
        if (!csize) return error = "an accessor's component type is not read", false;
        const size_t count = size_t(std::max(0.0, a.number("count", 0)));
        const bool normalized = a.get("normalized") && a.get("normalized")->b;
        out.assign(count * size_t(comps), 0.0);
        if (a.get("sparse")) return error = "sparse accessors are not read", false;
        const Json* bvi = a.get("bufferView");
        if (!bvi) return true;  // all zeros
        const Json* views = root.get("bufferViews");
        const int vi = int(bvi->num);
        if (!views || vi < 0 || vi >= int(views->arr.size())) return error = "a buffer view is missing", false;
        const Json& v = views->arr[size_t(vi)];
        const int bi = v.integer("buffer", -1);
        if (bi < 0 || bi >= int(buffers.size())) return error = "a buffer is missing", false;
        const std::string& buf = buffers[size_t(bi)];
        const size_t start = size_t(v.number("byteOffset", 0)) + size_t(a.number("byteOffset", 0));
        const size_t elem = csize * size_t(comps);
        const size_t stride = v.get("byteStride") ? size_t(v.number("byteStride", 0)) : elem;
        if (count && start + stride * (count - 1) + elem > buf.size()) return error = "an accessor runs past its buffer", false;
        for (size_t i = 0; i < count; ++i)
            for (int c = 0; c < comps; ++c) {
                const char* p = buf.data() + start + stride * i + csize * size_t(c);
                double x = 0;
                switch (ct) {
                case 5120: x = double(std::int8_t(*p)), x = normalized ? std::max(x / 127.0, -1.0) : x; break;
                case 5121: x = double(std::uint8_t(*p)), x = normalized ? x / 255.0 : x; break;
                case 5122: {
                    std::int16_t s;
                    std::memcpy(&s, p, 2);
                    x = normalized ? std::max(s / 32767.0, -1.0) : s;
                    break;
                }
                case 5123: {
                    std::uint16_t s;
                    std::memcpy(&s, p, 2);
                    x = normalized ? s / 65535.0 : s;
                    break;
                }
                case 5125: {
                    std::uint32_t s;
                    std::memcpy(&s, p, 4);
                    x = s;
                    break;
                }
                case 5126: {
                    float f;
                    std::memcpy(&f, p, 4);
                    x = f;
                    break;
                }
                }
                out[i * size_t(comps) + size_t(c)] = x;
            }
        return true;
    }

    // The materials a mesh's triangle primitives use, each once, in the order they come (-1: none).
    std::vector<int> materialsOf(int meshIndex) const
    {
        std::vector<int> used;
        const Json* meshes = root.get("meshes");
        if (!meshes || meshIndex < 0 || meshIndex >= int(meshes->arr.size())) return used;
        const Json* prims = meshes->arr[size_t(meshIndex)].get("primitives");
        if (!prims) return used;
        for (const Json& p : prims->arr) {
            const int mode = p.integer("mode", 4);
            if (mode != 4 && mode != 5 && mode != 6) continue;
            const int mi = p.integer("material", -1);
            if (std::find(used.begin(), used.end(), mi) == used.end()) used.push_back(mi);
        }
        return used;
    }

    // One glTF mesh's triangle primitives appended to `m`, moved by `xf`. False only on a broken file. `only`: just the
    // primitives of this material (kAllMaterials: all of them).
    static constexpr int kAllMaterials = -1000;
    bool addMesh(int meshIndex, const ON_Xform& xf, ON_Mesh& m, int only = kAllMaterials)
    {
        const Json* meshes = root.get("meshes");
        if (!meshes || meshIndex < 0 || meshIndex >= int(meshes->arr.size())) return error = "a mesh is missing", false;
        const Json* prims = meshes->arr[size_t(meshIndex)].get("primitives");
        if (!prims) return true;
        for (const Json& p : prims->arr) {
            const int mode = p.integer("mode", 4);
            if (mode != 4 && mode != 5 && mode != 6) continue;  // points and lines
            if (only != kAllMaterials && p.integer("material", -1) != only) continue;
            const Json* attrs = p.get("attributes");
            const Json* pos = attrs ? attrs->get("POSITION") : nullptr;
            if (!pos) continue;
            std::vector<double> xyz;
            int comps = 0;
            if (!accessor(int(pos->num), xyz, comps) || comps != 3) return error.empty() ? (error = "POSITION is not 3 numbers", false) : false;
            const size_t nv = xyz.size() / 3;
            std::vector<double> col;
            int ccomps = 0;
            if (const Json* c = attrs->get("COLOR_0"))
                if (!accessor(int(c->num), col, ccomps) || (ccomps != 3 && ccomps != 4) || col.size() / size_t(ccomps) != nv) col.clear();
            // Card UVMAT: texture coordinates are kept (glTF's v runs down from the image's top: turned over).
            std::vector<double> st;
            int tcomps = 0;
            if (const Json* c = attrs->get("TEXCOORD_0"))
                if (!accessor(int(c->num), st, tcomps) || tcomps != 2 || st.size() / 2 != nv) st.clear();
            std::vector<std::uint32_t> idx;
            if (const Json* ii = p.get("indices")) {
                std::vector<double> raw;
                int ic = 0;
                if (!accessor(int(ii->num), raw, ic)) return false;
                idx.reserve(raw.size());
                for (double d : raw) idx.push_back(std::uint32_t(d));
            } else {
                idx.resize(nv);
                for (size_t i = 0; i < nv; ++i) idx[i] = std::uint32_t(i);
            }
            const int base = m.VertexCount();
            const bool colours = !col.empty() && (base == 0 || m.HasVertexColors());
            const bool coords = !st.empty() && (base == 0 || m.m_T.Count() == base);
            for (size_t i = 0; i < nv; ++i) {
                ON_3dPoint q(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]);
                q.Transform(xf);
                m.m_V.Append(ON_3fPoint(q));
                if (colours) {
                    auto ch = [&](int k) { return int(std::lround(std::clamp(col[i * size_t(ccomps) + size_t(k)], 0.0, 1.0) * 255)); };
                    m.m_C.Append(ON_Color(ch(0), ch(1), ch(2)));
                }
                if (coords) m.m_T.Append(ON_2fPoint(float(st[2 * i]), float(1 - st[2 * i + 1])));
            }
            if (!colours && m.m_C.Count()) m.m_C.SetCount(0);  // colours only when every part has them
            if (!coords && m.m_T.Count()) m.m_T.SetCount(0);   // and coordinates
            auto tri = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
                if (a >= nv || b >= nv || c >= nv || a == b || b == c || a == c) return;
                m.SetTriangle(m.FaceCount(), base + int(a), base + int(b), base + int(c));
            };
            if (mode == 4)
                for (size_t i = 0; i + 2 < idx.size(); i += 3) tri(idx[i], idx[i + 1], idx[i + 2]);
            else if (mode == 5)
                for (size_t i = 0; i + 2 < idx.size(); ++i) i % 2 ? tri(idx[i + 1], idx[i], idx[i + 2]) : tri(idx[i], idx[i + 1], idx[i + 2]);
            else
                for (size_t i = 1; i + 1 < idx.size(); ++i) tri(idx[0], idx[i], idx[i + 1]);
        }
        return true;
    }
};

ON_Xform nodeTransform(const Json& n)
{
    ON_Xform xf = ON_Xform::IdentityTransformation;
    if (const Json* m = n.get("matrix"); m && m->arr.size() == 16) {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) xf.m_xform[r][c] = m->arr[size_t(c * 4 + r)].num;  // column-major
        return xf;
    }
    ON_Xform t = ON_Xform::IdentityTransformation, r = ON_Xform::IdentityTransformation, s = ON_Xform::IdentityTransformation;
    if (const Json* v = n.get("translation"); v && v->arr.size() == 3) t = ON_Xform::TranslationTransformation(v->arr[0].num, v->arr[1].num, v->arr[2].num);
    if (const Json* v = n.get("scale"); v && v->arr.size() == 3) s = ON_Xform::DiagonalTransformation(v->arr[0].num, v->arr[1].num, v->arr[2].num);
    if (const Json* v = n.get("rotation"); v && v->arr.size() == 4) {
        double x = v->arr[0].num, y = v->arr[1].num, z = v->arr[2].num, w = v->arr[3].num;
        const double len = std::sqrt(x * x + y * y + z * z + w * w);
        if (len > 0) x /= len, y /= len, z /= len, w /= len;
        r.m_xform[0][0] = 1 - 2 * (y * y + z * z), r.m_xform[0][1] = 2 * (x * y - z * w), r.m_xform[0][2] = 2 * (x * z + y * w);
        r.m_xform[1][0] = 2 * (x * y + z * w), r.m_xform[1][1] = 1 - 2 * (x * x + z * z), r.m_xform[1][2] = 2 * (y * z - x * w);
        r.m_xform[2][0] = 2 * (x * z - y * w), r.m_xform[2][1] = 2 * (y * z + x * w), r.m_xform[2][2] = 1 - 2 * (x * x + y * y);
    }
    return t * r * s;
}

}  // namespace

ON_Xform gltfYUpToZUp()
{
    ON_Xform xf = ON_Xform::IdentityTransformation;
    xf.m_xform[1][1] = 0, xf.m_xform[1][2] = -1;
    xf.m_xform[2][1] = 1, xf.m_xform[2][2] = 0;
    return xf;
}

namespace {
bool readGltfInto(const std::string& path, std::vector<GltfMesh>& out, GltfScene* scene, std::string* error);
}

bool readGltf(const std::string& path, std::vector<GltfMesh>& out, std::string* error) { return readGltfInto(path, out, nullptr, error); }

bool readGltfScene(const std::string& path, GltfScene& out, std::string* error) { return readGltfInto(path, out.meshes, &out, error); }

namespace {

// The buffer view's bytes (an image inside the file).
bool viewBytes(const Reader& rd, int vi, std::string& out)
{
    const Json* views = rd.root.get("bufferViews");
    if (!views || vi < 0 || vi >= int(views->arr.size())) return false;
    const Json& v = views->arr[size_t(vi)];
    const int bi = v.integer("buffer", -1);
    if (bi < 0 || bi >= int(rd.buffers.size())) return false;
    const std::string& buf = rd.buffers[size_t(bi)];
    const size_t start = size_t(std::max(0.0, v.number("byteOffset", 0))), len = size_t(std::max(0.0, v.number("byteLength", 0)));
    if (start + len > buf.size()) return false;
    out = buf.substr(start, len);
    return true;
}

// The file's images and materials.
void readMaterials(const Reader& rd, const std::filesystem::path& folder, GltfScene& scene)
{
    if (const Json* images = rd.root.get("images")) {
        for (size_t i = 0; i < images->arr.size(); ++i) {
            const Json& im = images->arr[i];
            GltfImage g;
            g.name = im.text("name");
            const std::string uri = im.text("uri");
            if (uri.rfind("data:", 0) == 0) {
                const size_t comma = uri.find(',');
                if (comma != std::string::npos && uri.substr(0, comma).find(";base64") != std::string::npos) g.bytes = base64Decode(uri.substr(comma + 1));
                g.missing = g.bytes.empty();
            } else if (!uri.empty()) {
                const std::filesystem::path file = (folder / std::filesystem::u8path(percentDecode(uri))).lexically_normal();
                g.file = file.string();
                std::error_code ec;
                g.missing = !std::filesystem::is_regular_file(file, ec);
                if (g.name.empty()) g.name = file.stem().string();
            } else if (const Json* bv = im.get("bufferView"))
                g.missing = !viewBytes(rd, int(bv->num), g.bytes);
            else
                g.missing = true;
            if (g.name.empty()) g.name = "image" + std::to_string(i);
            scene.images.push_back(std::move(g));
        }
    }
    const Json* textures = rd.root.get("textures");
    const Json* mats = rd.root.get("materials");
    if (!mats) return;
    for (size_t i = 0; i < mats->arr.size(); ++i) {
        const Json& mj = mats->arr[i];
        GltfMaterial m;
        m.name = mj.text("name");
        if (m.name.empty()) m.name = "material" + std::to_string(i);
        // A texture reference's image; what of it is not read is noted.
        auto image = [&](const Json* ref, const char* what) {
            if (!ref || !textures) return -1;
            const int ti = ref->integer("index", -1);
            if (ti < 0 || ti >= int(textures->arr.size())) return -1;
            const Json& tx = textures->arr[size_t(ti)];
            int src = tx.integer("source", -1);
            if (src < 0)  // an image of a kind only an extension names (KHR_texture_basisu, EXT_texture_webp)
                if (const Json* ext = tx.get("extensions"))
                    for (const auto& [k, v] : ext->obj)
                        if (src < 0) src = v.integer("source", -1);
            if (src < 0 || src >= int(scene.images.size())) return -1;
            if (ref->integer("texCoord", 0) != 0) m.notes.push_back(std::string(what) + " uses a second set of texture coordinates (read with the first)");
            if (const Json* ext = ref->get("extensions"); ext && ext->get("KHR_texture_transform"))
                m.notes.push_back(std::string(what) + " has a texture transform (not read: the image lies as the coordinates say)");
            return src;
        };
        std::string alphaMode = mj.text("alphaMode");
        if (const Json* pbr = mj.get("pbrMetallicRoughness")) {
            if (const Json* f = pbr->get("baseColorFactor"); f && f->arr.size() >= 3) {
                m.r = f->arr[0].num, m.g = f->arr[1].num, m.b = f->arr[2].num;
                if (f->arr.size() >= 4 && alphaMode == "BLEND") m.opacity = std::clamp(f->arr[3].num, 0.0, 1.0);
            }
            m.metallic = std::clamp(pbr->number("metallicFactor", 1), 0.0, 1.0);
            m.roughness = std::clamp(pbr->number("roughnessFactor", 1), 0.0, 1.0);
            m.map = image(pbr->get("baseColorTexture"), "the colour image");
            m.roughnessMap = image(pbr->get("metallicRoughnessTexture"), "the roughness image");
        }
        m.normalMap = image(mj.get("normalTexture"), "the normal image");
        m.aoMap = image(mj.get("occlusionTexture"), "the occlusion image");
        m.cutout = alphaMode == "MASK" && m.map >= 0;
        if (mj.get("emissiveTexture")) m.notes.push_back("its light image (emissive) is not read");
        scene.materials.push_back(std::move(m));
    }
}

bool readGltfInto(const std::string& path, std::vector<GltfMesh>& out, GltfScene* scene, std::string* error)
{
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    const std::filesystem::path p = std::filesystem::u8path(path);
    std::ifstream in(p, std::ios::binary);
    if (!in) return fail("there is no file " + path);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string bytes = ss.str();
    Reader rd;
    std::string jsonText, bin;
    bool glb = false;
    if (bytes.size() >= 12 && bytes.compare(0, 4, "glTF") == 0) {
        glb = true;
        if (u32(bytes, 4) != 2) return fail("only glTF 2.0 is read");
        const size_t total = std::min<size_t>(u32(bytes, 8), bytes.size());
        size_t at = 12;
        while (at + 8 <= total) {
            const size_t len = u32(bytes, at);
            const std::uint32_t type = u32(bytes, at + 4);
            if (at + 8 + len > total) return fail("a chunk runs past the file's end");
            if (type == 0x4E4F534Au && jsonText.empty()) jsonText = bytes.substr(at + 8, len);
            else if (type == 0x004E4942u && bin.empty()) bin = bytes.substr(at + 8, len);
            at += 8 + ((len + 3) & ~size_t(3));
        }
        if (jsonText.empty()) return fail("the .glb has no JSON chunk");
    } else jsonText = bytes;
    JsonReader jr(jsonText);
    if (!jr.value(rd.root) || rd.root.t != Json::T::Obj) return fail("its JSON could not be read");
    if (const Json* asset = rd.root.get("asset"); asset && !asset->text("version").empty() && asset->text("version")[0] != '2')
        return fail("only glTF 2.0 is read (this is " + asset->text("version") + ")");
    if (const Json* bufs = rd.root.get("buffers")) {
        for (size_t i = 0; i < bufs->arr.size(); ++i) {
            const std::string uri = bufs->arr[i].text("uri");
            if (uri.empty()) {
                if (!glb || i != 0) return fail("a buffer has no data");
                rd.buffers.push_back(bin);
            } else if (uri.rfind("data:", 0) == 0) {
                const size_t comma = uri.find(',');
                if (comma == std::string::npos || uri.substr(0, comma).find(";base64") == std::string::npos)
                    return fail("a buffer's data URI is not base64");
                rd.buffers.push_back(base64Decode(uri.substr(comma + 1)));
            } else {
                const std::filesystem::path file = p.parent_path() / std::filesystem::u8path(percentDecode(uri));
                std::ifstream bf(file, std::ios::binary);
                if (!bf) return fail("its buffer file " + file.filename().string() + " is missing");
                std::stringstream bs;
                bs << bf.rdbuf();
                rd.buffers.push_back(bs.str());
            }
        }
    }
    const Json* nodes = rd.root.get("nodes");
    const Json* meshes = rd.root.get("meshes");
    if (!meshes || meshes->arr.empty()) return fail("it has no meshes");
    if (scene) readMaterials(rd, p.parent_path(), *scene);
    const ON_Xform up = gltfYUpToZUp();
    std::set<int> visiting;
    bool broken = false;
    std::function<void(int, const ON_Xform&)> walk = [&](int ni, const ON_Xform& parent) {
        if (broken || !nodes || ni < 0 || ni >= int(nodes->arr.size()) || visiting.count(ni)) return;
        visiting.insert(ni);
        const Json& n = nodes->arr[size_t(ni)];
        const ON_Xform world = parent * nodeTransform(n);
        if (const Json* mi = n.get("mesh")) {
            std::string name = n.text("name");
            if (name.empty() && int(mi->num) >= 0 && int(mi->num) < int(meshes->arr.size())) name = meshes->arr[size_t(mi->num)].text("name");
            // With materials: a mesh for each material the node's primitives use; else all of them together.
            const std::vector<int> used = scene ? rd.materialsOf(int(mi->num)) : std::vector<int>{Reader::kAllMaterials};
            for (int material : used) {
                GltfMesh gm;
                gm.name = name;
                if (scene) {
                    gm.material = material >= 0 && material < int(scene->materials.size()) ? material : -1;
                    if (used.size() > 1) {
                        const std::string mn = gm.material >= 0 ? scene->materials[size_t(gm.material)].name : std::string("no material");
                        gm.name = name.empty() ? mn : name + " (" + mn + ")";
                    }
                }
                if (!rd.addMesh(int(mi->num), up * world, gm.mesh, material)) {
                    broken = true;
                    return;
                }
                if (gm.mesh.FaceCount() > 0) {
                    gm.mesh.ComputeVertexNormals();
                    out.push_back(std::move(gm));
                }
            }
        }
        if (const Json* kids = n.get("children"))
            for (const Json& k : kids->arr) walk(int(k.num), world);
        visiting.erase(ni);
    };
    std::vector<int> roots;
    if (const Json* scenes = rd.root.get("scenes"); scenes && !scenes->arr.empty()) {
        const int si = std::clamp(rd.root.integer("scene", 0), 0, int(scenes->arr.size()) - 1);
        if (const Json* sn = scenes->arr[size_t(si)].get("nodes"))
            for (const Json& k : sn->arr) roots.push_back(int(k.num));
    } else if (nodes) {
        std::set<int> children;
        for (const Json& n : nodes->arr)
            if (const Json* kids = n.get("children"))
                for (const Json& k : kids->arr) children.insert(int(k.num));
        for (int i = 0; i < int(nodes->arr.size()); ++i)
            if (!children.count(i)) roots.push_back(i);
    }
    for (int r : roots) walk(r, ON_Xform::IdentityTransformation);
    if (broken) return fail(rd.error);
    if (out.empty() && roots.empty()) {  // meshes with no nodes: each as it is
        for (int i = 0; i < int(meshes->arr.size()); ++i) {
            const std::vector<int> used = scene ? rd.materialsOf(i) : std::vector<int>{Reader::kAllMaterials};
            for (int material : used) {
                GltfMesh gm;
                gm.name = meshes->arr[size_t(i)].text("name");
                if (scene) gm.material = material >= 0 && material < int(scene->materials.size()) ? material : -1;
                if (!rd.addMesh(i, up, gm.mesh, material)) return fail(rd.error);
                if (gm.mesh.FaceCount() > 0) {
                    gm.mesh.ComputeVertexNormals();
                    out.push_back(std::move(gm));
                }
            }
        }
    }
    if (out.empty()) return fail(rd.error.empty() ? std::string("it has no triangles") : rd.error);
    return true;
}

}  // namespace

}  // namespace dn

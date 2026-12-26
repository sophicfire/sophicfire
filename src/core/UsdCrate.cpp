// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// USD's binary format (.usdc, "crate") read into the same prims, properties and metadata as the text format
// (core/UsdText.h, parseBinary; docs/commands/usd_import.md section 9). Written from the format as OpenUSD publishes it;
// no USD library code is used. A file is a table of sections:
//   TOKENS     every word once, compressed together;      STRINGS    which tokens are strings
//   FIELDS     (name, value) pairs, a value in 8 bytes or where it is in the file
//   FIELDSETS  runs of fields, ended by -1;               PATHS      the tree of prims, properties and variants
//   SPECS      what each path is (prim, attribute ...) and its run of fields
// Every read is checked against the file's size: a damaged file is refused, never read past.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <unordered_map>

#include "core/UsdText.h"

namespace dn::usd {

namespace {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

struct Bad : std::runtime_error {
    using std::runtime_error::runtime_error;
};

constexpr u64 kMaxElements = u64(1) << 30;  // of one array

// One LZ4 block (a public format) into `out` (at most `cap` bytes); the bytes made.
size_t lz4(const u8* in, size_t n, u8* out, size_t cap)
{
    size_t i = 0, o = 0;
    auto length = [&](size_t len) {
        if (len == 15)
            for (;;) {
                if (i >= n) throw Bad("a compressed part is cut short");
                const u8 b = in[i++];
                len += b;
                if (b != 255) break;
            }
        return len;
    };
    while (i < n) {
        const u8 token = in[i++];
        const size_t lit = length(token >> 4);
        if (lit > n - i || lit > cap - o) throw Bad("a compressed part is damaged");
        if (lit) std::memcpy(out + o, in + i, lit);
        i += lit, o += lit;
        if (i >= n) break;  // the last run has no match
        if (n - i < 2) throw Bad("a compressed part is cut short");
        const size_t back = size_t(in[i]) | size_t(in[i + 1]) << 8;
        i += 2;
        const size_t len = length(token & 15) + 4;
        if (back == 0 || back > o || len > cap - o) throw Bad("a compressed part is damaged");
        for (size_t k = 0; k < len; ++k, ++o) out[o] = out[o - back];
    }
    return o;
}

// USD's wrapping of it: a count of pieces, then the pieces each after its size (0: one piece, the rest).
std::vector<u8> unpacked(const u8* in, size_t n, size_t cap)
{
    if (n < 1) throw Bad("a compressed part is empty");
    // LZ4 makes at most 255 bytes of one: a size beyond that is no size.
    if (cap / 255 > n + 16) throw Bad("a compressed part is too short for what it should hold");
    std::vector<u8> out(cap);
    const int pieces = in[0];
    size_t at = 1, made = 0;
    if (pieces == 0) {
        made = lz4(in + 1, n - 1, out.data(), cap);
    } else {
        for (int k = 0; k < pieces; ++k) {
            std::int32_t size = 0;
            if (n - at < 4) throw Bad("a compressed part is cut short");
            std::memcpy(&size, in + at, 4);
            at += 4;
            if (size < 0 || size_t(size) > n - at) throw Bad("a compressed part is damaged");
            made += lz4(in + at, size_t(size), out.data() + made, cap - made);
            at += size_t(size);
        }
    }
    out.resize(made);
    return out;
}

double halfToDouble(u16 h)
{
    const int e = (h >> 10) & 31, m = h & 1023;
    const double v = e == 0 ? std::ldexp(m, -24) : e == 31 ? (m ? std::numeric_limits<double>::quiet_NaN() : std::numeric_limits<double>::infinity()) : std::ldexp(1024 + m, e - 25);
    return h & 0x8000 ? -v : v;
}

// What a value can be, by its number in the file.
enum Type : int {
    tBool = 1, tUChar, tInt, tUInt, tInt64, tUInt64, tHalf, tFloat, tDouble, tString, tToken, tAsset,
    tMatrix2d, tMatrix3d, tMatrix4d, tQuatd, tQuatf, tQuath,
    tVec2d, tVec2f, tVec2h, tVec2i, tVec3d, tVec3f, tVec3h, tVec3i, tVec4d, tVec4f, tVec4h, tVec4i,
    tDictionary, tTokenListOp, tStringListOp, tPathListOp, tReferenceListOp, tIntListOp, tInt64ListOp, tUIntListOp, tUInt64ListOp,
    tPathVector, tTokenVector, tSpecifier, tPermission, tVariability, tVariantSelection, tTimeSamples, tPayload,
    tDoubleVector, tLayerOffsetVector, tStringVector, tValueBlock, tValue, tUnregistered, tUnregisteredListOp, tPayloadListOp, tTimeCode
};

// The kind of one number in a type, how many of them an element has.
enum class Num { None, I8, U8, I32, U32, I64, U64, Half, Float, Double };
struct Shape {
    Num num = Num::None;
    int width = 1;
    bool quat = false;
};
Shape shapeOf(int type)
{
    switch (type) {
    case tBool: case tUChar: return {Num::U8, 1};
    case tInt: return {Num::I32, 1};
    case tUInt: return {Num::U32, 1};
    case tInt64: return {Num::I64, 1};
    case tUInt64: return {Num::U64, 1};
    case tHalf: return {Num::Half, 1};
    case tFloat: return {Num::Float, 1};
    case tDouble: case tTimeCode: return {Num::Double, 1};
    case tMatrix2d: return {Num::Double, 4};
    case tMatrix3d: return {Num::Double, 9};
    case tMatrix4d: return {Num::Double, 16};
    case tQuatd: return {Num::Double, 4, true};
    case tQuatf: return {Num::Float, 4, true};
    case tQuath: return {Num::Half, 4, true};
    case tVec2d: return {Num::Double, 2};
    case tVec2f: return {Num::Float, 2};
    case tVec2h: return {Num::Half, 2};
    case tVec2i: return {Num::I32, 2};
    case tVec3d: return {Num::Double, 3};
    case tVec3f: return {Num::Float, 3};
    case tVec3h: return {Num::Half, 3};
    case tVec3i: return {Num::I32, 3};
    case tVec4d: return {Num::Double, 4};
    case tVec4f: return {Num::Float, 4};
    case tVec4h: return {Num::Half, 4};
    case tVec4i: return {Num::I32, 4};
    default: return {};
    }
}
size_t sizeOf(Num n)
{
    switch (n) {
    case Num::I8: case Num::U8: return 1;
    case Num::Half: return 2;
    case Num::I32: case Num::U32: case Num::Float: return 4;
    case Num::I64: case Num::U64: case Num::Double: return 8;
    default: return 0;
    }
}
template <class T>
T raw(const u8* p)
{
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
// A float as the text format writes it: the shortest decimal that reads back as the same float. Kept as the float's own
// value here; both are within half a float's step of each other.
double numberAt(Num n, const u8* p)
{
    switch (n) {
    case Num::I8: return raw<std::int8_t>(p);
    case Num::U8: return *p;
    case Num::I32: return raw<std::int32_t>(p);
    case Num::U32: return raw<u32>(p);
    case Num::I64: return double(raw<std::int64_t>(p));
    case Num::U64: return double(raw<u64>(p));
    case Num::Half: return halfToDouble(raw<u16>(p));
    case Num::Float: return double(raw<float>(p));
    case Num::Double: return raw<double>(p);
    default: return 0;
    }
}

struct Reader {
    explicit Reader(const std::string& b) : d(reinterpret_cast<const u8*>(b.data())), n(b.size()) {}
    const u8* d;
    size_t n;
    int version = 0;  // 700: 0.7.0

    std::vector<std::string> tokens;
    std::vector<u32> strings;
    struct Field {
        u32 name;
        u64 rep;
    };
    std::vector<Field> fields;
    std::vector<u32> fieldSets;
    enum class Node : u8 { None, Root, Prim, Property, Variant, Other };
    struct Path {
        std::string text;  // "/A/B", "/A/B.points"
        u32 name = 0;      // its last word's token
        int parent = -1;
        Node node = Node::None;
    };
    std::vector<Path> paths;
    std::vector<std::vector<int>> under;  // each path's children, in the file's order
    struct Spec {
        int fieldSet = -1, type = 0;
    };
    std::vector<Spec> specs;  // by path
    std::unordered_map<u64, std::shared_ptr<const Value>> known;  // arrays that several fields share

    // A place in the file.
    struct At {
        const Reader& r;
        u64 p;
        const u8* take(u64 size)
        {
            if (p > r.n || size > r.n - p) throw Bad("it is cut short");
            const u8* q = r.d + p;
            p += size;
            return q;
        }
        template <class T>
        T get()
        {
            return raw<T>(take(sizeof(T)));
        }
        // A count of things that take at least `each` bytes of the file.
        u64 count(u64 each)
        {
            const u64 c = get<u64>();
            if (c > (r.n - std::min<u64>(p, r.n)) / std::max<u64>(each, 1)) throw Bad("a count is larger than the file");
            return c;
        }
    };

    const std::string& token(u64 i) const
    {
        if (i >= tokens.size()) throw Bad("a word is not in its table");
        return tokens[size_t(i)];
    }
    const std::string& stringAt(u64 i) const
    {
        if (i >= strings.size()) throw Bad("a string is not in its table");
        return token(strings[size_t(i)]);
    }
    const std::string& path(u64 i) const
    {
        static const std::string none;
        if (i == 0xffffffffu) return none;
        if (i >= paths.size()) throw Bad("a path is not in its table");
        return paths[size_t(i)].text;
    }

    // Whole numbers packed as differences: the commonest difference, two bits for each number (that one, or one stored
    // small, middling or whole), then those stored.
    template <class T>
    std::vector<T> ints(At& at, u64 count) const
    {
        const u64 size = at.get<u64>();
        const u8* in = at.take(size);
        if (count == 0) return {};
        if (count > kMaxElements || count / 4 / 255 > size + 16) throw Bad("a packed list is too short for what it should hold");
        const size_t codes = size_t((count * 2 + 7) / 8);
        const std::vector<u8> b = unpacked(in, size_t(size), std::min<size_t>(sizeof(T) + codes + size_t(count) * sizeof(T), size_t(size) * 255 + 64));
        if (b.size() < sizeof(T) + codes) throw Bad("a packed list is cut short");
        using S = std::make_signed_t<T>;
        const S common = raw<S>(b.data());
        const u8* code = b.data() + sizeof(T);
        size_t v = sizeof(T) + codes;
        auto next = [&](size_t bytes) {
            if (b.size() - v < bytes) throw Bad("a packed list is cut short");
            const u8* q = b.data() + v;
            v += bytes;
            return q;
        };
        std::vector<T> out(static_cast<size_t>(count));
        T prev = 0;
        for (size_t k = 0; k < out.size(); ++k) {
            S diff = common;
            const int c = (code[k / 4] >> (2 * (k % 4))) & 3;
            if constexpr (sizeof(T) == 4) {
                if (c == 1) diff = raw<std::int8_t>(next(1));
                else if (c == 2) diff = raw<std::int16_t>(next(2));
                else if (c == 3) diff = raw<std::int32_t>(next(4));
            } else {
                if (c == 1) diff = raw<std::int16_t>(next(2));
                else if (c == 2) diff = raw<std::int32_t>(next(4));
                else if (c == 3) diff = raw<std::int64_t>(next(8));
            }
            prev = T(prev + T(diff));
            out[k] = prev;
        }
        return out;
    }

    void structure()
    {
        if (n < 88) throw Bad("it is cut short");
        version = d[8] * 10000 + d[9] * 100 + d[10];
        if (version < 400) throw Bad("it is of an old version of the format (" + std::to_string(d[8]) + "." + std::to_string(d[9]) + "." + std::to_string(d[10]) + ")");
        if (d[8] > 0) throw Bad("it is of a newer version of the format (" + std::to_string(d[8]) + "." + std::to_string(d[9]) + "." + std::to_string(d[10]) + ")");
        At toc{*this, 16};
        toc.p = toc.get<u64>();
        const u64 parts = toc.count(32);
        std::unordered_map<std::string, u64> at;
        for (u64 k = 0; k < parts; ++k) {
            const char* name = reinterpret_cast<const char*>(toc.take(16));
            size_t len = 0;
            while (len < 16 && name[len]) ++len;
            at[std::string(name, len)] = toc.get<u64>();
            toc.get<u64>();
        }
        auto part = [&](const char* name) {
            const auto it = at.find(name);
            if (it == at.end()) throw Bad(std::string("its part ") + name + " is missing");
            return At{*this, it->second};
        };
        {
            At a = part("TOKENS");
            const u64 count = a.get<u64>(), whole = a.get<u64>(), size = a.get<u64>();
            const std::vector<u8> b = unpacked(a.take(size), size_t(size), size_t(std::min<u64>(whole, size * 255 + 64)));
            if (count > b.size()) throw Bad("its words are damaged");
            tokens.reserve(size_t(count));
            for (size_t from = 0; from < b.size() && tokens.size() < count;) {
                const u8* e = static_cast<const u8*>(std::memchr(b.data() + from, 0, b.size() - from));
                const size_t to = e ? size_t(e - b.data()) : b.size();
                tokens.emplace_back(reinterpret_cast<const char*>(b.data() + from), to - from);
                from = to + 1;
            }
            if (tokens.size() != count) throw Bad("its words are damaged");
        }
        {
            At a = part("STRINGS");
            const u64 count = a.count(4);
            strings.resize(size_t(count));
            for (u32& s : strings) s = a.get<u32>();
        }
        {
            At a = part("FIELDS");
            const u64 count = a.get<u64>();
            const std::vector<u32> names = ints<u32>(a, count);
            const u64 size = a.get<u64>();
            const std::vector<u8> reps = count ? unpacked(a.take(size), size_t(size), size_t(count) * 8) : std::vector<u8>();
            if (reps.size() != count * 8) throw Bad("its values are damaged");
            fields.resize(size_t(count));
            for (size_t k = 0; k < fields.size(); ++k) fields[k] = {names[k], raw<u64>(reps.data() + 8 * k)};
        }
        {
            At a = part("FIELDSETS");
            const u64 count = a.get<u64>();
            fieldSets = ints<u32>(a, count);
        }
        readPaths(part("PATHS"));
        {
            At a = part("SPECS");
            const u64 count = a.get<u64>();
            const std::vector<u32> where = ints<u32>(a, count), sets = ints<u32>(a, count), types = ints<u32>(a, count);
            specs.resize(paths.size());
            for (size_t k = 0; k < where.size(); ++k) {
                if (where[k] >= paths.size() || sets[k] >= fieldSets.size()) throw Bad("its table of prims is damaged");
                specs[where[k]] = {int(sets[k]), int(types[k])};
            }
        }
    }

    void readPaths(At a)
    {
        const u64 total = a.get<u64>(), count = a.get<u64>();
        const std::vector<u32> index = ints<u32>(a, count), element = ints<u32>(a, count), jump = ints<u32>(a, count);
        if (total > kMaxElements || total > count * 4 + 16) throw Bad("its table of paths is damaged");
        paths.resize(size_t(total));
        under.resize(size_t(total));
        std::vector<char> seen(size_t(count), 0);
        std::vector<std::pair<size_t, int>> todo;  // where to go on, under which path
        if (count) todo.emplace_back(0, -1);
        u64 letters = 0;
        while (!todo.empty()) {
            auto [k, parent] = todo.back();
            todo.pop_back();
            for (;;) {
                if (k >= count || seen[k]) throw Bad("its table of paths is damaged");
                seen[k] = 1;
                if (index[k] >= total) throw Bad("its table of paths is damaged");
                const int me = int(index[k]);
                Path& p = paths[size_t(me)];
                if (p.node != Node::None) throw Bad("its table of paths is damaged");
                p.parent = parent;
                if (parent < 0) {
                    p.node = Node::Root, p.text = "/";
                } else {
                    const std::int32_t e = std::int32_t(element[k]);
                    const std::string& word = token(u64(e < 0 ? -std::int64_t(e) : e));
                    p.name = u32(e < 0 ? -std::int64_t(e) : e);
                    const Path& up = paths[size_t(parent)];
                    if (e < 0) p.node = up.node == Node::Property ? Node::Other : Node::Property, p.text = up.text + "." + word;
                    else if (!word.empty() && word[0] == '{') p.node = Node::Variant, p.text = up.text + word;
                    else if (up.node == Node::Property || up.node == Node::Other) p.node = Node::Other, p.text = up.text + word;
                    else p.node = Node::Prim, p.text = up.text + (up.node == Node::Prim ? "/" : "") + word;
                    under[size_t(parent)].push_back(me);
                }
                // Names repeated down a very deep tree: more text than any real file has.
                if ((letters += p.text.size()) > (u64(1) << 32)) throw Bad("its table of paths is damaged");
                const std::int32_t j = std::int32_t(jump[k]);
                const bool child = j > 0 || j == -1, sibling = j >= 0;
                if (child && sibling) todo.emplace_back(k + size_t(j), parent);
                if (!child && !sibling) break;
                if (child) parent = me;
                ++k;
            }
        }
    }

    // ---- values
    static int typeOf(u64 rep) { return int((rep >> 48) & 0xff); }
    static bool isArray(u64 rep) { return rep >> 63; }
    static bool inlined(u64 rep) { return (rep >> 62) & 1; }
    static bool packed(u64 rep) { return (rep >> 61) & 1; }
    static u64 payload(u64 rep) { return rep & ((u64(1) << 48) - 1); }

    static Value textValue(std::string s)
    {
        Value v;
        v.kind = Value::Kind::Text;
        v.text = std::move(s);
        return v;
    }
    static Value numberValue(double x)
    {
        Value v;
        v.kind = Value::Kind::Number;
        v.number = x;
        return v;
    }
    static Value textsValue(std::vector<std::string> t)
    {
        Value v;
        v.array = true;
        if (t.empty()) v.kind = Value::Kind::Numbers;  // as the text format's [] is read
        else v.kind = Value::Kind::Texts, v.texts = std::move(t);
        return v;
    }
    static Value assetValue(std::string file, std::string target = std::string())
    {
        Value v;
        v.kind = target.empty() || !file.empty() ? Value::Kind::Asset : Value::Kind::Path;
        if (v.kind == Value::Kind::Asset) v.text = std::move(file), v.target = std::move(target);
        else v.text = std::move(target);
        return v;
    }

    Value value(u64 rep, int depth)
    {
        if (depth > 60) throw Bad("its values are nested too deep");
        const int type = typeOf(rep);
        if (isArray(rep)) return arrayValue(rep);
        const Shape sh = shapeOf(type);
        if (inlined(rep)) return inlineValue(rep, type, sh);
        At a{*this, payload(rep)};
        if (sh.num != Num::None) {
            const size_t each = sizeOf(sh.num);
            const u8* p = a.take(each * size_t(sh.width));
            if (sh.width == 1) return numberValue(numberAt(sh.num, p));
            Value v;
            v.kind = Value::Kind::Numbers;
            v.width = sh.width;
            for (int k = 0; k < sh.width; ++k) v.numbers.push_back(numberAt(sh.num, p + each * size_t(sh.quat ? (k + 3) % 4 : k)));  // a quaternion's real part is last in the file, first in the text
            return v;
        }
        switch (type) {
        case tDictionary: return dictionary(a, depth);
        case tTokenVector: return textsValue(words(a, [&](At& x) { return token(x.get<u32>()); }));
        case tStringVector: return textsValue(words(a, [&](At& x) { return stringAt(x.get<u32>()); }));
        case tPathVector: return textsValue(words(a, [&](At& x) { return path(x.get<u32>()); }));
        case tDoubleVector: {
            Value v;
            v.kind = Value::Kind::Numbers;
            v.array = true;
            for (u64 k = a.count(8); k > 0; --k) v.numbers.push_back(a.get<double>());
            return v;
        }
        case tVariantSelection: {
            Value v;
            v.kind = Value::Kind::Dictionary;
            for (u64 k = a.count(8); k > 0; --k) {
                const std::string set = stringAt(a.get<u32>());
                v.entries.emplace_back(set, textValue(stringAt(a.get<u32>())));
            }
            return v;
        }
        case tPayload: {
            Value v = reference(a, false, depth);
            if (v.text.empty() && v.target.empty()) v.kind = Value::Kind::Blocked;  // payload = None
            return v;
        }
        default: return {};  // nothing an import uses (None)
        }
    }

    Value inlineValue(u64 rep, int type, const Shape& sh)
    {
        u8 b[8];
        const u64 bits = payload(rep);
        std::memcpy(b, &bits, 8);
        if (sh.num != Num::None) {
            if (sh.width == 1) {
                if (type == tDouble || type == tTimeCode) return numberValue(raw<float>(b));
                if (type == tInt64) return numberValue(raw<std::int32_t>(b));
                if (type == tUInt64) return numberValue(raw<u32>(b));
                return numberValue(numberAt(sh.num, b));
            }
            Value v;
            v.kind = Value::Kind::Numbers;
            v.width = sh.width;
            const int side = type == tMatrix2d ? 2 : type == tMatrix3d ? 3 : type == tMatrix4d ? 4 : 0;
            for (int k = 0; k < sh.width; ++k) {
                if (side) v.numbers.push_back(k % (side + 1) == 0 ? double(raw<std::int8_t>(b + k / (side + 1))) : 0.0);  // the diagonal
                else if (type == tVec2h) v.numbers.push_back(halfToDouble(raw<u16>(b + 2 * k)));
                else v.numbers.push_back(raw<std::int8_t>(b + k));
            }
            return v;
        }
        switch (type) {
        case tString: return textValue(stringAt(raw<u32>(b)));
        case tToken: return textValue(token(raw<u32>(b)));
        case tAsset: return assetValue(token(raw<u32>(b)));
        case tSpecifier: return textValue(bits == 0 ? "def" : bits == 1 ? "over" : "class");
        case tVariability: return textValue(bits == 0 ? "varying" : bits == 1 ? "uniform" : "config");
        case tPermission: return textValue(bits == 0 ? "public" : "private");
        case tDictionary: {
            Value v;
            v.kind = Value::Kind::Dictionary;
            return v;
        }
        case tValueBlock: {
            Value v;
            v.kind = Value::Kind::Blocked;
            return v;
        }
        default: return {};
        }
    }

    template <class Fn>
    std::vector<std::string> words(At& a, Fn one)
    {
        std::vector<std::string> out(size_t(a.count(4)));
        for (std::string& s : out) s = one(a);
        return out;
    }

    Value arrayValue(u64 rep)
    {
        const int type = typeOf(rep);
        Value v;
        v.kind = Value::Kind::Numbers;
        v.array = true;
        if (payload(rep) == 0) return v;
        At a{*this, payload(rep)};
        if (version < 500) a.get<u32>();
        const u64 count = version < 700 ? a.get<u32>() : a.get<u64>();
        if (count > kMaxElements) throw Bad("an array is too large");
        if (count == 0) return v;
        const Shape sh = shapeOf(type);
        if (sh.num == Num::None) {
            if (type != tToken && type != tString && type != tAsset) return {};
            const u8* p = a.take(count * 4);
            if (type == tAsset) {
                v.kind = Value::Kind::List;
                for (u64 k = 0; k < count; ++k) v.items.push_back(assetValue(stringAt(raw<u32>(p + 4 * k))));
                return v;
            }
            std::vector<std::string> t(static_cast<size_t>(count));
            for (size_t k = 0; k < t.size(); ++k) t[k] = type == tToken ? token(raw<u32>(p + 4 * k)) : stringAt(raw<u32>(p + 4 * k));
            return textsValue(std::move(t));
        }
        v.width = sh.width;
        const size_t each = sizeOf(sh.num);
        if (packed(rep) && count >= 16 && sh.width == 1) {
            auto put = [&](const auto& list) { v.numbers.assign(list.begin(), list.end()); };
            if (sh.num == Num::I32) {
                const std::vector<u32> list = ints<u32>(a, count);
                v.numbers.reserve(list.size());
                for (u32 x : list) v.numbers.push_back(std::int32_t(x));
            } else if (sh.num == Num::U32) {
                put(ints<u32>(a, count));
            } else if (sh.num == Num::I64) {
                const std::vector<u64> list = ints<u64>(a, count);
                v.numbers.reserve(list.size());
                for (u64 x : list) v.numbers.push_back(double(std::int64_t(x)));
            } else if (sh.num == Num::U64) {
                put(ints<u64>(a, count));
            } else {  // decimals that are whole numbers ('i'), or few different ones, each said once ('t')
                const char how = char(a.get<u8>());
                if (how == 'i') {
                    const std::vector<u32> list = ints<u32>(a, count);
                    v.numbers.reserve(list.size());
                    for (u32 x : list) v.numbers.push_back(std::int32_t(x));
                } else if (how == 't') {
                    const u32 size = a.get<u32>();
                    const u8* table = a.take(u64(size) * each);
                    const std::vector<u32> list = ints<u32>(a, count);
                    v.numbers.reserve(list.size());
                    for (u32 x : list) {
                        if (x >= size) throw Bad("an array is damaged");
                        v.numbers.push_back(numberAt(sh.num, table + each * x));
                    }
                } else {
                    throw Bad("an array is packed in a way not known here");
                }
            }
            return v;
        }
        const u64 all = count * u64(sh.width);
        const u8* p = a.take(all * each);
        v.numbers.resize(size_t(all));
        for (u64 k = 0; k < all; ++k) {
            const u64 from = sh.quat ? k / 4 * 4 + (k + 3) % 4 : k;
            v.numbers[size_t(k)] = numberAt(sh.num, p + each * from);
        }
        return v;
    }

    // A value kept away from where it is said: how far on its 8 bytes are, which are read; `a` is then after them.
    static u64 farRep(At& a)
    {
        const u64 start = a.p;
        const std::int64_t off = a.get<std::int64_t>();
        if (off < 8 || u64(off) > a.r.n) throw Bad("a value is not where the file says");  // onwards only: no circles
        a.p = start + u64(off);
        return a.get<u64>();
    }

    long long entries = 0;
    Value dictionary(At& a, int depth)
    {
        Value v;
        v.kind = Value::Kind::Dictionary;
        for (u64 k = a.count(12); k > 0; --k) {
            if (++entries > 20000000) throw Bad("its dictionaries are too large");  // one said in many places is made each time
            const std::string name = stringAt(a.get<u32>());
            v.entries.emplace_back(name, value(farRep(a), depth + 1));
        }
        return v;
    }

    Value reference(At& a, bool ref, int depth)
    {
        const std::string file = stringAt(a.get<u32>());
        const std::string target = path(a.get<u32>());
        if (ref || version >= 800) a.take(16);  // its shift and scale in time
        if (ref) dictionary(a, depth + 1);
        return assetValue(file, target);
    }

    // A list and how it changes the one under it: (what is done, the items). `delete` and `reorder` are left out, as in
    // the text format's reading. True when it is the whole list.
    template <class Fn>
    bool listOp(u64 rep, u64 each, Fn one)
    {
        At a{*this, payload(rep)};
        const u8 bits = a.get<u8>();
        for (const int bit : {2, 4, 32, 64, 8, 16}) {  // explicit, added, prepended, appended, deleted, ordered
            if (!(bits & bit)) continue;
            for (u64 k = a.count(each); k > 0; --k) one(a, bit != 8 && bit != 16);
        }
        return bits & 1;
    }

    // Metadata as the text format names it.
    static std::string metaName(const std::string& f, bool layer)
    {
        if (f == "documentation" || f == "comment") return "doc";
        if (layer) return f;
        if (f == "inheritPaths") return "inherits";
        if (f == "variantSelection") return "variants";
        if (f == "variantSetNames") return "variantSets";
        return f;
    }

    void addMeta(std::vector<std::pair<std::string, Value>>& meta, const std::string& field, u64 rep, bool layer)
    {
        const std::string key = metaName(field, layer);
        Value v;
        switch (typeOf(rep)) {
        case tTokenListOp: case tStringListOp: case tPathListOp: {
            const int type = typeOf(rep);
            std::vector<std::string> t;
            const bool whole = listOp(rep, 4, [&](At& a, bool keep) {
                const u32 i = a.get<u32>();
                const std::string& s = type == tTokenListOp ? token(i) : type == tStringListOp ? stringAt(i) : path(i);
                if (keep) t.push_back(s);
            });
            if (t.empty() && !whole) return;
            v = textsValue(std::move(t));
            if (v.texts.empty()) v = Value(), v.kind = Value::Kind::Blocked;
            break;
        }
        case tReferenceListOp: case tPayloadListOp: {
            const bool ref = typeOf(rep) == tReferenceListOp;
            v.kind = Value::Kind::List;
            v.array = true;
            const bool whole = listOp(rep, 8, [&](At& a, bool keep) {
                Value x = reference(a, ref, 0);
                if (keep) v.items.push_back(std::move(x));
            });
            if (v.items.empty() && !whole) return;
            if (v.items.empty()) v = Value(), v.kind = Value::Kind::Blocked;
            break;
        }
        case tIntListOp: case tInt64ListOp: case tUIntListOp: case tUInt64ListOp: case tUnregisteredListOp: case tLayerOffsetVector: return;
        case tStringVector:
            v = value(rep, 0);
            if (field == "subLayers") {  // files
                Value files;
                files.kind = Value::Kind::List;
                files.array = true;
                for (std::string& s : v.texts) files.items.push_back(assetValue(std::move(s)));
                v = std::move(files);
            }
            break;
        default: v = value(rep, 0);
        }
        if (v.kind != Value::Kind::None) meta.emplace_back(key, std::move(v));
    }

    template <class Fn>
    void eachField(int at, Fn one)
    {
        const int from = specs[size_t(at)].fieldSet;
        if (from < 0) return;
        for (size_t k = size_t(from); k < fieldSets.size() && fieldSets[k] != 0xffffffffu; ++k) {
            if (fieldSets[k] >= fields.size()) throw Bad("its table of values is damaged");
            const Field& f = fields[fieldSets[k]];
            one(token(f.name), f.rep);
        }
    }

    // The value of an attribute; one that several share is made once.
    std::shared_ptr<const Value> shared(u64 rep)
    {
        if (inlined(rep)) return std::make_shared<const Value>(value(rep, 0));
        auto& v = known[rep];
        if (!v) v = std::make_shared<const Value>(value(rep, 0));
        return v;
    }

    std::shared_ptr<const std::vector<std::pair<double, Value>>> samples(u64 rep)
    {
        At a{*this, payload(rep)};
        const Value times = value(farRep(a), 0);
        const u64 start = a.p;
        const std::int64_t off = a.get<std::int64_t>();
        if (off < 8 || u64(off) > n) throw Bad("a value is not where the file says");
        a.p = start + u64(off);
        const u64 count = a.count(8);
        auto out = std::make_shared<std::vector<std::pair<double, Value>>>();
        for (u64 k = 0; k < count && k < times.numbers.size(); ++k) out->emplace_back(times.numbers[size_t(k)], *shared(a.get<u64>()));
        return out;
    }

    Property property(int at)
    {
        Property p;
        p.name = token(paths[size_t(at)].name);
        const bool rel = specs[size_t(at)].type == 8;
        if (rel) p.type = "rel";
        eachField(at, [&](const std::string& f, u64 rep) {
            if (f == "typeName") {
                if (!rel) p.type = value(rep, 0).text;
            } else if (f == "default") {
                p.value = shared(rep);
                if (p.value->kind == Value::Kind::None) p.value.reset();
            } else if (f == "timeSamples") {
                if (typeOf(rep) == tTimeSamples && !inlined(rep)) p.samples = samples(rep);
            } else if (f == "custom") {
                p.custom = value(rep, 0).isTrue();
            } else if (f == "variability") {
                p.uniform = value(rep, 0).text == "uniform" && !rel;
            } else if (f == "targetPaths" || f == "connectionPaths") {
                if (typeOf(rep) != tPathListOp) return;
                listOp(rep, 4, [&](At& a, bool keep) {
                    const std::string& s = path(a.get<u32>());
                    if (keep) p.targets.push_back(s);
                });
            } else if (f != "connectionChildren" && f != "targetChildren") {
                addMeta(p.meta, f, rep, false);
            }
        });
        return p;
    }

    // Children in the order a list of names gives them, any others after.
    std::vector<int> ordered(int at, Node node, const std::vector<std::string>& names)
    {
        std::unordered_map<std::string, int> by;
        std::vector<int> rest;
        for (int k : under[size_t(at)])
            if (paths[size_t(k)].node == node && specs[size_t(k)].type != 0) by.emplace(token(paths[size_t(k)].name), k), rest.push_back(k);
        std::vector<int> out;
        for (const std::string& s : names)
            if (const auto it = by.find(s); it != by.end() && it->second >= 0) out.push_back(it->second), it->second = -1;
        for (int k : rest)
            if (const auto it = by.find(token(paths[size_t(k)].name)); it != by.end() && it->second == k) out.push_back(k);
        return out;
    }

    long long prims = 0;
    // What a prim's (or a variant's) spec says, and what is under it.
    void fill(int at, Prim& p, int depth)
    {
        if (depth > 400) throw Bad("prims are nested too deep");
        std::vector<std::string> kids, props, sets;
        eachField(at, [&](const std::string& f, u64 rep) {
            if (f == "specifier") p.spec = value(rep, 0).text;
            else if (f == "typeName") p.type = value(rep, 0).text;
            else if (f == "primChildren") kids = value(rep, 0).texts;
            else if (f == "properties") props = value(rep, 0).texts;
            else if (f == "variantSetChildren") sets = value(rep, 0).texts;
            else if (f != "primOrder" && f != "propertyOrder") addMeta(p.meta, f, rep, false);
        });
        const std::vector<int> own = ordered(at, Node::Property, props);
        p.props.reserve(own.size());
        for (int k : own) p.props.push_back(property(k));
        const std::vector<int> below = ordered(at, Node::Prim, kids);
        p.kids.reserve(below.size());
        for (int k : below) p.kids.push_back(prim(k, depth + 1));
        // Variants: "{set=variant}" each, "{set=}" the set itself.
        std::unordered_map<std::string, std::vector<int>> bySet;
        std::unordered_map<std::string, std::vector<std::string>> order;
        std::vector<std::string> found;
        for (int k : under[size_t(at)]) {
            const Path& q = paths[size_t(k)];
            if (q.node != Node::Variant) continue;
            const std::string& w = token(q.name);
            const size_t eq = w.find('=');
            if (eq == std::string::npos || w.back() != '}') continue;
            const std::string set = w.substr(1, eq - 1), name = w.substr(eq + 1, w.size() - eq - 2);
            if (!bySet.count(set)) found.push_back(set), bySet[set];
            if (!name.empty()) bySet[set].push_back(k);
            else eachField(k, [&](const std::string& f, u64 rep) {
                if (f == "variantChildren") order[set] = value(rep, 0).texts;
            });
        }
        for (const std::string& s : found)
            if (std::find(sets.begin(), sets.end(), s) == sets.end()) sets.push_back(s);
        for (const std::string& s : sets) {
            const auto it = bySet.find(s);
            if (it == bySet.end()) continue;
            VariantSet vs;
            vs.name = s;
            auto nameOf = [&](int k) {
                const std::string& w = token(paths[size_t(k)].name);
                return w.substr(s.size() + 2, w.size() - s.size() - 3);
            };
            const std::vector<std::string>& o = order[s];
            auto place = [&](int k) { return std::find(o.begin(), o.end(), nameOf(k)) - o.begin(); };
            std::stable_sort(it->second.begin(), it->second.end(), [&](int x, int y) { return place(x) < place(y); });
            for (int k : it->second) {
                Variant v;
                v.name = nameOf(k);
                v.body = std::make_shared<Prim>();
                v.body->name = p.name;  // first: the sets inside it take it on
                fill(k, *v.body, depth + 1);
                v.body->spec = "over";
                vs.variants.push_back(std::move(v));
            }
            p.variantSets.push_back(std::move(vs));
        }
    }
    Prim prim(int at, int depth)
    {
        Prim p;
        p.spec = "over";
        p.name = token(paths[size_t(at)].name);
        ++prims;
        fill(at, p, depth);
        return p;
    }

    void layer(Layer& out)
    {
        structure();
        int root = -1;
        for (size_t k = 0; k < paths.size() && root < 0; ++k)
            if (paths[k].node == Node::Root) root = int(k);
        if (root < 0) throw Bad("it has no root");
        std::vector<std::string> kids;
        eachField(root, [&](const std::string& f, u64 rep) {
            if (f == "primChildren") kids = value(rep, 0).texts;
            else if (f != "primOrder" && f != "subLayerOffsets") addMeta(out.meta, f, rep, true);
        });
        for (int k : ordered(root, Node::Prim, kids)) out.roots.push_back(prim(k, 0));
        out.prims = prims;
    }
};

}  // namespace

bool isBinary(const std::string& bytes) { return bytes.compare(0, 8, "PXR-USDC") == 0; }

bool parseBinary(const std::string& bytes, Layer& out, std::string& error)
{
    try {
        Reader r(bytes);
        r.layer(out);
        return true;
    } catch (const Bad& e) {
        error = e.what();
    } catch (const std::bad_alloc&) {
        error = "there is not enough memory for it";
    } catch (const std::length_error&) {
        error = "a size in it cannot be";
    }
    return false;
}

}  // namespace dn::usd

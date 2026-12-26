// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DWG-A (docs/commands/dwg_import.md): the DXF reader. Written from the published DXF format: a file is pairs of a
// group code and a value; sections HEADER, TABLES (LAYER), BLOCKS and ENTITIES are read, the others passed over.
#include "core/Dxf.h"

#if defined(__APPLE__) || defined(__FreeBSD__)
#include <xlocale.h>
#else
#include <locale.h>
#endif

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <set>
#include <string_view>
#include <tuple>

#include "core/Annotation.h"
#include "core/Blocks.h"
#include "core/CurveTools.h"
#include "core/Import.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- pairs

struct Pair {
    int code = 0;
    std::string_view value;  // as in the file (ASCII: the line without its end; binary: the value written as text)
    int line = 0;            // ASCII: the value's line number (1-based); binary: the pair's number
};

std::string_view trimmed(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

#ifdef _WIN32
double strtodC(const char* s, char** end)
{
    static const _locale_t c = _create_locale(LC_ALL, "C");
    return _strtod_l(s, end, c);
}
#else
double strtodC(const char* s, char** end)
{
    static const locale_t c = newlocale(LC_ALL_MASK, "C", nullptr);
    return strtod_l(s, end, c);
}
#endif

double toDouble(std::string_view s, double fallback = 0)
{
    s = trimmed(s);
    if (s.empty() || s.size() > 80) return fallback;
    char buf[96];
    std::memcpy(buf, s.data(), s.size());
    buf[s.size()] = 0;
    char* end = nullptr;
    const double v = strtodC(buf, &end);
    return end == buf || !std::isfinite(v) ? fallback : v;
}

bool toInt(std::string_view s, long long& v)
{
    s = trimmed(s);
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc() && r.ptr == s.data() + s.size() && !s.empty();
}

int toIntOr(std::string_view s, int fallback = 0)
{
    long long v = 0;
    if (toInt(s, v)) return int(v);
    // Some writers put "1.0" where an integer goes.
    const double d = toDouble(s, double(fallback));
    return int(std::lround(d));
}

// What a binary DXF value is, by its group code.
enum class BinKind { Text, Double, Int16, Int32, Int64, Bool, Chunk };
BinKind binKind(int c)
{
    if ((c >= 10 && c <= 59) || (c >= 110 && c <= 149) || (c >= 210 && c <= 239) || (c >= 460 && c <= 469) ||
        (c >= 1010 && c <= 1059))
        return BinKind::Double;
    if ((c >= 60 && c <= 79) || (c >= 170 && c <= 179) || (c >= 270 && c <= 289) || (c >= 370 && c <= 389) ||
        (c >= 400 && c <= 409) || (c >= 1060 && c <= 1070))
        return BinKind::Int16;
    if ((c >= 90 && c <= 99) || (c >= 420 && c <= 429) || (c >= 440 && c <= 459) || c == 1071) return BinKind::Int32;
    if (c >= 160 && c <= 169) return BinKind::Int64;
    if (c >= 290 && c <= 299) return BinKind::Bool;
    if ((c >= 310 && c <= 319) || c == 1004) return BinKind::Chunk;
    return BinKind::Text;
}

constexpr char kBinarySentinel[] = "AutoCAD Binary DXF\r\n\x1a";  // followed by a 0 byte: 22 bytes

struct Pairs {
    std::vector<Pair> list;
    std::deque<std::string> owned;  // binary values written as text
    bool binary = false;
    std::string brokeOff;
};

// ASCII: lines in twos. A code line that is not a whole number ends the reading there (brokeOff says where).
void readAscii(const std::string& data, Pairs& out)
{
    size_t pos = 0;
    if (data.size() >= 3 && std::memcmp(data.data(), "\xEF\xBB\xBF", 3) == 0) pos = 3;  // a UTF-8 mark
    int line = 0;
    auto nextLine = [&](std::string_view& l) {
        if (pos >= data.size()) return false;
        size_t e = pos;
        while (e < data.size() && data[e] != '\n' && data[e] != '\r') ++e;
        l = std::string_view(data.data() + pos, e - pos);
        if (e < data.size() && data[e] == '\r' && e + 1 < data.size() && data[e + 1] == '\n') ++e;
        pos = e + 1;
        ++line;
        return true;
    };
    std::string_view codeLine, value;
    while (nextLine(codeLine)) {
        if (trimmed(codeLine).empty() && pos >= data.size()) break;  // a last empty line
        long long code = 0;
        if (!toInt(codeLine, code) || code < 0 || code > 1071) {
            out.brokeOff = "line " + std::to_string(line) + " is not a group code";
            return;
        }
        if (!nextLine(value)) {
            out.brokeOff = "the file ends after the group code on line " + std::to_string(line);
            return;
        }
        out.list.push_back({int(code), value, line});
        if (code == 0 && trimmed(value) == "EOF") return;
    }
}

void readBinary(const std::string& data, Pairs& out)
{
    out.binary = true;
    size_t pos = sizeof kBinarySentinel;  // the sentinel and its 0 byte
    int n = 0;
    auto need = [&](size_t k) { return pos + k <= data.size(); };
    while (need(2)) {
        ++n;
        const int code = int(static_cast<unsigned char>(data[pos]) | (static_cast<unsigned char>(data[pos + 1]) << 8));
        pos += 2;
        std::string v;
        switch (binKind(code)) {
        case BinKind::Text: {
            const size_t e = data.find('\0', pos);
            if (e == std::string::npos) {
                out.brokeOff = "the file ends inside pair " + std::to_string(n);
                return;
            }
            v.assign(data, pos, e - pos);
            pos = e + 1;
            break;
        }
        case BinKind::Double: {
            if (!need(8)) break;
            double d;
            std::memcpy(&d, data.data() + pos, 8);
            pos += 8;
            char buf[40];
            std::snprintf(buf, sizeof buf, "%.17g", d);
            v = buf;
            break;
        }
        case BinKind::Int16: {
            if (!need(2)) break;
            int16_t i;
            std::memcpy(&i, data.data() + pos, 2);
            pos += 2;
            v = std::to_string(i);
            break;
        }
        case BinKind::Int32: {
            if (!need(4)) break;
            int32_t i;
            std::memcpy(&i, data.data() + pos, 4);
            pos += 4;
            v = std::to_string(i);
            break;
        }
        case BinKind::Int64: {
            if (!need(8)) break;
            int64_t i;
            std::memcpy(&i, data.data() + pos, 8);
            pos += 8;
            v = std::to_string(i);
            break;
        }
        case BinKind::Bool: {
            if (!need(1)) break;
            v = std::to_string(int(static_cast<unsigned char>(data[pos])));
            pos += 1;
            break;
        }
        case BinKind::Chunk: {
            if (!need(1)) break;
            const size_t len = static_cast<unsigned char>(data[pos]);
            pos += 1 + len;  // binary data: not used
            break;
        }
        }
        if (pos > data.size()) {
            out.brokeOff = "the file ends inside pair " + std::to_string(n);
            return;
        }
        out.owned.push_back(std::move(v));
        out.list.push_back({code, out.owned.back(), n});
        if (code == 0 && out.owned.back() == "EOF") return;
    }
}

// ---------------------------------------------------------------- text

bool validUtf8(std::string_view s)
{
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (extra < 0 || i + size_t(extra) >= s.size() + (extra == 0 ? 1 : 0)) return false;
        for (int k = 1; k <= extra; ++k)
            if ((static_cast<unsigned char>(s[i + size_t(k)]) >> 6) != 2) return false;
        i += size_t(extra) + 1;
    }
    return true;
}

void appendUtf8(std::string& out, unsigned cp)
{
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

// A string value as UTF-8: \U+XXXX written out; bytes that are not UTF-8 (an old file's code page) read as Windows-1252
// (Latin letters; a file in another code page comes through a converter as UTF-8).
std::string dxfText(std::string_view raw)
{
    while (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
    std::string s;
    if (validUtf8(raw)) {
        s.assign(raw);
    } else {
        static const unsigned short k1252[32] = {0x20AC, 0x81,   0x201A, 0x192,  0x201E, 0x2026, 0x2020, 0x2021,
                                                 0x2C6,  0x2030, 0x160,  0x2039, 0x152,  0x8D,   0x17D,  0x8F,
                                                 0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                                 0x2DC,  0x2122, 0x161,  0x203A, 0x153,  0x9D,   0x17E,  0x178};
        for (char ch : raw) {
            const unsigned char c = static_cast<unsigned char>(ch);
            appendUtf8(s, c < 0x80 ? c : c < 0xA0 ? k1252[c - 0x80] : c);
        }
    }
    if (s.find("\\U+") == std::string::npos) return s;
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 3, "\\U+") == 0 && i + 7 <= s.size()) {
            unsigned cp = 0;
            const auto r = std::from_chars(s.data() + i + 3, s.data() + i + 7, cp, 16);
            if (r.ec == std::errc() && r.ptr == s.data() + i + 7) {
                appendUtf8(out, cp);
                i += 6;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

// TEXT's control codes: %%d degree, %%p plus-minus, %%c diameter, %%% percent; %%u / %%o (underline, overline) dropped.
std::string textPlain(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 2, "%%") == 0 && i + 2 < s.size()) {
            const char c = char(std::tolower(static_cast<unsigned char>(s[i + 2])));
            if (c == 'd') out += "\xC2\xB0";
            else if (c == 'p') out += "\xC2\xB1";
            else if (c == 'c') out += "\xE2\x8C\x80";
            else if (c == '%') out += '%';
            else if (c != 'u' && c != 'o') {
                out += s.substr(i, 3);
            }
            i += 2;
            continue;
        }
        out += s[i];
    }
    return out;
}

std::string upper(std::string_view s)
{
    std::string u(trimmed(s));
    for (char& c : u) c = char(std::toupper(static_cast<unsigned char>(c)));
    return u;
}

// ---------------------------------------------------------------- entities

struct Entity {
    std::string type;  // upper case
    size_t begin = 0, end = 0;  // its pairs after the (0, type) pair: [begin, end)
    std::vector<Entity> children;  // POLYLINE's VERTEXes, INSERT's ATTRIBs (their SEQEND dropped)
};

class Reader {
public:
    Reader(Document& doc, const DxfOptions& opt, DxfReport& rep, std::vector<ObjectId>& ids)
        : m_doc(doc), m_opt(opt), m_rep(rep), m_ids(ids)
    {
    }
    bool run(const std::string& bytes, std::string& error);

private:
    // Where converted geometry goes: the model (placed and scaled) or a block definition (in its own coordinates).
    struct Sink {
        ON_Xform xf = ON_Xform::IdentityTransformation;  // file coordinates -> the target's
        BlockDefinition* block = nullptr;                 // null: the model
        // 3D faces, solids and polyface meshes gathered by layer and colour, one mesh each.
        // The last number: 0 for loose faces, else one mesh entity's own (a polyface mesh stays one object).
        using MeshKey = std::tuple<int, unsigned, bool, bool, int>;
        std::map<MeshKey, ON_Mesh> meshes;
        std::map<MeshKey, std::map<std::tuple<double, double, double>, int>> welds;
    };
    struct Attrs {
        int layer = 0;
        ON_Color color = ON_Color::UnsetColor;
        bool byBlock = false;
        bool hidden = false;
    };

    // pairs
    const Pair& at(size_t i) const { return m_pairs.list[i]; }
    const Pair* find(const Entity& e, int code) const
    {
        for (size_t i = e.begin; i < e.end; ++i)
            if (at(i).code == code) return &at(i);
        return nullptr;
    }
    double num(const Entity& e, int code, double fallback = 0) const
    {
        const Pair* p = find(e, code);
        return p ? toDouble(p->value, fallback) : fallback;
    }
    int integer(const Entity& e, int code, int fallback = 0) const
    {
        const Pair* p = find(e, code);
        return p ? toIntOr(p->value, fallback) : fallback;
    }
    std::string str(const Entity& e, int code) const
    {
        const Pair* p = find(e, code);
        return p ? dxfText(p->value) : std::string();
    }
    ON_3dPoint point(const Entity& e, int code, const ON_3dPoint& fallback = ON_3dPoint::Origin) const
    {
        const Pair* p = find(e, code);
        if (!p) return fallback;
        return ON_3dPoint(toDouble(p->value), num(e, code + 10), num(e, code + 20));
    }
    ON_3dVector extrusion(const Entity& e) const
    {
        if (!find(e, 210)) return ON_3dVector::ZAxis;
        ON_3dVector n(num(e, 210), num(e, 220), num(e, 230, 1));
        return n.Unitize() ? n : ON_3dVector::ZAxis;
    }

    // structure
    void readHeader(size_t b, size_t e);
    void readTables(size_t b, size_t e);
    void readBlocks(size_t b, size_t e);
    std::vector<Entity> entities(size_t b, size_t e) const;

    // layers, colours
    int layerIndex(const std::string& name);
    int mergeLayer(const Layer& l);
    Attrs attrs(const Entity& e);
    ObjectId add(Sink& sink, const ON_Geometry& g, const Attrs& a, const std::string& type, bool transformed = false);
    void counted(const std::string& type) { ++m_rep.read[type]; }
    void skipped(const std::string& type) { ++m_rep.skipped[type]; }

    // conversion
    void convertAll(const std::vector<Entity>& list, Sink& sink, int depth);
    void convert(const Entity& e, Sink& sink, int depth);
    void addCurve(Sink& sink, std::unique_ptr<ON_Curve> c, const Attrs& a, const std::string& type);
    void addFace(Sink& sink, const Attrs& a, const std::vector<ON_3dPoint>& corners, int group = 0);
    void flushMeshes(Sink& sink);
    void text(const Entity& e, Sink& sink, const Attrs& a, const std::string& type);
    void mtext(const Entity& e, Sink& sink, const Attrs& a);
    void lwpolyline(const Entity& e, Sink& sink, const Attrs& a);
    void polyline(const Entity& e, Sink& sink, const Attrs& a);
    void spline(const Entity& e, Sink& sink, const Attrs& a);
    void hatch(const Entity& e, Sink& sink, const Attrs& a);
    void insert(const Entity& e, Sink& sink, const Attrs& a, int depth);
    ON_UUID blockFor(const std::string& name, int depth);

    Document& m_doc;
    const DxfOptions& m_opt;
    DxfReport& m_rep;
    std::vector<ObjectId>& m_ids;
    Pairs m_pairs;
    double m_scale = 1;
    int m_meshGroup = 0;
    std::map<std::string, int> m_layers;  // upper-case name -> the document's layer
    std::vector<Layer> m_table;           // the file's layer table, in its order
    struct BlockSrc {
        std::string name;
        ON_3dPoint base = ON_3dPoint::Origin;
        std::vector<Entity> list;
    };
    std::map<std::string, BlockSrc> m_blockSrc;  // by upper-case name
    std::map<std::string, ON_UUID> m_blockIds;   // made so far
    std::set<std::string> m_making;              // being made (a block that uses itself is not followed)
};

std::vector<Entity> Reader::entities(size_t b, size_t e) const
{
    std::vector<Entity> flat;
    for (size_t i = b; i < e; ++i) {
        if (at(i).code != 0) continue;
        Entity en;
        en.type = upper(at(i).value);
        en.begin = i + 1;
        size_t j = i + 1;
        while (j < e && at(j).code != 0) ++j;
        en.end = j;
        flat.push_back(std::move(en));
        i = j - 1;
    }
    // POLYLINE + VERTEX ... SEQEND, INSERT (66 = 1) + ATTRIB ... SEQEND.
    std::vector<Entity> out;
    for (size_t k = 0; k < flat.size(); ++k) {
        Entity en = std::move(flat[k]);
        const bool takes = en.type == "POLYLINE" || (en.type == "INSERT" && integer(en, 66) == 1);
        if (takes) {
            const char* child = en.type == "POLYLINE" ? "VERTEX" : "ATTRIB";
            while (k + 1 < flat.size() && flat[k + 1].type == child) en.children.push_back(std::move(flat[++k]));
            if (k + 1 < flat.size() && flat[k + 1].type == "SEQEND") ++k;
        }
        out.push_back(std::move(en));
    }
    return out;
}

void Reader::readHeader(size_t b, size_t e)
{
    for (size_t i = b; i < e; ++i) {
        if (at(i).code != 9) continue;
        const std::string name = upper(at(i).value);
        if (i + 1 >= e) break;
        if (name == "$INSUNITS" && at(i + 1).code == 70) m_rep.insunits = toIntOr(at(i + 1).value);
        else if (name == "$ACADVER" && at(i + 1).code == 1) m_rep.version = std::string(trimmed(at(i + 1).value));
        // $EXTMIN / $EXTMAX and the rest are not needed.
    }
}

void Reader::readTables(size_t b, size_t e)
{
    // TABLE (2 LAYER) ... LAYER records ... ENDTAB. Only the layer table is read.
    bool inLayers = false;
    for (size_t i = b; i < e; ++i) {
        if (at(i).code != 0) continue;
        const std::string t = upper(at(i).value);
        if (t == "TABLE") {
            inLayers = i + 1 < e && at(i + 1).code == 2 && upper(at(i + 1).value) == "LAYER";
            continue;
        }
        if (t == "ENDTAB") {
            inLayers = false;
            continue;
        }
        if (!inLayers || t != "LAYER") continue;
        Entity rec;
        rec.begin = i + 1;
        size_t j = i + 1;
        while (j < e && at(j).code != 0) ++j;
        rec.end = j;
        const std::string name = str(rec, 2);
        if (name.empty()) continue;
        const int flags = integer(rec, 70);
        const int aci = integer(rec, 62, 7);
        Layer l;
        l.name = name;
        l.color = aciColor(std::abs(aci));
        if (const Pair* tc = find(rec, 420)) {
            const long rgb = long(toIntOr(tc->value));
            l.color = ON_Color(int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255));
        }
        l.visible = aci >= 0 && !(flags & 1);  // off (a negative colour) or frozen
        l.locked = (flags & 4) != 0;
        if (std::none_of(m_table.begin(), m_table.end(), [&](const Layer& t) { return upper(t.name) == upper(name); }))
            m_table.push_back(l);
    }
}

void Reader::readBlocks(size_t b, size_t e)
{
    for (size_t i = b; i < e; ++i) {
        if (at(i).code != 0 || upper(at(i).value) != "BLOCK") continue;
        Entity head;
        head.begin = i + 1;
        size_t j = i + 1;
        while (j < e && at(j).code != 0) ++j;
        head.end = j;
        size_t k = j;
        while (k < e && !(at(k).code == 0 && upper(at(k).value) == "ENDBLK")) ++k;
        BlockSrc src;
        src.name = str(head, 2);
        if (src.name.empty()) src.name = str(head, 3);
        src.base = point(head, 10);
        src.list = entities(j, k);
        const std::string key = upper(src.name);
        if (!key.empty() && !m_blockSrc.count(key)) m_blockSrc[key] = std::move(src);
        i = k;
    }
}

int Reader::layerIndex(const std::string& raw)
{
    const std::string name = raw.empty() ? std::string("0") : raw;
    const std::string key = upper(name);
    if (auto it = m_layers.find(key); it != m_layers.end()) return it->second;
    // A layer the table does not have (or a file with no table): made as AutoCAD would, white (drawn black), on.
    Layer l;
    l.name = name;
    return mergeLayer(l);
}

int Reader::mergeLayer(const Layer& l)
{
    const std::string key = upper(l.name);
    if (auto it = m_layers.find(key); it != m_layers.end()) return it->second;
    ++m_rep.layers;
    int index = -1;
    for (int k = 0; k < int(m_doc.layers().size()); ++k)
        if (m_doc.layers()[size_t(k)].parent < 0 && upper(m_doc.layers()[size_t(k)].name) == key) index = k;
    if (index < 0) {
        index = m_doc.addLayer(l);
        if (!m_opt.open) ++m_rep.newLayers;
    }
    m_layers[key] = index;
    return index;
}

Reader::Attrs Reader::attrs(const Entity& e)
{
    Attrs a;
    a.layer = layerIndex(str(e, 8));
    const int aci = integer(e, 62, 256);
    if (aci == 0) a.byBlock = true;
    else if (aci > 0 && aci < 256) a.color = aciColor(aci);
    if (const Pair* tc = find(e, 420)) {
        const long rgb = long(toIntOr(tc->value));
        a.color = ON_Color(int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255));
        a.byBlock = false;
    }
    a.hidden = integer(e, 60) == 1;
    return a;
}

ObjectId Reader::add(Sink& sink, const ON_Geometry& g, const Attrs& a, const std::string& type, bool transformed)
{
    std::unique_ptr<ON_Geometry> copy(g.Duplicate());
    if (!copy) return 0;
    if (!transformed && !sink.xf.IsIdentity()) copy->Transform(sink.xf);
    if (!copy->IsValid()) {
        skipped(type);
        return 0;
    }
    if (sink.block) {
        BlockMember m;
        m.object.layer = a.layer;
        m.object.color = a.byBlock ? ON_Color::UnsetColor : a.color;
        m.object.hidden = a.hidden;
        m.colorByParent = a.byBlock;
        m.object.geometry = std::shared_ptr<const ON_Geometry>(copy.release());
        sink.block->members.push_back(std::move(m));
        counted(type);
        return 0;
    }
    const ObjectId id = m_doc.add(*copy, a.layer);
    if (!id) {
        skipped(type);
        return 0;
    }
    if (a.color != ON_Color::UnsetColor) m_doc.setObjectColor(id, a.color);
    if (a.hidden) {
        m_doc.setState(id, true, false);
        ++m_rep.hidden;
    }
    m_ids.push_back(id);
    counted(type);
    return id;
}

void Reader::addCurve(Sink& sink, std::unique_ptr<ON_Curve> c, const Attrs& a, const std::string& type)
{
    if (!c) {
        skipped(type);
        return;
    }
    add(sink, *c, a, type);
}

void Reader::addFace(Sink& sink, const Attrs& a, const std::vector<ON_3dPoint>& cornersIn, int group)
{
    // Corners at one place are one corner: four corners with two the same are a triangle.
    std::vector<ON_3dPoint> c;
    for (ON_3dPoint p : cornersIn) {
        p.Transform(sink.xf);
        if (c.empty() || p.DistanceTo(c.back()) > 1e-12 * (1 + p.MaximumCoordinate())) c.push_back(p);
    }
    if (c.size() > 1 && c.front().DistanceTo(c.back()) <= 1e-12 * (1 + c.front().MaximumCoordinate())) c.pop_back();
    if (c.size() < 3) return;
    const auto key = std::make_tuple(a.layer, unsigned(a.color), a.byBlock, a.hidden, group);
    ON_Mesh& m = sink.meshes[key];
    auto& weld = sink.welds[key];
    int idx[4];
    for (size_t k = 0; k < c.size(); ++k) {
        const auto pk = std::make_tuple(c[k].x, c[k].y, c[k].z);
        auto it = weld.find(pk);
        if (it == weld.end()) {
            it = weld.emplace(pk, m.m_V.Count()).first;
            m.m_V.Append(ON_3fPoint(c[k]));
        }
        idx[k] = it->second;
    }
    ON_MeshFace& f = m.m_F.AppendNew();
    f.vi[0] = idx[0];
    f.vi[1] = idx[1];
    f.vi[2] = idx[2];
    f.vi[3] = c.size() == 4 ? idx[3] : idx[2];
}

void Reader::flushMeshes(Sink& sink)
{
    for (auto& [key, m] : sink.meshes) {
        if (m.m_F.Count() == 0) continue;
        Attrs a;
        a.layer = std::get<0>(key);
        a.color = ON_Color(std::get<1>(key));
        a.byBlock = std::get<2>(key);
        a.hidden = std::get<3>(key);
        mendMeshFaces(m);
        m.ComputeVertexNormals();
        if (m.m_F.Count() == 0) continue;
        // Counted as the faces it gathers (read[] has them already); added as is.
        const auto before = m_rep.read;
        add(sink, m, a, "mesh", true);
        m_rep.read = before;
    }
    sink.meshes.clear();
    sink.welds.clear();
}

void Reader::convertAll(const std::vector<Entity>& list, Sink& sink, int depth)
{
    for (const Entity& e : list) convert(e, sink, depth);
}

void Reader::convert(const Entity& e, Sink& sink, int depth)
{
    const std::string& t = e.type;
    if (integer(e, 67) == 1 && !sink.block) {  // paper space (a layout): left out
        ++m_rep.paperSpace;
        return;
    }
    const Attrs a = attrs(e);
    const ON_Xform ocs = dxfOcs(extrusion(e));
    if (t == "LINE") {
        const ON_3dPoint p0 = point(e, 10), p1 = point(e, 11);
        if (p0.DistanceTo(p1) <= 0) return skipped(t);
        addCurve(sink, std::make_unique<ON_LineCurve>(p0, p1), a, t);
    } else if (t == "POINT") {
        add(sink, ON_Point(point(e, 10)), a, t);
    } else if (t == "CIRCLE" || t == "ARC") {
        const double r = num(e, 40);
        if (!(r > 0)) return skipped(t);
        ON_3dPoint c = point(e, 10);
        c.Transform(ocs);
        ON_Plane plane(c, ON_3dVector(ocs.m_xform[0][0], ocs.m_xform[1][0], ocs.m_xform[2][0]),
                       ON_3dVector(ocs.m_xform[0][1], ocs.m_xform[1][1], ocs.m_xform[2][1]));
        ON_Circle circle(plane, r);
        if (t == "CIRCLE") return addCurve(sink, std::make_unique<ON_ArcCurve>(circle), a, t);
        double a0 = num(e, 50) * kPi / 180, a1 = num(e, 51) * kPi / 180;
        while (a1 <= a0) a1 += 2 * kPi;
        while (a1 - a0 > 2 * kPi) a1 -= 2 * kPi;
        addCurve(sink, std::make_unique<ON_ArcCurve>(ON_Arc(circle, ON_Interval(a0, a1))), a, t);
    } else if (t == "ELLIPSE") {
        const ON_3dPoint c = point(e, 10);
        const ON_3dVector major = point(e, 11) - ON_3dPoint::Origin;
        const double ratio = num(e, 40, 1);
        const double ra = major.Length();
        ON_3dVector n = extrusion(e);
        ON_3dVector x = major;
        if (!(ra > 0) || !(ratio > 0) || !x.Unitize()) return skipped(t);
        ON_3dVector y = ON_CrossProduct(n, x);
        if (!y.Unitize()) return skipped(t);
        const ON_Plane plane(c, x, y);
        double t0 = num(e, 41, 0), t1 = num(e, 42, 2 * kPi);
        while (t1 <= t0) t1 += 2 * kPi;
        while (t1 - t0 > 2 * kPi + 1e-12) t1 -= 2 * kPi;
        const bool full = std::abs(t1 - t0 - 2 * kPi) < 1e-9;
        ON_Circle circle(plane, ra);
        ON_NurbsCurve nc;
        if (full) ON_ArcCurve(circle).GetNurbForm(nc);
        else ON_ArcCurve(ON_Arc(circle, ON_Interval(t0, t1))).GetNurbForm(nc);
        nc.Transform(ON_Xform::ScaleTransformation(plane, 1, ratio, 1));  // x = a cos t, y = b sin t: the ellipse's t
        addCurve(sink, std::make_unique<ON_NurbsCurve>(nc), a, t);
    } else if (t == "LWPOLYLINE") {
        lwpolyline(e, sink, a);
    } else if (t == "POLYLINE") {
        polyline(e, sink, a);
    } else if (t == "SPLINE") {
        spline(e, sink, a);
    } else if (t == "TEXT" || t == "ATTRIB") {
        if (t == "ATTRIB" && (integer(e, 70) & 1)) return;  // an invisible attribute
        text(e, sink, a, t);
    } else if (t == "MTEXT") {
        mtext(e, sink, a);
    } else if (t == "INSERT") {
        insert(e, sink, a, depth);
    } else if (t == "DIMENSION") {
        // A dimension is drawn by its own anonymous block (lines, arrows, text): those are brought in as they are.
        const auto it = m_blockSrc.find(upper(str(e, 2)));
        if (it == m_blockSrc.end() || depth > 16) return skipped(t);
        counted(t);
        // Its definition points (what it measures between) are in the block too, and are never seen in a drawing: left out.
        for (const Entity& part : it->second.list)
            if (part.type != "POINT") convert(part, sink, depth + 1);
    } else if (t == "3DFACE") {
        addFace(sink, a, {point(e, 10), point(e, 11), point(e, 12), point(e, 13, point(e, 12))});
        counted(t);
    } else if (t == "SOLID" || t == "TRACE") {
        // Filled 2D corners in the OCS; the third and fourth corners go across (1, 2, 4, 3 round the outline).
        std::vector<ON_3dPoint> c = {point(e, 10), point(e, 11), point(e, 13, point(e, 12)), point(e, 12)};
        for (auto& p : c) p.Transform(ocs);
        addFace(sink, a, c);
        counted(t);
    } else if (t == "HATCH") {
        hatch(e, sink, a);
    } else if (t == "LEADER") {
        std::vector<ON_3dPoint> pts;
        for (size_t i = e.begin; i < e.end; ++i)
            if (at(i).code == 10) pts.push_back(ON_3dPoint(toDouble(at(i).value), i + 1 < e.end ? toDouble(at(i + 1).value) : 0,
                                                           i + 2 < e.end && at(i + 2).code == 30 ? toDouble(at(i + 2).value) : 0));
        addCurve(sink, bulgePolyline(pts, {}, false), a, t);
    } else if (t == "ATTDEF" || t == "SEQEND" || t == "VIEWPORT" || t == "ENDBLK") {
        // An attribute's definition (its value is in each INSERT), a layout's window: not geometry of the model.
        if (t == "ATTDEF") skipped(t);
    } else {
        skipped(t);  // 3DSOLID, REGION, BODY (ACIS), IMAGE, WIPEOUT, MLINE, RAY, XLINE, MESH, TABLE, OLE2FRAME ...
    }
}

std::unique_ptr<ON_Curve> curveOf(const std::vector<ON_3dPoint>& pts, const std::vector<double>& bulges, bool closed,
                                  const ON_Xform& xf)
{
    std::unique_ptr<ON_Curve> c = bulgePolyline(pts, bulges, closed);
    if (c && !xf.IsIdentity()) c->Transform(xf);
    return c;
}

void Reader::lwpolyline(const Entity& e, Sink& sink, const Attrs& a)
{
    const double elevation = num(e, 38);
    std::vector<ON_3dPoint> pts;
    std::vector<double> bulges;
    for (size_t i = e.begin; i < e.end; ++i) {
        const Pair& p = at(i);
        if (p.code == 10) {
            pts.emplace_back(toDouble(p.value), 0, elevation);
            bulges.push_back(0);
        } else if (p.code == 20 && !pts.empty()) {
            pts.back().y = toDouble(p.value);
        } else if (p.code == 42 && !bulges.empty()) {
            bulges.back() = toDouble(p.value);
        }
    }
    addCurve(sink, curveOf(pts, bulges, (integer(e, 70) & 1) != 0, dxfOcs(extrusion(e))), a, e.type);
}

void Reader::polyline(const Entity& e, Sink& sink, const Attrs& a)
{
    const int flags = integer(e, 70);
    ++m_meshGroup;
    if (flags & 64) {  // a polyface mesh: vertices (flags 64 + 128), then face records (128) with 1-based corners
        std::vector<ON_3dPoint> v;
        std::vector<std::vector<int>> faces;
        for (const Entity& vx : e.children) {
            const int vf = integer(vx, 70);
            if ((vf & 128) && (vf & 64)) {
                v.push_back(point(vx, 10));
            } else if (vf & 128) {
                std::vector<int> f;
                for (int code : {71, 72, 73, 74}) {
                    const int k = std::abs(integer(vx, code));
                    if (k > 0) f.push_back(k - 1);
                }
                faces.push_back(f);
            }
        }
        int made = 0;
        for (const auto& f : faces) {
            if (f.size() < 3) continue;
            std::vector<ON_3dPoint> c;
            bool ok = true;
            for (int k : f) {
                if (k >= int(v.size())) ok = false;
                else c.push_back(v[size_t(k)]);
            }
            if (!ok) continue;
            addFace(sink, a, c, m_meshGroup);
            ++made;
        }
        return made ? counted(e.type) : skipped(e.type);
    }
    if (flags & 16) {  // a polygon mesh: M x N vertices
        const int m = integer(e, 71), n = integer(e, 72);
        std::vector<ON_3dPoint> v;
        for (const Entity& vx : e.children) v.push_back(point(vx, 10));
        if (m < 2 || n < 2 || int(v.size()) != m * n) return skipped(e.type);
        const bool closedM = flags & 1, closedN = flags & 32;
        for (int i = 0; i < (closedM ? m : m - 1); ++i)
            for (int j = 0; j < (closedN ? n : n - 1); ++j) {
                const int i1 = (i + 1) % m, j1 = (j + 1) % n;
                addFace(sink, a, {v[size_t(i * n + j)], v[size_t(i1 * n + j)], v[size_t(i1 * n + j1)], v[size_t(i * n + j1)]},
                        m_meshGroup);
            }
        return counted(e.type);
    }
    const bool is3d = flags & 8;
    const double elevation = point(e, 10).z;
    std::vector<ON_3dPoint> pts;
    std::vector<double> bulges;
    for (const Entity& vx : e.children) {
        const int vf = integer(vx, 70);
        if ((flags & 4) && (vf & 16)) continue;  // a spline-fit polyline's frame: its fitted vertices are drawn
        ON_3dPoint p = point(vx, 10);
        if (!is3d) p.z = elevation;
        pts.push_back(p);
        bulges.push_back(is3d ? 0 : num(vx, 42));
    }
    addCurve(sink, curveOf(pts, bulges, flags & 1, is3d ? ON_Xform::IdentityTransformation : dxfOcs(extrusion(e))), a, e.type);
}

void Reader::spline(const Entity& e, Sink& sink, const Attrs& a)
{
    const int flags = integer(e, 70);
    const int degree = integer(e, 71, 3);
    std::vector<double> knots, weights;
    std::vector<ON_3dPoint> cps, fits;
    for (size_t i = e.begin; i < e.end; ++i) {
        const Pair& p = at(i);
        const double v = toDouble(p.value);
        switch (p.code) {
        case 40: knots.push_back(v); break;
        case 41: weights.push_back(v); break;
        case 10: cps.emplace_back(v, 0, 0); break;
        case 20: if (!cps.empty()) cps.back().y = v; break;
        case 30: if (!cps.empty()) cps.back().z = v; break;
        case 11: fits.emplace_back(v, 0, 0); break;
        case 21: if (!fits.empty()) fits.back().y = v; break;
        case 31: if (!fits.empty()) fits.back().z = v; break;
        default: break;
        }
    }
    const int order = degree + 1;
    const int n = int(cps.size());
    if (degree >= 1 && n >= order && int(knots.size()) == n + order) {
        const bool rational = int(weights.size()) == n &&
                              std::any_of(weights.begin(), weights.end(), [](double w) { return std::abs(w - 1) > 1e-12; });
        if (!rational || std::all_of(weights.begin(), weights.end(), [](double w) { return w > 0; })) {
            auto nc = std::make_unique<ON_NurbsCurve>(3, rational, order, n);
            for (int k = 0; k < n + order - 2; ++k) nc->SetKnot(k, knots[size_t(k + 1)]);  // openNURBS drops the end knots
            for (int k = 0; k < n; ++k) {
                if (rational) {
                    const double w = weights[size_t(k)];
                    nc->SetCV(k, ON_4dPoint(cps[size_t(k)].x * w, cps[size_t(k)].y * w, cps[size_t(k)].z * w, w));
                } else {
                    nc->SetCV(k, cps[size_t(k)]);
                }
            }
            if (nc->IsValid()) return addCurve(sink, std::move(nc), a, e.type);
        }
    }
    if (fits.size() >= 2) {
        const bool closed = (flags & 1) && fits.size() >= 3;
        if (closed && fits.front().DistanceTo(fits.back()) < 1e-12) fits.pop_back();
        std::unique_ptr<ON_NurbsCurve> c = curveThroughPoints(fits, fits.size() >= 3 ? 3 : 1, closed && fits.size() >= 3);
        if (c) return addCurve(sink, std::move(c), a, e.type);
    }
    if (n >= 2) {  // control points with knots that do not fit: through the control polygon as a last resort
        std::unique_ptr<ON_NurbsCurve> c = curveFromControlPoints(cps, std::min(degree, n - 1), flags & 1);
        if (c) return addCurve(sink, std::move(c), a, e.type);
    }
    skipped(e.type);
}

void Reader::text(const Entity& e, Sink& sink, const Attrs& a, const std::string& type)
{
    const std::string s = textPlain(str(e, 1));
    if (s.empty()) return skipped(type);
    const double h = num(e, 40, 1);
    const ON_Xform ocs = dxfOcs(extrusion(e));
    ON_3dPoint o = point(e, 10);
    o.Transform(ocs);
    const double rot = num(e, 50) * kPi / 180;
    ON_3dVector x(std::cos(rot), std::sin(rot), 0), y(-std::sin(rot), std::cos(rot), 0);
    x.Transform(ocs);
    y.Transform(ocs);
    std::unique_ptr<ON_Text> t = makeText(s, ON_Plane(o, x, y), h > 0 ? h : 1);
    if (!t) return skipped(type);
    add(sink, *t, a, type);
}

void Reader::mtext(const Entity& e, Sink& sink, const Attrs& a)
{
    std::string raw;
    for (size_t i = e.begin; i < e.end; ++i)
        if (at(i).code == 3) raw += dxfText(at(i).value);
    raw += str(e, 1);
    const std::string s = mtextPlain(raw);
    if (s.empty()) return skipped(e.type);
    const double h = num(e, 40, 1) > 0 ? num(e, 40, 1) : 1;
    const ON_3dVector n = extrusion(e);
    ON_3dVector x;
    if (find(e, 11)) {
        x = point(e, 11) - ON_3dPoint::Origin;  // the x direction, in world coordinates
    } else {
        const double rot = num(e, 50);  // radians
        x = ON_3dVector(std::cos(rot), std::sin(rot), 0);
        x.Transform(dxfOcs(n));
    }
    if (!x.Unitize()) x = ON_3dVector::XAxis;
    ON_3dVector y = ON_CrossProduct(n, x);
    if (!y.Unitize()) y = ON_3dVector::YAxis;
    ON_3dPoint o = point(e, 10);
    // 71: where the point is on the text (1-3 top, 4-6 middle, 7-9 bottom); our text sits on its lower left corner, so
    // the top and middle attachments are moved down by the text's height (lines 5/3 of the letter height apart).
    const int attach = integer(e, 71, 1);
    const int lines = 1 + int(std::count(s.begin(), s.end(), '\n'));
    const double total = h + (lines - 1) * h * 5.0 / 3.0;
    if (attach >= 1 && attach <= 3) o = o - y * total;
    else if (attach >= 4 && attach <= 6) o = o - y * (total / 2);
    std::unique_ptr<ON_Text> t = makeText(s, ON_Plane(o, x, y), h);
    if (!t) return skipped(e.type);
    // Across: 2, 5, 8 centred on the point (a dimension's number), 3, 6, 9 ending there.
    if (attach >= 1 && attach <= 9 && attach % 3 != 1)
        t->SetTextHorizontalAlignment(&defaultDimStyle(), attach % 3 == 2 ? ON::TextHorizontalAlignment::Center
                                                                        : ON::TextHorizontalAlignment::Right);
    add(sink, *t, a, e.type);
}

void Reader::hatch(const Entity& e, Sink& sink, const Attrs& a)
{
    const ON_Xform ocs = dxfOcs(extrusion(e));
    const double elevation = num(e, 30);
    size_t i = e.begin;
    auto seek = [&](int code) {
        while (i < e.end && at(i).code != code) ++i;
        return i < e.end;
    };
    auto take = [&](int code, double fallback = 0) {
        if (!seek(code)) return fallback;
        return toDouble(at(i++).value, fallback);
    };
    if (!seek(91)) return skipped(e.type);
    const int paths = toIntOr(at(i++).value);
    int made = 0;
    for (int p = 0; p < paths && i < e.end; ++p) {
        const int pflags = int(take(92));
        std::vector<std::unique_ptr<ON_Curve>> edges;
        if (pflags & 2) {  // a polyline path
            const bool hasBulge = take(72) != 0;
            const bool closed = take(73) != 0;
            const int count = int(take(93));
            std::vector<ON_3dPoint> pts;
            std::vector<double> bulges;
            for (int k = 0; k < count && i < e.end; ++k) {
                const double x = take(10), y = take(20);
                pts.emplace_back(x, y, elevation);
                bulges.push_back(hasBulge ? take(42) : 0);
            }
            if (auto c = bulgePolyline(pts, bulges, closed || (pts.size() > 2)); c) edges.push_back(std::move(c));
        } else {
            const int count = int(take(93));
            for (int k = 0; k < count && i < e.end; ++k) {
                const int type = int(take(72));
                if (type == 1) {
                    const double x0 = take(10), y0 = take(20), x1 = take(11), y1 = take(21);
                    const ON_3dPoint p0(x0, y0, elevation), p1(x1, y1, elevation);
                    if (p0.DistanceTo(p1) > 0) edges.push_back(std::make_unique<ON_LineCurve>(p0, p1));
                } else if (type == 2 || type == 3) {
                    const double cx = take(10), cy = take(20);
                    double mx = 1, my = 0, r;
                    if (type == 3) {
                        mx = take(11);
                        my = take(21);
                        r = take(40, 1);  // the minor axis's ratio
                    } else {
                        r = take(40);
                    }
                    double a0 = take(50) * kPi / 180, a1 = take(51) * kPi / 180;
                    const bool ccw = take(73, 1) != 0;
                    // Clockwise: the angles are measured clockwise; the same arc counter-clockwise runs from -end to -start.
                    if (!ccw) {
                        const double s0 = -a1, s1 = -a0;
                        a0 = s0;
                        a1 = s1;
                    }
                    while (a1 <= a0) a1 += 2 * kPi;
                    while (a1 - a0 > 2 * kPi + 1e-12) a1 -= 2 * kPi;
                    ON_3dVector xdir = type == 3 ? ON_3dVector(mx, my, 0) : ON_3dVector::XAxis;
                    const double radius = type == 3 ? xdir.Length() : r;
                    if (!(radius > 0) || !xdir.Unitize()) continue;
                    const ON_Plane plane(ON_3dPoint(cx, cy, elevation), xdir, ON_CrossProduct(ON_3dVector::ZAxis, xdir));
                    ON_Circle circle(plane, radius);
                    ON_NurbsCurve nc;
                    if (std::abs(a1 - a0 - 2 * kPi) < 1e-9) ON_ArcCurve(circle).GetNurbForm(nc);
                    else ON_ArcCurve(ON_Arc(circle, ON_Interval(a0, a1))).GetNurbForm(nc);
                    if (type == 3) nc.Transform(ON_Xform::ScaleTransformation(plane, 1, r, 1));
                    if (!ccw) nc.Reverse();
                    edges.push_back(std::make_unique<ON_NurbsCurve>(nc));
                } else if (type == 4) {
                    const int deg = int(take(94, 3));
                    const bool rational = take(73) != 0;
                    take(74);  // periodic
                    const int nk = int(take(95)), ncp = int(take(96));
                    std::vector<double> knots;
                    for (int q = 0; q < nk && i < e.end; ++q) knots.push_back(take(40));
                    std::vector<ON_4dPoint> cps;
                    for (int q = 0; q < ncp && i < e.end; ++q) {
                        const double x = take(10), y = take(20);
                        double w = 1;
                        if (rational && i < e.end && at(i).code == 42) w = take(42, 1);
                        cps.emplace_back(x * w, y * w, elevation * w, w);
                    }
                    // R2010 on: fit data follows (97 count, 11/21 points, 12/22 13/23 end tangents).
                    if (i + 1 < e.end && at(i).code == 97 && (at(i + 1).code == 11 || at(i + 1).code == 97 || k + 1 < count)) {
                        const int nfit = toIntOr(at(i++).value);
                        for (int q = 0; q < nfit && i < e.end; ++q) take(11), take(21);
                        if (nfit > 0 && i < e.end && at(i).code == 12) take(12), take(22), take(13), take(23);
                    }
                    const int order = deg + 1;
                    if (deg >= 1 && ncp >= order && nk == ncp + order) {
                        auto nc = std::make_unique<ON_NurbsCurve>(3, rational, order, ncp);
                        for (int q = 0; q < ncp + order - 2; ++q) nc->SetKnot(q, knots[size_t(q + 1)]);
                        for (int q = 0; q < ncp; ++q) {
                            if (rational) nc->SetCV(q, cps[size_t(q)]);
                            else nc->SetCV(q, ON_3dPoint(cps[size_t(q)].x, cps[size_t(q)].y, elevation));
                        }
                        if (nc->IsValid()) edges.push_back(std::move(nc));
                    }
                } else {
                    break;  // not an edge type: the path cannot be followed further
                }
            }
        }
        // Each path one curve when its edges join end to end; else the edges one by one.
        if (edges.empty()) continue;
        bool joins = edges.size() > 1;
        for (size_t k = 1; k < edges.size() && joins; ++k)
            joins = edges[k - 1]->PointAtEnd().DistanceTo(edges[k]->PointAtStart()) <=
                    1e-6 * (1 + edges[k]->PointAtStart().MaximumCoordinate());
        if (joins) {
            auto pc = std::make_unique<ON_PolyCurve>();
            for (auto& c : edges) pc->Append(c.release());
            pc->Transform(ocs);
            if (pc->IsValid()) {
                add(sink, *pc, a, e.type);
                ++made;
                continue;
            }
            // Not a valid polycurve after all: its segments one by one.
            for (int k = 0; k < pc->Count(); ++k) {
                if (const ON_Curve* seg = pc->SegmentCurve(k)) {
                    add(sink, *seg, a, e.type, true);
                    ++made;
                }
            }
            continue;
        }
        for (auto& c : edges) {
            c->Transform(ocs);
            add(sink, *c, a, e.type);
            ++made;
        }
    }
    if (!made) skipped(e.type);  // counted per boundary curve by add() otherwise
}

void Reader::insert(const Entity& e, Sink& sink, const Attrs& a, int depth)
{
    const std::string name = str(e, 2);
    const ON_UUID id = blockFor(name, depth);
    for (const Entity& att : e.children) convert(att, sink, depth);  // the attributes' values, as text where they stand
    if (id == ON_nil_uuid) return skipped(e.type);
    const ON_Xform ocs = dxfOcs(extrusion(e));
    const ON_3dPoint at = point(e, 10);
    const double sx = num(e, 41, 1), sy = num(e, 42, 1), sz = num(e, 43, 1);
    const double rot = num(e, 50) * kPi / 180;
    const int cols = std::max(1, integer(e, 70, 1)), rows = std::max(1, integer(e, 71, 1));
    const double dx = num(e, 44), dy = num(e, 45);
    // The block's members are in the target's units already (scaled by S, the base point at their origin), and the
    // sink's own transform includes S: the instance is sink . OCS . move(at) . turn . move(column, row) . scale . S^-1.
    const ON_Xform Sinv = ON_Xform::DiagonalTransformation(1 / m_scale);
    ON_Xform turn;
    turn.Rotation(rot, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            const ON_Xform xf = sink.xf * ocs * ON_Xform::TranslationTransformation(at - ON_3dPoint::Origin) *
                                turn *
                                ON_Xform::TranslationTransformation(c * dx, r * dy, 0) *
                                ON_Xform::DiagonalTransformation(sx, sy, sz) * Sinv;
            ON_InstanceRef ref;
            ref.m_instance_definition_uuid = id;
            ref.m_xform = xf;
            ref.m_bbox = blockBox(m_doc, id, xf);
            add(sink, ref, a, e.type, true);
        }
}

ON_UUID Reader::blockFor(const std::string& name, int depth)
{
    const std::string key = upper(name);
    if (auto it = m_blockIds.find(key); it != m_blockIds.end()) return it->second;
    const auto src = m_blockSrc.find(key);
    if (src == m_blockSrc.end() || m_making.count(key) || depth > 32) return ON_nil_uuid;
    m_making.insert(key);
    BlockDefinition def;
    ON_CreateUuid(def.id);
    std::string base = src->second.name;
    while (!base.empty() && base.front() == '*') base.erase(0, 1);  // anonymous blocks (*U12): "U12"
    if (base.empty()) base = "Block";
    def.name = uniqueBlockName(m_doc, base);
    Sink inner;
    inner.block = &def;
    inner.xf = ON_Xform::DiagonalTransformation(m_scale) *
               ON_Xform::TranslationTransformation(ON_3dPoint::Origin - src->second.base);
    convertAll(src->second.list, inner, depth + 1);
    flushMeshes(inner);
    m_making.erase(key);
    m_doc.setBlock(def);
    ++m_rep.blocks;
    m_blockIds[key] = def.id;
    return def.id;
}


const char* unitWord(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Angstroms: return "angstroms";
    case ON::LengthUnitSystem::Nanometers: return "nanometers";
    case ON::LengthUnitSystem::Microns: return "microns";
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Decimeters: return "decimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Dekameters: return "dekameters";
    case ON::LengthUnitSystem::Hectometers: return "hectometers";
    case ON::LengthUnitSystem::Kilometers: return "kilometers";
    case ON::LengthUnitSystem::Gigameters: return "gigameters";
    case ON::LengthUnitSystem::Microinches: return "microinches";
    case ON::LengthUnitSystem::Mils: return "mils";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    case ON::LengthUnitSystem::Yards: return "yards";
    case ON::LengthUnitSystem::Miles: return "miles";
    case ON::LengthUnitSystem::AstronomicalUnits: return "astronomical units";
    case ON::LengthUnitSystem::LightYears: return "light years";
    case ON::LengthUnitSystem::Parsecs: return "parsecs";
    default: return "no units";
    }
}

bool Reader::run(const std::string& bytes, std::string& error)
{
    if (bytes.size() >= sizeof kBinarySentinel && std::memcmp(bytes.data(), kBinarySentinel, sizeof kBinarySentinel - 1) == 0)
        readBinary(bytes, m_pairs);
    else
        readAscii(bytes, m_pairs);
    m_rep.binary = m_pairs.binary;
    m_rep.brokeOff = m_pairs.brokeOff;
    // The sections: (0 SECTION) (2 name) ... (0 ENDSEC).
    struct Section {
        std::string name;
        size_t begin, end;
    };
    std::vector<Section> sections;
    const size_t count = m_pairs.list.size();
    for (size_t i = 0; i + 1 < count; ++i) {
        if (at(i).code != 0 || upper(at(i).value) != "SECTION" || at(i + 1).code != 2) continue;
        Section s{upper(at(i + 1).value), i + 2, count};
        size_t j = i + 2;
        while (j < count && !(at(j).code == 0 && (upper(at(j).value) == "ENDSEC" || upper(at(j).value) == "EOF"))) ++j;
        s.end = j;
        sections.push_back(s);
        i = j;
    }
    if (sections.empty()) {
        error = m_pairs.list.empty() && !m_pairs.brokeOff.empty() ? "it is not a DXF file (" + m_pairs.brokeOff + ")"
                                                                   : "it is not a DXF file (no SECTION)";
        return false;
    }
    for (const Section& s : sections)
        if (s.name == "HEADER") readHeader(s.begin, s.end);
    m_rep.units = dxfUnits(m_rep.insunits);
    if (m_opt.open) {
        if (m_rep.units != ON::LengthUnitSystem::None) m_doc.setUnits(m_rep.units);
        m_scale = 1;
    } else {
        m_scale = m_rep.units == ON::LengthUnitSystem::None ? 1 : unitScale(m_rep.units, m_doc.units());
        if (!(m_scale > 0) || !std::isfinite(m_scale)) m_scale = 1;
    }
    m_rep.scale = m_scale;
    for (const Section& s : sections)
        if (s.name == "TABLES") readTables(s.begin, s.end);
    if (m_opt.open) {
        // The drawing's layers replace the empty document's; its current layer is "0" (AutoCAD's own).
        std::vector<Layer> layers = m_table;
        auto zero = std::find_if(layers.begin(), layers.end(), [](const Layer& l) { return l.name == "0"; });
        if (zero == layers.end()) {
            Layer l;
            l.name = "0";
            layers.insert(layers.begin(), l);
            zero = layers.begin();
        }
        const int current = int(zero - layers.begin());
        layers[size_t(current)].visible = true;  // the current layer is shown
        m_doc.reset(layers, current);
        for (int k = 0; k < int(layers.size()); ++k) m_layers[upper(layers[size_t(k)].name)] = k;
        m_rep.layers = int(m_table.size());
    } else {
        for (const Layer& l : m_table) mergeLayer(l);
    }
    for (const Section& s : sections)
        if (s.name == "BLOCKS") readBlocks(s.begin, s.end);
    Sink model;
    model.xf = m_opt.place * ON_Xform::DiagonalTransformation(m_scale);
    for (const Section& s : sections)
        if (s.name == "ENTITIES") convertAll(entities(s.begin, s.end), model, 0);
    flushMeshes(model);
    return true;
}

}  // namespace

ON_Color aciColor(int index)
{
    switch (index) {
    case 1: return ON_Color(255, 0, 0);
    case 2: return ON_Color(255, 255, 0);
    case 3: return ON_Color(0, 255, 0);
    case 4: return ON_Color(0, 255, 255);
    case 5: return ON_Color(0, 0, 255);
    case 6: return ON_Color(255, 0, 255);
    case 7: return ON_Color(0, 0, 0);  // white on AutoCAD's black, black on our white
    case 8: return ON_Color(128, 128, 128);
    case 9: return ON_Color(192, 192, 192);
    default: break;
    }
    if (index >= 250 && index <= 255) {
        static const int grey[6] = {51, 91, 132, 173, 214, 255};
        const int g = grey[index - 250];
        return ON_Color(g, g, g);
    }
    if (index < 10 || index > 249) return ON_Color(0, 0, 0);
    // 10-249: 24 hues 15 degrees apart, each with five brightnesses (255, 204, 153, 127, 76), full and half saturation.
    const double hue = double((index - 10) / 10) * 15.0;
    const int step = (index - 10) % 10;
    static const double value[5] = {255, 204, 153, 127, 76};
    const double v = value[step / 2] / 255.0;
    const double sat = step % 2 == 0 ? 1.0 : 0.5;
    const double c = v * sat;
    const double hh = hue / 60.0;
    const double x = c * (1 - std::abs(std::fmod(hh, 2.0) - 1));
    double r = 0, g = 0, b = 0;
    if (hh < 1) r = c, g = x;
    else if (hh < 2) r = x, g = c;
    else if (hh < 3) g = c, b = x;
    else if (hh < 4) g = x, b = c;
    else if (hh < 5) r = x, b = c;
    else r = c, b = x;
    const double m = v - c;
    auto to8 = [](double t) { return int(std::lround(std::clamp(t, 0.0, 1.0) * 255)); };
    return ON_Color(to8(r + m), to8(g + m), to8(b + m));
}

ON::LengthUnitSystem dxfUnits(int u)
{
    using U = ON::LengthUnitSystem;
    switch (u) {
    case 1: return U::Inches;
    case 2: return U::Feet;
    case 3: return U::Miles;
    case 4: return U::Millimeters;
    case 5: return U::Centimeters;
    case 6: return U::Meters;
    case 7: return U::Kilometers;
    case 8: return U::Microinches;
    case 9: return U::Mils;
    case 10: return U::Yards;
    case 11: return U::Angstroms;
    case 12: return U::Nanometers;
    case 13: return U::Microns;
    case 14: return U::Decimeters;
    case 15: return U::Dekameters;
    case 16: return U::Hectometers;
    case 17: return U::Gigameters;
    case 18: return U::AstronomicalUnits;
    case 19: return U::LightYears;
    case 20: return U::Parsecs;
    default: return U::None;
    }
}

ON_Xform dxfOcs(const ON_3dVector& extrusion)
{
    ON_3dVector n = extrusion;
    if (!n.Unitize()) n = ON_3dVector::ZAxis;
    ON_3dVector ax = std::abs(n.x) < 1.0 / 64 && std::abs(n.y) < 1.0 / 64 ? ON_CrossProduct(ON_3dVector::YAxis, n)
                                                                           : ON_CrossProduct(ON_3dVector::ZAxis, n);
    ax.Unitize();
    ON_3dVector ay = ON_CrossProduct(n, ax);
    ay.Unitize();
    ON_Xform x(1);
    for (int r = 0; r < 3; ++r) {
        x.m_xform[r][0] = ax[r];
        x.m_xform[r][1] = ay[r];
        x.m_xform[r][2] = n[r];
    }
    return x;
}

std::unique_ptr<ON_Curve> bulgePolyline(const std::vector<ON_3dPoint>& in, const std::vector<double>& bulgesIn, bool closed)
{
    // A point at the same place as the one before is that point (the later bulge goes on).
    std::vector<ON_3dPoint> pts;
    std::vector<double> bulges;
    for (size_t i = 0; i < in.size(); ++i) {
        const double b = i < bulgesIn.size() ? bulgesIn[i] : 0;
        if (!pts.empty() && pts.back().DistanceTo(in[i]) <= 1e-12 * (1 + in[i].MaximumCoordinate())) {
            bulges.back() = b;
            continue;
        }
        pts.push_back(in[i]);
        bulges.push_back(b);
    }
    if (closed && pts.size() > 1 && pts.front().DistanceTo(pts.back()) <= 1e-12 * (1 + pts.front().MaximumCoordinate())) {
        pts.pop_back();
        bulges.pop_back();
    }
    if (pts.size() < 2) return nullptr;
    const size_t segs = closed && pts.size() > 2 ? pts.size() : pts.size() - 1;
    bool anyArc = false;
    for (size_t i = 0; i < segs; ++i) anyArc = anyArc || std::abs(bulges[i]) > 1e-12;
    if (!anyArc) {
        ON_Polyline pl;
        for (const auto& p : pts) pl.Append(p);
        if (segs == pts.size()) pl.Append(pts.front());
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    auto pc = std::make_unique<ON_PolyCurve>();
    for (size_t i = 0; i < segs; ++i) {
        const ON_3dPoint p0 = pts[i], p1 = pts[(i + 1) % pts.size()];
        const double b = bulges[i];
        if (std::abs(b) <= 1e-12) {
            pc->Append(new ON_LineCurve(p0, p1));
            continue;
        }
        // The arc's middle: off the chord's middle by the sagitta (bulge * half the chord), to the right of p0 -> p1 for
        // a counter-clockwise (positive) bulge. Worked in the points' own plane (a 2D polyline's z is one elevation).
        const ON_3dVector chord = p1 - p0;
        const double d = ON_2dVector(chord.x, chord.y).Length();
        if (!(d > 0)) {
            pc->Append(new ON_LineCurve(p0, p1));
            continue;
        }
        const ON_3dVector left(-chord.y / d, chord.x / d, 0);
        const ON_3dPoint mid = 0.5 * (p0 + p1) - left * (b * d / 2);
        ON_Arc arc;
        if (arc.Create(p0, mid, p1) && arc.IsValid()) pc->Append(new ON_ArcCurve(arc));
        else pc->Append(new ON_LineCurve(p0, p1));
    }
    return pc;
}

std::string mtextPlain(const std::string& raw)
{
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '{' || c == '}') continue;  // groups
        if (c != '\\' || i + 1 >= raw.size()) {
            out += c;
            continue;
        }
        const char k = raw[++i];
        switch (k) {
        case 'P':
        case 'X': out += '\n'; break;  // a new paragraph; \X ends a dimension's first line
        case '~': out += ' '; break;
        case '\\':
        case '{':
        case '}': out += k; break;
        case 'S': {  // stacked text a^b, a/b, a#b: written a/b
            const size_t e = raw.find(';', i);
            const std::string stack = raw.substr(i + 1, e == std::string::npos ? std::string::npos : e - i - 1);
            for (char sc : stack) out += sc == '^' || sc == '#' ? '/' : sc;
            i = e == std::string::npos ? raw.size() : e;
            break;
        }
        case 'L':
        case 'l':
        case 'O':
        case 'o':
        case 'K':
        case 'k': break;  // underline, overline, strike through: on / off
        default: {
            // \f...; \H...; \W...; \Q...; \T...; \A...; \C...; \c...; \p...: formatting up to its semicolon
            const size_t e = raw.find(';', i);
            i = e == std::string::npos ? raw.size() : e;
            break;
        }
        }
    }
    return out;
}

std::string DxfReport::text(const std::string& file) const
{
    auto list = [](const std::map<std::string, int>& m) {
        std::string s;
        for (const auto& [k, n] : m) {
            if (n <= 0) continue;
            if (!s.empty()) s += ", ";
            s += std::to_string(n) + " " + k;
        }
        return s;
    };
    int total = 0;
    for (const auto& [k, n] : read) total += n;
    std::string s = "Read " + file + (binary ? " (binary DXF)" : "") + ": ";
    s += total ? list(read) : std::string("nothing Sophicfire can show");
    if (blocks) s += " (" + std::to_string(blocks) + (blocks == 1 ? " block" : " blocks") + ")";
    s += ".";
    if (const std::string left = list(skipped); !left.empty()) s += " Left out: " + left + ".";
    s += " " + std::to_string(layers) + (layers == 1 ? " layer" : " layers");
    if (newLayers) s += " (" + std::to_string(newLayers) + " new)";
    s += ".";
    if (units == ON::LengthUnitSystem::None) {
        s += " The file names no units ($INSUNITS): taken as the model's.";
    } else if (std::abs(scale - 1) > 1e-12) {
        char buf[160];
        std::snprintf(buf, sizeof buf, " The file is in %s: scaled by %g.", unitWord(units), scale);
        s += buf;
    } else {
        s += std::string(" Units: ") + unitWord(units) + ".";
    }
    if (paperSpace) s += " " + std::to_string(paperSpace) + " entities on paper-space layouts were left out.";
    if (hidden) s += " " + std::to_string(hidden) + " invisible entities came in hidden.";
    if (!brokeOff.empty()) s += " Reading stopped early: " + brokeOff + "; what came before it is in.";
    return s;
}

bool importDxfData(Document& doc, const std::string& bytes, const DxfOptions& options, std::vector<ObjectId>& ids,
                   DxfReport& report, std::string& error)
{
    Reader r(doc, options, report, ids);
    return r.run(bytes, error);
}

bool importDxf(Document& doc, const std::string& path, const DxfOptions& options, std::vector<ObjectId>& ids,
               DxfReport& report, std::string& error)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) {
        error = "there is no file " + path;
        return false;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return importDxfData(doc, bytes, options, ids, report, error);
}

}  // namespace dn

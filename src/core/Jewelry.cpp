// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Jewelry tools (docs/commands/jewelry.md, batch 18): tables, gems, shanks, seats. See Jewelry.h.
#include "core/SupportFolder.h"
#include "core/Jewelry.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "core/AnnotationStyles.h"
#include "core/Document.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/Units.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// ---------------------------------------------------------------- a small JSON reader (the tables only)

struct JValue {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<JValue> arr;
    std::vector<std::pair<std::string, JValue>> obj;
    const JValue* get(const std::string& key) const
    {
        for (const auto& [k, v] : obj)
            if (k == key) return &v;
        return nullptr;
    }
    std::string text(const std::string& key) const
    {
        const JValue* v = get(key);
        if (!v) return {};
        if (v->type == Type::String) return v->str;
        if (v->type == Type::Number) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", v->num);
            return buf;
        }
        return {};
    }
    double number(const std::string& key, double fallback = 0) const
    {
        const JValue* v = get(key);
        return v && v->type == Type::Number ? v->num : fallback;
    }
};

class JReader {
public:
    explicit JReader(const std::string& s) : m_s(s) {}
    bool read(JValue& out)
    {
        if (!value(out)) return false;
        space();
        return m_i == m_s.size();
    }

private:
    const std::string& m_s;
    size_t m_i = 0;
    void space()
    {
        while (m_i < m_s.size() && std::isspace(static_cast<unsigned char>(m_s[m_i]))) ++m_i;
    }
    bool lit(const char* w)
    {
        const size_t n = std::char_traits<char>::length(w);
        if (m_s.compare(m_i, n, w) != 0) return false;
        m_i += n;
        return true;
    }
    bool string(std::string& out)
    {
        if (m_i >= m_s.size() || m_s[m_i] != '"') return false;
        ++m_i;
        while (m_i < m_s.size() && m_s[m_i] != '"') {
            char c = m_s[m_i++];
            if (c == '\\' && m_i < m_s.size()) {
                const char e = m_s[m_i++];
                switch (e) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'u': {  // \uXXXX: kept as UTF-8
                    if (m_i + 4 > m_s.size()) return false;
                    const unsigned cp = unsigned(std::strtoul(m_s.substr(m_i, 4).c_str(), nullptr, 16));
                    m_i += 4;
                    if (cp < 0x80) out += char(cp);
                    else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
                    else out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
                    continue;
                }
                default: c = e;
                }
            }
            out += c;
        }
        if (m_i >= m_s.size()) return false;
        ++m_i;
        return true;
    }
    bool value(JValue& v)
    {
        space();
        if (m_i >= m_s.size()) return false;
        const char c = m_s[m_i];
        if (c == '{') {
            ++m_i;
            v.type = JValue::Type::Object;
            space();
            if (m_i < m_s.size() && m_s[m_i] == '}') return ++m_i, true;
            for (;;) {
                space();
                std::string key;
                if (!string(key)) return false;
                space();
                if (m_i >= m_s.size() || m_s[m_i] != ':') return false;
                ++m_i;
                JValue item;
                if (!value(item)) return false;
                v.obj.emplace_back(std::move(key), std::move(item));
                space();
                if (m_i < m_s.size() && m_s[m_i] == ',') {
                    ++m_i;
                    continue;
                }
                if (m_i < m_s.size() && m_s[m_i] == '}') return ++m_i, true;
                return false;
            }
        }
        if (c == '[') {
            ++m_i;
            v.type = JValue::Type::Array;
            space();
            if (m_i < m_s.size() && m_s[m_i] == ']') return ++m_i, true;
            for (;;) {
                JValue item;
                if (!value(item)) return false;
                v.arr.push_back(std::move(item));
                space();
                if (m_i < m_s.size() && m_s[m_i] == ',') {
                    ++m_i;
                    continue;
                }
                if (m_i < m_s.size() && m_s[m_i] == ']') return ++m_i, true;
                return false;
            }
        }
        if (c == '"') {
            v.type = JValue::Type::String;
            return string(v.str);
        }
        if (lit("true")) return v.type = JValue::Type::Bool, v.b = true, true;
        if (lit("false")) return v.type = JValue::Type::Bool, v.b = false, true;
        if (lit("null")) return v.type = JValue::Type::Null, true;
        char* end = nullptr;
        v.num = std::strtod(m_s.c_str() + m_i, &end);
        if (end == m_s.c_str() + m_i) return false;
        m_i = size_t(end - m_s.c_str());
        v.type = JValue::Type::Number;
        return true;
    }
};

// The tables built in (generated by CMake from data/jewelry/*.json).
const std::map<std::string, std::string>& builtInTables()
{
    static const std::map<std::string, std::string> t{
#include "core/JewelryData.inc"
    };
    return t;
}

std::mutex& tableMutex()
{
    static std::mutex m;
    return m;
}
std::string& tableFolderOverride()
{
    static std::string f;
    return f;
}
int& tableGeneration()
{
    static int g = 0;
    return g;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

JValue parsedTable(const std::string& name)
{
    JValue v;
    const std::string text = jewelryTableText(name);
    if (!JReader(text).read(v) || v.type != JValue::Type::Object) {
        // A broken copy of the user's: the built-in one.
        auto it = builtInTables().find(name);
        v = {};
        if (it != builtInTables().end()) JReader(it->second).read(v);
    }
    return v;
}

}  // namespace

// ---------------------------------------------------------------- tables

std::string jewelryTableText(const std::string& name)
{
    std::vector<std::filesystem::path> places;
    {
        std::lock_guard<std::mutex> lock(tableMutex());
        if (!tableFolderOverride().empty()) places.push_back(std::filesystem::path(tableFolderOverride()) / (name + ".json"));
    }
    if (places.empty()) {
        if (const char* s = std::getenv("DNURBS_SETTINGS_DIR"); s && *s)
            places.push_back(std::filesystem::path(s) / "jewelry" / (name + ".json"));
        else if (const std::string h = supportFolder(); !h.empty())
            places.push_back(std::filesystem::path(h) / "Sophicfire" / "jewelry" / (name + ".json"));
    }
    for (const auto& p : places) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::string t = readFile(p);
            if (!t.empty()) return t;
        }
    }
    auto it = builtInTables().find(name);
    return it == builtInTables().end() ? std::string() : it->second;
}

void setJewelryTableFolder(const std::string& folder)
{
    std::lock_guard<std::mutex> lock(tableMutex());
    tableFolderOverride() = folder;
    ++tableGeneration();
}

namespace {

std::mutex& cacheMutex()
{
    static std::mutex m;
    return m;
}
int currentGeneration()
{
    std::lock_guard<std::mutex> lock(tableMutex());
    return tableGeneration();
}

template <class T, class Make>
const T& cachedTable(Make make)
{
    static T value;
    static int generation = -1;
    std::lock_guard<std::mutex> lock(cacheMutex());
    const int now = currentGeneration();
    if (generation != now) {
        generation = now;
        value = make();
    }
    return value;
}

std::vector<RingSizeStandard> loadRingSizes()
{
    std::vector<RingSizeStandard> out;
    const JValue v = parsedTable("ring_sizes");
    const JValue* list = v.get("standards");
    if (!list) return out;
    for (const JValue& s : list->arr) {
        RingSizeStandard st;
        st.id = s.text("id");
        st.name = s.text("name");
        st.rule = s.text("rule");
        if (const JValue* sizes = s.get("sizes"))
            for (const JValue& e : sizes->arr) {
                RingSizeEntry r;
                r.size = e.text("size");
                r.diameter = e.number("diameter");
                r.circumference = e.number("circumference", r.diameter * ON_PI);
                if (r.diameter <= 0 && r.circumference > 0) r.diameter = r.circumference / ON_PI;
                if (!r.size.empty() && r.diameter > 0) st.sizes.push_back(r);
            }
        if (!st.id.empty()) out.push_back(std::move(st));
    }
    return out;
}

std::vector<Density> loadDensities(const char* table, const char* key)
{
    std::vector<Density> out;
    const JValue v = parsedTable(table);
    if (const JValue* list = v.get(key))
        for (const JValue& e : list->arr) {
            Density d;
            d.id = e.text("id");
            d.name = e.text("name");
            if (d.name.empty()) d.name = d.id;
            d.density = e.number("density");
            if (!d.id.empty() && d.density > 0) out.push_back(d);
        }
    return out;
}

// "7 1/2" -> 7.5, "7.50" -> 7.5; nothing for words.
std::optional<double> sizeNumber(const std::string& t)
{
    std::istringstream in(t);
    double whole = 0;
    if (!(in >> whole)) return std::nullopt;
    std::string rest;
    in >> rest;
    if (rest.empty()) return whole;
    int a = 0, b = 0;
    if (std::sscanf(rest.c_str(), "%d/%d", &a, &b) == 2 && b > 0) return whole + double(a) / b;
    return std::nullopt;
}

}  // namespace

const std::vector<RingSizeStandard>& ringSizeStandards() { return cachedTable<std::vector<RingSizeStandard>>(loadRingSizes); }

const RingSizeStandard* ringSizeStandard(const std::string& id)
{
    for (const auto& s : ringSizeStandards())
        if (lower(s.id) == lower(trim(id))) return &s;
    return nullptr;
}

std::optional<RingSizeEntry> ringSize(const std::string& standard, const std::string& size)
{
    const RingSizeStandard* st = ringSizeStandard(standard);
    if (!st) return std::nullopt;
    std::string want = lower(trim(size));
    // "N 1/2", "n½" -> "n1/2".
    want.erase(std::remove(want.begin(), want.end(), ' '), want.end());
    if (auto p = want.find("\xC2\xBD"); p != std::string::npos) want.replace(p, 2, "1/2");
    for (const auto& e : st->sizes) {
        std::string have = lower(e.size);
        have.erase(std::remove(have.begin(), have.end(), ' '), have.end());
        if (have == want) return e;
    }
    if (const auto n = sizeNumber(trim(size)))
        for (const auto& e : st->sizes)
            if (const auto m = sizeNumber(e.size); m && std::abs(*m - *n) < 1e-9) return e;
    return std::nullopt;
}

std::optional<RingSizeEntry> nearestRingSize(const std::string& standard, double diameter)
{
    const RingSizeStandard* st = ringSizeStandard(standard);
    if (!st || st->sizes.empty()) return std::nullopt;
    const RingSizeEntry* best = &st->sizes[0];
    for (const auto& e : st->sizes)
        if (std::abs(e.diameter - diameter) < std::abs(best->diameter - diameter)) best = &e;
    return *best;
}

const std::vector<Density>& metalDensities()
{
    return cachedTable<std::vector<Density>>([] { return loadDensities("metals", "metals"); });
}
const std::vector<Density>& gemMaterials()
{
    return cachedTable<std::vector<Density>>([] { return loadDensities("gem_materials", "materials"); });
}

const Density* findDensity(const std::vector<Density>& list, const std::string& text)
{
    const std::string t = lower(trim(text));
    if (t.empty()) return nullptr;
    for (const auto& d : list)
        if (lower(d.id) == t || lower(d.name) == t) return &d;
    const Density* found = nullptr;
    for (const auto& d : list)
        if (lower(d.id).rfind(t, 0) == 0 || lower(d.name).rfind(t, 0) == 0) {
            if (found) return nullptr;  // not unique
            found = &d;
        }
    return found;
}

// ---------------------------------------------------------------- units

double mmToDoc(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()); }

std::string jewelryUnitWarning(const Document& doc)
{
    if (doc.units() == ON::LengthUnitSystem::Millimeters) return {};
    return "This file is in " + unitsName(doc.units()) +
           ", not millimetres: jewelry sizes are taken in millimetres and made to scale in the file's unit.";
}

// ---------------------------------------------------------------- polyhedra

std::unique_ptr<ON_Brep> polyhedronBrep(const std::vector<ON_3dPoint>& points, const std::vector<std::vector<int>>& faces, double tol)
{
    auto b = std::make_unique<ON_Brep>();
    std::vector<int> vmap(points.size(), -1);
    std::map<std::pair<int, int>, int> emap;
    auto bv = [&](int v) {
        if (vmap[size_t(v)] < 0) vmap[size_t(v)] = b->NewVertex(points[size_t(v)], tol).m_vertex_index;
        return vmap[size_t(v)];
    };
    auto be = [&](int a, int c) {
        const auto key = std::minmax(a, c);
        auto it = emap.find(key);
        if (it != emap.end()) return it->second;
        const int c3 = b->AddEdgeCurve(new ON_LineCurve(points[size_t(key.first)], points[size_t(key.second)]));
        const int v0 = bv(key.first), v1 = bv(key.second);
        ON_BrepEdge& e = b->NewEdge(b->m_V[v0], b->m_V[v1], c3, nullptr, tol);
        emap[key] = e.m_edge_index;
        return e.m_edge_index;
    };
    for (const auto& loop : faces) {
        if (loop.size() < 3) return nullptr;
        // Newell's normal, the loop's own direction (counterclockwise from outside: out).
        ON_3dVector n(0, 0, 0);
        ON_3dPoint c(0, 0, 0);
        for (size_t i = 0; i < loop.size(); ++i) {
            const ON_3dPoint& p = points[size_t(loop[i])];
            const ON_3dPoint& q = points[size_t(loop[(i + 1) % loop.size()])];
            n.x += (p.y - q.y) * (p.z + q.z);
            n.y += (p.z - q.z) * (p.x + q.x);
            n.z += (p.x - q.x) * (p.y + q.y);
            c += p;
        }
        c /= double(loop.size());
        if (!n.Unitize()) return nullptr;
        ON_3dVector x = points[size_t(loop[1])] - points[size_t(loop[0])];
        x = x - (x * n) * n;
        if (!x.Unitize()) {
            x.PerpendicularTo(n);
            x.Unitize();
        }
        const ON_Plane pl(c, x, ON_CrossProduct(n, x));
        ON_BoundingBox box;
        std::vector<ON_2dPoint> uv;
        for (int v : loop) {
            const ON_3dPoint& p = points[size_t(v)];
            if (std::abs(pl.DistanceTo(p)) > tol) return nullptr;  // not planar
            double s = 0, t = 0;
            pl.ClosestPointTo(p, &s, &t);
            uv.emplace_back(s, t);
            box.Set(ON_3dPoint(s, t, 0), box.IsValid());
        }
        auto ps = std::make_unique<ON_PlaneSurface>(pl);
        ps->SetExtents(0, ON_Interval(box.m_min.x, box.m_max.x), true);
        ps->SetExtents(1, ON_Interval(box.m_min.y, box.m_max.y), true);
        const int si = b->AddSurface(ps.release());
        ON_BrepFace& nf = b->NewFace(si);
        nf.m_bRev = false;
        const int fi = nf.m_face_index;
        const int li = b->NewLoop(ON_BrepLoop::outer, b->m_F[fi]).m_loop_index;
        for (size_t i = 0; i < loop.size(); ++i) {
            const int a = loop[i], c2 = loop[(i + 1) % loop.size()];
            const int ei = be(a, c2);
            const bool against = b->m_E[ei].m_vi[0] != bv(a);
            const int t2 = b->AddTrimCurve(new ON_LineCurve(uv[i], uv[(i + 1) % loop.size()]));
            b->NewTrim(b->m_E[ei], against, b->m_L[li], t2);
        }
    }
    b->SetTrimIsoFlags();
    b->SetTrimTypeFlags();
    for (int i = 0; i < b->m_T.Count(); ++i) b->m_T[i].m_tolerance[0] = b->m_T[i].m_tolerance[1] = 0;
    for (int i = 0; i < b->m_F.Count(); ++i) b->SetTrimBoundingBoxes(b->m_F[i], true);
    if (!b->IsValid() || !b->IsSolid()) return nullptr;
    return b;
}

namespace {

// A tier of a faceted solid: the outline scaled by s about the origin, grown by d (keeping each side parallel), at z.
struct Tier {
    double s = 1, d = 0, z = 0;
};

// The outward miter of each corner (moving every side out by 1 moves the corner by this).
std::vector<ON_2dVector> miters(const std::vector<ON_2dPoint>& o)
{
    const size_t n = o.size();
    std::vector<ON_2dVector> m(n);
    for (size_t i = 0; i < n; ++i) {
        const ON_2dPoint& a = o[(i + n - 1) % n];
        const ON_2dPoint& b = o[i];
        const ON_2dPoint& c = o[(i + 1) % n];
        ON_2dVector e1 = b - a, e2 = c - b;
        e1.Unitize();
        e2.Unitize();
        const ON_2dVector n1(e1.y, -e1.x), n2(e2.y, -e2.x);  // outward for a counterclockwise outline
        const double k = 1 + n1 * n2;
        m[i] = k > 1e-6 ? (n1 + n2) / k : n1;
    }
    return m;
}

// A closed solid from tiers bottom to top (a tier of scale 0 and no growth is a point), in `frame`, scaled.
std::unique_ptr<ON_Brep> tieredSolid(const std::vector<ON_2dPoint>& outline, const std::vector<Tier>& tiers, const ON_Plane& frame,
                                     double scale, std::vector<ON_3dPoint>* pointsOut = nullptr,
                                     std::vector<std::vector<int>>* facesOut = nullptr)
{
    const int n = int(outline.size());
    if (n < 3 || tiers.size() < 2) return nullptr;
    const auto m = miters(outline);
    std::vector<ON_3dPoint> pts;
    std::vector<int> first;  // each tier's first point (a point tier has one)
    std::vector<bool> apex;
    for (const Tier& t : tiers) {
        first.push_back(int(pts.size()));
        const bool point = t.s == 0 && t.d == 0;
        apex.push_back(point);
        if (point) {
            pts.push_back(frame.origin + frame.zaxis * (t.z * scale));
            continue;
        }
        for (int i = 0; i < n; ++i) {
            const ON_2dPoint q = t.s * outline[size_t(i)] + t.d * m[size_t(i)];
            pts.push_back(frame.PointAt(q.x * scale, q.y * scale) + frame.zaxis * (t.z * scale));
        }
    }
    std::vector<std::vector<int>> faces;
    if (!apex.front()) {
        std::vector<int> cap;
        for (int i = n - 1; i >= 0; --i) cap.push_back(first.front() + i);
        faces.push_back(cap);
    }
    for (size_t k = 0; k + 1 < tiers.size(); ++k) {
        const int a = first[k], b = first[k + 1];
        for (int i = 0; i < n; ++i) {
            const int j = (i + 1) % n;
            if (apex[k] && apex[k + 1]) return nullptr;
            if (apex[k]) faces.push_back({a, b + j, b + i});
            else if (apex[k + 1]) faces.push_back({a + i, a + j, b});
            else faces.push_back({a + i, a + j, b + j, b + i});
        }
    }
    if (!apex.back()) {
        std::vector<int> cap;
        for (int i = 0; i < n; ++i) cap.push_back(first.back() + i);
        faces.push_back(cap);
    }
    if (pointsOut) *pointsOut = pts;
    if (facesOut) *facesOut = faces;
    return polyhedronBrep(pts, faces, 1e-7 * (1 + frame.origin.DistanceTo(ON_3dPoint::Origin)) + 1e-9 * scale);
}

double polyhedronVolume(const std::vector<ON_3dPoint>& pts, const std::vector<std::vector<int>>& faces)
{
    double v = 0;
    for (const auto& f : faces)
        for (size_t i = 1; i + 1 < f.size(); ++i) {
            const ON_3dVector a(pts[size_t(f[0])]), b(pts[size_t(f[i])]), c(pts[size_t(f[i + 1])]);
            v += a * ON_CrossProduct(b, c) / 6.0;
        }
    return std::abs(v);
}

// ---------------------------------------------------------------- gem user data

const ON_UUID kDnurbsApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");

class GemData : public ON_UserData {
    ON_OBJECT_DECLARE(GemData);

public:
    GemData()
    {
        m_userdata_uuid = GemData::m_GemData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    GemData(const GemData& o) : ON_UserData(o), m_info(o.m_info) {}
    GemData& operator=(const GemData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            m_info = o.m_info;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire gem";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const GemSpec& s = m_info.spec;
        bool ok = a.WriteInt(int(s.cut)) && a.WriteDouble(s.width) && a.WriteDouble(s.length) && a.WriteDouble(s.table) &&
                  a.WriteDouble(s.crown) && a.WriteDouble(s.girdle) && a.WriteDouble(s.pavilion) &&
                  a.WriteString(ON_String(s.material.c_str())) && a.WritePlane(m_info.frame) && a.WriteDouble(m_info.scale);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        GemInfo g;
        int cut = 0;
        ON_String mat;
        bool ok = major == 1 && a.ReadInt(&cut) && a.ReadDouble(&g.spec.width) && a.ReadDouble(&g.spec.length) &&
                  a.ReadDouble(&g.spec.table) && a.ReadDouble(&g.spec.crown) && a.ReadDouble(&g.spec.girdle) &&
                  a.ReadDouble(&g.spec.pavilion) && a.ReadString(mat) && a.ReadPlane(g.frame) && a.ReadDouble(&g.scale);
        if (ok && cut >= 0 && cut < int(allGemCuts().size())) {
            g.spec.cut = GemCut(cut);
            g.spec.material = mat.Array() ? mat.Array() : "Diamond";
            m_info = g;
        }
        return a.EndRead3dmChunk() && ok;
    }
    // Moved, turned or scaled with the gem: its frame (and size, for a uniform scale) follow.
    bool Transform(const ON_Xform& xf) override
    {
        ON_3dVector x = m_info.frame.xaxis;
        x.Transform(xf);
        const double k = x.Length();
        m_info.frame.Transform(xf);
        if (k > 0 && std::abs(k - 1) > 1e-12) m_info.scale *= k;
        return ON_UserData::Transform(xf);
    }

    GemInfo m_info;
};

ON_OBJECT_IMPLEMENT(GemData, ON_UserData, "4f8a2d17-6c3b-4e91-b5d0-8a7e1c2f9b63");

std::string pct(double f)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g%%", std::round(f * 1000) / 10);
    return buf;
}
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", std::round(v * 1000) / 1000);
    return buf;
}

// Points round an arc of a circle (centre c, radius r) from angle a0 to a1, n steps, the last left out.
void arcPoints(std::vector<ON_2dPoint>& out, const ON_2dPoint& c, double r, double a0, double a1, int n)
{
    for (int i = 0; i < n; ++i) {
        const double a = a0 + (a1 - a0) * i / n;
        out.emplace_back(c.x + r * std::cos(a), c.y + r * std::sin(a));
    }
}

// Rectangle w x l with corners cut by `cut` (0: square corners), counterclockwise from the right side's bottom.
std::vector<ON_2dPoint> cutRectangle(double w, double l, double cut)
{
    const double x = w / 2, y = l / 2;
    using P = ON_2dPoint;
    if (cut <= 0) return {P(x, -y), P(x, y), P(-x, y), P(-x, -y)};
    return {P(x, -y + cut), P(x, y - cut), P(x - cut, y), P(-x + cut, y), P(-x, y - cut), P(-x, -y + cut), P(-x + cut, -y), P(x - cut, -y)};
}

}  // namespace

// ---------------------------------------------------------------- gems

const std::vector<GemCut>& allGemCuts()
{
    static const std::vector<GemCut> c{GemCut::Round,   GemCut::Princess, GemCut::Oval,  GemCut::Pear,
                                       GemCut::Marquise, GemCut::Emerald, GemCut::Cushion, GemCut::Heart,
                                       GemCut::Baguette, GemCut::Trillion, GemCut::Asscher, GemCut::Radiant};
    return c;
}

const char* gemCutName(GemCut c)
{
    switch (c) {
    case GemCut::Round: return "Round";
    case GemCut::Princess: return "Princess";
    case GemCut::Oval: return "Oval";
    case GemCut::Pear: return "Pear";
    case GemCut::Marquise: return "Marquise";
    case GemCut::Emerald: return "Emerald";
    case GemCut::Cushion: return "Cushion";
    case GemCut::Heart: return "Heart";
    case GemCut::Baguette: return "Baguette";
    case GemCut::Trillion: return "Trillion";
    case GemCut::Asscher: return "Asscher";
    case GemCut::Radiant: return "Radiant";
    }
    return "Round";
}

std::optional<GemCut> gemCutNamed(const std::string& text)
{
    const std::string t = lower(trim(text));
    if (t.empty()) return std::nullopt;
    std::optional<GemCut> found;
    for (GemCut c : allGemCuts()) {
        const std::string n = lower(gemCutName(c));
        if (n == t) return c;
        if (n.rfind(t, 0) == 0) {
            if (found) return std::nullopt;
            found = c;
        }
    }
    return found;
}

bool gemCutIsSquare(GemCut c)
{
    return c == GemCut::Round || c == GemCut::Princess || c == GemCut::Cushion || c == GemCut::Asscher || c == GemCut::Heart ||
           c == GemCut::Trillion;
}

GemSpec standardGem(GemCut cut, double width, double length)
{
    // Typical published proportions (fractions of the width): table width, crown height, girdle thickness, pavilion
    // depth, and the usual length-to-width ratio.
    struct P {
        double table, crown, girdle, pavilion, ratio;
    };
    P p{0.56, 0.16, 0.03, 0.43, 1.0};
    switch (cut) {
    case GemCut::Round: p = {0.56, 0.16, 0.03, 0.43, 1.0}; break;
    case GemCut::Princess: p = {0.70, 0.10, 0.03, 0.62, 1.0}; break;
    case GemCut::Oval: p = {0.56, 0.14, 0.03, 0.43, 1.4}; break;
    case GemCut::Pear: p = {0.56, 0.14, 0.03, 0.43, 1.6}; break;
    case GemCut::Marquise: p = {0.57, 0.13, 0.03, 0.44, 2.0}; break;
    case GemCut::Emerald: p = {0.65, 0.12, 0.03, 0.50, 1.4}; break;
    case GemCut::Cushion: p = {0.62, 0.14, 0.03, 0.50, 1.0}; break;
    case GemCut::Heart: p = {0.56, 0.14, 0.03, 0.45, 1.0}; break;
    case GemCut::Baguette: p = {0.70, 0.10, 0.03, 0.45, 2.5}; break;
    case GemCut::Trillion: p = {0.60, 0.10, 0.03, 0.35, 1.0}; break;
    case GemCut::Asscher: p = {0.65, 0.14, 0.03, 0.50, 1.0}; break;
    case GemCut::Radiant: p = {0.67, 0.12, 0.03, 0.55, 1.25}; break;
    }
    GemSpec s;
    s.cut = cut;
    s.width = width;
    s.length = length > 0 ? length : width * p.ratio;
    s.table = p.table;
    s.crown = p.crown;
    s.girdle = p.girdle;
    s.pavilion = p.pavilion;
    return s;
}

std::string gemSpecText(const GemSpec& s)
{
    return std::string(gemCutName(s.cut)) + " " + num(s.width) + " x " + num(s.length) + " mm, table " + pct(s.table) +
           ", crown " + pct(s.crown) + ", girdle " + pct(s.girdle) + ", pavilion " + pct(s.pavilion) + ", " + s.material;
}

std::optional<GemSpec> parseGemSpec(const std::string& text, const GemSpec& base, std::string* why)
{
    GemSpec s = base;
    auto fail = [&](const std::string& w) -> std::optional<GemSpec> {
        if (why) *why = w;
        return std::nullopt;
    };
    // Words separated by commas or spaces; "Key=value" or the shown form ("Round 5 x 5 mm, table 56%, ...").
    std::string t = text;
    for (char& c : t)
        if (c == ',') c = ' ';
    std::istringstream in(t);
    std::vector<std::string> words;
    for (std::string w; in >> w;) words.push_back(w);
    auto fraction = [](std::string v) -> std::optional<double> {
        const bool percent = !v.empty() && v.back() == '%';
        if (percent) v.pop_back();
        char* end = nullptr;
        const double d = std::strtod(v.c_str(), &end);
        if (end == v.c_str() || *end) return std::nullopt;
        return percent || d > 1.5 ? d / 100 : d;
    };
    auto number = [](const std::string& v) -> std::optional<double> {
        char* end = nullptr;
        const double d = std::strtod(v.c_str(), &end);
        if (end == v.c_str() || *end) return std::nullopt;
        return d;
    };
    bool lengthGiven = false, cutChanged = false, widthGiven = false;
    std::vector<double> sizes;  // bare numbers: width, then length
    for (size_t i = 0; i < words.size(); ++i) {
        std::string w = words[i];
        std::string key, value;
        if (const auto eq = w.find('='); eq != std::string::npos) key = lower(w.substr(0, eq)), value = w.substr(eq + 1);
        else if (i + 1 < words.size() && (lower(w) == "table" || lower(w) == "crown" || lower(w) == "girdle" || lower(w) == "pavilion"))
            key = lower(w), value = words[++i];
        if (!key.empty()) {
            if (key == "cut") {
                const auto c = gemCutNamed(value);
                if (!c) return fail("Unknown cut: " + value);
                if (*c != s.cut) cutChanged = true;
                s.cut = *c;
            } else if (key == "size" || key == "width" || key == "diameter") {
                const auto v = number(value);
                if (!v || *v <= 0) return fail("A size must be a positive number.");
                s.width = *v;
                widthGiven = true;
            } else if (key == "length") {
                const auto v = number(value);
                if (!v || *v <= 0) return fail("A size must be a positive number.");
                s.length = *v;
                lengthGiven = true;
            } else if (key == "table" || key == "crown" || key == "girdle" || key == "pavilion") {
                const auto v = fraction(value);
                if (!v || *v < 0) return fail("Proportions are fractions of the width, or percentages.");
                (key == "table" ? s.table : key == "crown" ? s.crown : key == "girdle" ? s.girdle : s.pavilion) = *v;
            } else if (key == "material" || key == "stone") {
                const Density* d = findDensity(gemMaterials(), value);
                if (!d) return fail("Unknown stone: " + value);
                s.material = d->id;
            } else {
                return fail("Unknown setting: " + key);
            }
            continue;
        }
        if (lower(w) == "x" || lower(w) == "mm") continue;
        if (const auto c = gemCutNamed(w); c && !number(w)) {
            if (*c != s.cut) cutChanged = true;
            s.cut = *c;
            continue;
        }
        if (const auto v = number(w)) {
            if (*v <= 0) return fail("A size must be a positive number.");
            sizes.push_back(*v);
            continue;
        }
        if (const Density* d = findDensity(gemMaterials(), w)) {
            s.material = d->id;
            continue;
        }
        return fail("Not understood: " + w);
    }
    if (!sizes.empty()) s.width = sizes[0], widthGiven = true;
    if (sizes.size() > 1) s.length = sizes[1], lengthGiven = true;
    if (cutChanged) {
        // A new cut takes its own proportions unless they were given too.
        const GemSpec std = standardGem(s.cut, s.width, lengthGiven ? s.length : 0);
        auto given = [&](const char* k) {
            for (size_t i = 0; i < words.size(); ++i)
                if (lower(words[i]).rfind(k, 0) == 0) return true;
            return false;
        };
        if (!given("table")) s.table = std.table;
        if (!given("crown")) s.crown = std.crown;
        if (!given("girdle")) s.girdle = std.girdle;
        if (!given("pavilion")) s.pavilion = std.pavilion;
        if (!lengthGiven) s.length = std.length;
    } else if (!lengthGiven && widthGiven) {
        // A new width keeps the length-to-width ratio.
        s.length = base.width > 0 ? base.length * s.width / base.width : s.width;
    }
    if (gemCutIsSquare(s.cut) && !lengthGiven && s.cut != GemCut::Heart && s.cut != GemCut::Trillion) s.length = s.width;
    if (s.width <= 0 || s.length <= 0) return fail("A size must be a positive number.");
    if (s.table <= 0.05 || s.table >= 0.98) return fail("The table must be between 5% and 98% of the width.");
    if (s.crown <= 0 || s.pavilion <= 0 || s.girdle < 0 || s.crown > 1 || s.pavilion > 2 || s.girdle > 0.5)
        return fail("Crown and pavilion must be above nothing, the girdle not below it.");
    return s;
}

std::vector<ON_2dPoint> gemOutline(const GemSpec& s)
{
    const double w = s.width, l = s.length, a = w / 2, b = l / 2;
    std::vector<ON_2dPoint> o;
    switch (s.cut) {
    case GemCut::Round:
        arcPoints(o, ON_2dPoint(0, 0), a, 0, 2 * ON_PI, 32);
        break;
    case GemCut::Oval:
        for (int i = 0; i < 32; ++i) {
            const double t = 2 * ON_PI * i / 32;
            o.emplace_back(a * std::cos(t), b * std::sin(t));
        }
        break;
    case GemCut::Cushion:  // a rounded square: |x/a|^3 + |y/b|^3 = 1
        for (int i = 0; i < 32; ++i) {
            const double t = 2 * ON_PI * i / 32, c = std::cos(t), sn = std::sin(t);
            o.emplace_back(a * std::copysign(std::pow(std::abs(c), 2.0 / 3.0), c), b * std::copysign(std::pow(std::abs(sn), 2.0 / 3.0), sn));
        }
        break;
    case GemCut::Marquise: {  // two arcs meeting in points at the ends of the length
        const double r = (a * a + b * b) / (2 * a);
        const double h = std::asin(std::min(1.0, b / r));
        arcPoints(o, ON_2dPoint(a - r, 0), r, -h, h, 16);
        arcPoints(o, ON_2dPoint(r - a, 0), r, ON_PI - h, ON_PI + h, 16);
        break;
    }
    case GemCut::Pear: {  // a round end below, a point above
        const double yc = -b + a;          // the round end's centre
        const double dy = b - yc;          // from it to the point
        const double r = (a * a + dy * dy) / (2 * a);
        const double h = std::asin(std::min(1.0, dy / r));
        arcPoints(o, ON_2dPoint(a - r, yc), r, 0, h, 8);           // right side up to the point
        arcPoints(o, ON_2dPoint(r - a, yc), r, ON_PI - h, ON_PI, 8);  // left side down from it
        arcPoints(o, ON_2dPoint(0, yc), a, ON_PI, 2 * ON_PI, 16);   // the round end
        break;
    }
    case GemCut::Heart: {  // a heart curve, the point below, fitted to w x l
        std::vector<ON_2dPoint> raw;
        for (int i = 0; i < 40; ++i) {
            const double t = ON_PI + 2 * ON_PI * i / 40;  // from the point round
            const double x = 16 * std::pow(std::sin(t), 3);
            const double y = 13 * std::cos(t) - 5 * std::cos(2 * t) - 2 * std::cos(3 * t) - std::cos(4 * t);
            raw.emplace_back(-x, y);
        }
        ON_BoundingBox box;
        for (const auto& p : raw) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
        const ON_3dPoint c = box.Center();
        // Counterclockwise from the point: the curve above runs clockwise for -x; keep it counterclockwise.
        for (const auto& p : raw) o.emplace_back((p.x - c.x) * w / (box.m_max.x - box.m_min.x), (p.y - c.y) * l / (box.m_max.y - box.m_min.y));
        double area = 0;
        for (size_t i = 0; i < o.size(); ++i) area += o[i].x * o[(i + 1) % o.size()].y - o[(i + 1) % o.size()].x * o[i].y;
        if (area < 0) std::reverse(o.begin(), o.end());
        break;
    }
    case GemCut::Trillion: {  // a triangle with slightly bowed sides, a corner up, w wide and l high
        const ON_2dPoint c[3] = {ON_2dPoint(-a, -b), ON_2dPoint(a, -b), ON_2dPoint(0, b)};
        for (int k = 0; k < 3; ++k) {
            const ON_2dPoint p = c[k], q = c[(k + 1) % 3];
            ON_2dVector n(q.y - p.y, -(q.x - p.x));
            n.Unitize();
            for (int i = 0; i < 4; ++i) {
                const double t = i / 4.0;
                const double bow = 0.06 * w * 4 * t * (1 - t);
                o.push_back(p + t * (q - p) + bow * n);
            }
        }
        // Centred on its box.
        const double my = 0;  // already centred: from -b to b
        for (auto& p : o) p.y -= my;
        break;
    }
    case GemCut::Princess:
    case GemCut::Baguette: o = cutRectangle(w, l, 0); break;
    case GemCut::Emerald: o = cutRectangle(w, l, 0.15 * std::min(w, l)); break;
    case GemCut::Asscher: o = cutRectangle(w, l, 0.22 * std::min(w, l)); break;
    case GemCut::Radiant: o = cutRectangle(w, l, 0.12 * std::min(w, l)); break;
    }
    // Exactly w x l, centred.
    ON_BoundingBox box;
    for (const auto& p : o) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
    const ON_3dPoint c = box.Center();
    const double bx = box.m_max.x - box.m_min.x, by = box.m_max.y - box.m_min.y;
    if (bx > 0 && by > 0)
        for (auto& p : o) p = ON_2dPoint((p.x - c.x) * w / bx, (p.y - c.y) * l / by);
    return o;
}

namespace {

bool stepCut(GemCut c) { return c == GemCut::Emerald || c == GemCut::Baguette || c == GemCut::Asscher; }

std::vector<Tier> gemTiers(const GemSpec& s)
{
    const double w = s.width, g = s.girdle * w / 2, crown = s.crown * w, pav = s.pavilion * w, t = s.table;
    std::vector<Tier> tiers;
    tiers.push_back({0, 0, -g - pav});  // the culet
    if (stepCut(s.cut)) {
        tiers.push_back({0.35, 0, -g - pav * 0.72});
        tiers.push_back({0.7, 0, -g - pav * 0.38});
    } else {
        tiers.push_back({0.6, 0, -g - pav * 0.45});
    }
    tiers.push_back({1, 0, -g});
    if (g > 0) tiers.push_back({1, 0, g});
    if (stepCut(s.cut)) tiers.push_back({1 - (1 - t) * 0.5, 0, g + crown * 0.5});
    else tiers.push_back({1 - (1 - t) * 0.45, 0, g + crown * 0.55});
    tiers.push_back({t, 0, g + crown});  // the table
    return tiers;
}

}  // namespace

double gemGirdleTop(const GemSpec& s) { return s.girdle * s.width / 2; }
double gemTableTop(const GemSpec& s) { return gemGirdleTop(s) + s.crown * s.width; }
double gemCuletBottom(const GemSpec& s) { return -gemGirdleTop(s) - s.pavilion * s.width; }

std::unique_ptr<ON_Brep> gemBrep(const GemSpec& s, const ON_Plane& frame, double scale)
{
    if (s.width <= 0 || s.length <= 0 || scale <= 0) return nullptr;
    auto b = tieredSolid(gemOutline(s), gemTiers(s), frame, scale);
    if (b) setGemData(*b, {s, frame, scale});
    return b;
}

double gemVolume(const GemSpec& s)
{
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;
    if (!tieredSolid(gemOutline(s), gemTiers(s), ON_xy_plane, 1, &pts, &faces)) return 0;
    return polyhedronVolume(pts, faces);
}

double gemCarats(const GemSpec& s)
{
    const Density* d = findDensity(gemMaterials(), s.material);
    const double density = d ? d->density : 3.52;
    return gemVolume(s) / 1000.0 * density * 5.0;  // mm3 -> cm3, g, carats (0.2 g)
}

std::optional<GemInfo> gemOf(const ON_Geometry& g)
{
    const auto* d = GemData::Cast(g.GetUserData(GemData::m_GemData_class_rtti.Uuid()));
    if (!d) return std::nullopt;
    return d->m_info;
}

void setGemData(ON_Geometry& g, const GemInfo& info)
{
    if (ON_UserData* old = g.GetUserData(GemData::m_GemData_class_rtti.Uuid())) {
        g.DetachUserData(old);
        delete old;
    }
    auto* d = new GemData;
    d->m_info = info;
    if (!g.AttachUserData(d)) delete d;
}

bool changeGem(Document& doc, std::uint64_t id, const GemSpec& spec, std::string* why)
{
    const Object* o = doc.find(id);
    const auto info = o && o->geometry ? gemOf(*o->geometry) : std::nullopt;
    if (!info) {
        if (why) *why = "That is not a gem.";
        return false;
    }
    auto b = gemBrep(spec, info->frame, info->scale);
    if (!b) {
        if (why) *why = "A gem of that size and those proportions cannot be made.";
        return false;
    }
    return doc.replace(id, *b);
}

// ---------------------------------------------------------------- rings

const char* shankProfileName(ShankProfile p)
{
    switch (p) {
    case ShankProfile::D: return "D";
    case ShankProfile::Flat: return "Flat";
    case ShankProfile::Round: return "Round";
    case ShankProfile::Knife: return "Knife";
    case ShankProfile::Square: return "Square";
    case ShankProfile::Curve: return "Curve";
    }
    return "D";
}

std::optional<ShankProfile> shankProfileNamed(const std::string& text)
{
    const std::string t = lower(trim(text));
    for (ShankProfile p : {ShankProfile::D, ShankProfile::Flat, ShankProfile::Round, ShankProfile::Knife, ShankProfile::Square,
                           ShankProfile::Curve})
        if (!t.empty() && lower(shankProfileName(p)).rfind(t, 0) == 0) return p;
    if (t == "dshape" || t == "d-shape" || t == "d_shape") return ShankProfile::D;
    return std::nullopt;
}

namespace {

// A closed degree-2 curve from pieces (a, mid, b, weight of mid): straight pieces have mid halfway and weight 1.
struct Piece {
    ON_2dPoint a, m, b;
    double w = 1;
};
Piece line(double ax, double ay, double bx, double by)
{
    const ON_2dPoint a(ax, ay), b(bx, by);
    return {a, ON_2dPoint(0.5 * (a.x + b.x), 0.5 * (a.y + b.y)), b, 1};
}
// A quarter ellipse from a to b about centre c (a - c and b - c square to each other).
Piece quarter(double cx, double cy, double ax, double ay, double bx, double by)
{
    return {ON_2dPoint(ax, ay), ON_2dPoint(ax + bx - cx, ay + by - cy), ON_2dPoint(bx, by), std::sqrt(0.5)};
}

std::unique_ptr<ON_NurbsCurve> fromPieces(const std::vector<Piece>& pieces)
{
    const int n = int(pieces.size());
    auto c = std::make_unique<ON_NurbsCurve>(3, true, 3, 2 * n + 1);
    for (int i = 0; i < n; ++i) {
        const Piece& p = pieces[size_t(i)];
        c->SetCV(2 * i, ON_4dPoint(p.a.x, p.a.y, 0, 1));
        c->SetCV(2 * i + 1, ON_4dPoint(p.m.x * p.w, p.m.y * p.w, 0, p.w));
    }
    const Piece& last = pieces.back();
    c->SetCV(2 * n, ON_4dPoint(last.b.x, last.b.y, 0, 1));
    // Knots 0 0 1 1 2 2 ... n n.
    for (int i = 0; i < 2 * n + 2; ++i) c->SetKnot(i, double((i) / 2));
    return c;
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> shankSection(ShankProfile p, double w, double t, const ON_Curve* custom, const ON_Plane* customPlane)
{
    if (w <= 0 || t <= 0) return nullptr;
    const double h = w / 2;
    switch (p) {
    case ShankProfile::D:  // flat inside, a half ellipse outside
        return fromPieces({line(0, -h, 0, h), quarter(0, 0, 0, h, t, 0), quarter(0, 0, t, 0, 0, -h)});
    case ShankProfile::Round:  // a full ellipse
        return fromPieces({quarter(t / 2, 0, 0, 0, t / 2, h), quarter(t / 2, 0, t / 2, h, t, 0),
                           quarter(t / 2, 0, t, 0, t / 2, -h), quarter(t / 2, 0, t / 2, -h, 0, 0)});
    case ShankProfile::Flat: {  // a band with its outer edges rounded
        const double r = 0.3 * std::min(h, t);
        return fromPieces({line(0, -h, 0, h), line(0, h, t - r, h), quarter(t - r, h - r, t - r, h, t, h - r),
                           line(t, h - r, t, -h + r), quarter(t - r, -h + r, t, -h + r, t - r, -h),
                           line(t - r, -h, 0, -h)});
    }
    case ShankProfile::Square:
        return fromPieces({line(0, -h, 0, h), line(0, h, t, h), line(t, h, t, -h), line(t, -h, 0, -h)});
    case ShankProfile::Knife:  // flat inside, a ridge outside
        return fromPieces({line(0, -h, 0, h), line(0, h, 0.35 * t, h), line(0.35 * t, h, t, 0),
                           line(t, 0, 0.35 * t, -h), line(0.35 * t, -h, 0, -h)});
    case ShankProfile::Curve: {
        if (!custom || !custom->IsClosed()) return nullptr;
        auto c = std::make_unique<ON_NurbsCurve>();
        if (!custom->GetNurbForm(*c)) return nullptr;
        ON_Plane pl = customPlane ? *customPlane : ON_xy_plane;
        if (!customPlane && !custom->IsPlanar(&pl)) return nullptr;
        // Into the plane's (x, y): x along the finger, y out; then fitted into the box.
        ON_BoundingBox box;
        for (int i = 0; i < c->CVCount(); ++i) {
            ON_3dPoint q;
            c->GetCV(i, q);
            double u = 0, v = 0;
            pl.ClosestPointTo(q, &u, &v);
            box.Set(ON_3dPoint(u, v, 0), box.IsValid());
        }
        // The curve's own box is that of its points, not of its control points: measure it.
        ON_BoundingBox real;
        for (int i = 0; i <= 400; ++i) {
            const ON_3dPoint q = custom->PointAt(custom->Domain().ParameterAt(i / 400.0));
            double u = 0, v = 0;
            pl.ClosestPointTo(q, &u, &v);
            real.Set(ON_3dPoint(u, v, 0), real.IsValid());
        }
        const double sx = w / std::max(1e-12, real.m_max.x - real.m_min.x), sy = t / std::max(1e-12, real.m_max.y - real.m_min.y);
        const double cx = 0.5 * (real.m_min.x + real.m_max.x);
        for (int i = 0; i < c->CVCount(); ++i) {
            ON_4dPoint q;
            c->GetCV(i, q);
            const double wt = c->IsRational() ? q.w : 1;
            ON_3dPoint e(q.x / wt, q.y / wt, q.z / wt);
            double u = 0, v = 0;
            pl.ClosestPointTo(e, &u, &v);
            const ON_3dPoint m((v - real.m_min.y) * sy, (u - cx) * sx, 0);  // (out, along)
            c->SetCV(i, ON_4dPoint(m.x * wt, m.y * wt, 0, wt));
        }
        c->ChangeDimension(3);
        return c;
    }
    }
    return nullptr;
}

std::unique_ptr<ON_Brep> ringShank(const ON_Circle& inner, const ShankSpec& spec, double scale, const ON_Curve* custom,
                                   const ON_Plane* customPlane, std::string& why)
{
    const double w0 = spec.width, t0 = spec.thickness;
    const double w1 = spec.topWidth > 0 ? spec.topWidth : w0, t1 = spec.topThickness > 0 ? spec.topThickness : t0;
    if (w0 <= 0 || t0 <= 0) {
        why = "Width and thickness must be above nothing.";
        return nullptr;
    }
    if (!inner.IsValid() || inner.Radius() <= 0) {
        why = "The inner circle is not valid.";
        return nullptr;
    }
    const ON_Plane& pl = inner.Plane();
    const ON_3dVector axis = pl.zaxis;
    const double R = inner.Radius();
    const double tol = 1e-6 * (R + 1);
    auto section = [&](double w, double t) { return shankSection(spec.profile, w * scale, t * scale, custom, customPlane); };
    // At angle a round the circle (0 along its x axis, 90 degrees at the top, its y axis): local (out, along) to world.
    auto place = [&](double a, double out, double along) {
        const ON_3dVector radial = std::cos(a) * pl.xaxis + std::sin(a) * pl.yaxis;
        return pl.origin + (R + out) * radial + along * axis;
    };
    const bool same = std::abs(w1 - w0) < 1e-12 && std::abs(t1 - t0) < 1e-12;
    if (same) {
        auto sec = section(w0, t0);
        if (!sec) {
            why = spec.profile == ShankProfile::Curve ? "The section curve must be closed and planar." : "The section cannot be made.";
            return nullptr;
        }
        // The section at angle -90 degrees (the bottom), turned once round the finger: an exact surface of revolution.
        for (int i = 0; i < sec->CVCount(); ++i) {
            ON_4dPoint q;
            sec->GetCV(i, q);
            const double wt = sec->IsRational() ? q.w : 1;
            const ON_3dPoint p = place(-ON_PI / 2, q.x / wt, q.y / wt);
            sec->SetCV(i, ON_4dPoint(p.x * wt, p.y * wt, p.z * wt, wt));
        }
        auto b = revolveCurve(*sec, ON_Line(pl.origin, pl.origin + axis), 2 * ON_PI, tol, why);
        if (!b || !b->IsSolid()) {
            if (why.empty()) why = "The shank could not be closed.";
            return nullptr;
        }
        return b;
    }
    // Width and thickness change from the bottom to the top: sections round the circle, a closed surface through them.
    const int M = 32;
    std::vector<std::unique_ptr<ON_NurbsCurve>> secs;
    for (int k = 0; k < M; ++k) {
        const double a = 2 * ON_PI * k / M;
        const double f = std::pow(0.5 * (1 + std::sin(a)), 2);  // 0 at the bottom, 1 at the top
        secs.push_back(section(w0 + (w1 - w0) * f, t0 + (t1 - t0) * f));
        if (!secs.back()) {
            why = spec.profile == ShankProfile::Curve ? "The section curve must be closed and planar." : "The section cannot be made.";
            return nullptr;
        }
    }
    const int n = secs[0]->CVCount();
    const bool rational = secs[0]->IsRational();
    // Homogeneous points each section passes through, as the surface must at its knots.
    std::vector<std::vector<ON_4dPoint>> target{size_t(n), std::vector<ON_4dPoint>(size_t(M))};
    for (int k = 0; k < M; ++k)
        for (int j = 0; j < n; ++j) {
            ON_4dPoint q;
            secs[size_t(k)]->GetCV(j, q);
            const double wt = rational ? q.w : 1;
            const ON_3dPoint p = place(2 * ON_PI * k / M, q.x / wt, q.y / wt);
            target[size_t(j)][size_t(k)] = ON_4dPoint(p.x * wt, p.y * wt, p.z * wt, wt);
        }
    // A periodic cubic through them: (Q[k-1] + 4 Q[k] + Q[k+1]) / 6 = target[k], solved by repeated sweeps.
    std::vector<std::vector<ON_4dPoint>> Q = target;
    for (int it = 0; it < 80; ++it)
        for (int j = 0; j < n; ++j)
            for (int k = 0; k < M; ++k) {
                const ON_4dPoint& a = Q[size_t(j)][size_t((k + M - 1) % M)];
                const ON_4dPoint& c = Q[size_t(j)][size_t((k + 1) % M)];
                const ON_4dPoint& t = target[size_t(j)][size_t(k)];
                Q[size_t(j)][size_t(k)] = ON_4dPoint((6 * t.x - a.x - c.x) / 4, (6 * t.y - a.y - c.y) / 4,
                                                     (6 * t.z - a.z - c.z) / 4, (6 * t.w - a.w - c.w) / 4);
            }
    auto srf = std::make_unique<ON_NurbsSurface>(3, rational, 3, 4, n, M + 3);
    for (int i = 0; i < secs[0]->KnotCount(); ++i) srf->SetKnot(0, i, secs[0]->Knot(i));
    for (int i = 0; i < M + 5; ++i) srf->SetKnot(1, i, double(i - 2));
    for (int j = 0; j < n; ++j)
        for (int k = 0; k < M + 3; ++k) {
            const ON_4dPoint& q = Q[size_t(j)][size_t((k - 1 + M) % M)];
            if (rational) srf->SetCV(j, k, q);
            else srf->SetCV(j, k, ON_3dPoint(q.x, q.y, q.z));
        }
    ON_Surface* s = srf.release();
    auto b = std::make_unique<ON_Brep>();
    if (!b->Create(s)) {
        delete s;
        why = "The shank's surface could not be made.";
        return nullptr;
    }
    if (!b->IsValid() || !b->IsSolid()) {
        why = "The shank could not be closed.";
        return nullptr;
    }
    // Faces point out.
    if (b->SolidOrientation() < 0) b->Flip();
    return b;
}

// ---------------------------------------------------------------- placing gems

bool surfaceFrameAt(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& at, ON_3dVector& normal)
{
    if (const auto* b = ON_Brep::Cast(&g)) {
        double best = ON_DBL_MAX;
        for (int f = 0; f < b->m_F.Count(); ++f) {
            const ON_BrepFace& face = b->m_F[f];
            const ON_Surface* s = face.SurfaceOf();
            if (!s) continue;
            double u = 0, v = 0;
            const double d = nearestOnSurface(*s, p, u, v);
            if (d >= best) continue;
            ON_3dPoint q;
            ON_3dVector du, dv;
            if (!s->Ev1Der(u, v, q, du, dv)) continue;
            ON_3dVector n = ON_CrossProduct(du, dv);
            if (!n.Unitize()) {  // a pole: the normal a hair inside
                const ON_Interval d0 = s->Domain(0), d1 = s->Domain(1);
                ON_3dPoint q2;
                s->Ev1Der(std::clamp(u, d0.ParameterAt(1e-5), d0.ParameterAt(1 - 1e-5)),
                          std::clamp(v, d1.ParameterAt(1e-5), d1.ParameterAt(1 - 1e-5)), q2, du, dv);
                n = ON_CrossProduct(du, dv);
                if (!n.Unitize()) continue;
            }
            if (face.m_bRev) n = -n;
            best = d, at = q, normal = n;
        }
        if (best == ON_DBL_MAX) return false;
        // A closed solid turned inside out: its normals point in.
        if (b->IsSolid() && b->SolidOrientation() < 0) normal = -normal;
        return true;
    }
    const ON_Mesh* mesh = ON_Mesh::Cast(&g);
    std::unique_ptr<ON_Mesh> made;
    if (const auto* sd = ON_SubD::Cast(&g); !mesh && sd) {
        made = std::make_unique<ON_Mesh>(subdSurfaceMesh(*sd));
        mesh = made.get();
    }
    if (!mesh || mesh->FaceCount() == 0) return false;
    // The nearest point over every triangle (a quad as two).
    double best = ON_DBL_MAX;
    ON_3dVector bestN = ON_3dVector::ZeroVector;
    auto tri = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
        ON_3dVector n = ON_CrossProduct(b - a, c - a);
        if (!n.Unitize()) return;
        // Closest point on the triangle (by its plane, then its edges).
        ON_3dPoint q = p - ((p - a) * n) * n;
        auto inside = [&](const ON_3dPoint& x) {
            return ON_CrossProduct(b - a, x - a) * n >= 0 && ON_CrossProduct(c - b, x - b) * n >= 0 && ON_CrossProduct(a - c, x - c) * n >= 0;
        };
        if (!inside(q)) {
            double bd = ON_DBL_MAX;
            ON_3dPoint bq = q;
            for (const auto& [e0, e1] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
                const ON_Line l(e0, e1);
                double t = 0;
                l.ClosestPointTo(p, &t);
                const ON_3dPoint x = l.PointAt(std::clamp(t, 0.0, 1.0));
                if (x.DistanceTo(p) < bd) bd = x.DistanceTo(p), bq = x;
            }
            q = bq;
        }
        const double d = q.DistanceTo(p);
        if (d < best) best = d, at = q, bestN = n;
    };
    for (int i = 0; i < mesh->FaceCount(); ++i) {
        const ON_MeshFace& f = mesh->m_F[i];
        const ON_3dPoint a(mesh->m_V[f.vi[0]]), b(mesh->m_V[f.vi[1]]), c(mesh->m_V[f.vi[2]]), d(mesh->m_V[f.vi[3]]);
        tri(a, b, c);
        if (f.IsQuad()) tri(a, c, d);
    }
    if (best == ON_DBL_MAX) return false;
    ON_3dVector n = bestN;
    normal = n;
    return true;
}

ON_Plane gemFrameAt(const ON_3dPoint& at, const ON_3dVector& normal, const ON_3dVector& along, double depthModel)
{
    ON_3dVector z = normal;
    z.Unitize();
    ON_3dVector x = along.IsValid() ? along - (along * z) * z : ON_3dVector::UnsetVector;
    if (!x.IsValid() || !x.Unitize()) {
        x.PerpendicularTo(z);
        x.Unitize();
    }
    return ON_Plane(at - depthModel * z, x, ON_CrossProduct(z, x));
}

CurveLayout layoutOnCurve(double length, bool closed, double sizeFrom, double sizeTo, double gap, int count, double scale)
{
    CurveLayout out;
    if (length <= 0 || sizeFrom <= 0 || scale <= 0) return out;
    if (sizeTo <= 0) sizeTo = sizeFrom;
    auto sizesFor = [&](int n) {
        std::vector<double> s;
        for (int i = 0; i < n; ++i) s.push_back(n == 1 ? sizeFrom : sizeFrom + (sizeTo - sizeFrom) * i / (n - 1));
        return s;
    };
    auto need = [&](const std::vector<double>& s) {  // model units along the curve
        double t = 0;
        for (double v : s) t += v;
        return (t + gap * double(closed ? s.size() : s.size() - 1)) * scale;
    };
    int n = count;
    if (n <= 0) {
        n = 0;
        while (n < 100000 && need(sizesFor(n + 1)) <= length * (1 + 1e-9)) ++n;
    }
    if (n <= 0) return out;
    out.sizes = sizesFor(n);
    const double used = need(out.sizes);
    // Open curves: the row centred, what is left split at its ends; closed curves: the gaps grown to go all round.
    double extraGap = 0, s = 0;
    if (closed) extraGap = std::max(0.0, length - used) / n;
    else s = 0.5 * (length - used);
    for (int i = 0; i < n; ++i) {
        const double half = 0.5 * out.sizes[size_t(i)] * scale;
        s += half;
        out.at.push_back(s);
        s += half + gap * scale + extraGap;
    }
    return out;
}

// ---------------------------------------------------------------- seats

std::unique_ptr<ON_Brep> gemCutter(const GemInfo& gem, const CutterSpec& spec)
{
    const GemSpec& s = gem.spec;
    const double k = gem.scale, c = spec.clearance;
    const double top = gemTableTop(s) + spec.above, gb = -gemGirdleTop(s), pav = s.pavilion * s.width;
    const double hr = std::clamp(spec.holeRatio, 0.05, 0.95);
    const double seat = gb - pav * (1 - hr) - c;  // where the seat meets the through hole
    const double bottom = gemCuletBottom(s) - spec.throughDepth;
    if (s.cut == GemCut::Round) {
        const double rg = s.width / 2 + c, rh = hr * s.width / 2;
        ON_Polyline pl;
        const ON_Plane& f = gem.frame;
        auto P = [&](double r, double z) { return f.origin + f.xaxis * (r * k) + f.zaxis * (z * k); };
        pl.Append(P(0, top));
        pl.Append(P(rg, top));
        pl.Append(P(rg, gb - c));
        pl.Append(P(rh, seat));
        pl.Append(P(rh, bottom));
        pl.Append(P(0, bottom));
        const ON_PolylineCurve profile(pl);
        std::string why;
        auto b = revolveCurve(profile, ON_Line(f.origin, f.origin + f.zaxis), 2 * ON_PI, 1e-6 * (1 + k), why);
        if (b && b->IsSolid()) {
            if (b->SolidOrientation() < 0) b->Flip();
            return b;
        }
    }
    const auto outline = gemOutline(s);
    std::vector<Tier> tiers{{hr, 0, bottom}, {hr, 0, seat}, {1, c, gb - c}, {1, c, top}};
    return tieredSolid(outline, tiers, gem.frame, k);
}

// ---------------------------------------------------------------- weights

bool solidVolumeMm3(const Document& doc, const ON_Geometry& g, double& mm3)
{
    double v = 0;
    if (!objectVolume(g, v) || !(v > 0)) return false;
    const double k = mmToDoc(doc);
    mm3 = v / (k * k * k);
    return true;
}

std::vector<GemReportRow> gemReport(const std::vector<GemSpec>& gems, double density)
{
    std::vector<GemReportRow> rows;
    for (const GemSpec& g : gems) {
        auto same = [&](const GemReportRow& r) {
            return r.cut == g.cut && std::abs(r.width - g.width) < 1e-6 && std::abs(r.length - g.length) < 1e-6 && r.material == g.material;
        };
        auto it = std::find_if(rows.begin(), rows.end(), same);
        if (it == rows.end()) {
            GemReportRow r;
            r.cut = g.cut, r.width = g.width, r.length = g.length, r.material = g.material;
            r.caratsEach = density > 0 ? gemVolume(g) / 1000.0 * density * 5.0 : gemCarats(g);
            rows.push_back(r);
            it = rows.end() - 1;
        }
        ++it->count;
        it->caratsTotal = it->caratsEach * it->count;
    }
    std::stable_sort(rows.begin(), rows.end(), [](const GemReportRow& a, const GemReportRow& b) {
        if (a.cut != b.cut) return int(a.cut) < int(b.cut);
        return a.width * a.length > b.width * b.length;
    });
    return rows;
}

std::string gemReportText(const std::vector<GemReportRow>& rows)
{
    std::string out;
    int n = 0;
    double total = 0;
    char buf[256];
    for (const auto& r : rows) {
        std::snprintf(buf, sizeof buf, "%-9s %s x %s mm  x %d  %s  %.3f ct each  %.3f ct\n", gemCutName(r.cut), num(r.width).c_str(),
                      num(r.length).c_str(), r.count, r.material.c_str(), r.caratsEach, r.caratsTotal);
        out += buf;
        n += r.count;
        total += r.caratsTotal;
    }
    std::snprintf(buf, sizeof buf, "Total: %d gem%s, %.3f ct", n, n == 1 ? "" : "s", total);
    return out + buf;
}

std::string gemReportCsv(const std::vector<GemReportRow>& rows)
{
    std::string out = "Cut,Width (mm),Length (mm),Stone,Count,Carats each,Carats total\n";
    char buf[256];
    for (const auto& r : rows) {
        std::snprintf(buf, sizeof buf, "%s,%s,%s,%s,%d,%.4f,%.4f\n", gemCutName(r.cut), num(r.width).c_str(), num(r.length).c_str(),
                      r.material.c_str(), r.count, r.caratsEach, r.caratsTotal);
        out += buf;
    }
    return out;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45E (docs/commands/procedural_architecture.md, 地图导入): OpenStreetMap XML files read as site context. See Osm.h.
#include "core/arch/Osm.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <unordered_map>

#include "core/SurfaceTools.h"
#include "core/UrbanPlan.h"
#include "core/arch/Roof.h"

namespace dn::arch::osm {

const std::string* tagOf(const Tags& t, const std::string& key)
{
    for (const auto& kv : t)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

// ---------------------------------------------------------------- the XML reader

namespace {

struct Attr {
    std::string name, value;
};

class Reader {
public:
    explicit Reader(const std::string& s) : m_s(s) {}

    bool run(Data& d, std::string& why)
    {
        bool sawRoot = false, rootClosed = false;
        std::vector<std::string> stack;
        // The element being filled (its kind and index), for nd / tag / member children.
        char current = 0;  // 'n', 'w', 'r' or 0
        size_t at = 0;
        bool skipCurrent = false;
        while (true) {
            skipText();
            if (m_i >= m_s.size()) break;
            if (m_s[m_i] != '<') return fail(why, "text outside the elements");
            if (starts("<?")) {
                if (!skipPast("?>")) return fail(why, "an unclosed <? ... ?>");
                continue;
            }
            if (starts("<!--")) {
                if (!skipPast("-->")) return fail(why, "an unclosed comment");
                continue;
            }
            if (starts("<![CDATA[")) {
                if (!skipPast("]]>")) return fail(why, "an unclosed CDATA section");
                continue;
            }
            if (starts("<!")) {
                if (!skipPast(">")) return fail(why, "an unclosed <! ... >");
                continue;
            }
            if (starts("</")) {
                m_i += 2;
                const std::string name = readName();
                skipSpace();
                if (m_i >= m_s.size() || m_s[m_i] != '>') return fail(why, "a closing tag </" + name + " without '>'");
                ++m_i;
                if (stack.empty() || stack.back() != name)
                    return fail(why, "</" + name + "> does not close " + (stack.empty() ? std::string("anything") : "<" + stack.back() + ">"));
                stack.pop_back();
                if (name == "node" || name == "way" || name == "relation") current = 0, skipCurrent = false;
                if (stack.empty()) rootClosed = true;
                continue;
            }
            // An element.
            ++m_i;
            const std::string name = readName();
            if (name.empty()) return fail(why, "'<' not followed by a name");
            std::vector<Attr> attrs;
            bool selfClosing = false;
            while (true) {
                skipSpace();
                if (m_i >= m_s.size()) return fail(why, "the file ends inside <" + name + ">");
                if (m_s[m_i] == '/') {
                    if (m_i + 1 >= m_s.size() || m_s[m_i + 1] != '>') return fail(why, "'/' not followed by '>' in <" + name + ">");
                    m_i += 2;
                    selfClosing = true;
                    break;
                }
                if (m_s[m_i] == '>') {
                    ++m_i;
                    break;
                }
                Attr a;
                a.name = readName();
                if (a.name.empty()) return fail(why, "an attribute without a name in <" + name + ">");
                skipSpace();
                if (m_i >= m_s.size() || m_s[m_i] != '=') return fail(why, "attribute " + a.name + " of <" + name + "> has no value");
                ++m_i;
                skipSpace();
                if (m_i >= m_s.size() || (m_s[m_i] != '"' && m_s[m_i] != '\'')) return fail(why, "attribute " + a.name + " of <" + name + "> is not quoted");
                const char q = m_s[m_i++];
                const size_t end = m_s.find(q, m_i);
                if (end == std::string::npos) return fail(why, "attribute " + a.name + " of <" + name + "> is not closed");
                std::string raw = m_s.substr(m_i, end - m_i);
                for (char c : raw)
                    if (c == '\n') ++m_line;
                m_i = end + 1;
                if (!decode(raw, a.value)) return fail(why, "a bad '&' entity in attribute " + a.name);
                attrs.push_back(std::move(a));
            }
            auto attr = [&](const char* n) -> const std::string* {
                for (const auto& a : attrs)
                    if (a.name == n) return &a.value;
                return nullptr;
            };
            if (!sawRoot) {
                if (name != "osm" && name != "osmChange") return fail(why, "this is not an OpenStreetMap file (its first element is <" + name + ">, not <osm>)");
                if (name == "osmChange") return fail(why, "this is a change file (osmChange), not a map (<osm>)");
                sawRoot = true;
                if (const auto* g = attr("generator")) d.generator = *g;
                if (!selfClosing) stack.push_back(name);
                else rootClosed = true;
                continue;
            }
            if (rootClosed) return fail(why, "<" + name + "> after the end of <osm>");
            const bool deleted = (attr("action") && *attr("action") == "delete") || (attr("visible") && *attr("visible") == "false");
            if (name == "bounds") {
                double v[4];
                const char* keys[] = {"minlat", "minlon", "maxlat", "maxlon"};
                for (int k = 0; k < 4; ++k) {
                    const auto* s = attr(keys[k]);
                    if (!s || !number(*s, v[k])) return fail(why, "<bounds> without a number for " + std::string(keys[k]));
                }
                d.hasBounds = true;
                d.minLat = v[0], d.minLon = v[1], d.maxLat = v[2], d.maxLon = v[3];
            } else if (name == "node" || name == "way" || name == "relation") {
                if (current) return fail(why, "<" + name + "> inside another node, way or relation");
                long long id = 0;
                const auto* ids = attr("id");
                if (!ids || !integer(*ids, id)) return fail(why, "<" + name + "> without a numeric id");
                skipCurrent = deleted;
                if (name == "node") {
                    double lat = 0, lon = 0;
                    const auto *la = attr("lat"), *lo = attr("lon");
                    if (!deleted) {
                        if (!la || !lo || !number(*la, lat) || !number(*lo, lon))
                            return fail(why, "node " + std::to_string(id) + " has no lat / lon");
                        if (std::fabs(lat) > 90 || std::fabs(lon) > 180)
                            return fail(why, "node " + std::to_string(id) + " is off the earth (lat " + *la + ", lon " + *lo + ")");
                        d.nodes.push_back({id, lat, lon, {}});
                    }
                    current = 'n';
                } else if (name == "way") {
                    if (!deleted) d.ways.push_back({id, {}, {}});
                    current = 'w';
                } else {
                    if (!deleted) d.relations.push_back({id, {}, {}});
                    current = 'r';
                }
                at = 0;
                if (selfClosing) current = 0, skipCurrent = false;
                else stack.push_back(name);
                continue;
            } else if (name == "nd") {
                if (current != 'w') return fail(why, "<nd> outside a way");
                long long ref = 0;
                const auto* r = attr("ref");
                if (!r || !integer(*r, ref)) return fail(why, "<nd> without a numeric ref");
                if (!skipCurrent) d.ways.back().refs.push_back(ref);
            } else if (name == "member") {
                if (current != 'r') return fail(why, "<member> outside a relation");
                Member m;
                const auto *t = attr("type"), *r = attr("ref"), *role = attr("role");
                if (!t || !r || !integer(*r, m.ref)) return fail(why, "<member> without a type and a numeric ref");
                m.type = *t == "node" ? 'n' : *t == "way" ? 'w' : *t == "relation" ? 'r' : '?';
                if (m.type == '?') return fail(why, "<member> of type \"" + *t + "\"");
                if (role) m.role = *role;
                if (!skipCurrent) d.relations.back().members.push_back(std::move(m));
            } else if (name == "tag") {
                const auto *k = attr("k"), *v = attr("v");
                if (!k || !v) return fail(why, "<tag> without k and v");
                if (current && !skipCurrent) {
                    Tags& t = current == 'n' ? d.nodes.back().tags : current == 'w' ? d.ways.back().tags : d.relations.back().tags;
                    t.emplace_back(*k, *v);
                }
            }
            // Others (note, meta, changeset ...) are passed over with what they hold.
            (void)at;
            if (!selfClosing) stack.push_back(name);
        }
        if (!sawRoot) return fail(why, "the file is empty (no <osm> element)");
        if (!stack.empty()) return fail(why, "the file ends before </" + stack.back() + ">");
        return true;
    }

private:
    bool fail(std::string& why, const std::string& what)
    {
        why = "line " + std::to_string(m_line) + ": " + what;
        return false;
    }
    bool starts(const char* p) const { return m_s.compare(m_i, std::strlen(p), p) == 0; }
    bool skipPast(const char* p)
    {
        const size_t e = m_s.find(p, m_i);
        if (e == std::string::npos) return false;
        for (size_t k = m_i; k < e; ++k)
            if (m_s[k] == '\n') ++m_line;
        m_i = e + std::strlen(p);
        return true;
    }
    void skipSpace()
    {
        while (m_i < m_s.size() && std::isspace(static_cast<unsigned char>(m_s[m_i]))) {
            if (m_s[m_i] == '\n') ++m_line;
            ++m_i;
        }
    }
    // Text between elements (OSM has none that matters: white space, a note's words).
    void skipText()
    {
        while (m_i < m_s.size() && m_s[m_i] != '<') {
            if (m_s[m_i] == '\n') ++m_line;
            ++m_i;
        }
    }
    std::string readName()
    {
        const size_t b = m_i;
        while (m_i < m_s.size()) {
            const unsigned char c = static_cast<unsigned char>(m_s[m_i]);
            if (std::isalnum(c) || c == '_' || c == '-' || c == ':' || c == '.' || c >= 0x80) ++m_i;
            else break;
        }
        return m_s.substr(b, m_i - b);
    }
    static bool decode(const std::string& raw, std::string& out)
    {
        out.clear();
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '&') {
                out += raw[i];
                continue;
            }
            const size_t semi = raw.find(';', i);
            if (semi == std::string::npos) return false;
            const std::string e = raw.substr(i + 1, semi - i - 1);
            if (e == "amp") out += '&';
            else if (e == "lt") out += '<';
            else if (e == "gt") out += '>';
            else if (e == "quot") out += '"';
            else if (e == "apos") out += '\'';
            else if (e.size() > 1 && e[0] == '#') {
                char* end = nullptr;
                const unsigned long cp = e[1] == 'x' || e[1] == 'X' ? std::strtoul(e.c_str() + 2, &end, 16) : std::strtoul(e.c_str() + 1, &end, 10);
                if (!end || *end || cp == 0 || cp > 0x10FFFF) return false;
                // UTF-8
                if (cp < 0x80) out += char(cp);
                else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
                else if (cp < 0x10000) out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
                else
                    out += char(0xF0 | (cp >> 18)), out += char(0x80 | ((cp >> 12) & 0x3F)), out += char(0x80 | ((cp >> 6) & 0x3F)),
                        out += char(0x80 | (cp & 0x3F));
            } else
                return false;
            i = semi;
        }
        return true;
    }
    static bool number(const std::string& s, double& v)
    {
        if (s.empty()) return false;
        char* end = nullptr;
        v = std::strtod(s.c_str(), &end);
        return end && *end == 0 && std::isfinite(v);
    }
    static bool integer(const std::string& s, long long& v)
    {
        if (s.empty()) return false;
        char* end = nullptr;
        v = std::strtoll(s.c_str(), &end, 10);
        return end && *end == 0;
    }

    const std::string& m_s;
    size_t m_i = 0;
    int m_line = 1;
};

}  // namespace

bool parse(const std::string& text, Data& out, std::string& why)
{
    out = Data{};
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        return parse(text.substr(3), out, why);
    // Binary (.osm.pbf), JSON or gzip: say so rather than "text outside the elements".
    size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
    if (first >= text.size()) return why = "the file is empty", false;
    if (text[first] == '{' || text[first] == '[') return why = "this is JSON (GeoJSON or Overpass JSON), not OpenStreetMap XML (.osm)", false;
    if (static_cast<unsigned char>(text[0]) == 0x1F && text.size() > 1 && static_cast<unsigned char>(text[1]) == 0x8B)
        return why = "the file is compressed (gzip): unpack it to .osm first", false;
    if (text[first] != '<')
        return why = "this is not OpenStreetMap XML (a .osm.pbf is binary: save the map as .osm XML instead)", false;
    Reader r(text);
    if (!r.run(out, why)) return false;
    return true;
}

bool readFile(const std::string& path, Data& out, std::string& why)
{
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    if (path.empty() || !f) return why = "cannot read " + path, false;
    std::stringstream s;
    s << f.rdbuf();
    if (!parse(s.str(), out, why)) return why = path + ": " + why, false;
    return true;
}

// ---------------------------------------------------------------- projection

namespace {
constexpr double kA = 6378137.0;                 // WGS 84 semi-major axis
constexpr double kF = 1.0 / 298.257223563;       // flattening
constexpr double kE2 = kF * (2 - kF);            // first eccentricity squared

ON_3dPoint ecef(double latDeg, double lonDeg)
{
    const double p = latDeg * ON_PI / 180, l = lonDeg * ON_PI / 180;
    const double n = kA / std::sqrt(1 - kE2 * std::sin(p) * std::sin(p));
    return ON_3dPoint(n * std::cos(p) * std::cos(l), n * std::cos(p) * std::sin(l), n * (1 - kE2) * std::sin(p));
}
}  // namespace

Projection::Projection(double lat0, double lon0) : m_lat0(lat0), m_lon0(lon0)
{
    m_origin = ecef(lat0, lon0);
    const double p = lat0 * ON_PI / 180, l = lon0 * ON_PI / 180;
    m_east = ON_3dVector(-std::sin(l), std::cos(l), 0);
    m_north = ON_3dVector(-std::sin(p) * std::cos(l), -std::sin(p) * std::sin(l), std::cos(p));
    m_up = ON_3dVector(std::cos(p) * std::cos(l), std::cos(p) * std::sin(l), std::sin(p));
}

ON_2dPoint Projection::toLocal(double lat, double lon) const
{
    const ON_3dVector d = ecef(lat, lon) - m_origin;
    return ON_2dPoint(d * m_east, d * m_north);
}

void Projection::toGeo(const ON_2dPoint& q, double& lat, double& lon) const
{
    // Newton steps on the forward projection (the local radii give the first guess and the step).
    const double p = m_lat0 * ON_PI / 180;
    const double w = std::sqrt(1 - kE2 * std::sin(p) * std::sin(p));
    const double n = kA / w, m = kA * (1 - kE2) / (w * w * w);
    lat = m_lat0 + q.y / m * 180 / ON_PI;
    lon = m_lon0 + q.x / (n * std::cos(p)) * 180 / ON_PI;
    for (int it = 0; it < 6; ++it) {
        const ON_2dPoint f = toLocal(lat, lon);
        lat += (q.y - f.y) / m * 180 / ON_PI;
        lon += (q.x - f.x) / (n * std::cos(lat * ON_PI / 180)) * 180 / ON_PI;
    }
}

// ---------------------------------------------------------------- classes and tags

const char* className(Class c)
{
    switch (c) {
    case Class::Road: return "road";
    case Class::RoadArea: return "road area";
    case Class::Building: return "building";
    case Class::Water: return "water";
    case Class::Green: return "green";
    }
    return "";
}

const char* layerName(Class c)
{
    switch (c) {
    case Class::Road: return "Roads";
    case Class::RoadArea: return "Road Areas";
    case Class::Building: return "Buildings";
    case Class::Water: return "Water";
    case Class::Green: return "Green";
    }
    return "";
}

ON_Color layerColour(Class c)
{
    switch (c) {
    case Class::Road: return ON_Color(120, 120, 124);
    case Class::RoadArea: return ON_Color(222, 222, 220);
    case Class::Building: return ON_Color(190, 190, 190);
    case Class::Water: return ON_Color(150, 190, 222);
    case Class::Green: return ON_Color(176, 204, 158);
    }
    return ON_Color::Black;
}

double roadWidth(const std::string& h)
{
    static const std::map<std::string, double> w = {
        {"motorway", 24},     {"trunk", 20},        {"primary", 16},       {"secondary", 13},  {"tertiary", 10},
        {"motorway_link", 7}, {"trunk_link", 7},    {"primary_link", 7},   {"secondary_link", 7}, {"tertiary_link", 6},
        {"residential", 7},   {"unclassified", 6},  {"living_street", 5},  {"service", 4},     {"road", 6},
        {"pedestrian", 6},    {"busway", 7},        {"track", 3},          {"cycleway", 2.5},  {"footway", 2},
        {"path", 1.5},        {"steps", 2},         {"bridleway", 2},      {"corridor", 2},
    };
    const auto it = w.find(h);
    return it == w.end() ? 0 : it->second;
}

bool readLength(const std::string& text, double& metres)
{
    std::string s;
    for (char c : text) s += c == ',' ? '.' : c;
    const char* b = s.c_str();
    char* end = nullptr;
    const double v = std::strtod(b, &end);
    if (end == b || !std::isfinite(v) || v < 0) return false;
    std::string unit = end;
    unit.erase(std::remove_if(unit.begin(), unit.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); }), unit.end());
    if (unit.empty() || unit == "m") return metres = v, true;
    if (unit == "'" || unit == "ft" || unit == "feet") return metres = v * 0.3048, true;
    // 10'6"
    if (unit.size() > 1 && unit[0] == '\'') {
        char* e2 = nullptr;
        const double in = std::strtod(unit.c_str() + 1, &e2);
        if (e2 && (std::string(e2) == "\"" || std::string(e2).empty())) return metres = v * 0.3048 + in * 0.0254, true;
    }
    if (unit == "km") return metres = v * 1000, true;
    if (unit == "cm") return metres = v / 100, true;
    if (unit == "mm") return metres = v / 1000, true;
    return false;
}

namespace {

// What a set of tags makes (nothing: false).
struct Kind {
    Class cls = Class::Building;
    std::string type;
    bool line = false;  // a centre line (roads, waterways)
    double width = 0;
};

bool isOneOf(const std::string* v, std::initializer_list<const char*> l)
{
    if (!v) return false;
    for (const char* x : l)
        if (*v == x) return true;
    return false;
}

bool classify(const Tags& t, Kind& k)
{
    const std::string* b = tagOf(t, "building");
    if (b && *b != "no") return k = {Class::Building, *b, false, 0}, true;
    if (const auto* p = tagOf(t, "building:part"); p && *p != "no") return k = {Class::Building, "part", false, 0}, true;
    if (const auto* ah = tagOf(t, "area:highway")) return k = {Class::RoadArea, *ah, false, 0}, true;
    if (const auto* h = tagOf(t, "highway")) {
        const auto* area = tagOf(t, "area");
        if (area && *area == "yes") return k = {Class::RoadArea, *h, false, 0}, true;
        const double w = roadWidth(*h);
        if (w <= 0) return false;  // bus stops, crossings, proposed ...
        return k = {Class::Road, *h, true, w}, true;
    }
    const auto* natural = tagOf(t, "natural");
    const auto* landuse = tagOf(t, "landuse");
    const auto* leisure = tagOf(t, "leisure");
    const auto* waterway = tagOf(t, "waterway");
    if ((natural && *natural == "water") || tagOf(t, "water") || isOneOf(landuse, {"reservoir", "basin"}) || isOneOf(waterway, {"riverbank", "dock"}))
        return k = {Class::Water, natural && *natural == "water" ? (tagOf(t, "water") ? *tagOf(t, "water") : std::string("water"))
                                                                  : landuse ? *landuse : waterway ? *waterway : std::string("water"),
                    false, 0},
               true;
    if (waterway) {
        static const std::map<std::string, double> ww = {{"river", 20}, {"canal", 12}, {"stream", 3}, {"drain", 2}, {"ditch", 1.5}};
        const auto it = ww.find(*waterway);
        if (it != ww.end()) return k = {Class::Water, *waterway, true, it->second}, true;
    }
    if (isOneOf(leisure, {"park", "garden", "pitch", "playground", "golf_course", "nature_reserve", "common", "dog_park"}))
        return k = {Class::Green, *leisure, false, 0}, true;
    if (isOneOf(landuse, {"grass", "forest", "meadow", "recreation_ground", "village_green", "park", "cemetery", "allotments", "orchard",
                          "vineyard", "greenfield", "flowerbed"}))
        return k = {Class::Green, *landuse, false, 0}, true;
    if (isOneOf(natural, {"wood", "grassland", "scrub", "heath", "wetland"})) return k = {Class::Green, *natural, false, 0}, true;
    return false;
}

bool wanted(Class c, const Options& o)
{
    switch (c) {
    case Class::Road: return o.roads || o.roadAreas;
    case Class::RoadArea: return o.roadAreas;
    case Class::Building: return o.buildings;
    case Class::Water: return o.water;
    case Class::Green: return o.green;
    }
    return false;
}

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0, n = p.size(); i < n; ++i) a += p[i].x * p[(i + 1) % n].y - p[(i + 1) % n].x * p[i].y;
    return a / 2;
}

ON_2dPoint centroid(const std::vector<ON_2dPoint>& p)
{
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0, n = p.size(); i < n; ++i) {
        const ON_2dPoint &u = p[i], &v = p[(i + 1) % n];
        const double c = u.x * v.y - v.x * u.y;
        a += c, cx += (u.x + v.x) * c, cy += (u.y + v.y) * c;
    }
    if (std::fabs(a) < 1e-12) {
        ON_2dPoint m(0, 0);
        for (const auto& q : p) m += q;
        return p.empty() ? m : m / double(p.size());
    }
    return ON_2dPoint(cx / (3 * a), cy / (3 * a));
}

bool inside(const ON_2dPoint& q, const std::vector<ON_2dPoint>& p)
{
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

// Points one after another closer than `eps` merged, the closing repeat dropped, straight-through points dropped.
void clean(std::vector<ON_2dPoint>& p, bool closed, double eps = 1e-4)
{
    std::vector<ON_2dPoint> q;
    for (const auto& x : p)
        if (q.empty() || x.DistanceTo(q.back()) > eps) q.push_back(x);
    if (closed && q.size() > 1 && q.front().DistanceTo(q.back()) <= eps) q.pop_back();
    if (closed) {
        bool changed = true;
        while (changed && q.size() >= 3) {
            changed = false;
            for (size_t i = 0; i < q.size() && q.size() >= 3; ++i) {
                const ON_2dPoint &a = q[(i + q.size() - 1) % q.size()], &b = q[i], &c = q[(i + 1) % q.size()];
                const ON_2dVector u = b - a, v = c - b;
                const double cross = u.x * v.y - u.y * v.x;
                // Straight on (or straight back: a sliver the clip left).
                if (std::fabs(cross) <= eps * std::max(1.0, u.Length() + v.Length())) {
                    q.erase(q.begin() + long(i));
                    changed = true;
                    break;
                }
            }
        }
    }
    p = std::move(q);
}

// ---- clipping to a convex region (counterclockwise polygon)

std::vector<ON_2dPoint> clipRegion(const Options& o)
{
    std::vector<ON_2dPoint> r;
    if (o.clip == Clip::Box) {
        const double x = o.boxX / 2, y = o.boxY / 2;
        r = {ON_2dPoint(-x, -y), ON_2dPoint(x, -y), ON_2dPoint(x, y), ON_2dPoint(-x, y)};
    } else if (o.clip == Clip::Radius) {
        // A polygon round the circle, its sides' middles on it... no: its corners on the circle, 128 of them (the gap at
        // 250 m is 7.5 cm).
        const int n = 128;
        for (int i = 0; i < n; ++i) r.push_back(ON_2dPoint(o.radius * std::cos(2 * ON_PI * i / n), o.radius * std::sin(2 * ON_PI * i / n)));
    }
    return r;
}

bool insideClip(const ON_2dPoint& q, const Options& o)
{
    if (o.clip == Clip::Box) return std::fabs(q.x) <= o.boxX / 2 && std::fabs(q.y) <= o.boxY / 2;
    if (o.clip == Clip::Radius) return q.x * q.x + q.y * q.y <= o.radius * o.radius;
    return true;
}

double side(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }

// Sutherland–Hodgman.
std::vector<ON_2dPoint> clipRing(const std::vector<ON_2dPoint>& ring, const std::vector<ON_2dPoint>& region)
{
    std::vector<ON_2dPoint> out = ring;
    for (size_t e = 0; e < region.size() && !out.empty(); ++e) {
        const ON_2dPoint &a = region[e], &b = region[(e + 1) % region.size()];
        std::vector<ON_2dPoint> in = std::move(out);
        out.clear();
        for (size_t i = 0; i < in.size(); ++i) {
            const ON_2dPoint &p = in[i], &q = in[(i + 1) % in.size()];
            const double sp = side(a, b, p), sq = side(a, b, q);
            if (sp >= 0) out.push_back(p);
            if ((sp >= 0) != (sq >= 0)) {
                const double t = sp / (sp - sq);
                out.push_back(p + t * (q - p));
            }
        }
    }
    return out;
}

// Cyrus–Beck on each segment; the pieces inside, as polylines.
std::vector<std::vector<ON_2dPoint>> clipLine(const std::vector<ON_2dPoint>& line, const std::vector<ON_2dPoint>& region)
{
    std::vector<std::vector<ON_2dPoint>> pieces;
    std::vector<ON_2dPoint> cur;
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        const ON_2dPoint &p = line[i], &q = line[i + 1];
        double t0 = 0, t1 = 1;
        bool none = false;
        for (size_t e = 0; e < region.size(); ++e) {
            const ON_2dPoint &a = region[e], &b = region[(e + 1) % region.size()];
            const double sp = side(a, b, p), sq = side(a, b, q);
            if (sp < 0 && sq < 0) {
                none = true;
                break;
            }
            if (sp < 0) t0 = std::max(t0, sp / (sp - sq));
            else if (sq < 0) t1 = std::min(t1, sp / (sp - sq));
        }
        if (none || t0 > t1) {
            if (cur.size() >= 2) pieces.push_back(cur);
            cur.clear();
            continue;
        }
        const ON_2dPoint a = p + t0 * (q - p), b = p + t1 * (q - p);
        if (cur.empty() || cur.back().DistanceTo(a) > 1e-9 || t0 > 0) {
            if (cur.size() >= 2) pieces.push_back(cur);
            cur = {a};
        }
        cur.push_back(b);
        if (t1 < 1) {
            if (cur.size() >= 2) pieces.push_back(cur);
            cur.clear();
        }
    }
    if (cur.size() >= 2) pieces.push_back(cur);
    return pieces;
}

// Ways joined end to end into closed rings (multipolygon members); open ones counted.
std::vector<std::vector<long long>> joinRings(std::vector<std::vector<long long>> ways, int& open)
{
    std::vector<std::vector<long long>> rings;
    std::vector<bool> used(ways.size(), false);
    for (size_t s = 0; s < ways.size(); ++s) {
        if (used[s] || ways[s].size() < 2) continue;
        used[s] = true;
        std::vector<long long> r = ways[s];
        bool grew = true;
        while (r.front() != r.back() && grew) {
            grew = false;
            for (size_t k = 0; k < ways.size(); ++k) {
                if (used[k] || ways[k].size() < 2) continue;
                const auto& w = ways[k];
                if (w.front() == r.back()) r.insert(r.end(), w.begin() + 1, w.end());
                else if (w.back() == r.back()) r.insert(r.end(), w.rbegin() + 1, w.rend());
                else if (w.back() == r.front()) r.insert(r.begin(), w.begin(), w.end() - 1);
                else if (w.front() == r.front()) r.insert(r.begin(), w.rbegin(), w.rend() - 1);
                else continue;
                used[k] = true;
                grew = true;
                break;
            }
        }
        if (r.front() == r.back() && r.size() >= 4) rings.push_back(std::move(r));
        else ++open;
    }
    return rings;
}

void fillBuilding(Feature& f, const Options& o)
{
    double h = 0, base = 0;
    int levels = 0;
    const auto* ht = tagOf(f.tags, "height");
    const auto* lv = tagOf(f.tags, "building:levels");
    if (const auto* mh = tagOf(f.tags, "min_height")) readLength(*mh, base);
    else if (const auto* ml = tagOf(f.tags, "building:min_level")) base = std::max(0.0, std::atof(ml->c_str())) * o.storey;
    if (lv) levels = int(std::lround(std::atof(lv->c_str())));
    if (ht && readLength(*ht, h) && h > 0) {
        f.heightFrom = "height";
        if (levels <= 0) levels = std::max(1, int(std::lround((h - base) / o.storey)));
    } else if (levels > 0) {
        h = base + levels * o.storey;
        f.heightFrom = "levels";
    } else {
        levels = std::max(1, o.defaultLevels);
        h = base + levels * o.storey;
        f.heightFrom = "default";
    }
    if (h <= base + 1e-6) h = base + o.storey;
    f.height = h, f.base = base, f.levels = levels;
    // Card 46E: the roof. building:levels and a default count the storeys under the roof; height is to the roof's top.
    const auto* rs = tagOf(f.tags, "roof:shape");
    if (!rs || *rs == "flat") return;
    static const std::map<std::string, std::string> shapes = {
        {"gabled", "gable"},      {"hipped", "hip"},          {"pyramidal", "hip"},  {"skillion", "shed"},  {"half-hipped", "half-hip"},
        {"mansard", "mansard"},   {"gambrel", "mansard"},     {"saltbox", "gable"},  {"side_hipped", "hip"}, {"crosspitched", "hip"},
        {"dome", "hip"},          {"onion", "hip"},           {"round", "gable"},    {"cone", "hip"},       {"butterfly", "shed"},
    };
    const auto it = shapes.find(*rs);
    if (it == shapes.end()) return;
    f.roof = it->second, f.roofShape = *rs;
    double rh = 0;
    if (const auto* t = tagOf(f.tags, "roof:height"); t && readLength(*t, rh) && rh > 0) {
    } else if (const auto* rl = tagOf(f.tags, "roof:levels")) {
        rh = std::max(0.0, std::atof(rl->c_str())) * o.storey;
    } else {
        rh = 0;
    }
    if (f.heightFrom != "height") {
        // Storeys under the roof: the walls end at the levels' top, the roof on them (0: its height from the pitch).
        f.eave = h;
        if (rh > 0) f.height = h + rh;
    } else if (rh > 0 && rh < h - base - 0.5) {
        f.eave = h - rh;
    }
    f.roofHeight = rh;
    if (const auto* d = tagOf(f.tags, "roof:direction")) {
        static const std::map<std::string, double> compass = {{"N", 0}, {"NE", 45}, {"E", 90}, {"SE", 135}, {"S", 180}, {"SW", 225}, {"W", 270}, {"NW", 315}};
        const auto c = compass.find(*d);
        char* end = nullptr;
        const double v = std::strtod(d->c_str(), &end);
        if (c != compass.end()) f.roofDirection = c->second;
        else if (end != d->c_str() && std::isfinite(v)) f.roofDirection = std::fmod(std::fmod(v, 360) + 360, 360);
    }
}

std::string nameOf(const Tags& t)
{
    for (const char* k : {"name", "name:en", "ref", "addr:housename"})
        if (const auto* v = tagOf(t, k)) return *v;
    if (const auto* n = tagOf(t, "addr:housenumber")) {
        if (const auto* s = tagOf(t, "addr:street")) return *s + " " + *n;
        return *n;
    }
    return {};
}

}  // namespace

bool features(const Data& d, const Options& o, Result& r, std::string& why)
{
    r = Result{};
    if (d.nodes.empty()) return why = "the file has no nodes", false;
    // The origin.
    if (o.originGiven) r.lat0 = o.lat0, r.lon0 = o.lon0;
    else if (d.hasBounds) r.lat0 = (d.minLat + d.maxLat) / 2, r.lon0 = (d.minLon + d.maxLon) / 2;
    else {
        double a = 90, b = -90, c = 180, e = -180;
        for (const auto& n : d.nodes) a = std::min(a, n.lat), b = std::max(b, n.lat), c = std::min(c, n.lon), e = std::max(e, n.lon);
        r.lat0 = (a + b) / 2, r.lon0 = (c + e) / 2;
    }
    const Projection proj(r.lat0, r.lon0);
    std::unordered_map<long long, ON_2dPoint> at;
    at.reserve(d.nodes.size());
    for (const auto& n : d.nodes) at[n.id] = proj.toLocal(n.lat, n.lon);
    std::unordered_map<long long, size_t> wayAt;
    for (size_t i = 0; i < d.ways.size(); ++i) wayAt[d.ways[i].id] = i;
    std::set<long long> missingWays;
    auto points = [&](const std::vector<long long>& refs) {
        std::vector<ON_2dPoint> p;
        for (long long id : refs) {
            const auto it = at.find(id);
            if (it == at.end()) {
                ++r.missingNodes;
                continue;
            }
            p.push_back(it->second);
        }
        return p;
    };
    const std::vector<ON_2dPoint> region = clipRegion(o);

    // Areas (a ring list: outer then holes) and lines, clipped, as features.
    auto addArea = [&](const Kind& k, const Tags& tags, char type, long long id, std::vector<std::vector<ON_2dPoint>> loops) {
        for (auto& l : loops) clean(l, true);
        if (loops.empty() || loops[0].size() < 3) return;
        if (signedArea(loops[0]) < 0) std::reverse(loops[0].begin(), loops[0].end());
        for (size_t i = 1; i < loops.size(); ++i)
            if (signedArea(loops[i]) > 0) std::reverse(loops[i].begin(), loops[i].end());
        if (o.clip != Clip::None) {
            if (k.cls == Class::Building) {
                if (!insideClip(centroid(loops[0]), o)) return void(++r.clippedOut);
            } else {
                std::vector<std::vector<ON_2dPoint>> kept;
                for (size_t i = 0; i < loops.size(); ++i) {
                    auto c = clipRing(loops[i], region);
                    clean(c, true);
                    if (c.size() < 3 || std::fabs(signedArea(c)) < 1e-6) {
                        if (i == 0) return void(++r.clippedOut);
                        continue;
                    }
                    kept.push_back(std::move(c));
                }
                loops = std::move(kept);
            }
        }
        Feature f;
        f.cls = k.cls, f.type = k.type, f.name = nameOf(tags), f.osmType = type, f.osmId = id, f.tags = tags, f.loops = std::move(loops);
        if (f.cls == Class::Building) fillBuilding(f, o), ++r.buildings;
        else if (f.cls == Class::Water) ++r.water;
        else if (f.cls == Class::Green) ++r.green;
        else ++r.roadAreas;
        r.features.push_back(std::move(f));
    };
    auto addLine = [&](const Kind& k, const Tags& tags, long long id, std::vector<ON_2dPoint> line) {
        clean(line, false);
        if (line.size() < 2) return;
        std::vector<std::vector<ON_2dPoint>> pieces = o.clip == Clip::None ? std::vector<std::vector<ON_2dPoint>>{line} : clipLine(line, region);
        if (pieces.empty()) return void(++r.clippedOut);
        double width = k.width;
        if (const auto* w = tagOf(tags, "width")) {
            double m = 0;
            if (readLength(*w, m) && m > 0.3) width = m;
        } else if (const auto* lanes = tagOf(tags, "lanes"); lanes && k.cls == Class::Road) {
            const int n = std::atoi(lanes->c_str());
            if (n > 0) width = std::max(width, n * 3.25 + 1.0);
        }
        for (auto& p : pieces) {
            Feature f;
            f.cls = k.cls, f.type = k.type, f.name = nameOf(tags), f.osmType = 'w', f.osmId = id, f.tags = tags, f.line = std::move(p), f.width = width;
            if (f.cls == Class::Road) ++r.roads;
            else ++r.water;
            r.features.push_back(std::move(f));
        }
    };

    // Multipolygons first: the ways they take as outlines are not taken again on their own.
    std::set<long long> takenWays;
    for (const auto& rel : d.relations) {
        const auto* type = tagOf(rel.tags, "type");
        if (!type || (*type != "multipolygon" && *type != "boundary")) continue;
        Kind k;
        Tags tags = rel.tags;
        bool known = classify(rel.tags, k);
        if (!known) {
            // The old way: the tags on the outer way.
            for (const auto& m : rel.members)
                if (m.type == 'w' && (m.role == "outer" || m.role.empty()))
                    if (const auto it = wayAt.find(m.ref); it != wayAt.end() && classify(d.ways[it->second].tags, k)) {
                        known = true;
                        for (const auto& kv : d.ways[it->second].tags) tags.push_back(kv);
                        break;
                    }
        }
        if (!known || !wanted(k.cls, o) || k.line) continue;
        std::vector<std::vector<long long>> outer, inner;
        for (const auto& m : rel.members) {
            if (m.type != 'w') continue;
            const auto it = wayAt.find(m.ref);
            if (it == wayAt.end()) {
                missingWays.insert(m.ref);
                continue;
            }
            (m.role == "inner" ? inner : outer).push_back(d.ways[it->second].refs);
            if (m.role != "inner") {
                Kind wk;
                if (!classify(d.ways[it->second].tags, wk) || wk.cls == k.cls) takenWays.insert(m.ref);
            }
        }
        const auto outers = joinRings(outer, r.openRings), inners = joinRings(inner, r.openRings);
        std::vector<std::vector<ON_2dPoint>> op, ip;
        for (const auto& ring : outers) op.push_back(points(ring));
        for (const auto& ring : inners) ip.push_back(points(ring));
        std::vector<bool> placed(ip.size(), false);
        for (auto& o1 : op) {
            if (o1.size() < 3) continue;
            std::vector<std::vector<ON_2dPoint>> loops = {o1};
            for (size_t h = 0; h < ip.size(); ++h)
                if (!placed[h] && !ip[h].empty() && inside(ip[h][0], o1)) loops.push_back(ip[h]), placed[h] = true;
            addArea(k, tags, 'r', rel.id, std::move(loops));
        }
    }
    for (const auto& w : d.ways) {
        if (takenWays.count(w.id)) continue;
        Kind k;
        if (!classify(w.tags, k) || !wanted(k.cls, o)) continue;
        if (k.line) {
            addLine(k, w.tags, w.id, points(w.refs));
            continue;
        }
        if (w.refs.size() < 4 || w.refs.front() != w.refs.back()) continue;  // an area that does not close
        addArea(k, w.tags, 'w', w.id, {points(w.refs)});
    }
    // Card 46E: an outline with building:part ways inside it is drawn by its parts (the parts carry the heights and
    // roofs; the outline's own mass would stand through them). Parts without a name take the outline's.
    {
        std::vector<size_t> parts, outlines;
        for (size_t i = 0; i < r.features.size(); ++i)
            if (r.features[i].cls == Class::Building) (r.features[i].type == "part" ? parts : outlines).push_back(i);
        for (size_t oi : outlines) {
            Feature& o2 = r.features[oi];
            if (o2.loops.empty()) continue;
            for (size_t pi : parts) {
                Feature& pf = r.features[pi];
                if (pf.loops.empty()) continue;
                const ON_2dPoint c = centroid(pf.loops[0]);
                if (!inside(c, o2.loops[0])) continue;
                // Mostly inside: at least half its corners within the outline (parts share the outline's nodes, so each
                // corner is tested a hair towards the part's middle).
                int in = 0;
                for (const auto& q : pf.loops[0]) in += inside(q + (c - q) * 1e-3, o2.loops[0]) ? 1 : 0;
                if (in * 2 < int(pf.loops[0].size())) continue;
                o2.hasParts = true;
                if (pf.name.empty()) pf.name = o2.name;
            }
            if (o2.hasParts) ++r.outlinesWithParts;
        }
        if (r.outlinesWithParts)
            r.warnings.push_back(std::to_string(r.outlinesWithParts) + " building outlines are drawn by their building:part ways (no mass of their own)");
        for (const auto& f : r.features)
            if (f.cls == Class::Building && !f.roof.empty() && !f.hasParts) ++r.roofs;
    }
    // Card 46E: the vehicle roads' surfaces joined (45B): one carriageway, kerb corners rounded at the junctions.
    if (o.joinRoads && o.roadAreas) {
        static const std::set<std::string> own = {"footway", "path", "steps", "bridleway", "corridor", "cycleway", "track"};
        std::vector<dn::urban::Road> roads;
        std::vector<size_t> which;
        ON_BoundingBox box;
        for (size_t i = 0; i < r.features.size(); ++i) {
            const Feature& f = r.features[i];
            if (f.cls != Class::Road || f.line.size() < 2 || own.count(f.type)) continue;
            dn::urban::Road rd;
            rd.pts = f.line;
            rd.width = f.width;
            roads.push_back(rd);
            which.push_back(i);
            for (const auto& q : f.line) box.Set(ON_3dPoint(q.x, q.y, 0), true);
        }
        if (!roads.empty()) {
            // The site: the clip, else the roads' extent (ends on its edge are carried out past it: no round caps there).
            dn::urban::Ring site = region;
            if (site.size() < 3) {
                box.m_min -= ON_3dVector(1e-3, 1e-3, 0), box.m_max += ON_3dVector(1e-3, 1e-3, 0);
                site = {ON_2dPoint(box.m_min.x, box.m_min.y), ON_2dPoint(box.m_max.x, box.m_min.y), ON_2dPoint(box.m_max.x, box.m_max.y),
                        ON_2dPoint(box.m_min.x, box.m_max.y)};
            }
            const auto blocks = dn::urban::blocksFromRoads(roads, site, 1.0);
            const auto rs = dn::urban::roadSurfaces(blocks, site, 0, std::max(0.0, o.kerbRadius), true);
            int made = 0;
            for (const auto& g : rs.carriageway) {
                if (g.outer.size() < 3 || g.area() < 1) continue;
                Feature f;
                f.cls = Class::RoadArea, f.type = "carriageway", f.osmType = 'w', f.osmId = 0;
                f.loops.push_back(g.outer);
                for (const auto& h : g.holes) f.loops.push_back(h);
                r.features.push_back(std::move(f));
                ++r.roadAreas, ++made;
            }
            if (made)
                for (size_t i : which) r.features[i].joined = true;
        }
    }
    if (r.missingNodes) r.warnings.push_back(std::to_string(r.missingNodes) + " points of ways are not in the file (cut off at the download's edge); left out");
    if (r.openRings) r.warnings.push_back(std::to_string(r.openRings) + " multipolygon rings do not close (members missing from the file); left out");
    if (!missingWays.empty()) r.warnings.push_back(std::to_string(missingWays.size()) + " ways of multipolygons are not in the file");
    if (r.features.empty()) {
        why = o.clip != Clip::None && r.clippedOut ? "nothing of the map is inside the clip round the origin"
                                                   : "the file has no roads, buildings, water or green areas";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- geometry

namespace {

// A band of `width` round a centre line, mitred (a mitre longer than twice the half width is cut short).
std::vector<ON_2dPoint> band(const std::vector<ON_2dPoint>& line, double width)
{
    const double h = width / 2;
    std::vector<ON_2dPoint> left, right;
    const size_t n = line.size();
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector din = i > 0 ? line[i] - line[i - 1] : line[1] - line[0];
        ON_2dVector dout = i + 1 < n ? line[i + 1] - line[i] : din;
        din.Unitize(), dout.Unitize();
        const ON_2dVector nin(-din.y, din.x), nout(-dout.y, dout.x);
        ON_2dVector m = nin + nout;
        double scale = 1;
        if (m.Length() < 1e-9) m = nout;
        else {
            m.Unitize();
            const double c = m * nout;
            scale = c > 0.5 ? 1 / c : 2;
        }
        left.push_back(line[i] + h * scale * m);
        right.push_back(line[i] - h * scale * m);
    }
    std::vector<ON_2dPoint> ring = left;
    ring.insert(ring.end(), right.rbegin(), right.rend());
    return ring;
}

std::unique_ptr<ON_PolylineCurve> ringCurve(const std::vector<ON_2dPoint>& ring, double z, double s, const ON_Xform& x)
{
    ON_Polyline pl;
    for (const auto& p : ring) pl.Append(ON_3dPoint(p.x * s, p.y * s, z * s));
    pl.Append(pl[0]);
    auto c = std::make_unique<ON_PolylineCurve>(pl);
    c->Transform(x);
    return c;
}

std::unique_ptr<ON_PolylineCurve> profile(const std::vector<ON_2dPoint>& ring, double s)
{
    ON_Polyline pl;
    for (const auto& p : ring) pl.Append(ON_3dPoint(p.x * s, p.y * s, 0));
    pl.Append(pl[0]);
    return std::make_unique<ON_PolylineCurve>(pl);
}

std::string number(double v, int places = 2)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

Tags userTextOf(const Feature& f)
{
    Tags t;
    t.emplace_back("class", className(f.cls));
    t.emplace_back("type", f.type);
    if (!f.name.empty()) t.emplace_back("name", f.name);
    if (f.cls == Class::Building) {
        t.emplace_back("levels", std::to_string(f.levels));
        t.emplace_back("height", number(f.height));
        if (f.base > 0) t.emplace_back("base", number(f.base));
        t.emplace_back("height from", f.heightFrom);
        if (!f.roof.empty()) {
            t.emplace_back("roof", f.roof);
            if (f.roofHeight > 0) t.emplace_back("roof height", number(f.roofHeight));
        }
    }
    if (!f.line.empty()) t.emplace_back("width", number(f.width));
    if (f.osmId == 0) t.emplace_back("osm:id", "joined roads");  // 46E: the carriageway made from several ways
    else t.emplace_back("osm:id", std::string(f.osmType == 'r' ? "relation/" : "way/") + std::to_string(f.osmId));
    for (const auto& kv : f.tags) t.emplace_back("osm:" + kv.first, kv.second);
    return t;
}

}  // namespace

std::vector<Placed> geometry(const Result& r, const GeometryOptions& g)
{
    std::vector<Placed> out;
    const double s = g.unitScale;
    // Small lifts so the flat layers do not fight in the viewport: water over green (a pond in a park), road surfaces over
    // both (metres).
    auto lift = [](Class c) { return c == Class::Green ? 0.02 : c == Class::Water ? 0.03 : c == Class::RoadArea || c == Class::Road ? 0.04 : 0.0; };
    for (size_t i = 0; i < r.features.size(); ++i) {
        const Feature& f = r.features[i];
        auto put = [&](std::unique_ptr<ON_Geometry> geom, Class cls) {
            Placed p;
            p.geometry = std::move(geom);
            p.cls = cls;
            p.layer = layerName(cls);
            p.name = f.name;
            p.userText = userTextOf(f);
            // How the diagrams (41-42) draw it: buildings and road surfaces as quiet context, centre lines as thin dashed
            // guides, water and green tinted (Diagram.h, kDiagramRoleKey).
            const char* role = cls == Class::Road ? "guide" : cls == Class::Water ? "water" : cls == Class::Green ? "landscape" : "context";
            p.userText.emplace_back("Diagram.Role", role);
            p.feature = i;
            out.push_back(std::move(p));
        };
        if (f.cls == Class::Building) {
            if (f.hasParts) continue;  // 46E: drawn by its parts
            // 46E: a roof from its tags: the walls to the eave, the 45A roof on them, one polysurface of two shells.
            std::unique_ptr<ON_Brep> roofSolid;
            double top = f.height;
            if (g.roofs && !f.roof.empty()) {
                roof::Type t = roof::Type::Hip;
                roof::typeFromName(f.roof, t);
                // The plan's short half width sets the pitch for a roof height.
                const std::vector<ON_2dPoint>& o = f.loops[0];
                const dn::urban::Obb ob = dn::urban::orientedBox(o);
                double rh = f.roofHeight;
                const double run = t == roof::Type::Shed ? 2 * ob.hv : ob.hv;
                if (!(rh > 0)) rh = std::tan(30 * ON_PI / 180) * run;
                double eave = f.eave > 0 ? f.eave : f.height - rh;
                if (eave < f.base + 1) eave = f.base + std::max(1.0, 0.5 * (f.height - f.base)), rh = std::max(0.5, f.height - eave);
                roof::Params p;
                p.type = t;
                p.pitch = std::clamp(std::atan2(rh, std::max(0.5, run)) * 180 / ON_PI, 5.0, 75.0);
                p.ridgeLimit = rh * s * (1 + 1e-9);
                p.wallTop = eave * s;
                if (t == roof::Type::Shed && f.roofDirection >= 0) {
                    // The low side faces roof:direction (degrees from north).
                    const double a = f.roofDirection * ON_PI / 180;
                    const ON_2dVector want(std::sin(a), std::cos(a));
                    double best = -2;
                    for (size_t k = 0; k < o.size(); ++k) {
                        ON_2dVector d = o[(k + 1) % o.size()] - o[k];
                        if (!d.Unitize()) continue;
                        const ON_2dVector n(d.y, -d.x);
                        if (n * want > best) best = n * want, p.shedLowEdge = int(k);
                    }
                }
                std::vector<std::vector<ON_2dPoint>> loops;
                for (const auto& l : f.loops) {
                    std::vector<ON_2dPoint> q;
                    for (const auto& v : l) q.push_back(ON_2dPoint(v.x * s, v.y * s));
                    loops.push_back(std::move(q));
                }
                roof::Result rr = roof::build(loops, p, g.tolerance);
                if (rr.ok && rr.solid) {
                    roofSolid = std::move(rr.solid);
                    top = eave;
                }
            }
            auto e = std::make_unique<ON_Extrusion>();
            if (!e->SetPathAndUp(ON_3dPoint(0, 0, f.base * s), ON_3dPoint(0, 0, top * s), ON_3dVector::YAxis)) continue;
            if (!e->SetOuterProfile(profile(f.loops[0], s).release(), true)) continue;
            for (size_t h = 1; h < f.loops.size(); ++h) e->AddInnerProfile(profile(f.loops[h], s).release());
            if (!e->IsValid()) continue;
            // As a closed polysurface: the viewport, Booleans, the diagrams and the analyses all take breps.
            std::unique_ptr<ON_Brep> b(e->BrepForm());
            if (!b) continue;
            if (roofSolid) b->Append(*roofSolid);
            b->Transform(g.place);
            put(std::move(b), Class::Building);
            continue;
        }
        if (!f.line.empty()) {
            if (f.cls == Class::Road && g.roads) {
                ON_Polyline pl;
                for (const auto& p : f.line) pl.Append(ON_3dPoint(p.x * s, p.y * s, lift(Class::Road) * s));
                auto c = std::make_unique<ON_PolylineCurve>(pl);
                c->Transform(g.place);
                put(std::move(c), Class::Road);
            }
            // The surface of the road (or the stream).
            const Class areaCls = f.cls == Class::Road ? Class::RoadArea : f.cls;
            if (f.cls == Class::Road && (!g.roadAreas || f.joined)) continue;
            auto ring = band(f.line, f.width);
            auto c = ringCurve(ring, lift(areaCls), s, g.place);
            const std::vector<const ON_Curve*> cs = {c.get()};
            PlanarSurfaces ps = planarSurfaces(cs, ON_3dVector::ZAxis, g.tolerance);
            for (auto& b : ps.breps) put(std::move(b), areaCls);
            continue;
        }
        if (f.cls == Class::RoadArea && f.osmId == 0 && f.type == "carriageway" && !g.roadAreas) continue;  // 46E: the joined roads' surface
        std::vector<std::unique_ptr<ON_PolylineCurve>> curves;
        std::vector<const ON_Curve*> cs;
        for (const auto& l : f.loops) {
            curves.push_back(ringCurve(l, lift(f.cls), s, g.place));
            cs.push_back(curves.back().get());
        }
        PlanarSurfaces ps = planarSurfaces(cs, ON_3dVector::ZAxis, g.tolerance);
        for (auto& b : ps.breps) put(std::move(b), f.cls);
    }
    return out;
}

}  // namespace dn::arch::osm

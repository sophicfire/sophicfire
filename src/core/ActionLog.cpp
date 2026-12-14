// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71D (docs/commands/batch71_blender_unreal.md): actions as command lines. See ActionLog.h.
#include "core/ActionLog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Generators.h"  // card CODEGEN: steps done on a generator's objects
#include "core/LayerNames.h"
#include "core/MeshSubDParts.h"
#include "core/PartNames.h"  // card CODEGEN2: a polysurface's parts by name
#include "core/SubDNet.h"
#include "core/Modifiers.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string hexColour(const ON_Color& c)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return buf;
}

std::string layerWord(const Document& doc, int i) { return actionTextWord(layerFullName(doc, i)); }

std::vector<ObjectId> sortedIds(std::vector<ObjectId> v)
{
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

// "#12" -> 12; 0 when not of that form.
ObjectId idOf(const std::string& t)
{
    if (t.size() < 2 || t[0] != '#') return 0;
    for (size_t i = 1; i < t.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(t[i]))) return 0;
    if (t.size() > 19) return 0;
    return std::stoull(t.substr(1));
}

bool isNumber(const std::string& t)
{
    char* end = nullptr;
    std::strtod(t.c_str(), &end);
    return !t.empty() && end && *end == '\0';
}

std::optional<ON_3dPoint> pointOf(const std::string& t)
{
    double v[3] = {0, 0, 0};
    size_t at = 0;
    for (int k = 0; k < 3; ++k) {
        const size_t comma = t.find(',', at);
        const std::string part = t.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        char* end = nullptr;
        v[k] = std::strtod(part.c_str(), &end);
        if (part.empty() || !end || *end != '\0' || !std::isfinite(v[k])) return std::nullopt;
        if (comma == std::string::npos) {
            if (k < 1) return std::nullopt;  // x,y at least
            break;
        }
        at = comma + 1;
        if (k == 2) return std::nullopt;  // a fourth number
    }
    return ON_3dPoint(v[0], v[1], v[2]);
}

// One "#id/eK" or "#id/fK" (with an optional "@x,y,z"): the object, the part's kind ('e' or 'f'), its index, the point.
// Card CODEGEN2: "#id/e:NAME" / "#id/f:NAME", a polysurface's part by its lasting name (resolved by pickWord).
struct WordPart {
    ObjectId id = 0;
    char kind = 0;
    int index = -1;
    std::optional<ON_3dPoint> at;
    std::string name;
};
std::optional<WordPart> partOf(const std::string& t)
{
    WordPart r;
    std::string body = t;
    if (const size_t at = t.find('@'); at != std::string::npos) {
        r.at = pointOf(t.substr(at + 1));
        if (!r.at) return std::nullopt;
        body = t.substr(0, at);
    }
    const size_t slash = body.find('/');
    if (slash == std::string::npos) {
        r.id = idOf(body);
        return r.id ? std::optional(r) : std::nullopt;
    }
    r.id = idOf(body.substr(0, slash));
    const std::string part = body.substr(slash + 1);
    if (!r.id || part.size() < 2 || (part[0] != 'e' && part[0] != 'f')) return std::nullopt;
    if (part[1] == ':' && part.size() > 2) {  // card CODEGEN2: by name
        r.kind = part[0];
        r.name = part.substr(2);
        return r;
    }
    for (size_t i = 1; i < part.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(part[i]))) return std::nullopt;
    r.kind = part[0];
    r.index = std::stoi(part.substr(1));
    return r;
}

std::vector<std::string> splitPlus(const std::string& t)
{
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t plus = t.find('+', at);
        out.push_back(t.substr(at, plus == std::string::npos ? std::string::npos : plus - at));
        if (plus == std::string::npos) break;
        at = plus + 1;
    }
    return out;
}

// A parameter's value as typed back by setParam (full precision); nothing for the kinds no word can carry.
std::optional<std::string> paramWord(const ModParam& p)
{
    switch (p.type) {
    case ModParamType::Number: return actionNumberWord(p.number);
    case ModParamType::Integer: return std::to_string(int(std::lround(p.number)));
    case ModParamType::Bool: return std::string(p.flag ? "Yes" : "No");
    case ModParamType::Point: return actionPointWord(p.point);
    case ModParamType::Vector: return actionPointWord(ON_3dPoint(p.vector));
    case ModParamType::Text:
        if (p.text.find(' ') != std::string::npos || p.text.empty()) return std::nullopt;  // an option's value has no spaces
        return p.text;
    default: return std::nullopt;
    }
}

}  // namespace

// ---------------------------------------------------------------- lines and words

std::string ActionLine::macroLine() const { return note ? "# note: " + text : text; }
std::string ActionLine::shown() const { return (byAi ? "[AI] " : "") + macroLine(); }

std::string actionNumberWord(double v)
{
    if (std::abs(v) < 1e-13) v = 0;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    return buf;
}

std::string actionPointWord(const ON_3dPoint& p) { return actionNumberWord(p.x) + "," + actionNumberWord(p.y) + "," + actionNumberWord(p.z); }

// ---- card CAGE: a command's own line; SubD parts as words

namespace {
std::string& pendingActionLine()
{
    static std::string line;
    return line;
}
}  // namespace

void setActionLine(const std::string& line) { pendingActionLine() = line; }
std::string takeActionLine()
{
    std::string l = std::move(pendingActionLine());
    pendingActionLine().clear();
    return l;
}

std::string subdPartsWord(const Document& doc)
{
    std::map<ObjectId, std::vector<SubDPart>> byObject;
    for (const SubDPart& p : doc.subdParts()) byObject[p.id].push_back(p);
    std::string w;
    for (const auto& [id, parts] : byObject) {
        const Object* o = doc.find(id);
        const ON_SubD* s = o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) continue;
        const SubDNumbering num = subdNumbering(*s);
        std::vector<std::string> words;
        for (const SubDPart& p : parts) {
            const int i = num.indexOf(p);
            if (i < 0) continue;
            const char k = p.kind == SubDPartEdge ? 'e' : p.kind == SubDPartFace ? 'f' : 'v';
            words.push_back("#" + std::to_string(id) + "/" + k + std::to_string(i));
        }
        std::sort(words.begin(), words.end());
        for (const auto& x : words) w += (w.empty() ? "" : "+") + x;
    }
    return w;
}

std::string meshFromDataLine(const ON_Geometry& g)
{
    constexpr size_t kMax = 20000;
    std::string v, f, c, k;
    bool subd = false;
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        if (size_t(m->VertexCount()) > kMax || m->FaceCount() == 0) return {};
        for (int i = 0; i < m->VertexCount(); ++i) v += (i ? ";" : "") + actionPointWord(m->Vertex(i));
        for (int i = 0; i < m->FaceCount(); ++i) {
            const ON_MeshFace& F = m->m_F[i];
            f += (i ? ";" : "") + std::to_string(F.vi[0]) + "," + std::to_string(F.vi[1]) + "," + std::to_string(F.vi[2]);
            if (F.IsQuad()) f += "," + std::to_string(F.vi[3]);
        }
    } else if (const ON_SubD* s = ON_SubD::Cast(&g)) {
        const SubDNet net = subdNet(*s);
        if (net.pts.size() > kMax || net.faces.empty()) return {};
        subd = true;
        for (size_t i = 0; i < net.pts.size(); ++i) v += (i ? ";" : "") + actionPointWord(net.pts[i]);
        for (size_t i = 0; i < net.faces.size(); ++i) {
            f += i ? ";" : "";
            for (size_t j = 0; j < net.faces[i].size(); ++j) f += (j ? "," : "") + std::to_string(net.faces[i][j]);
        }
        for (const auto& [a, b] : net.creases) c += (c.empty() ? "" : ";") + std::to_string(a) + "-" + std::to_string(b);
        for (int x : net.corners) k += (k.empty() ? "" : ";") + std::to_string(x);
    } else {
        return {};
    }
    std::string line = std::string("MeshFromData SubD=") + (subd ? "Yes" : "No") + " Vertices=" + v + " Faces=" + f;
    if (!c.empty()) line += " Creases=" + c;
    if (!k.empty()) line += " Corners=" + k;
    return line;
}

// ---- card CODEGEN2: lasting part words

namespace {

const char* kindWordOf(PartKind k) { return k == PartKind::Edge ? "edge" : k == PartKind::Face ? "face" : "vertex"; }

// The control net's box, and a point in it as shares of its sides (a flat side: 0.5).
struct NetBox {
    ON_BoundingBox box;
    explicit NetBox(const SubDNet& net)
    {
        for (const ON_3dPoint& p : net.pts) box.Set(p, box.IsValid());
    }
    ON_3dPoint share(const ON_3dPoint& p) const
    {
        ON_3dPoint s;
        for (int k = 0; k < 3; ++k) {
            const double d = box.m_max[k] - box.m_min[k];
            s[k] = d > 1e-9 * (1 + box.Diagonal().Length()) ? (p[k] - box.m_min[k]) / d : 0.5;
        }
        return s;
    }
};

// Where part `i` of kind `k` is (an edge's middle, a face's centre, a vertex).
ON_3dPoint partPlace(const SubDNumbering& num, PartKind k, int i)
{
    const SubDNet& net = num.net;
    if (k == PartKind::Edge) {
        const auto [a, b] = num.edges[size_t(i)];
        return (net.pts[size_t(a)] + net.pts[size_t(b)]) * 0.5;
    }
    if (k == PartKind::Face) return net.center(i);
    return net.pts[size_t(i)];
}

std::string shareWord(double v)
{
    char b[24];
    std::snprintf(b, sizeof b, "%.4f", std::abs(v) < 5e-5 ? 0.0 : v);
    std::string s = b;
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

// An object's named loops (user text cage.loop.NAME: list_edges numbers), the ones that fit its edges now.
std::map<std::string, std::vector<int>> namedLoops(const Object& o, int edgeCount)
{
    std::map<std::string, std::vector<int>> out;
    for (const auto& [k, v] : o.userStrings) {
        if (k.rfind("cage.loop.", 0) != 0) continue;
        std::vector<int> es;
        bool fits = true;
        std::string cur;
        for (char c : v + ",") {
            if (c == ',') {
                if (!cur.empty()) {
                    const int e = std::atoi(cur.c_str());
                    if (e < 0 || e >= edgeCount) fits = false;
                    es.push_back(e);
                }
                cur.clear();
            } else {
                cur += c;
            }
        }
        if (fits && !es.empty()) out[k.substr(10)] = std::move(es);
    }
    return out;
}

// A loop's lines: its edges split into chains (a mirrored cage's loop has one on each side), each in order along it from
// its end lower along the loop's longest extent, the chains in order of their middles (x, then y, then z, beyond 1% of
// the loop's size). Empty when a chain is a ring or branches (no sure start: its parts are found by place).
std::vector<std::vector<int>> chainsOf(const SubDNumbering& num, const std::vector<int>& loop)
{
    std::map<int, std::vector<int>> at;  // point -> loop edges there
    for (int e : loop) {
        at[num.edges[size_t(e)].first].push_back(e);
        at[num.edges[size_t(e)].second].push_back(e);
    }
    ON_BoundingBox bb;
    for (const auto& [p, es] : at) {
        if (es.size() > 2) return {};
        bb.Set(num.net.pts[size_t(p)], bb.IsValid());
    }
    int axis = 0;
    for (int k = 1; k < 3; ++k)
        if (bb.m_max[k] - bb.m_min[k] > bb.m_max[axis] - bb.m_min[axis]) axis = k;
    std::vector<std::vector<int>> out;
    std::set<int> used;
    while (used.size() < loop.size()) {
        // The lowest free end among the edges not taken yet.
        int start = -1;
        for (const auto& [p, es] : at) {
            int free = 0;
            for (int e : es) free += used.count(e) ? 0 : 1;
            if (free == 1 && es.size() == 1 && (start < 0 || num.net.pts[size_t(p)][axis] < num.net.pts[size_t(start)][axis])) start = p;
        }
        if (start < 0) return {};  // a ring
        std::vector<int> chain;
        for (int p = start;;) {
            int next = -1;
            for (int e : at[p])
                if (!used.count(e)) next = e;
            if (next < 0) break;
            used.insert(next);
            chain.push_back(next);
            p = num.edges[size_t(next)].first == p ? num.edges[size_t(next)].second : num.edges[size_t(next)].first;
        }
        out.push_back(std::move(chain));
    }
    const double near = 0.01 * std::max(bb.Diagonal().Length(), 1e-9);
    auto middle = [&](const std::vector<int>& c) {
        ON_3dPoint m(0, 0, 0);
        for (int e : c) m += (num.net.pts[size_t(num.edges[size_t(e)].first)] + num.net.pts[size_t(num.edges[size_t(e)].second)]) * 0.5;
        return m / double(c.size());
    };
    std::stable_sort(out.begin(), out.end(), [&](const std::vector<int>& a, const std::vector<int>& b) {
        const ON_3dPoint ma = middle(a), mb = middle(b);
        for (int k = 0; k < 3; ++k)
            if (std::abs(ma[k] - mb[k]) > near) return ma[k] < mb[k];
        return false;
    });
    return out;
}

// "#5/e12~u,v,w" read back: the part found again by where it was (see the header), or -1 with `why`.
int partByPlace(const SubDNumbering& num, PartKind k, int index, const ON_3dPoint& was, std::string& why)
{
    const NetBox box(num.net);
    const int n = num.count(k);
    constexpr double kNear = 0.02;  // of the box's sides
    auto distance = [&](int i) { return box.share(partPlace(num, k, i)).DistanceTo(was); };
    if (index >= 0 && index < n && distance(index) <= kNear) return index;
    int best = -1;
    double d1 = 1e300, d2 = 1e300;
    for (int i = 0; i < n; ++i) {
        const double d = distance(i);
        if (d < d1) d2 = d1, d1 = d, best = i;
        else if (d < d2) d2 = d;
    }
    const char kc = k == PartKind::Edge ? 'e' : k == PartKind::Face ? 'f' : 'v';
    if (best >= 0 && d1 <= kNear && d2 > 2 * d1 + 1e-6) return best;
    why = std::string(kindWordOf(k)) + " " + kc + std::to_string(index) + " no longer exists after the change (" +
          (best < 0 ? std::string("the object has none") : d1 > kNear ? "nothing is where it was: the nearest, " + std::string(1, kc) + std::to_string(best) + ", is " +
                                                                           shareWord(d1) + " of the object's size away"
                                                                     : "two are about as near where it was")  +
          "); the step is not run on another " + kindWordOf(k);
    return -1;
}

}  // namespace

std::string lastingSubDPartsWord(const Document& doc)
{
    std::map<ObjectId, std::vector<SubDPart>> byObject;
    for (const SubDPart& p : doc.subdParts()) byObject[p.id].push_back(p);
    std::vector<std::string> words;
    for (const auto& [id, parts] : byObject) {
        const Object* o = doc.find(id);
        const ON_SubD* s = o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) continue;
        const SubDNumbering num = subdNumbering(*s);
        const NetBox box(num.net);
        const std::string head = "#" + std::to_string(id) + "/";
        std::set<int> edges;
        std::vector<std::string> mine;
        for (const SubDPart& p : parts) {
            const int i = num.indexOf(p);
            if (i < 0) continue;
            if (p.kind == SubDPartEdge) {
                edges.insert(i);
                continue;
            }
            const PartKind k = p.kind == SubDPartFace ? PartKind::Face : PartKind::Vertex;
            const ON_3dPoint sh = box.share(partPlace(num, k, i));
            mine.push_back(head + (k == PartKind::Face ? "f" : "v") + std::to_string(i) + "~" + shareWord(sh.x) + "," + shareWord(sh.y) + "," + shareWord(sh.z));
        }
        // Named loops: whole ones first, then the parts of lines.
        const auto loops = namedLoops(*o, num.count(PartKind::Edge));
        for (const auto& [name, es] : loops)
            if (std::all_of(es.begin(), es.end(), [&](int e) { return edges.count(e) != 0; })) {
                mine.push_back(head + "loop:" + name);
                for (int e : es) edges.erase(e);
            }
        for (const auto& [name, es] : loops) {
            const auto chains = chainsOf(num, es);
            // Each line's picked runs as shares of its length; the same on every line (a mirrored pick): one word.
            std::vector<std::vector<std::string>> runs(chains.size());
            for (size_t c = 0; c < chains.size(); ++c) {
                const auto& order = chains[c];
                const double m = double(order.size());
                for (size_t i = 0; i < order.size();) {
                    if (!edges.count(order[i])) {
                        ++i;
                        continue;
                    }
                    size_t j = i;
                    while (j < order.size() && edges.count(order[j])) ++j;
                    runs[c].push_back(shareWord(double(i) / m) + "-" + shareWord(double(j) / m));
                    i = j;
                }
            }
            if (chains.empty()) continue;
            const bool same = std::all_of(runs.begin(), runs.end(), [&](const auto& r) { return r == runs[0]; });
            for (size_t c = 0; c < chains.size(); ++c) {
                if (same && c > 0) break;
                for (const std::string& r : runs[c])
                    mine.push_back(head + "loop:" + name + ":" + r + (same || chains.size() == 1 ? std::string() : ":c" + std::to_string(c)));
            }
            for (size_t c = 0; c < chains.size(); ++c)
                for (int e : chains[c])
                    if (!runs[c].empty()) edges.erase(e);
        }
        for (int e : edges) {
            const ON_3dPoint sh = box.share(partPlace(num, PartKind::Edge, e));
            mine.push_back(head + "e" + std::to_string(e) + "~" + shareWord(sh.x) + "," + shareWord(sh.y) + "," + shareWord(sh.z));
        }
        std::sort(mine.begin(), mine.end());
        words.insert(words.end(), mine.begin(), mine.end());
    }
    std::string w;
    for (const auto& x : words) w += (w.empty() ? "" : "+") + x;
    return w;
}

std::string lastingPartWord(const Document& doc, ObjectId id, char kind, int index)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry || index < 0) return {};
    const auto names = partNamesOf(*o, doc.absoluteTolerance());
    if (!names) return {};
    if (kind == 'f') {
        if (index >= int(names->faces.size()) || names->faces[size_t(index)].alias.empty()) return {};
        return "#" + std::to_string(id) + "/f:" + names->faces[size_t(index)].alias;
    }
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
    if (!b)
        if (const auto* x = ON_Extrusion::Cast(o->geometry.get())) {
            holder.reset(x->BrepForm());
            b = holder.get();
        }
    if (!b) return {};
    const std::vector<EdgeName> en = edgeNames(*b, *names);
    if (index >= int(en.size()) || en[size_t(index)].alias.empty()) return {};
    return "#" + std::to_string(id) + "/e:" + en[size_t(index)].alias;
}

std::vector<SubDPart> subdPartsOfWord(const std::string& word, const Document& doc, std::string& why)
{
    std::vector<SubDPart> out;
    for (const std::string& t : splitPlus(word)) {
        const size_t slash = t.find('/');
        const ObjectId id = slash == std::string::npos ? 0 : idOf(t.substr(0, slash));
        const std::string part = slash == std::string::npos ? std::string() : t.substr(slash + 1);
        // Card CODEGEN2: the lasting forms (a named loop, a part found by place).
        if (id && (part.rfind("loop:", 0) == 0 || part.find('~') != std::string::npos)) {
            const Object* o = doc.find(id);
            const ON_SubD* s = o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) {
                why = "#" + std::to_string(id) + " is not a SubD in the model";
                return {};
            }
            const SubDNumbering num = subdNumbering(*s);
            if (part.rfind("loop:", 0) == 0) {
                std::string name = part.substr(5);
                double a = 0, b = 1;
                bool ranged = false;
                int chainAt = -1;  // ":cK": one line of the loop; none: every line
                if (const size_t c = name.rfind(":c"); c != std::string::npos && c + 2 < name.size() &&
                                                       std::all_of(name.begin() + long(c) + 2, name.end(), [](unsigned char x) { return std::isdigit(x); })) {
                    chainAt = std::atoi(name.c_str() + c + 2);
                    name = name.substr(0, c);
                }
                if (const size_t colon = name.find(':'); colon != std::string::npos) {
                    const std::string r = name.substr(colon + 1);
                    name = name.substr(0, colon);
                    const size_t dash = r.find('-', 1);
                    const std::string sa = dash == std::string::npos ? std::string() : r.substr(0, dash);
                    const std::string sb = dash == std::string::npos ? std::string() : r.substr(dash + 1);
                    char* e1 = nullptr;
                    char* e2 = nullptr;
                    a = dash == std::string::npos ? -1 : std::strtod(sa.c_str(), &e1);
                    b = dash == std::string::npos ? -1 : std::strtod(sb.c_str(), &e2);
                    if (dash == std::string::npos || !e1 || *e1 || !e2 || *e2 || a < 0 || b > 1 || a >= b) {
                        why = "\"" + t + "\": a part of a loop is loop:NAME:A-B (shares of its length, 0 to 1; :cK for its line K only)";
                        return {};
                    }
                    ranged = true;
                }
                const auto loops = namedLoops(*o, num.count(PartKind::Edge));
                const auto it = loops.find(name);
                if (it == loops.end()) {
                    std::string names;
                    for (const auto& [n, es] : loops) names += (names.empty() ? "" : ", ") + n;
                    why = "loop " + name + " no longer exists on #" + std::to_string(id) + " after the change" +
                          (names.empty() ? std::string(" (it has no named loops)") : " (its named loops: " + names + ")");
                    return {};
                }
                std::vector<int> picked = it->second;
                if (ranged || chainAt >= 0) {
                    const auto chains = chainsOf(num, it->second);
                    if (chains.empty() || chainAt >= int(chains.size())) {
                        why = "loop " + name + " on #" + std::to_string(id) + " no longer has " +
                              (chains.empty() ? std::string("open lines") : "a line " + std::to_string(chainAt) + " (it has " + std::to_string(chains.size()) + ")") +
                              ": its part " + shareWord(a) + "-" + shareWord(b) + " cannot be found after the change";
                        return {};
                    }
                    picked.clear();
                    for (size_t c = 0; c < chains.size(); ++c) {
                        if (chainAt >= 0 && int(c) != chainAt) continue;
                        const auto& order = chains[c];
                        const double m = double(order.size());
                        for (size_t i = 0; i < order.size(); ++i) {
                            const double mid = (double(i) + 0.5) / m;
                            if (mid >= a - 1e-9 && mid <= b + 1e-9) picked.push_back(order[i]);
                        }
                    }
                    if (picked.empty()) {
                        why = "loop " + name + " on #" + std::to_string(id) + " has no edge between " + shareWord(a) + " and " + shareWord(b) + " of its length";
                        return {};
                    }
                }
                for (int e : picked) out.push_back({id, SubDPartEdge, num.idOf(PartKind::Edge, e)});
                continue;
            }
            const size_t tilde = part.find('~');
            const std::string head = part.substr(0, tilde);
            bool clean = head.size() >= 2 && (head[0] == 'e' || head[0] == 'f' || head[0] == 'v') &&
                         std::all_of(head.begin() + 1, head.end(), [](unsigned char c) { return std::isdigit(c); });
            const auto at = clean ? pointOf(part.substr(tilde + 1)) : std::nullopt;
            if (!clean || !at) {
                why = "\"" + t + "\" is not a part found by place (#ID/eN~u,v,w)";
                return {};
            }
            const PartKind k = head[0] == 'e' ? PartKind::Edge : head[0] == 'f' ? PartKind::Face : PartKind::Vertex;
            const int i = partByPlace(num, k, std::atoi(head.c_str() + 1), *at, why);
            if (i < 0) {
                why += " (on #" + std::to_string(id) + ")";
                return {};
            }
            out.push_back({id, subdKindOf(k), num.idOf(k, i)});
            continue;
        }
        if (!id || part.size() < 2 || (part[0] != 'e' && part[0] != 'f' && part[0] != 'v') ||
            !std::all_of(part.begin() + 1, part.end(), [](unsigned char c) { return std::isdigit(c); })) {
            why = "\"" + t + "\" is not a SubD part (#ID/eN, #ID/fN or #ID/vN)";
            return {};
        }
        const Object* o = doc.find(id);
        const ON_SubD* s = o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) {
            why = "#" + std::to_string(id) + " is not a SubD in the model";
            return {};
        }
        const PartKind k = part[0] == 'e' ? PartKind::Edge : part[0] == 'f' ? PartKind::Face : PartKind::Vertex;
        const unsigned comp = subdNumbering(*s).idOf(k, std::atoi(part.c_str() + 1));
        if (!comp) {
            why = "#" + std::to_string(id) + " has no " + partWord(k) + " " + part.substr(1);
            return {};
        }
        out.push_back({id, subdKindOf(k), comp});
    }
    return out;
}

std::string actionTextWord(const std::string& text)
{
    if (!text.empty() && text.find_first_of(" \t") == std::string::npos && text.find('"') == std::string::npos) return text;
    std::string t = text;
    std::erase(t, '"');  // a macro word has no way to carry a quote
    return "\"" + t + "\"";
}

std::string actionIdsWord(const std::vector<ObjectId>& ids)
{
    if (ids.empty()) return "#none";
    std::string s;
    for (ObjectId id : ids) s += (s.empty() ? "#" : "+#") + std::to_string(id);
    return s;
}

std::optional<PickWord> pickWord(const std::string& word, const Prompt& p, const Document& doc)
{
    if (word.size() < 2 || word[0] != '#') return std::nullopt;
    PickWord out;
    // Card CAGE: SubD parts at a prompt collecting them (Crease, ExtrudeSubD ... before Enter): the picks become exactly
    // these ("#3/e5+#3/e9", numbered as list_edges numbers them).
    if (p.subdParts && word.find('/') != std::string::npos && word.find('@') == std::string::npos) {
        std::string why;
        auto parts = subdPartsOfWord(word, doc, why);
        if (parts.empty()) {
            out.error = why + ".";
            return out;
        }
        out.parts = std::move(parts);
        return out;
    }
    // Objects at a "select objects" prompt: the selection becomes exactly these.
    if (p.selectObjects && !p.pickPoints) {
        if (lowerOf(word) == "#none") {
            out.select = true;
            return out;
        }
        std::vector<ObjectId> ids;
        for (const std::string& t : splitPlus(word)) {
            const ObjectId id = idOf(t);
            if (!id) return std::nullopt;  // not this form: the command gets the word
            if (!doc.find(id)) {
                out.error = "There is no object " + t + ".";
                return out;
            }
            ids.push_back(id);
        }
        out.select = true;
        out.ids = std::move(ids);
        return out;
    }
    const bool curves = p.pickCurve || p.curveUnderCursor;
    const bool edges = p.pickEdges || p.pickMeshEdges, faces = p.pickFaces || p.pickMeshFaces || p.faceUnderCursor;
    if (!curves && !edges && !faces) return std::nullopt;
    const std::vector<std::string> items = splitPlus(word);
    std::vector<WordPart> refs;
    for (const std::string& t : items) {
        const auto r = partOf(t);
        if (!r) return std::nullopt;
        if (!doc.find(r->id)) {
            out.error = "There is no object #" + std::to_string(r->id) + ".";
            return out;
        }
        refs.push_back(*r);
    }
    // Card CODEGEN2: parts by their lasting names, resolved on the object as it is now (a name that is gone is refused,
    // never guessed); one part so named is picked at its middle.
    for (WordPart& r : refs) {
        if (r.name.empty()) continue;
        const Object* o = doc.find(r.id);
        std::string why;
        const std::vector<int> idx = resolveParts(doc, *o, r.kind == 'f', {PartRef(r.name)}, why);
        if (!why.empty() || idx.size() != 1) {
            out.error = std::string(r.kind == 'f' ? "face" : "edge") + " '" + r.name + "' no longer exists after the change on #" + std::to_string(r.id) +
                        (why.empty() ? std::string(".") : ": " + why + (why.back() == '.' ? "" : "."));
            return out;
        }
        r.index = idx.front();
        if (refs.size() == 1) {
            std::unique_ptr<ON_Brep> holder;
            const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
            if (!b)
                if (const auto* x = ON_Extrusion::Cast(o->geometry.get())) {
                    holder.reset(x->BrepForm());
                    b = holder.get();
                }
            if (b && r.kind == 'e' && r.index < b->m_E.Count()) r.at = b->m_E[r.index].PointAt(b->m_E[r.index].Domain().Mid());
            if (b && r.kind == 'f' && r.index < b->m_F.Count()) {
                ON_3dPoint c;
                const ON_BrepFace& f = b->m_F[r.index];
                c = f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid());
                r.at = c;
            }
        }
    }
    // A curve: "#3@x,y,z" (or "#3": a point half way along it).
    if (refs.size() == 1 && refs[0].kind == 0) {
        if (!curves) return std::nullopt;
        ON_3dPoint at = ON_3dPoint::UnsetPoint;
        if (refs[0].at) at = *refs[0].at;
        else if (const auto* c = ON_Curve::Cast(doc.find(refs[0].id)->geometry.get())) at = c->PointAt(c->Domain().Mid());
        out.input = Input::pickedCurve(refs[0].id, at);
        return out;
    }
    const char kind = refs[0].kind;
    if (!kind || std::any_of(refs.begin(), refs.end(), [&](const WordPart& r) { return r.kind != kind; })) return std::nullopt;
    if ((kind == 'e' && !edges) || (kind == 'f' && !faces)) return std::nullopt;
    // One part with its point: picked; otherwise a box of them.
    if (refs.size() == 1 && refs[0].at) {
        out.input = kind == 'e' ? Input::pickedEdge(refs[0].id, refs[0].index, *refs[0].at) : Input::pickedFace(refs[0].id, refs[0].index, *refs[0].at);
        return out;
    }
    std::vector<std::pair<std::uint64_t, int>> parts;
    for (const WordPart& r : refs) parts.emplace_back(r.id, r.index);
    out.input = kind == 'e' ? Input::pickedEdges(std::move(parts)) : Input::pickedFaces(std::move(parts));
    return out;
}

// ---------------------------------------------------------------- texts

std::string actionsMacroText(const std::vector<ActionLine>& lines)
{
    std::string s = "# Sophicfire: actions from the command history (card 71D). Run with ReadCommandFile or from the Macros panel.\n";
    for (const ActionLine& l : lines) s += l.macroLine() + "\n";
    return s;
}

namespace {
std::string pythonString(const std::string& t)
{
    std::string s = "\"";
    for (char c : t) {
        if (c == '\\' || c == '"') s += '\\';
        s += c;
    }
    return s + "\"";
}
}  // namespace

std::string actionsPythonText(const std::vector<ActionLine>& lines)
{
    std::string s =
        "# Sophicfire: actions from the command history (card 71D). Run it in the Script Editor (Python): each line runs\n"
        "# as a macro line does, waiting until it has run.\n"
        "import dnurbs\n\n";
    for (const ActionLine& l : lines) {
        if (l.note) s += "# note: " + l.text + "\n";
        else s += "dnurbs.command(" + pythonString(l.text) + ")\n";
    }
    return s;
}

std::vector<std::string> actionsFromPython(const std::string& script)
{
    std::vector<std::string> out;
    std::istringstream in(script);
    for (std::string line; std::getline(in, line);) {
        const std::string head = "dnurbs.command(\"";
        if (line.rfind(head, 0) != 0) continue;
        std::string t;
        for (size_t i = head.size(); i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size()) {
                t += line[++i];
                continue;
            }
            if (line[i] == '"') break;
            t += line[i];
        }
        out.push_back(t);
    }
    return out;
}

// ---------------------------------------------------------------- the gumball

std::vector<std::string> gumballLines(const ON_Plane& frame, const ON_Xform& xf, bool copy)
{
    const ON_3dPoint o = frame.origin;
    ON_3dPoint to = o;
    to.Transform(xf);
    // The linear part: where the frame's axes go.
    const ON_3dVector ax[3] = {frame.xaxis, frame.yaxis, frame.zaxis};
    ON_3dVector img[3];
    for (int i = 0; i < 3; ++i) {
        ON_3dPoint q = o + ax[i];
        q.Transform(xf);
        img[i] = q - to;
    }
    const double tiny = 1e-9;
    auto same = [&](const ON_3dVector& a, const ON_3dVector& b) { return (a - b).Length() < tiny; };
    const std::string copyOpt = copy ? " Copy=Yes" : "";
    // A move.
    if (same(img[0], ax[0]) && same(img[1], ax[1]) && same(img[2], ax[2])) {
        if (to.DistanceTo(o) < tiny) return {};
        if (copy) return {"Copy " + actionPointWord(o) + " " + actionPointWord(to) + " Enter"};
        return {"Move " + actionPointWord(o) + " " + actionPointWord(to)};
    }
    // A turn about the frame's origin (it stays put): the axis from the rotation's matrix.
    bool orthonormal = to.DistanceTo(o) < 1e-7;
    for (int i = 0; i < 3 && orthonormal; ++i) {
        if (std::abs(img[i].Length() - 1) > 1e-9) orthonormal = false;
        for (int j = i + 1; j < 3 && orthonormal; ++j)
            if (std::abs(img[i] * img[j]) > 1e-9) orthonormal = false;
    }
    if (orthonormal && ON_CrossProduct(img[0], img[1]) * img[2] > 0) {
        // In the frame's coordinates R[r][c] = img[c] . ax[r].
        double R[3][3];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) R[r][c] = img[c] * ax[r];
        const double cosA = std::clamp((R[0][0] + R[1][1] + R[2][2] - 1) / 2, -1.0, 1.0);
        ON_3dVector a(R[2][1] - R[1][2], R[0][2] - R[2][0], R[1][0] - R[0][1]);
        double angle = std::acos(cosA);
        if (a.Length() < 1e-12) {
            if (angle < 1e-12) return {};
            // A half turn: the axis is the column of R + I with the largest length.
            int best = 0;
            double bestLen = -1;
            ON_3dVector cols[3];
            for (int c = 0; c < 3; ++c) {
                cols[c] = ON_3dVector(R[0][c] + (c == 0), R[1][c] + (c == 1), R[2][c] + (c == 2));
                if (cols[c].Length() > bestLen) bestLen = cols[c].Length(), best = c;
            }
            a = cols[best];
        }
        a.Unitize();
        const ON_3dVector world = a.x * ax[0] + a.y * ax[1] + a.z * ax[2];
        const double degrees = angle * 180.0 / ON_PI;
        return {"Rotate3D" + copyOpt + " " + actionPointWord(o) + " " + actionPointWord(o + world) + " " + actionNumberWord(degrees) +
                (copy ? " Enter" : "")};
    }
    // A scale along the frame's axes about its origin.
    if (to.DistanceTo(o) < 1e-7) {
        double s[3];
        for (int i = 0; i < 3; ++i) {
            s[i] = img[i] * ax[i];
            if ((img[i] - s[i] * ax[i]).Length() > 1e-9) return {};
        }
        if (std::abs(s[0] - s[1]) < 1e-12 && std::abs(s[1] - s[2]) < 1e-12)
            return {"Scale" + copyOpt + " " + actionPointWord(o) + " " + actionNumberWord(s[0]) + (copy ? " Enter" : "")};
        std::vector<std::string> out;
        for (int i = 0; i < 3; ++i)
            if (std::abs(s[i] - 1) > 1e-12)
                out.push_back("Scale1D" + copyOpt + " " + actionPointWord(o) + " " + actionNumberWord(s[i]) + " " + actionPointWord(o + ax[i]) +
                              (copy ? " Enter" : ""));
        if (copy && out.size() > 1) return {};  // copies scaled twice: no single line
        return out;
    }
    return {};
}

// ---------------------------------------------------------------- the recorder

struct ActionRecorder::Run {
    std::string name;
    std::vector<std::string> words;  // the inputs' words
    std::vector<std::pair<std::string, bool>> head;  // the options typed with the name, the words given with it (number?)
    int inputs = 0;
    std::vector<ObjectId> selStart, selInRun;
    std::vector<std::string> selLines;  // the lines that select selStart, as of the start
    std::string noteWhy;  // set: the run has inputs no word can carry
    bool byAi = false;
    std::string partsStart;  // card CAGE: the SubD parts picked when it started (subdPartsWord)
    std::string partsSeen;   // and as the words so far leave them
    // Card CODEGEN2: the same in lasting words (named loops, parts by name or by place), for the steps kept after a
    // generator's run; set only when the model holds generators.
    bool lastingOn = false;
    std::string partsStartLasting;
    std::vector<std::string> lasting;  // words, with the part words lasting
    bool dragged = false;  // card 77K: a FilletEdge / ChamferEdge arrow was dragged: its size goes as an option at the next input
};

namespace {
// Card 77K: commands whose arrow drag only sets an option (FilletEdge's Radius, ChamferEdge's Distance); a drag of one of
// several arrows ("arrow N", a variable size) sets that arrow's own value, which no option holds.
bool dragSetsOption(const std::string& command, const Input& in)
{
    return (command == "FilletEdge" || command == "ChamferEdge") && in.text.rfind("arrow ", 0) != 0;
}
}  // namespace

struct ActionRecorder::Seen {
    struct Obj {
        std::string name;
        ON_Color color = ON_Color::UnsetColor;
        int layer = 0;
        std::shared_ptr<const ModifierStack> stack;
        std::shared_ptr<const ON_Geometry> geometry;
    };
    std::vector<Layer> layers;
    int current = 0;
    std::map<ObjectId, Obj> objects;
    unsigned long revision = 0;
};

ActionRecorder::ActionRecorder(Document& doc) : m_doc(doc) { resync(); }
ActionRecorder::~ActionRecorder() = default;

void ActionRecorder::clear()
{
    m_lines.clear();
    m_replaySelKnown = false;
    resync();
}

std::vector<ActionLine> ActionRecorder::lastLines(size_t n) const
{
    const size_t from = m_lines.size() > n ? m_lines.size() - n : 0;
    return {m_lines.begin() + std::ptrdiff_t(from), m_lines.end()};
}

void ActionRecorder::push(ActionLine line)
{
    line.number = ++m_number;
    m_lines.push_back(std::move(line));
    while (m_lines.size() > kMaxLines) m_lines.pop_front();
    if (m_onLine) m_onLine(m_lines.back());
}

void ActionRecorder::add(const std::string& text, const std::string& source)
{
    ActionLine l;
    l.text = text;
    l.source = source;
    l.byAi = ai();
    push(std::move(l));
}

void ActionRecorder::note(const std::string& text, const std::string& source)
{
    ActionLine l;
    l.text = text;
    l.note = true;
    l.source = source;
    l.byAi = ai();
    push(std::move(l));
}

std::vector<ObjectId> ActionRecorder::selectionNow() const
{
    // Read object by object: Document::selected() counts as the selection being read (MadeBy, batch 32C).
    std::vector<ObjectId> ids;
    for (const Object& o : m_doc.objects())
        if (m_doc.isSelected(o.id)) ids.push_back(o.id);
    return ids;
}

std::vector<std::string> ActionRecorder::selectionLines(const std::vector<ObjectId>& wantIn, bool byName) const
{
    const std::vector<ObjectId> want = sortedIds(wantIn);
    if (m_replaySelKnown && want == m_replaySel) return {};
    std::vector<std::string> out;
    if (want.empty()) return {"SelNone"};
    if (want.size() == 1) {
        // One object with a name no other has: by its id with its name (as it is now: a line that renames it comes
        // after). Card CODEGEN2: not SelName, which picks every object of that name when the replay has several; SelID
        // #n Name picks #n when it is that object, else the name only when one object has it.
        const Object* o = m_doc.find(want[0]);
        bool unique = byName && o && !o->name.empty() && o->name.find_first_of("\"") == std::string::npos;
        if (unique)
            for (const Object& other : m_doc.objects())
                if (other.id != o->id && lowerOf(other.name) == lowerOf(o->name)) unique = false;
        if (!m_replaySelKnown || !m_replaySel.empty()) out.push_back("SelNone");
        out.push_back("SelID #" + std::to_string(want[0]) + (unique ? " " + actionTextWord(o->name) : std::string()));
        return out;
    }
    // Only the ones to add when the lines so far leave a part of them selected.
    const bool grows = m_replaySelKnown && !m_replaySel.empty() && std::includes(want.begin(), want.end(), m_replaySel.begin(), m_replaySel.end());
    if (!grows) out.push_back("SelNone");
    for (ObjectId id : want)
        if (!grows || !std::binary_search(m_replaySel.begin(), m_replaySel.end(), id)) out.push_back("SelID #" + std::to_string(id));
    return out;
}

void ActionRecorder::pushSelection(const std::vector<std::string>& lines, const std::vector<ObjectId>& want, bool byAi)
{
    for (const std::string& t : lines) {
        ActionLine l;
        l.text = t;
        l.source = "selection";
        l.byAi = byAi;
        push(std::move(l));
    }
    m_replaySel = sortedIds(want);
    m_replaySelKnown = true;
}

void ActionRecorder::syncSelection(const std::vector<ObjectId>& want, bool byName)
{
    pushSelection(selectionLines(want, byName), want, ai());
}

// ---- the runner

void ActionRecorder::commandStarted(const std::string& name, const std::string& args,
                                    const std::vector<std::pair<std::string, std::string>>& held)
{
    flush();  // what the panels changed before it, first
    m_run = std::make_unique<Run>();
    m_run->name = name;
    m_run->byAi = ai();
    for (const auto& [n, v] : held) m_run->head.emplace_back(n + "=" + v, false);
    // The words given with the name (a button's option, "Layer Current"; a line typed whole). Numbers and points among
    // them count only when the command took no input after (the window's command line gives "Box 0,0,0 ..." to Box,
    // which then asks for its corner: the points it got came after, as inputs).
    std::istringstream is(args);
    for (std::string w; is >> w;) m_run->head.emplace_back(w, pointOf(w).has_value() || isNumber(w));
    m_run->selStart = sortedIds(selectionNow());
    m_run->selInRun = m_run->selStart;
    m_run->selLines = selectionLines(m_run->selStart, true);  // the names as they are before the command
    m_run->partsStart = m_run->partsSeen = subdPartsWord(m_doc);
    m_run->lastingOn = gen::any(m_doc);
    if (m_run->lastingOn && !m_run->partsStart.empty()) m_run->partsStartLasting = lastingSubDPartsWord(m_doc);
    takeActionLine();  // a line left by a command that was not recorded
}

void ActionRecorder::commandInput(const Input& in, const Prompt& prompt)
{
    if (!m_run) return;
    Run& r = *m_run;
    // Card 77K: an arrow dragged (FilletEdge, ChamferEdge) is an option change: nothing for the drag itself, and the size
    // it left (shown at the next prompt) written as Radius=… / Distance=… before the next input.
    if (in.kind == Input::Kind::Drag && dragSetsOption(r.name, in)) {
        r.dragged = true;
        return;
    }
    if (r.dragged) {
        r.dragged = false;
        for (const OptionState& o : prompt.options)
            if ((o.name == "Radius" || o.name == "Distance") && !o.value.empty()) {
                r.words.push_back(o.name + "=" + o.value);
                r.lasting.push_back(r.words.back());
                break;
            }
    }
    ++r.inputs;
    const size_t first = r.words.size();
    std::map<size_t, std::string> lastingAt;  // card CODEGEN2: words of this input with a lasting form
    // Card CAGE: SubD parts picked while the command collects them (select_parts, send_input part=, a click): the word
    // that picks them again, before the Enter that takes them.
    if (prompt.subdParts && in.kind == Input::Kind::Enter) {
        const std::string now = subdPartsWord(m_doc);
        if (now != r.partsSeen && !now.empty()) {
            if (r.lastingOn) lastingAt[r.words.size()] = lastingSubDPartsWord(m_doc);
            r.words.push_back(now);
        }
        r.partsSeen = now;
    }
    // Objects picked at a "select objects" prompt: what the command takes now.
    if (prompt.selectObjects && !prompt.pickPoints) {
        const std::vector<ObjectId> now = sortedIds(selectionNow());
        if (now != r.selInRun) {
            r.words.push_back(actionIdsWord(now));
            r.selInRun = now;
        }
    }
    switch (in.kind) {
    case Input::Kind::Point: r.words.push_back(actionPointWord(in.point)); break;
    case Input::Kind::Text:
        if (CommandRunner::optionAssignment(in.text)) r.words.push_back(in.text);
        else r.words.push_back(actionTextWord(in.text));
        break;
    case Input::Kind::Enter: r.words.push_back("Enter"); break;
    case Input::Kind::Escape: r.words.push_back("Esc"); break;
    case Input::Kind::Curve:
        if (in.object) r.words.push_back("#" + std::to_string(in.object) + "@" + actionPointWord(in.point));
        break;
    case Input::Kind::Edge:
    case Input::Kind::Face:
        if (r.lastingOn)
            if (std::string l = lastingPartWord(m_doc, in.object, in.kind == Input::Kind::Edge ? 'e' : 'f', in.part); !l.empty()) lastingAt[r.words.size()] = l;
        r.words.push_back("#" + std::to_string(in.object) + (in.kind == Input::Kind::Edge ? "/e" : "/f") + std::to_string(in.part) + "@" +
                          actionPointWord(in.point));
        break;
    case Input::Kind::Edges:
    case Input::Kind::Faces: {
        std::string w, l;
        bool allNamed = r.lastingOn;
        for (const auto& [id, part] : in.parts) {
            w += (w.empty() ? "#" : "+#") + std::to_string(id) + (in.kind == Input::Kind::Edges ? "/e" : "/f") + std::to_string(part);
            if (!allNamed) continue;
            const std::string one = lastingPartWord(m_doc, id, in.kind == Input::Kind::Edges ? 'e' : 'f', part);
            if (one.empty()) allNamed = false;
            l += (l.empty() ? "" : "+") + one;
        }
        if (allNamed && !l.empty()) lastingAt[r.words.size()] = l;
        if (!w.empty()) r.words.push_back(w);
        break;
    }
    case Input::Kind::Box: r.noteWhy = "a box dragged over curves"; break;
    case Input::Kind::Groups: r.noteWhy = "a box dragged over groups"; break;
    case Input::Kind::Stroke: r.noteWhy = "a lasso or brush stroke"; break;
    case Input::Kind::Drag: r.noteWhy = "a brush dragged in a viewport"; break;
    }
    for (size_t i = first; i < r.words.size(); ++i) {
        const auto it = lastingAt.find(i);
        r.lasting.push_back(it != lastingAt.end() ? it->second : r.words[i]);
    }
}

void ActionRecorder::commandEnded(const std::string& name, bool finished)
{
    if (!m_run) return;
    const std::unique_ptr<Run> r = std::move(m_run);
    if (finished) {
        std::string text = r->name.empty() ? name : r->name;
        for (const auto& [w, number] : r->head)
            if (!number || r->inputs == 0) text += " " + w;
        std::string lastingText = text;  // card CODEGEN2: the same line with lasting part words
        for (const std::string& w : r->words) text += " " + w;
        for (size_t i = 0; i < r->words.size(); ++i) lastingText += " " + (i < r->lasting.size() ? r->lasting[i] : r->words[i]);
        // The selection it started with, when that is not what the lines so far leave.
        const bool wasAi = r->byAi;
        auto lineOf = [&](bool note, std::string t) {
            ActionLine l;
            l.text = std::move(t);
            l.note = note;
            l.byAi = wasAi;
            l.source = "command";
            push(std::move(l));
        };
        // Card CAGE: the command's own line (its data written out whole), when it gave one.
        if (std::string own = takeActionLine(); !own.empty()) {
            text = lastingText = own;
            r->noteWhy.clear();
        }
        if (!r->noteWhy.empty()) {
            lineOf(true, r->name + " took " + r->noteWhy + ", which has no command form yet (as far as words go: " + text + ")");
            m_replaySelKnown = false;
        } else {
            pushSelection(r->selLines, r->selStart, wasAi);
            // Card CAGE: SubD parts picked before it started (Crease on edges picked with select_parts): SelID picks them
            // again first, so the line runs on the same parts.
            if (!r->partsStart.empty()) {
                ActionLine l;
                l.text = "SelID " + r->partsStart;
                l.source = "selection";
                l.byAi = wasAi;
                push(std::move(l));
            }
            lineOf(false, text);
            // Card CODEGEN (core/Generators.h): a command that changed objects a generator made is kept with that run as the
            // lines that do it again on its own (the selection it started with written out whole), so a re-run of the
            // generator runs it again after.
            if (m_seen) {
                std::vector<ObjectId> changed;
                for (const Object& o : m_doc.objects())
                    if (const auto it = m_seen->objects.find(o.id); it != m_seen->objects.end() && it->second.geometry != o.geometry) changed.push_back(o.id);
                if (!changed.empty() && gen::keptAfter(r->name)) {
                    // Card CODEGEN2: parts in lasting words (named loops, names, places), so a re-run with another
                    // topology lands them on the same parts or refuses the step, never on whatever has the old number.
                    std::vector<std::string> own{"SelNone"};
                    for (ObjectId id : r->selStart) own.push_back("SelID #" + std::to_string(id));
                    if (!r->partsStart.empty()) own.push_back("SelID " + (r->partsStartLasting.empty() ? r->partsStart : r->partsStartLasting));
                    own.push_back(lastingText);
                    gen::noteStepAfter(m_doc, r->name, changed, own);
                }
            }
        }
    }
    // What the command left selected is what its line leaves selected when it runs again (a cancelled one is not in the
    // lines: what they leave stays as it was).
    if (finished) {
        m_replaySel = sortedIds(selectionNow());
        m_replaySelKnown = r->noteWhy.empty();
    }
    resync();
}

// ---- the window's actions

void ActionRecorder::gumball(const ON_Plane& frame, const ON_Xform& xf, bool copy)
{
    const std::vector<std::string> lines = gumballLines(frame, xf, copy);
    if (lines.empty()) {
        note("a gumball drag that is no move, turn or scale along its axes (no command form)", "gumball");
        m_replaySelKnown = false;
        return;
    }
    syncSelection(selectionNow(), true);
    for (const std::string& t : lines) {
        ActionLine l;
        l.text = t;
        l.source = "gumball";
        l.byAi = ai();
        push(std::move(l));
    }
    if (copy) m_replaySelKnown = false;  // where the selection goes after a copy is the command's business
}

void ActionRecorder::windowCommand(const std::string& line)
{
    flush();
    ActionLine l;
    l.text = line;
    l.source = "menu";
    l.byAi = ai();
    push(std::move(l));
}

void ActionRecorder::beginExplicit()
{
    flush();
    ++m_held;
}

void ActionRecorder::endExplicit()
{
    if (m_held > 0) --m_held;
    if (!m_held) resync();
}

// ---- changes made outside commands

std::unique_ptr<ActionRecorder::Seen> ActionRecorder::look() const
{
    auto s = std::make_unique<Seen>();
    s->layers = m_doc.layers();
    s->current = m_doc.currentLayer();
    s->revision = m_doc.revision();
    for (const Object& o : m_doc.objects()) s->objects[o.id] = {o.name, o.color, o.layer, o.modifiers, o.geometry};
    return s;
}

void ActionRecorder::resync() { m_seen = look(); }

size_t ActionRecorder::takeBack(const Mark& m)
{
    size_t gone = 0;
    while (!m_lines.empty() && m_lines.back().number > m.number) m_lines.pop_back(), ++gone;
    if (m_number > m.number) m_number = m.number;
    m_replaySel = m.sel;
    m_replaySelKnown = m.selKnown;
    resync();
    return gone;
}

void ActionRecorder::stackLines(ObjectId id, const ModifierStack* before, const ModifierStack* after, std::vector<std::string>& out) const
{
    const std::string edit = "EditModifiers ";
    if (!after) {
        if (before && !before->layers.empty()) out.push_back("CollapseModifiers Enter");
        return;
    }
    const std::vector<Modifier> none;
    const std::vector<Modifier>& was = before ? before->layers : none;
    auto find = [](const std::vector<Modifier>& v, const std::string& lid) -> const Modifier* {
        for (const Modifier& m : v)
            if (m.id == lid) return &m;
        return nullptr;
    };
    // A collapse: the first layers gone and the base changed.
    size_t gonePrefix = 0;
    while (gonePrefix < was.size() && !find(after->layers, was[gonePrefix].id)) ++gonePrefix;
    const bool baseChanged = before && before->base != after->base;
    std::vector<std::string> working;  // the layers' ids as the lines so far leave them
    size_t from = 0;
    if (gonePrefix > 0 && baseChanged) {
        out.push_back("CollapseModifiers Layer=" + was[gonePrefix - 1].id + " Enter");
        from = gonePrefix;
    }
    for (size_t i = from; i < was.size(); ++i) {
        if (!find(after->layers, was[i].id)) out.push_back(edit + "Layer=" + was[i].id + " Remove=Yes");
        else working.push_back(was[i].id);
    }
    // Layers added: AddModifier with the type (its other values suit the object, as the panel's Add gives them); values
    // set after are changes below.
    for (const Modifier& m : after->layers)
        if (!find(was, m.id)) {
            out.push_back("AddModifier Type=" + std::string(modifierKindName(m.kind)));
            working.push_back(m.id);
        }
    // Order.
    for (size_t i = 0; i < after->layers.size() && i < working.size(); ++i) {
        if (working[i] == after->layers[i].id) continue;
        const auto it = std::find(working.begin(), working.end(), after->layers[i].id);
        if (it == working.end()) continue;
        const std::string moved = *it;
        working.erase(it);
        working.insert(working.begin() + std::ptrdiff_t(i), moved);
        out.push_back(edit + "Layer=" + moved + " Move=" + std::to_string(i));
    }
    // Values and switches. A layer just added is compared with what AddModifier gives it on this object.
    for (const Modifier& m : after->layers) {
        const Modifier* old = find(was, m.id);
        std::optional<Modifier> fresh;
        if (!old) {
            std::shared_ptr<const ON_Geometry> input;  // what the layer works on: the object as it was (its result)
            if (m_seen)
                if (const auto it = m_seen->objects.find(id); it != m_seen->objects.end()) input = it->second.geometry;
            if (!input) continue;
            fresh = defaultModifier(m.kind, *input, ON_Plane::World_xy);
            old = &*fresh;
        }
        std::string words;
        for (const ModParam& p : m.params) {
            const ModParam* q = old->param(p.name);
            if (q && *q == p) continue;
            if (const auto w = paramWord(p)) words += " " + p.name + "=" + *w;
        }
        if (old->enabled != m.enabled) words += std::string(" On=") + (m.enabled ? "Yes" : "No");
        if (!words.empty()) out.push_back(edit + "Layer=" + m.id + words);
    }
    if ((before ? before->editingBase : false) != after->editingBase)
        out.push_back(edit + "Base=" + (after->editingBase ? "Yes" : "No"));
}

void ActionRecorder::flush()
{
    if (m_held || m_run || !m_seen) return;
    // Nothing changed (a selection is no change; the current layer and the layer table are looked at anyway: not every
    // change of them is an undo step).
    const bool changed = m_doc.revision() != m_seen->revision;
    if (!changed && m_doc.currentLayer() == m_seen->current && m_doc.layers() == m_seen->layers) return;
    const std::unique_ptr<Seen> now = look();
    const Seen& was = *m_seen;
    const bool byAi = ai();
    auto emit = [&](const std::string& text, const std::string& source, bool isNote = false) {
        ActionLine l;
        l.text = text;
        l.note = isNote;
        l.source = source;
        l.byAi = byAi;
        push(std::move(l));
    };
    int count = 0;
    // ---- layers
    const auto& L0 = was.layers;
    const auto& L1 = now->layers;
    // Which old layer is which new one: the same table size keeps them in place (renamed, recoloured ...); otherwise by
    // name (a delete moves the later ones up, a new one comes at the end).
    std::vector<int> map(L0.size(), -1);  // old index -> new index
    std::vector<bool> taken(L1.size(), false);
    for (size_t i = 0; i < L0.size(); ++i) {
        int j = -1;
        if (L0.size() == L1.size()) j = int(i);
        else
            for (size_t k = 0; k < L1.size() && j < 0; ++k)
                if (!taken[k] && L1[k].name == L0[i].name) j = int(k);
        if (j >= 0) taken[size_t(j)] = true;
        map[i] = j;
    }
    // The full name a layer had (from the old table).
    auto oldFull = [&](int i) {
        std::string n;
        for (int k = i; k >= 0 && k < int(L0.size()); k = L0[size_t(k)].parent) n = n.empty() ? L0[size_t(k)].name : L0[size_t(k)].name + "::" + n;
        return actionTextWord(n);
    };
    for (size_t i = 0; i < L0.size(); ++i)
        if (map[i] < 0) emit("-Layer Delete " + oldFull(int(i)) + " Enter", "layers"), ++count;
    std::vector<bool> isOld(L1.size(), false);
    for (size_t i = 0; i < L0.size(); ++i)
        if (map[i] >= 0) isOld[size_t(map[i])] = true;
    for (size_t i = 0; i < L0.size(); ++i) {
        if (map[i] < 0) continue;
        const Layer& a = L0[i];
        const Layer& b = L1[size_t(map[i])];
        const int j = map[i];
        if (a.name != b.name) emit("-Layer Rename " + oldFull(int(i)) + " " + actionTextWord(b.name) + " Enter", "layers"), ++count;
        if (a.color != b.color) emit("-Layer Color " + layerWord(m_doc, j) + " " + hexColour(b.color) + " Enter", "layers"), ++count;
        if (a.visible != b.visible) emit(std::string("-Layer ") + (b.visible ? "On " : "Off ") + layerWord(m_doc, j) + " Enter", "layers"), ++count;
        if (a.locked != b.locked) emit(std::string("-Layer ") + (b.locked ? "Lock " : "Unlock ") + layerWord(m_doc, j) + " Enter", "layers"), ++count;
        if (a.linetype != b.linetype || a.printWidth != b.printWidth || a.printColor != b.printColor || a.parent != b.parent)
            emit("layer " + layerFullName(m_doc, j) + ": its linetype, print width, print colour or parent changed in the Layers panel", "layers", true), ++count;
    }
    for (size_t j = 0; j < L1.size(); ++j) {
        if (isOld[j]) continue;
        const Layer& b = L1[j];
        if (b.parent >= 0) {
            emit("new sublayer " + layerFullName(m_doc, int(j)) + " (NewSublayer makes one under the layer picked in the Layers panel)", "layers", true), ++count;
            continue;
        }
        emit("-Layer New " + actionTextWord(b.name) + " " + hexColour(b.color) + " Enter", "layers"), ++count;
        if (!b.visible) emit("-Layer Off " + layerWord(m_doc, int(j)) + " Enter", "layers"), ++count;
        if (b.locked) emit("-Layer Lock " + layerWord(m_doc, int(j)) + " Enter", "layers"), ++count;
    }
    if (now->current >= 0 && now->current < int(L1.size())) {
        const int wasCurrent = was.current >= 0 && was.current < int(map.size()) ? map[size_t(was.current)] : -1;
        if (wasCurrent != now->current) emit("-Layer Current " + layerWord(m_doc, now->current) + " Enter", "layers"), ++count;
    }
    // ---- objects: grouped by what changed, each group selected first
    std::map<std::string, std::vector<ObjectId>> changes;  // line -> objects
    std::vector<ObjectId> made;
    std::vector<std::pair<ObjectId, std::vector<std::string>>> stacks;
    for (const auto& [id, b] : now->objects) {
        const auto it = was.objects.find(id);
        if (it == was.objects.end()) {  // made outside a command (run_code, a node bake ...): below
            made.push_back(id);
            continue;
        }
        const Seen::Obj& a = it->second;
        if (a.name != b.name) changes["SetObjectName " + actionTextWord(b.name)].push_back(id);
        if (a.color != b.color) changes["SetObjectColor " + (b.color == ON_Color::UnsetColor ? std::string("ByLayer") : hexColour(b.color))].push_back(id);
        if (a.layer != b.layer && b.layer >= 0 && b.layer < int(L1.size())) changes["ChangeLayer " + layerWord(m_doc, b.layer)].push_back(id);
        if (a.stack != b.stack) {
            std::vector<std::string> lines;
            stackLines(id, a.stack.get(), b.stack.get(), lines);
            if (!lines.empty()) stacks.emplace_back(id, std::move(lines));
        }
    }
    for (const auto& [line, ids] : changes) {
        syncSelection(ids, false);  // not by name: the name may be what changed
        emit(line, "properties");
        ++count;
    }
    for (const auto& [id, lines] : stacks) {
        syncSelection({id}, false);
        for (const std::string& l : lines) emit(l, "modifiers"), ++count;
    }
    // Card CAGE: a mesh or SubD made from data outside a command (run_code's dn.mesh, a SubD from its points): written
    // out whole as MeshFromData, which makes it again. Other new objects fall to the step's note.
    bool unwritten = false;
    for (ObjectId id : made) {
        const Object* o = m_doc.find(id);
        const std::string line = o && o->geometry ? meshFromDataLine(*o->geometry) : std::string();
        if (line.empty()) {
            unwritten = true;
            continue;
        }
        emit(line, "edit");
        ++count;
        if (!o->name.empty()) emit("SetObjectName " + actionTextWord(o->name), "properties"), ++count;
        m_replaySel = {id};  // MeshFromData leaves what it made selected
        m_replaySelKnown = true;
    }
    // A change none of these covers (control points dragged, a node graph baked, ...): its undo step's name.
    if ((!count || unwritten) && changed) {
        const std::string step = m_doc.undoName();
        emit((step.empty() ? std::string("a change") : step) + " (done by hand; no command form yet)", "edit", true);
        m_replaySelKnown = false;
    }
    m_seen = look();
}

}  // namespace dn

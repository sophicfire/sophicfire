// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50D: doors and windows said the way an architect says them, turned into placements (PlacementIntent.h).
// The answers are English, for the AI client.
#include "core/arch/PlacementIntent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <set>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/Meshing.h"
#include "core/Units.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/ComponentType.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementModel.h"

namespace dn::place::say {

namespace A = dn::arch;
namespace comp = dn::component;
using detail::HostView;
using detail::Piece;
using json::Value;

namespace {

std::string lowerAscii(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A type's name as compared: any case, _ as a space ("Window_A" typed for "Window A").
std::string nameKey(std::string s)
{
    s = lowerAscii(s);
    for (char& c : s)
        if (c == '_') c = ' ';
    return s;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

// ---- reading words ---------------------------------------------------------------------------------------------------

// 一 .. 九十九 (and arabic digits).
std::optional<int> cnNumber(const std::string& s)
{
    if (s.empty()) return std::nullopt;
    if (std::isdigit(static_cast<unsigned char>(s[0]))) return std::atoi(s.c_str());
    static const std::vector<std::pair<std::string, int>> digits = {{"零", 0}, {"一", 1}, {"二", 2}, {"两", 2}, {"三", 3}, {"四", 4}, {"五", 5},
                                                                    {"六", 6}, {"七", 7}, {"八", 8}, {"九", 9}};
    int total = 0, cur = -1;
    bool any = false;
    for (size_t i = 0; i < s.size();) {
        if (s.compare(i, 3, "十") == 0) {
            total += (cur < 0 ? 1 : cur) * 10;
            cur = -1;
            i += 3;
            any = true;
            continue;
        }
        bool hit = false;
        for (const auto& [d, v] : digits)
            if (s.compare(i, d.size(), d) == 0) {
                cur = v;
                i += d.size();
                hit = any = true;
                break;
            }
        if (!hit) return std::nullopt;
    }
    if (!any) return std::nullopt;
    return total + (cur < 0 ? 0 : cur);
}

std::optional<int> englishNumber(const std::string& w)
{
    static const std::map<std::string, int> m = {{"a", 1},     {"an", 1},    {"one", 1},  {"single", 1}, {"two", 2},    {"pair", 2},
                                                 {"three", 3}, {"four", 4},  {"five", 5}, {"six", 6},    {"seven", 7},  {"eight", 8},
                                                 {"nine", 9},  {"ten", 10},  {"eleven", 11}, {"twelve", 12}};
    if (!w.empty() && std::isdigit(static_cast<unsigned char>(w[0]))) return std::atoi(w.c_str());
    if (auto it = m.find(w); it != m.end()) return it->second;
    return std::nullopt;
}

const std::string kNum = R"((\d+(?:\.\d+)?))";
const std::string kUnit = R"(\s*(毫米|厘米|米|mm|millimet(?:er|re)s?|cm|centimet(?:er|re)s?|met(?:er|re)s?|m(?![a-z]))?)";
const std::string kCn = "(\\d+|(?:零|一|二|两|三|四|五|六|七|八|九|十)+)";
const std::string kSideCn = "(东南|东北|西南|西北|东|南|西|北)";

// A number and its unit, in model units; `notes` says how a bare number was read.
double lengthOf(const std::string& n, const std::string& unit, double perMm, std::vector<std::string>& notes)
{
    const double v = std::atof(n.c_str());
    const std::string u = lowerAscii(unit);
    if (u == "毫米" || u == "mm" || u.rfind("millimet", 0) == 0) return v * perMm;
    if (u == "厘米" || u == "cm" || u.rfind("centimet", 0) == 0) return v * 10 * perMm;
    if (u == "米" || u == "m" || u.rfind("met", 0) == 0) return v * 1000 * perMm;
    // No unit: the model's, but a small number in a millimetre model is metres ("1.2 from the left corner").
    if (std::abs(perMm - 1) < 1e-9 && v > 0 && v < 50) {
        notes.push_back(n + " has no unit: read as metres (" + num(v * 1000) + " mm)");
        return v * 1000;
    }
    return v;
}

std::string sideOfWords(const std::string& w)
{
    static const std::map<std::string, std::string> m = {
        {"north", "N"}, {"south", "S"}, {"east", "E"}, {"west", "W"}, {"n", "N"}, {"s", "S"}, {"e", "E"}, {"w", "W"},
        {"ne", "NE"},   {"nw", "NW"},   {"se", "SE"},  {"sw", "SW"},  {"东", "E"}, {"南", "S"}, {"西", "W"}, {"北", "N"},
        {"东南", "SE"}, {"东北", "NE"}, {"西南", "SW"}, {"西北", "NW"}};
    if (auto it = m.find(w); it != m.end()) return it->second;
    return {};
}

}  // namespace

Phrase parse(const Document* doc, const std::string& text, double perMm)
{
    Phrase p;
    std::string t = lowerAscii(text);
    std::smatch m;
    auto find = [&](const std::string& re) { return std::regex_search(t, m, std::regex(re)); };
    auto blank = [&]() {  // the matched words taken out, so a later pattern does not read them again
        t.replace(size_t(m.position(0)), size_t(m.length(0)), std::string(size_t(m.length(0)), ' '));
    };
    auto len = [&](int g) { return lengthOf(m.str(size_t(g)), m.str(size_t(g + 1)), perMm, p.notes); };

    // Sizes first ("1200 x 2400", sill, width, height), so their numbers are not read as a distance or a spacing.
    if (find(kNum + kUnit + R"(\s*(?:x|×|\*|by)\s*)" + kNum + kUnit)) {
        p.width = len(1), p.height = len(3);
        p.read.push_back("size " + num(*p.width) + " x " + num(*p.height));
        blank();
    }
    if (find(R"((?:storey|story|floor)[- ]height\s*(?:of|=|:|is)?\s*)" + kNum + kUnit) || find("层高\\s*(?:为|是)?\\s*" + kNum + kUnit)) {
        p.storeyHeight = len(1);
        p.read.push_back("storey height " + num(*p.storeyHeight));
        blank();
    }
    if (find(R"(sill\s*(?:height)?\s*(?:of|at|=|:)?\s*)" + kNum + kUnit) || find("窗台\\s*(?:高度|高)?\\s*" + kNum + kUnit)) {
        p.sill = len(1);
        p.read.push_back("sill " + num(*p.sill));
        blank();
    }
    if (find(kNum + kUnit + R"(\s*(?:wide|in width)\b)") || find(R"(\bwidth\s*(?:of|=|:)?\s*)" + kNum + kUnit) || find("宽\\s*(?:度)?\\s*" + kNum + kUnit)) {
        p.width = len(1);
        p.read.push_back("width " + num(*p.width));
        blank();
    }
    if (find(kNum + kUnit + R"(\s*(?:high|tall|in height)\b)") || find(R"(\bheight\s*(?:of|=|:)?\s*)" + kNum + kUnit) || find("高\\s*(?:度)?\\s*" + kNum + kUnit)) {
        p.height = len(1);
        p.read.push_back("height " + num(*p.height));
        blank();
    }

    // Spacing: "every 3.6 m", "3.6 m apart", 每 3.6 米, 间距 3.6 米.
    if (find(R"(\bevery\s+)" + kNum + kUnit) || find(kNum + kUnit + R"(\s*(?:apart|centres|centers|on cent(?:re|er)s?|intervals)\b)") ||
        find(R"(\bspacing\s*(?:of|=|:)?\s*)" + kNum + kUnit) || find("每\\s*(?:隔)?\\s*" + kNum + kUnit) || find("间距\\s*" + kNum + kUnit)) {
        p.spacing = len(1);
        p.read.push_back("spacing " + num(*p.spacing));
        blank();
    }

    // The distance from a corner: "1.2 m from the left corner", 离左角 1.2 米, 左角起 1.2 米.
    if (find(kNum + kUnit + R"(\s*(?:in\s+|away\s+)?from\s+the\s+(left|right))")) {
        p.fromCorner = len(1);
        p.fromRight = m.str(3) == "right";
        blank();
    } else if (find("(?:离|距离|距|从)\\s*(左|右)\\s*(?:边角|墙角|角|端|边|侧)?\\s*(?:起)?\\s*(?:量)?\\s*" + kNum + kUnit) ||
               find("(左|右)\\s*(?:边角|墙角|角|端|边)\\s*起\\s*" + kNum + kUnit)) {
        p.fromCorner = len(2);
        p.fromRight = m.str(1) == "右";
        blank();
    }
    if (p.fromCorner) p.read.push_back(num(*p.fromCorner) + " from the " + (p.fromRight ? "right" : "left") + " corner (to the near edge)");

    // The storey.
    static const std::map<std::string, int> ordinals = {{"ground", 1}, {"first", 1},  {"second", 2}, {"third", 3},   {"fourth", 4},
                                                         {"fifth", 5},  {"sixth", 6},  {"seventh", 7}, {"eighth", 8}, {"ninth", 9},
                                                         {"tenth", 10}, {"eleventh", 11}, {"twelfth", 12}};
    if (find(R"(\btop\s+(?:floor|storey|story)\b)") || find("顶层")) {
        p.top = true;
        p.read.push_back("the top storey");
        blank();
    } else if (find(R"(\b(\d+)\s*(?:st|nd|rd|th)?\s*(?:floor|storey|story)\b)") || find(R"(\b(?:floor|storey|story|level)\s*(\d+)\b)") ||
               find(R"(\b(\d+)f\b)")) {
        p.storey = std::atoi(m.str(1).c_str());
        blank();
    } else if (find(R"(\b(ground|first|second|third|fourth|fifth|sixth|seventh|eighth|ninth|tenth|eleventh|twelfth)\s+(?:floor|storey|story)\b)")) {
        p.storey = ordinals.at(m.str(1));
        if (m.str(1) == "first") p.notes.push_back("\"first floor\" read as the ground floor (storey 1); say storey=2 for the one above it");
        blank();
    } else if (find("(?:首层|底层|地面层|一楼)")) {
        p.storey = 1;
        blank();
    } else if (find("(?:第)?\\s*" + kCn + "\\s*(?:层|楼)(?!顶|面|梯)")) {
        p.storey = cnNumber(m.str(1));
        blank();
    }
    if (p.storey) p.read.push_back("storey " + std::to_string(*p.storey));

    // The side.
    if (find(R"(\b(north|south)[- ]?(east|west)\b)")) {
        p.side = sideOfWords(m.str(1)) + sideOfWords(m.str(2));
    } else if (find(R"(\b(north|south|east|west)(?:ern)?\b)")) {
        p.side = sideOfWords(m.str(1));
    } else if (find(R"(\b(n|s|e|w|ne|nw|se|sw)\s+(?:facade|side|elevation|face|wall|slope)\b)")) {
        p.side = sideOfWords(m.str(1));
    } else if (find(kSideCn + "\\s*(?:立面|面|侧|墙|边|向|坡)") || find("朝\\s*" + kSideCn)) {
        p.side = sideOfWords(m.str(1));
    }
    if (!p.side.empty()) p.read.push_back("side " + p.side);

    // What it is.
    p.roof = find(R"(\broof|sky\s*lights?|roof\s*lights?)") || find("(?:天窗|屋顶|屋面|楼顶)");
    p.fullHeight = find(R"(full[- ]height|floor[- ]to[- ](?:ceiling|lintel)|french\s+windows?)") || find("落地");
    p.door = find(R"(\bdoors?\b)") || find("门");
    p.window = find(R"(windows?|sky\s*lights?)") || find("窗");
    p.curved = find(R"(\bcurv|\bround\b|\barc\b|\bbent\b)") || find("(?:弧|曲)");
    if (p.roof) p.read.push_back("on the roof (in plan)");
    if (p.fullHeight) p.read.push_back("full height");
    if (p.curved) p.read.push_back("the curved part");

    // How many: "two skylights", "three windows", 两个天窗, 三扇窗.
    if (find(R"(\b(\d+|a|an|one|single|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve|pair)\s+(?:of\s+)?(?:[a-z-]+\s+){0,2}(?:sky\s*lights?|roof\s*lights?|windows?|doors?|openings?)\b)")) {
        if (auto n = englishNumber(m.str(1))) p.count = *n;
    } else if (find(kCn + "\\s*(?:个|扇|樘|道|处)(?:.{0,48}?)(?:天窗|窗|门|洞)")) {
        p.count = cnNumber(m.str(1));
    }
    if (p.count && *p.count == 1 && p.spacing) p.count.reset();  // "one every 3.6 m"
    if (p.count && *p.count > 1) p.read.push_back(std::to_string(*p.count) + " of them");

    // Which type: one named by its id or alias, a tag ("window A"), or the words.
    {
        std::regex word(R"([a-z][a-z0-9]*(?:-[a-z0-9]+)+)");
        for (auto it = std::sregex_iterator(t.begin(), t.end(), word); it != std::sregex_iterator(); ++it)
            if (const std::string id = comp::typeIdFor(doc, it->str()); !id.empty() && (!doc || placeable(*doc, id))) {
                p.named = id;
                break;
            }
        if (p.named.empty()) {
            size_t best = 0;
            for (const std::string& id : comp::allIds(doc))
                if (comp::TypePtr ty = comp::find(doc, id); ty && (!doc || placeable(*doc, id)))  // not a ridge skylight's "天窗"
                    for (const std::string& al : ty->aliases) {
                        const bool wide = !al.empty() && static_cast<unsigned char>(al[0]) >= 128;
                        if (al.size() >= (wide ? 6u : 4u) && al.size() > best && t.find(lowerAscii(al)) != std::string::npos) best = al.size(), p.named = id;
                    }
        }
        std::smatch tm;
        const std::string& o = text;  // the tag keeps its case
        if (std::regex_search(o, tm, std::regex(R"((?:window|door|Window|Door|WINDOW|DOOR)\s+(?:type\s+)?([A-Z][0-9]?)\b)")) ||
            std::regex_search(o, tm, std::regex(R"(\b[Tt]ype\s+([A-Za-z0-9]{1,3})\b)")) ||
            std::regex_search(o, tm, std::regex("(?:窗|门)\\s*([A-Za-z][0-9]?)(?![A-Za-z])")) ||
            std::regex_search(o, tm, std::regex("([A-Za-z][0-9]?)\\s*型")))
            p.tag = tm.str(1);
        if (!p.named.empty()) p.read.push_back("type " + p.named);
        else if (!p.tag.empty()) p.read.push_back("type tagged " + p.tag);
        if (find(R"(\bribbon\b)") || find("(?:带形窗|条形窗|带窗)")) p.typeWord = "facade-ribbon";
        else if (find(R"(\bcurtain)") || find("幕墙")) p.typeWord = "facade-curtain";
        else if (find(R"(\bshop\s*fronts?\b|\bstore\s*fronts?\b)") || find("(?:店面|橱窗)")) p.typeWord = "facade-shopfront";
        else if (find(R"(\bpunched\b)")) p.typeWord = "facade-punched";
        else if (p.fullHeight) p.typeWord = "facade-french";
        else if (p.door && !p.window) p.typeWord = "arch-door";
    }
    return p;
}

// ---- placing ---------------------------------------------------------------------------------------------------------
namespace {

const std::vector<std::string> kArgs = {"say",   "host", "component", "placement", "storey", "level", "storey_height", "side", "corner",
                                        "from_corner", "from", "measure", "spacing", "count", "s", "z", "sill", "x", "y", "at", "width",
                                        "height", "panel", "depth", "piece", "params"};

struct Ask {
    std::string text;
};

std::string label(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return "#" + std::to_string(id);
    return "#" + std::to_string(id) + (o->name.empty() ? std::string() : " \"" + o->name + "\"");
}

bool hostable(const Object& o)
{
    if (!o.geometry || A::isArch(o) || isPlaced(o)) return false;
    if (o.name.rfind("Room ", 0) == 0) return false;
    if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) return b->IsSolid();
    if (const ON_Extrusion* e = ON_Extrusion::Cast(o.geometry.get())) return e->IsSolid();
    return false;
}

std::string boxText(const ON_BoundingBox& b)
{
    return num(b.m_max.x - b.m_min.x) + " x " + num(b.m_max.y - b.m_min.y) + " x " + num(b.m_max.z - b.m_min.z) + " at (" + num(b.m_min.x) + ", " +
           num(b.m_min.y) + ", " + num(b.m_min.z) + ")";
}

struct LevelRow {
    ObjectId id = 0;
    std::string key, name;
    double z = 0;
};

std::vector<LevelRow> levels(const Document& doc)
{
    std::vector<LevelRow> out;
    for (const Object& o : doc.objects()) {
        if (A::kindOf(o) != A::Kind::Level) continue;
        const auto d = A::dataOf(o);
        if (!d) continue;
        LevelRow r;
        r.id = o.id, r.key = A::key(o.uuid), r.name = o.name;
        r.z = d->params.num("elevation", d->pts.empty() ? 0 : d->pts[0].z);
        out.push_back(r);
    }
    std::sort(out.begin(), out.end(), [](const LevelRow& a, const LevelRow& b) { return a.z < b.z; });
    return out;
}

// A run of a section piece between two corners (the whole piece when it has none).
struct Run {
    int piece = 0, k = -1;   // k: index into the piece's kinks of its start (-1: a piece with no corners)
    int corner = 0;          // the corner number Placement::corner counts (from the one nearest the south-west)
    double start = 0, len = 0;  // along the piece
    ON_2dVector normal;      // outward, at its middle
    std::string facing;
    bool curved = false;
    ON_3dPoint a, b;
};

std::vector<Run> runsOf(const std::vector<Piece>& ps, double tol)
{
    std::vector<Run> out;
    for (size_t pi = 0; pi < ps.size(); ++pi) {
        const Piece& p = ps[pi];
        if (p.len <= 0) continue;
        const int nk = int(p.kinks.size());
        size_t i0 = 0;
        for (size_t k = 0; k < p.kinks.size(); ++k) {
            const ON_3dPoint &q = p.pts[size_t(p.kinks[k])], &r = p.pts[size_t(p.kinks[i0])];
            if (q.x + q.y < r.x + r.y - tol) i0 = k;
        }
        auto add = [&](int k, double s0, double l) {
            Run r;
            r.piece = int(pi), r.k = k, r.start = s0, r.len = l;
            r.corner = k < 0 ? 0 : ((k - int(i0)) % nk + nk) % nk;
            const ON_3dVector tm = p.tangentAt(s0 + l / 2);
            r.normal = ON_2dVector(tm.y, -tm.x);
            r.facing = A::compass8(r.normal);
            const ON_3dVector t0 = p.tangentAt(s0 + std::min(l / 2, std::max(tol * 10, l * 0.02)));
            const ON_3dVector t1 = p.tangentAt(s0 + l - std::min(l / 2, std::max(tol * 10, l * 0.02)));
            r.curved = std::acos(std::clamp(t0 * t1, -1.0, 1.0)) > 10 * ON_PI / 180;
            r.a = p.pointAt(s0), r.b = p.pointAt(s0 + l);
            out.push_back(r);
        };
        if (nk == 0 || !p.closed) {
            add(-1, 0, p.len);
            continue;
        }
        for (int k = 0; k < nk; ++k) {
            const double s0 = p.at[size_t(p.kinks[size_t(k)])];
            double s1 = p.at[size_t(p.kinks[size_t((k + 1) % nk)])];
            if (s1 <= s0) s1 += p.len;
            add(k, s0, s1 - s0);
        }
    }
    return out;
}

std::string runText(const Run& r)
{
    if (r.k < 0)  // a section with no corners (a round tower): no one way it faces
        return "corner=0" + (r.piece ? " piece=" + std::to_string(r.piece) : std::string()) + ": a section with no corners, " + num(r.len) +
               " round, S from (" + num(r.a.x) + ", " + num(r.a.y) + ")";
    return "corner=" + std::to_string(r.corner) + (r.piece ? " piece=" + std::to_string(r.piece) : std::string()) + ": " + (r.curved ? "curved, " : "") +
           "facing " + r.facing + ", " + num(r.len) + " long, from (" + num(r.a.x) + ", " + num(r.a.y) + ") to (" + num(r.b.x) + ", " + num(r.b.y) + ")";
}

// The type: the argument, a tag, a name in the words, the words; refused with the candidates when it is not clear.
std::string typeFor(const Document& doc, const Value& args, const Phrase& p, bool roof, std::vector<std::string>& notes)
{
    auto kinds = [&](const comp::Type& t) { return t.kind == "window" || t.kind == "door" || t.kind == "opening" || placeable(doc, t.id); };
    std::vector<std::string> ids = comp::allIds(&doc);
    if (const Value* c = args.get("component"); c && c->isString() && !c->s.empty()) {
        if (comp::find(&doc, c->s)) return c->s;
        if (std::string id = comp::typeIdFor(&doc, c->s); !id.empty()) return id;
        // By its name ("Window A"), any case.
        std::vector<std::string> hits;
        for (const std::string& id : ids)
            if (comp::TypePtr t = comp::find(&doc, id); t && (nameKey(t->name) == nameKey(c->s) || t->nameZh == c->s)) hits.push_back(id);
        if (hits.size() == 1) return hits[0];
        std::string why;
        comp::find(&doc, c->s, &why);
        throw Ask{"component=" + c->s + ": " + why + (hits.size() > 1 ? " (named so: " + [&] {
                                                         std::string s;
                                                         for (const auto& h : hits) s += (s.empty() ? "" : ", ") + h;
                                                         return s;
                                                     }() + ")"
                                                                       : std::string())};
    }
    if (!p.named.empty()) return p.named;
    if (!p.tag.empty()) {
        // A type tagged so: its id ends "-a", its name ends " A", or its name is "A".
        const std::string tg = lowerAscii(p.tag);
        std::vector<std::string> hits;
        for (const std::string& id : ids) {
            comp::TypePtr t = comp::find(&doc, id);
            if (!t || !kinds(*t)) continue;
            const std::string n = lowerAscii(t->name), i = lowerAscii(id);
            auto ends = [](const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; };
            if (ends(i, "-" + tg) || ends(n, " " + tg) || ends(n, "_" + tg) || n == tg || ends(t->nameZh, p.tag) || ends(t->nameZh, " " + p.tag)) hits.push_back(id);
        }
        // Words that say the kind narrow it (a door A and a window A).
        if (hits.size() > 1) {
            std::vector<std::string> kept;
            for (const auto& id : hits)
                if (comp::TypePtr t = comp::find(&doc, id); t && ((p.door && !p.window) ? t->kind == "door" : t->kind != "door")) kept.push_back(id);
            if (!kept.empty()) hits = kept;
        }
        if (hits.size() == 1) return hits[0];
        std::string list, mine;
        for (const auto& id : hits) list += (list.empty() ? "" : "; ") + id;
        for (const std::string& id : comp::documentIds(doc))
            if (comp::TypePtr t = comp::find(&doc, id); t && kinds(*t)) mine += (mine.empty() ? "" : "; ") + id + " (" + t->name + ")";
        if (hits.size() > 1) throw Ask{"which type is " + p.tag + "? Several are: " + list + ". Say component=ID."};
        throw Ask{"no component type is called " + p.tag + ". This document's own door and window types: " + (mine.empty() ? std::string("none") : mine) +
                  ". Make one (ComponentType Duplicate=facade-french As=window-" + tg + " Name=Window_" + p.tag +
                  "), or say component=ID (describe_component lists the library)."};
    }
    if (!p.typeWord.empty()) {
        if (p.typeWord == "facade-french") notes.push_back("\"full height\" read as the French window type facade-french (say component= for another)");
        return p.typeWord;
    }
    if (roof) return "arch-window";
    return comp::defaultArchType(p.door && !p.window);
}

bool sizeArg(const Value& args, const char* k, std::optional<double> fallback, double& out)
{
    if (const Value* v = args.get(k); v && v->isNumber()) {
        out = v->n;
        return true;
    }
    if (fallback) {
        out = *fallback;
        return true;
    }
    return false;
}

}  // namespace

const std::vector<std::string>& argumentNames() { return kArgs; }

void run(Document& doc, const Value& argsIn, arch::intent::Answer& a)
{
    const Value args = argsIn.isObject() ? argsIn : Value::object();
    const double perMm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    const double mm = perMm;
    try {
        Phrase p = parse(&doc, args.str("say"), perMm);
        // The arguments win over the words.
        if (const Value* v = args.get("storey"); v && v->isNumber()) p.storey = int(v->n), p.top = false;
        if (const Value* v = args.get("storey"); v && v->isString() && lowerAscii(v->s) == "top") p.top = true, p.storey.reset();
        if (const Value* v = args.get("level"); v && v->isNumber()) p.storey = int(v->n), p.top = false;
        if (const Value* v = args.get("side"); v && v->isString()) p.side = v->s;
        if (const Value* v = args.get("from_corner"); v && v->isNumber()) p.fromCorner = v->n;
        if (const Value* v = args.get("from"); v && v->isString()) p.fromRight = lowerAscii(v->s) == "right";
        if (const Value* v = args.get("spacing"); v && v->isNumber()) p.spacing = v->n;
        if (const Value* v = args.get("count"); v && v->isNumber()) p.count = int(v->n);
        if (const Value* v = args.get("sill"); v && v->isNumber()) p.sill = v->n;
        const std::string placement = lowerAscii(args.str("placement"));
        if (placement == "plan" || placement == "roof") p.roof = true;
        if (placement == "facade") p.roof = false;
        const bool measureMiddle = lowerAscii(args.str("measure")) == "middle";

        // ---- the host
        ObjectId host = 0;
        if (const Value* h = args.get("host"); h && !h->isNull()) {
            std::string why;
            host = arch::intent::resolve(doc, *h, &why);
            if (!host) throw Ask{"host: " + why};
        } else {
            std::vector<ObjectId> sel, all;
            for (ObjectId id : doc.selected())
                if (const Object* o = doc.find(id); o && hostable(*o)) sel.push_back(id);
            for (const Object& o : doc.objects())
                if (hostable(o)) all.push_back(o.id);
            const std::vector<ObjectId>& pool = sel.empty() ? all : sel;
            if (pool.size() == 1) {
                host = pool[0];
                a.notes.push_back("host: " + label(doc, host) + (sel.empty() ? " (the only closed solid in the model)" : " (the one selected)"));
            } else if (pool.empty()) {
                bool walls = false;
                for (const Object& o : doc.objects()) walls = walls || A::kindOf(o) == A::Kind::Wall;
                throw Ask{walls ? std::string("which wall? There are 35A walls and no other host: say host=<a wall's id>, or use op=window room= side= "
                                              "(rooms' walls by side)")
                                : std::string("there is nothing to place on: a host is a closed polysurface, an extrusion, a Sketch solid or a 35A wall")};
            } else {
                std::string list;
                for (ObjectId id : pool) list += "\n  host=" + std::to_string(id) + ": " + label(doc, id) + ", " + boxText(doc.find(id)->geometry->BoundingBox());
                throw Ask{"which host? " + std::to_string(pool.size()) + " objects could take it (select one, or say host=):" + list};
            }
        }
        const Object* H = doc.find(host);
        if (!H || !H->geometry) throw Ask{"host: there is no object " + std::to_string(host)};
        const bool wallHost = A::kindOf(*H) == A::Kind::Wall;

        // ---- the type and sizes
        std::vector<std::string> notes;
        const std::string type = typeFor(doc, args, p, p.roof, notes);
        for (auto& n : notes) a.notes.push_back(n);
        std::string why;
        comp::TypePtr T = comp::find(&doc, type, &why);
        if (!T) throw Ask{why};
        if (!placeable(doc, T->id, &why)) throw Ask{T->id + " cannot be placed: " + why};
        const bool door = T->kind == "door";

        // Storeys: the 35A levels, else storey_height (or 3000 mm, said).
        const std::vector<LevelRow> lv = levels(doc);
        double sh = 0;
        if (const Value* v = args.get("storey_height"); v && v->isNumber() && v->n > 0) sh = v->n;
        else if (p.storeyHeight && *p.storeyHeight > 0) sh = *p.storeyHeight;
        else if (lv.size() >= 2) sh = lv[1].z - lv[0].z;
        const ON_BoundingBox hb = [&] {
            const auto f = formOf(*H);
            return (f ? f.get() : H->geometry.get())->BoundingBox();
        }();
        bool assumedStorey = false;
        if (!(sh > 0)) sh = 3000 * mm, assumedStorey = true;

        Value sizes = Value::object();
        if (const Value* prm = args.get("params"); prm && prm->isObject())
            for (const auto& [k, v] : prm->fields) sizes.set(k, v);
        // The type's own parameters may come beside the others too (the intent flattens params={...}).
        for (const auto& [k, v] : args.fields)
            if (std::find(kArgs.begin(), kArgs.end(), k) == kArgs.end() && k != "width" && k != "height") sizes.set(k, v);
        double w = 0, h = 0;
        if (sizeArg(args, "width", p.width, w)) sizes.set("width", Value::number(w));
        if (sizeArg(args, "height", p.height, h)) sizes.set("height", Value::number(h));
        if (p.fullHeight && !sizes.get("height") && !p.roof) {
            sizes.set("height", Value::number(sh - 500 * mm));
            a.notes.push_back("full height: " + num(sh - 500 * mm) + " high (the storey " + num(sh) + " less 500 for the slab and lintel; say height= for another)");
        }
        detail::sizesOf(doc, *T, sizes, w, h);

        std::vector<Request> reqs;
        Placement base;
        if (const Value* v = args.get("panel"); v && v->isString()) base.panel = lowerAscii(v->s) == "follow" ? Panel::Follow : Panel::Flat;
        if (const Value* v = args.get("depth"); v && v->isNumber()) base.depth = v->n;
        const Value* atArg = args.get("at");
        // Skylights put in the middle of the roof on their own: where to try again when the middle will not take them
        // (a ridge is a corner they keep off).
        std::optional<ON_2dVector> planRetry;

        if (placement == "point" || (atArg && atArg->isArray() && atArg->items.size() == 3 && placement != "facade" && placement != "plan")) {
            // ---- a free point
            if (!atArg || !atArg->isArray() || atArg->items.size() < 2) throw Ask{"placement=point: give at=[x, y, z], a point on or near the host"};
            Request r;
            r.type = T->id, r.host = host, r.sizes = sizes, r.at = base;
            r.at.mode = Mode::Point;
            r.near = ON_3dPoint(atArg->items[0].n, atArg->items[1].n, atArg->items.size() > 2 ? atArg->items[2].n : 0);
            reqs.push_back(r);
        } else if (p.roof && !wallHost) {
            // ---- in plan: skylights
            const double dx = hb.m_max.x - hb.m_min.x, dy = hb.m_max.y - hb.m_min.y;
            std::vector<ON_2dPoint> at;
            const Value* xv = args.get("x");
            const Value* yv = args.get("y");
            if (xv && xv->isNumber() && yv && yv->isNumber()) {
                at.emplace_back(xv->n, yv->n);
            } else {
                const int n = std::max(1, p.count.value_or(1));
                const bool alongX = dx >= dy;
                if (p.side.empty()) planRetry = alongX ? ON_2dVector(0, -dy / 4) : ON_2dVector(-dx / 4, 0);
                // Across: the middle, or the quarter toward side= (a pitched roof's slope).
                const ON_2dVector sv = A::compassVector(p.side);
                double cross = alongX ? (hb.m_min.y + hb.m_max.y) / 2 : (hb.m_min.x + hb.m_max.x) / 2;
                if (!p.side.empty()) cross += (alongX ? sv.y * dy : sv.x * dx) / 4;
                const double lo = alongX ? hb.m_min.x : hb.m_min.y, span = alongX ? dx : dy;
                double step = span / n;
                if (p.spacing) step = *p.spacing;
                const double first = (lo + span / 2) - step * (n - 1) / 2;
                for (int k = 0; k < n; ++k) {
                    const double u = first + k * step;
                    at.push_back(alongX ? ON_2dPoint(u, cross) : ON_2dPoint(cross, u));
                }
            }
            for (const auto& q : at) {
                Request r;
                r.type = T->id, r.host = host, r.sizes = sizes, r.at = base;
                r.at.mode = Mode::Plan;
                r.at.x = q.x, r.at.y = q.y;
                r.haveXY = true;
                reqs.push_back(r);
            }
        } else {
            // ---- on the facade
            Placement at = base;
            at.mode = Mode::Facade;
            double z0 = 0;  // the storey's floor above where z is measured from
            int storey = p.storey.value_or(0);
            if (p.top) storey = lv.empty() ? std::max(1, int(std::floor((hb.m_max.z - hb.m_min.z) / sh + 1e-6))) : int(lv.size());
            if (const Value* v = args.get("level"); v && v->isString()) {
                const auto it = std::find_if(lv.begin(), lv.end(), [&](const LevelRow& r) { return lowerAscii(r.name) == lowerAscii(v->s); });
                if (it == lv.end()) {
                    std::string names;
                    for (const auto& r : lv) names += (names.empty() ? "" : ", ") + r.name;
                    throw Ask{"no level is named " + v->s + " (the levels: " + (names.empty() ? std::string("none; say storey= instead") : names) + ")"};
                }
                at.level = it->key;
                storey = 0;
                a.notes.push_back("on " + it->name);
            }
            if (storey > 0) {
                if (!lv.empty()) {
                    if (storey > int(lv.size())) {
                        std::string names;
                        for (const auto& r : lv) names += (names.empty() ? "" : ", ") + r.name + " (z " + num(r.z) + ")";
                        throw Ask{"storey " + std::to_string(storey) + ": the model has " + std::to_string(lv.size()) + " levels: " + names +
                                  ". Say storey= one of them, or level=NAME"};
                    }
                    at.level = lv[size_t(storey - 1)].key;
                    a.notes.push_back("storey " + std::to_string(storey) + " = level " + lv[size_t(storey - 1)].name);
                } else {
                    z0 = (storey - 1) * sh;
                    a.notes.push_back("storey " + std::to_string(storey) + ": its floor " + num(z0) + " above the host's base (" +
                                      (assumedStorey ? "no levels in the model and no storey_height=, so storeys of " + num(sh) + " were taken"
                                                     : "storeys of " + num(sh)) +
                                      ")");
                }
            }
            double sill = 0;
            if (p.sill) sill = *p.sill;
            else if (door || p.fullHeight) sill = 0;
            else {
                const comp::Values vals = comp::defaults(*T, [&](double v) { return v * mm; });
                sill = vals.get("sill", 900 * mm);
            }
            at.z = z0 + sill;
            if (const Value* v = args.get("z"); v && v->isNumber()) at.z = v->n;
            if (wallHost) {
                // A 35A wall: S is along it from its start (it has one face to a side).
                Request r;
                r.type = T->id, r.host = host, r.sizes = sizes, r.at = at;
                r.at.s = p.fromCorner ? *p.fromCorner + (measureMiddle ? 0 : w / 2) : 0;
                if (const Value* v = args.get("s"); v && v->isNumber()) r.at.s = v->n;
                r.haveS = r.haveZ = true;
                reqs.push_back(r);
            } else {
                const auto form = formOf(*H);
                HostView view(doc, form ? *form : *H->geometry);
                if (!view.ok()) throw Ask{label(doc, host) + " cannot be a host: " + view.why()};
                const double zb = detail::baseHeight(doc, view, at);
                const double zm = zb + at.z + h / 2;
                const std::vector<Piece>& ps = view.sectionAt(zm);
                if (ps.empty())
                    throw Ask{"the host has no section at height " + num(zm) + " (its top is " + num(hb.m_max.z) + "): say a lower storey= or z="};
                std::vector<Run> runs = runsOf(ps, view.tol());
                if (const Value* v = args.get("piece"); v && v->isNumber()) {
                    const int pc = int(v->n);
                    runs.erase(std::remove_if(runs.begin(), runs.end(), [&](const Run& r) { return r.piece != pc; }), runs.end());
                }
                auto listRuns = [&](const std::vector<Run>& rs) {
                    std::string s;
                    for (const Run& r : rs) s += "\n  " + runText(r);
                    return s;
                };
                // Direct coordinates: s= (with corner= and piece=).
                const Value* sv = args.get("s");
                const Value* cv = args.get("corner");
                std::optional<int> cornerIdx;
                if (cv && cv->isNumber()) cornerIdx = int(cv->n);
                if (cv && cv->isString()) {
                    const std::string c = lowerAscii(cv->s);
                    if (c == "right") p.fromRight = true;
                    else if (c != "left") cornerIdx = std::atoi(c.c_str());
                }
                const Run* run = nullptr;
                std::optional<double> sideAt;  // a piece with no corners: where it looks most to the side
                if (cornerIdx) {
                    for (const Run& r : runs)
                        if (r.corner == *cornerIdx && r.k >= 0) run = &r;
                    if (!run && !runs.empty() && runs[0].k < 0 && *cornerIdx == 0) run = &runs[0];
                    if (!run) throw Ask{"corner=" + std::to_string(*cornerIdx) + " is no corner of the section at height " + num(zm) + ". Its runs:" + listRuns(runs)};
                } else if (!p.side.empty()) {
                    const ON_2dVector want = A::compassVector(p.side);
                    if (want.Length() < 0.5) throw Ask{"side=" + p.side + " is no side: N, S, E, W, NE, SE, SW or NW"};
                    std::vector<const Run*> hits;
                    for (const Run& r : runs)
                        if (r.k >= 0 && r.normal * want > std::cos(ON_PI / 6)) hits.push_back(&r);
                    if (p.curved && hits.size() > 1) {
                        std::vector<const Run*> c;
                        for (const Run* r : hits)
                            if (r->curved) c.push_back(r);
                        if (!c.empty()) hits = c;
                    }
                    if (hits.size() == 1) {
                        run = hits[0];
                    } else if (hits.size() > 1) {
                        std::vector<Run> rs;
                        for (const Run* r : hits) rs.push_back(*r);
                        throw Ask{"the section at height " + num(zm) + " has " + std::to_string(hits.size()) + " runs looking " + p.side +
                                  ": which one? Say corner= (and piece=) of one:" + listRuns(rs)};
                    } else {
                        // No straight run looks that way: a piece with no corners (a round tower) is measured from its
                        // start; a run whose middle looks that way roughly (a curved one) is taken when it is the only one.
                        std::vector<const Run*> loose;
                        for (const Run& r : runs)
                            if (r.normal * want > 0.5 || r.k < 0) loose.push_back(&r);
                        if (loose.size() == 1 && loose[0]->k < 0) {
                            run = loose[0];
                            const Piece& pc = ps[size_t(run->piece)];
                            double best = -2, bestS = 0;
                            for (int i = 0; i < 720; ++i) {
                                const double s = pc.len * i / 720;
                                const ON_3dVector t = pc.tangentAt(s);
                                const double d = ON_2dVector(t.y, -t.x) * want;
                                if (d > best) best = d, bestS = s;
                            }
                            sideAt = bestS;
                        } else if (loose.size() == 1) {
                            run = loose[0];
                        } else {
                            throw Ask{"no run of the section at height " + num(zm) + " looks " + p.side + ". Say corner= (and piece=) of one:" + listRuns(runs)};
                        }
                    }
                } else if (sv && sv->isNumber()) {
                    for (const Run& r : runs)
                        if (r.corner == 0) run = &r;
                    if (!run && !runs.empty()) run = &runs[0];
                } else {
                    std::vector<const Run*> c;
                    for (const Run& r : runs)
                        if (p.curved ? r.curved || r.k < 0 : true) c.push_back(&r);
                    if (c.size() == 1) run = c[0];
                    else
                        throw Ask{std::string("which facade? ") + (p.curved ? "Several curved runs" : "The section has " + std::to_string(c.size()) + " runs") +
                                  " at height " + num(zm) + ": say side= (N, S, E, W ...), or corner= (and piece=) of one:" + listRuns(runs)};
                }
                at.piece = run->piece;
                at.corner = run->corner;
                at.from = From::Corner;
                const Piece& pc = ps[size_t(run->piece)];
                const double gap = 300 * mm + w / 2;  // a component's middle keeps this far from a corner
                std::vector<double> ss;  // along the run (from its start), each component's middle
                const bool loop = run->k < 0 && pc.closed;
                if (sv && sv->isNumber()) {
                    ss.push_back(sv->n);
                } else if (loop) {
                    if (p.fromCorner)
                        throw Ask{"the section at height " + num(zm) +
                                  " is round, with no corner to measure from: leave the distance out (the window goes where it looks most to side=), "
                                  "or say s= along it from its start (the point nearest the south-west, going round with the building on the left)"};
                    // From the piece's start (the point nearest the south-west), where Placement::corner 0 is.
                    size_t i0 = 0;
                    for (size_t k = 0; k < pc.pts.size(); ++k)
                        if (pc.pts[k].x + pc.pts[k].y < pc.pts[i0].x + pc.pts[i0].y - view.tol()) i0 = k;
                    const double from = pc.at[i0];
                    double mid = sideAt ? *sideAt : from + pc.len / 2;
                    int n = p.count.value_or(1);
                    double step = 0;
                    if (p.spacing) {
                        step = *p.spacing;
                        if (!p.count) n = std::max(1, int(std::floor(pc.len / step + 1e-6)));
                    } else if (n > 1) {
                        step = sideAt ? w + 1000 * mm : pc.len / n;
                    }
                    if (!sideAt && (p.spacing || n > 1) && n * step >= pc.len - 1e-6) mid = from + step / 2 + step * (n - 1) / 2;  // all round from the start
                    if (n * step > pc.len + 1e-6) throw Ask{std::to_string(n) + " components " + num(step) + " apart do not fit round " + num(pc.len)};
                    for (int k = 0; k < n; ++k) ss.push_back(pc.wrap(mid + (k - (n - 1) / 2.0) * step - from));
                    if (p.spacing && !p.count)
                        a.notes.push_back(std::to_string(n) + " round the whole " + num(pc.len) + " (" + num(pc.len - n * step) + " left over" +
                                          (sideAt ? ", centred on the " + p.side + " side)" : ")"));
                    std::sort(ss.begin(), ss.end());
                    at.corner = 0;
                } else {
                    const double L = run->len;
                    if (p.fromCorner) {
                        const double first = *p.fromCorner + (measureMiddle ? 0 : w / 2);
                        int n = p.count.value_or(1);
                        if (p.spacing && !p.count) n = std::max(1, int(std::floor((L - gap - first) / *p.spacing + 1e-6)) + 1);
                        const double step = p.spacing ? *p.spacing : (n > 1 ? w + 1000 * mm : 0);
                        for (int k = 0; k < n; ++k) ss.push_back(p.fromRight ? L - first - k * step : first + k * step);
                    } else if (p.spacing) {
                        int n = p.count ? *p.count : std::max(1, int(std::floor((L - 2 * gap) / *p.spacing + 1e-6)) + 1);
                        if (L < 2 * gap) n = 1;
                        const double start = (L - (n - 1) * *p.spacing) / 2;
                        for (int k = 0; k < n; ++k) ss.push_back(start + k * *p.spacing);
                        if (!p.count)
                            a.notes.push_back(std::to_string(n) + " along the " + num(L) + " run, " + num(*p.spacing) + " apart, centred (" + num(start - w / 2) +
                                              " clear at each end)");
                    } else if (p.count && *p.count > 1) {
                        for (int k = 0; k < *p.count; ++k) ss.push_back(L * (k + 0.5) / *p.count);
                        a.notes.push_back(std::to_string(*p.count) + " spread evenly along the " + num(L) + " run (" + num(L / *p.count) + " apart)");
                    } else {
                        ss.push_back(L / 2);
                        a.notes.push_back("no distance from a corner said: centred on the run (S=" + num(L / 2) + "); say from_corner= to place it");
                    }
                }
                for (double s : ss) {
                    Request r;
                    r.type = T->id, r.host = host, r.sizes = sizes, r.at = at;
                    r.at.s = s;
                    r.haveS = r.haveZ = true;
                    reqs.push_back(r);
                }
                a.lines.push_back("facade: " + runText(*run) + (sideAt ? " (round: S from its start, the point nearest the south-west)" : ""));
            }
        }

        // ---- place them, in order (each checked against the ones placed before it)
        if (!p.read.empty() && args.get("say")) {
            std::string r;
            for (const auto& s : p.read) r += (r.empty() ? "" : "; ") + s;
            a.lines.insert(a.lines.begin(), "read: " + r);
        }
        for (const auto& n : p.notes) a.notes.push_back(n);
        std::vector<std::string> refused;
        std::vector<std::string> done;
        int ok = 0;
        auto placeAll = [&] {
            refused.clear();
            for (size_t i = 0; i < reqs.size(); ++i) {
                const Result res = place(doc, reqs[i]);
                if (res.ok) {
                    ++ok;
                    a.made.push_back(res.id);
                    done.push_back("#" + std::to_string(res.id) + ": " + res.said);
                } else {
                    const Request& q = reqs[i];
                    const std::string where = q.at.mode == Mode::Facade ? "S=" + num(q.at.s) + " Z=" + num(q.at.z)
                                              : q.at.mode == Mode::Plan ? "X=" + num(q.at.x) + " Y=" + num(q.at.y)
                                                                        : std::string("the point");
                    refused.push_back(where + ": " + res.why + (res.nearest.empty() ? std::string() : " (nearest that fits: " + res.nearest + ")"));
                }
            }
        };
        placeAll();
        if (ok == 0 && planRetry) {
            const std::vector<std::string> first = refused;
            for (Request& r : reqs) r.at.x += planRetry->x, r.at.y += planRetry->y;
            placeAll();
            if (ok > 0) a.notes.push_back("the middle of the roof did not take them (" + first[0] + "): put a quarter across, on the " +
                                          (planRetry->y < 0 ? "south" : "west") + " side (say side= for the other)");
        }
        a.lines.insert(a.lines.end(), done.begin(), done.end());
        if (ok == 0) {
            std::string s;
            for (const auto& r : refused) s += "\n  refused at " + r;
            a.error = "nothing was placed (" + std::to_string(reqs.size()) + (reqs.size() == 1 ? " placement" : " placements") +
                      " refused; nothing quietly moved):" + s + "\nChange what was said (the nearest that fits is typed as PlaceComponent options) and call again.";
            return;
        }
        // First: what was placed (the undo step is named after it), then what was read.
        a.lines.insert(a.lines.begin(), "placed " + std::to_string(ok) + " of " + std::to_string(reqs.size()) + " " + T->name + " (" + T->id + ", " +
                                            num(w) + " x " + num(h) + ") on " + label(doc, host));
        for (const auto& r : refused) a.notes.push_back("refused at " + r);
        a.notes.push_back("each one is a placed component: get_object gives its placement; MoveComponent / ArchSet change it; read_building "
                          "include=[\"components\"] reads them all with each type's window-to-wall ratio");
    } catch (const Ask& q) {
        a.error = "ask: " + q.text + "\n(Nothing was placed: say it more exactly and call again.)";
    }
}

// ---- read_building's components -------------------------------------------------------------------------------------
bool anyPlaced(const Document& doc)
{
    for (const Object& o : doc.objects())
        if (isPlaced(o)) return true;
    return false;
}

namespace {

// The upright faces' area of a host's form looking each way (compass8), and its up-facing area ("roof").
void facadeAreas(const Document& doc, const ON_Geometry& g, std::map<std::string, double>& out)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) holder.reset(e->BrepForm()), b = holder.get();
    if (!b) return;
    MeshSettings ms = meshQuality(*b, 1);
    const ON_Mesh mesh = closedMesh(*b, ms);
    (void)doc;
    for (int i = 0; i < mesh.m_F.Count(); ++i) {
        const ON_MeshFace& f = mesh.m_F[i];
        const int tris[2][3] = {{f.vi[0], f.vi[1], f.vi[2]}, {f.vi[0], f.vi[2], f.vi[3]}};
        for (int k = 0; k < (f.IsQuad() ? 2 : 1); ++k) {
            const ON_3dPoint p0 = mesh.Vertex(tris[k][0]), p1 = mesh.Vertex(tris[k][1]), p2 = mesh.Vertex(tris[k][2]);
            ON_3dVector n = ON_CrossProduct(p1 - p0, p2 - p0);
            const double area = n.Length() / 2;
            if (area <= 0) continue;
            n.Unitize();
            if (mesh.HasVertexNormals()) {
                ON_3dVector vn = ON_3dVector(mesh.m_N[tris[k][0]]) + ON_3dVector(mesh.m_N[tris[k][1]]) + ON_3dVector(mesh.m_N[tris[k][2]]);
                if (vn * n < 0) n = -n;
            }
            if (std::abs(n.z) < 0.5) out[A::compass8(ON_2dVector(n.x, n.y))] += area;
            else if (n.z > 0) out["roof"] += area;
        }
    }
}

}  // namespace

Info reading(const Document& doc, int limit)
{
    std::vector<const Object*> objs;
    for (const Object& o : doc.objects())
        if (isPlaced(o) || A::kindOf(o) == A::Kind::Door || A::kindOf(o) == A::Kind::Window) objs.push_back(&o);
    if (objs.empty()) return Info();
    const double mm2 = std::pow(ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()), 2);
    const double sq = mm2 > 0 ? 1e-6 / mm2 : 1e-6;  // model units squared to square metres
    // The 35A openings' facing and the 35A facades' areas, as read_building's facades read them.
    std::map<ObjectId, std::string> facing35;
    std::map<std::string, double> area35;
    bool any35 = false;
    for (const Object* o : objs) any35 = any35 || !isPlaced(*o);
    if (any35) {
        const arch::BuildingModel m = arch::recognize(doc);
        for (const auto& op : m.openings)
            if (op.object) facing35[op.object] = op.facing;
        for (const arch::Facade& f : arch::facades(m, 50 * std::sqrt(mm2)))
            area35[f.side] += f.wallArea + f.windowArea + f.doorArea;
    }
    std::map<std::string, double> hostArea;
    std::set<ObjectId> hostsSeen;
    struct Row {
        std::string type, side;
        double area = 0;
        bool door = false;
    };
    std::vector<Row> rows;
    Info list = Info::listOf({});
    int n = 0;
    for (const Object* o : objs) {
        Info d = details(doc, *o);
        if (d.kind != Info::Kind::Map) continue;
        Row r;
        if (const Info* t = d.get("type")) r.type = t->text;
        double w = 0, h = 0;
        if (const Info* v = d.get("width")) w = v->number;
        if (const Info* v = d.get("height")) h = v->number;
        r.area = w * h;
        comp::TypePtr T = comp::find(&doc, r.type);
        r.door = T ? T->kind == "door" : A::kindOf(*o) == A::Kind::Door;
        if (isPlaced(*o)) {
            const Info* mode = d.get("mode");
            const Info* nn = d.get("normal_now");
            if (mode && mode->text == "plan") r.side = "roof";
            else if (nn && nn->kind == Info::Kind::List && nn->list.size() == 3) {
                const double nz = nn->list[2].number;
                r.side = nz > 0.5 ? "roof" : A::compass8(ON_2dVector(nn->list[0].number, nn->list[1].number));
            }
            if (const Info* hi = d.get("host"); hi && hi->get("id")) {
                const ObjectId hid = ObjectId(hi->get("id")->number);
                if (hostsSeen.insert(hid).second)
                    if (const Object* ho = doc.find(hid); ho && ho->geometry) {
                        const auto f = formOf(*ho);
                        facadeAreas(doc, f ? *f : *ho->geometry, hostArea);
                    }
            }
        } else {
            r.side = facing35.count(o->id) ? facing35[o->id] : std::string();
        }
        rows.push_back(r);
        if (n++ >= limit) continue;
        Info e = Info::mapOf();
        e.set("id", Info::of(double(o->id)));
        if (!o->name.empty()) e.set("name", Info::of(o->name));
        e.set("type", Info::of(r.type));
        if (T) e.set("type_name", Info::of(T->name));
        e.set("kind", Info::of(r.door ? "door" : "window"));
        if (const Info* hi = d.get("host")) e.set("host", *hi);
        for (const char* k : {"mode", "s", "z", "level", "piece", "corner", "x", "y", "point", "width", "height", "state", "why"})
            if (const Info* v = d.get(k)) e.set(k, *v);
        if (!r.side.empty()) e.set("facing", Info::of(r.side));
        list.list.push_back(e);
    }
    std::map<std::string, double> total = hostArea;
    for (const auto& [s, v] : area35) total[s] += v;
    double facadeTotal = 0;
    for (const auto& [s, v] : total)
        if (s != "roof") facadeTotal += v;
    // By type: count, area, and the window-to-wall ratio its openings make (over every facade, and side by side).
    std::map<std::string, std::vector<const Row*>> byType;
    for (const Row& r : rows) byType[r.type].push_back(&r);
    Info types = Info::listOf({});
    for (const auto& [type, rs] : byType) {
        Info e = Info::mapOf();
        e.set("type", Info::of(type));
        if (comp::TypePtr T = comp::find(&doc, type)) e.set("type_name", Info::of(T->name)), e.set("kind", Info::of(T->kind));
        double area = 0, roofArea = 0;
        int roofN = 0;
        std::map<std::string, std::pair<int, double>> sides;
        for (const Row* r : rs) {
            if (r->side == "roof") ++roofN, roofArea += r->area;
            else area += r->area, sides[r->side].first++, sides[r->side].second += r->area;
        }
        e.set("count", Info::of(int(rs.size())));
        e.set("area_m2", Info::of(area * sq));
        e.set("wwr", Info::of(facadeTotal > 0 ? area / facadeTotal : 0.0));
        Info sl = Info::listOf({});
        for (const auto& [side, cv] : sides) {
            Info x = Info::mapOf();
            x.set("side", Info::of(side.empty() ? "?" : side));
            x.set("count", Info::of(cv.first));
            x.set("area_m2", Info::of(cv.second * sq));
            const double fa = total.count(side) ? total[side] : 0;
            x.set("facade_m2", Info::of(fa * sq));
            x.set("wwr", Info::of(fa > 0 ? cv.second / fa : 0.0));
            sl.list.push_back(x);
        }
        e.set("sides", sl);
        if (roofN) {
            e.set("on_roof", Info::of(roofN));
            e.set("roof_area_m2", Info::of(roofArea * sq));
            if (total.count("roof") && total["roof"] > 0) e.set("roof_ratio", Info::of(roofArea / total["roof"]));
        }
        types.list.push_back(e);
    }
    Info out = Info::mapOf();
    out.set("count", Info::of(int(objs.size())));
    out.set("facade_m2", Info::of(facadeTotal * sq));
    out.set("rows", list);
    if (int(objs.size()) > limit) out.set("rows_more", Info::of(int(objs.size()) - limit));
    out.set("by_type", types);
    out.set("note", Info::of("wwr: the type's openings over the whole facade area (upright faces of the hosts, and the 35A walls' facades), "
                             "openings included; sides: the same on each side"));
    return out;
}

std::vector<ObjectId> usersOf(const Document& doc, const std::string& type)
{
    return comp::users(doc, type);  // 35A's and (card 50D) placed ones
}

// ---- describe_component with the document ---------------------------------------------------------------------------
std::string describe(const Document& doc, const std::string& nameIn, const std::string& kind, bool asJson, bool& error)
{
    error = false;
    const double perMm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    const std::string unit = unitsShort(doc.units());
    const std::vector<std::string> ids = comp::allIds(&doc);
    const std::vector<std::string> mine = comp::documentIds(doc);
    auto isMine = [&](const std::string& id) { return std::find(mine.begin(), mine.end(), id) != mine.end(); };
    if (nameIn.empty()) {
        std::map<std::string, std::vector<std::string>> byKind;
        for (const std::string& id : ids)
            if (comp::TypePtr t = comp::find(&doc, id); t && (kind.empty() || t->kind == kind)) byKind[t->kind].push_back(id);
        std::string s = "Component types (" + std::to_string(ids.size()) + ": the library's and this document's own; * this document's, + edited here; "
                        "describe_component name=ID for one, name=schema for the format):\n";
        for (const auto& [k, list] : byKind) {
            s += k + " (" + std::to_string(list.size()) + "):\n";
            for (const std::string& id : list) {
                comp::TypePtr t = comp::find(&doc, id);
                const bool own = isMine(id), lib = comp::library(id) != nullptr;
                const auto users = usersOf(doc, id);
                s += std::string("- ") + (own ? (lib ? "+ " : "* ") : "") + comp::oneLine(*t) +
                     (users.empty() ? std::string() : " [used by " + std::to_string(users.size()) + "]") + "\n";
            }
        }
        if (byKind.empty()) s += "(none of kind " + kind + ")\n";
        return s;
    }
    std::string id = nameIn;
    if (!comp::find(&doc, id)) {
        id = comp::typeIdFor(&doc, nameIn);
        if (id.empty())
            for (const std::string& i : ids)
                if (comp::TypePtr t = comp::find(&doc, i); t && (nameKey(t->name) == nameKey(nameIn) || t->nameZh == nameIn)) id = i;
    }
    std::string why;
    comp::TypePtr t = id.empty() ? nullptr : comp::find(&doc, id, &why);
    if (!t) {
        comp::find(&doc, nameIn, &why);
        error = true;
        return "describe_component: " + why;
    }
    if (asJson) return json::write(t->json, 2);
    std::string s = comp::describe(*t, &doc, perMm, unit);
    // Where it sits in the library.
    std::vector<std::string> sameKind, sameFamily;
    for (const std::string& i : ids)
        if (comp::TypePtr o = comp::find(&doc, i)) {
            if (o->kind == t->kind) sameKind.push_back(i);
            if (!t->family.empty() && o->family == t->family && i != t->id) sameFamily.push_back(i);
        }
    const auto pos = std::find(sameKind.begin(), sameKind.end(), t->id) - sameKind.begin();
    s += "  in the library: kind " + t->kind + ", " + std::to_string(pos + 1) + " of " + std::to_string(sameKind.size()) + " (";
    for (size_t i = 0; i < sameKind.size() && i < 24; ++i) s += (i ? ", " : "") + sameKind[i];
    if (sameKind.size() > 24) s += ", ...";
    s += ")\n";
    if (!t->family.empty()) {
        s += "  family " + t->family + ": " + std::to_string(sameFamily.size()) + " others";
        for (size_t i = 0; i < sameFamily.size() && i < 16; ++i) s += (i ? ", " : ": ") + sameFamily[i];
        s += "\n";
    }
    if (!t->aliases.empty()) {
        s += "  also called:";
        for (size_t i = 0; i < t->aliases.size(); ++i) s += (i ? ", " : " ") + t->aliases[i];
        s += " (any of these works as Type= and component=)\n";
    }
    if (!t->duplicatedFrom.empty()) {
        s += "  duplicated from " + t->duplicatedFrom;
        std::string at = t->duplicatedFrom;
        for (int guard = 0; guard < 8; ++guard) {
            comp::TypePtr up = comp::find(&doc, at);
            if (!up || up->duplicatedFrom.empty()) break;
            s += " <- " + up->duplicatedFrom;
            at = up->duplicatedFrom;
        }
        s += "\n";
    }
    std::string pwhy;
    if (placeable(doc, t->id, &pwhy)) {
        s += "  can be placed: yes. Say it: intent op=openings component=" + t->id +
             " say=\"third floor, south facade, 1.2 m from the left corner\" (or storey= side= from_corner= spacing= count=); "
             "PlaceComponent Type=" + t->id + " Host=ID S= Z= (Mode=Plan X= Y= on a roof); ArchWindow / ArchDoor Type=" + t->id + "; ArchSet Type=" + t->id +
             " changes placed ones\n";
    } else {
        s += "  can be placed: no (" + pwhy + ")\n";
    }
    return s;
}

}  // namespace dn::place::say

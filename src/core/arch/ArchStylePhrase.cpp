// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49F: reading how a style is said (ArchStylePhrase.h). Our own rules and word lists.
#include "core/arch/ArchStylePhrase.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace dn::arch::style {

namespace {

std::string lowerAscii(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ASCII only: in a UTF-8 locale isspace takes bytes such as 0xA0 (inside 格) for spaces.
bool asciiSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool asciiAlnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && asciiSpace(s[a])) ++a;
    while (b > a && asciiSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool isAsciiWord(unsigned char c) { return c < 128 && (std::isalnum(c) || c == '\''); }
bool hasAsciiLetter(const std::string& s)
{
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 128 && std::isalpha(static_cast<unsigned char>(c)); });
}
size_t codePoints(const std::string& s)
{
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

// Where `w` stands in `t` from `from` as a whole word (ASCII words need no letter or digit right before or after; other
// scripts are matched anywhere).
size_t findWord(const std::string& t, const std::string& w, size_t from = 0)
{
    if (w.empty()) return std::string::npos;
    const bool ascii = static_cast<unsigned char>(w.front()) < 128;
    const bool asciiEnd = static_cast<unsigned char>(w.back()) < 128;
    for (size_t p = t.find(w, from); p != std::string::npos; p = t.find(w, p + 1)) {
        const bool okL = !ascii || p == 0 || !asciiAlnum(t[p - 1]);
        const size_t e = p + w.size();
        // English plurals and possessives still match ("pilotis", "Wright's", "towers")
        const bool okR = !asciiEnd || e >= t.size() || !asciiAlnum(t[e]) ||
                         (t[e] == 's' && (e + 1 >= t.size() || !asciiAlnum(t[e + 1])));
        if (okL && okR) return p;
    }
    return std::string::npos;
}

struct Mention {
    size_t a = 0, b = 0;  // bytes [a, b)
    std::string id;       // the style
    std::string work;     // a work's name (then id is its style)
    int rank = 0;         // 3 work, 2 a name or alias, 1 a common word
    std::string layer;
    double weight = -1;
    bool dropped = false;
};

// Common words for styles (not their names): our own list, both languages.
const std::vector<std::pair<const char*, const char*>>& commonWords()
{
    static const std::vector<std::pair<const char*, const char*>> w = {
        {"modern", "modernist"},       {"现代", "modernist"},           {"现代风", "modernist"},          {"chinese", "chinese-courtyard"},
        {"中式", "chinese-courtyard"}, {"中国风", "chinese-courtyard"}, {"中国", "chinese-courtyard"},     {"japanese", "sukiya"},
        {"日式", "sukiya"},            {"日本", "sukiya"},              {"classic", "classical"},          {"古典", "classical"},
        {"minimal", "minimalism"},     {"minimalist", "minimalism"},    {"极简", "minimalism"},            {"brutalist", "brutalism"},
        {"粗野", "brutalism"},         {"deconstructivist", "deconstructivism"}, {"解构", "deconstructivism"}, {"后现代", "postmodern"},
        {"high tech", "high-tech"},    {"高技", "high-tech"},           {"islamic", "persian"},            {"伊斯兰", "persian"},
        {"colonial", "american-colonial"}, {"北欧", "scandinavian"},    {"nordic", "scandinavian"},        {"地中海", "mediterranean"},
        {"tropical", "tropical-modernism"}, {"热带", "tropical-modernism"}, {"vernacular", "new-vernacular"}, {"乡土", "new-vernacular"},
        {"参数化", "parametric"},      {"有机", "organic"},             {"新古典", "neoclassical"},        {"巴洛克", "baroque"},
        {"文艺复兴", "renaissance"},   {"哥特", "gothic"},              {"新艺术", "art-nouveau"},         {"装饰艺术", "art-deco"},
        {"国际式", "international-style"}, {"草原", "prairie"},         {"新陈代谢", "metabolism"},        {"metabolist", "metabolism"},
        {"包豪斯", "bauhaus"},         {"徽式", "huizhou"},             {"江南", "jiangnan"},              {"四合院", "beijing-siheyuan"},
        {"岭南", "lingnan"},           {"闽南", "minnan-red-brick"},    {"土楼", "hakka-tulou"},           {"窑洞", "yaodong"},
        {"维多利亚", "victorian"},     {"乔治", "georgian"},            {"都铎", "tudor"},                 {"罗马风", "romanesque"},
    };
    return w;
}

// Layer words: next to a name they take only that layer from it.
const std::vector<std::pair<const char*, const char*>>& layerWords()
{
    static const std::vector<std::pair<const char*, const char*>> w = {
        {"roofs", "roof"},          {"roof", "roof"},           {"屋顶", "roof"},          {"屋面", "roof"},
        {"facades", "composition"}, {"facade", "composition"},  {"façade", "composition"}, {"elevations", "composition"},
        {"elevation", "composition"}, {"windows", "composition"}, {"外立面", "composition"}, {"立面", "composition"},
        {"开窗", "composition"},    {"proportions", "proportion"}, {"proportion", "proportion"}, {"比例", "proportion"},
        {"materials", "materials"}, {"material", "materials"},  {"colours", "materials"},  {"colors", "materials"},
        {"colour", "materials"},    {"color", "materials"},     {"材料", "materials"},     {"材质", "materials"},
        {"颜色", "materials"},      {"massing", "massing"},     {"volumes", "massing"},    {"体量", "massing"},
        {"体块", "massing"},        {"plan", "plan"},           {"平面", "plan"},          {"details", "elements"},
        {"elements", "elements"},   {"ornament", "elements"},   {"构件", "elements"},      {"细部", "elements"},
        {"装饰", "elements"},       {"site", "site"},           {"场地", "site"},
    };
    return w;
}

// Words for an architect's period: <id>-<suffix> when the library has it.
const std::vector<std::pair<const char*, std::vector<const char*>>>& periodWords()
{
    static const std::vector<std::pair<const char*, std::vector<const char*>>> w = {
        {"late", {"late", "later", "后期", "晚期"}},        {"early", {"early", "早期", "前期"}},
        {"white", {"white period", "white", "白色时期"}},   {"american", {"american", "美国时期"}},
        {"european", {"european", "欧洲时期"}},             {"prairie", {"prairie", "草原住宅"}},
        {"usonian", {"usonian", "尤松尼亚"}},               {"classical", {"classical", "古典时期"}},
        {"functionalist", {"functionalist", "功能主义"}},
    };
    return w;
}

using Change = Reading::Change;

Json colourMaterial(const char* name, const char* colour)
{
    Json m = Json::object();
    m.set("name", Json::string(name));
    m.set("colour", Json::string(colour));
    return m;
}

Json op(const char* name, std::initializer_list<std::pair<const char*, double>> nums = {}, const char* sides = nullptr)
{
    Json o = Json::object();
    o.set("op", Json::string(name));
    for (const auto& [k, v] : nums) o.set(k, Json::number(v));
    if (sides) o.set("sides", Json::string(sides));
    return o;
}

struct Feature {
    std::vector<const char*> words;
    std::vector<Change> yes, no;  // said, and said with no / without / 不要
};

const std::vector<Feature>& features()
{
    static const std::vector<Feature> f = [] {
        auto set = [](const char* layer, const char* field, Json v) { return Change{layer, field, std::move(v), "set", {}}; };
        auto s = [](const char* v) { return Json::string(v); };
        auto n = [](double v) { return Json::number(v); };
        auto b = [](bool v) { return Json::boolean(v); };
        std::vector<Feature> l;
        l.push_back({{"pitched roof", "sloping roof", "gable roof", "gabled roof", "gabled", "坡屋顶", "坡屋面", "坡顶", "双坡"},
                     {set("roof", "type", s("gable")), set("roof", "pitch", n(30))}, {set("roof", "type", s("flat"))}});
        l.push_back({{"hipped roof", "hip roof", "hipped", "四坡"}, {set("roof", "type", s("hip")), set("roof", "pitch", n(28))}, {}});
        l.push_back({{"hip-and-gable", "歇山"}, {set("roof", "type", s("hip-and-gable")), set("roof", "pitch", n(30))}, {}});
        l.push_back({{"mansard", "孟莎"}, {set("roof", "type", s("mansard"))}, {}});
        l.push_back({{"shed roof", "mono-pitch", "单坡"}, {set("roof", "type", s("shed")), set("roof", "pitch", n(15))}, {}});
        l.push_back({{"flat roof", "平屋顶", "平顶"}, {set("roof", "type", s("flat"))}, {}});
        l.push_back({{"deep eaves", "overhanging eaves", "deep overhang", "深檐", "出檐", "大出檐"}, {set("roof", "overhang", n(1.5))},
                     {set("roof", "overhang", n(0))}});
        l.push_back({{"parapet", "女儿墙"}, {set("roof", "parapet", n(1.0))}, {set("roof", "parapet", n(0))}});
        l.push_back({{"pilotis", "stilts", "raised on columns", "架空"},
                     {Change{"massing", "ops", op("pilotis", {{"storeys", 1}}), "add", {}}, set("site", "grounding", s("pilotis"))},
                     {Change{"massing", "ops", op("pilotis"), "remove", {}}, set("site", "grounding", s("flush"))}});
        l.push_back({{"cantilever", "cantilevered", "悬挑", "挑出"}, {Change{"massing", "ops", op("cantilever", {{"storeys", 2}, {"depth", 3}}, "S"), "add", {}}},
                     {Change{"massing", "ops", op("cantilever"), "remove", {}}}});
        l.push_back({{"setbacks", "setback", "terraced", "stepped back", "退台"}, {Change{"massing", "ops", op("setback", {{"from", -2}, {"depth", 3}}), "add", {}}},
                     {Change{"massing", "ops", op("setback"), "remove", {}}}});
        l.push_back({{"courtyard", "inner court", "内院", "院子", "合院"}, {set("plan", "type", s("courtyard"))},
                     {set("plan", "type", s("auto")), Change{"massing", "ops", op("courtyard"), "remove", {}}}});
        l.push_back({{"ribbon windows", "ribbon window", "strip windows", "band windows", "带形窗", "横向长窗", "水平长窗"},
                     {set("composition", "window", s("ribbon"))}, {}});
        l.push_back({{"curtain wall", "glass facade", "glass box", "all glass", "幕墙", "全玻璃", "玻璃盒子"},
                     {set("composition", "window", s("curtain")), set("composition", "window_ratio", n(0.8))}, {}});
        l.push_back({{"punched windows", "punched", "点窗"}, {set("composition", "window", s("punched"))}, {}});
        l.push_back({{"small windows", "few windows", "小窗", "少窗"}, {set("composition", "window", s("punched")), set("composition", "window_ratio", n(0.18))}, {}});
        l.push_back({{"large windows", "big windows", "大窗", "大面积开窗"}, {set("composition", "window_ratio", n(0.55))}, {}});
        l.push_back({{"french windows", "floor-to-ceiling", "full-height windows", "落地窗"}, {set("composition", "window", s("french"))}, {}});
        l.push_back({{"lattice", "格扇", "花格窗"}, {set("composition", "window", s("lattice"))}, {}});
        l.push_back({{"asymmetrical", "asymmetric", "不对称"}, {set("composition", "symmetry", b(false))}, {}});
        l.push_back({{"symmetrical", "symmetric", "symmetry", "对称", "中轴"},
                     {set("composition", "symmetry", b(true)), set("composition", "entrance", s("middle"))}, {set("composition", "symmetry", b(false))}});
        l.push_back({{"tripartite", "三段式"}, {set("composition", "tripartite", b(true))}, {set("composition", "tripartite", b(false))}});
        l.push_back({{"cornice", "檐口"}, {set("composition", "cornice", n(0.6))}, {set("composition", "cornice", n(0))}});
        l.push_back({{"colonnade", "portico", "arcade", "柱廊", "门廊", "骑楼"}, {set("elements", "colonnade", s("front"))}, {set("elements", "colonnade", s("none"))}});
        l.push_back({{"balconies", "balcony", "阳台"}, {set("elements", "balconies", s("alternate"))}, {set("elements", "balconies", s("none"))}});
        l.push_back({{"plinth", "podium", "台基", "基座"}, {set("site", "grounding", s("plinth")), set("site", "plinth_height", n(0.9))},
                     {set("site", "grounding", s("flush"))}});
        l.push_back({{"red brick", "红砖"}, {set("materials", "wall", colourMaterial("red brick", "#9a4b35"))}, {}});
        l.push_back({{"brick", "砖墙", "青砖", "砖"}, {set("materials", "wall", colourMaterial("brick", "#8a6a58"))}, {}});
        l.push_back({{"white walls", "white render", "white", "白墙", "白色"}, {set("materials", "wall", colourMaterial("white render", "#f1efe9"))}, {}});
        l.push_back({{"exposed concrete", "concrete", "清水混凝土", "混凝土"}, {set("materials", "wall", colourMaterial("exposed concrete", "#a3a19b"))}, {}});
        l.push_back({{"timber", "wooden", "wood", "木构", "木材", "木头", "木质"}, {set("materials", "wall", colourMaterial("timber", "#a8794c"))}, {}});
        l.push_back({{"stone", "石材", "石墙"}, {set("materials", "wall", colourMaterial("stone", "#cbbfa5"))}, {}});
        l.push_back({{"grey tiles", "gray tiles", "青瓦", "黛瓦", "灰瓦"}, {set("materials", "roof", colourMaterial("grey tiles", "#4a4d52"))}, {}});
        l.push_back({{"red tiles", "terracotta roof", "红瓦"}, {set("materials", "roof", colourMaterial("red tiles", "#a2472f"))}, {}});
        l.push_back({{"thatch", "thatched", "茅草"}, {set("materials", "roof", colourMaterial("thatch", "#9a8456"))}, {}});
        l.push_back({{"black steel", "黑钢", "黑色钢"}, {set("materials", "frame", colourMaterial("black steel", "#222222"))}, {}});
        for (Feature& x : l) {
            for (Change& c : x.yes) c.said = x.words.front();
            for (Change& c : x.no) c.said = std::string("no ") + x.words.front();
        }
        return l;
    }();
    return f;
}

const char* const kNegations[] = {"no ", "without ", "not ", "non-", "不要", "没有", "去掉", "不用", "无", "不"};

bool negatedBefore(const std::string& t, size_t at)
{
    const size_t from = at > 14 ? at - 14 : 0;
    const std::string before = t.substr(from, at - from);
    for (const char* n : kNegations) {
        const std::string w = n;
        const size_t p = before.rfind(w);
        if (p == std::string::npos) continue;
        if (hasAsciiLetter(w) && p > 0 && asciiAlnum(before[p - 1])) continue;  // "piano ", "casino "
        const std::string between = before.substr(p + w.size());
        // right before, or one short word between ("without any balconies", "没有大出檐")
        if (between.empty() || (between.size() <= 6 && hasAsciiLetter(w) == hasAsciiLetter(between))) return true;
    }
    return false;
}

// What a style is called: its id, its names (and the part before a bracket), its aliases; written, not inherited.
std::vector<std::string> namesOf(const std::string& id)
{
    std::string text = libraryText(id);
    if (text.empty()) text = ownStyleText(id);
    const auto v = json::parse(text);
    std::vector<std::string> out = {id};
    std::string spaced = id;
    std::replace(spaced.begin(), spaced.end(), '-', ' ');
    out.push_back(spaced);
    const Json* a = v ? v->get("about") : nullptr;
    if (!a || !a->isObject()) return out;
    auto add = [&](std::string n) {
        n = lowerAscii(trimmed(n));
        if (n.empty()) return;
        out.push_back(n);
        for (const char* br : {" (", "(", "（"})
            if (const size_t p = n.find(br); p != std::string::npos && p > 0) out.push_back(trimmed(n.substr(0, p)));
    };
    add(a->str("name"));
    add(a->str("name_zh"));
    if (const Json* al = a->get("aliases"); al && al->isArray())
        for (const Json& x : al->items)
            if (x.isString()) add(x.s);
    return out;
}

bool longEnough(const std::string& n) { return hasAsciiLetter(n) ? n.size() >= 3 : codePoints(n) >= 2; }

// The numbers that may be weights: 70%, 0.3, 70 percent, 七分, 三成, 百分之三十.
struct Number {
    size_t a, b;
    double v;
};

int chineseDigit(const std::string& t, size_t p, size_t& len)
{
    static const char* const d[] = {"零", "一", "二", "三", "四", "五", "六", "七", "八", "九", "十", "两"};
    for (int i = 0; i < 12; ++i) {
        const size_t n = std::strlen(d[i]);
        if (t.compare(p, n, d[i]) == 0) {
            len = n;
            return i == 11 ? 2 : i;
        }
    }
    return -1;
}

std::vector<Number> numbers(const std::string& t)
{
    std::vector<Number> out;
    for (size_t i = 0; i < t.size();) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        if (c < 128 && std::isdigit(c) && (i == 0 || !asciiAlnum(t[i - 1]))) {
            size_t j = i;
            while (j < t.size() && (std::isdigit(static_cast<unsigned char>(t[j])) || t[j] == '.')) ++j;
            const double x = std::atof(t.substr(i, j - i).c_str());
            size_t k = j;
            while (k < t.size() && t[k] == ' ') ++k;
            if (t.compare(k, 1, "%") == 0) out.push_back({i, k + 1, x / 100});
            else if (t.compare(k, 7, "percent") == 0) out.push_back({i, k + 7, x / 100});
            else if (t.compare(k, 3, "成") == 0) out.push_back({i, k + 3, x / 10});
            else if (t.substr(i, j - i).find('.') != std::string::npos && x > 0 && x <= 1) out.push_back({i, j, x});  // 0.3
            i = j;
            continue;
        }
        if (t.compare(i, 9, "百分之") == 0) {
            size_t p = i + 9, len = 0;
            int value = 0, digits = 0;
            for (int d; (d = chineseDigit(t, p, len)) >= 0; p += len, ++digits) value = d == 10 ? std::max(1, value) * 10 : value + d;
            if (digits) out.push_back({i, p, value / 100.0});
            i = p;
            continue;
        }
        size_t len = 0;
        if (const int d = chineseDigit(t, i, len); d > 0 && d < 10) {
            if (t.compare(i + len, 3, "成") == 0 || t.compare(i + len, 3, "分") == 0) {
                out.push_back({i, i + len + 3, d / 10.0});
                i += len + 3;
                continue;
            }
        }
        i += (c & 0x80) ? ((c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4) : 1;
    }
    return out;
}

std::string fmt(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", std::round(v * 1000) / 1000);
    return b;
}

// A name the words point at that nothing matched: after "in the style of", "after", "like", "参考", "像", "仿".
void unknownNames(const std::string& t, const std::vector<Mention>& ms, std::vector<std::string>& out)
{
    static const char* const lead[] = {"in the style of ", "in the manner of ", "inspired by ", "after ", "like ", "by ", "à la ", "a la ",
                                       "参考", "像", "仿", "学"};
    static const char* const stop[] = {" but", ",", ";", ".", " with", " and ", "'s", "’s", "，", "、", "。", "但", "的", "那样", "那种",
                                       "风格", "式", " style", "加", "用"};
    for (const char* l : lead) {
        for (size_t p = t.find(l); p != std::string::npos; p = t.find(l, p + 1)) {
            const bool ascii = static_cast<unsigned char>(l[0]) < 128;
            if (ascii && p > 0 && asciiAlnum(t[p - 1])) continue;
            const size_t a = p + std::strlen(l);
            size_t b = t.size();
            for (const char* s : stop)
                if (const size_t q = t.find(s, a); q != std::string::npos && q < b && q > a) b = q;
            const std::string name = trimmed(t.substr(a, b - a));
            if (!longEnough(name) || name.size() > 60) continue;
            bool covered = false;
            for (const Mention& m : ms)
                if (m.a < b && m.b > a) covered = true;  // a name read (or one given way to a work or period)
            // a feature or a common word is no name ("like a glass box", "after the war")
            static const char* const generic[] = {"a ", "an ", "the ", "this", "that", "it", "them", "one", "这", "那", "一"};
            for (const char* g : generic)
                if (name.rfind(g, 0) == 0) covered = true;
            if (!covered && std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
        }
    }
}

}  // namespace

std::string Reading::mixText(bool commandLine) const
{
    std::string w, l;
    for (const Part& p : parts) {
        if (p.id == base && p.layer.empty()) continue;
        if (p.layer.empty()) {
            if (p.weight <= 0) continue;
            w += (w.empty() ? "" : (commandLine ? "," : ", ")) + p.id + (commandLine ? ":" : " ") + fmt(p.weight);
        } else {
            l += (l.empty() ? "" : (commandLine ? "," : ", ")) + p.layer + "=" + p.id;
        }
    }
    if (l.empty()) return w;
    return w + (commandLine ? ";" : (w.empty() ? "; " : "; ")) + l;
}

Reading readPhrase(const std::string& text)
{
    Reading r;
    std::string t = lowerAscii(text);
    for (const char* q : {"’", "‘"})
        for (size_t p; (p = t.find(q)) != std::string::npos;) t.replace(p, std::strlen(q), "'");
    if (trimmed(t).empty()) return r;

    // ---- names and works, the longest first
    std::vector<Mention> found;
    std::set<std::string> taken;  // a name string goes to the first style that has it (the library before own styles)
    const std::vector<std::string> ids = allIds();
    std::map<std::string, std::vector<std::string>> works;  // work name -> styles listing it
    for (const std::string& id : ids) {
        for (const std::string& n : namesOf(id)) {
            if (!longEnough(n) || !taken.insert(n).second) continue;
            for (size_t p = findWord(t, n); p != std::string::npos; p = findWord(t, n, p + 1)) found.push_back({p, p + n.size(), id, {}, 2});
        }
        Json s;
        std::string why;
        std::string txt = libraryText(id);
        if (txt.empty()) txt = ownStyleText(id);
        if (const auto v = json::parse(txt))
            if (const Json* a = v->get("about"))
                if (const Json* wk = a->get("works"); wk && wk->isArray())
                    for (const Json& w : wk->items) {
                        const std::string n = lowerAscii(trimmed(w.str("name")));
                        if (n.size() >= 4) works[n].push_back(id);
                    }
    }
    for (const auto& [n, owners] : works)
        for (size_t p = findWord(t, n); p != std::string::npos; p = findWord(t, n, p + 1)) {
            Mention m{p, p + n.size(), {}, n, 3};
            found.push_back(m);
        }
    for (const auto& [w, id] : commonWords())
        if (!taken.count(w) && std::find(ids.begin(), ids.end(), id) != ids.end())
            for (size_t p = findWord(t, w); p != std::string::npos; p = findWord(t, w, p + 1)) found.push_back({p, p + std::strlen(w), id, {}, 1});
    std::stable_sort(found.begin(), found.end(), [](const Mention& x, const Mention& y) {
        if (x.b - x.a != y.b - y.a) return x.b - x.a > y.b - y.a;
        return x.rank > y.rank;
    });
    std::vector<Mention> ms;
    for (const Mention& m : found) {
        bool overlaps = false;
        for (const Mention& o : ms) overlaps = overlaps || (m.a < o.b && m.b > o.a);
        if (!overlaps) ms.push_back(m);
    }
    std::sort(ms.begin(), ms.end(), [](const Mention& x, const Mention& y) { return x.a < y.a; });

    // ---- a work: its style is the most specific that lists it; an architect named with it agrees or gives way
    for (Mention& m : ms) {
        if (m.work.empty()) continue;
        const auto owners = stylesWithWork(m.work);
        if (owners.empty()) {
            m.dropped = true;
            continue;
        }
        m.id = owners.front();
        if (r.work.empty()) {
            r.work = m.work;
            r.workStyle = m.id;
            // keep the work's own spelling
            for (const std::string& id : owners) {
                Json s;
                std::string why;
                if (!resolve(id, s, why)) continue;
                if (const Json* a = s.get("about"))
                    if (const Json* wk = a->get("works"); wk && wk->isArray())
                        for (const Json& w : wk->items)
                            if (lowerAscii(trimmed(w.str("name"))) == m.work) r.work = w.str("name");
                break;
            }
        }
        // the architect said beside the work ("Le Corbusier's Villa Savoye"): the work's period is the one meant
        for (Mention& o : ms)
            if (&o != &m && o.work.empty() && !o.dropped && (m.id == o.id || m.id.rfind(o.id + "-", 0) == 0)) o.dropped = true;
    }

    // ---- an architect's period ("late Corbusier", "密斯的美国时期")
    for (Mention& m : ms) {
        if (m.dropped || !m.work.empty()) continue;
        for (const auto& [suffix, words] : periodWords()) {
            const std::string pid = m.id + "-" + suffix;
            if (std::find(ids.begin(), ids.end(), pid) == ids.end()) continue;
            const size_t lo = m.a > 28 ? m.a - 28 : 0, hi = std::min(t.size(), m.b + 28);
            const std::string near = t.substr(lo, hi - lo);
            for (const char* w : words) {
                const size_t p = findWord(near, w);
                if (p == std::string::npos) continue;
                const size_t wa = lo + p, wb = wa + std::strlen(w);
                if (wa < m.b && wb > m.a) continue;  // inside the name itself
                m.id = pid;
                for (Mention& o : ms)
                    if (&o != &m && o.a < wb && o.b > wa) o.dropped = true;  // "prairie" said as the period, not the movement
                break;
            }
            if (m.id == pid) break;
        }
    }

    // ---- a layer word next to a name: only that layer from it
    for (Mention& m : ms) {
        if (m.dropped) continue;
        std::string after = t.substr(m.b, std::min<size_t>(24, t.size() - m.b));
        for (const char* skip : {"'s", "'", " style", "-style", "风格的", "风格", "式的", "式", "的", "那样的", " "}) {
            const std::string s = skip;
            while (after.compare(0, s.size(), s) == 0) after = after.substr(s.size());
        }
        for (const auto& [w, layer] : layerWords())
            if (after.compare(0, std::strlen(w), w) == 0) {
                m.layer = layer;
                break;
            }
        if (!m.layer.empty()) continue;
        const size_t lo = m.a > 36 ? m.a - 36 : 0;
        std::string before = t.substr(lo, m.a - lo);
        while (!before.empty() && before.back() == ' ') before.pop_back();
        before += ' ';
        for (const char* cut : {" from ", " of ", " like ", " after ", " as in ", ": ", "采用", "用", "像", "按", "参考", "学", "取", "照", "：", "是", "做成"}) {
            const std::string c = cut;
            std::string b = before;
            if (static_cast<unsigned char>(c.back()) >= 128) b.pop_back();  // a Chinese word: no space after it
            if (b.size() >= c.size() && b.compare(b.size() - c.size(), c.size(), c) == 0) {
                before = b.substr(0, b.size() - c.size());
                // "屋顶整个用徽派的", "roof entirely from Huizhou": a word between the layer and the name
                for (bool cutMore = true; cutMore;) {
                    cutMore = false;
                    while (!before.empty() && before.back() == ' ') before.pop_back();
                    for (const char* f : {"整个", "全部", "一律", "都", "全", "也", "就", "entirely", "wholly", "all", "whole", "taken", "is"}) {
                        const std::string fw = f;
                        if (before.size() >= fw.size() && before.compare(before.size() - fw.size(), fw.size(), fw) == 0) {
                            before = before.substr(0, before.size() - fw.size());
                            cutMore = true;
                            break;
                        }
                    }
                }
                for (const auto& [w, layer] : layerWords()) {
                    const std::string lw = w;
                    if (before.size() >= lw.size() && before.compare(before.size() - lw.size(), lw.size(), lw) == 0) {
                        m.layer = layer;
                        break;
                    }
                }
                break;
            }
        }
    }

    // ---- weights next to names
    const std::vector<Number> nums = numbers(t);
    std::vector<Mention*> whole;
    for (Mention& m : ms)
        if (!m.dropped && m.layer.empty()) whole.push_back(&m);
    // Only layers said ("Mies's facade with a Huizhou roof"): the first is the style, the others its layers.
    if (whole.empty())
        for (Mention& m : ms)
            if (!m.dropped) {
                m.layer.clear();
                whole.push_back(&m);
                break;
            }
    if (!nums.empty() && !whole.empty()) {
        const bool before = nums.front().a < whole.front()->a;  // "70% modern" or "modern 70%" (as the first is said)
        for (const Number& n : nums) {
            Mention* best = nullptr;
            size_t gap = 20;
            for (Mention* m : whole) {
                if (m->weight >= 0) continue;
                if (before && m->a >= n.b && m->a - n.b <= gap) gap = m->a - n.b, best = m;
                if (!before && n.a >= m->b && n.a - m->b <= gap) gap = n.a - m->b, best = m;
            }
            if (best) best->weight = n.v;
        }
    }

    // ---- the parts: one per style (whole parts' weights add up to 1), layers taken whole
    double given = 0;
    int unweighted = 0;
    std::vector<Reading::Part> wholes;
    for (Mention* m : whole) {
        auto it = std::find_if(wholes.begin(), wholes.end(), [&](const Reading::Part& p) { return p.id == m->id; });
        if (it != wholes.end()) {
            if (m->weight >= 0) it->weight = (it->weight < 0 ? 0 : it->weight) + m->weight;
            continue;
        }
        wholes.push_back({m->id, m->weight, {}, text.substr(m->a, m->b - m->a)});
    }
    for (const auto& p : wholes) {
        if (p.weight >= 0) given += p.weight;
        else ++unweighted;
    }
    for (auto& p : wholes) {
        if (p.weight < 0) p.weight = unweighted ? std::max(0.0, 1.0 - given) / unweighted : 0;
    }
    double total = 0;
    for (const auto& p : wholes) total += p.weight;
    if (total <= 0)
        for (auto& p : wholes) p.weight = 1.0 / double(wholes.size()), total = 1;
    for (auto& p : wholes) p.weight /= total;
    if (wholes.size() > 1 && unweighted == int(wholes.size()))
        r.notes.push_back("several styles and no weights: they are mixed evenly (say \"70% A 30% B\" for other shares)");
    for (auto& p : wholes) r.parts.push_back(p);
    for (const Mention& m : ms)
        if (!m.dropped && !m.layer.empty()) {
            bool dup = false;
            for (const auto& p : r.parts) dup = dup || (p.layer == m.layer);
            if (!dup) r.parts.push_back({m.id, 0, m.layer, text.substr(m.a, m.b - m.a)});
        }
    // The base: the heaviest whole style (the first said on a tie); with only layers said, the work's style or neutral.
    double heaviest = -1;
    for (const auto& p : r.parts)
        if (p.layer.empty() && p.weight > heaviest + 1e-9) heaviest = p.weight, r.base = p.id;
    if (r.base.empty() && !r.parts.empty()) r.base = !r.workStyle.empty() ? r.workStyle : std::string("neutral");

    // ---- changes: feature words outside the names (a name's own words are no change)
    std::string bare = t;
    for (const Mention& m : ms)
        for (size_t i = m.a; i < m.b; ++i) bare[i] = ' ';
    std::set<std::string> fields;
    std::vector<std::pair<size_t, size_t>> used;
    for (const Feature& f : features()) {
        for (const char* w : f.words) {
            const size_t p = findWord(bare, w);
            if (p == std::string::npos) continue;
            const size_t e = p + std::strlen(w);
            bool inside = false;
            for (const auto& [a, b] : used) inside = inside || (p < b && e > a);
            if (inside) break;  // "red brick" already read; "brick" inside it is not another
            used.push_back({p, e});
            const bool neg = negatedBefore(bare, p);
            const auto& list = neg ? f.no : f.yes;
            for (Change c : list) {
                const std::string key = c.layer + "." + c.field + (c.op == "set" ? "" : c.value.str("op"));
                if (!fields.insert(key).second) continue;  // the first said wins
                c.said = (neg ? "not " : "") + std::string(w);
                r.changes.push_back(c);
            }
            break;
        }
    }

    unknownNames(t, ms, r.unknown);
    // a feature said after "like" is no name ("like a glass box" is read as a change)
    r.unknown.erase(std::remove_if(r.unknown.begin(), r.unknown.end(),
                                   [&](const std::string& n) {
                                       for (const Feature& f : features())
                                           for (const char* w : f.words)
                                               if (n.find(w) != std::string::npos) return true;
                                       for (const auto& [w, l] : layerWords())
                                           if (n == w) return true;
                                       return false;
                                   }),
                    r.unknown.end());
    return r;
}

bool styleOf(const Reading& r, Json& out, std::string& why, const std::string& id, const std::string& phrase)
{
    if (r.base.empty() && r.changes.empty()) {
        why = r.unknown.empty() ? "no style read from the words" : "\"" + r.unknown.front() + "\" is not in the library: write it (describe_style name=schema)";
        return false;
    }
    Json base;
    if (!resolve(r.base.empty() ? "neutral" : r.base, base, why)) return false;
    Mix m;
    for (const auto& p : r.parts) {
        if (p.layer.empty() && p.id != r.base && p.weight > 0) m.parts.push_back({p.id, p.weight});
        if (!p.layer.empty()) m.layerFrom[p.layer] = p.id;
    }
    Json style = base;
    if (!m.parts.empty() || !m.layerFrom.empty())
        if (!mix(base, m, style, why)) return false;
    if (!r.work.empty()) {
        std::string names;
        if (!applyWork(style, r.work, names)) {
            Json ws;
            if (resolve(r.workStyle, ws, why)) {
                // the work's features over the mix: its own overrides only
                Json tmp = ws;
                applyWork(tmp, r.work, names);
                Json wsJson = ws;
                for (const auto& [layer, zh] : layers()) {
                    const Json* a = tmp.get(layer);
                    const Json* b = wsJson.get(layer);
                    if (!a || !a->isObject()) continue;
                    Json cur = style.get(layer) && style.get(layer)->isObject() ? *style.get(layer) : Json::object();
                    for (const auto& [f, v] : a->fields) {
                        const Json* was = b ? b->get(f) : nullptr;
                        if (!was || json::write(*was) != json::write(v)) cur.set(f, v);
                    }
                    style.set(layer, cur);
                }
            }
        }
    }
    for (const auto& c : r.changes) {
        Json layer = style.get(c.layer) && style.get(c.layer)->isObject() ? *style.get(c.layer) : Json::object();
        if (c.op == "set") {
            layer.set(c.field, c.value);
        } else {
            Json ops = Json::array();
            if (const Json* o = layer.get("ops"); o && o->isArray())
                for (const Json& x : o->items)
                    if (x.str("op") != c.value.str("op")) ops.push(x);
            if (c.op == "add") ops.push(c.value);
            layer.set("ops", ops);
        }
        style.set(c.layer, layer);
    }
    // Its own names: what was said.
    std::string sid = id;
    if (sid.empty()) sid = "as-said-" + (r.base.empty() ? std::string("neutral") : r.base);
    style.set("id", Json::string(sid));
    Json about = style.get("about") && style.get("about")->isObject() ? *style.get("about") : Json::object();
    std::string name = phrase.empty() ? text(style, "about", "name", sid) : phrase;
    about.set("name", Json::string(name));
    about.set("name_zh", Json::string(name));
    about.set("summary", Json::string("As said: " + (phrase.empty() ? name : phrase)));
    // not the parent's other names (they would find this style for the parent)
    Json clean = Json::object();
    for (const auto& [k, v] : about.fields)
        if (k != "aliases" && k != "keywords") clean.set(k, v);
    style.set("about", clean);
    Json o = Json::object();
    for (const auto& [k, v] : style.fields)
        if (k.empty() || k[0] != '_') o.set(k, v);
    if (const auto p = validate(o); !p.empty()) return why = p.front(), false;
    out = o;
    return true;
}

std::string readingText(const Reading& r, const std::string& phrase)
{
    // Changes alone ("pilotis ribbon windows") are plain words to search by, not a style said.
    if (r.parts.empty() && r.work.empty() && r.unknown.empty()) return {};
    std::string o = "Read \""+ phrase + "\" as:\n| style | share | layer | said as |\n|---|---|---|---|\n";
    auto nameOf = [](const std::string& id) {
        Json s;
        std::string why;
        return resolve(id, s, why) ? text(s, "about", "name", id) : id;
    };
    bool baseListed = false;
    for (const auto& p : r.parts) {
        o += "| " + p.id + " (" + nameOf(p.id) + ") | " + (p.layer.empty() ? std::to_string(int(std::lround(p.weight * 100))) + "%" : std::string("-")) + " | " +
             (p.layer.empty() ? std::string("all") : p.layer + " only") + " | " + p.said + " |\n";
        baseListed = baseListed || (p.id == r.base && p.layer.empty());
    }
    if (!baseListed && !r.base.empty())
        o += "| " + r.base + " (" + nameOf(r.base) + ") | " + std::string(r.parts.empty() ? "100%" : "the rest") + " | all | " +
             (r.base == r.workStyle ? "the work's style" : "the base") + " |\n";
    if (!r.work.empty())
        o += "Work: " + r.work + " (listed by " + r.workStyle + "): its own features (about.works[].overrides) laid over the style.\n";
    for (const auto& c : r.changes)
        o += "Change: " + c.layer + "." + c.field + (c.op == "set" ? " = " + (c.value.isObject() ? json::write(c.value) : c.value.isString() ? c.value.s : json::write(c.value))
                                                                  : (c.op == "add" ? " + " : " - ") + c.value.str("op")) +
             "  (\"" + c.said + "\")\n";
    for (const auto& n : r.notes) o += "Note: " + n + ".\n";
    for (const auto& u : r.unknown)
        o += "Not in the library: \"" + u +
             "\". Write it yourself in the format (describe_style name=schema): a parent among the movements (find_styles by its manner), "
             "about with names in both languages, principles, works with features (manner only, never a work's dimensions), and the layers "
             "that differ; check it with describe_style style={...}, keep it with write_style style={...} (in this document), then "
             "ArchStyle Style=<its id>.\n";
    if (r.base.empty()) return o;
    const std::string mixCmd = r.mixText(true), mixNode = r.mixText(false);
    o += "\nUse it:\n";
    if (r.changes.empty()) {
        std::string workCmd = r.work;
        std::replace(workCmd.begin(), workCmd.end(), ' ', '_');
        o += "- ArchStyle Style=" + r.base + (mixCmd.empty() ? "" : " Mix=" + mixCmd) + (r.work.empty() ? "" : " Work=" + workCmd) +
             "   (on the selected masses, one undo step)\n";
        o += "- Architectural Style node (arch.style): Style=" + r.base + (mixNode.empty() ? "" : ", Mix=\"" + mixNode + "\"") +
             (r.work.empty() ? "" : ", Work=\"" + r.work + "\"") + "; its Style out into Building Rules' Style.\n";
    }
    o += "- write_style phrase=\"" + phrase + "\" id=<an id> keeps all of it" + (r.changes.empty() ? "" : " (the changes too)") +
         " as one style in this document; then ArchStyle Style=<that id>.\n";
    return o;
}

}  // namespace dn::arch::style

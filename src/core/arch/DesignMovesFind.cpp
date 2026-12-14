// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74B (docs/commands/batch74_design_moves_library.md, "74B"): finding design moves by the client's words and the
// project's facts (find_moves), an entry described with its steps drawn for a seed (describe_move), and a style's moves
// layer naming an entry ({"move": "resident-awnings", ...}). The library itself is DesignMoves.cpp (card 74A).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <regex>
#include <set>
#include <sstream>

#include "core/FormStyle.h"
#include "core/arch/DesignMoves.h"

namespace dn::arch::design_moves {

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s.empty() ? "0" : s;
}

std::vector<std::string> stringsOf(const Json* a)
{
    std::vector<std::string> out;
    if (a && a->isArray())
        for (const Json& v : a->items)
            if (v.isString()) out.push_back(v.s);
    return out;
}

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

void addOnce(std::vector<std::string>& v, const std::string& x)
{
    if (!has(v, x)) v.push_back(x);
}

std::string listOf(const std::vector<std::string>& v, const char* sep = ", ")
{
    std::string out;
    for (const auto& x : v) out += (out.empty() ? "" : sep) + x;
    return out;
}

size_t editDistance(const std::string& a, const std::string& b)
{
    std::vector<size_t> d(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) d[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t prev = d[0];
        d[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t t = d[j];
            d[j] = std::min({d[j] + 1, d[j - 1] + 1, prev + (a[i - 1] == b[j - 1] ? 0 : 1)});
            prev = t;
        }
    }
    return d[b.size()];
}

// ---- the project's facts in the client's words

struct Cue {
    std::vector<const char*> words;  // lower-case English or Chinese, found as parts of the text
    const char* field;               // typology, site, climate
    std::vector<const char*> values;
};

const std::vector<Cue>& cues()
{
    static const std::vector<Cue> C = {
        // typology
        {{"民宿", "别墅", "小屋", "农舍", "客房", "小房子", "住家", "独栋", "guesthouse", "guest house", "homestay", "villa", "cabin", "cottage", "house", "hut", "lodge", "b&b", "bungalow"},
         "typology", {"house", "low"}},
        {{"板楼", "板式", "住宅楼", "公寓楼", "居民楼", "宿舍楼", "slab", "apartment block", "housing block", "flats", "estate"}, "typology", {"slab"}},
        {{"塔楼", "点式", "高层", "超高层", "大厦", "tower", "high-rise", "highrise", "skyscraper"}, "typology", {"tower", "point"}},
        {{"公交站", "候车", "车站亭", "凉亭", "亭子", "售货亭", "bus stop", "bus shelter", "shelter", "pavilion", "kiosk", "tram stop"}, "typology", {"pavilion", "public", "low"}},
        // card 74F: a metro entrance is a small shelter over stairs
        {{"地铁站出入口", "地铁口", "地铁出入口", "地铁入口", "metro entrance", "subway entrance", "underground entrance", "station entrance"}, "typology", {"pavilion", "public", "low"}},
        {{"航站楼", "机场", "火车站", "高铁站", "长条", "terminal", "airport", "railway station", "train station",
          // card 74C7: station and metro halls
          "metro station", "subway station", "station hall", "metro hall", "地铁站大厅", "地铁站厅", "地铁枢纽", "交通枢纽", "车站大厅"},
         "typology", {"long", "public"}},
        // card 74F: a footbridge has no moves of its own; the long ones are the nearest
        {{"步行桥", "人行桥", "天桥", "廊桥", "footbridge", "pedestrian bridge", "foot bridge"}, "typology", {"long"}},
        {{"学校", "小学", "中学", "幼儿园", "托儿所", "博物馆", "图书馆", "美术馆", "展馆", "社区中心", "市场", "菜市场", "体育馆", "教堂", "礼拜堂", "纪念馆", "纪念堂",
          "museum", "library", "school", "kindergarten", "nursery", "gallery", "community centre", "community center", "market", "civic", "church",
          "chapel", "memorial", "清真寺", "mosque", "prayer hall"},  // card 74C7: mosques
         "typology", {"public"}},
        // card 74F: offices and hotels are mid-rise blocks unless a tower is said
        {{"办公楼", "写字楼", "办公", "酒店", "宾馆", "旅馆", "度假村", "office", "hotel", "resort"}, "typology", {"slab"}},
        {{"院子", "合院", "四合院", "天井", "courtyard"}, "typology", {"courtyard"}},
        {{"村落", "组团", "一组房子", "cluster", "compound"}, "typology", {"cluster"}},
        // site
        {{"河边", "河畔", "江边", "湖边", "水边", "溪边", "运河", "涨水", "river", "lake", "waterfront", "canal", "stream"}, "site", {"riverside"}},
        {{"海边", "海岸", "沙滩", "海景", "coast", "seaside", "beach", "by the sea", "ocean"}, "site", {"coast"}},
        {{"坡地", "山坡", "山地", "山上", "斜坡", "slope", "hillside", "hill", "mountain"}, "site", {"slope"}},
        {{"森林", "树林", "林中", "林间", "forest", "woods", "woodland", "jungle"}, "site", {"forest"}},
        {{"临街", "街边", "街道", "沿街", "street", "roadside", "high street"}, "site", {"street"}},
        {{"城市", "市中心", "闹市", "city", "urban", "downtown"}, "site", {"urban"}},
        {{"小镇", "镇上", "村里", "乡村", "村子", "乡下", "village", "small town", "rural", "countryside"}, "site", {"village"}},
        {{"沙漠", "desert"}, "site", {"desert"}},
        {{"校园", "campus"}, "site", {"campus"}},
        // climate
        {{"热带", "湿热", "岭南", "东南亚", "雨林", "tropical", "humid", "monsoon"}, "climate", {"hot-humid", "hot"}},
        {{"沙漠", "干热", "干旱", "desert", "arid"}, "climate", {"hot-dry", "hot"}},
        {{"炎热", "很热", "酷热", "暴晒", "hot", "sunny", "scorching"}, "climate", {"hot"}},
        {{"寒冷", "严寒", "北方", "下雪", "冬天冷", "cold", "snow", "nordic", "arctic"}, "climate", {"cold"}},
        {{"温带", "temperate", "mild"}, "climate", {"temperate"}},
    };
    return C;
}

// An English cue is a whole word (or words); a Chinese one any part of the text.
bool said(const std::string& text, const char* cue)
{
    const std::string c = cue;
    const bool latin = std::all_of(c.begin(), c.end(), [](unsigned char x) { return x < 0x80; });
    if (!latin) return text.find(c) != std::string::npos;
    for (size_t at = text.find(c); at != std::string::npos; at = text.find(c, at + 1)) {
        const bool before = at == 0 || !std::isalnum(static_cast<unsigned char>(text[at - 1]));
        const size_t e = at + c.size();
        // a plural's s is the same word
        const size_t e2 = e < text.size() && text[e] == 's' ? e + 1 : e;
        const bool after = e2 >= text.size() || !std::isalnum(static_cast<unsigned char>(text[e2]));
        if (before && after) return true;
    }
    return false;
}

// ---- words that mean the same here (each group's words find each other's phrases, at a lower weight)

const std::vector<std::vector<std::string>>& synonymGroups()
{
    static const std::vector<std::vector<std::string>> G = [] {
        const std::vector<std::vector<const char*>> raw = {
            {"单调", "平淡", "乏味", "呆板", "千篇一律", "monotonous", "boring", "dull", "bland", "plain", "flat"},
            {"遮阳", "阳光", "晒", "西晒", "日照", "防晒", "shade", "sun", "sunshade", "sunlight", "glare", "shading"},
            {"私密", "隐私", "视线", "看进", "privacy", "private", "screen", "overlook"},
            {"涨水", "洪水", "淹水", "潮湿", "河边", "flood", "flooding", "damp", "water", "river"},
            {"彩色", "颜色", "色彩", "鲜艳", "colour", "color", "colourful", "colorful", "colours"},
            {"通风", "凉快", "凉爽", "风", "ventilation", "breeze", "cool", "airflow"},
            {"老旧", "旧楼", "老楼", "old", "existing", "dated"},
            {"改造", "翻新", "renovation", "renovating", "retrofit", "refurbish"},
            {"雨棚", "遮雨", "挡雨", "等车", "候车", "rain", "canopy", "shelter", "cover", "waiting"},
            {"屋顶", "屋面", "roof", "rooftop"},
            {"木头", "木材", "木质", "timber", "wood", "wooden"},
            {"砖", "砖墙", "brick", "masonry"},
            {"混凝土", "清水", "concrete", "beton"},
            {"轻盈", "轻巧", "漂浮", "light", "floating", "lightweight", "thin"},
            {"厚重", "敦实", "厚墙", "heavy", "massive", "solid", "thick"},
            {"地标", "醒目", "标志", "landmark", "iconic", "signature", "striking"},
            {"板楼", "板式", "住宅楼", "slab", "block"},
            {"阳台", "露台", "balcony", "balconies", "terrace", "loggia"},
            {"入口", "门口", "entrance", "entry", "door"},
            {"长立面", "很长", "长条", "long", "lengthy", "elongated"},
            {"街道", "临街", "street", "pavement", "sidewalk"},
            {"热", "炎热", "hot", "heat", "warm"},
        };
        std::vector<std::vector<std::string>> out;
        for (const auto& g : raw) {
            std::vector<std::string> toks;
            for (const char* w : g)
                for (const std::string& t : wordsOf(w)) addOnce(toks, t);
            out.push_back(toks);
        }
        return out;
    }();
    return G;
}

// The words as the entries say them: a decade written out ("70 年代", "the 70s" -> "1970s"), a few compounds the entries
// say otherwise ("bus stop" -> "bus station shelter": "stop" alone finds "stop fire").
std::string asEntriesSay(const std::string& words)
{
    static const std::regex kDecadeZh(R"((\d\d)\s*年代)"), kDecadeEn(R"(\b(\d\d)s\b)");
    std::string t = std::regex_replace(lower(words), kDecadeZh, " 19$1s ");
    t = std::regex_replace(t, kDecadeEn, "19$1s");
    static const std::vector<std::pair<const char*, const char*>> compounds = {
        {"bus stop", "bus station shelter waiting"}, {"tram stop", "tram station shelter waiting"}, {"公交站", "公交车站 遮蔽 候车"},
        {"候车亭", "候车 车站 遮蔽"}};
    for (const auto& [from, to] : compounds)
        for (size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + std::strlen(to)))
            t.replace(at, std::strlen(from), to);
    return t;
}

// The words of a query, each with its weight: said 1, a synonym of one said 0.6.
std::map<std::string, double> queryWords(const std::string& words)
{
    std::map<std::string, double> q;
    for (const std::string& t : wordsOf(words)) q[t] = 1;
    std::map<std::string, double> more;
    for (const auto& g : synonymGroups()) {
        bool hit = false;
        for (const std::string& t : g) hit = hit || q.count(t);
        if (!hit) continue;
        for (const std::string& t : g)
            if (!q.count(t)) more[t] = 0.6;
    }
    for (const auto& [t, w] : more) q[t] = std::max(q[t], w);
    return q;
}

// Each usable entry's phrases as words, made once.
struct PhraseWords {
    const Phrase* p;
    std::set<std::string> words;
};
const std::vector<PhraseWords>& phraseWords()
{
    static const std::vector<PhraseWords> W = [] {
        std::vector<PhraseWords> out;
        for (const Phrase& p : phraseIndex()) {
            PhraseWords x{&p, {}};
            for (const std::string& t : wordsOf(p.text)) x.words.insert(t);
            if (!x.words.empty()) out.push_back(std::move(x));
        }
        return out;
    }();
    return W;
}

// How telling a word is: rare across the entries (in few entries' phrases) more than common ("bus" over "town").
double idf(const std::string& t)
{
    static const std::map<std::string, double> W = [] {
        std::map<std::string, std::set<std::string>> in;
        std::set<std::string> entries;
        for (const PhraseWords& pw : phraseWords()) {
            entries.insert(pw.p->id);
            for (const std::string& w : pw.words) in[w].insert(pw.p->id);
        }
        std::map<std::string, double> out;
        const double n = double(std::max<size_t>(1, entries.size()));
        for (const auto& [w, ids] : in) out[w] = std::log(1.0 + n / double(ids.size()));
        return out;
    }();
    const auto it = W.find(t);
    return it == W.end() ? std::log(1.0 + 50.0) : it->second;
}

double fieldWeight(const std::string& f) { return f == "name" ? 1.2 : f == "effect" ? 1.0 : f == "problem" ? 1.0 : 0.85; }

const char* statusOrder(const std::string& s) { return s == "ready" ? "0" : s == "partial" ? "1" : "2"; }

}  // namespace

// ---- reading the facts

Reading readContext(const std::string& words)
{
    Reading r;
    const std::string t = lower(words);
    for (const Cue& c : cues()) {
        for (const char* w : c.words) {
            if (!said(t, w)) continue;
            std::vector<std::string>& into = std::string(c.field) == "typology" ? r.typology : std::string(c.field) == "site" ? r.site : r.climate;
            std::string vals;
            for (const char* v : c.values) addOnce(into, v), vals += (vals.empty() ? "" : " + ") + std::string(v);
            r.from.push_back(std::string(w) + " -> " + c.field + " " + vals);
            if (std::string(c.field) != "typology") r.placeWords.push_back(w);
            break;
        }
    }
    // storeys said as a number of them ("5 层", "five-storey" is not read; "5 storeys", "5-storey", "12 floors")
    static const std::regex kStoreys(R"((\d{1,3})\s*(?:-\s*)?(层|storeys?|stories|story|floors?))");
    std::smatch m;
    if (std::regex_search(t, m, kStoreys)) {
        r.storeys = std::atoi(m[1].str().c_str());
        r.from.push_back(m[0].str() + " -> storeys " + std::to_string(r.storeys));
    }
    return r;
}

int storeysOfScale(const std::string& scale)
{
    const std::string s = lower(scale);
    if (s.empty()) return 0;
    if (std::isdigit(static_cast<unsigned char>(s[0]))) return std::max(0, std::atoi(s.c_str()));
    static const std::vector<std::pair<std::vector<const char*>, int>> words = {
        {{"tiny", "small", "单层", "一层", "小"}, 1},
        {{"low", "house", "低层", "两层"}, 2},
        {{"mid", "medium", "多层", "中等"}, 5},
        {{"high", "high-rise", "高层"}, 15},
        {{"tower", "超高层", "塔楼"}, 30},
    };
    for (const auto& [ws, n] : words)
        for (const char* w : ws)
            if (s.find(w) != std::string::npos) return n;
    return 0;
}

// ---- finding

FindResult find(const Query& given)
{
    FindResult R;
    R.read = readContext(given.words);
    Query q = given;
    if (q.typology.empty()) q.typology = R.read.typology;
    if (q.site.empty()) q.site = R.read.site;
    if (q.climate.empty()) q.climate = R.read.climate;
    if (q.storeys <= 0) q.storeys = R.read.storeys;
    if (q.limit <= 0) q.limit = 8;
    R.used = q;

    // the words' score per entry: per field the best phrase and a little of the others
    // each word weighed by how telling it is (idf); the synonyms found add to the match, not to the words said
    std::map<std::string, double> qw = queryWords(asEntriesSay(q.words));
    std::set<std::string> place;
    for (const std::string& w : R.read.placeWords)
        for (const std::string& t : wordsOf(w)) place.insert(t);
    double qsize = 0;
    for (auto& [t, w] : qw) {
        const double i = idf(t);
        if (w >= 1) qsize += i;
        w *= i * (place.count(t) ? 0.4 : 1.0);
    }
    struct Acc {
        std::map<std::string, std::vector<std::pair<double, std::string>>> byField;
    };
    std::map<std::string, Acc> acc;
    if (qsize > 0)
        for (const PhraseWords& pw : phraseWords()) {
            double common = 0;
            for (const std::string& t : pw.words)
                if (auto it = qw.find(t); it != qw.end()) common += it->second;
            if (common <= 0) continue;
            // the share of the phrase the words cover and of the words the phrase covers
            const double s = fieldWeight(pw.p->field) * common / std::sqrt(double(pw.words.size()) * qsize * 2.0);
            acc[pw.p->id].byField[pw.p->field].push_back({s, pw.p->field + ": " + pw.p->text});
        }

    const bool anyWords = qsize > 0;
    for (const std::string& id : ids()) {
        if (!usable(id)) continue;
        const Json& e = *entry(id);
        Found f;
        f.id = id;
        f.status = e.str("status", "ready");
        if (auto it = acc.find(id); it != acc.end()) {
            std::vector<std::pair<double, std::string>> all;
            for (auto& [field, v] : it->second.byField) {
                std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                double fs = v[0].first;
                for (size_t i = 1; i < v.size(); ++i) fs += 0.3 * v[i].first;
                f.textScore += fs;
                for (const auto& x : v) all.push_back(x);
            }
            std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < all.size() && i < 4; ++i) f.matched.push_back(all[i].second);
        }
        if (anyWords && f.textScore <= 0 && q.typology.empty() && q.site.empty() && q.climate.empty() && q.storeys <= 0) continue;

        // how the entry fits the project
        const Json* ap = e.get("applies");
        const std::vector<std::string> ty = stringsOf(ap ? ap->get("typology") : nullptr), cl = stringsOf(ap ? ap->get("climate") : nullptr),
                                       si = stringsOf(ap ? ap->get("site") : nullptr);
        double fit = 1;
        if (!q.typology.empty()) {
            std::vector<std::string> hit;
            for (const std::string& t : q.typology)
                if (has(ty, t)) hit.push_back(t);
            if (!hit.empty()) f.fits.push_back("typology " + listOf(hit)), fit *= 1.0 + 0.1 * double(hit.size());
            else if (has(ty, "any")) f.fits.push_back("typology any");
            else f.misfits.push_back("typology " + listOf(q.typology) + " (it is for " + listOf(ty) + ")"), fit *= 0.5;
        }
        if (q.storeys > 0) {
            const Json* sr = ap ? ap->get("storeys") : nullptr;
            if (sr && sr->isArray() && sr->items.size() == 2) {
                const int lo = int(sr->items[0].n), hi = int(sr->items[1].n);
                if (q.storeys >= lo && q.storeys <= hi) f.fits.push_back(std::to_string(q.storeys) + " storeys");
                else f.misfits.push_back(std::to_string(q.storeys) + " storeys (it is for " + std::to_string(lo) + " to " + std::to_string(hi) + ")"), fit *= 0.55;
            }
        }
        if (!q.climate.empty()) {
            std::vector<std::string> hit;
            for (const std::string& c : q.climate)
                if (has(cl, c)) hit.push_back(c);
            if (!hit.empty()) f.fits.push_back("climate " + listOf(hit)), fit *= 1.25;
            else if (has(cl, "any") || cl.empty()) {
            } else f.misfits.push_back("climate " + listOf(q.climate) + " (it is for " + listOf(cl) + ")"), fit *= 0.7;
        }
        if (!q.site.empty()) {
            std::vector<std::string> hit;
            for (const std::string& s : q.site)
                if (has(si, s)) hit.push_back(s);
            if (!hit.empty()) f.fits.push_back("site " + listOf(hit)), fit *= 1.3;
            else if (has(si, "any") || si.empty()) {
            } else f.misfits.push_back("site " + listOf(q.site) + " (it is for " + listOf(si) + ")"), fit *= 0.75;
        }
        fit *= f.status == "ready" ? 1.0 : f.status == "partial" ? 0.85 : 0.55;
        // with what is chosen already
        for (const std::string& w : q.with) {
            if (w == id) continue;
            if (conflict(id, w)) f.conflictsWith.push_back(w), fit *= 0.3;
            const std::vector<std::string> pa = stringsOf(e.get("pairs_with"));
            const Json* we = entry(w);
            const std::vector<std::string> pb = stringsOf(we ? we->get("pairs_with") : nullptr);
            if (has(pa, w) || has(pb, id)) f.pairsWith.push_back(w), fit *= 1.25;
        }
        f.fit = fit;
        // no words matched: ranked by the fit alone, under every entry the words found
        f.score = anyWords ? (f.textScore > 0 ? f.textScore * fit : 0.01 * fit) : fit;
        if (has(q.with, id)) continue;  // chosen already
        R.rows.push_back(std::move(f));
    }
    std::sort(R.rows.begin(), R.rows.end(), [](const Found& a, const Found& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.status != b.status) return std::string(statusOrder(a.status)) < statusOrder(b.status);
        return a.id < b.id;
    });
    if (int(R.rows.size()) > q.limit) R.rows.resize(size_t(q.limit));
    return R;
}

std::string findText(const FindResult& r)
{
    std::ostringstream o;
    const Query& q = r.used;
    std::vector<std::string> facts;
    if (!q.typology.empty()) facts.push_back("typology " + listOf(q.typology));
    if (q.storeys > 0) facts.push_back(std::to_string(q.storeys) + " storeys");
    if (!q.climate.empty()) facts.push_back("climate " + listOf(q.climate));
    if (!q.site.empty()) facts.push_back("site " + listOf(q.site));
    if (!q.with.empty()) facts.push_back("chosen " + listOf(q.with));
    o << "Design moves for \"" << q.words << "\"" << (facts.empty() ? std::string() : " (" + listOf(facts, "; ") + ")") << ", best first:\n";
    if (!r.read.from.empty())
        o << "Read from the words: " << listOf(r.read.from, "; ") << " (typology=, site=, climate=, scale= set them yourself).\n";
    if (r.rows.empty()) {
        o << "Nothing matched. Say the effect wanted, the situation or the problem in other words (\"颜色单调的老板楼\", \"shade a west facade\"), or "
             "give typology= / site= / climate= alone to list what fits.\n";
        return o.str();
    }
    int i = 0;
    for (const Found& f : r.rows) {
        const Json& e = *entry(f.id);
        o << "\n" << ++i << ". " << f.id << "  " << e.str("name_zh") << " / " << e.str("name") << "  [" << f.status << "]  score " << num(f.score) << "\n";
        if (const std::string w = e.str("what_zh", e.str("what")); !w.empty()) o << "   " << w << "\n";
        if (!f.matched.empty()) o << "   matched: " << listOf(f.matched, " | ") << "\n";
        if (!f.fits.empty()) o << "   fits: " << listOf(f.fits, "; ") << "\n";
        if (!f.misfits.empty()) o << "   does not fit: " << listOf(f.misfits, "; ") << "\n";
        if (!f.pairsWith.empty()) o << "   pairs with the chosen " << listOf(f.pairsWith) << "\n";
        if (!f.conflictsWith.empty()) o << "   CONFLICTS with the chosen " << listOf(f.conflictsWith) << ": do not use both\n";
        if (f.status != "ready") {
            std::vector<std::string> miss;
            if (const Json* m = e.get("missing"); m && m->isArray())
                for (const Json& x : m->items) miss.push_back(x.str("op") + (x.str("what").empty() ? std::string() : " (" + x.str("what") + ")"));
            o << "   missing: " << listOf(miss, "; ") << "\n";
            if (const std::string w = e.str("workaround_zh", e.str("workaround")); !w.empty()) o << "   workaround: " << w << "\n";
        }
        // card 74I: a ready entry's variants the executor lacks (its signature runs)
        if (const Json* v = e.get("variants_missing"); v && v->isArray() && !v->items.empty()) {
            std::vector<std::string> miss;
            for (const Json& x : v->items) miss.push_back(x.str("op"));
            o << "   variants not made yet: " << listOf(miss, "; ") << "\n";
        }
    }
    o << "\nNext: describe_move name=<id> shows one whole with its steps drawn for a seed; apply_move id=<id> target=<a mass or a building's "
         "object id> builds it (one undo step) and answers the values drawn and its checks; find_moves with=[ids chosen] ranks the rest against "
         "them (pairs up, conflicts down).";
    return o.str();
}

std::string nearestIds(const std::string& id)
{
    const std::string k = lower(id);
    std::vector<std::pair<size_t, std::string>> d;
    for (const std::string& x : ids()) {
        size_t dist = editDistance(k, x);
        // a part of the id said ("awnings" for resident-awnings) is near too
        if (k.size() >= 4 && x.find(k) != std::string::npos) dist = std::min<size_t>(dist, 2);
        d.push_back({dist, x});
    }
    std::sort(d.begin(), d.end());
    std::vector<std::string> out;
    for (const auto& [n, x] : d)
        if (n <= std::max<size_t>(3, k.size() / 3) && out.size() < 3) out.push_back(x);
    return out.empty() ? std::string() : "did you mean " + listOf(out, " or ") + "?";
}

std::string describeText(const std::string& id, int seed, std::string& why)
{
    const Json* e = entry(id);
    if (!e) {
        const std::string near = nearestIds(id);
        why = "no design move \"" + id + "\"" + (near.empty() ? std::string() : " (" + near + ")") + "; find_moves finds them by words";
        return {};
    }
    std::ostringstream o;
    const std::string status = e->str("status", "ready");
    o << id << "  " << e->str("name_zh") << " / " << e->str("name") << "  [" << status << (usable(id) ? "" : ", BROKEN: see the library's problems") << "]\n";
    o << "\nThe entry as written (data/design_moves/" << id << ".json; describe_move name=schema gives the format):\n" << entryText(id) << "\n";
    const Resolved r = resolve(*e, seed);
    if (!r.ok) {
        o << "\nIts steps cannot be drawn: " << r.why << "\n";
    } else if (r.ops.items.empty() && r.fields.fields.empty()) {
        o << "\nIt has no steps the executor can run yet.\n";
    } else {
        o << "\nIts steps for seed " << seed << " (each range drawn, each choice made; another seed draws other values):\n";
        for (const Pick& p : r.picks) o << "- step " << p.step << " " << p.key << " = " << p.value << (p.from.empty() ? std::string() : "   (from " + p.from + ")") << "\n";
        if (!r.fields.fields.empty()) o << "Style fields set: " << json::write(r.fields) << "\n";
        o << "Executor moves: " << json::write(r.ops) << "\n";
    }
    if (!r.variantsMissing.empty()) o << "\nVariants it cannot make yet (its signature runs): " << listOf(r.variantsMissing, "; ") << "\n";
    if (!r.missing.empty()) {
        o << "\nWhat it cannot do yet: " << listOf(r.missing, "; ") << "\n";
        if (const std::string w = e->str("workaround_zh", e->str("workaround")); !w.empty()) o << "Workaround: " << w << "\n";
    }
    if (status == "needs_op") {
        o << "\napply_move refuses it (the executor lacks the ops above); use the workaround, or another move find_moves gives.\n";
    } else {
        // the keys a client may set: each step's own, as "<step>.<key>"
        std::vector<std::string> keys;
        if (const Json* steps = e->get("steps"); steps && steps->isArray())
            for (size_t i = 0; i < steps->items.size(); ++i) {
                const Json& s = steps->items[i];
                if (const Json* set = s.get("set")) {
                    for (const auto& [k, v] : set->fields) keys.push_back(std::to_string(i) + "." + k);
                    continue;
                }
                for (const auto& [k, v] : s.fields)
                    if (k != "op" && k != "state" && k != "name" && (k.empty() || k[0] != '_')) keys.push_back(std::to_string(i) + "." + k);
            }
        o << "\nRun it: apply_move {\"id\": \"" << id << "\", \"target\": <a mass's id, or one object of a building ArchStyle made>, \"seed\": " << seed
          << "}; params={\"<step>.<key>\": value} sets a value or a range before drawing (" << (keys.empty() ? std::string("none") : listOf(keys)) << ").\n";
        o << "In a style: its moves layer may name it: {\"moves\": {\"ops\": [{\"move\": \"" << id << "\", \"seed\": " << seed << "}]}} (write_style).\n";
    }
    return o.str();
}

// ---- references in a style's moves layer

namespace {

Json* mutableOps(Json& style)
{
    for (auto& [k, v] : style.fields)
        if (k == "moves" && v.isObject())
            for (auto& [k2, v2] : v.fields)
                if (k2 == "ops" && v2.isArray()) return &v2;
    return nullptr;
}

void mergeInto(Json& into, const Json& over)
{
    for (const auto& [k, v] : over.fields) {
        Json* have = nullptr;
        for (auto& [k2, v2] : into.fields)
            if (k2 == k) have = &v2;
        if (have && have->isObject() && v.isObject()) mergeInto(*have, v);
        else into.set(k, v);
    }
}

// The reference's overrides: its params, with on / levels written on it too.
Json overridesOf(const Json& ref)
{
    Json o = ref.get("params") && ref.get("params")->isObject() ? *ref.get("params") : Json::object();
    for (const char* k : {"on", "levels"})
        if (const Json* v = ref.get(k); v && !o.get(k)) o.set(k, *v);
    return o;
}

std::string refProblem(const Json& ref, size_t i)
{
    const std::string id = ref.str("move");
    const std::string at = "moves.ops[" + std::to_string(i) + "].move";
    if (id.empty()) return at + ": the id of a design move (find_moves finds them)";
    if (!entry(id)) {
        const std::string near = nearestIds(id);
        return at + ": no design move \"" + id + "\"" + (near.empty() ? std::string() : " (" + near + ")");
    }
    if (!usable(id)) return at + ": the design move " + id + " is broken (the library's problems say why)";
    if (entry(id)->str("status") == "needs_op") {
        std::string miss;
        if (const Json* m = entry(id)->get("missing"); m && m->isArray())
            for (const Json& x : m->items) miss += (miss.empty() ? "" : ", ") + x.str("op");
        return at + ": " + id + " cannot be made yet (needs_op: the executor lacks " + miss + ")";
    }
    if (const Json* p = ref.get("params"); p && !p->isObject()) return at + ": params is {\"<step>.<key>\": value}";
    return {};
}

}  // namespace

bool hasRefs(const Json& style)
{
    const Json* l = dn::style::layerOf(style, "moves");
    const Json* ops = l ? l->get("ops") : nullptr;
    if (!ops || !ops->isArray()) return false;
    return std::any_of(ops->items.begin(), ops->items.end(), [](const Json& x) { return x.isObject() && x.get("move"); });
}

std::vector<std::string> refProblems(const Json& style)
{
    std::vector<std::string> out;
    const Json* l = dn::style::layerOf(style, "moves");
    const Json* ops = l ? l->get("ops") : nullptr;
    if (!ops || !ops->isArray()) return out;
    for (size_t i = 0; i < ops->items.size(); ++i) {
        const Json& x = ops->items[i];
        if (!x.isObject() || !x.get("move")) continue;
        if (x.get("op")) {
            out.push_back("moves.ops[" + std::to_string(i) + "]: either op (an executor move) or move (a design move), not both");
            continue;
        }
        if (const std::string p = refProblem(x, i); !p.empty()) out.push_back(p);
    }
    return out;
}

bool expandRefs(Json& style, std::string& why)
{
    Json* ops = mutableOps(style);
    if (!ops) return true;
    if (!std::any_of(ops->items.begin(), ops->items.end(), [](const Json& x) { return x.isObject() && x.get("move"); })) return true;
    Json out = Json::array();
    Json fields = Json::object();
    for (size_t i = 0; i < ops->items.size(); ++i) {
        const Json& x = ops->items[i];
        if (!x.isObject() || !x.get("move")) {
            out.push(x);
            continue;
        }
        if (const std::string p = refProblem(x, i); !p.empty()) return why = p, false;
        const int seed = x.get("seed") && x.get("seed")->isNumber() ? int(x.get("seed")->n) : 1;
        const Resolved r = resolve(x.str("move"), seed, overridesOf(x));
        if (!r.ok) return why = "moves.ops[" + std::to_string(i) + "].move " + x.str("move") + ": " + r.why, false;
        for (const Json& op : r.ops.items) out.push(op);
        mergeInto(fields, r.fields);
    }
    *ops = std::move(out);
    mergeInto(style, fields);
    return true;
}

}  // namespace dn::arch::design_moves

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59E-2: curved and non-orthogonal masses as they are said (MassPhrase.h). Our own rules and words.
#include "core/arch/MassPhrase.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <regex>

namespace dn::arch::mass::say {

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

struct Num {
    double v = 0;
    size_t at = 0, end = 0;
    std::string unit;  // deg, m, mm, pct, storey, slope, ""
    bool used = false;
};

struct Dir {
    std::string word;  // N, NE ...
    size_t at = 0;
};

struct Words {
    std::string raw, low;
    std::vector<Num> nums;
    std::vector<Dir> dirs;

    // The first place one of these is found (npos: none). English words are matched at a word's start.
    size_t find(std::initializer_list<const char*> ws) const
    {
        size_t best = std::string::npos;
        for (const char* w : ws) {
            const std::string k = w;
            for (size_t at = low.find(k); at != std::string::npos; at = low.find(k, at + 1)) {
                const bool ascii = static_cast<unsigned char>(k[0]) < 128 && std::isalpha(static_cast<unsigned char>(k[0]));
                if (ascii && at > 0 && std::isalpha(static_cast<unsigned char>(low[at - 1]))) continue;
                best = std::min(best, at);
                break;
            }
        }
        return best;
    }
    bool has(std::initializer_list<const char*> ws) const { return find(ws) != std::string::npos; }
    // The number with this unit nearest `at` (before by up to `before` bytes, after by up to `after`), not used yet.
    Num* nearest(const std::string& unit, size_t at, size_t before = 28, size_t after = 48)
    {
        Num* best = nullptr;
        size_t bestD = std::string::npos;
        for (Num& n : nums) {
            if (n.used || n.unit != unit) continue;
            size_t d;
            if (n.at >= at) {
                d = n.at - at;
                if (d > after) continue;
            } else {
                d = at - std::min(at, n.end);
                if (d > before) continue;
                d += 4;  // a number after the word wins a tie
            }
            if (d < bestD) bestD = d, best = &n;
        }
        if (best) best->used = true;
        return best;
    }
    const Dir* dirNear(size_t at, size_t before = 30, size_t after = 50) const
    {
        const Dir* best = nullptr;
        size_t bestD = std::string::npos;
        for (const Dir& d : dirs) {
            const size_t dist = d.at >= at ? d.at - at : at - d.at + 6;
            if ((d.at >= at && d.at - at > after) || (d.at < at && at - d.at > before)) continue;
            if (dist < bestD) bestD = dist, best = &d;
        }
        return best;
    }
};

Words scan(const std::string& text)
{
    Words w;
    w.raw = text;
    w.low = lower(text);
    // Numbers with their units. "1:12" / "1 比 12" is a slope.
    {
        static const std::regex slope(R"((\d+(?:\.\d+)?)\s*(?::|比)\s*(\d+(?:\.\d+)?))");
        for (auto it = std::sregex_iterator(w.low.begin(), w.low.end(), slope); it != std::sregex_iterator(); ++it) {
            const double a = std::stod((*it)[1]), b = std::stod((*it)[2]);
            if (a > 0 && b > 0) w.nums.push_back({a / b, size_t(it->position()), size_t(it->position() + it->length()), "slope"});
        }
        static const std::regex number(
            R"((\d+(?:\.\d+)?)\s*(degrees?|deg\b|°|度|%|percent|mm\b|millimet(?:re|er)s?|met(?:re|er)s?|m\b|米|storeys?|stories|floors?|levels?|层|x\b|by\b|×|\*)?)");
        for (auto it = std::sregex_iterator(w.low.begin(), w.low.end(), number); it != std::sregex_iterator(); ++it) {
            const size_t at = size_t(it->position());
            bool inSlope = false;
            for (const Num& n : w.nums)
                if (n.unit == "slope" && at >= n.at && at < n.end) inSlope = true;
            if (inSlope) continue;
            std::string u = (*it)[2];
            std::string unit;
            if (u.rfind("deg", 0) == 0 || u == "°" || u == "度") unit = "deg";
            else if (u == "%" || u == "percent") unit = "pct";
            else if (u == "mm" || u.rfind("millimet", 0) == 0) unit = "mm";
            else if (u == "m" || u.rfind("met", 0) == 0 || u == "米") unit = "m";
            else if (u.rfind("stor", 0) == 0 || u.rfind("floor", 0) == 0 || u.rfind("level", 0) == 0 || u == "层") unit = "storey";
            else if (u == "x" || u == "by" || u == "×" || u == "*") unit = "times";
            w.nums.push_back({std::stod((*it)[1]), at, at + size_t(it->length()), unit});
        }
        std::sort(w.nums.begin(), w.nums.end(), [](const Num& a, const Num& b) { return a.at < b.at; });
    }
    // Compass words: English whole words, NE / SW ... as written in capitals, Chinese (two characters first).
    {
        static const std::regex en(R"(\b(north[- ]?east|north[- ]?west|south[- ]?east|south[- ]?west|northern|southern|eastern|western|north|south|east|west)\b)");
        for (auto it = std::sregex_iterator(w.low.begin(), w.low.end(), en); it != std::sregex_iterator(); ++it) {
            std::string s = (*it)[1];
            std::string d;
            const bool n = s.find("north") != std::string::npos, so = s.find("south") != std::string::npos;
            const bool e = s.find("east") != std::string::npos, we = s.find("west") != std::string::npos;
            d = std::string(n ? "N" : so ? "S" : "") + (e ? "E" : we ? "W" : "");
            // "the south end" names a place, not a way: not a direction (scoring 59E-2)
            if (w.low.compare(size_t(it->position() + it->length()), 4, " end") == 0) continue;
            w.dirs.push_back({d, size_t(it->position())});
        }
        static const std::regex caps(R"(\b(NE|NW|SE|SW|N|S|E|W)\b)");
        // Capitals only where they stand for a side: after toward / to / facing, or alone as NE ...
        for (auto it = std::sregex_iterator(w.raw.begin(), w.raw.end(), caps); it != std::sregex_iterator(); ++it) {
            const std::string s = (*it)[1];
            const size_t at = size_t(it->position());
            const std::string before = w.low.substr(at >= 12 ? at - 12 : 0, at >= 12 ? 12 : at);
            if (s.size() == 2 || before.find("toward") != std::string::npos || before.find("to ") != std::string::npos ||
                before.find("facing") != std::string::npos || before.find("=") != std::string::npos)
                w.dirs.push_back({s, at});
        }
        static const std::vector<std::pair<std::string, std::string>> zh = {{"东北", "NE"}, {"西北", "NW"}, {"东南", "SE"}, {"西南", "SW"},
                                                                            {"北", "N"},    {"南", "S"},    {"东", "E"},    {"西", "W"}};
        std::vector<bool> taken(w.raw.size(), false);
        for (const auto& [k, d] : zh)
            for (size_t at = w.raw.find(k); at != std::string::npos; at = w.raw.find(k, at + 1)) {
                if (taken[at]) continue;
                for (size_t i = 0; i < k.size(); ++i) taken[at + i] = true;
                if (w.raw.compare(at + k.size(), 3, "端") == 0) continue;  // 南端: a place, not a way
                w.dirs.push_back({d, at});
            }
        std::sort(w.dirs.begin(), w.dirs.end(), [](const Dir& a, const Dir& b) { return a.at < b.at; });
    }
    return w;
}

// A length the words gave (metres unless mm) in model units.
double modelLength(const Num& n, double M) { return n.unit == "mm" ? n.v * M / 1000 : n.v * M; }

}  // namespace

const std::vector<std::string>& examples()
{
    static const std::vector<std::string> v = {
        "a tower twisted 30 degrees (about the NE corner, per storey) / 扭转 30 度的塔（绕东北角）",
        "lean 10 degrees north from the 5th floor / 从第 5 层起向北倾斜 10 度",
        "tapering to 0.6 / a pyramid / an inverted pyramid / 收分到 0.6、金字塔、倒金字塔",
        "bent 30 degrees toward east / 向东弯 30 度",
        "rounded corners 4 m / a capsule plan / an oval plan / 圆角 4 米、胶囊形平面、椭圆平面",
        "a walkable sloped roof rising north / a warped roof / 能走上去的斜屋面（向北升起）、翘曲的屋面",
        "flowing, low at both ends and high in the middle / 流动的形体，两头低、中间高",
        "a swept volume like Hadid / a ribbon from the ground over the roof / 像哈迪德那样一体的流线体、从地面翻上屋顶的带子",
        "a tower like a mountain / 像山一样的塔",
        "a cluster of volumes like Gehry / a crumpled metal roof / 盖里那样的一簇体块、揉皱的金属板屋面",
        "pixel-stacked housing / 像素堆叠的住宅",
        "leaning stacked boxes / 倾斜错叠的盒子",
        "a soft blob / a thin shell roof on 6 supports / sharp shards / floor plates / capsules / 团块、6 个支点的薄壳、尖片、薄板、胶囊",
        "make this mass a building (housing, office, retail) / 把这个体块变成楼（住宅、办公、商业）",
        "sizes: 40 x 25 m, 120 m tall, 30 storeys / 40×25 米、高 120 米、30 层",
    };
    return v;
}

Reading read(const std::string& text, double unitsPerMetre)
{
    const double M = unitsPerMetre > 0 ? unitsPerMetre : 1;
    Reading R;
    Words w = scan(text);
    auto L = [&](double metres) { return num(metres * M); };
    std::vector<std::string> forms;  // the form kinds said (only one can be made)
    auto addForm = [&](const std::string& kind, const std::string& line, const std::string& said) {
        if (std::find(forms.begin(), forms.end(), kind) != forms.end()) return;
        forms.push_back(kind);
        if (R.form.empty()) R.form = line;
        R.read.push_back(said);
    };
    auto askOnce = [&](const std::string& q, std::vector<std::string> c) {
        if (!R.ask.empty()) return;
        R.ask = q;
        R.candidates = std::move(c);
    };

    // ---- the building's size and use
    R.tower = w.has({"tower", "skyscraper", "high-rise", "high rise", "塔", "高层", "摩天"});
    {
        static const std::regex size(R"((\d+(?:\.\d+)?)\s*(m\b|米|mm\b)?\s*(?:x|by|×|\*)\s*(\d+(?:\.\d+)?)\s*(mm\b|m\b|米)?)");
        std::smatch m;
        if (std::regex_search(w.low, m, size)) {
            const bool mm = m[2] == "mm" || m[4] == "mm";
            const double a = std::stod(m[1]), b = std::stod(m[3]);
            R.width = mm ? a * M / 1000 : a * M, R.depth = mm ? b * M / 1000 : b * M;
            R.read.push_back("footprint " + num(a) + " x " + num(b) + (mm ? " mm" : " m"));
            for (Num& n : w.nums)
                if (n.at >= size_t(m.position()) && n.at < size_t(m.position() + m.length())) n.used = true;
        }
    }
    for (Num& n : w.nums)
        if (!n.used && n.unit == "storey") {
            // "from the 5th floor" is not a count: an ordinal or 第 before it.
            const std::string before = w.low.substr(n.at >= 6 ? n.at - 6 : 0, n.at >= 6 ? 6 : n.at);
            if (before.find("第") != std::string::npos || before.find("from") != std::string::npos || before.find("above") != std::string::npos) continue;
            R.storeys = int(std::lround(n.v));
            n.used = true;
            R.read.push_back(num(n.v) + " storeys");
            break;
        }
    // "4 m high at the south end", "南端大约 4 米高": the low end of a sloped roof, not the height (scoring 59E-2).
    std::optional<double> endHeight;
    if (const size_t e = w.find({"南端", "北端", "东端", "西端", "low end", "lower end", "south end", "north end", "east end", "west end"}); e != std::string::npos)
        if (Num* n = w.nearest("m", e, 24, 30)) endHeight = modelLength(*n, M), R.read.push_back(num(n->v) + " m at the low end");
    if (const size_t at = w.find({"tall", "high", "height", "高"}); at != std::string::npos)
        if (Num* n = w.nearest("m", at, 20, 14)) {
            R.height = modelLength(*n, M);
            R.read.push_back(num(n->v) + (n->unit == "mm" ? " mm" : " m") + " tall");
        }
    if (w.has({"housing", "residential", "apartment", "flats", "homes", "dwelling", "住宅", "公寓", "居住"})) R.function = "residential";
    else if (w.has({"office", "办公", "写字楼"})) R.function = "office";
    else if (w.has({"retail", "shop", "mall", "commercial", "商业", "商场"})) R.function = "retail";
    else if (w.has({"cultural", "culture", "museum", "gallery", "exhibition", "hall", "theatre", "theater", "library", "centre", "center",
                    "文化", "博物馆", "美术馆", "展厅", "展览", "剧院", "图书馆", "中心"})) {
        R.function = "public";  // card 59G: 59F's public buildings (a curtain wall by default), not retail's shopfronts
        R.notes.push_back("a cultural / exhibition building is built as a public building (59F: tall storeys, a curtain wall)");
    }
    if (!R.function.empty()) R.read.push_back("use " + R.function);
    R.building = w.has({"make this mass a building", "make it a building", "make the mass a building", "into a building", "as a building",
                        "turn it into", "build on it", "build on the mass", "build it", "a building on", "buildingfrommass", "building from mass",
                        "变成楼", "变成建筑", "建成楼", "建成建筑", "做成楼", "做成建筑", "盖成楼", "成一栋楼", "建楼"});
    if (R.building) R.read.push_back("a building on the mass (BuildingFromMass)");

    // ---- styles named (their own form, and their storeys and windows for the building)
    const bool hadid = w.has({"hadid", "zaha", "哈迪德", "扎哈"}), gehry = w.has({"gehry", "盖里"}), mvrdv = w.has({"mvrdv"});
    const bool oma = w.has({"koolhaas", "oma", "库哈斯"}), big = w.has({"bjarke", "ingels", "big's", "like big", "big-", "big 那样"});
    const bool late = w.has({"late", "后期", "晚期"}), early = w.has({"early", "前期", "早期"});

    // ---- 59A operations, in the order they are said
    struct Said {
        size_t at;
        std::string op;
    };
    std::vector<Said> ops;
    // twist
    if (const size_t at = w.find({"twist", "扭"}); at != std::string::npos) {
        Num* a = w.nearest("deg", at);
        std::string op = "twist";
        if (!a) askOnce("how far does it twist?", {"say=\"twisted 30 degrees\"", "say=\"twisted 60 degrees\"", "say=\"twisted 90 degrees\""});
        else op += " " + num(a->v);
        if (w.has({"per storey", "per floor", "each storey", "each floor", "every floor", "every storey", "每层"})) op += " per=storey";
        if (const size_t c = w.find({"corner", "角"}); c != std::string::npos && w.has({"about", "around", "绕"}))
            if (const Dir* d = w.dirNear(c, 30, 12); d && d->word.size() == 2) op += " about=" + d->word;
        if (a) ops.push_back({at, op}), R.read.push_back("twist " + num(a->v) + " degrees");
    }
    // lean (a stack's tilt is the stack's)
    const bool stacked = w.has({"stacked box", "stack of box", "stacked block", "boxes stacked", "blocks stacked", "叠放", "错叠", "叠起", "摞"}) ||
                         (w.has({"stack"}) && !w.has({"pixel", "像素"}));
    if (const size_t at = w.find({"lean", "tilt", "倾斜", "斜靠", "歪"}); at != std::string::npos && !stacked) {
        Num* a = w.nearest("deg", at);
        const Dir* d = w.dirNear(at);
        if (!a) askOnce("how far does it lean?", {"say=\"leaning 8 degrees north\"", "say=\"leaning 14 degrees north\""});
        else if (!d) askOnce("which way does it lean?", {"say=\"leaning " + num(a->v) + " degrees north\"", "say=\"leaning " + num(a->v) + " degrees east\"",
                                                          "say=\"leaning " + num(a->v) + " degrees south\"", "say=\"leaning " + num(a->v) + " degrees west\""});
        else {
            std::string op = "lean " + num(a->v) + " toward=" + d->word;
            static const std::regex from(R"((?:from|above)\s+(?:the\s+)?(\d+)(?:st|nd|rd|th)?\s*(?:storey|floor|level)|从\s*第?\s*(\d+)\s*层)");
            std::smatch m;
            if (std::regex_search(w.low, m, from)) op += " from=" + std::string(m[1].matched ? m[1] : m[2]);
            ops.push_back({at, op});
            R.read.push_back("lean " + num(a->v) + " degrees toward " + d->word);
        }
    }
    // taper, pyramid, inverted
    if (const size_t at = w.find({"inverted pyramid", "upside-down pyramid", "upside down", "wider at the top", "倒金字塔", "上大下小"}); at != std::string::npos) {
        Num* s = w.nearest("", at);
        ops.push_back({at, "inverted " + (s && s->v > 0 && s->v < 5 ? num(s->v) : std::string("1.4"))});
        R.read.push_back("wider at the top (inverted)");
    } else if (const size_t at2 = w.find({"pyramid", "金字塔"}); at2 != std::string::npos) {
        ops.push_back({at2, "pyramid"});
        R.read.push_back("a pyramid");
    } else if (const size_t at3 = w.find({"taper", "narrowing", "narrower at the top", "收分", "收窄", "上小下大", "收进"}); at3 != std::string::npos) {
        double s = 0.7;
        if (Num* p = w.nearest("pct", at3)) s = p->v / 100;
        else if (Num* q = w.nearest("", at3); q && q->v > 0 && q->v < 1) s = q->v;
        else R.notes.push_back("tapering to 0.7 (no scale said)");
        ops.push_back({at3, "taper " + num(s)});
        R.read.push_back("taper to " + num(s));
    }
    // bend
    if (const size_t at = w.find({"bend", "bent", "bending", "弯过去", "弯曲", "弯成"}); at != std::string::npos) {
        Num* a = w.nearest("deg", at);
        const Dir* d = w.dirNear(at);
        if (!a) askOnce("how far does it bend?", {"say=\"bent 20 degrees east\"", "say=\"bent 45 degrees east\""});
        else {
            ops.push_back({at, "bend " + num(a->v) + (d ? " toward=" + d->word : std::string())});
            R.read.push_back("bend " + num(a->v) + " degrees" + (d ? " toward " + d->word : std::string()));
            if (!d) R.notes.push_back("bending toward the east (no side said)");
        }
    }
    // round plans
    const bool capsulePlan = w.has({"capsule plan", "capsule-shaped", "capsule shaped", "胶囊形", "胶囊平面"});
    if (const size_t at = w.find({"rounded corner", "round corner", "rounded plan", "soft corner", "corners rounded", "圆角", "角稍圆", "角圆", "倒圆"}); at != std::string::npos) {
        Num* r = w.nearest("m", at);
        if (!r) r = w.nearest("mm", at);
        const double rad = r ? modelLength(*r, M) : 4 * M;
        if (!r) R.notes.push_back("corners rounded by 4 m (no radius said)");
        ops.push_back({at, "round " + num(rad)});
        R.read.push_back("rounded corners");
    } else if (capsulePlan) {
        ops.push_back({w.find({"capsule", "胶囊"}), "round shape=capsule"});
        R.read.push_back("a capsule plan");
    } else if (const size_t at2 = w.find({"oval", "elliptical", "ellipse", "椭圆"}); at2 != std::string::npos) {
        ops.push_back({at2, "round shape=ellipse"});
        R.read.push_back("an elliptical plan");
    }
    // roofs: walkable ramps, warped pulls, a sloped roof left open
    const size_t walk = w.find({"walkable", "walk up", "walk onto", "walk on", "can walk", "you can walk", "people can walk", "能走", "可上人", "可以走", "走上去", "上人"});
    const size_t warp = w.find({"warped", "saddle", "hyperbolic", "hypar", "翘曲", "马鞍", "双曲"});
    const size_t sloped = w.find({"sloped roof", "sloping roof", "slope roof", "pitched roof", "slanted roof", "ramp", "斜屋面", "斜屋顶", "坡屋面", "坡屋顶", "坡道", "斜坡"});
    const size_t pulled = w.find({"pulled up", "pull up", "pulled corner", "拉起"});
    if (warp != std::string::npos || pulled != std::string::npos) {
        const size_t at = std::min(warp, pulled);
        if (warp != std::string::npos || big)
            ops.push_back({at, walk != std::string::npos ? "pull heights=SW=0.35/SE=0.6/NE=1/NW=0.5" : "pull heights=SW=0.05/SE=0.3/NE=1/NW=0.15"});
        else {
            const Dir* d = w.dirNear(at);
            ops.push_back({at, "pull low=" + L(8) + " toward=" + (d ? d->word : std::string("NE"))});
        }
        R.read.push_back(warp != std::string::npos ? "a warped roof (its corners at different heights)" : "a corner pulled up");
        if (walk != std::string::npos)
            R.notes.push_back("a warped roof is walkable only where it is no steeper than 1:12: the answer gives its steepest slope; check checks=[\"curved\"] says where");
    } else if (walk != std::string::npos || sloped != std::string::npos) {
        const size_t at = std::min(walk, sloped);
        Num* s = w.nearest("slope", at, 40, 60);
        const Dir* d = w.dirNear(at, 40, 60);
        if (walk == std::string::npos && !s) {
            askOnce("what kind of sloped roof: a plane people can walk up (1:12), a steeper plane, or a warped roof?",
                    {"say=\"a walkable sloped roof rising north\" (ramp 1:12)", "ops=\"ramp 1:6 toward=N\" (steeper, not walkable)",
                     "say=\"a warped roof\" (pull heights=: a hyperbolic paraboloid)"});
        } else {
            const double slope = s ? s->v : 1.0 / 12;
            ops.push_back({at, "ramp 1:" + num(std::round(1 / slope * 100) / 100) + " toward=" + (d ? d->word : std::string("N")) +
                                   (endHeight ? " low=" + num(*endHeight) : std::string())});
            R.read.push_back(std::string(walk != std::string::npos ? "a walkable" : "a") + " sloped roof 1:" + num(std::round(1 / slope * 100) / 100));
            if (!d) R.notes.push_back("the roof rises toward the north (no side said: say \"rising east\" ...)");
            if (walk != std::string::npos && slope > 1.0 / 12 + 1e-9)
                R.notes.push_back("1:" + num(1 / slope) + " is steeper than 1:12: MassForm says it is not walkable");
        }
    }
    // pixel stacking
    if (const size_t at = w.find({"pixel", "像素"}); at != std::string::npos) {
        double cell = 5;
        if (Num* c = w.nearest("m", at, 20, 40)) cell = c->v;
        const bool noRandom = w.has({"not random", "no random", "不是随机", "不要随机", "非随机"});
        if (noRandom) R.read.push_back("no random cells");
        R.pixelCell = cell * M;
        ops.push_back({at, "pixel " + L(cell) + " rule=view/sun/push" + std::string(noRandom ? "" : "/random") + " share=0.06 by=void toward=S push=" + L(cell / 2) +
                               " seed=4 colours=#e8562a/#e8562a/#f0a830/#86b05a/#f3f1ec"});
        R.read.push_back("pixel-stacked, " + num(cell) + " m cells (a view through, terraces to the sun, cells pushed out, coloured by the carving)");
        if (!mvrdv && R.style.empty()) R.style = "mvrdv";
    }
    // stacked boxes
    if (stacked) {
        const size_t at = w.find({"stack", "叠", "摞"});
        int count = 3;
        for (Num& n : w.nums)
            if (!n.used && n.unit.empty() && n.v >= 2 && n.v <= 12 && n.at + 30 > at && n.at < at + 30) count = int(n.v), n.used = true;
        const bool tilt = w.has({"lean", "tilt", "倾斜", "歪"});
        ops.push_back({at, "stack " + std::to_string(count) + " angle=8 shift=" + L(7) + " scale=0.8" + (tilt ? " tilt=14" : "")});
        R.read.push_back(std::to_string(count) + " stacked boxes" + (tilt ? ", leaning" : ""));
    }
    std::stable_sort(ops.begin(), ops.end(), [](const Said& a, const Said& b) { return a.at < b.at; });
    // pixel and stack make cells / boxes: they go first, the rest of the ops after them is refused by MassForm when it
    // cannot be made (said back).
    for (const Said& s : ops) R.ops.push_back(s.op);

    // ---- 59D forms
    const bool ribbonWords = w.has({"ribbon", "band", "continuous shell", "from the ground", "ground to roof", "up from the ground", "over the roof",
                                    "带子", "连续壳", "从地面", "翻上屋顶", "一条带"});
    const bool flowing = w.has({"flowing", "flow", "fluid", "streamlined", "流动", "流线", "流畅"});
    // Card 59G: 59D2's forms said: sweep (one swept volume, Hadid's later way), peak (a mountain), cluster (Gehry's
    // volumes); and flow low at both ends and high in the middle (scoring 59E-2's cultural centre had no way to say it).
    const bool sweepWords = w.has({"swept", "sweeping", "sweep", "扫掠", "一气呵成", "流线体", "一体的流线"});
    const bool peakWords = w.has({"mountain", "peak", "like a hill", "hill-like", "山峰", "像山", "山一样", "山形", "群山", "峰", "ma yansong", "马岩松"});
    const bool clusterWords = w.has({"cluster", "clustered", "一簇", "成簇", "簇", "挤在一起", "攒在一起"});
    const bool crumpleWords = w.has({"crumple", "crumpled", "crinkle", "crushed", "wrinkled", "皱", "揉"});
    const bool endsWords = w.has({"low at both ends", "low at the ends", "lower at the ends", "lower at both ends", "both ends low", "ends low", "high in the middle",
                                  "higher in the middle", "highest in the middle", "rising in the middle", "humped", "hump", "arched", "两头低", "两头收低",
                                  "两头矮", "两端低", "两端收低", "两头落下", "中间高", "中间鼓起", "中间隆起", "中间拱起", "中间最高", "拱起"});
    const bool driftWords = w.has({"drift", "sway", "to one side", "toward one side", "lean to a side", "飘", "偏向一边", "往一边", "偏一边"});
    const std::string swayText = driftWords || hadid ? " sway=" + L(5) : std::string();
    if (ribbonWords) addForm("ribbon", "ribbon rise=1 width=1.1 thickness=" + L(0.9) + " twist=12", "a ribbon from the ground over the roof (form ribbon)");
    else if (hadid && early) addForm("shards", "shards count=4 angle=12 overshoot=0.5", "Hadid's early sharp blades (form shards)");
    else if (sweepWords || hadid)
        addForm("sweep", "sweep", "one swept volume: ground, walls and roof one surface, rising out of the ground at one end (form sweep)");
    else if (flowing || endsWords) {
        if (endsWords)
            addForm("flow", "flow swell=0.12" + swayText + " waves=1 ends=0.4 top=0.9", "flowing, low at both ends and high in the middle (form flow ends=0.4)");
        else if (R.tower || w.has({"mass", "volume", "体块", "形体", "体量"}))
            addForm("flow", "flow sections=6 swell=0.12 sway=" + L(5) + " waves=1 top=0.85 twist=20", "flowing (form flow: rounded, swelling, swaying sections)");
        else
            askOnce("flowing as one smooth mass, or as one ribbon rising from the ground over the roof?",
                    {"form=\"flow sections=6 swell=0.12 sway=" + L(5) + " top=0.85\" (one flowing mass)",
                     "form=\"flow swell=0.12 ends=0.4 top=0.9\" (one flowing mass, low at both ends, high in the middle)",
                     "form=\"sweep\" (one swept volume rising out of the ground at one end)",
                     "form=\"ribbon rise=1 width=1.1 thickness=" + L(0.9) + "\" (a ribbon over a glass body)"});
    }
    if (hadid && R.style.empty()) R.style = late ? "zaha-hadid-late" : early ? "zaha-hadid-early" : "zaha-hadid";
    if (peakWords) {
        addForm("peak", "peak" + std::string(driftWords ? " sway=" + L(4) : ""), "a mountain narrowing to a small top (form peak)");
        if (w.has({"ma yansong", "马岩松"}) && R.style.empty()) R.style = "ma-yansong";
    }
    if (crumpleWords) {
        addForm("crumple", "crumple blocks=3 softness=0.8 variation=0.7 amount=0.05 fold=0.45 billow=0.5 panel=" + L(3) + " seed=2",
                "crumpled metal panels (form crumple: folds and billows; panels cold-bent or folded)");
    } else if (clusterWords || gehry) {
        addForm("cluster", "cluster", "a cluster of volumes, each in a few large billowing panels (form cluster)");
    }
    if (gehry && R.style.empty()) R.style = "frank-gehry";
    if (w.has({"blob", "pebble", "团块", "卵石", "软体"})) addForm("blob", "blob softness=0.8", "a soft blob (form blob)");
    if (w.has({"shell roof", "thin shell", "shell on", "薄壳", "壳屋面", "壳顶"}) && !ribbonWords) {
        int sup = 0;
        if (const size_t at = w.find({"support", "支点", "支座"}); at != std::string::npos)
            for (Num& n : w.nums)
                if (!n.used && n.unit.empty() && n.at + 20 > at && n.at < at + 20) sup = int(n.v), n.used = true;
        addForm("shell", "shell" + (sup >= 3 ? " supports=" + std::to_string(sup) : std::string()), "a thin shell roof (form shell)");
    }
    if (w.has({"shard", "blade", "sharp", "碎片", "刀片", "尖片", "锐角"}) && !(hadid && early)) addForm("shards", "shards", "shards (form shards)");
    if (w.has({"floor plate", "thin plate", "plates", "sanaa", "薄板"})) addForm("plate", "plate", "plates standing out at each floor (form plate)");
    if ((w.has({"capsules", "metabolis", "新陈代谢", "胶囊"}) && !capsulePlan)) addForm("capsules", "capsules", "capsules plugged on cores (form capsules)");
    if (forms.size() > 1) {
        std::vector<std::string> c;
        for (const auto& k : forms) c.push_back("form=\"" + k + "\"");
        askOnce("one form at a time: which one?", c);
    }
    if (oma && R.style.empty()) R.style = "rem-koolhaas";
    if (big && R.style.empty()) R.style = "big-bjarke-ingels";
    if (!R.style.empty()) R.read.push_back("style " + R.style + " (for the building's storeys, windows and materials)");
    return R;
}

// Card 58H (batch46 line 253): whether the words are about architecture at all (a building, its mass, its floors), so an
// intent with no op= is read as op=mass only then; a sculpture's or an object's words are not.
bool namesArchitecture(const std::string& text)
{
    const Reading r = read(text, 1000);
    if (r.building || r.tower || !r.function.empty() || r.storeys || !r.style.empty()) return true;
    std::string t = text;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    static const char* const words[] = {
        "building", "tower", "house", "housing", "office", "museum", "pavilion", "facade", "façade", "storey", "story",
        "stories", "floor", "roof", "apartment", "hotel", "school", "library", "stadium", "massing", "mass", "skyscraper",
        "block", "residential", "retail", "hall", "terminal", "theatre", "theater", "church", "villa", "podium",
        "楼", "建筑", "塔", "住宅", "办公", "博物馆", "展馆", "屋顶", "屋面", "体块", "立面", "层", "酒店", "学校", "图书馆", "体育馆"};
    for (const char* w : words) {
        const std::string k = w;
        for (size_t at = t.find(k); at != std::string::npos; at = t.find(k, at + 1)) {
            const bool ascii = static_cast<unsigned char>(k[0]) < 0x80;
            if (!ascii) return true;
            // Whole English words (block, not blocky's start? "blocky" counts too: a word starting with it).
            const bool startOk = at == 0 || !std::isalpha(static_cast<unsigned char>(t[at - 1]));
            if (startOk) return true;
        }
    }
    return false;
}

}  // namespace dn::arch::mass::say

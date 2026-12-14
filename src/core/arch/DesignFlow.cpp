// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74D: the AI design flow's plain part (DesignFlow.h).
#include "core/arch/DesignFlow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <mutex>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <set>

#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleLookup.h"
#include "core/arch/ArchStylePhrase.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/StyleMoves.h"
#include "opennurbs.h"

namespace dn::arch::design_flow {

namespace dm = dn::arch::design_moves;
namespace st = dn::arch::style;
namespace mv = dn::arch::moves;
namespace bld = dn::arch::building;
namespace lookup = dn::arch::lookup;
using Json = dn::json::Value;

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", std::round(v * 100) / 100);
    return b;
}

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

bool saysAny(const std::string& t, std::initializer_list<const char*> words)
{
    for (const char* w : words)
        if (t.find(w) != std::string::npos) return true;
    return false;
}

// Card 74K: the quiet public building's window ratio (solid walls, upright punched windows), and below what window ratio
// built walls hide a light signature.
constexpr double kQuietWindowRatio = 0.3, kHidingWindowRatio = 0.5;  // a column forest or open sides want a hall mostly of glass or open (74K: zhang-ke at 0.36 read as a stone mass round the terminal's columns)

std::string join(const std::vector<std::string>& v, const char* sep = ", ")
{
    std::string o;
    for (const auto& x : v) o += (o.empty() ? "" : sep) + x;
    return o;
}

// The programme a type is built for when the words give no size: what it is called, its footprint, storeys, heights.
// Card 74I: its kind for the moves (empty: the typology read), the words find_styles reads it by, whether its signature is
// a typology move (a public programme), whether it is a monument (domes and pediments fit), and the reading of cases
// that would give the library its own moves.
struct Programme {
    const char* what;
    double w, d;
    int storeys;
    double ground, storey;
    const char* kind = "";
    const char* typeWords = "";
    bool led = false, monument = false;
    const char* reading = "";
    // card 74K: `own`: its signature is a move the library's cases wrote for this programme (tried first: a terminal's
    // columns, a market's open sides, a chapel's lantern); `glass`: a curtain wall fits it (a terminal, a station, a
    // shelter): other public programmes get the quiet default, solid walls with upright punched windows
    bool own = false, glass = false;
};

// The kind of building the words and the typology say, most specific first.
Programme programmeOf(const std::string& t, const std::vector<std::string>& ty)
{
    // card 74C1: an old industrial building (kept and converted)
    if (saysAny(t, {"厂房", "仓库", "工厂", "warehouse", "factory", "mill ", "freight shed"})) return {"an old industrial building", 36, 16, 2, 4.5, 4.5};
    // small public shelters, by their words: the programme is small and mostly open
    if (saysAny(t, {"bus stop", "bus shelter", "tram stop", "公交站", "候车", "车站亭"}))
        return {"a bus shelter (a small pavilion)", 7, 2.4, 1, 2.8, 2.8, "", "bus stop", false, false, "bus and tram shelters", true, true};
    if (saysAny(t, {"kiosk", "售货亭", "报亭"})) return {"a kiosk (a small pavilion)", 4, 3, 1, 3.0, 3.0, "", "pavilion", false, false, "kiosks", false, true};
    // card 74F: the usual programmes the 20 briefs named (types the typology words alone size wrongly); card 74I: a
    // metro entrance is a shelter (pavilion moves, not a public building's), a footbridge a bridge (no moves yet)
    // card 74C7: a station or metro hall (not its entrance) is a long hall under one roof on a column grid
    if (saysAny(t, {"metro station", "subway station", "station hall", "metro hall", "railway station", "train station", "地铁站大厅", "地铁站厅", "地铁枢纽", "交通枢纽", "火车站", "高铁站", "车站大厅"}) &&
        !saysAny(t, {"entrance", "出入口", "入口", "地铁口"}))
        return {"a station hall (one big roof on a grid of columns)", 80, 30, 1, 10, 10, "", "station terminal", true, false, "stations and metro halls (a forest of columns under one roof)", true, true};
    if (saysAny(t, {"地铁", "metro entrance", "subway entrance", "underground entrance", "station entrance"}))
        return {"a metro entrance (a small shelter over the stairs)", 12, 6, 1, 4.0, 4.0, "pavilion", "metro", false, false,
                "metro entrances (a glass or metal hood, a folded plate over the stairs)", true, true};
    if (saysAny(t, {"步行桥", "人行桥", "天桥", "廊桥", "footbridge", "pedestrian bridge", "foot bridge"}))
        return {"a footbridge (built as a long, low covered span: no bridge moves in the library)", 40, 4, 1, 3.0, 3.0, "bridge", "footbridge", false, false,
                "footbridges and covered bridges (an arch, a truss, a roofed walk)"};
    if (saysAny(t, {"清真寺", "礼拜寺", "礼拜殿", "清真", "mosque", "masjid", "prayer hall", "jami "}))  // card 74C7; card 74K: its synonyms
        return {"a mosque (a low prayer hall)", 30, 24, 1, 7.0, 7.0, "", "mosque prayer hall", true, false, "mosques (a low prayer hall on a column grid, a tower standing apart)", true};
    if (saysAny(t, {"教堂", "礼拜堂", "chapel", "church"}))
        return {"a chapel (one tall room)", 16, 9, 1, 8.0, 8.0, "", "chapel", true, false, "small chapels (one high light, a sloping roof)", true};
    if (saysAny(t, {"纪念馆", "纪念堂", "memorial"}))
        return {"a memorial hall", 30, 30, 1, 6.0, 6.0, "", "memorial", true, true, "memorials (sunk into the ground, a long ramp)", true};
    if (saysAny(t, {"幼儿园", "托儿所", "kindergarten", "nursery"}))
        return {"a kindergarten", 30, 16, 2, 3.6, 3.4, "", "kindergarten", true, false, "kindergartens (a cluster of small roofs, rooms round a play court)"};
    if (saysAny(t, {"学校", "小学", "中学", "school"}))
        return {"a school", 48, 18, 3, 4.2, 3.9, "", "school", true, false, "schools (classrooms stepped along a corridor, a court)", true};
    if (saysAny(t, {"图书馆", "library"})) return {"a library", 30, 20, 2, 4.5, 4.5, "", "library", true, true, "libraries (a reading room under one roof)", true};
    if (saysAny(t, {"博物馆", "美术馆", "museum", "gallery"}))
        return {"a museum", 40, 24, 2, 5.0, 5.0, "", "museum", true, true, "museums (top-lit rooms, a sequence of boxes)"};
    if (saysAny(t, {"菜市场", "市场", "market"}))
        return {"a covered market (one hall)", 40, 24, 1, 8.0, 8.0, "", "market", true, false, "markets (one big roof on slim columns)", true};
    if (saysAny(t, {"社区中心", "community centre", "community center"}))
        return {"a community centre", 24, 14, 2, 4.2, 3.8, "", "community centre", true, false, "community centres (a hall and rooms under one roof)"};
    if (!saysAny(t, {"tower", "塔楼", "高层", "大厦", "slab", "板楼", "板式"})) {  // a said form wins
        if (saysAny(t, {"酒店", "宾馆", "旅馆", "度假村", "hotel", "resort"}))
            return {"a hotel (a block of rooms)", 60, 16, 5, 4.5, 3.2, "", "hotel resort", true, false, "hotels (rooms with deep balconies, stepped terraces)"};
        if (saysAny(t, {"办公楼", "写字楼", "办公", "office"})) return {"an office building", 36, 16, 4, 4.2, 3.6, "", "office", false, false, "office buildings"};
    }
    if (has(ty, "pavilion")) return {"a pavilion", 14, 9, 1, 4.2, 4.2, "", "pavilion", false, false, "pavilions", false, true};
    // card 74C7: a terminal's signature is its structure (a column forest): led by a typology move
    if (has(ty, "long")) return {"a long hall (a terminal or station)", 100, 36, 2, 6, 6, "", "terminal station", true, false, "terminals and stations (a forest of columns under one roof)", true, true};
    if (has(ty, "tower") || has(ty, "point"))
        return {"a tower", 24, 24, 18, 4.2, 3.2, "", saysAny(t, {"办公", "office"}) ? "office tower" : "tower", false, false, "towers"};
    if (has(ty, "slab")) return {"a slab block", 30, 12, 6, 3.6, 3.0, "", saysAny(t, {"办公", "office"}) ? "office" : "housing", false, false, "slab blocks"};
    if (has(ty, "courtyard")) return {"a courtyard building", 30, 30, 2, 3.6, 3.3, "", "courtyard", false, false, "courtyard houses"};
    if (has(ty, "public")) return {"a public building", 40, 24, 3, 4.5, 4.2, "", "", true, false, "public buildings"};
    if (has(ty, "house") || has(ty, "low") || has(ty, "cluster")) {
        if (saysAny(t, {"民宿", "guesthouse", "guest house", "homestay", "b&b", "lodge", "客房"}))
            return {"a small house (a guesthouse)", 12, 9, 2, 3.6, 3.3, "", "guesthouse house", false, false, "guesthouses"};
        return {"a small house", 12, 9, 2, 3.6, 3.3, "", saysAny(t, {"villa", "别墅"}) ? "villa house" : "house villa", false, false, "houses"};
    }
    return {"a small building (nothing in the words says its type)", 16, 10, 3, 3.6, 3.3};
}

// Card 74J: the building's use (Building Rules' function) from the words and the programme's type words: a public
// programme public (no homes' balconies, its windows and storeys a public building's), a market retail, offices office,
// a hotel and homes residential; "" when nothing says (an old factory kept as it is). The words win over the programme
// (an old factory turned gallery is public: 74C1 gave it a housing wing).
std::string useOf(const std::string& t, const Programme& p)
{
    const std::string w = t + " " + lower(p.typeWords) + " " + lower(p.what);
    if (saysAny(w, {"纪念", "memorial", "教堂", "礼拜", "chapel", "church", "清真寺", "礼拜寺", "清真", "mosque", "masjid", "prayer", "幼儿园", "托儿所", "kindergarten", "nursery", "学校",
                    "小学", "中学", "school", "图书馆", "library", "博物馆", "美术馆", "展馆", "展览", "画廊", "museum", "gallery", "exhibition", "社区中心",
                    "community", "车站", "火车站", "地铁", "航站", "station", "terminal", "metro", "subway", "公交", "bus stop", "bus shelter", "候车", "桥",
                    "bridge", "亭", "pavilion", "kiosk", "剧场", "剧院", "theatre", "theater", "文化", "cultural", "civic", "市政"}))
        return "public";
    if (saysAny(w, {"菜市场", "市场", "集市", "market"})) return "retail";
    if (saysAny(w, {"办公", "写字楼", "office"})) return "office";
    if (saysAny(w, {"酒店", "宾馆", "旅馆", "度假村", "hotel", "resort", "民宿", "guesthouse", "guest house", "homestay", "住宅", "公寓", "housing",
                    "apartment", "flats", "villa", "别墅", "客房", "loft"}) ||
        std::regex_search(w, std::regex(R"(\bhouses?\b)")))  // a house, not a warehouse
        return "residential";
    return "";
}

// "30 x 12 m", "30×12米", "30 by 12 m": a footprint; "18 m tall", "高 18 米": a height.
bool sizeIn(const std::string& t, double& w, double& d, std::string& said)
{
    static const std::regex re(R"((\d+(?:\.\d+)?)\s*(?:m|米)?\s*(?:x|×|\*|by|乘)\s*(\d+(?:\.\d+)?)\s*(?:m\b|米))");
    std::smatch m;
    if (!std::regex_search(t, m, re)) return false;
    w = std::atof(m[1].str().c_str()), d = std::atof(m[2].str().c_str());
    said = m[0].str();
    return w > 0 && d > 0;
}

bool heightIn(const std::string& t, double& h, std::string& said)
{
    static const std::regex en(R"((\d+(?:\.\d+)?)\s*m\s*(?:tall|high))"), zh(R"(高\s*(\d+(?:\.\d+)?)\s*米)");
    std::smatch m;
    if (std::regex_search(t, m, en) || std::regex_search(t, m, zh)) {
        h = std::atof(m[1].str().c_str());
        said = m[0].str();
        return h > 0;
    }
    return false;
}

// Card 74C1: a number word ("两", "two", "2") as a count.
int countWord(const std::string& w)
{
    static const std::pair<const char*, int> kWords[] = {{"一", 1}, {"二", 2}, {"两", 2}, {"三", 3}, {"四", 4}, {"五", 5}, {"one", 1}, {"a ", 1}, {"an ", 1},
                                                         {"two", 2}, {"three", 3}, {"four", 4}, {"five", 5}};
    if (!w.empty() && std::isdigit(static_cast<unsigned char>(w[0]))) return std::atoi(w.c_str());
    for (const auto& [k, n] : kWords)
        if (w.rfind(k, 0) == 0) return n;
    return 0;
}

// Card 74C1: the existing building and how the new part meets it, from the words.
void readOldNew(const std::string& t, Brief& b)
{
    b.existing = saysAny(t, {"老厂房", "旧厂房", "老仓库", "旧仓库", "老楼", "旧楼", "老房", "旧房", "老宅", "老砖", "旧砖", "老建筑", "旧建筑", "历史建筑", "既有", "原有",
                             "保留原", "保留老", "保留旧", "老工厂", "旧工厂", "老厂", "旧厂", "老教堂", "老礼堂", "old warehouse", "old factory", "old building", "old house", "old school", "old church", "old chapel", "old shed", "old barn", "old mill", "old station", "old office", "old block", "old brick", "old stone", "existing", "historic", "heritage", "disused", "derelict",
                             "converted", "conversion"}) ||
                 (saysAny(t, {"厂房", "仓库"}) && saysAny(t, {"改成", "改为", "改造", "变成"}));
    if (!b.existing) return;
    // the storeys added: "加两层", "加建 2 层", "add two storeys"
    static const std::regex zh(R"(加(?:建)?\s*([一二两三四五\d]+)\s*层)"), en(R"(add(?:ing)?\s+(one|two|three|four|five|a |an |\d+)\s*(?:more\s+)?(?:storey|stories|story|floor|level))");
    std::smatch m;
    if (std::regex_search(t, m, zh) || std::regex_search(t, m, en)) b.newStoreys = countWord(m[1].str());
    if (b.newStoreys > 0 || saysAny(t, {"加层", "楼上加", "顶上加", "上面加", "上加建", "加高", "on top of", "rooftop extension", "storeys on", "floors on", "add a storey",
                                        "add a floor", "extra storey", "extra floor"}))
        b.relation = "stack";
    else if (saysAny(t, {"新屋顶", "加屋顶", "换屋顶", "新的屋顶", "加个屋顶", "加一个屋顶", "坡屋顶", "new roof", "a roof over"}))
        b.relation = "roof";
    else if (saysAny(t, {"套住", "包住", "外罩", "套上", "新表皮", "罩住", "wrap", "new skin", "envelope", "encase"}))
        b.relation = "wrap";
    else if (saysAny(t, {"立面", "山墙", "一面", "new facade", "new front", "new face", "gable end"}))
        b.relation = "face";
    else if (saysAny(t, {"室内", "内部", "内装", "插入", "里面", "interior", "insert", "inside"}))
        b.relation = "inside";
    else
        b.relation = "front_back";  // an extension, or a conversion that says nothing more: a new part beside the old one
    if (b.relation == "stack" && b.newStoreys <= 0) b.newStoreys = 2;
    b.finish = saysAny(t, {"石", "stone"}) ? "stone" : saysAny(t, {"混凝土", "concrete"}) ? "concrete" : saysAny(t, {"抹灰", "粉刷", "白墙", "render", "plaster", "stucco"}) ? "render" : "brick";
    b.heard.push_back("an existing building -> its mass tagged existing (" + b.finish + ", built in an existing manner; the style's moves go on the new part)");
    b.heard.push_back("old and new: " + b.relation +
                      (b.relation == "stack" ? " (" + std::to_string(b.newStoreys) + " new storeys on top)"
                       : b.relation == "front_back" ? " (a new part beside it, a glass link between)"
                       : b.relation == "wrap" ? " (a new glazed frame round one end)"
                       : b.relation == "face" ? " (one face replaced)"
                       : b.relation == "roof" ? " (only the roof new)"
                                              : " (an insertion inside)"));
}

// Card 74I: the last year a period text names (2026 for "present", "onward", "still built"); -1 when it names none.
int lastYear(const std::string& period)
{
    const std::string p = lower(period);
    if (saysAny(p, {"present", "onward", "still built", "today"})) return 2026;
    int last = -1;
    for (size_t i = 0; i + 4 <= p.size(); ++i)
        if ((i == 0 || !std::isdigit((unsigned char)p[i - 1])) && std::isdigit((unsigned char)p[i]) && std::isdigit((unsigned char)p[i + 1]) &&
            std::isdigit((unsigned char)p[i + 2]) && std::isdigit((unsigned char)p[i + 3]) && (i + 4 == p.size() || !std::isdigit((unsigned char)p[i + 4])))
            last = std::max(last, std::atoi(p.substr(i, 4).c_str()));
    return last;
}

}  // namespace

Brief read(const Given& g)
{
    Brief b;
    const std::string t = lower(g.say);
    const dm::Reading r = dm::readContext(g.say);
    b.heard = r.from;
    b.typology = !g.typology.empty() ? g.typology : r.typology;
    b.site = !g.site.empty() ? g.site : r.site;
    b.climate = !g.climate.empty() ? g.climate : r.climate;
    const Programme p = programmeOf(t, b.typology);
    b.what = p.what;
    b.typeWords = p.typeWords, b.typologyLed = p.led, b.monument = p.monument, b.nextReading = p.reading;
    b.function = useOf(t, p);  // card 74J
    // card 74K: a public programme that is not a hall of glass (a terminal, a station, a shelter) gets the quiet default:
    // solid walls with upright punched windows, not 59F's curtain wall (74J: a kindergarten came out a glass office)
    b.quiet = b.function == "public" && !p.glass;
    b.ownMoves = p.own;
    b.memorial = b.typeWords == "memorial";
    // a pool only where it belongs: a memorial, or a brief that names water for it ("a pool", "水池"; a river or the sea
    // is the site, not the pool)
    b.water = saysAny(t, {"水池", "水面", "倒影", "池塘", "水景", "一池", "pool", "pond", "water", "reflecting", "reflection", "fountain"});
    // never handed to another style: homes, guesthouses, hotels, kindergartens (74J: the resort hotel's style was traded
    // for a glass box, the kindergarten's for a neutral one)
    b.keepStyle = b.function == "residential" || b.typeWords.find("kindergarten") != std::string::npos ||
                  b.typeWords.find("hotel") != std::string::npos || b.typeWords.find("house") != std::string::npos;
    // card 74I: a metro entrance's moves are a shelter's, a footbridge's a bridge's (none yet), not a public building's
    if (*p.kind && g.typology.empty() && !(b.typology.size() == 1 && b.typology[0] == p.kind)) {
        b.heard.push_back(std::string(p.what) + " -> typology " + p.kind + " for its moves (not " + join(b.typology) + ")");
        b.typology = {p.kind};
    }
    if (b.typology.empty()) b.assumed.push_back("type: nothing in the words names one; built as " + std::string(p.what) + " (say it: a house, a slab block, a pavilion ...)");
    b.renovation = saysAny(t, {"改造", "翻新", "更新", "renovat", "retrofit", "refurbish", "makeover"});
    if (b.renovation) b.heard.push_back("改造 / renovation -> a renovation (the moves work on the existing block's skin)");
    b.groundStorey = p.ground, b.storeyHeight = p.storey;
    readOldNew(t, b);  // card 74C1
    // storeys: given, said, else the programme's (card 74C1: "加两层" counts the storeys added, not the old building's)
    const int saidStoreys = b.relation == "stack" && b.newStoreys > 0 && r.storeys == b.newStoreys ? 0 : r.storeys;
    b.storeys = g.storeys > 0 ? g.storeys : saidStoreys > 0 ? saidStoreys : 0;
    if (b.storeys <= 0) {
        b.storeys = p.storeys;
        b.assumed.push_back(std::to_string(b.storeys) + (b.storeys == 1 ? " storey" : " storeys") + " (" + p.what + ")");
    }
    // footprint
    std::string said;
    double w = 0, d = 0;
    if (g.width > 0 && g.depth > 0) w = g.width, d = g.depth;
    else if (sizeIn(t, w, d, said)) b.heard.push_back(said + " -> footprint " + num(w) + " x " + num(d) + " m");
    else w = p.w, d = p.d, b.assumed.push_back("footprint " + num(w) + " x " + num(d) + " m (" + p.what + "'s)");
    b.width = std::max(w, d), b.depth = std::min(w, d);
    // height
    double h = 0;
    if (g.height > 0) h = g.height;
    else if (heightIn(t, h, said)) b.heard.push_back(said + " -> height " + num(h) + " m");
    if (h > 0) {
        if (g.storeys <= 0 && r.storeys <= 0) {
            b.storeys = std::max(1, int(std::round((h - b.groundStorey) / b.storeyHeight)) + 1);
            if (!b.assumed.empty() && b.assumed.back().find("storey") != std::string::npos) b.assumed.pop_back();
            b.assumed.push_back(std::to_string(b.storeys) + " storeys in " + num(h) + " m");
        }
        b.height = h;
    } else {
        b.height = b.groundStorey + (b.storeys - 1) * b.storeyHeight;
        b.assumed.push_back("height " + num(b.height) + " m (ground storey " + num(b.groundStorey) + " m" +
                            (b.storeys > 1 ? ", the others " + num(b.storeyHeight) + " m" : std::string()) + ")");
    }
    // card 74K: the programme's storey heights fitted to the height made (a chapel's 8 m is one storey of 8 m), said on the
    // mass for Building Rules (public and retail ones: its own defaults by use would make two storeys of it)
    if (b.storeys == 1) b.groundStorey = b.storeyHeight = b.height;
    else if (b.storeys > 1 && b.height > 0) {
        const double sum = b.groundStorey + (b.storeys - 1) * b.storeyHeight;
        if (sum > 0) {
            const double k = b.height / sum;
            b.groundStorey *= k, b.storeyHeight *= k;
        }
    }
    if (b.site.empty()) b.assumed.push_back("site: not said (any; say riverside, slope, street, village ... to steer the moves)");
    if (b.climate.empty()) b.assumed.push_back("climate: not said (temperate)");
    return b;
}

bool saysExisting(const std::string& say, std::string* relation, std::string* finish, int* newStoreys)
{
    Brief b;
    readOldNew(lower(say), b);
    if (relation) *relation = b.relation;
    if (finish) *finish = b.finish;
    if (newStoreys) *newStoreys = b.newStoreys;
    return b.existing;
}

std::vector<std::string> massTags(const Brief& b)
{
    std::vector<std::string> t;
    if (b.function.empty()) return t;
    t.push_back("function:" + b.function);
    // the programme's storeys and their heights, for the uses Building Rules would size otherwise (a public building's 5.4
    // and 4.5 m: an 8 m chapel in two storeys); homes and offices keep Building Rules' own
    if ((b.function == "public" || b.function == "retail") && b.storeys > 0 && b.groundStorey >= 2 && b.storeyHeight >= 2) {
        t.push_back("storeys:" + std::to_string(b.storeys));
        t.push_back("ground_height:" + num(b.groundStorey));
        t.push_back("storey_height:" + num(b.storeyHeight));
    }
    if (b.quiet) {
        t.push_back("window:punched");
        t.push_back("window_ratio:" + num(kQuietWindowRatio));
    }
    return t;
}

StyleChoice chooseStyle(const Given& g, const Brief& b, const std::function<std::string(const std::string&)>& reject)
{
    StyleChoice s;
    if (!g.style.empty()) {
        s.id = g.style;
        s.why = "given";
        return s;
    }
    // a style the words name ("like Kengo Kuma", "徽派")
    const st::Reading r = st::readPhrase(g.say);
    if (!r.base.empty()) {
        s.id = r.base;
        s.why = "the words name it";
        return s;
    }
    if (!r.workStyle.empty()) {
        s.id = r.workStyle;
        s.why = "the words name a work of it";
        return s;
    }
    // card 74I: none named: find_styles on the words, the best style written for this type of building (its type word
    // matched, not only the site's), of the last hundred years or still built, and for its storeys
    if (!b.typeWords.empty()) {
        std::set<std::string> typeWords;
        for (const auto& term : lookup::queryTerms(b.typeWords))
            for (const std::string& w : term) typeWords.insert(w);
        const std::string query = g.say + " " + b.typeWords;
        std::string passed;
        // the first that fits; one whose own type and scale (typology: what it is for, its storeys and size) fit the
        // mass before one that says nothing of its scale (74I: a 12 x 9 m guesthouse in a style of stacked concrete
        // blocks came out a heavy block)
        std::string firstId, firstWhy;
        double firstScore = 0;
        for (const st::Found& f : st::find(query, {}, {}, {}, 25)) {
            if (f.id == "neutral" || f.id == "schema" || f.id == "previews") continue;
            std::vector<std::string> hits;
            if (f.why.rfind("matched ", 0) == 0) {
                const std::string h = f.why.substr(8);
                for (size_t a = 0, e; a < h.size(); a = e + 2) {
                    e = h.find(", ", a);
                    if (e == std::string::npos) e = h.size();
                    hits.push_back(h.substr(a, e - a));
                }
            }
            Json style;
            std::string why;
            if (!st::resolve(f.id, style, why)) continue;
            // the type word in the style's own name is a movement's name ("Prairie School"), not the building type
            const std::string name = lower(st::text(style, "about", "name") + " " + f.id);
            std::string typeHit;
            for (const std::string& h : hits)
                if (typeWords.count(h) && name.find(lower(h)) == std::string::npos) typeHit = h;
            const Json* tyl = dn::style::layerOf(style, "typology");
            const std::string tyWhat = tyl ? " " + lower(tyl->str("what")) + " " : std::string();
            if (typeHit.empty() && tyl)  // its typology says it is for this type ("small timber houses ... on stilts")
                for (const std::string& w : typeWords)
                    if ((unsigned char)w[0] < 0x80 && (tyWhat.find(" " + w + " ") != std::string::npos || tyWhat.find(" " + w + "s ") != std::string::npos))
                        typeHit = w;
            if (typeHit.empty()) {
                if (passed.empty()) passed = f.id + " (" + f.why + ": not the type)";
                continue;
            }
            const int last = lastYear(st::text(style, "about", "period"));
            if (last < 1925) {
                if (passed.empty()) passed = f.id + " (" + st::text(style, "about", "period") + ": a historic style)";
                continue;
            }
            if (const Json* ty = dn::style::layerOf(style, "typology")) {
                const double lo = ty->num("storeys_min", 0), hi = ty->num("storeys_max", 0);
                if ((lo > 0 && b.storeys < lo) || (hi > 0 && b.storeys > hi * 1.5 + 1)) {
                    if (passed.empty()) passed = f.id + " (written for " + num(lo) + "-" + num(hi) + " storeys)";
                    continue;
                }
            }
            // a tall building only in a style written for its height (74I: a 24-storey tower in a style of tilted
            // stacked blocks took 18 s and 1.5 GB to build)
            if (b.storeys > 12) {
                const Json* ty = dn::style::layerOf(style, "typology");
                if (!ty || ty->num("storeys_max", 0) < b.storeys) {
                    if (passed.empty()) passed = f.id + " (not written for " + std::to_string(b.storeys) + " storeys)";
                    continue;
                }
            }
            if (reject)  // card 74J: e.g. its walls would hide the signature
                if (const std::string no = reject(f.id); !no.empty()) {
                    if (passed.empty()) passed = f.id + " (" + no + ")";
                    continue;
                }
            const double sizeLo = tyl ? tyl->num("size_min", 0) : 0, sizeHi = tyl ? tyl->num("size_max", 0) : 0;
            const bool scaleFits = tyl && tyl->get("storeys_max") && sizeHi > 0 && b.width >= sizeLo * 0.8 && b.width <= sizeHi * 1.25;
            const std::string why1 = "find_styles \"" + query + "\": written for " + b.what + " (" + f.why + (typeHit.empty() ? "" : "; " + typeHit) + ")";
            if (scaleFits && (firstId.empty() || f.score >= 0.8 * firstScore)) {  // close to the best: its scale decides
                s.id = f.id;
                s.why = why1 + ", its type and scale fit the mass (" + num(sizeLo) + "-" + num(sizeHi) + " m, " + num(tyl->num("storeys_min", 1)) + "-" +
                        num(tyl->num("storeys_max", 1)) + " storeys)";
                return s;
            }
            if (firstId.empty()) firstId = f.id, firstWhy = why1, firstScore = f.score;
            else if (f.score < 0.8 * firstScore) break;
        }
        if (!firstId.empty()) {
            s.id = firstId;
            s.why = firstWhy;
            return s;
        }
        s.id = "neutral";
        s.why = "no style in the library is written for " + b.what + " (find_styles \"" + query + "\"" +
                (passed.empty() ? std::string(": nothing") : ": the best was " + passed) + "): a quiet base, so the signature moves carry the design";
        return s;
    }
    s.id = "neutral";
    s.why = "no style named and no type read: a quiet base, so the signature moves carry the design (find_styles for one: style=)";
    return s;
}

std::string slotOf(const std::string& id)
{
    const auto* e = dm::entry(id);
    if (!e) return {};
    const auto* steps = e->get("steps");
    if (!steps || !steps->isArray()) return "other";
    for (const auto& s : steps->items) {
        if (const auto* set = s.get("set")) {
            for (const auto& [path, v] : set->fields) {
                const std::string layer = path.substr(0, path.find('.'));
                if (layer == "site") return "ground";
                if (layer == "roof") return "roof";
                if (layer == "roles" || layer == "composition") return "mass";
                return layer;
            }
        }
        if (const mv::Info* i = mv::info(s.str("op"))) return i->group == "plan" ? "mass" : i->group;
    }
    return "other";
}

namespace {

// Card 74I: measures that change with the number of storeys (a terrace a storey, the floors' spread, a block cantilevered
// over the ones below, a twist: on six storeys it read otherwise than on 24 and took 7 s): their entries are tried at the
// full height.
bool heightBound(const Json& e)
{
    static const std::set<std::string> kByHeight = {"terraces", "floor_spread", "cantilever", "storeys", "eave_height", "curved_share"};
    if (const Json* c = e.get("check"); c && c->isArray())
        for (const Json& k : c->items)
            if (kByHeight.count(k.str("measure"))) return true;
    // a value drawn as a share of the height
    if (const Json* steps = e.get("steps"); steps && steps->isArray())
        for (const Json& s : steps->items)
            if (const Json* fit = s.get("fit"); fit && fit->isObject())
                for (const auto& [k, v] : fit->fields)
                    if (v.str("of") == "height") return true;
    return false;
}

// The trials made, by moves, style, size and seed (the options, a second call on the same brief, the dry run before the
// run try the same sets again).
std::mutex gTrialsLock;
std::map<std::string, Trial> gTrials;

}  // namespace

bool fullHeightTrial(const std::vector<std::string>& ids)
{
    for (const std::string& id : ids)
        if (const Json* e = dm::entry(id); e && heightBound(*e)) return true;
    return false;
}

Trial trial(const std::vector<std::string>& ids, const Brief& b, const std::string& styleId, int seed, bool full, bool measure)
{
    // the box tried: 3 storeys of the same plan (or the fewest the moves are for) unless a move's checks need them all
    const int storeys = std::max(1, b.storeys);
    full = full || storeys <= 3 || fullHeightTrial(ids);
    int least = 3;
    for (const std::string& id : ids)
        if (const Json* e = dm::entry(id))
            if (const Json* ap = e->get("applies"); ap && ap->get("storeys") && ap->get("storeys")->isArray() && !ap->get("storeys")->items.empty())
                least = std::max(least, int(ap->get("storeys")->items[0].n));
    const double height = full || least >= storeys ? b.height : b.height * double(least) / double(storeys);
    std::string key = styleId + "|" + std::to_string(seed) + "|" + num(b.width) + "x" + num(b.depth) + "x" + num(b.height) + "@" + num(height) + "|" + b.function + (b.quiet ? "q" : "") + num(b.groundStorey) + "/" + num(b.storeyHeight) + "|" + (measure ? "m|" : "");
    for (const std::string& id : ids) key += id + "+";
    {
        std::lock_guard<std::mutex> lock(gTrialsLock);
        if (auto it = gTrials.find(key); it != gTrials.end()) return it->second;
    }
    Trial t;
    t.height = height;
    auto keep = [&](const Trial& r) {
        std::lock_guard<std::mutex> lock(gTrialsLock);
        if (gTrials.size() > 2000) gTrials.clear();
        gTrials[key] = r;
        return r;
    };
    Json style;
    std::string why;
    if (!st::resolve(styleId, style, why)) return t.why = "style " + styleId + ": " + why, t;
    dm::MassSize size;  // the values are drawn for the real mass
    size.longSide = b.width, size.shortSide = b.depth, size.height = b.height;
    for (const std::string& id : ids) {
        const dm::Resolved r = dm::resolve(id, seed, Json(), size);
        if (!r.ok) return t.why = id + ": " + r.why, keep(t);
        Json next;
        if (!dm::applyTo(style, r, next, why)) return t.why = id + ": " + why, keep(t);
        style = std::move(next);
    }
    bld::Rules rules;
    rules.unit = 1;
    rules.detail = "simple";
    rules.units = "off";
    st::toRules(style, rules, [](const std::string&) { return false; });
    bld::Input in;
    in.function = b.function;  // card 74J: built for its use, as the mass tagged function: is
    // card 74K: and with what the mass is tagged with besides (massTags): the programme's storey heights, the quiet windows
    for (const std::string& tag : massTags(b)) {
        const size_t c = tag.find(':');
        const std::string k = tag.substr(0, c), v = tag.substr(c + 1);
        if (k == "ground_height") in.groundHeight = std::atof(v.c_str());
        else if (k == "storey_height") in.storeyHeight = std::atof(v.c_str());
        else if (k == "window") in.window = v;
        else if (k == "window_ratio") in.windowRatio = std::atof(v.c_str());
    }
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(b.width, 0), bld::Pt(b.width, b.depth), bld::Pt(0, b.depth)};
    in.height = height;
    const auto tr0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(in, rules, 0.001);
    if (std::getenv("DNURBS_74I_TRACE")) std::fprintf(stderr, "TRIAL %s %s %.1f m: %.2f s\n", styleId.c_str(), key.c_str(), height, std::chrono::duration<double>(std::chrono::steady_clock::now() - tr0).count());
    if (!B.ok) return t.why = B.why, keep(t);
    t.pieces = int(B.pieces.size());
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),      ON_3dPoint(b.width, 0, 0),      ON_3dPoint(b.width, b.depth, 0),      ON_3dPoint(0, b.depth, 0),
                       ON_3dPoint(0, 0, height), ON_3dPoint(b.width, 0, height), ON_3dPoint(b.width, b.depth, height), ON_3dPoint(0, b.depth, height)};
    const std::shared_ptr<const ON_Geometry> box(ON_BrepBox(c));
    for (const std::string& id : ids) {
        std::vector<std::string> bad;
        for (const auto& k : dm::checks(*dm::entry(id), B, {box}, 1))
            if (!k.pass) bad.push_back(k.measure + " = " + num(k.value) + (k.miss.empty() ? std::string() : " (" + k.miss + ")"));
        if (!bad.empty()) t.failing.push_back({id, bad});
    }
    // card 74K: what the building as built shows of the style (whether it hides a light or a ground signature)
    if (measure) {
        static const Json probe = [] {
            Json e = Json::object(), c = Json::array();
            for (const char* m : {"window_ratio", "court_share", "terraces", "wall_beyond_mass", "open_sides"}) {
                Json k = Json::object();
                k.set("measure", Json::string(m));
                k.set("min", Json::number(-1.0));
                c.push(k);
            }
            e.set("check", c);
            return e;
        }();
        for (const auto& k : dm::checks(probe, B, {box}, 1)) {
            if (k.measure == "window_ratio") t.windowRatio = k.value;
            else if (k.measure == "court_share") t.courtShare = k.value;
            else if (k.measure == "terraces") t.terraces = k.value;
            else if (k.measure == "wall_beyond_mass") t.wallBeyond = k.value;
            else if (k.measure == "open_sides") t.openSides = k.value;
        }
    }
    return keep(t);
}

namespace {

// Card 74F: the trials of one chooseMoves, by the move ids tried together (the options' picks try the same sets
// again), and how many builds one pick may try: on a 24-storey tower each trial is a whole building, and trying the
// thirty candidates one by one took over 90 s.
struct Trials {
    std::map<std::string, Trial> done;
    int budget = 0;  // builds left for this pick
};
constexpr int kTrialsPerPick = 8;

// Card 74I: a facade treatment (a skin, the walls' openings, the materials): on a school, a chapel or a hotel it is not a
// signature by itself (74F: board-formed-concrete-grid alone gave a plain grid building).
bool facadeSlot(const std::string& slot) { return slot == "skin" || slot == "wall" || slot == "materials" || slot == "elements"; }

// Card 74I: the civic-monument moves (a dome, a pediment): only for a monument's programme (74F: a dome on a two-storey
// community centre and on an office tower).
bool monumental(const std::string& id) { return id == "central-dome" || id == "freestanding-dome" || id == "front-pediment"; }

// Card 74J: a dome (central-dome, freestanding-dome: any move whose step is the dome op).
bool domeMove(const std::string& id)
{
    const Json* e = dm::entry(id);
    if (const Json* steps = e ? e->get("steps") : nullptr; steps && steps->isArray())
        for (const Json& s : steps->items)
            if (s.str("op") == "dome") return true;
    return false;
}

// Card 74J: domes only on a monument's programme or a mosque (74C4: the park pavilion got one); a pediment only on a
// monument.
bool monumentFits(const std::string& id, const Brief& b)
{
    if (!monumental(id) && !domeMove(id)) return true;
    if (b.monument) return true;
    return domeMove(id) && b.typeWords.find("mosque") != std::string::npos;
}

// Card 74J: a move that opens the building or lays a light roof over it (open sides, a thin roof on slim columns, a roof
// plane, a wavy roof, a column forest): a heavy style must not wall it in; a dome never sits on it (`columns` false: a
// column forest left out, a prayer hall of columns may carry one).
bool lightMove(const std::string& id, bool columns = true)
{
    static const std::set<std::string> kOps = {"thin_roof_slab", "roof_plane", "wavy_roof", "column_forest"};
    const Json* e = dm::entry(id);
    const Json* steps = e ? e->get("steps") : nullptr;
    if (!steps || !steps->isArray()) return false;
    for (const Json& s : steps->items) {
        if (kOps.count(s.str("op")) && (columns || s.str("op") != "column_forest")) return true;
        if (const Json* set = s.get("set"); set && set->isObject())
            for (const auto& [path, v] : set->fields)
                if (path == "composition.window" && v.isString() && v.s.find("open") != std::string::npos) return true;
    }
    return false;
}

// Card 74K: a light move that is a roof alone (a thin slab, a roof plane, a wavy roof): no column forest, no open sides.
bool roofOnly(const std::string& id)
{
    const Json* e = dm::entry(id);
    const Json* steps = e ? e->get("steps") : nullptr;
    if (!steps || !steps->isArray()) return false;
    for (const Json& s : steps->items) {
        if (s.str("op") == "column_forest") return false;
        if (const Json* set = s.get("set"); set && set->isObject())
            for (const auto& [path, v] : set->fields)
                if (path == "composition.window" && v.isString() && v.s.find("open") != std::string::npos) return false;
    }
    return true;
}

// Card 74J: a site element (a pool, a path, a sunken ring, a field of posts): the signature is on the ground round the
// building, which a style's terraces, courtyard or walls running out would cover.
bool siteMove(const std::string& id)
{
    static const std::set<std::string> kOps = {"reflecting_pool", "procession_path", "sunken_ring", "post_field", "name_wall", "arc_enclosure"};
    const Json* e = dm::entry(id);
    const Json* steps = e ? e->get("steps") : nullptr;
    if (steps && steps->isArray())
        for (const Json& s : steps->items)
            if (kOps.count(s.str("op"))) return true;
    return false;
}

// Card 74K: a reflecting pool (the reflecting_pool op): only for a memorial, or where the brief names water (74J: a pool
// chosen from "quiet" beside a kindergarten and a chapel read as a villa's swimming pool).
bool poolMove(const std::string& id)
{
    const Json* e = dm::entry(id);
    const Json* steps = e ? e->get("steps") : nullptr;
    if (steps && steps->isArray())
        for (const Json& s : steps->items)
            if (s.str("op") == "reflecting_pool") return true;
    return false;
}

bool poolFits(const std::string& id, const Brief& b) { return !poolMove(id) || b.memorial || b.water; }

// Card 74J (after 74C8): a move that takes the building below grade or sinks it (below_grade, an entrance cover over a
// stair hole): what stands above ground is no longer a facade to dress.
bool belowGrade(const std::string& id)
{
    const Json* e = dm::entry(id);
    const Json* steps = e ? e->get("steps") : nullptr;
    if (steps && steps->isArray())
        for (const Json& s : steps->items)
            if (s.str("op") == "below_grade" || s.str("op") == "entrance_cover") return true;
    return false;
}

// Card 74J (after 74C8): a move with an entrance cover (its own roof over the stair hole).
bool coversHole(const std::string& id)
{
    const Json* e = dm::entry(id);
    const Json* steps = e ? e->get("steps") : nullptr;
    if (steps && steps->isArray())
        for (const Json& s : steps->items)
            if (s.str("op") == "entrance_cover") return true;
    return false;
}

// Card 74I: a move made on an existing building (old and new parts): only for a renovation (it was picked for a new
// school and museum because their cases convert old ones).
bool onExisting(const std::string& id) { return id == "old-and-new-parts"; }

bool typeMisfitOf(const dm::Found& f)
{
    return std::any_of(f.misfits.begin(), f.misfits.end(), [](const std::string& m) { return m.rfind("typology", 0) == 0; });
}

// Greedy: the best candidates, no conflict, one a slot, `skip` left out; each tried on the brief's box with the ones
// before it (its checks pass, theirs still do).
std::vector<Pick> pickFrom(const dm::FindResult& fr, int count, const std::set<std::string>& skip, std::vector<std::string>* passed, const Brief& b,
                           const std::string& style, int seed, Trials& tried, const std::vector<Pick>& start = {},
                           const std::map<std::string, double>* sig = nullptr)
{
    std::vector<Pick> out = start;  // card 74I: a typology move put first
    std::set<std::string> slots;
    for (const Pick& p : out) slots.insert(p.slot);
    tried.budget = kTrialsPerPick;
    for (const dm::Found& f : fr.rows) {
        if (int(out.size()) >= count) break;
        if (skip.count(f.id)) continue;
        if (std::any_of(out.begin(), out.end(), [&](const Pick& p) { return p.id == f.id; })) continue;
        const auto* e = dm::entry(f.id);
        if (f.status == "needs_op") {
            if (passed)
                passed->push_back(f.id + ": the executor cannot make it yet (needs_op)" +
                                  (e && !e->str("workaround").empty() ? "; workaround: " + e->str("workaround") : std::string()));
            continue;
        }
        const bool written = sig && sig->count(f.id) && sig->at(f.id) >= 1;  // card 74J: its cases are this programme
        if (f.textScore <= 0 && !out.empty() && !written) continue;  // only the fit speaks for it
        if (!monumentFits(f.id, b)) {
            if (passed) passed->push_back(f.id + ": a monument's move, not for " + b.what);
            continue;
        }
        // card 74J: a dome never on an open building or a light roof (74C4: a dome on the open park pavilion)
        if (const auto light = std::find_if(out.begin(), out.end(), [&](const Pick& p) {
                return (domeMove(f.id) && lightMove(p.id, false)) || (lightMove(f.id, false) && domeMove(p.id));  // a hall of columns may
            });
            light != out.end()) {
            if (passed) passed->push_back(f.id + ": a dome does not sit on an open building or a light roof (" + light->id + ")");
            continue;
        }
        if (onExisting(f.id) && !b.renovation) {
            if (passed) passed->push_back(f.id + ": for an existing building (say renovation / 改造), this one is new");
            continue;
        }
        if (!poolFits(f.id, b)) {  // card 74K
            if (passed) passed->push_back(f.id + ": a pool only for a memorial or where the brief names water (beside " + b.what + " it reads as a swimming pool)");
            continue;
        }
        const std::string slot = slotOf(f.id);
        std::string clash;
        for (const Pick& p : out)
            if (dm::conflict(p.id, f.id)) clash = p.id;
        if (!clash.empty()) {
            if (passed) passed->push_back(f.id + ": conflicts with " + clash);
            continue;
        }
        if (slots.count(slot)) {
            std::string first;
            for (const Pick& p : out)
                if (p.slot == slot) first = p.id;
            if (passed) passed->push_back(f.id + ": a second " + slot + " move (" + first + " is the " + slot + "; one would hide the other)");
            continue;
        }
        // card 74J: no facade stacked onto a building whose signature is below grade (its building above ground taken
        // away or sunk: pivoting slats round the metro's stair hole read as a cage), nor, for a programme led by its
        // type, onto a ground or roof signature (a pool, a lantern, a roof plane carry it alone)
        if (belowGrade(f.id))  // the facade moves taken before it go
            for (auto it = out.begin(); it != out.end();)
                if (facadeSlot(it->slot) && (start.empty() || it->id != start.front().id)) {
                    if (passed) passed->push_back(it->id + ": a facade move does not go on a building whose signature is " + f.id + " (below grade)");
                    slots.erase(it->slot);
                    it = out.erase(it);
                } else {
                    ++it;
                }
        // an entrance cover is the roof over the stair hole: no second roof over it
        if (slot == "roof")
            if (const auto cover = std::find_if(out.begin(), out.end(), [](const Pick& p) { return coversHole(p.id); }); cover != out.end()) {
                if (passed) passed->push_back(f.id + ": a second roof move (" + cover->id + "'s entrance cover is the roof; one would hide the other)");
                continue;
            }
        if (facadeSlot(slot) && !out.empty()) {
            const auto under = std::find_if(out.begin(), out.end(), [](const Pick& p) { return belowGrade(p.id); });
            const Pick& first = out.front();
            const bool led = sig && (first.slot == "roof" || first.slot == "site" || first.slot == "ground");
            if (under != out.end() || led) {
                if (passed)
                    passed->push_back(f.id + ": a facade move does not go on a building whose signature is " +
                                      (under != out.end() ? under->id + " (below grade)" : first.id + " (its " + first.slot + ")"));
                continue;
            }
        }
        // a move for another type of building (the fit halved it) only when nothing else is left
        if (typeMisfitOf(f) && !fr.used.typology.empty()) {
            if (passed) passed->push_back(f.id + ": for another type (" + join(f.misfits, "; ") + ")");
            continue;
        }
        // step 5 before the model: does its signature show on this mass, with the moves before it?
        {
            std::vector<std::string> ids;
            for (const Pick& p : out) ids.push_back(p.id);
            ids.push_back(f.id);
            const std::string key = join(ids, "+");
            auto it = tried.done.find(key);
            if (it == tried.done.end()) {
                if (tried.budget <= 0) {
                    if (passed) passed->push_back(f.id + ": not tried (" + std::to_string(kTrialsPerPick) + " candidates were tried on this mass already)");
                    continue;
                }
                --tried.budget;
                it = tried.done.emplace(key, trial(ids, b, style, seed)).first;
            }
            const Trial& t = it->second;
            if (!t.why.empty() || !t.failing.empty()) {
                if (passed) {
                    std::string w = t.why;
                    for (const auto& [mid, bad] : t.failing) w += (w.empty() ? "" : "; ") + (mid == f.id ? std::string("its check ") : mid + "'s check ") + join(bad, ", ");
                    passed->push_back(f.id + ": tried on this mass, its signature does not show (" + w + ")");
                }
                continue;
            }
        }
        Pick p;
        p.id = f.id, p.status = f.status, p.slot = slot;
        std::string why = f.matched.empty() ? std::string("it fits the project") : f.matched.front();
        if (written) why = "its cases are " + b.what + " (found_by situation); " + why;  // card 74J
        if (!f.fits.empty()) why += "; fits " + join(f.fits);
        if (!f.pairsWith.empty()) why += "; pairs with " + join(f.pairsWith);
        p.why = why;
        if (e) {
            if (const auto* m = e->get("missing"); m && m->isArray())
                for (const auto& x : m->items) p.missing.push_back(x.str("op") + (x.str("what").empty() ? std::string() : ": " + x.str("what")));
            p.workaround = e->str("workaround");
        }
        out.push_back(std::move(p));
        slots.insert(slot);
    }
    return out;
}

// Card 74I: the type's signature when the words found only facade moves: the best mass, roof, ground or plan move for
// this type (words first, then the fit, then the moves written for fewer types), tried alone on the brief's box.
bool typologyMove(const dm::FindResult& fr, const Brief& b, const std::string& style, int seed, std::vector<std::string>* passed, Pick& out)
{
    std::vector<const dm::Found*> c;
    for (const dm::Found& f : fr.rows) {
        if (f.status == "needs_op" || !monumentFits(f.id, b) || !poolFits(f.id, b) || (onExisting(f.id) && !b.renovation) || facadeSlot(slotOf(f.id))) continue;
        if (typeMisfitOf(f) && !fr.used.typology.empty()) continue;
        if (std::any_of(f.misfits.begin(), f.misfits.end(), [](const std::string& m) { return m.find("storeys") != std::string::npos; })) continue;
        c.push_back(&f);
    }
    auto types = [](const std::string& id) {
        const Json* ap = dm::entry(id) ? dm::entry(id)->get("applies") : nullptr;
        const Json* t = ap ? ap->get("typology") : nullptr;
        return t && t->isArray() ? t->items.size() : size_t(99);
    };
    std::stable_sort(c.begin(), c.end(), [&](const dm::Found* x, const dm::Found* y) {
        if ((x->textScore > 0) != (y->textScore > 0)) return x->textScore > 0;
        if (x->textScore > 0 && x->textScore != y->textScore) return x->textScore > y->textScore;
        if (std::fabs(x->fit - y->fit) > 1e-9) return x->fit > y->fit;
        if (types(x->id) != types(y->id)) return types(x->id) < types(y->id);
        return x->id < y->id;
    });
    int tries = 0;
    for (const dm::Found* f : c) {
        if (++tries > 6) break;
        const Trial t = trial({f->id}, b, style, seed);
        if (!t.why.empty() || !t.failing.empty()) {
            if (passed) passed->push_back(f->id + ": tried as the type's signature, it does not show on this mass");
            continue;
        }
        out = Pick();
        out.id = f->id, out.status = f->status, out.slot = slotOf(f->id);
        out.why = (f->textScore > 0 && !f->matched.empty() ? f->matched.front() + "; " : std::string()) + "the type's signature: a " + out.slot +
                  " move for " + b.what + " (the words found only facade moves)" + (f->fits.empty() ? std::string() : "; fits " + join(f->fits));
        if (const Json* e = dm::entry(f->id)) out.workaround = e->str("workaround");
        return true;
    }
    return false;
}

// Card 74J: whether a phrase says a word: a Chinese word anywhere in it, an English one as a whole word (or its plural).
bool phraseSays(const std::string& phrase, const std::string& w)
{
    if (w.empty()) return false;
    if ((unsigned char)w[0] >= 0x80) return phrase.find(w) != std::string::npos;
    for (size_t at = phrase.find(w); at != std::string::npos; at = phrase.find(w, at + 1)) {
        const bool before = at == 0 || !std::isalnum((unsigned char)phrase[at - 1]);
        size_t e = at + w.size();
        if (e < phrase.size() && phrase[e] == 's') ++e;
        if (before && (e >= phrase.size() || !std::isalnum((unsigned char)phrase[e]))) return true;
    }
    return false;
}

// Card 74J: how much an entry is written for this programme: its situations (found_by.situation: "a small chapel",
// "纪念园、纪念馆", "a park pavilion") that name the programme's type (1 each; half more when the phrase also says another
// word of the brief, the site); 0 when none names the type. The cases decide it, not a table of types: the library's own
// phrases say which moves a chapel or a market took.
double typeSignature(const std::string& id, const std::vector<std::vector<std::string>>& typeTerms, const std::vector<std::vector<std::string>>& otherTerms)
{
    const Json* e = dm::entry(id);
    const Json* fb = e ? e->get("found_by") : nullptr;
    const Json* sit = fb ? fb->get("situation") : nullptr;
    if (!sit || !sit->isArray()) return 0;
    double s = 0;
    bool typed = false;
    // the first type word is the programme ("terminal" of "terminal station"): the others count 0.7
    auto says = [](const std::string& ph, const std::vector<std::vector<std::string>>& terms, bool first) {
        double best = 0;
        for (size_t i = 0; i < terms.size(); ++i)
            for (const std::string& x : terms[i])
                if (phraseSays(ph, x)) best = std::max(best, !first || i == 0 ? 1.0 : 0.7);
        return best;
    };
    for (const Json& p : sit->items) {
        if (!p.isString()) continue;
        const std::string ph = lower(p.s);
        const double t = says(ph, typeTerms, true), o = says(ph, otherTerms, false);
        s += t + (o > 0 ? (t > 0 ? 0.5 : 0.25) : 0.0);
        typed = typed || t > 0;
    }
    return typed ? s : 0;  // only a move whose cases name the type
}

// Card 74J: the find's rows with the moves written for this programme first (most phrases first, then as found), each
// marked so a move found by the programme alone still counts as found by the words.
dm::FindResult typeFirst(const dm::FindResult& fr, const Brief& b, const Given& g, std::map<std::string, double>& sig)
{
    const auto typeTerms = lookup::queryTerms(b.typeWords);
    std::vector<std::vector<std::string>> other;
    std::set<std::string> typeSet;
    for (const auto& t : typeTerms)
        for (const std::string& w : t) typeSet.insert(w);
    for (const auto& t : lookup::queryTerms(g.say))
        if (std::none_of(t.begin(), t.end(), [&](const std::string& w) { return typeSet.count(w); })) other.push_back(t);
    dm::FindResult out = fr;
    for (const dm::Found& f : fr.rows) {
        double& s = sig[f.id];
        s = typeSignature(f.id, typeTerms, other);
        // only a move that fits the building: not for another type or other storeys (74J: a deep metro station's funnel
        // void ranked first for a one-storey terminal), not waiting for its op; a partial one counts less
        const bool misfit = std::any_of(f.misfits.begin(), f.misfits.end(), [](const std::string& m) {
            return m.rfind("typology", 0) == 0 || m.find("storeys") != std::string::npos;
        });
        if (misfit || f.status == "needs_op" || !monumentFits(f.id, b) || !poolFits(f.id, b) || (onExisting(f.id) && !b.renovation) || s < 1) s = 0;
        else if (f.status == "partial") s *= 0.85;
    }
    std::stable_sort(out.rows.begin(), out.rows.end(), [&](const dm::Found& x, const dm::Found& y) { return sig[x.id] > sig[y.id]; });
    return out;
}

// The needs_op entries the words found (what the library would make once their ops exist).
std::string waiting(const dm::FindResult& fr)
{
    std::vector<std::string> w;
    for (const dm::Found& f : fr.rows)
        if (f.status == "needs_op" && f.textScore > 0 && w.size() < 3) {
            std::string ops;
            if (const Json* e = dm::entry(f.id))
                if (const Json* m = e->get("missing"); m && m->isArray())
                    for (const Json& x : m->items) ops += (ops.empty() ? "" : ", ") + x.str("op");
            w.push_back(f.id + (ops.empty() ? std::string() : " (waits for " + ops + ")"));
        }
    return join(w);
}

dm::FindResult findFor(const Given& g, const Brief& b)
{
    dm::Query q;
    q.words = g.say;
    q.typology = b.typology;
    q.site = b.site;
    q.climate = b.climate;
    q.storeys = b.storeys;
    q.limit = 80;  // card 74J: every entry, so one written for the programme is not cut
    return dm::find(q);
}

}  // namespace

Choice chooseMoves(const Given& g, const Brief& b, const std::string& style, int seed)
{
    Choice c;
    const int count = std::clamp(g.count, 1, 3);
    if (!g.moves.empty()) {
        for (const std::string& id : g.moves) {
            const auto* e = dm::entry(id);
            if (!e) {
                const std::string near = dm::nearestIds(id);
                c.why = "no design move \"" + id + "\"" + (near.empty() ? std::string() : " (" + near + ")") + "; find_moves finds them";
                return c;
            }
            if (e->str("status") == "needs_op") {
                c.why = id + " cannot be made yet (needs_op)" + (e->str("workaround").empty() ? std::string() : "; workaround: " + e->str("workaround"));
                return c;
            }
            for (const Pick& p : c.moves)
                if (dm::conflict(p.id, id)) {
                    c.why = id + " conflicts with " + p.id + "; choose one";
                    return c;
                }
            Pick p;
            p.id = id, p.status = e->str("status"), p.slot = slotOf(id), p.why = "given";
            if (const auto* m = e->get("missing"); m && m->isArray())
                for (const auto& x : m->items) p.missing.push_back(x.str("op"));
            p.workaround = e->str("workaround");
            c.moves.push_back(std::move(p));
        }
        return c;
    }
    // card 74J: a public programme or a pavilion tries first the moves whose cases are its type (the library's situations)
    std::map<std::string, double> sig;
    // card 74K: only the programmes whose own moves won their type (a terminal, a station, a market, a metro entrance, a
    // bus stop, a school, a library, a chapel, a memorial, a mosque); a museum, a community centre, a park pavilion, a
    // hotel and a kindergarten pick by the words as in 74I (74J's own-moves-first chose weaker ones for them)
    const bool typed = b.ownMoves;
    const dm::FindResult fr = typed ? typeFirst(findFor(g, b), b, g, sig) : findFor(g, b);
    const std::map<std::string, double>* sigp = typed ? &sig : nullptr;
    if (typed && !fr.rows.empty() && sig[fr.rows.front().id] >= 1) c.wanted = fr.rows.front().id;
    Trials tried;
    c.moves = pickFrom(fr, count, {}, &c.passed, b, style, seed, tried, {}, sigp);
    // card 74J: a facade move written for this programme (slits of light for a museum) is its signature by its cases: no
    // other type's roof is added for it (74I: a coffered canopy pressed down on the museum)
    const auto writtenFacade = std::find_if(c.moves.begin(), c.moves.end(), [&](const Pick& p) { return facadeSlot(p.slot) && sig.count(p.id) && sig[p.id] >= 1; });
    // card 74I: a public programme's signature is a typology move (a court, a roof, a broken-up mass), not a facade alone
    std::vector<Pick> start;
    if (b.typologyLed && writtenFacade != c.moves.end() && std::all_of(c.moves.begin(), c.moves.end(), [](const Pick& p) { return facadeSlot(p.slot); })) {
        const std::string waits = waiting(fr);
        c.note = "the library has no signature for " + b.what + " beyond " + writtenFacade->id + ", a facade move whose cases are this type; reading " + b.nextReading +
                 " would give it a mass or roof of its own" + (waits.empty() ? std::string() : "; found but not made yet: " + waits);
    } else if (b.typologyLed && std::all_of(c.moves.begin(), c.moves.end(), [](const Pick& p) { return facadeSlot(p.slot); })) {
        std::vector<std::string> facades;
        for (const Pick& p : c.moves) facades.push_back(p.id);
        const std::string waits = waiting(fr);
        Pick tp;
        if (typologyMove(fr, b, style, seed, &c.passed, tp)) {
            start.push_back(tp);
            c.moves = pickFrom(fr, count, {}, &c.passed, b, style, seed, tried, start, sigp);
            c.note = "the library has no move written for " + b.what + (facades.empty() ? std::string() : " (the words found only facade moves: " + join(facades) + ")") +
                     "; " + tp.id + " is a " + tp.slot + " move that fits its type. Reading " + b.nextReading + " would give it its own" +
                     (waits.empty() ? std::string() : "; found but not made yet: " + waits);
        } else {
            c.note = "the library has no signature for " + b.what + ": only facade moves fit it" + (facades.empty() ? std::string() : " (" + join(facades) + ")") +
                     ". Reading " + b.nextReading + " would give it one" + (waits.empty() ? std::string() : "; found but not made yet: " + waits);
        }
    }
    if (c.moves.empty()) {
        // card 74I: nothing fits this type (a footbridge): say so and build the style alone, not a wrong move
        if (!b.typology.empty()) {
            const std::string waits = waiting(fr);
            c.note = "no design move in the library fits " + b.what + " (typology " + join(b.typology) + "): built in the style alone" +
                     (b.nextReading.empty() ? std::string() : "; reading " + b.nextReading + " would give it moves") +
                     (waits.empty() ? std::string() : "; found but not made yet: " + waits);
            return c;
        }
        c.why = "no design move fits the words (find_moves with other words, or moves= by id)";
        return c;
    }
    // the options: each chosen move in turn swapped for the next candidate
    std::set<std::vector<std::string>> seen;
    auto idsOf = [](const std::vector<Pick>& v) {
        std::vector<std::string> o;
        for (const auto& p : v) o.push_back(p.id);
        return o;
    };
    seen.insert(idsOf(c.moves));
    for (size_t i = c.moves.size(); i-- > 0 && c.options.size() < 2;) {
        if (!start.empty() && c.moves[i].id == start[0].id) continue;  // the type's signature stays
        const std::vector<Pick> alt = pickFrom(fr, count, {c.moves[i].id}, nullptr, b, style, seed, tried, start, sigp);
        const auto ids = idsOf(alt);
        if (!alt.empty() && seen.insert(ids).second) c.options.push_back(ids);
    }
    return c;
}

std::string styleHides(const std::string& styleId, const std::vector<Pick>& moves, const Brief* b)
{
    std::string light, site;
    for (const Pick& p : moves) {
        if (light.empty() && lightMove(p.id)) light = p.id;
        if (site.empty() && siteMove(p.id)) site = p.id;
    }
    if (light.empty() && site.empty()) return {};
    Json style;
    std::string why;
    if (!st::resolve(styleId, style, why)) return {};
    // an op of the style's massing or moves layer (null: none)
    auto opOf = [&](const char* layer, std::initializer_list<const char*> ops) -> const Json* {
        const Json* l = dn::style::layerOf(style, layer);
        const Json* v = l ? l->get("ops") : nullptr;
        if (v && v->isArray())
            for (const Json& o : v->items)
                for (const char* op : ops)
                    if (o.str("op") == op) return &o;
        return nullptr;
    };
    auto hasOp = [&](const char* layer, std::initializer_list<const char*> ops) { return opOf(layer, ops) != nullptr; };
    std::vector<std::string> walls, ground;
    const Json* comp = dn::style::layerOf(style, "composition");
    const double wr = comp ? comp->num("window_ratio", 0) : 0;
    if (wr > 0 && wr < 0.25) walls.push_back("thick walls with few windows (window ratio " + num(wr) + ")");
    if (comp && (comp->str("window") == "none")) walls.push_back("walls with no windows");
    // a free form (shards, a twist ...) breaks the plan the columns or the open sides stand on (74J: the shards of an early
    // deconstructivist style over the terminal's column forest, 2.4 s a trial)
    if (const Json* ms = dn::style::layerOf(style, "massing"); ms && ms->get("form") && !ms->get("form")->str("kind").empty())
        walls.push_back("a free form (" + ms->get("form")->str("kind") + ") over the plan");
    // on the brief's mass (when given): a court only where the plan holds one, terraces only on more than one storey
    if (const Json* court = opOf("massing", {"courtyard"}); court && (!b || b->depth >= 2 * court->num("depth", 6) + 4))
        walls.push_back("a courtyard cut into the plan");
    if ((hasOp("massing", {"setback"}) || hasOp("moves", {"terraces"})) && (!b || b->storeys > 1)) walls.push_back("terraces stepping back");
    if (hasOp("moves", {"wall_plates", "ramp"})) ground.push_back("walls and ramps run out over the ground");
    std::vector<std::string> out;
    if (!light.empty() && !walls.empty()) out.push_back(join(walls) + " would wall in " + light);
    if (!site.empty() && !ground.empty()) out.push_back(join(ground) + " over " + site + "'s");
    return join(out, "; ");
}

std::string builtHides(const std::string& styleId, const std::vector<Pick>& moves, const Brief& b, int seed)
{
    std::string light, site;
    std::vector<std::string> ids;
    for (const Pick& p : moves) {
        ids.push_back(p.id);
        // a light signature at the ground (a column forest, open sides): walls can hide it; a roof (a thin slab, a roof
        // plane, a wavy roof) stands over the walls and shows whatever they are (74J: the museum's canopy traded its style)
        if (light.empty() && lightMove(p.id) && !roofOnly(p.id)) light = p.id;
        if (site.empty() && siteMove(p.id)) site = p.id;
    }
    if (light.empty() && site.empty()) return {};
    const Trial t = trial(ids, b, styleId, seed, false, true);
    if (!t.why.empty()) return {};
    std::vector<std::string> walls, ground;
    // an open hall (no wall or glass along its sides) has no facade to measure: nothing walls it in
    if (t.windowRatio >= 0 && t.windowRatio < kHidingWindowRatio && t.openSides < 1) walls.push_back("its walls as built are mostly solid (window ratio " + num(t.windowRatio) + ")");
    if (t.courtShare > 0.05) walls.push_back("a court is cut into the plan as built (" + num(100 * t.courtShare) + " % of it)");
    if (t.terraces >= 1 && b.storeys > 1) walls.push_back("its floors step back in terraces as built");
    // a free form is read from the style (the trial's box is no measure of it)
    Json style;
    std::string why;
    if (st::resolve(styleId, style, why))
        if (const Json* ms = dn::style::layerOf(style, "massing"); ms && ms->get("form") && !ms->get("form")->str("kind").empty())
            walls.push_back("a free form (" + ms->get("form")->str("kind") + ") over the plan");
    if (t.wallBeyond > 1) ground.push_back("its walls run " + num(t.wallBeyond) + " m out over the ground as built");
    std::vector<std::string> out;
    if (!light.empty() && !walls.empty()) out.push_back(join(walls) + ": they would wall in " + light);
    if (!site.empty() && !ground.empty()) out.push_back(join(ground) + ", over " + site + "'s");
    return join(out, "; ");
}

bool styleForMoves(const Given& g, const Brief& b, StyleChoice& s, Choice& c, int seed)
{
    // card 74K: homes, guesthouses, hotels and kindergartens keep the style find_styles chose (74J: the resort hotel's
    // traded for a glass box read as an office); the move it cannot make is passed over instead
    if (b.keepStyle) return false;
    // what the style must let show: the light or ground signature chosen, and the move written for this programme when
    // the style kept it from showing (74J: atelier-deshaus' roof hid the kindergarten's lantern). Card 74K: measured on
    // the building the style and the moves make (a trial build), not read from the style's layers.
    const std::string hides = builtHides(s.id, c.moves, b, seed);
    const bool wantedIn = c.wanted.empty() || std::any_of(c.moves.begin(), c.moves.end(), [&](const Pick& p) { return p.id == c.wanted; });
    std::string wantedWhy;
    if (!wantedIn) {
        const Trial t = trial({c.wanted}, b, s.id, seed);
        if (!t.why.empty() || !t.failing.empty()) wantedWhy = c.wanted + " (written for " + b.what + ") does not show in it";
    }
    if (hides.empty() && wantedWhy.empty()) return false;
    const std::string clash = hides.empty() ? wantedWhy : wantedWhy.empty() ? hides : hides + "; " + wantedWhy;
    // a style given or named stays: the clash said
    if (s.why == "given" || s.why.rfind("the words name", 0) == 0) {
        c.note += std::string(c.note.empty() ? "" : "; ") + "the style " + s.id + " may hide the signature (" + clash + "): another style= shows it better";
        return false;
    }
    std::vector<std::string> keep;  // the signature the new style must still give: the first light or ground move, the wanted one
    for (const Pick& p : c.moves)
        if (keep.empty() && (lightMove(p.id) || siteMove(p.id))) keep.push_back(p.id);
    if (!wantedWhy.empty()) keep.push_back(c.wanted);
    // first a style in which every move chosen still shows together; else one that gives the signature at least
    std::vector<std::string> all;
    if (wantedWhy.empty())
        for (const Pick& p : c.moves) all.push_back(p.id);
    bool together = all.size() > 1;
    std::map<std::string, std::string> said;  // by style and round: what shows answered
    auto shows = [&](const std::string& id) {
        const std::string key = id + (together ? "+" : "");
        if (auto it = said.find(key); it != said.end()) return it->second;
        std::string no;
        for (const std::string& k : keep) {
            const Trial t = trial({k}, b, id, seed);
            if (no.empty() && (!t.why.empty() || !t.failing.empty())) no = k + " does not show in it";
        }
        if (together && no.empty()) {
            const Trial t = trial(all, b, id, seed);
            if (!t.why.empty() || !t.failing.empty()) no = join(all, " and ") + " do not show together in it";
        }
        return said[key] = no;
    };
    const std::string old = s.id;
    // at most three styles tried on the mass a round (each a building: on a 100 m terminal the trials took 10 s), then
    // neutral
    constexpr int kStylesTried = 3;
    auto pick = [&] {
        int tried = 0;
        return chooseStyle(g, b, [&](const std::string& id) {
            if (++tried > kStylesTried) return std::string("not tried (") + std::to_string(kStylesTried) + " styles tried on the mass)";
            if (const std::string h = builtHides(id, c.moves, b, seed); !h.empty()) return h;  // card 74K: as built
            return shows(id);
        });
    };
    StyleChoice n = pick();
    if (together && !shows(n.id).empty()) together = false, n = pick();
    if (n.id == old || !shows(n.id).empty()) return false;
    Choice again = chooseMoves(g, b, n.id, seed);
    if (!again.why.empty() || again.moves.empty()) return false;
    for (const std::string& k : keep)
        if (std::none_of(again.moves.begin(), again.moves.end(), [&](const Pick& p) { return p.id == k; })) return false;
    n.why += "; " + old + " passed over: " + clash + " (the signature first, the style after it)";
    s = n;
    c = again;
    return true;
}

std::string readingText(const Brief& b, const StyleChoice& s, const Choice& c)
{
    std::string o = "Read: " + b.what + ", " + std::to_string(b.storeys) + (b.storeys == 1 ? " storey" : " storeys") + ", " + num(b.width) + " x " +
                    num(b.depth) + " m, " + num(b.height) + " m high" + (b.renovation ? ", a renovation" : "") +
                    (b.existing ? ", an existing building (" + b.finish + ") with a new part: " + b.relation +
                                      (b.relation == "stack" ? " " + std::to_string(b.newStoreys) + " storeys" : std::string())
                                : std::string());
    if (!b.function.empty()) o += "; use " + b.function + (b.function == "public" ? " (no homes' balconies)" : "");  // card 74J
    if (b.quiet) o += ", quiet walls (upright punched windows, not a curtain wall)";  // card 74K
    if (!b.site.empty()) o += "; site " + join(b.site);
    if (!b.climate.empty()) o += "; climate " + join(b.climate);
    o += ".\n";
    if (!b.heard.empty()) o += "heard: " + join(b.heard, "; ") + "\n";
    if (!b.assumed.empty()) o += "assumed (say it to change it): " + join(b.assumed, "; ") + "\n";
    o += "style: " + s.id + " (" + s.why + ")\n";
    o += "signature moves:\n";
    for (size_t i = 0; i < c.moves.size(); ++i) {
        const Pick& p = c.moves[i];
        o += "  " + std::to_string(i + 1) + ". " + p.id + " [" + p.status + ", " + p.slot + "] - why: " + p.why + "\n";
        if (!p.missing.empty()) o += "     not made yet: " + join(p.missing, "; ") + (p.workaround.empty() ? std::string() : " (workaround: " + p.workaround + ")") + "\n";
    }
    if (c.moves.empty()) o += "  (none)\n";
    if (!c.note.empty()) o += "note: " + c.note + "\n";
    if (!c.passed.empty()) {
        o += "passed over:\n";
        for (size_t i = 0; i < c.passed.size() && i < 6; ++i) o += "  - " + c.passed[i] + "\n";
    }
    return o;
}

}  // namespace dn::arch::design_flow

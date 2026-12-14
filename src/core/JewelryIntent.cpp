// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66G: one sentence, one piece (JewelryIntent.h).
#include "core/JewelryIntent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <regex>
#include <set>

#include "core/Jewelry.h"
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"

namespace dn::jewelry::intent {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmt(double v, int digits = 2)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    std::string s = b;
    while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.')) {
        const bool dot = s.back() == '.';
        s.pop_back();
        if (dot) break;
    }
    return s;
}

bool ascii(const std::string& s)
{
    for (unsigned char c : s)
        if (c >= 0x80) return false;
    return true;
}

// A name found in the sentence: where, how long, how sure (a name or id 3, an alias 2, a plain word 1).
struct Hit {
    size_t at = std::string::npos, len = 0;
    int score = 0;
    std::string id, said;
    bool found() const { return at != std::string::npos; }
};

// Whether `w` stands in `s` at `at` as a word (ASCII names: not inside a longer word; other scripts: anywhere).
bool wordAt(const std::string& s, size_t at, const std::string& w)
{
    if (!ascii(w)) return true;
    auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
    if (at > 0 && letter(s[at - 1]) && letter(w.front())) return false;
    const size_t end = at + w.size();
    // A plural "s" after an English name is the same word ("hoops", "studs").
    if (end < s.size() && letter(s[end]) && letter(w.back())) return s[end] == 's' && (end + 1 >= s.size() || !letter(s[end + 1]));
    return true;
}

// The best of these names in `s` outside the spans already taken: the longest, then the surest.
Hit best(const std::string& s, const std::vector<std::pair<std::string, std::pair<std::string, int>>>& names,
         const std::vector<std::pair<size_t, size_t>>& taken, const std::function<bool(const Hit&, const Hit&)>& tie = {})
{
    Hit out;
    for (const auto& [name, idScore] : names) {
        if (name.size() < 2) continue;
        for (size_t at = s.find(name); at != std::string::npos; at = s.find(name, at + 1)) {
            if (!wordAt(s, at, name)) continue;
            bool clash = false;
            for (const auto& [a, l] : taken)
                if (at < a + l && a < at + name.size()) clash = true;
            if (clash) continue;
            Hit h{at, name.size(), idScore.second, idScore.first, name};
            const bool better = !out.found() || h.len > out.len || (h.len == out.len && h.score > out.score) ||
                                (h.len == out.len && h.score == out.score && tie && tie(h, out));
            if (better) out = h;
        }
    }
    return out;
}

void addNames(std::vector<std::pair<std::string, std::pair<std::string, int>>>& names, const std::string& id, const Json& about)
{
    std::string spaced = id;
    std::replace(spaced.begin(), spaced.end(), '-', ' ');
    names.push_back({lower(id), {id, 3}});
    if (spaced != id) names.push_back({lower(spaced), {id, 3}});
    for (const char* k : {"name", "name_zh"}) {
        std::string n = about.str(k);
        // "Victorian cluster", "炸珠（金珠粒）", "After René Lalique (principles)": the name, and the part before brackets.
        if (n.empty()) continue;
        names.push_back({lower(n), {id, 3}});
        for (const char* open : {" (", "（", "("})
            if (const size_t b = n.find(open); b != std::string::npos && b > 0) names.push_back({lower(n.substr(0, b)), {id, 3}});
    }
    if (const Json* al = about.get("aliases"); al && al->isArray())
        for (const Json& a : al->items)
            if (!a.s.empty()) names.push_back({lower(a.s), {id, 2}});
}

const std::vector<std::pair<std::string, std::pair<std::string, int>>>& typeNames()
{
    static const auto n = [] {
        std::vector<std::pair<std::string, std::pair<std::string, int>>> v;
        for (const std::string& id : piece::typeIds()) addNames(v, id, piece::typeAbout(id));
        // Plain words for the common kinds (both languages), surer than a style's alias of the same word.
        const std::vector<std::pair<const char*, const char*>> more = {
            {"三石戒指", "three-stone"}, {"三石钻戒", "three-stone"}, {"three-stone ring", "three-stone"}, {"trilogy ring", "three-stone"},
            {"单钻", "solitaire"}, {"钻戒", "solitaire"}, {"engagement ring", "solitaire"}, {"订婚戒", "solitaire"}, {"求婚戒", "solitaire"},
            {"光环钻戒", "halo"}, {"群镶戒指", "cluster"}, {"永恒戒", "eternity"}, {"全圈排钻", "eternity"}, {"半圈排钻", "eternity-half"},
            {"印章戒指", "signet"}, {"wedding ring", "plain-band"}, {"结婚戒指", "plain-band"}, {"素圈戒指", "plain-band"},
            {"耳钉", "stud"}, {"耳圈", "hoop"}, {"圈圈耳环", "hoop"}, {"耳坠", "drop"}, {"耳线", "drop"},
            {"项圈", "collar"}, {"手镯", "bangle"}, {"手链", "tennis"}, {"胸针", "brooch"}, {"包镶吊坠", "bezel-pendant"}};
        for (const auto& [w, id] : more) v.push_back({lower(w), {id, 3}});
        return v;
    }();
    return n;
}

const std::vector<std::pair<std::string, std::pair<std::string, int>>>& styleNames()
{
    static const auto n = [] {
        std::vector<std::pair<std::string, std::pair<std::string, int>>> v;
        for (const std::string& id : styleIds()) {
            if (kindOfEntry(id) != "style") continue;
            Json st;
            std::string why;
            if (!styleLibrary().resolve(id, st, why)) continue;
            // The entry's own about (a child's names, not its parent's: Lalique is not "Art Nouveau").
            const Json* w = styleLibrary().written(id);
            const Json* a = w ? w->get("about") : nullptr;
            addNames(v, id, a ? *a : Json::object());
        }
        // "装饰艺术风格", "art deco style": the words people add.
        const std::vector<std::pair<const char*, const char*>> more = {{"装饰风", "art-deco"}, {"新艺术风格", "art-nouveau"}, {"维多利亚风格", "victorian"},
                                                                     {"爱德华风格", "edwardian"}, {"乔治风格", "georgian"}, {"复古风", "retro"},
                                                                     {"极简风", "minimal"}, {"花丝工艺", "filigree"}, {"錾刻工艺", "cn-chasing"}};
        for (const auto& [w, id] : more) v.push_back({lower(w), {id, 3}});
        return v;
    }();
    return n;
}

// The plainest type of each family, for a sentence that names only the family.
struct FamilyWord {
    const char* word;
    const char* family;
    const char* type;
};
const std::vector<FamilyWord>& familyWords()
{
    static const std::vector<FamilyWord> f = {
        {"ring", "ring", "solitaire"},        {"戒指", "ring", "solitaire"},       {"戒", "ring", "solitaire"},
        {"pendant", "pendant", "bezel-pendant"}, {"necklace", "pendant", "solitaire-pendant"}, {"吊坠", "pendant", "bezel-pendant"},
        {"挂坠", "pendant", "bezel-pendant"},  {"项链", "pendant", "solitaire-pendant"}, {"earrings", "earrings", "stud"},
        {"earring", "earrings", "stud"},      {"耳环", "earrings", "stud"},          {"耳饰", "earrings", "stud"},
        {"bracelet", "bracelet", "bangle"},   {"手环", "bracelet", "bangle"},        {"bangle", "bracelet", "bangle"},
        {"brooch", "brooch", "brooch"},       {"pin", "brooch", "brooch"},           {"胸花", "brooch", "brooch"}};
    return f;
}

// "1", "1.5", "一", "两", "半" ... before a unit.
double numberBefore(const std::string& s, size_t unitAt, size_t& from)
{
    size_t i = unitAt;
    while (i > 0 && s[i - 1] == ' ') --i;
    size_t j = i;
    while (j > 0 && (std::isdigit(static_cast<unsigned char>(s[j - 1])) || s[j - 1] == '.')) --j;
    if (j < i) {
        from = j;
        return std::atof(s.substr(j, i - j).c_str());
    }
    // A Chinese numeral (three bytes in UTF-8) or an English word.
    static const std::vector<std::pair<const char*, double>> words = {
        {"一点五", 1.5}, {"一个半", 1.5}, {"半", 0.5}, {"一", 1}, {"两", 2}, {"二", 2}, {"三", 3}, {"四", 4}, {"五", 5},
        {"half a", 0.5}, {"half", 0.5}, {"one", 1}, {"two", 2}, {"three", 3}, {"four", 4}, {"five", 5}, {"a", 1}};
    for (const auto& [w, v] : words) {
        const size_t n = std::string(w).size();
        if (i >= n && s.compare(i - n, n, w) == 0 && wordAt(s, i - n, w)) {
            from = i - n;
            return v;
        }
    }
    return 0;
}

}  // namespace

double widthForCarats(GemCut cut, double carats, const std::string& material)
{
    if (!(carats > 0)) return 0;
    double lo = 0.5, hi = 40;
    for (int i = 0; i < 60; ++i) {
        const double mid = 0.5 * (lo + hi);
        GemSpec g = standardGem(cut, mid);
        g.material = material;
        (gemCarats(g) < carats ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

std::string Parsed::command() const
{
    return "JewelryPiece " + piece::paramsText(params);
}

std::string Parsed::summary() const
{
    std::string s = typeName.empty() ? params.type : typeName;
    if (!styleName.empty()) s += " in the " + styleName + " style";
    std::string out = "Built: " + s;
    std::vector<std::string> said;
    if (centreMm > 0)
        said.push_back(carats > 0 ? fmt(carats) + " ct centre (" + fmt(centreMm) + " mm " + (params.values.count("cut") ? params.values.at("cut") : "Round") + ")"
                                  : fmt(centreMm) + " mm centre");
    if (params.values.count("metal")) said.push_back(params.values.at("metal"));
    if (params.values.count("ring_size")) said.push_back("ring size " + params.values.at("ring_size"));
    if (!said.empty()) {
        out += " (";
        for (size_t i = 0; i < said.size(); ++i) out += (i ? ", " : "") + said[i];
        out += ")";
    }
    out += ".";
    if (fabrication == "hand") out += " The style is hand-fabricated (sheet and wire), so its parts are made as drawn and checked for hand work.";
    if (!assumed.empty()) {
        out += " Assumed:";
        for (size_t i = 0; i < assumed.size(); ++i) out += (i ? ";" : "") + std::string(" ") + assumed[i];
        out += ".";
    }
    if (!unused.empty()) {
        out += " Not used:";
        for (size_t i = 0; i < unused.size(); ++i) out += (i ? ";" : "") + std::string(" ") + unused[i];
        out += ".";
    }
    return out;
}

Parsed parse(const std::string& sentence, const Given& given)
{
    Parsed p;
    p.sentence = sentence;
    const std::string s = lower(sentence);
    std::vector<std::pair<size_t, size_t>> taken;

    // ---- the style (first: its names are longer than the type words inside some of them, "Victorian cluster")
    // Two entries share a name (金银错: the general inlay and the Chinese one): a Chinese name in a Chinese sentence is the
    // Chinese entry's.
    auto tie = [](const Hit& a, const Hit& b) { return !ascii(a.said) && a.id.rfind("cn-", 0) == 0 && b.id.rfind("cn-", 0) != 0; };
    Hit styleHit, typeHit;
    if (!given.style.empty()) {
        const std::string id = styleLibrary().idByName(given.style);
        if (id.empty() || kindOfEntry(id) != "style") {
            p.why = "no jewelry style \"" + given.style + "\" (describe_style kind=jewelry lists the 35 styles)";
            return p;
        }
        styleHit.id = id;
        p.heard.push_back("style " + id + " (given)");
    } else {
        styleHit = best(s, styleNames(), taken, tie);
    }
    if (!given.type.empty()) {
        const std::string id = piece::typeIdOf(given.type);
        if (id.empty()) {
            p.why = "no jewelry type \"" + given.type + "\" (JewelryPiece List names the 26 types)";
            return p;
        }
        typeHit.id = id;
        p.heard.push_back("type " + id + " (given)");
    } else {
        typeHit = best(s, typeNames(), taken);
    }
    // One span read both ways ("群镶": the Victorian cluster style's alias and the cluster ring's name): the surer one
    // keeps it (a tie: the type), the other looks again elsewhere.
    if (styleHit.found() && typeHit.found() && styleHit.at < typeHit.at + typeHit.len && typeHit.at < styleHit.at + styleHit.len) {
        if (styleHit.score > typeHit.score) {
            taken.push_back({styleHit.at, styleHit.len});
            typeHit = best(s, typeNames(), taken);
        } else {
            taken.push_back({typeHit.at, typeHit.len});
            styleHit = best(s, styleNames(), taken, tie);
        }
    }
    taken.clear();
    if (styleHit.found()) taken.push_back({styleHit.at, styleHit.len}), p.heard.push_back("style " + styleHit.id + " (\"" + styleHit.said + "\")");
    if (typeHit.found()) taken.push_back({typeHit.at, typeHit.len}), p.heard.push_back("type " + typeHit.id + " (\"" + typeHit.said + "\")");
    std::string type = typeHit.id;
    if (type.empty()) {
        // A family word only ("an Art Deco ring", "花丝耳环").
        Hit fam;
        for (const FamilyWord& f : familyWords())
            for (size_t at = s.find(f.word); at != std::string::npos; at = s.find(f.word, at + 1)) {
                if (!wordAt(s, at, f.word)) continue;
                bool clash = false;
                for (const auto& [a, l] : taken)
                    if (at < a + l && a < at + std::string(f.word).size()) clash = true;
                if (!clash && (!fam.found() || std::string(f.word).size() > fam.len)) fam = Hit{at, std::string(f.word).size(), 1, f.type, f.word};
            }
        if (fam.found()) {
            type = fam.id;
            taken.push_back({fam.at, fam.len});
            p.assumed.push_back("the kind of " + piece::typeFamily(type) + ": " + type + " (the sentence said \"" + fam.said + "\" only; type= or a type's name picks another)");
        } else {
            type = "solitaire";
            p.assumed.push_back("a ring, the solitaire (no kind of piece was said; type= or a type's name picks another)");
        }
    }
    p.params.type = type;
    p.family = piece::typeFamily(type);
    p.typeName = piece::typeAbout(type).str("name", type);
    if (!styleHit.id.empty()) {
        Json st;
        std::string why;
        if (styleLibrary().resolve(styleHit.id, st, why)) {
            p.params.style = styleHit.id;
            p.styleName = dn::style::text(st, "about", "name", styleHit.id);
            p.fabrication = fabricationOf(st);
        }
    }
    const Json* T = piece::typeOf(type);
    const Json* tp = T ? T->get("params") : nullptr;
    auto typeHas = [&](const char* k) { return tp && tp->get(k) != nullptr; };
    auto typeValue = [&](const char* k) {
        const Json* v = tp ? tp->get(k) : nullptr;
        return !v ? std::string() : v->isNumber() ? fmt(v->n, 3) : v->s;
    };

    // ---- the stone's cut
    GemCut cut = GemCut::Round;
    bool cutSaid = false;
    {
        static const std::vector<std::pair<const char*, GemCut>> cuts = {
            {"round", GemCut::Round},       {"圆形", GemCut::Round},     {"圆钻", GemCut::Round},     {"oval", GemCut::Oval},
            {"椭圆", GemCut::Oval},          {"pear", GemCut::Pear},      {"梨形", GemCut::Pear},      {"水滴", GemCut::Pear},
            {"marquise", GemCut::Marquise}, {"马眼", GemCut::Marquise},  {"榄尖", GemCut::Marquise},  {"emerald cut", GemCut::Emerald},
            {"emerald-cut", GemCut::Emerald}, {"祖母绿切", GemCut::Emerald}, {"祖母绿形", GemCut::Emerald}, {"cushion", GemCut::Cushion},
            {"垫形", GemCut::Cushion},       {"枕形", GemCut::Cushion},   {"princess", GemCut::Princess}, {"公主方", GemCut::Princess},
            {"heart", GemCut::Heart},       {"心形", GemCut::Heart},     {"asscher", GemCut::Asscher}, {"radiant", GemCut::Radiant},
            {"雷迪恩", GemCut::Radiant},     {"trillion", GemCut::Trillion}, {"三角", GemCut::Trillion}};
        std::string word;
        if (!given.cut.empty()) {
            if (auto c = gemCutNamed(given.cut)) cut = *c, cutSaid = true, word = given.cut;
        } else {
            size_t bestAt = std::string::npos;
            for (const auto& [w, c] : cuts)
                if (const size_t at = s.find(w); at != std::string::npos && wordAt(s, at, w) && at < bestAt) bestAt = at, cut = c, cutSaid = true, word = w;
        }
        if (cutSaid) {
            if (typeHas("cut")) p.params.values["cut"] = gemCutName(cut), p.heard.push_back(std::string("cut ") + gemCutName(cut) + " (\"" + word + "\")");
            else p.unused.push_back(std::string("the ") + gemCutName(cut) + " cut (a " + type + " has no centre stone to cut)");
        }
    }

    // ---- the centre: carats or millimetres
    double carats = given.carat, mm = given.centre;
    if (!(carats > 0) && !(mm > 0)) {
        for (const char* unit : {"克拉", "carats", "carat", "cts", "ct"})
            for (size_t at = s.find(unit); at != std::string::npos && !(carats > 0); at = s.find(unit, at + 1)) {
                if (ascii(unit) && at + std::string(unit).size() < s.size() && std::isalpha(static_cast<unsigned char>(s[at + std::string(unit).size()]))) continue;
                size_t from = 0;
                std::string before = s.substr(0, at);
                while (!before.empty() && (before.back() == '-' || before.back() == ' ')) before.pop_back();
                const double v = numberBefore(before, before.size(), from);
                if (v > 0) carats = v;
            }
        if (!(carats > 0))
            for (const char* unit : {"毫米", "mm"})
                for (size_t at = s.find(unit); at != std::string::npos && !(mm > 0); at = s.find(unit, at + 1)) {
                    size_t from = 0;
                    const double v = numberBefore(s, at, from);
                    if (!(v > 0)) continue;
                    // Not a band's width or thickness ("band 2 mm wide", "戒臂宽 2 毫米").
                    const std::string near = s.substr(from >= 18 ? from - 18 : 0, std::min<size_t>(from, 18));
                    bool band = false;
                    for (const char* w : {"band", "width", "wide", "thick", "臂", "宽", "厚", "chain", "链"})
                        if (near.find(w) != std::string::npos) band = true;
                    if (!band) mm = v;
                }
    }
    if (carats > 0 || mm > 0) {
        if (!typeHas("centre")) {
            p.unused.push_back((carats > 0 ? fmt(carats) + " ct" : fmt(mm) + " mm") + " centre (a " + type + " has no centre stone)");
        } else {
            if (carats > 0) {
                mm = widthForCarats(cut, carats);
                p.carats = carats;
                p.heard.push_back("centre " + fmt(carats) + " ct: " + fmt(mm) + " mm " + gemCutName(cut) + " (batch 18's proportions, diamond)");
            } else {
                p.heard.push_back("centre " + fmt(mm) + " mm");
            }
            p.centreMm = mm;
            p.params.values["centre"] = fmt(mm, 2);
        }
    } else if (typeHas("centre")) {
        p.assumed.push_back("the centre stone: the type's " + typeValue("centre") + " mm " + (cutSaid ? gemCutName(cut) : typeValue("cut")) + " (say \"1 ct\" or \"7 mm\")");
    }
    if (typeHas("cut") && !cutSaid && (carats > 0 || mm > 0)) p.assumed.push_back("a round brilliant centre (say oval, pear, cushion ...)");

    // ---- the metal
    {
        std::string metal, word;
        std::string rest = s;  // the style's and type's names blanked (金银错, 阿坎铸金, "gold" in a style's name)
        for (const auto& [a, l] : taken) rest.replace(a, l, std::string(l, ' '));
        std::smatch m;
        static const std::regex karat(R"((24|22|18|14|10|9)\s*(k|kt|karat)\b\s*(white|yellow|rose|red|pink)?)");
        static const std::regex karatZh("(24|22|18|14|10|9)\\s*k\\s*(白|黄|玫瑰|红|粉)?");
        if (!given.metal.empty()) {
            if (const Density* d = findDensity(metalDensities(), given.metal)) metal = d->id, word = given.metal;
            else {
                p.why = "no metal \"" + given.metal + "\" (18KY, 18KW, 18KR, 14KY, Pt950, Ag925 ...)";
                return p;
            }
        } else if (std::regex_search(rest, m, karat) || std::regex_search(rest, m, karatZh)) {
            const std::string k = m[1].str(), col = m.size() > 2 ? m[m.size() - 1].str() : std::string();
            const bool white = col == "white" || col == "白" || rest.find("white", size_t(m.position(0))) != std::string::npos ||
                               rest.find("白", size_t(m.position(0))) != std::string::npos;
            const bool rose = col == "rose" || col == "red" || col == "pink" || col == "玫瑰" || col == "红" || col == "粉" ||
                              rest.find("rose", size_t(m.position(0))) != std::string::npos || rest.find("玫瑰", size_t(m.position(0))) != std::string::npos;
            metal = k == "24" || k == "22" ? k + "K" : k + "K" + (white ? "W" : rose ? "R" : "Y");
            if (!findDensity(metalDensities(), metal)) metal = k + "KY";
            word = m[0].str();
        } else {
            static const std::vector<std::pair<const char*, const char*>> words = {
                {"platinum", "Pt950"},  {"pt950", "Pt950"},   {"铂金", "Pt950"},     {"白金", "Pt950"},     {"铂", "Pt950"},
                {"palladium", "Pd950"}, {"钯金", "Pd950"},    {"white gold", "18KW"}, {"白k金", "18KW"},    {"白色k金", "18KW"},
                {"rose gold", "18KR"},  {"pink gold", "18KR"}, {"red gold", "18KR"},  {"玫瑰金", "18KR"},    {"红金", "18KR"},
                {"yellow gold", "18KY"}, {"黄k金", "18KY"},   {"足金", "24K"},       {"千足金", "24K"},     {"fine gold", "24K"},
                {"sterling", "Ag925"},  {"silver", "Ag925"},  {"纯银", "Ag999"},     {"银", "Ag925"},       {"titanium", "Ti"},
                {"钛", "Ti"},            {"brass", "Brass"},   {"黄铜", "Brass"},     {"bronze", "Bronze"},  {"青铜", "Bronze"},
                {"黄金", "18KY"},        {"gold", "18KY"},     {"金", "18KY"}};
            size_t bestAt = std::string::npos, bestLen = 0;
            for (const auto& [w, id] : words)
                for (size_t at = rest.find(w); at != std::string::npos; at = rest.find(w, at + 1)) {
                    if (!wordAt(rest, at, w)) continue;
                    const size_t len = std::string(w).size();
                    // The longest word wins where they overlap ("white gold" over "gold"), else the first.
                    if (bestAt == std::string::npos || len > bestLen || (len == bestLen && at < bestAt)) bestAt = at, bestLen = len, metal = id, word = w;
                }
            if (word == "黄金") p.assumed.push_back("黄金 read as 18K yellow gold (say 足金 for 24K)");
            if (word == "白金") p.assumed.push_back("白金 read as platinum (say 18K白金 or 白K金 for white gold)");
        }
        if (!metal.empty()) {
            p.params.values["metal"] = metal;
            p.heard.push_back("metal " + metal + " (\"" + word + "\")");
        } else {
            p.assumed.push_back("the metal: the type's " + typeValue("metal") + " (say platinum, 18K white gold, silver ...)");
        }
    }

    // ---- a ring size
    {
        std::string size;
        std::smatch m;
        static const std::regex us(R"(\b(?:us|usa|u\.s\.)\s*(?:size\s*)?(\d+(?:\.\d+)?))"), sizeEn(R"(\bsize\s*(\d+(?:\.\d+)?))"),
            eu(R"((?:eu|欧码|欧洲码)\s*(\d+(?:\.\d+)?))"), uk(R"((?:uk|英码)\s*([a-z](?:\s*1/2)?)\b)"), hk(R"((?:hk|港码|港度)\s*(\d+))"),
            jp(R"((?:jp|日码|日本码)\s*(\d+))"), usZh("美码\\s*(\\d+(?:\\.\\d+)?)"), cnZh("(\\d+)\\s*号"), cnZh2("(?:手寸|圈口|指圈)\\s*(\\d+(?:\\.\\d+)?)");
        if (!given.ringSize.empty()) size = given.ringSize;
        else if (std::regex_search(s, m, us) || std::regex_search(s, m, usZh)) size = "US:" + m[1].str();
        else if (std::regex_search(s, m, eu)) size = "EU:" + m[1].str();
        else if (std::regex_search(s, m, uk)) {
            std::string v = m[1].str();
            v[0] = char(std::toupper(static_cast<unsigned char>(v[0])));
            size = "UK:" + v;
        } else if (std::regex_search(s, m, hk)) size = "HK:" + m[1].str();
        else if (std::regex_search(s, m, jp)) size = "JP:" + m[1].str();
        else if (std::regex_search(s, m, cnZh) || std::regex_search(s, m, cnZh2)) size = "CN:" + m[1].str();
        else if (std::regex_search(s, m, sizeEn)) size = "US:" + m[1].str();
        if (!size.empty()) {
            if (!typeHas("ring_size")) p.unused.push_back("ring size " + size + " (a " + type + " is not a ring)");
            else {
                const size_t colon = size.find(':');
                if (colon != std::string::npos && !ringSize(size.substr(0, colon), size.substr(colon + 1))) {
                    p.why = "no ring size " + size.substr(colon + 1) + " in the " + size.substr(0, colon) + " sizes (RingSize lists them)";
                    return p;
                }
                p.params.values["ring_size"] = size;
                p.heard.push_back("ring size " + size);
            }
        } else if (typeHas("ring_size")) {
            p.assumed.push_back("ring size " + typeValue("ring_size") + " (say \"size 6\", \"EU 52\" or \"12号\")");
        }
    }
    if (p.params.style.empty()) p.assumed.push_back("no style: the type plain (name a style: art deco, filigree, 花丝 ... describe_style kind=jewelry lists 35)");
    return p;
}

}  // namespace dn::jewelry::intent

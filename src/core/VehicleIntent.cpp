// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E: one sentence, one vehicle (VehicleIntent.h).
#include "core/VehicleIntent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <regex>
#include <set>

#include "core/VehicleLanguage.h"

namespace dn::vehicle::intent {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmt(double v, int digits = 3)
{
    char b[48];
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

bool wordAt(const std::string& s, size_t at, const std::string& w)
{
    if (!ascii(w)) return true;
    auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
    if (at > 0 && letter(s[at - 1]) && letter(w.front())) return false;
    const size_t end = at + w.size();
    if (end < s.size() && letter(s[end]) && letter(w.back())) return s[end] == 's' && (end + 1 >= s.size() || !letter(s[end + 1]));
    return true;
}

struct Hit {
    size_t at = std::string::npos, len = 0;
    std::string id, said;
    bool found() const { return at != std::string::npos; }
};

// The longest of the names found in s (a library entry's name, Chinese name, aliases and id).
Hit findName(const std::string& s, const std::vector<std::pair<std::string, std::string>>& names)
{
    Hit out;
    for (const auto& [name, id] : names) {
        if (name.size() < 2) continue;
        for (size_t at = s.find(name); at != std::string::npos; at = s.find(name, at + 1)) {
            if (!wordAt(s, at, name)) continue;
            if (!out.found() || name.size() > out.len) out = Hit{at, name.size(), id, name};
            break;
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> namesOf(const std::vector<std::string>& ids)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& id : ids) {
        out.emplace_back(lower(id), id);
        std::string spaced = id;
        std::replace(spaced.begin(), spaced.end(), '-', ' ');
        out.emplace_back(lower(spaced), id);
        const Json* w = library().written(id);
        const Json* a = w ? w->get("about") : nullptr;
        if (!a) continue;
        for (const char* k : {"name", "name_zh"})
            if (!a->str(k).empty()) out.emplace_back(lower(a->str(k)), id);
        if (const Json* al = a->get("aliases"))
            for (const Json& x : al->items)
                if (x.isString()) out.emplace_back(lower(x.s), id);
    }
    return out;
}

// A number said with its unit.
struct Number {
    size_t at = 0, end = 0;
    double value = 0;
    std::string unit;  // m, mm, cm, in, deg or empty
    bool used = false;
};

std::vector<Number> numbersIn(const std::string& s)
{
    std::vector<Number> out;
    static const std::regex re(R"((\d+(?:\.\d+)?)\s*-?\s*(millimetres|millimeters|millimetre|millimeter|centimetres|centimeters|metres|meters|metre|meter|inches|inch|degrees|degree|deg|mm|cm|in|m|"|°|毫米|厘米|公分|米|英寸|寸|度)?)");
    for (auto it = std::sregex_iterator(s.begin(), s.end(), re); it != std::sregex_iterator(); ++it) {
        const std::smatch& m = *it;
        Number n;
        n.at = size_t(m.position(0));
        n.end = n.at + size_t(m.length(0));
        n.value = std::stod(m.str(1));
        const std::string u = m.str(2);
        // A unit word must end there ("m" of "mph" is not metres).
        if (!u.empty() && ascii(u) && n.end < s.size() && std::isalpha(static_cast<unsigned char>(s[n.end]))) {
            n.end -= u.size();
        } else if (u == "mm" || u.rfind("millimet", 0) == 0 || u == "毫米") n.unit = "mm";
        else if (u == "cm" || u.rfind("centimet", 0) == 0 || u == "厘米" || u == "公分") n.unit = "cm";
        else if (u == "m" || u.rfind("met", 0) == 0 || u == "米") n.unit = "m";
        else if (u == "in" || u.rfind("inch", 0) == 0 || u == "\"" || u == "英寸" || u == "寸") n.unit = "in";
        else if (u == "°" || u.rfind("deg", 0) == 0 || u == "度") n.unit = "deg";
        out.push_back(n);
    }
    return out;
}

double metres(const Number& n)
{
    if (n.unit == "mm") return n.value / 1000;
    if (n.unit == "cm") return n.value / 100;
    if (n.unit == "in") return n.value * 0.0254;
    if (n.unit.empty() && n.value > 50) return n.value / 1000;  // "2500": millimetres
    return n.value;
}

struct FieldWords {
    std::string field;  // package field, "person", "height" (a car's roof), "rim" (wheel inches)
    std::vector<std::string> words;
};

const std::vector<FieldWords>& fieldWords()
{
    static const std::vector<FieldWords> w = {
        {"wheelbase", {"wheelbase", "wheel base", "轴距"}},
        {"front_overhang", {"front overhang", "前悬"}},
        {"rear_overhang", {"rear overhang", "后悬"}},
        {"ground_clearance", {"ground clearance", "clearance", "离地间隙", "离地"}},
        {"track", {"track width", "track", "轮距"}},
        {"rim", {"wheels", "wheel", "rims", "轮毂", "轮圈", "轮子"}},
        {"wheel_d", {"wheel diameter", "wheels of", "轮径", "车轮直径", "轮子直径"}},
        {"span", {"wingspan", "wing span", "span", "翼展"}},
        {"width", {"beam", "width", "wide", "船宽", "车宽", "宽"}},
        {"freeboard", {"freeboard", "干舷"}},
        {"sweep", {"sweep", "swept", "后掠"}},
        {"height", {"height", "tall", "high", "车高", "高"}},
        {"length", {"length", "long", "车长", "机长", "船长", "全长", "长"}},
        {"person", {"stature", "person", "driver", "身高"}},
    };
    return w;
}

}  // namespace

Parsed parse(const std::string& sentence, const Given& given)
{
    Parsed p;
    p.sentence = sentence;
    const std::string s = lower(sentence);
    // The category and the language by their names.
    Hit cat = findName(s, namesOf(ids()));
    Hit lang = findName(s, namesOf(languageIds()));
    // A language's name inside a category's ("sports car" holds no language; "streamline" inside nothing) - the longer wins.
    if (cat.found() && lang.found() && cat.at < lang.at + lang.len && lang.at < cat.at + cat.len) (cat.len >= lang.len ? lang : cat) = Hit{};
    std::string category, language;
    if (!given.type.empty()) {
        category = idOf(given.type);
        if (category.empty()) {
            p.why = "no vehicle category \"" + given.type + "\" (Vehicle List names the 24)";
            return p;
        }
        p.heard.push_back("category " + category + " (type=)");
    } else if (cat.found()) {
        category = cat.id;
        p.heard.push_back("category " + category + " (\"" + cat.said + "\")");
    }
    if (!given.language.empty()) {
        language = languageOf(given.language);
        if (language.empty() && lower(given.language) != "none") {
            p.why = "no vehicle form language \"" + given.language + "\" (describe_style kind=vehicle lists the 16)";
            return p;
        }
        if (!language.empty()) p.heard.push_back("language " + language + " (language=)");
    } else if (lang.found()) {
        language = lang.id;
        p.heard.push_back("language " + language + " (\"" + lang.said + "\")");
    }
    // Family words when no category was named.
    if (category.empty()) {
        static const std::vector<std::pair<std::vector<std::string>, std::string>> families = {
            {{"two-door", "two door", "2-door", "双门", "两门", "二门"}, "sports-car"},
            {{"four-door", "four door", "4-door", "四门"}, "sedan"},
            {{"aeroplane", "airplane", "aircraft", "plane", "飞机"}, "light-aircraft"},
            {{"boat", "ship", "船"}, "speedboat"},
            {{"car", "automobile", "汽车", "小车", "车"}, "sedan"},
        };
        for (const auto& [words, id] : families) {
            for (const std::string& w : words)
                if (size_t at = s.find(w); at != std::string::npos && wordAt(s, at, w)) {
                    category = id;
                    p.assumed.push_back("category " + id + " (\"" + w + "\" names no category: its plainest taken)");
                    break;
                }
            if (!category.empty()) break;
        }
    }
    if (category.empty() && !language.empty()) {
        const auto tests = languageTests(language);
        if (!tests.empty()) {
            category = tests.front();
            p.assumed.push_back("category " + category + " (none said: the language's first test category)");
        }
    }
    if (category.empty()) {
        p.why = "the sentence names no vehicle (a category: sedan, sports car, SUV, van, bus, airliner, glider, sailboat ...; Vehicle List names the 24)";
        return p;
    }
    if (!language.empty()) {
        const auto ap = languageApplies(language);
        if (std::find(ap.begin(), ap.end(), category) == ap.end()) {
            p.unused.push_back("language " + language + " does not apply to a " + category + " (it shapes: " + [&] {
                std::string l;
                for (const auto& a : ap) l += (l.empty() ? "" : ", ") + a;
                return l;
            }() + ")");
            language.clear();
        }
    }
    p.params.category = category;
    p.params.language = language;
    Json e;
    std::string why;
    if (library().resolve(category, e, why))
        if (const Json* a = e.get("about")) p.categoryName = a->str("name");
    if (!language.empty() && library().resolve(language, e, why))
        if (const Json* a = e.get("about")) p.languageName = a->str("name");
    std::string family;
    if (const Json* w = library().written(category))
        if (const Json* a = w->get("about")) family = a->str("family");

    // Values: a field's word with a number next to it (after it, or just before it: "2.5 m wheelbase", "19-inch wheels").
    std::vector<Number> nums = numbersIn(s);
    std::vector<std::pair<size_t, size_t>> taken;
    if (cat.found()) taken.emplace_back(cat.at, cat.len);
    if (lang.found()) taken.emplace_back(lang.at, lang.len);
    auto clash = [&](size_t at, size_t len) {
        for (const auto& [a, l] : taken)
            if (at < a + l && a < at + len) return true;
        return false;
    };
    const std::set<std::string> fields(numberFields().begin(), numberFields().end());
    for (const FieldWords& fw : fieldWords()) {
        for (const std::string& w : fw.words) {
            bool done = false;
            for (size_t at = s.find(w); at != std::string::npos && !done; at = s.find(w, at + 1)) {
                if (!wordAt(s, at, w) || clash(at, w.size())) continue;
                // The number: starting soon after the word (through "of", "is", ":", "为", "约" ...), or ending right before it.
                Number* pick = nullptr;
                for (Number& n : nums) {
                    if (n.used) continue;
                    const bool after = n.at >= at + w.size() && n.at <= at + w.size() + 12;
                    const bool before = n.end <= at && n.end + 3 >= at;
                    if (after || before) {
                        pick = &n;
                        break;
                    }
                }
                if (!pick) continue;
                pick->used = true;
                taken.emplace_back(at, w.size());
                done = true;
                std::string field = fw.field;
                const std::string said = s.substr(std::min(at, pick->at), std::max(at + w.size(), pick->end) - std::min(at, pick->at));
                if (field == "person") {
                    p.params.person = metres(*pick);
                    p.heard.push_back("person " + fmt(p.params.person, 2) + " m (\"" + said + "\")");
                    continue;
                }
                if (field == "rim" && !(pick->unit == "in" || (pick->unit.empty() && pick->value >= 12 && pick->value <= 24))) {
                    pick->used = false;  // not rim inches: left for another field
                    taken.pop_back();
                    done = false;
                    continue;
                }
                if (field == "rim") {
                    const double rim = pick->unit.empty() || pick->unit == "in" ? pick->value * 0.0254 : metres(*pick);
                    p.params.values["wheel_d"] = rim + 0.19;
                    p.heard.push_back("wheel diameter " + fmt(rim + 0.19, 3) + " m: a " + fmt(rim / 0.0254, 1) + "-inch rim and its tyre (\"" + said + "\")");
                    continue;
                }
                if (field == "height") field = family == "car" ? "roof" : "height";
                if (field == "sweep") {
                    p.params.values["sweep"] = pick->value;
                    p.heard.push_back("sweep " + fmt(pick->value, 1) + " degrees (\"" + said + "\")");
                    continue;
                }
                if (!fields.count(field)) {
                    p.unused.push_back("\"" + said + "\": a " + category + " has no " + field);
                    continue;
                }
                const double v = metres(*pick);
                p.params.values[field] = v;
                p.heard.push_back(field + " " + fmt(v, 3) + " m (\"" + said + "\")" + (pick->unit.empty() ? std::string(v < pick->value ? ", read as millimetres" : ", read as metres") : std::string()));
            }
            if (done) break;
        }
    }
    // Given by name win.
    for (const auto& [k, v] : given.values) {
        const std::string f = fieldOf(k);
        if (f.empty()) {
            p.unused.push_back(k + "= is no package value");
            continue;
        }
        p.params.values[f] = v;
        p.heard.push_back(f + " " + fmt(v, 3) + " (" + k + "=)");
    }
    if (given.person > 0) p.params.person = given.person;
    if (p.params.values.empty()) p.assumed.push_back("the " + category + "'s test size (nothing measured was said)");
    // Can it be built?
    Package pk;
    Params test = p.params;
    test.detail = "none";
    test.values["body"] = 0;
    std::string w2;
    if (!build(test, pk, w2)) p.why = w2;
    return p;
}

std::string Parsed::command(double upm) const
{
    std::string c = "Vehicle Type=" + params.category;
    if (!params.language.empty()) c += " Language=" + params.language;
    for (const auto& [k, v] : params.values) {
        std::string key;
        bool up = true;
        for (char ch : k) {
            if (ch == '_') {
                up = true;
                continue;
            }
            key += up ? char(std::toupper(static_cast<unsigned char>(ch))) : ch;
            up = false;
        }
        c += " " + key + "=" + fmt(isLength(k) ? v * upm : v, 4);
    }
    if (std::fabs(params.person - 1.75) > 1e-9) c += " Person=" + fmt(params.person * upm, 4);
    return c;
}

std::string Parsed::summary() const
{
    std::string s = "built: a " + (categoryName.empty() ? params.category : categoryName);
    if (!params.language.empty()) s += " in the " + (languageName.empty() ? params.language : languageName) + " language";
    if (!params.values.empty()) {
        s += " (";
        bool first = true;
        for (const auto& [k, v] : params.values) {
            s += (first ? "" : ", ") + k + " " + fmt(v, 3) + (isLength(k) ? " m" : "");
            first = false;
        }
        s += ")";
    }
    s += ".";
    if (!assumed.empty()) {
        s += "\nassumed:";
        for (const auto& a : assumed) s += " " + a + ";";
        s.pop_back();
    }
    if (!unused.empty()) {
        s += "\nnot used:";
        for (const auto& a : unused) s += " " + a + ";";
        s.pop_back();
    }
    return s;
}

}  // namespace dn::vehicle::intent

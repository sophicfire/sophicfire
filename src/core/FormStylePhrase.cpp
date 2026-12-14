// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D: how a form language is said (FormStylePhrase.h). Our own rules.
#include "core/FormStylePhrase.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "core/PausedDomains.h"

namespace dn::form::say {

namespace {

namespace st = dn::style;

bool asciiAlnum(unsigned char c) { return c < 128 && (std::isalnum(c) || c == '_'); }

std::string lowerAscii(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

bool isAscii(const std::string& s)
{
    for (char c : s)
        if (static_cast<unsigned char>(c) >= 128) return false;
    return true;
}

// The part of a name before ":" / "：" / " (" / "（".
std::string headOf(const std::string& s)
{
    size_t p = std::string::npos;
    for (const char* b : {":", "：", " (", "（", "("}) p = std::min(p, s.find(b));
    return trimmed(p == std::string::npos ? s : s.substr(0, p));
}

// A reference that reads as a person's name: a few words, each starting with a capital, no brackets.
bool personLike(const std::string& r)
{
    if (r.empty() || r.find('(') != std::string::npos || r.find(',') != std::string::npos) return false;
    int words = 0;
    bool start = true;
    for (unsigned char c : r) {
        if (c == ' ') {
            start = true;
            continue;
        }
        if (start) {
            ++words;
            if (c < 128 && !std::isupper(c)) return false;
        }
        start = false;
    }
    return words >= 1 && words <= 4;
}

std::string lastWord(const std::string& s)
{
    const size_t p = s.rfind(' ');
    return p == std::string::npos ? s : s.substr(p + 1);
}

enum class TermKind { Language, Family, Word, Use };

struct Term {
    std::string text;  // lower-cased (ASCII part)
    TermKind kind = TermKind::Language;
    std::string id;    // Language: the language; Family: the family; Word: the word's key; Use: the use's key
    int priority = 0;  // Language: 3 its name, 2 an alias, 1 a person it refers to
    std::string how;   // "name", "person"
};

struct Use {
    const char* key;
    std::vector<const char*> words;
    const char* scale;
    const char* ground;
    double size[3];
    bool pavilion;
    const char* what;
};

const std::vector<Use>& uses()
{
    static const std::vector<Use> u = {
        {"entrance sculpture", {"入口雕塑", "入口处的雕塑", "门口的雕塑", "entrance sculpture", "gateway sculpture", "入口"}, "walk-in", "standing", {4.5, 2.4, 1.2}, false,
         "an entrance sculpture: people walk past or between it, it stands on the ground, a few metres high"},
        {"pavilion", {"展亭", "亭子", "凉亭", "pavilion", "folly", "walk-in sculpture", "可以走进去"}, "walk-in", "standing", {14, 9, 4.2}, true,
         "a pavilion: people walk into it; it stands on the ground"},
        {"public sculpture", {"公共雕塑", "广场雕塑", "城市雕塑", "public sculpture", "plaza sculpture"}, "landscape", "base", {6, 3, 2}, false,
         "a public sculpture on a square: seen from all round, on a low base"},
        {"furniture", {"家具", "椅子", "长凳", "凳子", "furniture", "chair", "bench", "stool"}, "furniture", "standing", {1.2, 0.6, 0.45}, false,
         "furniture: sized to the body, stands on the floor"},
        {"hand-held", {"手持", "握在手里", "手里的", "hand-held", "handheld", "hand held"}, "hand", "none", {0.16, 0.07, 0.03}, false,
         "a hand-held object: sized to the hand"},
        {"desk object", {"桌面摆件", "摆件", "桌上的", "desk object", "tabletop", "table-top"}, "hand", "base", {0.3, 0.12, 0.1}, false,
         "a desk object: small, on a base"},
    };
    return u;
}

// Plain words that point to a language by the family said beside them.
struct Word {
    const char* key;
    std::vector<const char*> words;
    const char* hard;     // in hard surface
    const char* organic;  // in organic hard surface
    const char* sculpt;   // in sculpture
    std::vector<const char*> ask;  // no family: these, asked (empty: `hard` taken)
};

const std::vector<Word>& plainWords()
{
    static const std::vector<Word> w = {
        {"mechanical", {"机械感", "机械", "mechanical", "machinery", "machine"}, "military-heavy", "biomechanical", "welded-plates",
         {"military-heavy", "biomechanical", "scifi-panelling"}},
        {"industrial", {"工业产品", "工业设计", "工业", "industrial product", "industrial design", "industrial"}, "restrained-industrial", "restrained-industrial",
         "restrained-industrial", {}},
        {"electronics", {"电子产品", "electronics", "electronic"}, "consumer-unibody", "consumer-unibody", "consumer-unibody", {}},
        {"military", {"military", "军用"}, "military-heavy", "military-heavy", "military-heavy", {}},
        {"armour", {"装甲", "armour", "armor"}, "military-heavy", "shell-carapace", "military-heavy", {"military-heavy", "shell-carapace"}},
        {"soft", {"圆润", "柔软", "软软的", "soft", "rounded"}, "consumer-unibody", "organic-essentialism", "constantin-brancusi",
         {"consumer-unibody", "organic-essentialism", "karim-rashid"}},
        // Card FORMFIX: vehicles are dropped (2026-12-11): in hard surface "blades" is the sharp-edged block's every edge
        // crisp (brutalist-hard-surface), no longer the car body's feature lines.
        {"blades", {"刀刃", "利落", "blade", "blades", "sharp-edged"}, "brutalist-hard-surface", "hadid-objects", "steel-band", {"brutalist-hard-surface", "hadid-objects"}},
    };
    return w;
}

// Card FORMFIX: the nearest language that is not in a paused domain (vehicles are dropped), for a paused one a plain word
// or a family would give, or one named outright (said in a note). Empty: none known.
std::string nearestUnpaused(const std::string& id)
{
    static const std::map<std::string, std::string> nearest = {
        {"automotive-surface", "restrained-industrial"},  // taut faces between a few crisp lines, one split line round it
        {"syd-mead", "scifi-panelling"},                   // a sharp-faced hull with plates laid on
    };
    if (!dn::paused::formStyleDomain(id)) return id;
    if (auto it = nearest.find(id); it != nearest.end() && !dn::paused::formStyleDomain(it->second)) return it->second;
    return {};
}

const char* familyPlain(const std::string& family)
{
    if (family == "hard-surface") return "restrained-industrial";
    if (family == "organic-hard-surface") return "organic-essentialism";
    return nullptr;  // sculpture: asked
}

std::string familyName(const std::string& f)
{
    if (f == "hard-surface") return "hard surface (硬表面)";
    if (f == "organic-hard-surface") return "organic hard surface (有机硬表面)";
    if (f == "sculpture") return "abstract sculpture (雕塑)";
    return f;
}

// The language's own text (not its parent's), parsed.
bool ownWritten(const std::string& id, Json& out)
{
    const st::Library& lib = st::forms();
    if (const Json* w = lib.written(id)) return out = *w, true;
    const std::string t = lib.ownStyleText(id);
    if (t.empty()) return false;
    const auto v = json::parse(t);
    if (!v) return false;
    out = *v;
    return true;
}

std::vector<Term> terms()
{
    std::vector<Term> out;
    std::map<std::string, size_t> at;  // text -> index in out
    auto add = [&](std::string text, TermKind kind, const std::string& id, int priority, const std::string& how) {
        text = lowerAscii(trimmed(text));
        if (text.size() < 2) return;
        if (isAscii(text) && text.size() < 3) return;
        if (auto it = at.find(text); it != at.end()) {
            Term& t = out[it->second];
            if (t.kind != kind) return;  // a family or use word wins over a language that happens to share it
            if (priority > t.priority) t.id = id, t.priority = priority, t.how = how;
            else if (priority == t.priority && t.id != id && kind == TermKind::Language) t.how = "ambiguous:" + t.id + "," + id;
            return;
        }
        at[text] = out.size();
        out.push_back({text, kind, id, priority, how});
    };
    // Families, uses, plain words first: a language's alias never takes them.
    for (const auto& [text, fam] : std::vector<std::pair<const char*, const char*>>{{"有机硬表面", "organic-hard-surface"},
                                                                                     {"organic hard surface", "organic-hard-surface"},
                                                                                     {"organic hard-surface", "organic-hard-surface"},
                                                                                     {"organic-hard-surface", "organic-hard-surface"},
                                                                                     {"有机", "organic-hard-surface"},
                                                                                     {"organic", "organic-hard-surface"},
                                                                                     {"硬表面", "hard-surface"},
                                                                                     {"hard surface", "hard-surface"},
                                                                                     {"hard-surface", "hard-surface"},
                                                                                     {"抽象雕塑", "sculpture"},
                                                                                     {"雕塑", "sculpture"},
                                                                                     {"sculpture", "sculpture"},
                                                                                     {"sculptural", "sculpture"},
                                                                                     {"sculptor", "sculpture"}})
        add(text, TermKind::Family, fam, 0, "family");
    for (const Use& u : uses())
        for (const char* w : u.words) add(w, TermKind::Use, u.key, 0, "use");
    for (const Word& w : plainWords())
        for (const char* t : w.words) add(t, TermKind::Word, w.key, 0, "word");
    for (const std::string& id : st::forms().allIds()) {
        if (id == "neutral") continue;
        Json s;
        if (!ownWritten(id, s)) continue;
        add(id, TermKind::Language, id, 3, "name");
        std::string spaced = id;
        std::replace(spaced.begin(), spaced.end(), '-', ' ');
        add(spaced, TermKind::Language, id, 3, "name");
        const Json* a = s.get("about");
        if (!a) continue;
        for (const char* f : {"name", "name_zh"}) {
            const std::string n = a->str(f);
            if (n.empty()) continue;
            add(n, TermKind::Language, id, 3, "name");
            add(headOf(n), TermKind::Language, id, 3, "name");
        }
        if (const Json* al = a->get("aliases"); al && al->isArray())
            for (const Json& v : al->items) add(v.s, TermKind::Language, id, 2, personLike(v.s) && isAscii(v.s) ? "person" : "name");
        if (const Json* rf = a->get("references"); rf && rf->isArray())
            for (const Json& v : rf->items) {
                if (!personLike(v.s)) continue;
                add(v.s, TermKind::Language, id, 1, "person");
                const std::string sur = lastWord(v.s);
                if (sur.size() >= 4 && sur != v.s) add(sur, TermKind::Language, id, 1, "person");
            }
    }
    std::sort(out.begin(), out.end(), [](const Term& a, const Term& b) { return a.text.size() > b.text.size(); });
    return out;
}

struct Hit {
    size_t start = 0, end = 0;
    const Term* term = nullptr;
};

std::vector<Hit> scan(const std::string& low, const std::vector<Term>& ts)
{
    std::vector<Hit> hits;
    size_t i = 0;
    while (i < low.size()) {
        const Hit* best = nullptr;
        Hit h;
        for (const Term& t : ts) {
            if (t.text.size() > low.size() - i) continue;
            if (low.compare(i, t.text.size(), t.text) != 0) continue;
            const bool ascii = static_cast<unsigned char>(t.text.front()) < 128 && static_cast<unsigned char>(t.text.back()) < 128;
            if (ascii) {
                if (i > 0 && asciiAlnum(static_cast<unsigned char>(low[i - 1]))) continue;
                const size_t e = i + t.text.size();
                if (e < low.size() && asciiAlnum(static_cast<unsigned char>(low[e]))) continue;
            }
            // Chinese has no spaces: "有机械感" is 有 + 机械感, not 有机 + 械感.
            if (t.text == "有机" && low.compare(i + t.text.size(), std::strlen("械"), "械") == 0) continue;
            h = {i, i + t.text.size(), &t};
            best = &h;
            break;  // longest first
        }
        if (best) {
            hits.push_back(h);
            i = h.end;
        } else {
            // the next character (a whole UTF-8 sequence)
            const unsigned char c = static_cast<unsigned char>(low[i]);
            i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        }
    }
    return hits;
}

// Weights: 70%, 0.3, 七分, 三成, 百分之三十, half, 一半.
struct Weight {
    size_t start = 0, end = 0;
    double value = 0;
};

int cjkDigit(const std::string& s, size_t at, size_t& len)
{
    static const std::pair<const char*, int> d[] = {{"一", 1}, {"二", 2}, {"两", 2}, {"三", 3}, {"四", 4}, {"五", 5}, {"六", 6}, {"七", 7},
                                                    {"八", 8}, {"九", 9}, {"十", 10}, {"零", 0}};
    for (const auto& [t, v] : d)
        if (s.compare(at, std::strlen(t), t) == 0) return len = std::strlen(t), v;
    if (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) return len = 1, s[at] - '0';
    return -1;
}

std::vector<Weight> weights(const std::string& low)
{
    std::vector<Weight> out;
    for (size_t i = 0; i < low.size();) {
        const unsigned char c = static_cast<unsigned char>(low[i]);
        // 百分之N
        if (low.compare(i, std::strlen("百分之"), "百分之") == 0) {
            size_t j = i + std::strlen("百分之"), len = 0;
            int v = 0;
            bool any = false;
            for (int d; (d = cjkDigit(low, j, len)) >= 0; j += len) {
                any = true;
                v = d == 10 ? (v == 0 ? 10 : v * 10) : (v >= 10 && v % 10 == 0 ? v + d : v * 10 + d);
            }
            if (any) {
                out.push_back({i, j, v / 100.0});
                i = j;
                continue;
            }
        }
        // 七分 / 三成 (not 三分之一)
        {
            size_t len = 0;
            const int d = cjkDigit(low, i, len);
            if (d > 0 && d <= 10 && !(c < 128)) {
                const size_t j = i + len;
                for (const char* unit : {"分", "成"}) {
                    if (low.compare(j, std::strlen(unit), unit) != 0) continue;
                    const size_t e = j + std::strlen(unit);
                    if (low.compare(e, std::strlen("之"), "之") == 0) break;
                    out.push_back({i, e, d / 10.0});
                    i = e;
                    goto next;
                }
            }
        }
        // 70% / 0.3 / 7成 (ASCII digits)
        if (c < 128 && (std::isdigit(c) || (c == '.' && i + 1 < low.size() && std::isdigit(static_cast<unsigned char>(low[i + 1]))))) {
            if (i > 0 && (asciiAlnum(static_cast<unsigned char>(low[i - 1])) || low[i - 1] == '.')) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < low.size() && (std::isdigit(static_cast<unsigned char>(low[j])) || low[j] == '.')) ++j;
            const double v = std::atof(low.substr(i, j - i).c_str());
            size_t k = j;
            while (k < low.size() && low[k] == ' ') ++k;
            if (k < low.size() && low[k] == '%') {
                out.push_back({i, k + 1, v / 100.0});
                i = k + 1;
                continue;
            }
            for (const char* unit : {"成", "分"})
                if (low.compare(k, std::strlen(unit), unit) == 0 && v >= 1 && v <= 10) {
                    out.push_back({i, k + std::strlen(unit), v / 10.0});
                    i = k + std::strlen(unit);
                    goto next;
                }
            if (v > 0 && v < 1) out.push_back({i, j, v});
            i = j;
            continue;
        }
        for (const char* half : {"一半", "half"})
            if (low.compare(i, std::strlen(half), half) == 0) {
                out.push_back({i, i + std::strlen(half), 0.5});
                i += std::strlen(half);
                goto next;
            }
        i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    next:;
    }
    return out;
}

bool clauseBreak(const std::string& low, size_t a, size_t b)
{
    for (size_t i = a; i < b && i < low.size(); ++i) {
        const char c = low[i];
        if (c == ',' || c == ';' || c == '.' || c == '\n') return true;
        for (const char* p : {"，", "；", "。", "、"})
            if (low.compare(i, std::strlen(p), p) == 0) return true;
    }
    return false;
}

std::string said(const std::string& text, size_t a, size_t b) { return text.substr(a, b - a); }

// Unknown names after a marker: "参考X的", "像X那样", "after X", "like X", "in the style of X".
void unknownNames(const std::string& text, const std::string& low, const std::vector<Hit>& hits, Reading& r)
{
    auto covered = [&](size_t a, size_t b) {
        for (const Hit& h : hits)
            if (h.start < b && h.end > a) return true;
        return false;
    };
    for (const char* m : {"参考", "仿照", "学习", "按照", "像", "仿"}) {
        for (size_t p = low.find(m); p != std::string::npos; p = low.find(m, p + 1)) {
            const size_t a = p + std::strlen(m);
            size_t b = std::string::npos;
            for (const char* stop : {"的", "那样", "那种", "一样", "风格", "手法", "，", ",", "。", " ", "做", "来"}) b = std::min(b, low.find(stop, a));
            if (b == std::string::npos) b = low.size();
            if (b <= a || b - a > 24) continue;
            if (covered(a, b)) continue;
            const std::string name = trimmed(said(text, a, b));
            if (name.size() < 3) continue;  // one character: a word, not a name
            bool plain = false;  // "像工业产品那样": a plain word read already
            for (const Hit& h : hits)
                if (h.start >= a && h.end <= b) plain = true;
            if (!plain && std::find(r.unknown.begin(), r.unknown.end(), name) == r.unknown.end()) r.unknown.push_back(name);
        }
    }
    for (const char* m : {"in the style of ", "in the manner of ", "inspired by ", "after ", "like ", "a la ", "à la "}) {
        for (size_t p = low.find(m); p != std::string::npos; p = low.find(m, p + 1)) {
            if (p > 0 && asciiAlnum(static_cast<unsigned char>(low[p - 1]))) continue;
            size_t a = p + std::strlen(m), b = a;
            // Capitalised words (in the text as written), at most three.
            int words = 0;
            while (b < text.size() && words < 3) {
                if (!std::isupper(static_cast<unsigned char>(text[b]))) break;
                size_t e = b;
                while (e < text.size() && text[e] != ' ' && text[e] != ',' && text[e] != '\'' && text[e] != '.') ++e;
                b = e;
                ++words;
                if (b < text.size() && text[b] == ' ' && b + 1 < text.size() && std::isupper(static_cast<unsigned char>(text[b + 1]))) ++b;
                else break;
            }
            if (!words || covered(a, b)) continue;
            const std::string name = trimmed(said(text, a, b));
            if (std::find(r.unknown.begin(), r.unknown.end(), name) == r.unknown.end()) r.unknown.push_back(name);
        }
    }
}

std::string pct(double w)
{
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", int(std::lround(100 * w)));
    return b;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

}  // namespace

std::string Reading::mixText(bool commandLine) const
{
    std::string out;
    for (size_t i = 1; i < parts.size(); ++i)
        out += (out.empty() ? "" : commandLine ? "," : ", ") + parts[i].id + (commandLine ? ":" : " ") + num(std::round(parts[i].weight * 1000) / 1000);
    return out;
}

Reading read(const std::string& text)
{
    Reading r;
    const std::string low = lowerAscii(text);
    static thread_local std::vector<Term> cache;
    static thread_local std::string cacheKey;
    // The terms follow the own languages too (a document's written one is said by its name).
    std::string key;
    for (const std::string& id : st::forms().allIds()) key += id + ',';
    if (key != cacheKey) cache = terms(), cacheKey = key;
    const std::vector<Hit> hits = scan(low, cache);

    // Families and uses first: plain words read by the family.
    for (const Hit& h : hits) {
        if (h.term->kind == TermKind::Family && (r.family.empty() || h.term->id == "organic-hard-surface")) r.family = h.term->id;
        if (h.term->kind == TermKind::Use && r.use.empty())
            for (const Use& u : uses())
                if (h.term->id == u.key) {
                    r.use = u.key, r.scale = u.scale, r.ground = u.ground, r.pavilion = u.pavilion;
                    for (int k = 0; k < 3; ++k) r.sizeMetres[k] = u.size[k];
                    r.notes.push_back(std::string("use: ") + u.what);
                }
    }
    struct Named {
        size_t start, end;
        std::string id, how;
    };
    std::vector<Named> named;
    for (const Hit& h : hits) {
        if (h.term->kind == TermKind::Language) {
            std::string id = h.term->id, how = h.term->how;
            if (how.rfind("ambiguous:", 0) == 0) {
                // Two languages share the word: the family said chooses, else asked.
                const std::string ab = how.substr(10);
                const std::string a = ab.substr(0, ab.find(',')), b = ab.substr(ab.find(',') + 1);
                Json sa, sb;
                std::string w;
                const bool fa = st::forms().resolve(a, sa, w) && !r.family.empty() && st::text(sa, "about", "family") == r.family;
                const bool fb = st::forms().resolve(b, sb, w) && !r.family.empty() && st::text(sb, "about", "family") == r.family;
                auto inherits = [](const Json& s, const std::string& other) {
                    if (const Json* c = s.get("_chain"); c && c->isArray())
                        for (size_t k = 1; k < c->items.size(); ++k)
                            if (c->items[k].s == other) return true;
                    return false;
                };
                if (fa != fb) id = fa ? a : b, how = "name";
                else if (!sa.fields.empty() && !sb.fields.empty() && (inherits(sa, b) || inherits(sb, a)))
                    id = inherits(sa, b) ? a : b, how = "name";  // the more specific of a parent and its child
                else {
                    r.ask = "\"" + said(text, h.start, h.end) + "\" names two form languages: which one?";
                    r.candidates = {a, b};
                    continue;
                }
            }
            named.push_back({h.start, h.end, id, how == "person" ? "person" : "name"});
        } else if (h.term->kind == TermKind::Word) {
            for (const Word& w : plainWords()) {
                if (h.term->id != w.key) continue;
                const char* pick = r.family == "hard-surface" ? w.hard : r.family == "organic-hard-surface" ? w.organic : r.family == "sculpture" ? w.sculpt : nullptr;
                if (!pick && !w.ask.empty()) {
                    // Another language named beside it chooses its family.
                    std::string fam;
                    for (const Hit& o : hits)
                        if (o.term->kind == TermKind::Language) {
                            Json s;
                            std::string why;
                            if (st::forms().resolve(o.term->id, s, why)) fam = st::text(s, "about", "family");
                            break;
                        }
                    pick = fam == "hard-surface" ? w.hard : fam == "organic-hard-surface" ? w.organic : fam == "sculpture" ? w.sculpt : nullptr;
                }
                if (!pick && !w.ask.empty()) {
                    r.ask = "\"" + said(text, h.start, h.end) + "\" could be read several ways: hard surface, organic hard surface or sculpture? (say the family, or name the language)";
                    for (const char* c : w.ask) r.candidates.push_back(c);
                    break;
                }
                named.push_back({h.start, h.end, pick ? pick : w.hard, "word"});
            }
        }
    }
    // Weights next to the names, clause by clause: a clause that opens with a weight gives each weight to the name after
    // it ("七分流线三分机械", "70% streamline 30% military"); else each name takes the weight after it ("streamline 70%").
    const std::vector<Weight> ws = weights(low);
    std::vector<double> w(named.size(), -1);
    {
        struct Item {
            size_t pos;
            int name = -1, weight = -1;
        };
        std::vector<Item> items;
        for (size_t i = 0; i < named.size(); ++i) items.push_back({named[i].start, int(i), -1});
        for (size_t i = 0; i < ws.size(); ++i) items.push_back({ws[i].start, -1, int(i)});
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.pos < b.pos; });
        size_t c0 = 0;
        while (c0 < items.size()) {
            size_t c1 = c0 + 1;
            while (c1 < items.size() && !clauseBreak(low, items[c1 - 1].pos, items[c1].pos)) ++c1;
            const bool weightFirst = items[c0].weight >= 0;
            int pendingW = -1, pendingN = -1;
            for (size_t k = c0; k < c1; ++k) {
                if (weightFirst) {
                    if (items[k].weight >= 0) pendingW = items[k].weight;
                    else if (pendingW >= 0) w[size_t(items[k].name)] = ws[size_t(pendingW)].value, pendingW = -1;
                } else {
                    if (items[k].name >= 0) pendingN = items[k].name;
                    else if (pendingN >= 0) w[size_t(pendingN)] = ws[size_t(items[k].weight)].value, pendingN = -1;
                }
            }
            c0 = c1;
        }
    }
    // Parts: the same language said twice adds up.
    for (size_t i = 0; i < named.size(); ++i) {
        auto it = std::find_if(r.parts.begin(), r.parts.end(), [&](const Reading::Part& p) { return p.id == named[i].id; });
        if (it == r.parts.end()) {
            r.parts.push_back({named[i].id, w[i], said(text, named[i].start, named[i].end), named[i].how});
        } else {
            if (w[i] >= 0) it->weight = (it->weight < 0 ? 0 : it->weight) + w[i];
            it->said += " / " + said(text, named[i].start, named[i].end);
        }
    }
    // A family alone: its plainest language.
    if (r.parts.empty() && !r.family.empty() && r.ask.empty()) {
        if (const char* p = familyPlain(r.family)) {
            r.parts.push_back({p, 1, familyName(r.family), "family"});
            r.notes.push_back("only the family was said: its plainest language " + std::string(p) + " (name one to choose another; find_styles kind=form query=\"" +
                              (r.family == "hard-surface" ? "hard surface" : "organic") + "\" lists them)");
        } else if (r.unknown.empty()) {
            r.ask = "a sculpture, but in whose manner (or which method)?";
            r.candidates = {"henry-moore", "barbara-hepworth", "constantin-brancusi", "isamu-noguchi", "steel-band", "slice-stack"};
        }
    }
    // Card FORMFIX: a paused language (a vehicle's: vehicles are dropped) is never given for a plain word or a family: the
    // nearest one that is not paused instead; named outright it is taken as said (the user's own use in the app is
    // untouched, an AI client is refused it) and said, with the nearest one.
    for (auto it = r.parts.begin(); it != r.parts.end();) {
        const dn::paused::Domain* d = dn::paused::formStyleDomain(it->id);
        if (!d) {
            ++it;
            continue;
        }
        const std::string near = nearestUnpaused(it->id);
        if (it->how == "word" || it->how == "family") {
            r.notes.push_back("\"" + it->said + "\" no longer gives " + it->id + " (" + d->title + " are paused: " + d->why + ")" +
                              (near.empty() ? std::string(": left out") : ": the nearest language that is not, " + near));
            if (near.empty() || std::any_of(r.parts.begin(), r.parts.end(), [&](const Reading::Part& p) { return p.id == near; })) {
                it = r.parts.erase(it);
                continue;
            }
            it->id = near;
        } else {
            r.notes.push_back(it->id + " is paused for AI clients (" + d->title + ": " + d->why + ")" +
                              (near.empty() ? std::string() : "; the nearest language that is not: " + near));
        }
        ++it;
    }
    for (std::string& c : r.candidates)
        if (dn::paused::formStyleDomain(c))
            if (const std::string near = nearestUnpaused(c); !near.empty()) c = near;
    // Shares.
    double given = 0;
    int unweighted = 0;
    for (const auto& p : r.parts) given += std::max(0.0, p.weight), unweighted += p.weight < 0;
    if (unweighted) {
        const double each = given < 1 ? (1 - given) / unweighted : 0;
        for (auto& p : r.parts)
            if (p.weight < 0) {
                p.weight = each > 0 ? each : 0.1;
                if (!(each > 0)) r.notes.push_back(p.id + ": no share left by the weights said; given 10%");
            }
    }
    double total = 0;
    for (const auto& p : r.parts) total += p.weight;
    if (total > 0)
        for (auto& p : r.parts) p.weight /= total;
    std::stable_sort(r.parts.begin(), r.parts.end(), [](const Reading::Part& a, const Reading::Part& b) { return a.weight > b.weight + 1e-9; });
    // A family said that the language is not in: told, taken as said.
    if (!r.family.empty())
        for (const auto& p : r.parts) {
            Json s;
            std::string why;
            if (p.how != "word" && p.how != "family" && st::forms().resolve(p.id, s, why) && st::text(s, "about", "family") != r.family &&
                st::text(s, "about", "family") != "neutral")
                r.notes.push_back(p.id + " is " + familyName(st::text(s, "about", "family")) + ", not " + familyName(r.family) + ": taken as named");
        }
    unknownNames(text, low, hits, r);
    return r;
}

bool languageOf(const Reading& r, Json& out, std::string& why, const std::string& id, const std::string& phrase)
{
    if (!r.ask.empty()) {
        why = "ask: " + r.ask + " (candidates: ";
        for (size_t i = 0; i < r.candidates.size(); ++i) why += r.candidates[i] + (i + 1 < r.candidates.size() ? ", " : ")");
        return false;
    }
    if (r.parts.empty()) {
        if (!r.unknown.empty()) {
            why = "not in the library: ";
            for (size_t i = 0; i < r.unknown.size(); ++i) why += r.unknown[i] + (i + 1 < r.unknown.size() ? ", " : "");
            why += ". Write one in the format (describe_style kind=form name=schema) and keep it with write_style kind=form style={...}";
        } else {
            why = "no form language read in the words (name one, a designer, a sculptor, or a family: hard surface, organic hard surface, sculpture)";
        }
        return false;
    }
    const st::Library& lib = st::forms();
    Json base;
    if (!lib.resolve(r.parts.front().id, base, why)) return false;
    if (r.parts.size() > 1) {
        st::Mix m;
        for (size_t i = 1; i < r.parts.size(); ++i) m.parts.push_back({r.parts[i].id, r.parts[i].weight});
        if (!lib.mix(base, m, out, why)) return false;
    } else {
        out = base;
    }
    if (!r.scale.empty() || !r.ground.empty()) {
        Json g = st::layerOf(out, "grounding") ? *st::layerOf(out, "grounding") : Json::object();
        if (!r.scale.empty()) g.set("scale", Json::string(r.scale));
        if (!r.ground.empty()) g.set("ground", Json::string(r.ground));
        out.set("grounding", g);
    }
    const std::string own = id.empty() ? "as-said-" + r.parts.front().id : id;
    out.set("id", Json::string(own));
    Json about = st::layerOf(out, "about") ? *st::layerOf(out, "about") : Json::object();
    if (!phrase.empty()) {
        about.set("summary", Json::string(phrase));
        about.set("summary_zh", Json::string(phrase));
    }
    out.set("about", about);
    return true;
}

std::string readingText(const Reading& r, const std::string& phrase)
{
    if (r.empty() && r.ask.empty()) return {};
    std::string t = "How the words read (\"" + phrase + "\"):\n";
    if (!r.parts.empty()) {
        t += "| language | share | read from | how |\n|---|---|---|---|\n";
        for (const auto& p : r.parts) {
            Json s;
            std::string why, names = p.id;
            if (st::forms().resolve(p.id, s, why)) names = p.id + " (" + st::text(s, "about", "name") + " / " + st::text(s, "about", "name_zh") + ")";
            t += "| " + names + " | " + pct(p.weight) + " | \"" + p.said + "\" | " +
                 (p.how == "person" ? "a person it refers to" : p.how == "word" ? "a plain word, read by the family" : p.how == "family" ? "the family's plainest" : "its name") +
                 " |\n";
        }
    }
    if (!r.family.empty()) t += "family: " + familyName(r.family) + "\n";
    for (const auto& n : r.notes) t += n + "\n";
    if (r.sizeMetres[0] > 0)
        t += "scale for the use: grounding.scale " + r.scale + ", ground " + r.ground + "; about " + num(r.sizeMetres[0]) + " x " + num(r.sizeMetres[1]) + " x " +
             num(r.sizeMetres[2]) + " m (make the shape that size first: the language works in shares of the shape)\n";
    if (r.pavilion)
        t += "something to walk into: intent op=mass say=\"<these words>\" makes it as a pavilion in one call (the language run on a mass at this scale)\n";
    for (const auto& u : r.unknown)
        t += "not in the library: \"" + u + "\" -> write it (describe_style kind=form name=schema; write_style kind=form style={...} keeps it in the document)\n";
    if (!r.ask.empty()) {
        t += "ask: " + r.ask + "\n  candidates:";
        for (const auto& c : r.candidates) t += " " + c;
        t += "\n  (nothing is guessed: put the question to the user, or say it again with the family or a name)\n";
        return t;
    }
    if (r.parts.empty()) return t;
    const std::string base = r.parts.front().id, mixC = r.mixText(true), mixT = r.mixText(false);
    t += "Use it:\n  FormStyle Style=" + base + (mixC.empty() ? "" : " Mix=" + mixC) + "   (on a selected solid)\n";
    t += "  intent op=form_style id=<solid> style=" + base + (mixT.empty() ? "" : " mix=\"" + mixT + "\"") + "\n";
    t += "  write_style kind=form phrase=\"" + phrase + "\" id=<your-id>   (keeps it in this document as one language)\n";
    std::string cmp = "\"" + base + "\"";
    for (size_t i = 1; i < r.parts.size(); ++i) cmp += ", \"" + r.parts[i].id + "\"";
    if (r.parts.size() > 1) cmp += ", \"" + base + "+" + mixC + "\"";
    t += "  compare_styles kind=form styles=[" + cmp + "]   (side by side on one shape)\n";
    return t;
}

std::string groupOf(const std::string& id)
{
    const st::Library& lib = st::forms();
    if (lib.originOf(id) != st::Origin::Library) return "own";
    Json s;
    std::string why;
    if (!lib.resolve(id, s, why)) return {};
    const std::string fam = st::text(s, "about", "family");
    Json w;
    if (ownWritten(id, w))
        if (const Json* a = w.get("about")) {
            const std::string head = lowerAscii(headOf(a->str("name")));
            if (const Json* rf = a->get("references"); rf && rf->isArray() && head.size() >= 4)
                for (const Json& v : rf->items) {
                    if (!personLike(v.s)) continue;
                    const std::string ref = lowerAscii(v.s);
                    const bool starts = head.rfind(ref, 0) == 0, ends = ref.size() >= head.size() && ref.compare(ref.size() - head.size(), head.size(), head) == 0;
                    if (starts || ends) return fam == "sculpture" ? "sculptor" : "designer";
                }
        }
    return fam;
}

}  // namespace dn::form::say

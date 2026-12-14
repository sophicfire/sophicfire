// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// find_commands by words (batch 28A). See CommandSearch.h.
#include "core/CommandSearch.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {

const char* const kSmallWords[] = {"a",  "an",   "the", "of", "to",   "in",  "on",  "by",  "with", "and", "or",
                                   "for", "from", "into", "at", "is", "it", "its", "as", "me", "make", "how"};

bool small(const std::string& w)
{
    return std::find_if(std::begin(kSmallWords), std::end(kSmallWords), [&](const char* s) { return w == s; }) != std::end(kSmallWords);
}

// Lower case, and a plural made singular ("curves" -> "curve", "surfaces" -> "surface", "polies" -> "poly").
std::string norm(std::string w)
{
    for (char& c : w) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (w == "series" || w == "species") return w;  // card N-G3: the same in the singular ("series" is not "sery")
    if (w.size() > 4 && w.compare(w.size() - 3, 3, "ies") == 0) return w.substr(0, w.size() - 3) + "y";
    if (w.size() > 3 && w.back() == 's' && w[w.size() - 2] != 's' && w[w.size() - 2] != 'u' && w[w.size() - 2] != 'i') w.pop_back();
    return w;
}

// Words of a text: letters and digits; "ArrayCrv" also splits where a capital follows a small letter.
std::vector<std::string> wordsOf(const std::string& text, bool camel)
{
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) out.push_back(norm(cur));
        cur.clear();
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        // Card 53E: bytes past ASCII (Chinese) make words of their own, split from the ASCII letters next to them.
        if (c >= 0x80) {
            if (!cur.empty() && static_cast<unsigned char>(cur.back()) < 0x80) flush();
            cur += char(c);
            continue;
        }
        if (!cur.empty() && static_cast<unsigned char>(cur.back()) >= 0x80) flush();
        if (!std::isalnum(c)) {
            flush();
            continue;
        }
        if (camel && std::isupper(c) && !cur.empty() && (std::islower(static_cast<unsigned char>(cur.back())) || std::isdigit(static_cast<unsigned char>(cur.back()))))
            flush();
        cur += char(c);
    }
    flush();
    return out;
}

// 2: the word is one of `words`; 1: one of them starts with it (a word of 4 letters or more: "extru" in "extrude").
int found(const std::vector<std::string>& words, const std::string& w)
{
    int best = 0;
    for (const std::string& x : words) {
        if (x == w) return 2;
        if (w.size() >= 4 && x.size() > w.size() && x.compare(0, w.size(), w) == 0) best = 1;
    }
    return best;
}

}  // namespace

std::vector<std::string> searchWords(const std::string& query)
{
    std::vector<std::string> all = wordsOf(query, false), big;
    for (const std::string& w : all)
        if (!small(w) && std::find(big.begin(), big.end(), w) == big.end()) big.push_back(w);
    return big.empty() ? all : big;
}

int commandSearchScore(const CommandSearchEntry& e, const std::vector<std::string>& words)
{
    const std::vector<std::string> name = wordsOf(e.name, true), label = wordsOf(e.label, true), what = wordsOf(e.what, false),
                                   menu = wordsOf(e.menu, false), id = wordsOf(e.id, false), structure = wordsOf(e.structure, false);
    std::string lowName = e.name;
    for (char& c : lowName) c = char(std::tolower(static_cast<unsigned char>(c)));
    int score = 0, matched = 0, inName = 0, extra = 0;
    bool firstInName = false;
    for (const std::string& w : words) {
        // The best place the word is found: the whole name, a word of the name, the label, the guide's line, the menu, the id.
        // The whole name counts most only when it is all that was asked ("sphere"); among several words it is one word
        // of the name ("array along a direction" is not the plain Array).
        int s = 0;
        // Card 53E: a Chinese word, found inside the Chinese name (the whole name: as the whole English name), label, guide.
        if (static_cast<unsigned char>(w[0]) >= 0x80) {
            // The whole name or the whole label ("柱" for Column; the registry may know only the label).
            bool whole = false;
            for (size_t a = 0; a <= e.zh.size() && !whole;) {
                const size_t b = std::min(e.zh.find('\n', a), e.zh.size());
                whole = b > a && e.zh.compare(a, b - a, w) == 0;
                a = b + 1;
            }
            if (whole) s = words.size() == 1 ? 100 : 40;
            else if (e.zh.find(w) != std::string::npos) s = 25;
            else if (e.what.find(w) != std::string::npos || e.label.find(w) != std::string::npos) s = 10;
            if (s >= 40) ++inName;
            if (s > 0) ++matched;
            score += s;
            continue;
        }
        if (lowName == w) s = words.size() == 1 ? 100 : 40;
        else if (const int f = found(name, w)) s = f == 2 ? 40 : 20;
        if (s >= 40) ++inName;
        if (s >= 40 && &w == &words.front()) firstInName = true;
        else if (w.size() >= 3 && lowName.compare(0, w.size(), w) == 0) s = 30;  // "polyl" -> Polyline
        if (const int f = found(label, w)) s = std::max(s, f == 2 ? 25 : 12);
        if (const int f = found(what, w)) s = std::max(s, f == 2 ? 20 : 10);
        if (const int f = found(menu, w)) s = std::max(s, f == 2 ? 10 : 5);
        if (const int f = found(id, w)) s = std::max(s, f == 2 ? 10 : 5);
        if (s > 0) ++matched;
        else if (const int f = found(structure, w)) extra += f == 2 ? 4 : 2;  // batch 30A: only in its structure
        score += s;
    }
    if (matched == 0) return extra;
    // Each word found beyond the first counts again: a command that has all of them comes before one that has one well.
    // The name says every word ("fillet edge" is FilletEdge, not Fillet): first.
    const int whole = words.size() > 1 && inName == int(words.size()) && name.size() == words.size() ? 40 : 0;
    // The first word is what is asked about most often ("array along a direction": an array): in the name, it counts more.
    return score + extra + 15 * (matched - 1) + whole + (firstInName && words.size() > 1 ? 20 : 0);
}

std::vector<std::size_t> searchCommands(const std::vector<CommandSearchEntry>& entries, const std::string& query)
{
    const std::vector<std::string> words = searchWords(query);
    std::vector<std::pair<int, std::size_t>> hits;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const int s = words.empty() ? 1 : commandSearchScore(entries[i], words);
        if (s > 0) hits.emplace_back(s, i);
    }
    std::stable_sort(hits.begin(), hits.end(), [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        const CommandSearchEntry &x = entries[a.second], &y = entries[b.second];
        if (x.done != y.done) return x.done;
        return x.guide && !y.guide;
    });
    std::vector<std::size_t> out;
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

}  // namespace dn

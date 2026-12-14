// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CommandMatch.h"

#include <algorithm>
#include <cctype>
#include <tuple>

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Where the words of a name start: its first letter, each capital, a letter or digit after anything else, and a
// digit after a letter (Rotate3D: R, 3, D).
std::vector<std::size_t> wordStarts(const std::string& name)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (!std::isalnum(c)) continue;
        if (i == 0) {
            out.push_back(i);
            continue;
        }
        const unsigned char p = static_cast<unsigned char>(name[i - 1]);
        if (std::isupper(c) || !std::isalnum(p) || (std::isdigit(c) && std::isalpha(p))) out.push_back(i);
    }
    return out;
}

// The typed letters are the starts of the name's words in order, beginning with the first word, skipping none
// at the start but possibly some later (bs: BooleanSplit; ac: ArrayCrv, ArrayCrvOnSrf). One letter per word.
bool capitals(const std::string& typed, const std::string& name)
{
    const auto starts = wordStarts(name);
    if (typed.size() < 2 || typed.size() > starts.size() || starts.empty() || starts[0] != 0) return false;
    if (std::tolower(static_cast<unsigned char>(name[0])) != typed[0]) return false;
    std::size_t w = 1;
    for (std::size_t i = 1; i < typed.size(); ++i) {
        while (w < starts.size() && std::tolower(static_cast<unsigned char>(name[starts[w]])) != typed[i]) ++w;
        if (w == starts.size()) return false;
        ++w;
    }
    return true;
}

// A word inside the name (not the first) that the typed text begins.
bool innerWord(const std::string& typed, const std::string& lname, const std::vector<std::size_t>& starts)
{
    for (std::size_t k = 1; k < starts.size(); ++k)
        if (lname.compare(starts[k], typed.size(), typed) == 0) return true;
    return false;
}

}  // namespace

bool beginsName(const std::string& typed, const std::string& name)
{
    return !typed.empty() && typed.size() <= name.size() && lower(name).compare(0, typed.size(), lower(typed)) == 0;
}

std::vector<std::string> matchNames(const std::string& typedIn, const std::vector<std::string>& names,
                                    const std::map<std::string, int>& uses, std::size_t max)
{
    const std::string typed = lower(typedIn);
    if (typed.empty()) return {};
    std::map<std::string, int> used;
    for (const auto& [n, k] : uses) used[lower(n)] += k;
    std::vector<std::tuple<int, int, std::size_t, std::string>> found;  // rank, -uses, length, name
    for (const std::string& name : names) {
        const std::string l = lower(name);
        int rank = -1;
        if (l == typed) rank = 0;
        else if (l.compare(0, typed.size(), typed) == 0) rank = 1;
        else if (capitals(typed, name)) rank = 2;
        else if (innerWord(typed, l, wordStarts(name))) rank = 3;
        else if (l.find(typed) != std::string::npos) rank = 4;
        if (rank < 0) continue;
        const auto u = used.find(l);
        found.emplace_back(rank, u == used.end() ? 0 : -u->second, name.size(), name);
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> out;
    for (const auto& f : found) {
        if (out.size() >= max) break;
        if (std::find(out.begin(), out.end(), std::get<3>(f)) == out.end()) out.push_back(std::get<3>(f));
    }
    return out;
}

}  // namespace dn

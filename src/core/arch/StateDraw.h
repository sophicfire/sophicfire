// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 73A (docs/commands/batch73_case_moves.md): a state distribution for facade parts residents set for themselves
// (awnings drawn down, shutters opened): each unit (a home, a bay) draws a state from tiers with their shares, its parts
// mostly alike (sync), the same every time for a seed. Written in a move as
//   "drop": "up=0.05:0.3 mid=0.4-0.6:0.5 down=0.8:0.2"   tier=value or lo-hi, then :share
//   "pair_sync": 0.8                                     the chance a unit's parts take the unit's state
//   "seed": 7
// Plain C++, no openNURBS; moves that let residents vary a part read it with readStates and draw with drawUnit.

#include <cstdint>
#include "core/SameRandom.h"
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace dn::arch::states {

struct Tier {
    std::string name;
    double lo = 0, hi = 0, weight = 0;
};

struct Distribution {
    std::vector<Tier> tiers;
    double sync = 0.8;
    int seed = 1;
    double total() const
    {
        double t = 0;
        for (const Tier& x : tiers) t += x.weight;
        return t;
    }
};

// "name=lo-hi:share ..." (values within [vmin, vmax]); false with why.
inline bool readTiers(const std::string& text, Distribution& d, std::string& why, double vmin = 0, double vmax = 1)
{
    d.tiers.clear();
    size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && (text[at] == ' ' || text[at] == ',' || text[at] == ';')) ++at;
        if (at >= text.size()) break;
        size_t end = at;
        while (end < text.size() && text[end] != ' ' && text[end] != ',' && text[end] != ';') ++end;
        const std::string item = text.substr(at, end - at);
        at = end;
        Tier t;
        const size_t eq = item.find('=');
        const std::string v = eq == std::string::npos ? item : item.substr(eq + 1);
        t.name = eq == std::string::npos ? "tier" + std::to_string(d.tiers.size() + 1) : item.substr(0, eq);
        const size_t colon = v.find(':');
        const std::string val = colon == std::string::npos ? v : v.substr(0, colon);
        t.weight = colon == std::string::npos ? 1 : std::atof(v.substr(colon + 1).c_str());
        const size_t dash = val.find('-', 1);
        t.lo = std::atof(val.substr(0, dash).c_str());
        t.hi = dash == std::string::npos ? t.lo : std::atof(val.substr(dash + 1).c_str());
        if (t.lo > t.hi) std::swap(t.lo, t.hi);
        if (!(t.lo >= vmin && t.hi <= vmax && t.weight > 0)) {
            why = "\"" + item + "\" is not tier=value:share (values " + std::to_string(vmin).substr(0, 4) + " to " + std::to_string(vmax).substr(0, 4) +
                  ", a lo-hi range allowed, the share over 0), as up=0.05:0.3 mid=0.4-0.6:0.5 down=0.8:0.2";
            return false;
        }
        d.tiers.push_back(t);
    }
    if (d.tiers.empty()) return why = "a list of tiers like up=0.05:0.3 mid=0.4-0.6:0.5 down=0.8:0.2", false;
    return true;
}

// The random stream of one unit (a, b: where it is, e.g. facade*1000+bay and storey).
inline std::mt19937 unitStream(int seed, int a, int b) { return std::mt19937(unsigned(seed * 7919 + a * 104729 + b * 1299709 + 17)); }

struct Drawn {
    size_t tier = 0;
    double value = 0;
};

// One unit's `parts` states: the first part draws the unit's tier, each other part keeps it with chance d.sync, else
// draws its own; each value uniform in its tier's range.
inline std::vector<Drawn> drawUnit(const Distribution& d, std::mt19937& g, int parts)
{
    dn::UniformReal u01(0, 1);
    const double total = d.total();
    auto tierOf = [&] {
        double u = u01(g) * total;
        for (size_t k = 0; k < d.tiers.size(); ++k)
            if ((u -= d.tiers[k].weight) <= 0 || k + 1 == d.tiers.size()) return k;
        return d.tiers.size() - 1;
    };
    std::vector<Drawn> out;
    if (d.tiers.empty()) return out;
    const size_t t0 = tierOf();
    for (int k = 0; k < parts; ++k) {
        Drawn x;
        x.tier = k == 0 || u01(g) < d.sync ? t0 : tierOf();
        const Tier& t = d.tiers[x.tier];
        x.value = t.lo + (t.hi - t.lo) * u01(g);
        out.push_back(x);
    }
    return out;
}

// Card 74B: the states a build drew, unit by unit, for apply_move's answer. Collected only while a list is set (on the
// thread that builds): a move that draws states records each unit it drew.
struct UnitRecord {
    std::string op;                  // "awnings", "stick_lattice"
    int facade = 0, unit = 0, storey = 0;  // storey from 1
    std::string colour;              // awnings: the unit's colour
    std::vector<std::pair<std::string, double>> parts;  // each part's tier and value (an awning's drop share, a leaf's angle)
};
inline std::vector<UnitRecord>*& unitLog()
{
    static thread_local std::vector<UnitRecord>* log = nullptr;
    return log;
}
inline void recordUnit(const char* op, int facade, int unit, int storey, const Distribution& d, const std::vector<Drawn>& drawn, const std::string& colour = {})
{
    std::vector<UnitRecord>* log = unitLog();
    if (!log) return;
    UnitRecord r{op, facade, unit, storey, colour, {}};
    for (const Drawn& x : drawn) r.parts.push_back({x.tier < d.tiers.size() ? d.tiers[x.tier].name : std::string(), x.value});
    log->push_back(std::move(r));
}

}  // namespace dn::arch::states

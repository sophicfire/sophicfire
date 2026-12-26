// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDView.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <mutex>

namespace dn {

namespace {

SubDView& current()
{
    static SubDView v;
    return v;
}
std::atomic<unsigned> generation{1};

std::mutex& optionsLock()
{
    static std::mutex m;
    return m;
}
std::map<std::string, std::map<std::string, std::string>>& options()
{
    static std::map<std::string, std::map<std::string, std::string>> o;
    return o;
}
std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

}  // namespace

const SubDView& subdView() { return current(); }

void setSubDView(const SubDView& v)
{
    SubDView n = v;
    n.level = std::clamp(n.level, -1, kSubDMaxLevel);
    n.opacity = std::clamp(n.opacity, 0.3, 1.0);
    n.gridLines = std::clamp(n.gridLines, 0, 2);
    if (n.level != current().level) ++generation;
    current() = n;
}

unsigned subdViewGeneration() { return generation.load(); }

namespace {
SubDBudget& budget()
{
    static SubDBudget b;
    return b;
}
int levelsUnder(double quads, double cap, bool limited, int level)
{
    if (level >= 1 && !limited) return level;  // set in the SubD panel, and all of them fit
    const int most = level >= 1 ? level : kSubDMaxLevel;
    int k = 1;
    while (k < most && quads * std::pow(4.0, k + 1) <= cap) ++k;
    return k;
}
}  // namespace

const SubDBudget& subdBudget() { return budget(); }

int subdLevelsFor(double controlQuads) { return levelsUnder(controlQuads, budget().objectCap, budget().limited, current().level); }

bool setSubDShownQuads(const std::vector<double>& controlQuads, double total)
{
    if (!(total > 0)) total = kSubDTotalQuads;
    const int level = current().level;
    auto sum = [&](double cap, bool limited) {
        double t = 0;
        for (double q : controlQuads) t += q * std::pow(4.0, levelsUnder(q, cap, limited, level));
        return t;
    };
    SubDBudget b;
    b.objects = int(controlQuads.size());
    b.wanted = b.total = sum(kSubDObjectQuads, false);
    if (level != 0 && b.total > total) {
        b.limited = true;
        b.total = sum(b.objectCap, true);  // a panel level held to the cap each SubD has in Auto
        // A quarter of the cap at a time: the SubDs at the cap lose one level, the small ones keep theirs. At a cap
        // of 16 every SubD is at one level: nothing less is drawn.
        while (b.total > total && b.objectCap > 16.0) {
            b.objectCap /= 4.0;
            b.total = sum(b.objectCap, true);
        }
    }
    const bool changed = b.objectCap != budget().objectCap || b.limited != budget().limited;
    budget() = b;
    if (changed) ++generation;
    return changed;
}

std::string rememberedOption(const std::string& command, const std::string& option)
{
    std::lock_guard<std::mutex> lock(optionsLock());
    const auto c = options().find(lower(command));
    if (c == options().end()) return {};
    const auto o = c->second.find(lower(option));
    return o == c->second.end() ? std::string() : o->second;
}

void rememberOption(const std::string& command, const std::string& option, const std::string& value)
{
    std::lock_guard<std::mutex> lock(optionsLock());
    options()[lower(command)][lower(option)] = value;
}

const std::map<std::string, std::map<std::string, std::string>>& rememberedOptions() { return options(); }

}  // namespace dn

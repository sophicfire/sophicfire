// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "IntentFreeform.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace dn::intent {

std::vector<std::string> freeformOpsForQuery(const std::string& query)
{
    // Words that mean each op (whole words of the query, any case; a plural s or es counts as without).
    static const std::vector<std::pair<const char*, std::vector<const char*>>> words = {
        {"envelope", {"envelope", "shell", "skin", "loft", "lofted", "sweep", "swept", "enclosure", "pavilion"}},
        {"floors", {"floor", "storey", "story", "slab", "stories"}},
        {"panelize", {"panelize", "panelise", "panels", "panelling", "paneling", "cladding", "tessellate", "curtain"}},
        {"unroll", {"unroll", "unfold", "develop", "developable", "nest", "nesting"}},
        {"blend", {"blend", "bridge", "blendsrf"}},
        {"match", {"match", "matchsrf", "g2", "g1", "tangency"}},
        {"rebuild", {"rebuild", "lighter", "simplify", "refit"}},
        {"fair", {"fair", "fairing", "smoother", "wiggle", "wiggly"}},
        // Card 59B.
        {"flow_loft", {"flowing", "fluid", "curvy", "organic", "sections", "plans"}},
        {"flow_blob", {"blob", "blobby", "soft", "pebble", "blocks"}},
        {"ribbon", {"ribbon", "band", "continuous", "ramp", "hadid"}},
        {"shell_roof", {"shell", "thin", "funicular", "isler", "canopy", "supports"}},
        {"ruled", {"ruled", "ruledsrf", "rulings"}},
        {"crumple", {"crumple", "crumpled", "crinkled", "folded", "gehry", "sheet", "sheets"}},
        {"planarize", {"planarize", "planarise", "planar", "facets", "faceted", "glass"}},
        {"flow_check", {"check", "quality", "intersection", "radius", "sharp"}},
    };
    std::vector<std::string> q;
    std::string w;
    for (char c : query + " ") {
        if (std::isalnum(static_cast<unsigned char>(c))) w += char(std::tolower(static_cast<unsigned char>(c)));
        else if (!w.empty()) q.push_back(w), w.clear();
    }
    auto same = [](const std::string& a, const std::string& b) {
        return a == b || (a.size() == b.size() + 1 && a.back() == 's' && a.compare(0, b.size(), b) == 0) ||
               (a.size() == b.size() + 2 && a.compare(a.size() - 2, 2, "es") == 0 && a.compare(0, b.size(), b) == 0);
    };
    std::vector<std::pair<int, std::string>> scored;
    for (const auto& [op, list] : words) {
        int n = 0;
        for (const std::string& t : q)
            for (const char* k : list)
                if (same(t, k)) ++n;
        if (n) scored.emplace_back(n, op);
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::string> out;
    for (const auto& [n, o] : scored) out.push_back(o);
    return out;
}

std::vector<double> floorLevels(double bottom, double top, double height, double first, double last, int count, double clearance)
{
    std::vector<double> out;
    if (!(height > 0) || !(top > bottom)) return out;
    const double start = std::isfinite(first) ? first : bottom + height;
    const double end = std::isfinite(last) ? last : top - std::max(clearance, 0.0);
    const double eps = 1e-9 * std::max(1.0, std::abs(top) + std::abs(bottom));
    for (int k = 0; k < 100000; ++k) {
        const double z = start + k * height;
        if (z > end + eps || z >= top - eps) break;
        if (count > 0 && int(out.size()) >= count) break;
        if (z > bottom + eps) out.push_back(z);
    }
    return out;
}

int nextPointCount(int start, int most, const std::vector<int>& within, const std::vector<int>& over)
{
    int lo = 0, hi = 0;  // the largest count over, the smallest within
    for (int n : over) lo = std::max(lo, n);
    for (int n : within) hi = hi == 0 ? n : std::min(hi, n);
    if (hi == 0) {  // none within yet: double
        const int next = lo == 0 ? start : std::min(most, lo * 2);
        return next > lo ? next : 0;
    }
    if (lo == 0) lo = std::max(1, start - 1);
    if (hi - lo <= 1) return 0;
    return lo + (hi - lo) / 2;
}

}  // namespace dn::intent

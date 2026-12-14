// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE3: see CageStations.h.
#include "core/CageStations.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <tuple>

#include "core/SectionCage.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, std::abs(v) >= 100 ? "%.0f" : "%.3g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

// The two points where a triangle crosses the plane coordinate[axis] = at (false: it does not cross).
bool cutTriangle(const std::array<ON_3dPoint, 3>& t, int axis, double at, ON_3dPoint& a, ON_3dPoint& b)
{
    const double d[3] = {t[0][axis] - at, t[1][axis] - at, t[2][axis] - at};
    ON_3dPoint c[3];
    int n = 0;
    for (int i = 0; i < 3 && n < 3; ++i) {
        const int j = (i + 1) % 3;
        if ((d[i] < 0 && d[j] >= 0) || (d[i] >= 0 && d[j] < 0)) {
            const double f = d[i] / (d[i] - d[j]);
            c[n++] = t[size_t(i)] + f * (t[size_t(j)] - t[size_t(i)]);
        }
    }
    if (n != 2) return false;
    a = c[0], b = c[1];
    return true;
}

}  // namespace

std::vector<std::vector<ON_3dPoint>> sectionLoops(const TriSoup& soup, int axis, double at)
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    for (const auto& t : soup.tris) {
        ON_3dPoint a, b;
        if (cutTriangle(t, axis, at, a, b) && a.DistanceTo(b) > 0) segs.emplace_back(a, b);
    }
    std::vector<std::vector<ON_3dPoint>> out;
    if (segs.empty()) return out;
    const double q = std::max((soup.box.IsValid() ? soup.box.Diagonal().Length() : 1.0) * 1e-6, 1e-12);
    using Key = std::tuple<long long, long long, long long>;
    auto key = [&](const ON_3dPoint& x) { return Key(std::llround(x.x / q), std::llround(x.y / q), std::llround(x.z / q)); };
    std::map<Key, std::vector<int>> ends;
    for (int i = 0; i < int(segs.size()); ++i) ends[key(segs[size_t(i)].first)].push_back(i), ends[key(segs[size_t(i)].second)].push_back(i);
    std::vector<char> used(segs.size(), 0);
    for (int s0 = 0; s0 < int(segs.size()); ++s0) {
        if (used[size_t(s0)]) continue;
        used[size_t(s0)] = 1;
        std::vector<ON_3dPoint> ch{segs[size_t(s0)].first, segs[size_t(s0)].second};
        for (int dir = 0; dir < 2; ++dir)
            for (;;) {
                const ON_3dPoint tip = dir == 0 ? ch.back() : ch.front();
                int next = -1;
                for (int k : ends[key(tip)])
                    if (!used[size_t(k)]) {
                        next = k;
                        break;
                    }
                if (next < 0) break;
                used[size_t(next)] = 1;
                const auto& sg = segs[size_t(next)];
                const ON_3dPoint other = key(sg.first) == key(tip) ? sg.second : sg.first;
                if (dir == 0) ch.push_back(other);
                else ch.insert(ch.begin(), other);
            }
        out.push_back(std::move(ch));
    }
    return out;
}

std::vector<StationPick> stationsFromOutline(const TriSoup& soup, int axis, const StationPickOptions& o, std::string& notes)
{
    std::vector<StationPick> picks;
    if (soup.tris.empty() || !soup.box.IsValid()) {
        notes = "nothing to read the outline from";
        return picks;
    }
    const int U = axis == 2 ? 1 : 2, C = 3 - axis - U;
    const double a0 = soup.box.m_min[axis], a1 = soup.box.m_max[axis], len = a1 - a0;
    if (len <= 0) return picks;
    const int n = std::max(40, o.bins);
    const double step = len / n;
    auto binAt = [&](int k) { return a0 + (k + 0.5) * step; };
    const double lo = -1e300;
    std::vector<double> top(static_cast<size_t>(n), lo), bot(static_cast<size_t>(n), -lo), wid(static_cast<size_t>(n), 0);
    // the cuts' points per bin (for the outer lower edge, read after the width is known)
    std::vector<std::vector<std::pair<double, double>>> pts(static_cast<size_t>(n));  // (|across|, up)
    for (const auto& t : soup.tris) {
        const double tmin = std::min({t[0][axis], t[1][axis], t[2][axis]}), tmax = std::max({t[0][axis], t[1][axis], t[2][axis]});
        const int k0 = std::max(0, int(std::ceil((tmin - a0) / step - 0.5 - 1e-6))), k1 = std::min(n - 1, int(std::floor((tmax - a0) / step - 0.5 + 1e-6)));
        for (int k = k0; k <= k1; ++k) {
            ON_3dPoint a, b;
            if (!cutTriangle(t, axis, binAt(k), a, b)) continue;
            for (const ON_3dPoint& p : {a, b}) {
                top[size_t(k)] = std::max(top[size_t(k)], p[U]);
                bot[size_t(k)] = std::min(bot[size_t(k)], p[U]);
                wid[size_t(k)] = std::max(wid[size_t(k)], std::abs(p[C]));
                pts[size_t(k)].emplace_back(std::abs(p[C]), p[U]);
            }
        }
    }
    int first = -1, last = -1;
    for (int k = 0; k < n; ++k)
        if (top[size_t(k)] > lo) {
            if (first < 0) first = k;
            last = k;
        }
    if (first < 0 || last - first < 10) {
        notes = "the outline is too short to read";
        return picks;
    }
    // the outer lower edge: the lowest point among those near the bin's widest (a side's lower edge, where arches show)
    std::vector<double> obot(static_cast<size_t>(n), -lo);
    for (int k = first; k <= last; ++k)
        for (const auto& [c, u] : pts[size_t(k)])
            if (c >= 0.88 * wid[size_t(k)]) obot[size_t(k)] = std::min(obot[size_t(k)], u);
    // gaps filled from the neighbours (a bin no triangle reached)
    for (auto* v : {&top, &bot, &wid, &obot})
        for (int k = first; k <= last; ++k)
            if (pts[size_t(k)].empty() || std::abs((*v)[size_t(k)]) >= 1e299) (*v)[size_t(k)] = (*v)[size_t(k - 1 >= first ? k - 1 : k + 1)];
    double H = 0;
    for (int k = first; k <= last; ++k) H = std::max(H, top[size_t(k)] - bot[size_t(k)]);
    const double aFirst = a0 + first * step, aLast = a0 + (last + 1) * step, L = aLast - aFirst;
    // the ends
    picks.push_back({aFirst + o.endInset * L, "the start end (the outline's end, " + num(100 * o.endInset) + " % in: the cap bulges past it)", 1000});
    picks.push_back({aLast - o.endInset * L, "the far end (the outline's end, " + num(100 * o.endInset) + " % in: the cap bulges past it)", 1000});
    // arches cut out of the outer lower edge: runs well above its usual height, away from the ends
    {
        std::vector<double> v;
        for (int k = first; k <= last; ++k) v.push_back(obot[size_t(k)]);
        std::nth_element(v.begin(), v.begin() + long(v.size() / 3), v.end());
        const double base = v[v.size() / 3];
        const double rise = 0.12 * H;
        const int margin = std::max(2, (last - first) / 30);
        int k = first + margin;
        int arches = 0;
        while (k <= last - margin) {
            if (obot[size_t(k)] <= base + rise) {
                ++k;
                continue;
            }
            int e = k;
            while (e + 1 <= last - margin && obot[size_t(e + 1)] > base + rise) ++e;
            const double runL = (e - k + 1) * step;
            if (runL >= 0.04 * L && e < last - margin) {
                // its middle: the centre of the run, weighted by how high the edge is (the arch's crown)
                double sw = 0, sa = 0, peak = lo;
                for (int j = k; j <= e; ++j) {
                    const double w = obot[size_t(j)] - base;
                    sw += w, sa += w * binAt(j), peak = std::max(peak, obot[size_t(j)]);
                }
                ++arches;
                const std::string id = "arch " + std::to_string(arches);
                picks.push_back({binAt(k) - 0.5 * step, id + "'s start edge (the lower outline rises into an arch)", 800});
                picks.push_back({sa / std::max(sw, 1e-12), id + "'s middle (its crown " + num(peak - base) + " above the lower edge)", 900});
                picks.push_back({binAt(e) + 0.5 * step, id + "'s far edge (the lower outline comes down out of the arch)", 800});
            }
            k = e + 1;
        }
        if (arches) notes += std::to_string(arches) + " arch(es) in the lower outline; ";
    }
    // the outlines' turns: the angle between the chords before and after each sample, over a window
    const int w = std::max(2, int(std::lround(0.015 * (last - first))));
    struct Line {
        const std::vector<double>* v;
        const char* name;
        int sense;  // +1: turning towards + up is concave (the top), -1 the other way (the bottom, the width)
    };
    const Line lines[3] = {{&top, "the top outline (side view)", 1}, {&obot, "the lower outline (side view)", -1}, {&wid, "the plan outline (half width, top view)", 1}};
    int turns = 0;
    for (const Line& ln : lines) {
        std::vector<double> ang(static_cast<size_t>(n), 0);
        for (int k = first + w; k <= last - w; ++k) {
            const double ax = w * step, y0 = (*ln.v)[size_t(k - w)], y1 = (*ln.v)[size_t(k)], y2 = (*ln.v)[size_t(k + w)];
            ang[size_t(k)] = (std::atan2(y2 - y1, ax) - std::atan2(y1 - y0, ax)) * 180 / ON_PI;
        }
        for (int k = first + w; k <= last - w; ++k) {
            const double a = std::abs(ang[size_t(k)]);
            if (a < o.minTurn) continue;
            bool peak = true;
            for (int j = std::max(first, k - w); j <= std::min(last, k + w) && peak; ++j)
                if (j != k && (std::abs(ang[size_t(j)]) > a || (std::abs(ang[size_t(j)]) == a && j < k))) peak = false;
            if (!peak) continue;
            const bool concave = ang[size_t(k)] * ln.sense > 0;
            ++turns;
            // the corner itself: within the window, where the outline bends most from one sample to the next (the same way)
            int at = k;
            double most = 0;
            for (int j = std::max(first + 1, k - w); j <= std::min(last - 1, k + w); ++j) {
                const double dd = ((*ln.v)[size_t(j + 1)] - 2 * (*ln.v)[size_t(j)] + (*ln.v)[size_t(j - 1)]) * (ang[size_t(k)] > 0 ? 1 : -1);
                if (dd > most) most = dd, at = j;
            }
            picks.push_back({binAt(at), std::string(ln.name) + " turns " + num(a) + " deg (" + (concave ? "concave: the foot of a rise or a step" : "convex: a crest or an edge") +
                                           ") at " + std::string(ln.v == &wid ? "half width " : "up ") + num((*ln.v)[size_t(at)]),
                             a});
        }
    }
    // the strongest first, none closer than the gap; at most maxCount
    std::stable_sort(picks.begin(), picks.end(), [](const StationPick& a, const StationPick& b) { return a.strength > b.strength; });
    std::vector<StationPick> kept;
    int close = 0, over = 0;
    std::string left;
    for (const auto& p : picks) {
        const StationPick* near = nullptr;
        for (const auto& k : kept)
            if (std::abs(k.at - p.at) < o.minGap * L) near = &k;
        if (near || int(kept.size()) >= o.maxCount) {
            ++(near ? close : over);
            // said, so a client can put it back (Stations=a,b,c) when both matter
            if (left.size() < 900) left += (left.empty() ? "" : "; ") + std::string("at ") + num(p.at) + ": " + p.why + (near ? " (near the one at " + num(near->at) + ")" : " (past the count)");
            continue;
        }
        kept.push_back(p);
    }
    std::sort(kept.begin(), kept.end(), [](const StationPick& a, const StationPick& b) { return a.at < b.at; });
    notes += std::to_string(turns) + " outline turn(s) over " + num(o.minTurn) + " deg";
    if (close) notes += "; " + std::to_string(close) + " within " + num(100 * o.minGap) + " % of the length of a stronger one (merged)";
    if (over) notes += "; " + std::to_string(over) + " weaker one(s) past the " + std::to_string(o.maxCount) + " allowed";
    if (!left.empty()) notes += "; left out: " + left;
    return kept;
}

// ---------------------------------------------------------------- card CAGE4

namespace {

double turnDeg(ON_3dVector a, ON_3dVector b)
{
    if (!a.Unitize() || !b.Unitize()) return 0;
    return std::acos(std::clamp(a * b, -1.0, 1.0)) * 180.0 / ON_PI;
}

// Dips repaired in place: an entry missing (NaN), or well under the largest on both sides within w places, is broken
// (and `grow` places round it); broken runs are filled linearly between the nearest good entries on either side. A run
// with good entries on one side only (at an end) is left missing. Gives the broken flags.
std::vector<char> repairDips(std::vector<double>& v, int w, double rel, int grow)
{
    const int n = int(v.size());
    std::vector<char> bad(static_cast<size_t>(n), 0);
    std::vector<double> thr(static_cast<size_t>(n), std::numeric_limits<double>::quiet_NaN());
    for (int b = 0; b < n; ++b) {
        if (std::isnan(v[size_t(b)])) {
            bad[size_t(b)] = 1;
            continue;
        }
        double ml = -1e300, mr = -1e300;
        for (int j = std::max(0, b - w); j < b; ++j)
            if (!std::isnan(v[size_t(j)])) ml = std::max(ml, v[size_t(j)]);
        for (int j = b + 1; j <= std::min(n - 1, b + w); ++j)
            if (!std::isnan(v[size_t(j)])) mr = std::max(mr, v[size_t(j)]);
        if (ml > -1e299 && mr > -1e299 && v[size_t(b)] < (1 - rel) * std::min(ml, mr)) bad[size_t(b)] = 1, thr[size_t(b)] = (1 - rel) * std::min(ml, mr);
    }
    // a dip longer than the window: its edges see the dip on one side, so each run spreads to the neighbours still under
    // its level
    for (bool more = true; more;) {
        more = false;
        for (int b = 0; b < n; ++b) {
            if (!bad[size_t(b)] || std::isnan(thr[size_t(b)])) continue;
            for (int j : {b - 1, b + 1})
                if (j >= 0 && j < n && !bad[size_t(j)] && !std::isnan(v[size_t(j)]) && v[size_t(j)] < thr[size_t(b)])
                    bad[size_t(j)] = 1, thr[size_t(j)] = thr[size_t(b)], more = true;
        }
    }
    std::vector<char> g = bad;
    for (int b = 0; b < n; ++b)
        if (bad[size_t(b)])
            for (int j = std::max(0, b - grow); j <= std::min(n - 1, b + grow); ++j)
                if (!std::isnan(v[size_t(j)])) g[size_t(j)] = 1;
    // keep the ends' own values: a run touching an end with no good entry beyond it is not grown into
    for (int b = 0; b < n; ++b) {
        if (!g[size_t(b)]) continue;
        int p = b - 1, q = b + 1;
        while (p >= 0 && (g[size_t(p)] || std::isnan(v[size_t(p)]))) --p;
        while (q < n && (g[size_t(q)] || std::isnan(v[size_t(q)]))) ++q;
        if (p >= 0 && q < n) {
            const double t = double(b - p) / double(q - p);
            v[size_t(b)] = v[size_t(p)] + t * (v[size_t(q)] - v[size_t(p)]);
        } else if (bad[size_t(b)]) {
            v[size_t(b)] = std::numeric_limits<double>::quiet_NaN();
        } else {
            g[size_t(b)] = 0;  // grown towards an end: kept as read
        }
    }
    return g;
}

// The farthest crossing of the ray o + t d (t > 0) with the segments (2D: across, up); -1 none.
double farthestHit(const std::vector<std::array<double, 4>>& segs, double ox, double oy, double dx, double dy)
{
    double best = -1;
    for (const auto& s : segs) {
        const double ex = s[2] - s[0], ey = s[3] - s[1];
        const double den = dx * ey - dy * ex;
        if (std::abs(den) < 1e-15) continue;
        const double wx = s[0] - ox, wy = s[1] - oy;
        const double t = (wx * ey - wy * ex) / den;
        const double u = (wx * dy - wy * dx) / den;
        if (t > 0 && u >= -1e-9 && u <= 1 + 1e-9) best = std::max(best, t);
    }
    return best;
}

std::vector<ON_3dPoint> byLength(const std::vector<ON_3dPoint>& p, int n)
{
    if (p.size() < 2 || n < 2) return p;
    double L = 0;
    for (size_t i = 1; i < p.size(); ++i) L += p[i].DistanceTo(p[i - 1]);
    std::vector<ON_3dPoint> out;
    size_t seg = 1;
    double done = 0;
    for (int k = 0; k < n; ++k) {
        const double want = L * k / (n - 1);
        while (seg + 1 < p.size() && done + p[seg].DistanceTo(p[seg - 1]) < want) done += p[seg].DistanceTo(p[seg - 1]), ++seg;
        const double len = p[seg].DistanceTo(p[seg - 1]);
        const double t = len > 1e-12 ? std::clamp((want - done) / len, 0.0, 1.0) : 0.0;
        out.push_back(p[seg - 1] + t * (p[seg] - p[seg - 1]));
    }
    out.front() = p.front(), out.back() = p.back();
    return out;
}

}  // namespace

std::vector<StationPick> fillStations(const std::vector<StationPick>& given0, const std::function<std::vector<ON_3dPoint>(double)>& sectionAt, double deg, double maxGap,
                                      int bins)
{
    std::vector<StationPick> given = given0;
    std::sort(given.begin(), given.end(), [](const StationPick& a, const StationPick& b) { return a.at < b.at; });
    if (given.size() < 2 || !(deg > 0)) return given;
    const double a0 = given.front().at, a1 = given.back().at;
    const int B = std::max(16, bins);
    std::vector<double> x(static_cast<size_t>(B));
    std::vector<std::vector<ON_3dPoint>> sec(static_cast<size_t>(B));
    size_t m = SIZE_MAX;
    for (int b = 0; b < B; ++b) {
        x[size_t(b)] = a0 + (a1 - a0) * double(b) / double(B - 1);
        sec[size_t(b)] = sectionAt(x[size_t(b)]);
        m = std::min(m, sec[size_t(b)].size());
    }
    if (m == 0 || m == SIZE_MAX) return given;
    // the lines calmed along the length (a faceted reference's small steps are not turns)
    for (int pass = 0; pass < 3; ++pass) {
        const auto c = sec;
        for (int b = 1; b + 1 < B; ++b)
            for (size_t j = 0; j < m; ++j) sec[size_t(b)][j] = 0.25 * c[size_t(b - 1)][j] + 0.5 * c[size_t(b)][j] + 0.25 * c[size_t(b + 1)][j];
    }
    // the lines' turning at each sample: the 75th percentile over the columns
    std::vector<double> turn(static_cast<size_t>(B), 0);
    for (int b = 1; b + 1 < B; ++b) {
        std::vector<double> t;
        for (size_t j = 0; j < m; ++j) t.push_back(turnDeg(sec[size_t(b)][j] - sec[size_t(b - 1)][j], sec[size_t(b + 1)][j] - sec[size_t(b)][j]));
        std::sort(t.begin(), t.end());
        turn[size_t(b)] = t[std::min(t.size() - 1, size_t(0.75 * double(t.size())))];
    }
    std::vector<StationPick> out;
    for (size_t g = 0; g + 1 < given.size(); ++g) {
        out.push_back(given[g]);
        const double ga = given[g].at, gb = given[g + 1].at, L = gb - ga;
        if (L <= 1e-9) continue;
        // the samples inside the gap, with the turning summed up to each
        std::vector<std::pair<double, double>> cum{{ga, 0}};
        double T = 0;
        for (int b = 0; b < B; ++b)
            if (x[size_t(b)] > ga && x[size_t(b)] < gb) T += turn[size_t(b)], cum.push_back({x[size_t(b)], T});
        cum.push_back({gb, T});
        const int k = std::max({1, int(std::ceil(T / deg - 0.1)), maxGap > 0 ? int(std::ceil(L / maxGap - 0.05)) : 1});
        const double beta = T > 1e-6 ? 0.6 : 0;
        auto mu = [&](size_t i) { return (1 - beta) * (cum[i].first - ga) / L + (T > 1e-6 ? beta * cum[i].second / T : 0); };
        for (int j = 1; j < k; ++j) {
            const double want = double(j) / k;
            size_t i = 1;
            while (i + 1 < cum.size() && mu(i) < want) ++i;
            const double m0 = mu(i - 1), m1 = mu(i);
            const double f = m1 - m0 > 1e-12 ? std::clamp((want - m0) / (m1 - m0), 0.0, 1.0) : 0.0;
            const double at = cum[i - 1].first + f * (cum[i].first - cum[i - 1].first);
            char b[200];
            std::snprintf(b, sizeof b, "fill %d of %d between %s and %s (the lines turn %s deg over the gap: %d gaps of about %s deg, at most %s long)", j, k - 1,
                          num(ga).c_str(), num(gb).c_str(), num(T).c_str(), k, num(T / k).c_str(), num(maxGap).c_str());
            out.push_back({at, b, 0});
        }
    }
    out.push_back(given.back());
    std::sort(out.begin(), out.end(), [](const StationPick& a, const StationPick& b) { return a.at < b.at; });
    return out;
}

RefSections readRefSections(const TriSoup& soup, const RefSectionOptions& o)
{
    RefSections S;
    S.axis = std::clamp(o.axis, 0, 2);
    S.U = S.axis == 2 ? 1 : 2;
    S.C = 3 - S.axis - S.U;
    const int A = S.axis, U = S.U, C = S.C;
    if (soup.tris.empty() || !soup.box.IsValid()) return S.why = "the reference has no triangles", S;
    S.lo = soup.box.m_min[A], S.hi = soup.box.m_max[A];
    const double L = S.hi - S.lo;
    if (!(L > 0)) return S.why = "the reference has no length along the axis", S;
    const int B = std::max(40, o.bins), K = std::max(21, o.rays | 1);
    std::vector<std::vector<std::array<double, 4>>> segs(static_cast<size_t>(B));
    std::vector<double> at(static_cast<size_t>(B)), zmin(static_cast<size_t>(B), 1e300), zmax(static_cast<size_t>(B), -1e300), wmax(static_cast<size_t>(B), 0);
    for (int b = 0; b < B; ++b) at[size_t(b)] = S.lo + L * (0.004 + 0.992 * (b + 0.5) / B);
    const double step = 0.992 * L / B;
    for (const auto& t : soup.tris) {
        const double tmin = std::min({t[0][A], t[1][A], t[2][A]}), tmax = std::max({t[0][A], t[1][A], t[2][A]});
        const int b0 = std::max(0, int(std::floor((tmin - at[0]) / step))), b1 = std::min(B - 1, int(std::ceil((tmax - at[0]) / step)));
        for (int b = b0; b <= b1; ++b) {
            ON_3dPoint p, q;
            if (!cutTriangle(t, A, at[size_t(b)], p, q) || p.DistanceTo(q) <= 0) continue;
            segs[size_t(b)].push_back({p[C], p[U], q[C], q[U]});
            for (const ON_3dPoint& x : {p, q}) {
                zmin[size_t(b)] = std::min(zmin[size_t(b)], x[U]);
                zmax[size_t(b)] = std::max(zmax[size_t(b)], x[U]);
                wmax[size_t(b)] = std::max(wmax[size_t(b)], std::abs(x[C]));
            }
        }
    }
    double top = -1e300, bot = 1e300;
    for (int b = 0; b < B; ++b)
        if (!segs[size_t(b)].empty()) top = std::max(top, zmax[size_t(b)]), bot = std::min(bot, zmin[size_t(b)]), S.halfW = std::max(S.halfW, wmax[size_t(b)]);
    if (top < bot) return S.why = "the reference's cuts are empty", S;
    S.halfH = std::max(0.5 * (top - bot), 1e-9);
    // the centres' heights: the lower edge raised by an arch (no wheel there) put back between its neighbours
    std::vector<double> depth(static_cast<size_t>(B), std::numeric_limits<double>::quiet_NaN());
    for (int b = 0; b < B; ++b)
        if (!segs[size_t(b)].empty()) depth[size_t(b)] = top - zmin[size_t(b)];
    const int W = std::max(3, int(0.12 * B));
    repairDips(depth, W, 0.15, 2);
    S.at.clear(), S.zc.clear();
    std::vector<int> keep;
    for (int b = 0; b < B; ++b) {
        if (segs[size_t(b)].empty()) continue;
        const double zlo = std::isnan(depth[size_t(b)]) ? zmin[size_t(b)] : top - depth[size_t(b)];
        keep.push_back(b);
        S.at.push_back(at[size_t(b)]);
        S.zc.push_back(0.5 * (zlo + zmax[size_t(b)]));
    }
    const int n = int(keep.size());
    if (n < 4) return S.why = "the reference is cut at too few places", S;
    S.theta.resize(size_t(K));
    for (int k = 0; k < K; ++k) S.theta[size_t(k)] = 0.5 * ON_PI - ON_PI * double(k) / double(K - 1);
    S.r.assign(size_t(n), std::vector<double>(size_t(K), std::numeric_limits<double>::quiet_NaN()));
    S.filled.assign(size_t(n), std::vector<char>(size_t(K), 0));
    for (int i = 0; i < n; ++i) {
        const auto& sg = segs[size_t(keep[size_t(i)])];
        for (int k = 0; k < K; ++k) {
            const double dx = std::cos(S.theta[size_t(k)]) * S.halfW, dy = std::sin(S.theta[size_t(k)]) * S.halfH;
            const double t = std::max(farthestHit(sg, 0, S.zc[size_t(i)], dx, dy), farthestHit(sg, 0, S.zc[size_t(i)], -dx, dy));
            if (t > 0) S.r[size_t(i)][size_t(k)] = t;
        }
    }
    // each ray along the length: broken places filled between the good ones either side
    const int Wn = std::max(3, int(0.12 * n));
    for (int k = 0; k < K; ++k) {
        std::vector<double> v(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) v[size_t(i)] = S.r[size_t(i)][size_t(k)];
        const auto g = repairDips(v, Wn, 0.15, 2);
        for (int i = 0; i < n; ++i) {
            S.r[size_t(i)][size_t(k)] = v[size_t(i)];
            if (g[size_t(i)]) S.filled[size_t(i)][size_t(k)] = 1, ++S.filledRays;
        }
    }
    // what is still missing (an end): from the neighbouring rays at the same place
    for (int i = 0; i < n; ++i) {
        auto& r = S.r[size_t(i)];
        for (int k = 0; k < K; ++k) {
            if (!std::isnan(r[size_t(k)])) continue;
            int p = k - 1, q = k + 1;
            while (p >= 0 && std::isnan(r[size_t(p)])) --p;
            while (q < K && std::isnan(r[size_t(q)])) ++q;
            if (p >= 0 && q < K) r[size_t(k)] = r[size_t(p)] + (r[size_t(q)] - r[size_t(p)]) * double(k - p) / double(q - p);
            else if (p >= 0) r[size_t(k)] = r[size_t(p)];
            else if (q < K) r[size_t(k)] = r[size_t(q)];
            else r[size_t(k)] = 0.01;
            S.filled[size_t(i)][size_t(k)] = 1;
        }
    }
    // calm along the length (o.calm passes, the ends kept): a low-poly reference's facets do not step the lines
    for (int pass = 0; pass < o.calm; ++pass)
        for (int k = 0; k < K; ++k) {
            std::vector<double> v(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) v[size_t(i)] = S.r[size_t(i)][size_t(k)];
            for (int i = 1; i + 1 < n; ++i) S.r[size_t(i)][size_t(k)] = 0.25 * v[size_t(i - 1)] + 0.5 * v[size_t(i)] + 0.25 * v[size_t(i + 1)];
        }
    // the half section's end: its lower outer corner (the median over the middle places), or the bottom's centre
    S.endAt.assign(static_cast<size_t>(n), double(K - 1));
    if (o.closeBottom) {
        S.endRay = K - 1;
    } else {
        std::vector<int> ends;
        std::vector<double> each(static_cast<size_t>(n), 0);
        for (int i = 0; i < n; ++i) {
            double best = -1e300;
            int at2 = K - 1;
            const double lowZ = top - (std::isnan(depth[size_t(keep[size_t(i)])]) ? top - zmin[size_t(keep[size_t(i)])] : depth[size_t(keep[size_t(i)])]);
            for (int k = K / 2; k < K; ++k) {
                const double rr = S.r[size_t(i)][size_t(k)];
                const double x = rr * std::cos(S.theta[size_t(k)]) * S.halfW, u = S.zc[size_t(i)] + rr * std::sin(S.theta[size_t(k)]) * S.halfH;
                const double v = x / S.halfW - (u - lowZ) / (2 * S.halfH);
                if (v > best) best = v, at2 = k;
            }
            each[size_t(i)] = at2;
            if (i >= n / 10 && i < n - n / 10) ends.push_back(at2);
        }
        std::sort(ends.begin(), ends.end());
        S.endRay = ends.empty() ? K - 1 : ends[ends.size() / 2];
        // each place's own end (its lower outer corner), the median of its neighbours, calmed along the length
        for (int i = 0; i < n; ++i) {
            std::vector<double> w;
            for (int j = std::max(0, i - 4); j <= std::min(n - 1, i + 4); ++j) w.push_back(each[size_t(j)]);
            std::sort(w.begin(), w.end());
            S.endAt[size_t(i)] = w[w.size() / 2];
        }
        for (int pass = 0; pass < 4; ++pass) {
            const auto c = S.endAt;
            for (int i = 1; i + 1 < n; ++i) S.endAt[size_t(i)] = 0.25 * c[size_t(i - 1)] + 0.5 * c[size_t(i)] + 0.25 * c[size_t(i + 1)];
        }
    }
    // arches: runs along the length where the lower side was filled
    {
        const int k0 = int(0.55 * S.endRay);
        std::vector<double> share(static_cast<size_t>(n), 0);
        for (int i = 0; i < n; ++i) {
            int f = 0;
            for (int k = k0; k <= S.endRay; ++k) f += S.filled[size_t(i)][size_t(k)];
            share[size_t(i)] = double(f) / double(S.endRay - k0 + 1);
        }
        int i = n / 20;
        while (i < n - n / 20) {
            if (share[size_t(i)] < 0.3) {
                ++i;
                continue;
            }
            int e = i;
            while (e + 1 < n - n / 20 && share[size_t(e + 1)] >= 0.3) ++e;
            if (S.at[size_t(e)] - S.at[size_t(i)] >= 0.03 * L && S.filled[size_t((i + e) / 2)][size_t(S.endRay)]) {
                RefArch a;
                a.from = S.at[size_t(i)], a.to = S.at[size_t(e)];
                a.crown = -1e300, a.bottom = 1e300;
                for (int j = i; j <= e; ++j) {
                    const double lowZ = top - (std::isnan(depth[size_t(keep[size_t(j)])]) ? 0 : depth[size_t(keep[size_t(j)])]);
                    a.bottom = std::min(a.bottom, lowZ);
                    // the top of the filled run up from the bottom
                    for (int k = S.endRay; k >= k0 && S.filled[size_t(j)][size_t(k)]; --k) {
                        const double rr = S.r[size_t(j)][size_t(k)];
                        a.crown = std::max(a.crown, S.zc[size_t(j)] + rr * std::sin(S.theta[size_t(k)]) * S.halfH);
                    }
                }
                if (!S.arches.empty() && a.from - S.arches.back().to < 0.04 * L) {  // one arch read in two pieces
                    RefArch& b = S.arches.back();
                    b.to = a.to, b.crown = std::max(b.crown, a.crown), b.bottom = std::min(b.bottom, a.bottom);
                } else {
                    S.arches.push_back(a);
                }
            }
            i = e + 1;
        }
    }
    S.notes = "the reference cut at " + std::to_string(n) + " places, " + std::to_string(K) + " rays a half section (the half section ends at ray " +
              std::to_string(S.endRay) + (o.closeBottom ? ", the bottom's centre" : ", its lower outer corner: the bottom left open") + "); " +
              std::to_string(S.filledRays) + " broken ray crossings filled between the good places either side along the length";
    if (!S.arches.empty()) S.notes += "; " + std::to_string(S.arches.size()) + " arch(es) closed where the lower side was missing";
    S.ok = true;
    return S;
}

std::vector<ON_3dPoint> refSectionAt(const RefSections& s, double at)
{
    std::vector<ON_3dPoint> out;
    if (!s.ok || s.at.empty()) return out;
    size_t i = 0;
    while (i + 2 < s.at.size() && s.at[i + 1] < at) ++i;
    const double span = s.at[i + 1] - s.at[i];
    const double w = span > 1e-12 ? std::clamp((at - s.at[i]) / span, 0.0, 1.0) : 0.0;
    const double zc = s.zc[i] + w * (s.zc[i + 1] - s.zc[i]);
    const int K = int(s.theta.size());
    // the same count of points everywhere (endRay + 1), spread over the rays down to this place's own end
    const double e = s.endAt.size() == s.at.size() ? s.endAt[i] + w * (s.endAt[i + 1] - s.endAt[i]) : double(s.endRay);
    auto rAt = [&](size_t row, double t) {
        const int k0 = std::clamp(int(std::floor(t)), 0, K - 1), k1 = std::min(K - 1, k0 + 1);
        const double f = t - k0;
        return s.r[row][size_t(k0)] + f * (s.r[row][size_t(k1)] - s.r[row][size_t(k0)]);
    };
    for (int k = 0; k <= s.endRay; ++k) {
        const double t = s.endRay > 0 ? e * k / s.endRay : 0.0;
        const double r = rAt(i, t) + w * (rAt(i + 1, t) - rAt(i, t));
        const double th = 0.5 * ON_PI - ON_PI * t / double(K - 1);
        ON_3dPoint p(0, 0, 0);
        p[s.axis] = at;
        p[s.C] = std::max(0.0, r * std::cos(th) * s.halfW);
        p[s.U] = zc + r * std::sin(th) * s.halfH;
        out.push_back(p);
    }
    if (!out.empty()) out.front()[s.C] = 0;
    return out;
}

bool cageFromReference(const TriSoup& soup0, const RefCageOptions& o, CageSpec& spec, std::vector<std::string>& stationWhy, std::string& notes, std::string& why)
{
    int dropped = 0;
    const TriSoup soup = withoutSmallParts(soup0, 0.03, &dropped);
    RefSectionOptions ro = o.read;
    ro.axis = spec.axis;
    const RefSections S = readRefSections(soup, ro);
    if (!S.ok) return why = S.why, false;
    const int A = S.axis, U = S.U;
    const double L = S.hi - S.lo, H = 2 * S.halfH;
    if (dropped) notes += std::to_string(dropped) + " small separate part(s) of the reference left out; ";
    notes += S.notes + ". ";
    // the stations
    std::vector<StationPick> picks;
    if (o.autoStations) {
        StationPickOptions po;
        po.maxCount = o.maxTurnStations;
        std::string pn;
        picks = stationsFromOutline(soup, A, po, pn);
        notes += "turn stations from the outline (" + pn + "); ";
    } else {
        for (double a : o.stations) picks.push_back({a, "given", 0});
    }
    if (picks.size() < 2) return why = "fewer than two stations (the reference's outline could not be read)", false;
    const int turnStations = int(picks.size());
    if (o.fill) picks = fillStations(picks, [&](double a) { return refSectionAt(S, a); }, o.fillDeg, o.maxGapShare * L, 64);
    const int n = int(picks.size());
    notes += std::to_string(turnStations) + " turn station(s)" + (o.fill ? " and " + std::to_string(n - turnStations) + " fill station(s) by the angle rule" : "") + ". ";
    // each station's dense half section, calmed a little (the facets of a low-poly reference)
    std::vector<std::vector<ON_3dPoint>> D(static_cast<size_t>(n));
    for (int s = 0; s < n; ++s) {
        auto d = refSectionAt(S, picks[size_t(s)].at);
        for (int pass = 0; pass < 4; ++pass) {
            const auto c = d;
            for (size_t k = 1; k + 1 < d.size(); ++k) d[k] = 0.25 * c[k - 1] + 0.5 * c[k] + 0.25 * c[k + 1];
        }
        if (!d.empty()) d.front()[S.C] = 0;
        D[size_t(s)] = std::move(d);
    }
    const int K = int(D[0].size());
    if (K < 8) return why = "the half sections are too short", false;
    // corners: each station's strong turns over a short stretch, kept where most stations share them
    const int w = 3;
    std::vector<std::vector<double>> turnW(static_cast<size_t>(n), std::vector<double>(size_t(K), 0));
    std::vector<std::vector<int>> peaks(static_cast<size_t>(n));
    for (int s = 0; s < n; ++s) {
        for (int k = w; k + w < K; ++k) turnW[size_t(s)][size_t(k)] = turnDeg(D[size_t(s)][size_t(k)] - D[size_t(s)][size_t(k - w)], D[size_t(s)][size_t(k + w)] - D[size_t(s)][size_t(k)]);
        for (int k = w + 1; k + w + 1 < K; ++k) {
            const double t = turnW[size_t(s)][size_t(k)];
            if (t < o.cornerDeg) continue;
            bool peak = true;
            for (int j = k - w; j <= k + w && peak; ++j)
                if (j != k && (turnW[size_t(s)][size_t(j)] > t || (turnW[size_t(s)][size_t(j)] == t && j < k))) peak = false;
            if (peak) peaks[size_t(s)].push_back(k);
        }
    }
    std::vector<int> hist(static_cast<size_t>(K), 0);
    for (int s = 0; s < n; ++s) {
        std::vector<char> hit(static_cast<size_t>(K), 0);
        for (int k : peaks[size_t(s)])
            for (int j = std::max(0, k - 2); j <= std::min(K - 1, k + 2); ++j) hit[size_t(j)] = 1;
        for (int k = 0; k < K; ++k) hist[size_t(k)] += hit[size_t(k)];
    }
    std::vector<int> cols;
    {
        std::vector<int> order(static_cast<size_t>(K));
        for (int k = 0; k < K; ++k) order[size_t(k)] = k;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return hist[size_t(a)] > hist[size_t(b)]; });
        const int need = std::max(2, int(std::ceil(o.cornerShare * n)));
        for (int k : order) {
            if (hist[size_t(k)] < need) break;
            if (k <= 3 || k >= K - 4) continue;
            bool near = false;
            for (int c : cols) near = near || std::abs(c - k) <= 6;
            if (!near) cols.push_back(k);
        }
        std::sort(cols.begin(), cols.end());
    }
    const int J = int(cols.size());
    // each station's corner at its own peak near the column (else at the column), evened out between stations
    std::vector<std::vector<int>> at(static_cast<size_t>(n), std::vector<int>(size_t(J)));
    for (int s = 0; s < n; ++s)
        for (int j = 0; j < J; ++j) {
            int best = cols[size_t(j)], d = 7;
            for (int k : peaks[size_t(s)])
                if (std::abs(k - cols[size_t(j)]) < d) d = std::abs(k - cols[size_t(j)]), best = k;
            at[size_t(s)][size_t(j)] = best;
        }
    for (int j = 0; j < J; ++j) {
        std::vector<int> v(static_cast<size_t>(n));
        for (int s = 0; s < n; ++s) v[size_t(s)] = at[size_t(s)][size_t(j)];
        for (int s = 1; s + 1 < n; ++s) {
            int a = v[size_t(s - 1)], b = v[size_t(s)], c = v[size_t(s + 1)];
            at[size_t(s)][size_t(j)] = std::max(std::min(a, b), std::min(std::max(a, b), c));
        }
    }
    for (int s = 0; s < n; ++s)
        for (int j = 0; j < J; ++j) {
            const int lo = j ? at[size_t(s)][size_t(j - 1)] + 2 : 2, hi = K - 3 - 2 * (J - 1 - j);
            at[size_t(s)][size_t(j)] = std::clamp(at[size_t(s)][size_t(j)], lo, std::max(lo, hi));
        }
    // the reference's turn radius at each corner: the shortest stretch holding nine tenths of its turning, over the angle
    std::vector<double> radius(static_cast<size_t>(J), 0), angle(static_cast<size_t>(J), 0);
    for (int j = 0; j < J; ++j) {
        std::vector<double> rs, as;
        for (int s = 0; s < n; ++s) {
            const auto& d = D[size_t(s)];
            const int c = at[size_t(s)][size_t(j)];
            const int a0 = std::max(1, c - 8), a1 = std::min(K - 2, c + 8);
            std::vector<double> t;
            double total = 0;
            for (int k = a0; k <= a1; ++k) t.push_back(turnDeg(d[size_t(k)] - d[size_t(k - 1)], d[size_t(k + 1)] - d[size_t(k)])), total += t.back();
            if (total <= 1e-6) continue;
            double bestLen = 1e300;
            for (size_t x = 0; x < t.size(); ++x) {
                double acc = 0, len = 0;
                for (size_t y = x; y < t.size(); ++y) {
                    acc += t[y];
                    if (y > x) len += d[size_t(a0) + y].DistanceTo(d[size_t(a0) + y - 1]);
                    if (acc >= 0.9 * total) {
                        bestLen = std::min(bestLen, len);
                        break;
                    }
                }
            }
            rs.push_back(bestLen / (total * ON_PI / 180.0));
            as.push_back(total);
        }
        if (rs.empty()) continue;
        std::sort(rs.begin(), rs.end());
        std::sort(as.begin(), as.end());
        radius[size_t(j)] = rs[rs.size() / 2], angle[size_t(j)] = as[as.size() / 2];
    }
    // one indexing for all stations: the ends and the corners kept, each span between them resampled by length to the
    // most rays any station has there
    std::vector<int> spanCount(static_cast<size_t>(J + 1), 1);
    for (int s = 0; s < n; ++s)
        for (int j = 0; j <= J; ++j) {
            const int a = j ? at[size_t(s)][size_t(j - 1)] : 0, b = j < J ? at[size_t(s)][size_t(j)] : K - 1;
            spanCount[size_t(j)] = std::max(spanCount[size_t(j)], b - a);
        }
    std::vector<std::vector<ON_3dPoint>> table(static_cast<size_t>(n));
    std::vector<int> colIndex(static_cast<size_t>(J));
    for (int s = 0; s < n; ++s) {
        auto& row = table[size_t(s)];
        for (int j = 0; j <= J; ++j) {
            const int a = j ? at[size_t(s)][size_t(j - 1)] : 0, b = j < J ? at[size_t(s)][size_t(j)] : K - 1;
            std::vector<ON_3dPoint> piece(D[size_t(s)].begin() + a, D[size_t(s)].begin() + b + 1);
            const auto r = byLength(piece, spanCount[size_t(j)] + 1);
            for (size_t q = (j ? 1 : 0); q < r.size(); ++q) row.push_back(r[q]);
            if (j < J && s == 0) colIndex[size_t(j)] = int(row.size()) - 1;
        }
        for (auto& p : row) p[A] = picks[size_t(s)].at;
        row.front()[S.C] = 0;
    }
    // the fill stations faired along the length between the turn stations (which stay as read): each point eased towards
    // where its neighbours either side put it, so the reference's facets do not make the lines wobble
    if (o.fair > 0 && n >= 3) {
        std::vector<char> pinned(static_cast<size_t>(n), 0);
        for (int s = 0; s < n; ++s) pinned[size_t(s)] = s == 0 || s == n - 1 || picks[size_t(s)].why.rfind("fill", 0) != 0;
        const size_t m0 = table[0].size();
        for (int pass = 0; pass < o.fair; ++pass) {
            const auto c = table;
            for (int s = 1; s + 1 < n; ++s) {
                const double k = pinned[size_t(s)] ? o.fairTurn : 0.5;  // a turn station eased only a little
                if (k <= 0) continue;
                const double a0 = picks[size_t(s - 1)].at, a1 = picks[size_t(s + 1)].at, t = a1 - a0 > 1e-9 ? (picks[size_t(s)].at - a0) / (a1 - a0) : 0.5;
                for (size_t q = 0; q < m0 && q < c[size_t(s)].size(); ++q) {
                    ON_3dPoint mid = c[size_t(s - 1)][q] + t * (c[size_t(s + 1)][q] - c[size_t(s - 1)][q]);
                    mid[A] = picks[size_t(s)].at;
                    table[size_t(s)][q] = (1 - k) * c[size_t(s)][q] + k * mid;
                }
            }
        }
        notes += "the stations faired along the length (" + std::to_string(o.fair) + " passes; the turn stations eased by " + num(o.fairTurn) + " a pass, the fill stations by 0.5). ";
    }
    spec.stations = std::move(table);
    spec.flat = true;
    spec.mirror = true;
    spec.closedLoops = false;
    spec.creases.clear();
    // the corner lines: a tight pair sized by the reference's radius, or a soft named line when the turn is wide
    const double span = o.maxSpan > 0 ? o.maxSpan : o.maxGapShare * L * 1.6;
    std::string lineWords;
    for (int j = 0; j < J; ++j) {
        CageCrease c;
        c.name = "line" + std::to_string(j + 1);
        c.station = false;
        c.index = colIndex[size_t(j)];
        const double R = std::max(radius[size_t(j)], 0.002 * L);
        if (o.support && R < 0.35 * span) c.tight = R;
        else c.soft = true;
        spec.creases.push_back(c);
        const ON_3dPoint& p = spec.stations[size_t(n / 2)][size_t(c.index)];
        lineWords += (lineWords.empty() ? "" : "; ") + c.name + " at point " + std::to_string(c.index) + " (up " + num(p[U]) + " mid-length, turning " + num(angle[size_t(j)]) +
                     " deg on radius " + num(radius[size_t(j)]) + (c.tight > 0 ? ": a tight pair" : ": soft, the turn is wide") + ")";
    }
    if (J) notes += std::to_string(J) + " corner line(s) the sections share: " + lineWords + ". ";
    else notes += "no corner the sections share (over " + num(o.cornerDeg) + " deg): the sections are smooth all round. ";
    // rings across at the top outline's turns: from the centre line to the first corner line (or half way round)
    if (o.rings) {
        const int to = J ? colIndex[0] : int(spec.stations[0].size()) / 2;
        int rings = 0;
        for (int s = 1; s + 1 < n; ++s) {
            const auto& p = picks[size_t(s)];
            if (p.why.find("top outline") == std::string::npos || p.strength < 15) continue;
            CageCrease c;
            c.name = "ring" + std::to_string(s);
            c.station = true;
            c.index = s;
            c.from = 0, c.to = to;
            if (o.support) c.tight = 0.006 * L;
            else c.soft = true;
            spec.creases.push_back(c);
            ++rings;
        }
        if (rings) notes += std::to_string(rings) + " ring(s) across at the top outline's turns (ringN at station N, points 0-" + std::to_string(to) + "). ";
    }
    // the caps reach the reference's ends
    if (spec.caps[0].bulge < 0) spec.caps[0].bulge = std::max(0.0, 0.85 * (picks.front().at - S.lo));
    if (spec.caps[1].bulge < 0) spec.caps[1].bulge = std::max(0.0, 0.85 * (S.hi - picks.back().at));
    // each section resampled by curvature
    std::string w2;
    if (!cageAutoPoints(spec, o.spanDeg, o.maxSpan > 0 ? o.maxSpan : 1.5 * o.maxGapShare * L, notes, w2)) return why = w2, false;
    stationWhy.clear();
    for (const auto& p : picks) stationWhy.push_back(p.why);
    // the arches found: Opening= words for them in the table's indices
    if (!S.arches.empty()) {
        std::string words;
        const int m = int(spec.stations[0].size());
        int k = 0;
        for (const auto& a : S.arches) {
            int s0 = 0, s1 = n - 1;
            for (int s = 0; s < n; ++s)
                if (picks[size_t(s)].at <= a.from + 0.01 * L) s0 = s;
            for (int s = n - 1; s >= 0; --s)
                if (picks[size_t(s)].at >= a.to - 0.01 * L) s1 = s;
            if (s1 <= s0) continue;
            const int sm = (s0 + s1) / 2;
            int pc = m - 2;
            for (int j = m - 2; j >= 1; --j)
                if (spec.stations[size_t(sm)][size_t(j)][U] <= a.crown + 0.02 * H) pc = j;
                else break;
            const double half = 0.5 * (a.to - a.from), h = std::max(a.crown - a.bottom, 1e-6);
            const double R = (half * half + h * h) / (2 * h);
            words += (words.empty() ? "" : ",") + std::string("arch") + std::to_string(++k) + "@s" + std::to_string(s0) + "-" + std::to_string(s1) + ":p" +
                     std::to_string(pc) + "-" + std::to_string(m - 1) + ":arch=" + num(R) + ":ca=" + num(0.5 * (a.from + a.to)) + ":cu=" + num(a.crown - R) + ":rings=2";
        }
        if (!words.empty())
            notes += "the arches read off the reference (where its lower side was missing): SectionCage Id=ID Opening=" + words +
                     " opens them (arch=R and its centre ca, cu: give the wheel's radius plus its clearance and the wheel's centre when you know them). ";
    }
    return true;
}

}  // namespace dn

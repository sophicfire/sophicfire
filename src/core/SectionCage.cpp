// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE (docs/commands/section_cage.md): a quad SubD cage from a table of sections. See SectionCage.h.

#include "core/SectionCage.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

#include "core/MeshSubDParts.h"
#include "core/nodes/Json.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}
std::optional<double> number(const std::string& s)
{
    if (s.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != 0) return std::nullopt;
    return v;
}
bool yes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "true" || l == "1" || l == "on";
}
bool nameOk(const std::string& n)
{
    if (n.empty()) return false;
    for (char c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')) return false;
    return true;
}
// "3-5" or "3": a range of indices.
bool range(const std::string& s, int& a, int& b)
{
    const size_t d = s.find('-', 1);
    const auto x = number(d == std::string::npos ? s : s.substr(0, d));
    const auto y = d == std::string::npos ? x : number(s.substr(d + 1));
    if (!x || !y) return false;
    a = int(*x), b = int(*y);
    return true;
}
const char* axisWord(int a) { return a == 0 ? "X" : a == 1 ? "Y" : "Z"; }
// Card CAGE2 (7): a tight line's support loops sit this many radii from it (measured on the limit surface by
// cage_tight_turn_radius: support loops at the gap d either side of a line turn it on a radius of about d).
constexpr double kTightGap = 2.0;  // calibrated (tests/test_cage2.cpp): support loops at 2 R tan(phi/2) give a turn of radius R

double polyLength(const std::vector<ON_3dPoint>& p)
{
    double L = 0;
    for (size_t i = 1; i < p.size(); ++i) L += p[i].DistanceTo(p[i - 1]);
    return L;
}
// The polyline through p resampled to n points evenly by length, ends kept.
std::vector<ON_3dPoint> resampled(const std::vector<ON_3dPoint>& p, int n)
{
    if (p.size() < 2 || n < 2) return p;
    const double L = polyLength(p);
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
    out.front() = p.front();
    out.back() = p.back();
    return out;
}

// Card CAGE4: a polyline made smooth by centripetal Catmull-Rom through its points, `sub` pieces a segment; a corner
// (no smoothing across) at the indices in `corners`. Gives the dense points and, for each given point, its index there.
std::vector<ON_3dPoint> smoothDense(const std::vector<ON_3dPoint>& p, int sub, const std::set<int>& corners, std::vector<int>& at)
{
    const int n = int(p.size());
    at.assign(size_t(n), 0);
    if (n < 3 || sub < 2) {
        for (int i = 0; i < n; ++i) at[size_t(i)] = i;
        return p;
    }
    std::vector<ON_3dPoint> out;
    for (int i = 0; i + 1 < n; ++i) {
        at[size_t(i)] = int(out.size());
        const ON_3dPoint P1 = p[size_t(i)], P2 = p[size_t(i + 1)];
        // the outer points: mirrored across a corner or an end (a straight start)
        const ON_3dPoint P0 = (i == 0 || corners.count(i)) ? P1 + (P1 - P2) : p[size_t(i - 1)];
        const ON_3dPoint P3 = (i + 2 >= n || corners.count(i + 1)) ? P2 + (P2 - P1) : p[size_t(i + 2)];
        auto tj = [](const ON_3dPoint& a, const ON_3dPoint& b, double t) { return t + std::max(std::sqrt(a.DistanceTo(b)), 1e-9); };
        const double t0 = 0, t1 = tj(P0, P1, t0), t2 = tj(P1, P2, t1), t3 = tj(P2, P3, t2);
        out.push_back(P1);
        for (int k = 1; k < sub; ++k) {
            const double t = t1 + (t2 - t1) * double(k) / sub;
            const ON_3dPoint A1 = (t1 - t) / (t1 - t0) * P0 + (t - t0) / (t1 - t0) * P1;
            const ON_3dPoint A2 = (t2 - t) / (t2 - t1) * P1 + (t - t1) / (t2 - t1) * P2;
            const ON_3dPoint A3 = (t3 - t) / (t3 - t2) * P2 + (t - t2) / (t3 - t2) * P3;
            const ON_3dPoint B1 = (t2 - t) / (t2 - t0) * A1 + (t - t0) / (t2 - t0) * A2;
            const ON_3dPoint B2 = (t3 - t) / (t3 - t1) * A2 + (t - t1) / (t3 - t1) * A3;
            out.push_back((t2 - t) / (t2 - t1) * B1 + (t - t1) / (t2 - t1) * B2);
        }
    }
    at[size_t(n - 1)] = int(out.size());
    out.push_back(p.back());
    return out;
}

// Card CAGE4: one ring of quads round a region of faces, inside its rim (the edges it shares with faces outside it;
// the net's open edges are not rim): the rim's points copied `gap` in across the region (a mitre at each corner; a point
// on an open edge slides along the region's open edge), the region's faces moved onto the copies and a quad made
// between each rim edge and its copy. Gives old point -> copy, and the rim's edges (as the region's faces ran them).
std::map<int, int> ringInside(SubDNet& net, const std::vector<int>& region, double gap, std::vector<std::pair<int, int>>& rimOut)
{
    std::map<int, int> copy;
    rimOut.clear();
    if (region.empty() || !(gap > 0)) return copy;
    std::set<int> S(region.begin(), region.end());
    std::map<std::pair<int, int>, int> uses, netUses;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const auto k = SubDNet::key(F[i], F[(i + 1) % F.size()]);
            ++netUses[k];
            if (S.count(int(f))) ++uses[k];
        }
    }
    std::map<int, ON_3dVector> inSide, outSide;
    std::map<int, ON_3dPoint> slideTo;  // a rim point on an open edge: the region's open edge's other end
    for (int f : S) {
        const auto& F = net.faces[size_t(f)];
        const ON_3dVector n = net.normal(f);
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = F[(i + 1) % F.size()];
            const auto k = SubDNet::key(u, w);
            if (uses[k] == 1 && netUses[k] == 1) slideTo[u] = net.pts[size_t(w)], slideTo[w] = net.pts[size_t(u)];
            if (uses[k] != 1 || netUses[k] != 2) continue;
            rimOut.push_back({u, w});
            ON_3dVector p = ON_CrossProduct(n, net.pts[size_t(w)] - net.pts[size_t(u)]);
            if (!p.Unitize()) continue;
            outSide[u] = outSide.count(u) ? outSide[u] + p : p;
            inSide[w] = inSide.count(w) ? inSide[w] + p : p;
        }
    }
    if (rimOut.empty()) return copy;
    for (const auto& [u, w] : rimOut)
        for (int v : {u, w}) {
            if (copy.count(v)) continue;
            ON_3dVector off;
            if (const auto s = slideTo.find(v); s != slideTo.end()) {
                ON_3dVector d = s->second - net.pts[size_t(v)];
                const double len = d.Length();
                d.Unitize();
                off = std::min(gap, 0.45 * len) * d;
            } else {
                ON_3dVector p1 = inSide.count(v) ? inSide[v] : ON_3dVector::ZeroVector;
                ON_3dVector p2 = outSide.count(v) ? outSide[v] : ON_3dVector::ZeroVector;
                if (!p1.Unitize()) p1 = p2;
                if (!p2.Unitize()) p2 = p1;
                const double d = 1 + p1 * p2;
                off = d > 0.25 ? (gap / d) * (p1 + p2) : gap * p1;
                if (off.Length() > 3 * gap) off = (3 * gap / off.Length()) * off;
            }
            copy[v] = int(net.pts.size());
            net.pts.push_back(net.pts[size_t(v)] + off);
        }
    for (int f : S)
        for (int& v : net.faces[size_t(f)])
            if (copy.count(v)) v = copy[v];
    for (const auto& [u, w] : rimOut) net.faces.push_back({u, w, copy[w], copy[u]});
    return copy;
}

// Card CAGE4: degrees the polyline turns at each of its points (0 at the ends).
std::vector<double> turnsAt(const std::vector<ON_3dPoint>& q)
{
    std::vector<double> t(q.size(), 0);
    for (size_t i = 1; i + 1 < q.size(); ++i) {
        ON_3dVector u = q[i] - q[i - 1], v = q[i + 1] - q[i];
        if (!u.Unitize() || !v.Unitize()) continue;
        t[i] = std::acos(std::clamp(u * v, -1.0, 1.0)) * 180.0 / ON_PI;
    }
    return t;
}

// Card CAGE4: where k-1 points go along q (as shares of its length) so the k pieces share its turning and its length
// together (beta of the measure is the turn, the rest the length).
std::vector<double> placeByTurn(const std::vector<ON_3dPoint>& q, int k, double beta)
{
    std::vector<double> out;
    if (k < 2 || q.size() < 2) return out;
    const auto th = turnsAt(q);
    double L = 0, T = 0;
    for (size_t i = 1; i < q.size(); ++i) L += q[i].DistanceTo(q[i - 1]);
    for (size_t i = 1; i + 1 < q.size(); ++i) T += th[i];
    if (L <= 1e-12) return out;
    const double b = T > 1e-6 ? beta : 0;
    // the measure before and after each point, and the length there
    std::vector<double> mb(q.size()), ma(q.size()), s(q.size());
    double m = 0, len = 0;
    for (size_t i = 0; i < q.size(); ++i) {
        if (i) {
            const double l = q[i].DistanceTo(q[i - 1]);
            len += l, m += (1 - b) * l / L;
        }
        s[i] = len, mb[i] = m;
        if (b > 0) m += b * th[i] / T;
        ma[i] = m;
    }
    for (int j = 1; j < k; ++j) {
        const double want = double(j) / k * m;
        size_t i = 0;
        while (i + 1 < q.size() && mb[i + 1] < want) ++i;
        double u;
        if (want <= ma[i]) u = s[i];  // within the point's own turn: at the point
        else {
            const double d = mb[i + 1] - ma[i];
            const double f = d > 1e-15 ? std::clamp((want - ma[i]) / d, 0.0, 1.0) : 0.0;
            u = s[i] + f * (s[i + 1] - s[i]);
        }
        out.push_back(u / L);
    }
    return out;
}

// Card CAGE4: the point at a share u of q's length.
ON_3dPoint atShare(const std::vector<ON_3dPoint>& q, double u)
{
    double L = 0;
    for (size_t i = 1; i < q.size(); ++i) L += q[i].DistanceTo(q[i - 1]);
    const double want = std::clamp(u, 0.0, 1.0) * L;
    double done = 0;
    for (size_t i = 1; i < q.size(); ++i) {
        const double l = q[i].DistanceTo(q[i - 1]);
        if (done + l >= want) return l > 1e-15 ? q[i - 1] + ((want - done) / l) * (q[i] - q[i - 1]) : q[i];
        done += l;
    }
    return q.back();
}

}  // namespace

void cageResolveHeights(CageSpec& spec, std::string& notes)
{
    if (spec.stations.empty()) return;
    const auto& mid = spec.stations[spec.stations.size() / 2];
    const int m = int(mid.size()), C = cageAcross(spec.axis), U = cageUp(spec.axis);
    double wide = 0;
    for (const auto& p : mid) wide = std::max(wide, std::abs(p[C]));
    for (auto& c : spec.creases) {
        if (c.station || std::isnan(c.atUp)) continue;
        int best = -1;
        double d = 1e300;
        for (int j = 1; j + 1 < m; ++j)
            if (std::abs(mid[size_t(j)][C]) >= 0.5 * wide && std::abs(mid[size_t(j)][U] - c.atUp) < d) d = std::abs(mid[size_t(j)][U] - c.atUp), best = j;
        if (best < 0) continue;
        c.index = best;
        c.atUp = std::numeric_limits<double>::quiet_NaN();
        notes += c.name + "@up=... is the line through point " + std::to_string(best) + " (up " + num(mid[size_t(best)][U]) + " at the middle station). ";
    }
    spec.creases.erase(std::remove_if(spec.creases.begin(), spec.creases.end(), [](const CageCrease& c) { return !c.station && c.index < 0; }), spec.creases.end());
}

bool cageAutoPoints(CageSpec& spec, double deg, double span, std::string& notes, std::string& why)
{
    cageResolveHeights(spec, notes);
    const int n = int(spec.stations.size());
    if (n < 2) return why = "Points=auto needs two stations or more", false;
    if (!(deg > 0)) deg = 15;
    int most = 0;
    bool differ = false;
    for (const auto& s : spec.stations) {
        if (most && int(s.size()) != most) differ = true;
        most = std::max(most, int(s.size()));
    }
    if (differ)
        for (auto& s : spec.stations) s = resampled(s, most);
    const int m = int(spec.stations[0].size());
    if (m < 3) return why = "Points=auto needs sections of three points or more", false;
    const bool closed = spec.closedLoops;
    const int A = spec.axis;
    // the points kept where they are
    std::set<int> fixed = {0, closed ? m : m - 1};
    std::set<int> corners;  // creased (smoothing stops there)
    for (const auto& c : spec.creases) {
        if (!c.station) {
            if (c.index >= 0 && c.index < m) {
                fixed.insert(c.index);
                if (!c.soft) corners.insert(c.index);
            }
        } else {
            if (c.from >= 0 && c.from < m) fixed.insert(c.from);
            if (c.to >= 0 && c.to < m) fixed.insert(c.to);
        }
    }
    for (const auto& o : spec.openings) {
        if (o.p0 >= 0 && o.p0 < m) fixed.insert(o.p0);
        if (o.p1 >= 0 && o.p1 < m) fixed.insert(o.p1);
    }
    for (const auto& c : spec.caps)
        if (c.corner >= 1 && c.corner < m) fixed.insert(c.corner);
    // A closed loop runs round to its first point again.
    if (closed && corners.count(0)) corners.insert(m);
    std::vector<int> F(fixed.begin(), fixed.end());
    // the stations made smooth (a coarse table) or kept (a dense one)
    std::vector<std::vector<ON_3dPoint>> dense(static_cast<size_t>(n));
    std::vector<std::vector<int>> denseAt(static_cast<size_t>(n));
    const int sub = m < 40 ? 8 : 1;
    for (int i = 0; i < n; ++i) {
        std::vector<ON_3dPoint> p = spec.stations[size_t(i)];
        if (closed) p.push_back(p.front());
        dense[size_t(i)] = smoothDense(p, sub, corners, denseAt[size_t(i)]);
    }
    // the longest span: from the stations' spacing
    if (!(span > 0)) {
        std::vector<double> gaps;
        for (int i = 1; i < n; ++i) gaps.push_back(std::abs(spec.stations[size_t(i)][0][A] - spec.stations[size_t(i - 1)][0][A]));
        std::sort(gaps.begin(), gaps.end());
        span = 1.6 * (gaps.empty() ? 1.0 : gaps[gaps.size() / 2]);
        if (!(span > 0)) span = 1e300;
    }
    std::vector<std::vector<ON_3dPoint>> out(static_cast<size_t>(n));
    std::map<int, int> newIndex;  // a kept point's index in the new sections
    std::string counts;
    for (size_t f = 0; f + 1 < F.size(); ++f) {
        const int a = F[f], b = F[f + 1];
        std::vector<std::vector<ON_3dPoint>> piece(static_cast<size_t>(n));
        // each station's count from its turning (measured on the piece cut into 24 even lengths, so the small steps of
        // a faceted table do not count) and its length; the span's count is the 80th percentile over the stations (one
        // odd station does not set it)
        std::vector<int> ks;
        for (int i = 0; i < n; ++i) {
            const auto& d = dense[size_t(i)];
            piece[size_t(i)].assign(d.begin() + denseAt[size_t(i)][size_t(a)], d.begin() + denseAt[size_t(i)][size_t(b)] + 1);
            double T = 0, L = 0;
            for (size_t q = 1; q < piece[size_t(i)].size(); ++q) L += piece[size_t(i)][q].DistanceTo(piece[size_t(i)][q - 1]);
            if (L > 1e-12) {
                std::vector<ON_3dPoint> even;
                for (int q = 0; q <= 24; ++q) even.push_back(atShare(piece[size_t(i)], q / 24.0));
                const auto th = turnsAt(even);
                for (size_t q = 1; q + 1 < th.size(); ++q) T += th[q];
            }
            ks.push_back(std::max({1, int(std::ceil(T / deg - 0.1)), int(std::ceil(L / span - 0.1))}));
        }
        std::sort(ks.begin(), ks.end());
        int k = ks[std::min(ks.size() - 1, size_t(0.8 * double(ks.size())))];
        k = std::clamp(k, 1, 40);
        // where its points go at each station, evened out between neighbouring stations
        std::vector<std::vector<double>> u(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) u[size_t(i)] = placeByTurn(piece[size_t(i)], k, 0.5);
        if (n >= 3 && k >= 2) {  // evened out between neighbouring stations (a few passes: the lines run calm)
            for (int pass = 0; pass < 3; ++pass) {
                auto v = u;
                for (int i = 0; i < n; ++i)
                    for (int j = 0; j < k - 1; ++j) {
                        const int i0 = std::max(0, i - 1), i1 = std::min(n - 1, i + 1);
                        v[size_t(i)][size_t(j)] = 0.25 * u[size_t(i0)][size_t(j)] + 0.5 * u[size_t(i)][size_t(j)] + 0.25 * u[size_t(i1)][size_t(j)];
                    }
                for (auto& w : v)
                    for (size_t j = 1; j < w.size(); ++j) w[j] = std::max(w[j], w[j - 1] + 1e-6);
                u = std::move(v);
            }
        }
        newIndex[a] = int(out[0].size());
        for (int i = 0; i < n; ++i) {
            out[size_t(i)].push_back(piece[size_t(i)].front());
            for (double x : u[size_t(i)]) out[size_t(i)].push_back(atShare(piece[size_t(i)], x));
        }
        counts += (counts.empty() ? "" : ", ") + std::to_string(a) + "-" + std::to_string(b) + ": " + std::to_string(k);
    }
    const int last = F.back();
    newIndex[last] = int(out[0].size());
    for (int i = 0; i < n; ++i) {
        const auto& d = dense[size_t(i)];
        out[size_t(i)].push_back(d[size_t(denseAt[size_t(i)][size_t(last)])]);
        if (closed) out[size_t(i)].pop_back();  // the first point again
    }
    const int m2 = int(out[0].size());
    // the indices given, mapped (a point that was not kept: in proportion between its kept neighbours)
    auto mapP = [&](int j) {
        if (j < 0) return j;
        if (closed && j == 0) return 0;
        if (const auto it = newIndex.find(j); it != newIndex.end()) return std::min(it->second, closed ? m2 - 1 : m2);
        for (size_t f = 0; f + 1 < F.size(); ++f)
            if (F[f] < j && j < F[f + 1]) {
                const double t = double(j - F[f]) / double(F[f + 1] - F[f]);
                return int(std::lround(newIndex[F[f]] + t * (newIndex[F[f + 1]] - newIndex[F[f]])));
            }
        return std::min(j, m2 - 1);
    };
    for (auto& c : spec.creases) {
        if (!c.station) c.index = mapP(c.index);
        else c.from = mapP(c.from), c.to = mapP(c.to);
    }
    for (auto& o : spec.openings) o.p0 = mapP(o.p0), o.p1 = mapP(o.p1);
    for (auto& c : spec.caps)
        if (c.corner >= 1) c.corner = mapP(c.corner);
    spec.stations = std::move(out);
    spec.resample = false, spec.points = 0, spec.autoPointsDeg = 0, spec.autoPointsSpan = 0;
    char b[160];
    std::snprintf(b, sizeof b, "Points=auto: each section %d points (was %d), each span turning at most about %.0f deg and %.0f long; ", m2, m, deg, span);
    notes += b + std::string("points per span between the kept points (") + counts + "): named lines, openings' edges and the caps' corners kept at their places. ";
    return true;
}

int cageAcross(int axis) { return axis == 0 ? 1 : 0; }
int cageUp(int axis) { return axis == 2 ? 1 : 2; }

// ---------------------------------------------------------------- card CAGEFIX: the limit surface's points

namespace {

// Each point's limit mask: weights on net points (the topology only; the fit moves points, not faces).
struct LimitMask {
    std::vector<std::pair<int, double>> w;  // (point, weight), the point itself first
    double self = 1;
};

std::vector<LimitMask> limitMasks(const SubDNet& net)
{
    const int np = int(net.pts.size());
    std::vector<LimitMask> out(static_cast<size_t>(np));
    std::map<std::pair<int, int>, int> uses;
    std::vector<std::vector<int>> facesAt(static_cast<size_t>(np));
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        for (size_t t = 0; t < F.size(); ++t) {
            ++uses[SubDNet::key(F[t], F[(t + 1) % F.size()])];
            facesAt[size_t(F[t])].push_back(int(f));
        }
    }
    std::vector<std::vector<int>> nb(static_cast<size_t>(np)), crisp(static_cast<size_t>(np));
    for (const auto& [e, c] : uses) {
        nb[size_t(e.first)].push_back(e.second), nb[size_t(e.second)].push_back(e.first);
        if (c == 1 || net.creases.count(e)) crisp[size_t(e.first)].push_back(e.second), crisp[size_t(e.second)].push_back(e.first);
    }
    for (int v = 0; v < np; ++v) {
        LimitMask& M = out[size_t(v)];
        const auto& cr = crisp[size_t(v)];
        if (facesAt[size_t(v)].empty() || net.corners.count(v) || cr.size() >= 3) {
            M.w = {{v, 1.0}}, M.self = 1;
            continue;
        }
        if (cr.size() == 2) {  // along a crease or an open edge: the crease curve's cubic B-spline
            M.w = {{v, 4.0 / 6}, {cr[0], 1.0 / 6}, {cr[1], 1.0 / 6}}, M.self = 4.0 / 6;
            continue;
        }
        // smooth (a dart too): Catmull-Clark's limit mask
        const double n = double(nb[size_t(v)].size());
        const double d = n * (n + 5);
        std::map<int, double> w;
        w[v] += n * n / d;
        for (int q : nb[size_t(v)]) w[q] += 4 / d;
        for (int f : facesAt[size_t(v)]) {
            const auto& F = net.faces[size_t(f)];
            if (F.size() == 4) {
                const auto at = std::find(F.begin(), F.end(), v) - F.begin();
                w[F[size_t((at + 2) % 4)]] += 1 / d;
            } else {  // not a quad: its middle instead of the far corner
                for (int q : F) w[q] += 1 / d / double(F.size());
            }
        }
        M.w.push_back({v, w[v]});
        for (const auto& [q, x] : w)
            if (q != v) M.w.push_back({q, x});
        M.self = w[v];
    }
    return out;
}

ON_3dPoint maskedPoint(const LimitMask& M, const std::vector<ON_3dPoint>& pts)
{
    ON_3dPoint p(0, 0, 0);
    for (const auto& [q, x] : M.w) p += x * pts[size_t(q)];
    return p;
}

}  // namespace

std::vector<ON_3dPoint> cageLimitPoints(const SubDNet& net)
{
    const auto masks = limitMasks(net);
    std::vector<ON_3dPoint> out(net.pts.size());
    for (size_t v = 0; v < net.pts.size(); ++v) out[v] = maskedPoint(masks[v], net.pts);
    return out;
}

double cageFitLimit(SubDNet& net, const std::map<int, ON_3dPoint>& targets, int iterations, const std::set<int>& onPlane, int axis, double* before)
{
    const auto masks = limitMasks(net);
    auto worst = [&] {
        double w = 0;
        for (const auto& [v, q] : targets) w = std::max(w, maskedPoint(masks[size_t(v)], net.pts).DistanceTo(q));
        return w;
    };
    if (before) *before = worst();
    // Jacobi steps: each target moved by its miss over its own weight, damped (the masks overlap: 0.8 keeps it from
    // swinging on a grid of targets, where the step's spread is 0.25..2.25 of the miss).
    std::vector<ON_3dVector> step(net.pts.size(), ON_3dVector(0, 0, 0));
    for (int it = 0; it < iterations; ++it) {
        for (const auto& [v, q] : targets) {
            const LimitMask& M = masks[size_t(v)];
            if (M.self >= 1 - 1e-12) continue;  // a corner: its limit is the point itself
            step[size_t(v)] = (0.8 / M.self) * (q - maskedPoint(M, net.pts));
        }
        for (const auto& [v, q] : targets) {
            if (masks[size_t(v)].self >= 1 - 1e-12) {
                net.pts[size_t(v)] = q;
                continue;
            }
            net.pts[size_t(v)] += step[size_t(v)];
            if (onPlane.count(v)) net.pts[size_t(v)][axis] = 0;
        }
    }
    return worst();
}

// ---------------------------------------------------------------- the cage

CageResult sectionCage(const CageSpec& spec0)
{
    CageResult R;
    CageSpec spec = spec0;
    const int A = spec.axis, C = cageAcross(A), U = cageUp(A);
    int n = int(spec.stations.size());  // card CAGE2 (7): more with a tight ring's support stations
    if (n < 2) return R.why = "a cage needs two stations or more (it has " + std::to_string(n) + ")", std::move(R);
    // Card CAGE4: Points=auto (when the command has not resolved it already), then support pairs at the creases.
    if (spec.autoPointsDeg > 0) {
        std::string w;
        if (!cageAutoPoints(spec, spec.autoPointsDeg, spec.autoPointsSpan, R.notes, w)) return R.why = w, std::move(R);
    }
    cageResolveHeights(spec, R.notes);  // card CAGE4: lines given by height
    if (spec.support >= 0) {
        double r = spec.support;
        if (r <= 0) {
            // auto: an eighth of the table's typical spacing (along a section and between stations)
            std::vector<double> segs, gaps;
            for (const auto& s : spec.stations)
                for (size_t j = 1; j < s.size(); ++j) segs.push_back(s[j].DistanceTo(s[j - 1]));
            for (size_t i = 1; i < spec.stations.size(); ++i) gaps.push_back(std::abs(spec.stations[i][0][spec.axis] - spec.stations[i - 1][0][spec.axis]));
            std::sort(segs.begin(), segs.end());
            std::sort(gaps.begin(), gaps.end());
            const double a = segs.empty() ? 1 : segs[segs.size() / 2], b = gaps.empty() ? a : gaps[gaps.size() / 2];
            r = 0.125 * std::min(a, b);
        }
        int made = 0;
        for (auto& c : spec.creases)
            if (!c.soft && c.tight <= 0) c.tight = r, ++made;
        if (made) R.notes += "support pairs: " + std::to_string(made) + " crease(s) made tight pairs of support loops (radius " + num(r) + "). ";
    }
    // ---- counts
    std::vector<int> counts;
    int most = 0;
    for (const auto& s : spec.stations) counts.push_back(int(s.size())), most = std::max(most, int(s.size()));
    const bool differ = std::any_of(counts.begin(), counts.end(), [&](int c) { return c != counts[0]; });
    const int want = spec.points > 0 ? spec.points : most;
    if (differ && !spec.resample) {
        std::string list;
        for (int i = 0; i < n; ++i) list += (i ? ", " : "") + std::string("station ") + std::to_string(i) + ": " + std::to_string(counts[size_t(i)]);
        return R.why = "the sections have different numbers of points (" + list +
                       "). Every station needs the same count in the same order (the table's columns are the cage's lengthwise loops); give "
                       "the same count, or Resample=Yes (Points=N) to resample each section by length",
               std::move(R);
    }
    if (spec.resample && (differ || spec.points > 0)) {
        for (auto& s : spec.stations) s = resampled(s, want);
        R.notes += "each section resampled by length to " + std::to_string(want) + " points (crease and opening indices count those). ";
    }
    const int m0 = int(spec.stations[0].size());
    R.tablePoints = m0;
    if (m0 < 3) return R.why = "a section needs three points or more", std::move(R);
    ON_BoundingBox box;
    for (const auto& s : spec.stations)
        for (const auto& p : s) box.Set(p, box.IsValid());
    const double diag = std::max(box.Diagonal().Length(), 1e-9);
    // ---- half sections: the seam on the plane
    const bool half = !spec.closedLoops;
    bool openBottom = false;
    double side = 1;  // which side of the plane the half lies on
    if (half) {
        double far = 0, sum = 0;
        for (const auto& s : spec.stations)
            for (const auto& p : s) far = std::max(far, std::abs(p[C])), sum += p[C];
        side = sum < 0 ? -1 : 1;
        const double tol = std::max(0.02 * far, 1e-6 * diag);
        for (int i = 0; i < n; ++i) {
            auto& s = spec.stations[size_t(i)];
            for (const auto& p : s)
                if (p[C] * side < -tol)
                    return R.why = "station " + std::to_string(i) + " has points on both sides of the mirror plane (" + std::string(axisWord(C)) +
                                   " = 0); give the half on one side, from the centre line round (Closed=Yes for whole closed sections)",
                           std::move(R);
            if (std::abs(s.front()[C]) > tol)
                return R.why = "station " + std::to_string(i) + "'s first point is not on the mirror plane (" + std::string(axisWord(C)) + " = " +
                               num(s.front()[C]) + "); a half section starts on the centre line",
                       std::move(R);
            s.front()[C] = 0;
            const bool lastOn = std::abs(s.back()[C]) <= tol;
            if (i == 0) openBottom = !lastOn;
            else if (openBottom == lastOn)
                return R.why = "station " + std::to_string(i) + (lastOn ? " ends on the mirror plane but station 0 does not" : " ends off the mirror plane but station 0 ends on it") +
                               ": every section ends the same way (on the plane: a closed body; off it: an open bottom)",
                       std::move(R);
            if (lastOn) s.back()[C] = 0;
        }
        if (openBottom && spec.closeBottom) {
            // Carried on to the plane at the last point's height: the floor.
            double gap = 0, seg = 0;
            int segs = 0;
            for (const auto& s : spec.stations) {
                gap = std::max(gap, std::abs(s.back()[C]));
                seg += polyLength(s), segs += int(s.size()) - 1;
            }
            const double mean = segs ? seg / segs : gap;
            const int k = spec.bottomSegments > 0 ? spec.bottomSegments : std::clamp(int(std::lround(gap / std::max(mean, 1e-9))), 1, 12);
            for (auto& s : spec.stations) {
                const ON_3dPoint last = s.back();
                ON_3dPoint on = last;
                on[C] = 0;
                for (int t = 1; t <= k; ++t) s.push_back(last + (double(t) / k) * (on - last));
                s.back()[C] = 0;
            }
            openBottom = false;
            R.notes += "bottom closed with " + std::to_string(k) + " row(s) of faces to the plane (points " + std::to_string(m0) + ".." +
                       std::to_string(m0 + k - 1) + "). ";
        }
    }
    // ---- card CAGE2 (7): tight turns. A line named with :tight=R gets support loops beside it (columns for a lengthwise
    // line, stations for a ring) at a gap set by the radius, and a grading loop further out where the panel is wide; they
    // are made from the table each time, so a station or line edit carries them along. Indices given (creases, openings,
    // the caps' corners) are the table's; they are mapped to the cage's here.
    std::vector<int> pointMap, stationMap;
    std::set<int> supportStation, supportColumn;
    double endTight[2] = {0, 0};
    int supportColumns = 0, supportStations = 0;
    {
        const int mb = int(spec.stations[0].size()), nb = int(spec.stations.size());
        const int segsB = spec.closedLoops ? mb : mb - 1;
        std::map<int, std::vector<std::pair<bool, double>>> colIns, stIns;  // segment / gap -> (from its start end, distance)
        auto segLen = [&](int j) {
            double L = 0;
            for (const auto& s : spec.stations) L += s[size_t(j)].DistanceTo(s[size_t((j + 1) % mb)]);
            return L / nb;
        };
        auto gapLen = [&](int s) { return std::abs(spec.stations[size_t(s + 1)][0][A] - spec.stations[size_t(s)][0][A]); };
        auto addCol = [&](int j, bool fromStart, double g) {
            colIns[j].push_back({fromStart, g});
            if (segLen(j) > 8 * g) colIns[j].push_back({fromStart, 3 * g});  // graded: denser towards the turn
        };
        auto addSt = [&](int s, bool fromStart, double g) {
            stIns[s].push_back({fromStart, g});
            if (gapLen(s) > 8 * g) stIns[s].push_back({fromStart, 3 * g});
        };
        for (const CageCrease& c : spec.creases) {
            if (c.tight <= 0) continue;
            const double g = kTightGap * c.tight;
            if (!c.station) {
                if (c.index < 0 || c.index >= mb) continue;
                const bool onPlaneStart = half && c.index == 0, onPlaneEnd = half && !openBottom && c.index == mb - 1;
                if (c.tightSide >= 0 && !onPlaneEnd && (c.index < segsB)) addCol(c.index, true, g);
                if (c.tightSide <= 0 && !onPlaneStart) {
                    const int j = c.index - 1 >= 0 ? c.index - 1 : (spec.closedLoops ? segsB - 1 : -1);
                    if (j >= 0) addCol(j, false, g);
                }
            } else {
                if (c.index < 0 || c.index >= nb) continue;
                if (c.tightSide >= 0) {
                    if (c.index < nb - 1) addSt(c.index, true, g);
                    else endTight[1] = g;
                }
                if (c.tightSide <= 0) {
                    if (c.index > 0) addSt(c.index - 1, false, g);
                    else endTight[0] = g;
                }
            }
        }
        // Each segment's (gap's) inserts as fractions along it, in order.
        auto fractions = [](std::vector<std::pair<bool, double>> ins, double len) {
            std::vector<double> ts;
            for (bool start : {true, false}) {
                std::vector<double> d;
                for (const auto& [s, x] : ins)
                    if (s == start) d.push_back(x);
                std::sort(d.begin(), d.end());
                d.erase(std::unique(d.begin(), d.end()), d.end());
                for (size_t r = 0; r < d.size(); ++r) {
                    const double t = std::min(d[r] / std::max(len, 1e-12), 0.45 * double(r + 1) / double(d.size()));
                    ts.push_back(start ? t : 1 - t);
                }
            }
            std::sort(ts.begin(), ts.end());
            return ts;
        };
        // Card GENERAL: a capped closed section needs an even count round it; support columns that make it odd get one
        // plain column more, in the middle of the longest span that has none and is not an opening's (said in the notes).
        int evenUp = -1;
        if (spec.closedLoops && spec.cap != 0 && !colIns.empty()) {
            int added = 0;
            for (const auto& [j, ins] : colIns) added += int(fractions(ins, 1.0).size());
            if ((mb + added) % 2) {
                double longest = -1;
                for (int j = 0; j < segsB; ++j) {
                    if (colIns.count(j)) continue;
                    bool inOpening = false;
                    for (const auto& o : spec.openings) inOpening = inOpening || (j >= o.p0 && j < o.p1);
                    if (inOpening) continue;
                    if (segLen(j) > longest) longest = segLen(j), evenUp = j;
                }
                if (evenUp >= 0)
                    R.notes += "the support columns made the closed section odd (" + std::to_string(mb + added) + " points), so the span after point " +
                               std::to_string(evenUp) + " (the longest plain one) got one column more in its middle: a capped closed section needs an even count. ";
            }
        }
        pointMap.assign(size_t(mb), 0);
        int at = 0;
        for (int j = 0; j < mb; ++j) {
            pointMap[size_t(j)] = at++;
            if (const auto it = colIns.find(j); it != colIns.end()) {
                const int k = int(fractions(it->second, 1.0).size());
                for (int t = 0; t < k; ++t) supportColumn.insert(at + t);
                at += k, supportColumns += k;
            }
            if (j == evenUp) ++at;
        }
        if (!colIns.empty())
            for (auto& s : spec.stations) {
                std::vector<ON_3dPoint> o;
                for (int j = 0; j < mb; ++j) {
                    o.push_back(s[size_t(j)]);
                    if (j == evenUp) o.push_back(0.5 * (s[size_t(j)] + s[size_t((j + 1) % mb)]));
                    const auto it = colIns.find(j);
                    if (it == colIns.end()) continue;
                    const ON_3dPoint a = s[size_t(j)], b = s[size_t((j + 1) % mb)];
                    // The gap for the radius asked: a turn of angle phi rounded to radius R needs its support loops about
                    // R tan(phi / 2) from the corner (the smooth surface's turn is then about R at any angle).
                    auto turnAt = [&](int q) {
                        ON_3dPoint prev, next;
                        const ON_3dPoint c0 = s[size_t(q)];
                        if (q > 0) prev = s[size_t(q - 1)];
                        else if (spec.closedLoops) prev = s[size_t(mb - 1)];
                        else if (half) prev = c0, prev[C] = -s[size_t(1)][C], prev[A] = s[size_t(1)][A], prev[U] = s[size_t(1)][U];
                        else return 1.0;
                        if (q < mb - 1) next = s[size_t(q + 1)];
                        else if (spec.closedLoops) next = s[0];
                        else if (half && !openBottom) next = c0, next[C] = -s[size_t(mb - 2)][C], next[A] = s[size_t(mb - 2)][A], next[U] = s[size_t(mb - 2)][U];
                        else return 1.0;
                        ON_3dVector u = c0 - prev, v = next - c0;
                        if (!u.Unitize() || !v.Unitize()) return 1.0;
                        const double phi = std::clamp(std::acos(std::clamp(u * v, -1.0, 1.0)), 10.0 * ON_PI / 180, 150.0 * ON_PI / 180);
                        return std::tan(0.5 * phi);
                    };
                    auto ins = it->second;
                    for (auto& [fromStart, g] : ins) g *= turnAt(fromStart ? j : (j + 1) % mb);
                    for (double t : fractions(ins, a.DistanceTo(b))) o.push_back(a + t * (b - a));
                }
                s = std::move(o);
            }
        stationMap.assign(size_t(nb), 0);
        std::vector<std::vector<ON_3dPoint>> st;
        for (int s = 0; s < nb; ++s) {
            stationMap[size_t(s)] = int(st.size());
            st.push_back(spec.stations[size_t(s)]);
            const auto it = stIns.find(s);
            if (it == stIns.end() || s + 1 >= nb) continue;
            for (double t : fractions(it->second, gapLen(s))) {
                std::vector<ON_3dPoint> mid;
                for (size_t j = 0; j < spec.stations[size_t(s)].size(); ++j)
                    mid.push_back(spec.stations[size_t(s)][j] + t * (spec.stations[size_t(s + 1)][j] - spec.stations[size_t(s)][j]));
                supportStation.insert(int(st.size()));
                st.push_back(std::move(mid));
                ++supportStations;
            }
        }
        spec.stations = std::move(st);
        const int mNew = int(spec.stations[0].size()), nNew = int(spec.stations.size());
        auto mapP = [&](int j) { return j < 0 ? j : j >= mb ? mNew + (j - mb) : pointMap[size_t(j)]; };
        auto mapS = [&](int s) { return s < 0 ? s : s >= nb ? nNew + (s - nb) : stationMap[size_t(s)]; };
        for (CageCrease& c : spec.creases) {
            if (!c.station) {
                c.index = mapP(c.index);
                c.from = mapS(c.from), c.to = mapS(c.to);
            } else {
                c.index = mapS(c.index);
                c.from = mapP(c.from), c.to = mapP(c.to);
            }
        }
        for (CageOpening& o : spec.openings) o.s0 = mapS(o.s0), o.s1 = mapS(o.s1), o.p0 = mapP(o.p0), o.p1 = mapP(o.p1);
        if (supportColumns || supportStations)
            R.notes += "tight turns: " + std::to_string(supportColumns) + " support column(s) and " + std::to_string(supportStations) +
                       " support station(s) made beside the named lines (they follow the table; indices given are the table's). ";
    }
    n = int(spec.stations.size());
    const int m = int(spec.stations[0].size());
    R.stations = n, R.points = m;
    // ---- the rings: each station's points all the way round
    //   half, closed bottom: N = 2m-2, point j on the given side at j, its mirror at N-j (0 and m-1 shared);
    //   half, open bottom:   N = 2m-1 open, point j at m-1+j, its mirror at m-1-j;
    //   closed loops:        N = m, closed.
    const bool ringClosed = spec.closedLoops || !openBottom;
    const int N = spec.closedLoops ? m : openBottom ? 2 * m - 1 : 2 * m - 2;
    auto ringOf = [&](int j, int s) -> int {
        if (spec.closedLoops) return ((j % N) + N) % N;
        if (openBottom) return s == 0 ? m - 1 + j : m - 1 - j;
        return s == 0 ? j : (N - j) % N;
    };
    const int sides = spec.closedLoops ? 1 : 2;
    auto mirrored = [&](ON_3dPoint p) {
        p[C] = -p[C];
        return p;
    };
    SubDNet& net = R.net;
    std::vector<std::vector<int>> idx(static_cast<size_t>(n), std::vector<int>(size_t(N), -1));
    for (int i = 0; i < n; ++i) {
        const auto& s = spec.stations[size_t(i)];
        for (int j = 0; j < m; ++j)
            for (int sd = 0; sd < sides; ++sd) {
                const int k = ringOf(j, sd);
                if (idx[size_t(i)][size_t(k)] >= 0) continue;
                idx[size_t(i)][size_t(k)] = int(net.pts.size());
                net.pts.push_back(sd == 0 ? s[size_t(j)] : mirrored(s[size_t(j)]));
            }
    }
    const std::vector<ON_3dPoint> made0 = net.pts;  // card CAGEFIX: the table's points as made (the fit's targets)
    // ---- the tube: one quad per ring edge between stations
    std::map<std::pair<int, int>, int> faceAt;  // (station gap, ring edge start) -> face
    const int ringEdges = ringClosed ? N : N - 1;
    for (int i = 0; i + 1 < n; ++i)
        for (int k = 0; k < ringEdges; ++k) {
            const int k1 = (k + 1) % N;
            faceAt[{i, k}] = int(net.faces.size());
            net.faces.push_back({idx[size_t(i)][size_t(k)], idx[size_t(i + 1)][size_t(k)], idx[size_t(i + 1)][size_t(k1)], idx[size_t(i)][size_t(k1)]});
        }
    const int tubeFaces = int(net.faces.size());
    // The ring edge (its start) between points j and j+1 of the half section on side sd.
    auto ringEdge = [&](int j, int sd) -> int {
        const int a = ringOf(j, sd), b = ringOf(j + 1, sd);
        return (a + 1) % N == b ? a : b;
    };
    // ---- caps: a quad grid patch, its middle column on the plane (never a fan)
    std::set<int> capFaces, capPoints;
    std::vector<std::vector<int>> capRings[2];  // card CAGE2: each shaped cap's rings, the end station's first
    std::map<int, std::vector<int>> capInward[2];  // card CAGEFIX (7): a concentric cap: end ring point -> its line inward
    std::pair<int, int> capFaceRange[2] = {{0, 0}, {0, 0}};
    std::map<int, int> capOfPoint;  // card CAGE2: a cap's own points (rows, grid) -> which cap
    // The half section's ring places: L[j], Rr[j] (j = 0 the top; closed loops: the two halves of the loop).
    auto halves = [&](int& h, std::vector<int>& L, std::vector<int>& Rr) {
        L.clear(), Rr.clear();
        if (spec.closedLoops) {
            h = N / 2;
            for (int j = 0; j <= h; ++j) L.push_back(j), Rr.push_back((N - j) % N);
        } else {
            h = m - 1;
            for (int j = 0; j < m; ++j) L.push_back(ringOf(j, 0)), Rr.push_back(ringOf(j, 1));
        }
    };
    // The lengthwise creases that reach an end (they run on through its rows and set its corners).
    auto creasesAtEnd = [&](int e) {
        std::vector<const CageCrease*> out;
        for (const auto& c : spec.creases) {
            if (c.station || c.index < 0 || c.index >= m) continue;
            const int a = c.from < 0 ? 0 : c.from, b = c.to < 0 ? n - 1 : c.to;
            if ((e == 0 && a == 0) || (e == 1 && b == n - 1)) out.push_back(&c);
        }
        return out;
    };
    auto capStation = [&](int i, double out, int e) -> bool {
        std::vector<int> L, Rr;  // L[j], Rr[j]: point j on either side (j = 0 the top)
        int top = idx[size_t(i)][size_t(ringOf(0, 0))];
        int h = 0, bottom = -1;
        if (spec.closedLoops) {
            if (N % 2) return R.why = "a cap needs an even number of points round a closed section (it has " + std::to_string(N) + "); give one more, or Cap=None", false;
            h = N / 2;
            for (int j = 0; j <= h; ++j) L.push_back(idx[size_t(i)][size_t(j)]), Rr.push_back(idx[size_t(i)][size_t((N - j) % N)]);
            bottom = L[size_t(h)];
        } else {
            for (int j = 0; j < m; ++j) L.push_back(idx[size_t(i)][size_t(ringOf(j, 0))]), Rr.push_back(idx[size_t(i)][size_t(ringOf(j, 1))]);
            h = m - 1;
            if (!openBottom) bottom = L[size_t(h)];
        }
        for (int p : L) capPoints.insert(p);
        for (int p : Rr) capPoints.insert(p);
        R.caps[e].corner = 1;
        if (bottom >= 0 && h == 2) {  // four points round: the ring itself
            capFaces.insert(int(net.faces.size()));
            net.faces.push_back({top, L[1], bottom, Rr[1]});
            return true;
        }
        if (bottom < 0 && h < 2) return R.why = "a cap on an open section needs three points or more", false;
        // The middle column: cc(1) = top, cc(j) a new point on the plane for the rows between, cc(h-1) = bottom (closed)
        // or a new point on the open edge (open: rows run to j = h).
        const int last = bottom >= 0 ? h - 1 : h;
        std::vector<int> cc(static_cast<size_t>(last + 1), -1);
        cc[1] = top;
        if (bottom >= 0) cc[size_t(h - 1)] = bottom;
        const double bulge = std::max(0.0, spec.caps[e].bulge);
        for (int j = 2; j <= last; ++j) {
            if (cc[size_t(j)] >= 0) continue;
            const ON_3dPoint mid = 0.5 * (net.pts[size_t(L[size_t(j)])] + net.pts[size_t(Rr[size_t(j)])]);
            ON_3dPoint p = mid;
            if (bottom >= 0) {
                // Half way between the row's middle and an even step down the centre line from the top to the bottom:
                // a flat floor (rows' middles on the bottom point) does not fold the patch onto itself.
                const double t = double(j - 1) / double(h - 2);
                const ON_3dPoint down = net.pts[size_t(top)] + t * (net.pts[size_t(bottom)] - net.pts[size_t(top)]);
                p = 0.5 * (mid + down);
                p[A] = mid[A];
            }
            p[A] += out * bulge * std::sin(ON_PI * double(j) / double(h));
            cc[size_t(j)] = int(net.pts.size());
            capPoints.insert(cc[size_t(j)]);
            capOfPoint[cc[size_t(j)]] = e;
            net.pts.push_back(p);
        }
        for (int j = 1; j < last; ++j) {
            capFaces.insert(int(net.faces.size()));
            net.faces.push_back({L[size_t(j)], L[size_t(j + 1)], cc[size_t(j + 1)], cc[size_t(j)]});
            capFaces.insert(int(net.faces.size()));
            net.faces.push_back({Rr[size_t(j + 1)], Rr[size_t(j)], cc[size_t(j)], cc[size_t(j + 1)]});
        }
        return true;
    };
    // The end ring's measures: its across middle, half width, up anchor and half height, its place along the axis, and
    // the station spacing next to it.
    struct RingMeasure {
        double cA = 0, halfW = 1e-9, anchorU = 0, halfH = 1e-9, midU = 0, hh = 1e-9, rim = 0, sp = 1e-9;
    };
    auto measure = [&](int i) {
        RingMeasure M;
        double minC = 1e300, maxC = -1e300, upMin = 1e300, upMax = -1e300;
        for (int k = 0; k < N; ++k) {
            const ON_3dPoint& p = net.pts[size_t(idx[size_t(i)][size_t(k)])];
            minC = std::min(minC, p[C]), maxC = std::max(maxC, p[C]), upMin = std::min(upMin, p[U]), upMax = std::max(upMax, p[U]);
            M.rim += p[A] / N;
        }
        M.cA = spec.closedLoops ? 0.5 * (minC + maxC) : 0.0;
        for (int k = 0; k < N; ++k) M.halfW = std::max(M.halfW, std::abs(net.pts[size_t(idx[size_t(i)][size_t(k)])][C] - M.cA));
        M.anchorU = ringClosed ? 0.5 * (upMin + upMax) : upMin;
        M.halfH = std::max(ringClosed ? 0.5 * (upMax - upMin) : upMax - upMin, 1e-9);
        M.midU = 0.5 * (upMin + upMax), M.hh = std::max(0.5 * (upMax - upMin), 1e-9);
        // The spacing next to it: to the next station that is not a tight ring's support (so a support row does not
        // make the cap's faces look large).
        int i2 = i == 0 ? 1 : n - 2;
        while (supportStation.count(i2) && i2 > 0 && i2 < n - 1) i2 += i == 0 ? 1 : -1;
        double sp = 0;
        for (int k = 0; k < N; ++k) sp += net.pts[size_t(idx[size_t(i)][size_t(k)])].DistanceTo(net.pts[size_t(idx[size_t(i2)][size_t(k)])]);
        M.sp = std::max(sp / N / std::max(1, std::abs(i2 - i)), 1e-6 * diag);
        return M;
    };
    // How big the plain patch's faces would be against the spacing: each row's half width times its height.
    auto plainRatio = [&](int i, const RingMeasure& M) {
        int h = 0;
        std::vector<int> L, Rr;
        halves(h, L, Rr);
        double worst = 0;
        for (int j = 0; j < h; ++j) {
            const ON_3dPoint& p = net.pts[size_t(idx[size_t(i)][size_t(L[size_t(j)])])];
            const ON_3dPoint& q = net.pts[size_t(idx[size_t(i)][size_t(L[size_t(j + 1)])])];
            worst = std::max(worst, std::max(std::abs(p[C] - M.cA), std::abs(q[C] - M.cA)) * p.DistanceTo(q));
        }
        return std::sqrt(worst) / M.sp;
    };
    // Card CAGE2: the shaped cap. Rows roll in from the end station (each ring inset towards the middle and carried
    // forward on a quarter round, Round= how far in, its forward part up to Bulge=), then a quad grid closes the last
    // ring, its top corners at point `corner` (the shoulder, or a lengthwise crease arriving there) and its bottom ones
    // as far from the bottom: poles of valence 3 at those corners only. The face bulges on to Bulge= at its middle,
    // swept in the top view (Plan=) or domed, its centre dropped (Drop=); a leading-edge curve sets the sweep instead.
    auto capShaped = [&](int i, double out, int e, bool plain = false) -> bool {
        const CageCapShape& sh = spec.caps[e];
        CageCapInfo& info = R.caps[e];
        const RingMeasure M = measure(i);
        int h = 0;
        std::vector<int> Lq, Rq;
        halves(h, Lq, Rq);
        if (spec.closedLoops && N % 2) return R.why = "a cap needs an even number of points round a closed section (it has " + std::to_string(N) + "); give one more, or Cap=None", false;
        if (!ringClosed && h < 2) return R.why = "a cap on an open section needs three points or more", false;
        const int kmax = ringClosed ? (h - 1) / 2 : h - 1;
        int k = 0;
        if (kmax >= 1) {
            int geo = 1;
            double best = -1e300;
            for (int j = 1; j <= kmax; ++j) {
                const ON_3dPoint& p = net.pts[size_t(idx[size_t(i)][size_t(Lq[size_t(j)])])];
                const double v = std::abs(p[C] - M.cA) / M.halfW + (p[U] - M.midU) / M.hh;
                if (v > best) best = v, geo = j;
            }
            k = geo;
            int bestD = 1 << 30;
            for (const CageCrease* c : creasesAtEnd(e))
                if (!c->soft && c->index >= 1 && c->index <= kmax && std::abs(c->index - geo) < bestD) k = c->index, bestD = std::abs(c->index - geo);
            if (sh.corner >= 1) {
                const int want = sh.corner < int(pointMap.size()) ? pointMap[size_t(sh.corner)] : sh.corner;
                if (want > kmax)
                    R.notes += std::string(e ? "end" : "start") + " cap: CapCorner " + std::to_string(sh.corner) + " is past the most this section takes; point " +
                               std::to_string(kmax) + " used. ";
                k = std::min(want, kmax);
            }
        }
        // The leading (trailing) edge curve: how far ahead of the rim it is at an across distance from the middle.
        const bool hasEdge = sh.edge.size() >= 2;
        std::vector<std::pair<double, double>> edgeProfile;  // |across|, ahead
        if (hasEdge) {
            for (const auto& p : sh.edge) edgeProfile.push_back({std::abs(p[C] - M.cA), out * (p[A] - M.rim)});
            std::sort(edgeProfile.begin(), edgeProfile.end());
        }
        auto edgeAt = [&](double a) {
            if (edgeProfile.empty()) return 0.0;
            if (a <= edgeProfile.front().first) return edgeProfile.front().second;
            for (size_t t = 1; t < edgeProfile.size(); ++t)
                if (a <= edgeProfile[t].first) {
                    const double w = (a - edgeProfile[t - 1].first) / std::max(edgeProfile[t].first - edgeProfile[t - 1].first, 1e-12);
                    return edgeProfile[t - 1].second + w * (edgeProfile[t].second - edgeProfile[t - 1].second);
                }
            return edgeProfile.back().second;
        };
        double B = plain ? std::max(0.0, sh.bulge) : hasEdge ? std::max(0.0, edgeAt(0)) : sh.bulge;
        const int kk = std::max(k, 1);
        double Rr = sh.round;
        if (Rr < 0) Rr = std::clamp(M.halfW - 1.6 * M.sp * kk, 0.15 * M.halfW, 0.65 * M.halfW);
        const double inMax = 0.65;  // the closing grid about as fine as the rows (tests/test_cage2.cpp)
        const double Ra = std::min(Rr, inMax * M.halfW), Ru = std::min(Rr, inMax * M.halfH);
        if (B < 0) B = 0.5 * Rr;
        const double F = std::min(Rr, B);
        const double pl = sh.plan >= 0 ? std::clamp(sh.plan, 0.0, 1.0) : 0.6;
        // Card CAGEFIX (4): Round=0 (and no leading edge): nothing rolls in from the sides, so no rows (they would lie on
        // the end station itself: faces of no size, which a SubD does not take); the grid closes the end station and the
        // bulge is the grid's dome.
        // Card CAGEFIX (7): `plain`: the plain patch made as this grid with no rows, so its corners sit on the crisp line
        // arriving at the end (the plain patch's sit at point 1, often on a flat top: mid-panel poles).
        const bool flatRim = plain || (!hasEdge && std::max({Ra, Ru, F}) <= 1e-9 * diag);
        const double rest = std::max(0.0, B - F);
        const double Dp = hasEdge || flatRim ? 0.0 : pl * rest, Dd = hasEdge ? 0.0 : flatRim ? rest : (1 - pl) * rest;
        auto sweep = [&](double a) {
            if (hasEdge) return std::max(0.0, edgeAt(std::abs(a)) - F);
            const double u = std::clamp(std::abs(a) / M.halfW, 0.0, 1.0);
            return Dp * (1 - u * u);
        };
        const double arc = 0.5 * ON_PI * std::max({Ra, Ru, F});
        const int K = spec.capRows > 0 ? std::min(spec.capRows, 12) : std::clamp(int(std::ceil(arc / (1.3 * M.sp))), 1, 6);
        std::vector<double> thetas;
        if (!flatRim)
            for (int r = 1; r <= K; ++r) thetas.push_back(0.5 * ON_PI * r / K);
        if (flatRim && !plain && (spec.capRows > 0 || endTight[e] > 0))
            R.notes += std::string(e ? "end" : "start") + " cap: Round=0, so no rows roll in (CapRows and a tight end ring's support row left out); the grid closes the end station. ";
        if (endTight[e] > 0 && !flatRim) {  // card CAGE2 (7): a tight ring at the end station: a support row close to it on the cap's side
            const double th = std::min(endTight[e] / std::max({Ra, Ru, F, 1e-9}), 0.4 * 0.5 * ON_PI / K);
            thetas.insert(thetas.begin(), th);
        }
        info.shaped = !plain, info.rows = int(thetas.size()), info.corner = k, info.bulge = B, info.round = plain ? 0.0 : Rr;
        auto addPoint = [&](const ON_3dPoint& x) {
            const int id = int(net.pts.size());
            net.pts.push_back(x);
            capPoints.insert(id);
            capOfPoint[id] = e;
            return id;
        };
        // Card CAGEFIX (7): a closed section's cap made concentric. The closing grid starts at the end station itself,
        // its four corners on the end ring at point `corner` (and as far from the bottom): the cap's only poles sit where
        // the end face meets the body, at the section's corner, not a few rows in. The rows are the grid's own rings:
        // ring d is the boundary of the grid d faces in, each of its points carried from the end ring (the same share
        // along the same side) and inset and carried forward on the quarter round as the rows were. Inside the last
        // ring the grid as before (a Coons patch, domed by the bulge). A section too short for its rows (the corner at
        // point 1, or too few points below it) keeps the rows of before.
        if (ringClosed && h > 2 && k >= 1 && !thetas.empty()) {
            const int cols = 2 * k, bg = h - 2 * k;
            const int fit = std::min(k - 1, (bg - 1) / 2);
            if (fit >= 1) {
                if (int(thetas.size()) > fit) {
                    const bool sup = endTight[e] > 0 && fit >= 2;
                    const int roll = fit - (sup ? 1 : 0);
                    std::vector<double> t2;
                    if (sup) t2.push_back(std::min(endTight[e] / std::max({Ra, Ru, F, 1e-9}), 0.4 * 0.5 * ON_PI / roll));
                    for (int r = 1; r <= roll; ++r) t2.push_back(0.5 * ON_PI * r / roll);
                    R.notes += std::string(e ? "end" : "start") + " cap: " + std::to_string(thetas.size()) + " row(s) wanted, but its section takes " + std::to_string(t2.size()) +
                               " round its corner at point " + std::to_string(k) + "; " + std::to_string(t2.size()) + " used. ";
                    thetas = std::move(t2);
                }
                const int Ke = int(thetas.size());
                info.rows = Ke, info.concentric = true;
                capRings[e].assign(1, idx[size_t(i)]);
                const std::vector<int>& in = idx[size_t(i)];
                for (int q = 0; q < N; ++q) capPoints.insert(in[size_t(q)]);
                std::vector<int> T(static_cast<size_t>(cols + 1)), Bt(static_cast<size_t>(cols + 1)), Lf(static_cast<size_t>(bg + 1)), Rt(static_cast<size_t>(bg + 1));
                for (int c = 0; c <= cols; ++c) T[size_t(c)] = c <= k ? in[size_t(Lq[size_t(k - c)])] : in[size_t(Rq[size_t(c - k)])];
                for (int r = 0; r <= bg; ++r) Lf[size_t(r)] = in[size_t(Lq[size_t(k + r)])], Rt[size_t(r)] = in[size_t(Rq[size_t(k + r)])];
                for (int c = 0; c <= cols; ++c) Bt[size_t(c)] = c <= k ? in[size_t(Lq[size_t(h - k + c)])] : in[size_t(Rq[size_t(h - (c - k))])];
                std::vector<std::vector<int>> G(static_cast<size_t>(bg + 1), std::vector<int>(size_t(cols + 1), -1));
                G[0] = T, G[size_t(bg)] = Bt;
                for (int r = 0; r <= bg; ++r) G[size_t(r)][0] = Lf[size_t(r)], G[size_t(r)][size_t(cols)] = Rt[size_t(r)];
                auto X = [&](int id) { return net.pts[size_t(id)]; };
                auto along = [&](const std::vector<int>& side, double t) {
                    const int a = std::clamp(int(std::floor(t)), 0, int(side.size()) - 2);
                    const double w = std::clamp(t - a, 0.0, 1.0);
                    return (1 - w) * X(side[size_t(a)]) + w * X(side[size_t(a + 1)]);
                };
                for (int d = 1; d <= Ke; ++d) {
                    const double th = thetas[size_t(d - 1)], g = 1 - std::cos(th);
                    for (int r = d; r <= bg - d; ++r)
                        for (int c = d; c <= cols - d; ++c) {
                            if (r != d && r != bg - d && c != d && c != cols - d) continue;
                            ON_3dPoint p;
                            if (r == d) p = along(T, double(c - d) * cols / (cols - 2 * d));
                            else if (r == bg - d) p = along(Bt, double(c - d) * cols / (cols - 2 * d));
                            else if (c == d) p = along(Lf, double(r - d) * bg / (bg - 2 * d));
                            else p = along(Rt, double(r - d) * bg / (bg - 2 * d));
                            const double a = p[C] - M.cA;
                            ON_3dPoint x = p;
                            x[C] = (half && c == k) ? 0.0 : M.cA + a * (1 - Ra / M.halfW * g);
                            x[U] = M.anchorU + (p[U] - M.anchorU) * (1 - Ru / M.halfH * g) - sh.drop * 0.5 * g;
                            x[A] = p[A] + out * (F * std::sin(th) + sweep(a) * g);
                            G[size_t(r)][size_t(c)] = addPoint(x);
                        }
                }
                const int r0 = Ke, r1 = bg - Ke, c0 = Ke, c1 = cols - Ke;
                for (int r = r0 + 1; r < r1; ++r)
                    for (int c = c0 + 1; c < c1; ++c) {
                        const double u = double(c - c0) / (c1 - c0), v = double(r - r0) / (r1 - r0);
                        auto Gp = [&](int rr, int cc) { return X(G[size_t(rr)][size_t(cc)]); };
                        ON_3dPoint x = (1 - v) * Gp(r0, c) + v * Gp(r1, c) + (1 - u) * Gp(r, c0) + u * Gp(r, c1);
                        x = x - ((1 - u) * (1 - v) * Gp(r0, c0) + u * (1 - v) * Gp(r0, c1) + (1 - u) * v * Gp(r1, c0) + u * v * Gp(r1, c1));
                        const double Uu = 2 * u - 1, V = 2 * v - 1, dome = (1 - Uu * Uu) * (1 - V * V);
                        x[A] += out * Dd * dome;
                        x[U] -= sh.drop * 0.5 * dome;
                        if (half && c == k) x[C] = 0;
                        G[size_t(r)][size_t(c)] = addPoint(x);
                    }
                for (int r = 0; r < bg; ++r)
                    for (int c = 0; c < cols; ++c) {
                        capFaces.insert(int(net.faces.size()));
                        net.faces.push_back({G[size_t(r)][size_t(c)], G[size_t(r)][size_t(c + 1)], G[size_t(r + 1)][size_t(c + 1)], G[size_t(r + 1)][size_t(c)]});
                    }
                // Each end ring point's line inward (lengthwise lines run on through the cap's rings along it).
                auto& inward = capInward[e];
                for (int c = 1; c < cols; ++c) {
                    const int dm = std::min({c, cols - c, Ke});
                    for (int r = 0; r <= dm; ++r) inward[T[size_t(c)]].push_back(G[size_t(r)][size_t(c)]), inward[Bt[size_t(c)]].push_back(G[size_t(bg - r)][size_t(c)]);
                }
                for (int r = 1; r < bg; ++r) {
                    const int dm = std::min({r, bg - r, Ke});
                    for (int c = 0; c <= dm; ++c) inward[Lf[size_t(r)]].push_back(G[size_t(r)][size_t(c)]), inward[Rt[size_t(r)]].push_back(G[size_t(r)][size_t(cols - c)]);
                }
                return true;
            }
        }
        // The rows.
        auto& rings = capRings[e];
        rings.assign(1, idx[size_t(i)]);
        for (int q = 0; q < N; ++q) capPoints.insert(idx[size_t(i)][size_t(q)]);
        for (double th : thetas) {
            const double g = 1 - std::cos(th);
            std::vector<int> ring(static_cast<size_t>(N), -1);
            for (int q = 0; q < N; ++q) {
                const ON_3dPoint& p = net.pts[size_t(idx[size_t(i)][size_t(q)])];
                ON_3dPoint x = p;
                const double a = p[C] - M.cA;
                x[C] = (half && std::abs(p[C]) < 1e-12) ? 0.0 : M.cA + a * (1 - Ra / M.halfW * g);
                x[U] = M.anchorU + (p[U] - M.anchorU) * (1 - Ru / M.halfH * g) - sh.drop * 0.5 * g;
                x[A] = p[A] + out * (F * std::sin(th) + sweep(a) * g);
                ring[size_t(q)] = int(net.pts.size());
                capPoints.insert(ring[size_t(q)]);
                capOfPoint[ring[size_t(q)]] = e;
                net.pts.push_back(x);
            }
            const auto prev = rings.back();
            for (int q = 0; q < ringEdges; ++q) {
                const int q1 = (q + 1) % N;
                capFaces.insert(int(net.faces.size()));
                net.faces.push_back({prev[size_t(q)], ring[size_t(q)], ring[size_t(q1)], prev[size_t(q1)]});
            }
            rings.push_back(ring);
        }
        const std::vector<int> in = rings.back();
        auto P = [&](int q) { return in[size_t(q)]; };
        if (ringClosed && h == 2) {  // four points round: one face on the last ring
            capFaces.insert(int(net.faces.size()));
            net.faces.push_back({P(Lq[0]), P(Lq[1]), P(Lq[2]), P(Rq[1])});
            info.corner = 1;
            return true;
        }
        if (k < 1) return R.why = "a cap needs a section of four points or more", false;
        const int cols = 2 * k, b = ringClosed ? h - 2 * k : h - k;
        std::vector<int> T(static_cast<size_t>(cols + 1)), Bt(static_cast<size_t>(cols + 1)), Lf(static_cast<size_t>(b + 1)), Rt(static_cast<size_t>(b + 1));
        for (int c = 0; c <= cols; ++c) T[size_t(c)] = c <= k ? P(Lq[size_t(k - c)]) : P(Rq[size_t(c - k)]);
        for (int r = 0; r <= b; ++r) Lf[size_t(r)] = P(Lq[size_t(k + r)]), Rt[size_t(r)] = P(Rq[size_t(k + r)]);
        if (ringClosed) {
            for (int c = 0; c <= cols; ++c) Bt[size_t(c)] = c <= k ? P(Lq[size_t(h - k + c)]) : P(Rq[size_t(h - (c - k))]);
        } else {
            // The open bottom's edge across the cap: new points from one side's last point to the other's.
            Bt[0] = Lf[size_t(b)], Bt[size_t(cols)] = Rt[size_t(b)];
            const ON_3dPoint a0 = net.pts[size_t(Bt[0])], a1 = net.pts[size_t(Bt[size_t(cols)])];
            const double s0 = sweep(a0[C] - M.cA), s1 = sweep(a1[C] - M.cA);
            for (int c = 1; c < cols; ++c) {
                const double t = double(c) / cols;
                ON_3dPoint x = a0 + t * (a1 - a0);
                if (half && c == k) x[C] = 0;
                x[A] += out * (sweep(x[C] - M.cA) - ((1 - t) * s0 + t * s1));
                Bt[size_t(c)] = addPoint(x);
            }
        }
        std::vector<std::vector<int>> G(static_cast<size_t>(b + 1), std::vector<int>(size_t(cols + 1), -1));
        G[0] = T, G[size_t(b)] = Bt;
        for (int r = 0; r <= b; ++r) G[size_t(r)][0] = Lf[size_t(r)], G[size_t(r)][size_t(cols)] = Rt[size_t(r)];
        auto X = [&](int id) { return net.pts[size_t(id)]; };
        for (int r = 1; r < b; ++r)
            for (int c = 1; c < cols; ++c) {
                const double u = double(c) / cols, v = double(r) / b;
                ON_3dPoint x = (1 - v) * X(T[size_t(c)]) + v * X(Bt[size_t(c)]) + (1 - u) * X(Lf[size_t(r)]) + u * X(Rt[size_t(r)]);
                x = x - ((1 - u) * (1 - v) * X(T[0]) + u * (1 - v) * X(T[size_t(cols)]) + (1 - u) * v * X(Bt[0]) + u * v * X(Bt[size_t(cols)]));
                const double Uu = double(c - k) / k, V = 2 * v - 1, dome = (1 - Uu * Uu) * (1 - V * V);
                x[A] += out * Dd * dome;
                x[U] -= sh.drop * 0.5 * dome;
                if (half && c == k) x[C] = 0;
                G[size_t(r)][size_t(c)] = addPoint(x);
            }
        for (int r = 0; r < b; ++r)
            for (int c = 0; c < cols; ++c) {
                capFaces.insert(int(net.faces.size()));
                net.faces.push_back({G[size_t(r)][size_t(c)], G[size_t(r)][size_t(c + 1)], G[size_t(r + 1)][size_t(c + 1)], G[size_t(r + 1)][size_t(c)]});
            }
        return true;
    };
    const double dir = spec.stations.back()[0][A] >= spec.stations.front()[0][A] ? 1 : -1;
    for (int e = 0; e < 2; ++e) {
        if (!(spec.cap & (1 << e))) continue;
        const int i = e ? n - 1 : 0;
        const double out = e ? dir : -dir;
        // Card GENERAL: an end station that does not stand square to the axis (a curved spine's end, a cut at a slant):
        // the cap is made in the end ring's own frame. Everything is turned rigidly about the ring's centre so its
        // plane's normal lies along the axis, the cap made as before (its rows inset in that plane, its bulge along its
        // normal), and everything turned back. Within a degree of square nothing changes.
        ON_Xform tiltBack(1);
        bool tilted = false;
        if (spec.caps[e].edge.size() < 2) {
            const int i2 = e ? n - 2 : 1;
            ON_3dPoint c(0, 0, 0), c2(0, 0, 0);
            for (int k = 0; k < N; ++k) c += net.pts[size_t(idx[size_t(i)][size_t(k)])], c2 += net.pts[size_t(idx[size_t(i2)][size_t(k)])];
            c /= double(N), c2 /= double(N);
            ON_3dVector nrm(0, 0, 0);
            for (int k = 0; k < N; ++k)
                nrm += ON_CrossProduct(net.pts[size_t(idx[size_t(i)][size_t(k)])] - c, net.pts[size_t(idx[size_t(i)][size_t((k + 1) % N)])] - c);
            if (half) nrm[C] = 0;
            ON_3dVector axisOut(0, 0, 0);
            axisOut[A] = out;
            if (nrm.Unitize()) {
                if (nrm * (c - c2) < 0) nrm = -nrm;
                const double ang = std::acos(std::clamp(nrm * axisOut, -1.0, 1.0));
                if (ang > ON_PI / 180 && ang < 0.45 * ON_PI) {
                    ON_3dVector k = ON_CrossProduct(nrm, axisOut);
                    if (half) {
                        const double sgn = k[C] < 0 ? -1 : 1;
                        k = ON_3dVector(0, 0, 0), k[C] = sgn;
                    }
                    if (k.Unitize()) {
                        ON_Xform to;
                        to.Rotation(ang, k, c);
                        tiltBack.Rotation(-ang, k, c);
                        for (auto& p : net.pts) {
                            const bool onPlane = half && std::abs(p[C]) < 1e-12;
                            p = to * p;
                            if (onPlane) p[C] = 0;
                        }
                        tilted = true;
                        R.notes += std::string(e ? "end" : "start") + " cap: made square to its end station, which stands " + num(std::round(ang * 1800 / ON_PI) / 10) +
                                   " degrees off the axis. ";
                    }
                }
            }
        }
        const RingMeasure M = measure(i);
        const double est = plainRatio(i, M);
        const bool shaped = spec.capRows > 0 || (spec.capRows < 0 && (spec.caps[e].shaped() || endTight[e] > 0 || est > 2.0));
        capFaceRange[e].first = int(net.faces.size());
        // Card CAGEFIX (7): a plain cap on a closed section with a crisp line arriving at its end past point 1: the grid
        // with no rows, its corners on that line (on the end station), not the plain patch's at point 1.
        bool plainGrid = false;
        if (!shaped && ringClosed) {
            int h0 = 0;
            std::vector<int> L0, R0;
            halves(h0, L0, R0);
            const int kmax0 = (h0 - 1) / 2;
            for (const CageCrease* c : creasesAtEnd(e))
                if (!c->soft && c->index >= 2 && c->index <= kmax0) plainGrid = true;
        }
        if (!(shaped ? capShaped(i, out, e) : plainGrid ? capShaped(i, out, e, true) : capStation(i, out, e))) return R;
        if (plainGrid)
            R.notes += std::string(e ? "end" : "start") + " cap: a flat grid with its corners on the crisp line at point " + std::to_string(R.caps[e].corner) +
                       " (on the end station; check base_surface counts its poles as corners). ";
        capFaceRange[e].second = int(net.faces.size());
        CageCapInfo& info = R.caps[e];
        info.made = true;
        info.spacing = M.sp;
        if (!shaped) info.bulge = std::max(0.0, spec.caps[e].bulge);
        double maxA = 0, minA = 1e300;
        for (int f = capFaceRange[e].first; f < capFaceRange[e].second; ++f) {
            const auto& Fc = net.faces[size_t(f)];
            double a = 0;
            for (size_t t = 1; t + 1 < Fc.size(); ++t)
                a += 0.5 * ON_CrossProduct(net.pts[size_t(Fc[t])] - net.pts[size_t(Fc[0])], net.pts[size_t(Fc[t + 1])] - net.pts[size_t(Fc[0])]).Length();
            maxA = std::max(maxA, a), minA = std::min(minA, a);
        }
        // Against the faces next to it (the tube's row at that end): a cap's face as big as those is even spacing, whatever
        // the shape of the faces (a row of 60 by 250 next to a cap's 150 by 250 is 1.6x).
        double nextA = 0;
        {
            const int row = e ? n - 2 : 0;
            for (int f = row * ringEdges; f < (row + 1) * ringEdges && f < tubeFaces; ++f) {
                const auto& Fc = net.faces[size_t(f)];
                double a = 0;
                for (size_t t = 1; t + 1 < Fc.size(); ++t)
                    a += 0.5 * ON_CrossProduct(net.pts[size_t(Fc[t])] - net.pts[size_t(Fc[0])], net.pts[size_t(Fc[t + 1])] - net.pts[size_t(Fc[0])]).Length();
                nextA = std::max(nextA, a);
            }
        }
        info.spacing = nextA > 0 ? std::sqrt(nextA) : M.sp;
        info.ratio = std::sqrt(maxA) / info.spacing;
        // The spread: the largest size step between neighbouring faces (areas) over the cap and the tube's end row, as
        // check base_surface's spacing measures it.
        {
            const int row = e ? n - 2 : 0;
            std::vector<int> fs;
            for (int f = row * ringEdges; f < (row + 1) * ringEdges && f < tubeFaces; ++f) fs.push_back(f);
            for (int f = capFaceRange[e].first; f < capFaceRange[e].second; ++f) fs.push_back(f);
            auto areaOf = [&](int f) {
                const auto& Fc = net.faces[size_t(f)];
                double a = 0;
                for (size_t t = 1; t + 1 < Fc.size(); ++t)
                    a += 0.5 * ON_CrossProduct(net.pts[size_t(Fc[t])] - net.pts[size_t(Fc[0])], net.pts[size_t(Fc[t + 1])] - net.pts[size_t(Fc[0])]).Length();
                return a;
            };
            std::map<std::pair<int, int>, std::vector<double>> byEdge;
            for (int f : fs) {
                const auto& Fc = net.faces[size_t(f)];
                const double a = areaOf(f);
                for (size_t t = 0; t < Fc.size(); ++t) {
                    const int u = Fc[t], v = Fc[(t + 1) % Fc.size()];
                    byEdge[{std::min(u, v), std::max(u, v)}].push_back(a);
                }
            }
            double step = 1;
            for (const auto& [k2, as] : byEdge)
                if (as.size() == 2 && std::min(as[0], as[1]) > 1e-12) step = std::max(step, std::max(as[0], as[1]) / std::min(as[0], as[1]));
            info.spread = step;
            (void)minA;
        }
        if (shaped && spec.capRows < 0 && !spec.caps[e].shaped() && endTight[e] <= 0)
            R.notes += std::string(e ? "end" : "start") + " cap: the plain patch's faces would be " + num(est) + "x the station spacing next to it, so it rolls in over " +
                       std::to_string(info.rows) + " row(s) (CapRows=0 for the plain patch). ";
        if (tilted)
            for (auto& p : net.pts) {
                const bool onPlane = half && std::abs(p[C]) < 1e-12;
                p = tiltBack * p;
                if (onPlane) p[C] = 0;
            }
    }
    // ---- facing out
    orientFaces(net);
    {
        double vol = 0;
        for (const auto& F : net.faces)
            for (size_t t = 1; t + 1 < F.size(); ++t) {
                const ON_3dVector a(net.pts[size_t(F[0])]), b(net.pts[size_t(F[t])]), c(net.pts[size_t(F[t + 1])]);
                vol += ON_DotProduct(a, ON_CrossProduct(b, c));
            }
        double outward = 0;
        for (int f = 0; f < tubeFaces; ++f) {
            const int i = f / std::max(ringEdges, 1);
            ON_3dPoint c(0, 0, 0);
            for (int k = 0; k < N; ++k) c += net.pts[size_t(idx[size_t(i)][size_t(k)])];
            c /= double(N);
            outward += net.normal(f) * (net.center(f) - c);
        }
        const bool whole = ringClosed && spec.cap == 3;
        if ((whole && vol < 0) || (!whole && outward < 0))
            for (auto& F : net.faces) std::reverse(F.begin(), F.end());
    }
    // ---- creases and named loops (point indices; ids after the SubD is made)
    std::map<std::string, std::vector<std::pair<int, int>>> loopEdges;
    for (const CageCrease& c : spec.creases) {
        std::vector<std::pair<int, int>> es;
        if (!c.station) {
            if (c.index < 0 || c.index >= m) return R.why = "crease " + c.name + ": point " + std::to_string(c.index) + " is not in the sections (0.." + std::to_string(m - 1) + ")", std::move(R);
            const int a = c.from < 0 ? 0 : c.from, b = c.to < 0 ? n - 1 : c.to;
            if (a < 0 || b > n - 1 || a >= b) return R.why = "crease " + c.name + ": stations " + std::to_string(a) + "-" + std::to_string(b) + " are not a range of 0.." + std::to_string(n - 1), std::move(R);
            for (int sd = 0; sd < sides; ++sd) {
                const int k = ringOf(c.index, sd);
                for (int i = a; i < b; ++i) es.push_back({idx[size_t(i)][size_t(k)], idx[size_t(i + 1)][size_t(k)]});
                // Card CAGE2: on through a shaped cap's rows (to its grid's rim: a corner when the corner is this line).
                for (int e = 0; e < 2; ++e) {
                    if (!(e == 0 ? a == 0 : b == n - 1)) continue;
                    if (R.caps[e].concentric) {  // card CAGEFIX (7): along its line inward through the cap's rings
                        const auto it = capInward[e].find(idx[size_t(e ? n - 1 : 0)][size_t(k)]);
                        if (it != capInward[e].end())
                            for (size_t r = 0; r + 1 < it->second.size(); ++r) es.push_back({it->second[r], it->second[r + 1]});
                    } else if (capRings[e].size() > 1) {
                        for (size_t r = 0; r + 1 < capRings[e].size(); ++r) es.push_back({capRings[e][r][size_t(k)], capRings[e][r + 1][size_t(k)]});
                    }
                }
            }
        } else {
            if (c.index < 0 || c.index >= n) return R.why = "crease " + c.name + ": station " + std::to_string(c.index) + " is not in the table (0.." + std::to_string(n - 1) + ")", std::move(R);
            const int segs = spec.closedLoops ? m : m - 1;
            const int a = c.from < 0 ? 0 : c.from, b = c.to < 0 ? segs : c.to;
            if (a < 0 || b > segs || a >= b) return R.why = "crease " + c.name + ": points " + std::to_string(a) + "-" + std::to_string(b) + " are not a range of 0.." + std::to_string(segs), std::move(R);
            for (int sd = 0; sd < sides; ++sd)
                for (int j = a; j < b; ++j) es.push_back({idx[size_t(c.index)][size_t(ringOf(j, sd))], idx[size_t(c.index)][size_t(ringOf(j + 1, sd))]});
        }
        std::set<std::pair<int, int>> seen;
        for (auto [p, q] : es) {
            const auto key = SubDNet::key(p, q);
            if (!seen.insert(key).second) continue;
            loopEdges[c.name].push_back(key);
            if (!c.soft && c.tight <= 0 && net.facesOf(p, q).size() == 2) net.creases.insert(key);
        }
    }
    // ---- openings and recesses
    double meanAll = 0;
    {
        const auto es = net.edges();
        for (const auto& [e, c] : es) meanAll += net.pts[size_t(e.first)].DistanceTo(net.pts[size_t(e.second)]);
        meanAll /= std::max<size_t>(es.size(), 1);
    }
    std::set<int> dropped;  // faces of openings, taken out at the end
    for (const CageOpening& o : spec.openings) {
        const int segs = spec.closedLoops ? m : m - 1;
        if (o.s0 < 0 || o.s1 > n - 1 || o.s0 >= o.s1 || o.p0 < 0 || o.p1 > segs || o.p0 >= o.p1)
            return R.why = o.name + ": stations " + std::to_string(o.s0) + "-" + std::to_string(o.s1) + ", points " + std::to_string(o.p0) + "-" + std::to_string(o.p1) +
                           " are not a rectangle of the table's faces (stations 0.." + std::to_string(n - 1) + ", points 0.." + std::to_string(segs) + ")",
                   std::move(R);
        for (int sd = 0; sd < sides; ++sd) {
            std::vector<int> region;
            for (int i = o.s0; i < o.s1; ++i)
                for (int j = o.p0; j < o.p1; ++j) {
                    const auto it = faceAt.find({i, ringEdge(j, sd)});
                    if (it != faceAt.end()) region.push_back(it->second);
                }
            std::sort(region.begin(), region.end());
            region.erase(std::unique(region.begin(), region.end()), region.end());
            // Its rim: the edges used once by the region.
            std::map<std::pair<int, int>, int> uses;
            for (int f : region) {
                const auto& F = net.faces[size_t(f)];
                for (size_t t = 0; t < F.size(); ++t) ++uses[SubDNet::key(F[t], F[(t + 1) % F.size()])];
            }
            std::vector<std::pair<int, int>> rim;
            std::set<int> rimPts;
            for (const auto& [e, c] : uses)
                if (c == 1 && net.facesOf(e.first, e.second).size() == 2) rim.push_back(e), rimPts.insert(e.first), rimPts.insert(e.second);
            const double mean = meanEdgeLength(net, region);
            // Card CAGE4: rings round the lip: their spacing, and the arch's centre read off the rim before they are made.
            const int nRings = std::clamp(o.rings, 0, 4);
            double ringGap = o.ringGap > 0 ? o.ringGap : 0.2 * mean;
            ON_BoundingBox rimBox;
            for (int p : rimPts) rimBox.Set(net.pts[size_t(p)], rimBox.IsValid());
            const bool toBottom = openBottom && o.p1 == segs;
            const double archCa = o.hasArchAlong ? o.archAlong : 0.5 * (rimBox.m_min[A] + rimBox.m_max[A]);
            const double archCu = o.hasArchUp ? o.archUp : toBottom ? rimBox.m_min[U] : 0.5 * (rimBox.m_min[U] + rimBox.m_max[U]);
            // Card CAGEFIX (5): a round hole's rings graded by the distance to the nearest crisp line beside it (a ridge, a
            // tight pair): the way from the lip out to that line, over the rings and the table's columns between, in even
            // steps, so the short spokes between the hole and the line do not bunch at the lip and stretch beyond (they
            // wobbled). Only when the gap is not given (:rg=).
            bool graded = false;
            std::vector<std::array<double, 3>> surf;  // the flank round the hole as made: (along, up, across) samples
            if (o.arch > 0 && nRings > 0 && o.ringGap <= 0) {
                std::set<int> tableCols(pointMap.begin(), pointMap.end());
                auto columnsBetween = [&](int a, int b) {  // table columns stepped over from a to b (the shorter way round a closed loop)
                    auto count = [&](int from, int to, int dir) {
                        int k = 0;
                        for (int j = from; j != to; j = ((j + dir) % m + m) % m)
                            if (tableCols.count(((j + dir) % m + m) % m)) ++k;
                        return k;
                    };
                    if (!spec.closedLoops) return a < b ? count(a, b, 1) : count(a, b, -1);
                    return std::min(count(a, b, 1), count(a, b, -1));
                };
                double best = 1e300;
                std::string bestName;
                for (const CageCrease& c : spec.creases) {
                    if (c.station || c.soft || c.index < 0 || c.index >= m) continue;
                    if (c.index >= o.p0 && c.index <= o.p1) continue;  // through the opening: not beside it
                    const int t = std::max(1, std::min(columnsBetween(o.p0, c.index), columnsBetween(o.p1, c.index)));
                    for (int i = o.s0; i <= o.s1; ++i) {
                        const ON_3dPoint& X = net.pts[size_t(idx[size_t(i)][size_t(ringOf(c.index, sd))])];
                        const double D = std::hypot(X[A] - archCa, X[U] - archCu) - o.arch;
                        if (D <= 0) continue;
                        const double g = D / double(nRings + t);
                        if (g < best) best = g, bestName = c.name;
                    }
                }
                if (best < 1e299) {
                    ringGap = std::clamp(best, 0.05 * mean, 2.0 * mean);
                    graded = true;
                    // The rings then reach further out than the rim the table drew: each point put on its circle is set
                    // back onto the flank (its across place read off the table's points round the hole), not left
                    // standing off it where the flank curves (a lens, a column's waist).
                    for (int i = std::max(0, o.s0 - 1); i <= std::min(n - 1, o.s1 + 1); ++i)
                        for (int j = o.p0 - 2; j <= o.p1 + 2; ++j) {
                            if (!spec.closedLoops && (j < 0 || j > m - 1)) continue;
                            const ON_3dPoint& X = net.pts[size_t(idx[size_t(i)][size_t(ringOf(((j % m) + m) % m, sd))])];
                            surf.push_back({X[A], X[U], X[C]});
                        }
                    if (sd == 0)
                        R.notes += o.name + ": its ring(s) graded to the nearest crisp line (" + bestName + "): " + num(ringGap) +
                                   " apart, in even steps from the lip out to it (:rg= sets the gap). ";
                }
            }
            // Card CAGE3: an arch of radius R round a given centre (the side view's along, up). A loop's points go evenly
            // round it, set out by 6 / (4 + 2 cos step) so the loop's limit curve (a cubic B-spline of it) runs on the
            // circle, not inside it; the points on an open bottom's edge keep their height and go out to where the circle
            // crosses it. Card CAGE4: each ring round the lip on its own circle, a gap further out.
            auto placeOnCircle = [&](const std::set<int>& loopPts, double R0) {
                std::set<int> border;
                for (const auto& [e, c] : net.edges())
                    if (c == 1) border.insert(e.first), border.insert(e.second);
                const double ca = archCa, cu = archCu;
                std::vector<int> ends, mid;
                for (int p : loopPts) (border.count(p) ? ends : mid).push_back(p);
                // angles from -pi/2 round to 3 pi / 2: over the top runs from the start side (near pi) down to the far side (near 0)
                auto angleOf = [&](int p) {
                    const double t = std::atan2(net.pts[size_t(p)][U] - cu, net.pts[size_t(p)][A] - ca);
                    return t < -0.5 * ON_PI ? t + 2 * ON_PI : t;
                };
                std::sort(mid.begin(), mid.end(), [&](int x, int y) { return angleOf(x) > angleOf(y); });
                // Card GENERAL: a closed rim whose arch centre (cu=) is at or below its lowest line stands on a sill (a
                // doorway reaching the floor of a closed body): the lowest row keeps its height, its two ends go where the
                // circle meets it and the points between spread evenly; the rest go over the top as an open arch does.
                std::vector<int> sillMid;
                if (ends.empty() && mid.size() >= 4 && o.hasArchUp) {
                    double lo = 1e300, hi = -1e300;
                    for (int p : mid) lo = std::min(lo, net.pts[size_t(p)][U]), hi = std::max(hi, net.pts[size_t(p)][U]);
                    const double tolU = 0.02 * std::max(hi - lo, 1e-9);
                    if (cu <= lo + tolU) {
                        std::vector<int> sill, over;
                        for (int p : mid) (net.pts[size_t(p)][U] <= lo + tolU ? sill : over).push_back(p);
                        if (sill.size() >= 2 && !over.empty()) {
                            std::sort(sill.begin(), sill.end(), [&](int x, int y) { return net.pts[size_t(x)][A] < net.pts[size_t(y)][A]; });
                            ends = {sill.front(), sill.back()};
                            sillMid.assign(sill.begin() + 1, sill.end() - 1);
                            mid = over;
                        }
                    }
                }
                if (ends.size() == 2 && !mid.empty()) {
                    // over the top from the start side's end to the far side's end; the ends stand on the circle itself
                    // (a crease meeting the open edge: the limit passes through them), the points over the top set out
                    std::sort(ends.begin(), ends.end(), [&](int x, int y) { return net.pts[size_t(x)][A] < net.pts[size_t(y)][A]; });
                    const double ua = net.pts[size_t(ends[0])][U] - cu, ub = net.pts[size_t(ends[1])][U] - cu;
                    double ta = std::atan2(ua, -std::sqrt(std::max(R0 * R0 - ua * ua, 0.0)));
                    if (ta < -0.5 * ON_PI) ta += 2 * ON_PI;
                    const double tb = std::atan2(ub, std::sqrt(std::max(R0 * R0 - ub * ub, 0.0)));
                    const double Rs = R0 * 6 / (4 + 2 * std::cos((ta - tb) / double(mid.size() + 1)));
                    for (int k = 0; k < 2; ++k) {
                        ON_3dPoint& q = net.pts[size_t(ends[size_t(k)])];
                        const double u = q[U] - cu;
                        q[A] = ca + (k ? 1 : -1) * std::sqrt(std::max(R0 * R0 - u * u, 0.0));
                    }
                    for (size_t k = 0; k < mid.size(); ++k) {
                        const double th = ta + (tb - ta) * double(k + 1) / double(mid.size() + 1);
                        ON_3dPoint& q = net.pts[size_t(mid[k])];
                        q[A] = ca + Rs * std::cos(th), q[U] = cu + Rs * std::sin(th);
                    }
                    const double a0 = net.pts[size_t(ends[0])][A], a1 = net.pts[size_t(ends[1])][A];
                    for (size_t k = 0; k < sillMid.size(); ++k) net.pts[size_t(sillMid[k])][A] = a0 + (a1 - a0) * double(k + 1) / double(sillMid.size() + 1);
                    return true;
                }
                if (ends.empty() && mid.size() >= 3) {
                    // a closed loop: evenly round the whole circle, from the first point's angle
                    const double step = 2 * ON_PI / double(mid.size());
                    const double Rs = R0 * 6 / (4 + 2 * std::cos(step));
                    const double t0 = angleOf(mid.front());
                    for (size_t k = 0; k < mid.size(); ++k) {
                        ON_3dPoint& q = net.pts[size_t(mid[k])];
                        q[A] = ca + Rs * std::cos(t0 - step * double(k)), q[U] = cu + Rs * std::sin(t0 - step * double(k));
                    }
                    return true;
                }
                return false;
            };
            std::set<int> placed;  // card CAGEFIX (5): the points put on circles
            auto snapAcross = [&](int p) {
                if (surf.empty()) return;
                ON_3dPoint& q = net.pts[size_t(p)];
                std::vector<std::pair<double, double>> near;  // distance squared, across
                for (const auto& x : surf) near.push_back({(x[0] - q[A]) * (x[0] - q[A]) + (x[1] - q[U]) * (x[1] - q[U]), x[2]});
                std::sort(near.begin(), near.end());
                double sw = 0, sc = 0;
                for (size_t k = 0; k < near.size() && k < 6; ++k) {
                    const double w = 1 / (near[k].first + 1e-9 * diag * diag);
                    sw += w, sc += w * near[k].second;
                }
                if (sw > 0) q[C] = sc / sw;
            };
            if (o.arch > 0 && !rimPts.empty()) {
                placed.insert(rimPts.begin(), rimPts.end());
                if (!placeOnCircle(rimPts, o.arch + nRings * ringGap))
                    R.notes += o.name + ": arch= needs a rim of 3 or more points (or one open at the bottom); its rim was left as it was. ";
            } else if (o.round && !rimPts.empty()) {
                // The rim on an ellipse in the side view (along, up), the across places kept. A rim open at the bottom
                // (the region reaching an open bottom) is half an ellipse standing on its lowest line.
                const ON_BoundingBox& b = rimBox;
                const double ca = 0.5 * (b.m_min[A] + b.m_max[A]), ra = 0.5 * (b.m_max[A] - b.m_min[A]);
                const double cu = toBottom ? b.m_min[U] : 0.5 * (b.m_min[U] + b.m_max[U]);
                const double ru = toBottom ? b.m_max[U] - b.m_min[U] : 0.5 * (b.m_max[U] - b.m_min[U]);
                std::set<int> all = rimPts;
                for (int f : region)
                    for (int p : net.faces[size_t(f)]) all.insert(p);
                if (ra > 1e-9 && ru > 1e-9)
                    for (int p : all) {
                        ON_3dPoint& q = net.pts[size_t(p)];
                        double x = (q[A] - ca) / ra, y = (q[U] - cu) / ru;
                        const double r = std::hypot(x, y);
                        if (r < 1e-9) continue;
                        const double to = rimPts.count(p) ? 1.0 : std::min(r, 0.7);  // inner points kept inside
                        x = x / r * to, y = y / r * to;
                        q[A] = ca + ra * x, q[U] = cu + ru * y;
                    }
            }
            if (nRings > 0 && !rim.empty()) {
                // Card CAGE4: rings of quads inside the rim, one gap apart; the innermost rim is the lip. The outer loops
                // are named NAME.ringK (K from the lip out).
                for (int k = 1; k <= nRings; ++k) {
                    std::vector<std::pair<int, int>> outer;
                    const auto copy = ringInside(net, region, ringGap, outer);
                    if (copy.empty()) break;
                    for (const auto& e : outer) loopEdges[o.name + ".ring" + std::to_string(nRings - k + 1)].push_back(SubDNet::key(e.first, e.second));
                    std::set<int> inner;
                    for (const auto& [v, c] : copy) inner.insert(c);
                    if (o.arch > 0) placeOnCircle(inner, o.arch + (nRings - k) * ringGap), placed.insert(inner.begin(), inner.end());
                }
                if (graded)
                    for (int p : placed) snapAcross(p);
                // the region's rim now: the lip
                std::map<std::pair<int, int>, int> u3;
                for (int f : region) {
                    const auto& F = net.faces[size_t(f)];
                    for (size_t t = 0; t < F.size(); ++t) ++u3[SubDNet::key(F[t], F[(t + 1) % F.size()])];
                }
                rim.clear(), rimPts.clear();
                for (const auto& [e, c] : u3)
                    if (c == 1 && net.facesOf(e.first, e.second).size() == 2) rim.push_back(e), rimPts.insert(e.first), rimPts.insert(e.second);
            }
            if (o.recess) {
                const double rimW = o.rim > 0 ? o.rim : 0.15 * mean;
                const double depth = o.depth > 0 ? o.depth : 0.5 * mean;
                std::string note;
                insetRegion(net, region, rimW, &note);
                // The lip: the region's rim after the inset (where the skin turns in).
                std::map<std::pair<int, int>, int> u2;
                for (int f : region) {
                    const auto& F = net.faces[size_t(f)];
                    for (size_t t = 0; t < F.size(); ++t) ++u2[SubDNet::key(F[t], F[(t + 1) % F.size()])];
                }
                std::vector<std::pair<int, int>> lip;
                for (const auto& [e, c] : u2)
                    if (c == 1) lip.push_back(e);
                std::string why;
                extrudeFaces(net, region, -depth, ON_3dVector::UnsetVector, &why);
                for (const auto& e : lip) {
                    if (o.crease && net.facesOf(e.first, e.second).size() == 2) net.creases.insert(e);
                    if (sd == 0 || spec.closedLoops) loopEdges[o.name + ".rim"].push_back(e);
                    else loopEdges[o.name + ".rim"].push_back(e);
                }
                if (!note.empty()) R.notes += o.name + ": " + note + ". ";
            } else {
                for (int f : region) dropped.insert(f);
                for (const auto& e : rim) loopEdges[o.name + ".rim"].push_back(e);
            }
        }
    }
    if (!dropped.empty()) {
        // Openings: the faces out, then a flange turned in from each rim.
        std::vector<std::vector<int>> kept;
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (!dropped.count(int(f))) kept.push_back(net.faces[f]);
        net.faces = std::move(kept);
        // Card GENERAL: holes through the body. An opening with to=OTHER has its rim joined to OTHER's rim by a tunnel
        // of quads (no flanges): the two rims matched point to point as seen along the tunnel (the offset and turning
        // that brings them closest), rows of points between them evenly, the faces turned the way the skin's are. On a
        // mirrored body to= itself joins the opening's two mirror rims (a hole from one flank through to the other).
        std::set<std::string> tunnelled;
        for (const CageOpening& o : spec.openings) {
            if (o.recess || o.to.empty() || tunnelled.count(o.name)) continue;
            const CageOpening* other = nullptr;
            for (const CageOpening& q : spec.openings)
                if (!q.recess && q.name == o.to) other = &q;
            if (!other) {
                R.notes += o.name + ": to=" + o.to + " is not an opening of this cage (Opening=" + o.to + "@...); no tunnel. ";
                continue;
            }
            // The rims' border edges, walked into loops.
            std::set<std::pair<int, int>> border;
            for (const std::string& nm : {o.name, other->name})
                if (const auto it = loopEdges.find(nm + ".rim"); it != loopEdges.end())
                    for (const auto& e : it->second)
                        if (net.facesOf(e.first, e.second).size() == 1) border.insert(SubDNet::key(e.first, e.second));
            std::map<int, std::vector<int>> nb;
            for (const auto& [a, b] : border) nb[a].push_back(b), nb[b].push_back(a);
            std::vector<std::vector<int>> loops;
            std::set<int> seen;
            bool simple = std::all_of(nb.begin(), nb.end(), [](const auto& kv) { return kv.second.size() == 2; });
            for (const auto& [start, _] : nb) {
                if (!simple || seen.count(start)) continue;
                std::vector<int> loop{start};
                seen.insert(start);
                int prev = start, cur = nb[start][0];
                while (cur != start && !seen.count(cur)) {
                    loop.push_back(cur), seen.insert(cur);
                    const int next = nb[cur][0] == prev ? nb[cur][1] : nb[cur][0];
                    prev = cur, cur = next;
                }
                loops.push_back(std::move(loop));
            }
            if (!simple || loops.size() != 2) {
                R.notes += o.name + ": to=" + o.to + " needs two rims each one closed loop (found " + std::to_string(loops.size()) + "); no tunnel. ";
                continue;
            }
            auto& LA = loops[0];
            auto& LB = loops[1];
            const int K = int(LA.size());
            if (int(LB.size()) != K) {
                R.notes += o.name + ": to=" + o.to + ": the rims have " + std::to_string(LA.size()) + " and " + std::to_string(LB.size()) +
                           " points; a tunnel needs the same count (give both openings as many stations and points); no tunnel. ";
                continue;
            }
            // Keep LA turning the way the skin runs along it (each edge LA[k] -> LA[k+1] runs in its skin face).
            if (!net.runs(net.facesOf(LA[0], LA[1]).front().first, LA[0], LA[1])) std::reverse(LA.begin(), LA.end());
            ON_3dPoint ca(0, 0, 0), cb(0, 0, 0);
            for (int k = 0; k < K; ++k) ca += net.pts[size_t(LA[size_t(k)])], cb += net.pts[size_t(LB[size_t(k)])];
            ca /= double(K), cb /= double(K);
            ON_3dVector d = cb - ca;
            const double len = d.Length();
            if (!d.Unitize()) {
                R.notes += o.name + ": to=" + o.to + ": the rims are in one place; no tunnel. ";
                continue;
            }
            auto flat = [&](int p, const ON_3dPoint& c) {
                ON_3dVector v = net.pts[size_t(p)] - c;
                return v - (v * d) * d;
            };
            double best = 1e300;
            int bestOff = 0, bestDir = 1;
            for (int dir : {1, -1})
                for (int off = 0; off < K; ++off) {
                    double cost = 0;
                    for (int k = 0; k < K && cost < best; ++k) cost += (flat(LA[size_t(k)], ca) - flat(LB[size_t(((off + dir * k) % K + K) % K)], cb)).LengthSquared();
                    if (cost < best) best = cost, bestOff = off, bestDir = dir;
                }
            std::vector<int> MB(static_cast<size_t>(K));
            for (int k = 0; k < K; ++k) MB[size_t(k)] = LB[size_t(((bestOff + bestDir * k) % K + K) % K)];
            // The far rim must run against the tunnel too (else the matching turns it inside out).
            if (net.runs(net.facesOf(MB[0], MB[1]).front().first, MB[0], MB[1])) {
                R.notes += o.name + ": to=" + o.to + ": the rims face the same way, so a tunnel between them would turn inside out; no tunnel. ";
                continue;
            }
            double edge = 0;
            for (int k = 0; k < K; ++k) edge += net.pts[size_t(LA[size_t(k)])].DistanceTo(net.pts[size_t(LA[size_t((k + 1) % K)])]);
            edge /= K;
            const int rows = std::clamp(int(std::lround(len / std::max(edge, 1e-9))), 1, 16);
            std::vector<std::vector<int>> P{LA};
            for (int r = 1; r < rows; ++r) {
                std::vector<int> row(static_cast<size_t>(K));
                const double t = double(r) / rows;
                for (int k = 0; k < K; ++k) {
                    row[size_t(k)] = int(net.pts.size());
                    net.pts.push_back(net.pts[size_t(LA[size_t(k)])] + t * (net.pts[size_t(MB[size_t(k)])] - net.pts[size_t(LA[size_t(k)])]));
                }
                P.push_back(std::move(row));
            }
            P.push_back(MB);
            for (int r = 0; r < rows; ++r)
                for (int k = 0; k < K; ++k) {
                    const int k1 = (k + 1) % K;
                    net.faces.push_back({P[size_t(r)][size_t(k1)], P[size_t(r)][size_t(k)], P[size_t(r + 1)][size_t(k)], P[size_t(r + 1)][size_t(k1)]});
                }
            if (rows > 1)
                for (int k = 0; k < K; ++k) loopEdges[o.name + ".tunnel"].push_back(SubDNet::key(P[size_t(rows / 2)][size_t(k)], P[size_t(rows / 2)][size_t((k + 1) % K)]));
            for (const CageOpening* q : {&o, other})
                if (q->crease)
                    for (const auto& L2 : {LA, MB})
                        for (int k = 0; k < K; ++k) net.creases.insert(SubDNet::key(L2[size_t(k)], L2[size_t((k + 1) % K)]));
            tunnelled.insert(o.name), tunnelled.insert(other->name);
            R.notes += o.name + ": a hole through to " + other->name + ", a tunnel of " + std::to_string(rows) + " row(s) by " + std::to_string(K) + " faces round. ";
        }
        for (const CageOpening& o : spec.openings) {
            if (o.recess || tunnelled.count(o.name)) continue;
            const auto it = loopEdges.find(o.name + ".rim");
            if (it == loopEdges.end()) continue;
            std::vector<std::pair<int, int>> rim;
            for (const auto& e : it->second)
                if (net.facesOf(e.first, e.second).size() == 1) rim.push_back(e);
            const double width = o.depth > 0 ? o.depth : 0.35 * meanAll;
            std::string why;
            const auto made = extrudeEdgeStrip(net, rim, -width, ON_3dVector::UnsetVector, &why);
            if (made.empty() && !why.empty()) R.notes += o.name + ": no flange (" + why + "). ";
            if (o.crease)
                for (const auto& e : rim)
                    if (net.facesOf(e.first, e.second).size() == 2) net.creases.insert(SubDNet::key(e.first, e.second));
        }
    }
    // ---- card CAGE2 (5): creases that stop in the middle of a panel, said with where they could end
    {
        std::map<int, int> valence, creaseDeg;
        std::set<int> border;
        for (const auto& [e, c] : net.edges()) {
            ++valence[e.first], ++valence[e.second];
            if (c == 1) border.insert(e.first), border.insert(e.second);
        }
        for (const auto& e : net.creases) ++creaseDeg[e.first], ++creaseDeg[e.second];
        const double tolPlane = 1e-6 * diag;
        // Where each table point sits: (station, point).
        std::map<int, std::pair<int, int>> tablePlace;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < m; ++j)
                for (int sd = 0; sd < sides; ++sd) tablePlace.emplace(idx[size_t(i)][size_t(ringOf(j, sd))], std::make_pair(i, j));
        // The table's index of a cage station / point (the support loops of tight lines are not the table's).
        auto tableStation = [&](int i) {
            for (size_t t = 0; t < stationMap.size(); ++t)
                if (stationMap[t] == i) return int(t);
            return -1;
        };
        auto tablePoint = [&](int j) {
            for (size_t t = 0; t < pointMap.size(); ++t)
                if (pointMap[t] == j) return int(t);
            return -1;
        };
        // What else is at point v (other named lines, an opening's rim, a border, a pole).
        auto whatAt = [&](int v, const std::string& own) -> std::string {
            if (border.count(v)) return "a border";
            for (const auto& [name, es] : loopEdges) {
                if (name == own) continue;
                for (const auto& [a2, b2] : es)
                    if (a2 == v || b2 == v)
                        return name.size() > 4 && name.substr(name.size() - 4) == ".rim" ? name.substr(0, name.size() - 4) + "'s rim" : "the line " + name;
            }
            if (valence[v] != 4) return "a pole";
            return {};
        };
        for (const CageCrease& c : spec.creases) {
            if (c.soft || c.tight > 0) continue;
            const auto it = loopEdges.find(c.name);
            if (it == loopEdges.end()) continue;
            std::map<int, int> deg;
            for (const auto& [a2, b2] : it->second) ++deg[a2], ++deg[b2];
            for (const auto& [v, d] : deg) {
                if (d != 1) continue;
                const int others = creaseDeg[v] - d;
                const bool fine = border.count(v) || others >= 2 || valence[v] != 4 || (half && std::abs(net.pts[size_t(v)][C]) <= tolPlane);
                if (fine) continue;
                std::string where, suggest;
                if (const auto tp = tablePlace.find(v); tp != tablePlace.end()) {
                    const auto [si, pj] = tp->second;
                    std::vector<std::pair<int, std::string>> cands;
                    if (!c.station) {
                        // Along the line's column: the nearest stations where something else is.
                        for (int t = 0; t < n; ++t) {
                            if (t == si) continue;
                            const int w = idx[size_t(t)][size_t(ringOf(pj, 0))];
                            const std::string what = whatAt(w, c.name);
                            if (!what.empty() && tableStation(t) >= 0) cands.push_back({std::abs(t - si), "station " + std::to_string(tableStation(t)) + " (" + what + ")"});
                        }
                        where = "at station " + std::to_string(tableStation(si)) + " (point " + std::to_string(tablePoint(pj)) + ")";
                    } else {
                        for (int q = 0; q < m; ++q) {
                            if (q == pj) continue;
                            const int w = idx[size_t(si)][size_t(ringOf(q, 0))];
                            std::string what = whatAt(w, c.name);
                            if (what.empty() && half && std::abs(net.pts[size_t(w)][C]) <= tolPlane) what = "the mirror plane";
                            if (!what.empty() && tablePoint(q) >= 0) cands.push_back({std::abs(q - pj), "point " + std::to_string(tablePoint(q)) + " (" + what + ")"});
                        }
                        where = "at point " + std::to_string(tablePoint(pj)) + " (station " + std::to_string(tableStation(si)) + ")";
                    }
                    std::sort(cands.begin(), cands.end());
                    for (size_t q = 0; q < cands.size() && q < 2; ++q) suggest += (q ? " or " : "") + cands[q].second;
                } else if (capPoints.count(v)) {
                    const auto cp = capOfPoint.find(v);
                    const int e = cp != capOfPoint.end() ? cp->second : 0;
                    where = std::string("in the ") + (e ? "end" : "start") + " cap, between its corners";
                    const int tp = tablePoint(c.index);
                    suggest = "CapCorner=" + std::to_string(tp >= 0 ? tp : c.index) + " for that cap (its corner then on this line), or end it a station before the cap";
                } else {
                    continue;
                }
                std::string line = "crease " + c.name + " ends in the middle of a panel " + where;
                line += suggest.empty() ? "; run it on to a border, an opening's rim or another line" : "; end it at " + suggest;
                if (std::find(R.danglingEnds.begin(), R.danglingEnds.end(), line) == R.danglingEnds.end()) R.danglingEnds.push_back(line);
            }
        }
        for (const auto& l : R.danglingEnds) R.notes += l + ". ";
    }
    // ---- card CAGEFIX (2, 3): the limit surface through the table. Fit=Limit: every table point of the soft parts is
    // where the smooth surface passes; a :soft:through line: its own points. Kept where the table puts them: the crisp
    // lines (creases, tight pairs: their lines and support loops), the end stations and the caps, the openings' rims,
    // rings and tunnels (anything an opening moved), the tight rings' support stations.
    {
        std::set<int> tableSt(stationMap.begin(), stationMap.end()), tableCol(pointMap.begin(), pointMap.end());
        std::set<std::pair<int, int>> crisp;  // (station, column) kept
        std::set<std::pair<int, int>> through;
        for (const CageCrease& c : spec.creases) {
            if (!c.station) {
                const int a = c.from < 0 ? 0 : c.from, b = c.to < 0 ? n - 1 : c.to;
                if (c.index < 0 || c.index >= m) continue;
                for (int i = std::max(0, a); i <= std::min(n - 1, b); ++i) {
                    if (!c.soft) crisp.insert({i, c.index});
                    else if (c.through) through.insert({i, c.index});
                }
            } else {
                if (c.index < 0 || c.index >= n) continue;
                const int segs = spec.closedLoops ? m : m - 1;
                const int a = c.from < 0 ? 0 : c.from, b = c.to < 0 ? segs : c.to;
                for (int j = std::max(0, a); j <= std::min(segs, b); ++j) {
                    if (!c.soft) crisp.insert({c.index, j % m});
                    else if (c.through) through.insert({c.index, j % m});
                }
            }
        }
        const double tolMove = 1e-7 * diag;
        std::map<int, ON_3dPoint> targets;
        std::set<int> onPlane, used;
        for (const auto& F : net.faces) used.insert(F.begin(), F.end());
        auto add = [&](int i, int j) {
            for (int sd = 0; sd < sides; ++sd) {
                const int v = idx[size_t(i)][size_t(ringOf(j, sd))];
                if (v < 0 || v >= int(made0.size()) || net.pts[size_t(v)].DistanceTo(made0[size_t(v)]) > tolMove) continue;
                if (!used.count(v)) continue;
                targets[v] = made0[size_t(v)];
                if (half && std::abs(made0[size_t(v)][C]) <= tolMove) onPlane.insert(v);
            }
        };
        int throughPts = 0;
        for (const auto& [i, j] : through)
            if (tableSt.count(i) && tableCol.count(j)) add(i, j), ++throughPts;
        if (spec.fitLimit)
            for (int i : tableSt) {
                if (i == 0 || i == n - 1) continue;
                for (int j : tableCol)
                    if (!crisp.count({i, j})) add(i, j);
            }
        if (!targets.empty()) {
            double before = 0;
            const double after = cageFitLimit(net, targets, 40, onPlane, C, &before);
            R.fitted = int(targets.size()), R.fitBefore = before, R.fitAfter = after;
            R.notes += std::string(spec.fitLimit ? "Fit=Limit" : "through lines") + ": " + std::to_string(targets.size()) +
                       " control point(s) set out so the smooth surface passes through the table's points" +
                       (spec.fitLimit ? " (the soft parts: crisp lines and their support loops, the end stations, caps and openings kept)" : "") +
                       "; the largest miss " + num(before) + " before, " + num(after) + " after. ";
            (void)throughPts;
        }
    }
    // ---- the half alone (Mirror=No): the faces on the far side of the plane out
    if (half && !spec.mirror) {
        const double tol = 1e-6 * diag;
        std::vector<std::vector<int>> kept;
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (net.center(int(f))[C] * side > -tol) kept.push_back(net.faces[f]);
        net.faces = std::move(kept);
    }
    // ---- numbered again; the loops follow
    const std::vector<int> map = net.compact();
    // Card CAGE2: each table point's place in the cage (the table's own indices, not the support loops').
    {
        auto mapped = [&](int p) { return p >= 0 && p < int(map.size()) ? map[size_t(p)] : -1; };
        R.tableAt.assign(stationMap.size(), std::vector<std::array<int, 2>>(pointMap.size(), {-1, -1}));
        for (size_t i = 0; i < stationMap.size(); ++i)
            for (size_t j = 0; j < pointMap.size(); ++j)
                for (int sd = 0; sd < sides; ++sd) {
                    const int k = ringOf(pointMap[j], sd);
                    const int a2 = mapped(idx[size_t(stationMap[i])][size_t(k)]);
                    if (sd == 1 && a2 == R.tableAt[i][j][0]) continue;  // on the plane: one point
                    R.tableAt[i][j][size_t(sd)] = a2;
                }
    }
    for (auto& [name, es] : loopEdges) {
        std::vector<std::pair<int, int>> out;
        for (auto [a, b] : es) {
            if (a >= int(map.size()) || b >= int(map.size()) || map[size_t(a)] < 0 || map[size_t(b)] < 0) continue;
            out.push_back(SubDNet::key(map[size_t(a)], map[size_t(b)]));
        }
        es = std::move(out);
    }
    std::set<int> capKept;
    for (int p : capPoints)
        if (p < int(map.size()) && map[size_t(p)] >= 0) capKept.insert(map[size_t(p)]);
    std::string why;
    R.subd = subdOfNet(net, nullptr, &why);
    if (!R.subd) return R.why = "the cage could not be made a SubD (" + why + ")", std::move(R);
    // ---- what it is
    std::vector<int> valence(net.pts.size(), 0);
    std::vector<char> open(net.pts.size(), 0);
    for (const auto& [e, c] : net.edges()) {
        ++valence[size_t(e.first)], ++valence[size_t(e.second)];
        if (c == 1) open[size_t(e.first)] = open[size_t(e.second)] = 1, ++R.openEdges;
    }
    R.faces = int(net.faces.size());
    for (const auto& F : net.faces) R.quads += F.size() == 4;
    for (size_t v = 0; v < net.pts.size(); ++v) {
        const bool pole = open[v] ? (valence[v] > 4) : (valence[v] != 4);
        R.poles += pole;
        R.maxValence = std::max(R.maxValence, valence[v]);
        if (capKept.count(int(v))) {
            R.capPoles += pole;
            R.capMaxValence = std::max(R.capMaxValence, valence[v]);
        }
    }
    R.closed = R.openEdges == 0;
    const SubDNumbering num = subdNumbering(*R.subd);
    for (const auto& [name, es] : loopEdges) {
        CageLoop L;
        std::set<int> pts;
        for (auto [a, b] : es) {
            const int e = num.edgeIndex(a, b);
            if (e >= 0) L.edges.push_back(e);
            pts.insert(a), pts.insert(b);
        }
        for (int p : pts)
            if (p < int(num.vertexIds.size())) L.vertexIds.push_back(num.vertexIds[size_t(p)]);
        std::sort(L.edges.begin(), L.edges.end());
        R.loops[name] = std::move(L);
    }
    return R;
}

// ---------------------------------------------------------------- words

bool parseCageTable(const std::string& text, int axis, std::vector<std::vector<ON_3dPoint>>& out, bool& flat, std::string& why)
{
    out.clear();
    const int A = axis, C = cageAcross(axis), U = cageUp(axis);
    std::optional<bool> isFlat;
    int st = 0;
    for (const std::string& station : split(text, '/')) {
        if (station.empty()) continue;
        std::vector<ON_3dPoint> pts;
        double at = 0;
        std::string body = station;
        const size_t colon = station.find(':');
        if (colon != std::string::npos) {
            const auto a = number(station.substr(0, colon));
            if (!a) return why = "station " + std::to_string(st) + ": \"" + station.substr(0, colon) + "\" is not a place along the axis", false;
            at = *a;
            body = station.substr(colon + 1);
        }
        for (const std::string& pt : split(body, ';')) {
            if (pt.empty()) continue;
            std::vector<double> v;
            for (const std::string& x : split(pt, ',')) {
                const auto d = number(x);
                if (!d) return why = "station " + std::to_string(st) + ": \"" + pt + "\" is not a point (across,up after at:, or x,y,z)", false;
                v.push_back(*d);
            }
            ON_3dPoint p(0, 0, 0);
            if (v.size() == 2 && colon != std::string::npos) {
                p[A] = at, p[C] = v[0], p[U] = v[1];
            } else if (v.size() == 3 && colon == std::string::npos) {
                p = ON_3dPoint(v[0], v[1], v[2]);
            } else {
                return why = "station " + std::to_string(st) + ": \"" + pt + "\": give at:across,up;across,up... or x,y,z;x,y,z... (one form per station)", false;
            }
            pts.push_back(p);
        }
        const bool f = colon != std::string::npos;
        if (isFlat && *isFlat != f) return why = "the stations mix the at:across,up form with x,y,z points; use one form", false;
        isFlat = f;
        out.push_back(std::move(pts));
        ++st;
    }
    flat = isFlat.value_or(true);
    if (out.empty()) return why = "the table has no stations", false;
    return true;
}

namespace {

std::string tableWords(const CageSpec& s)
{
    const int A = s.axis, C = cageAcross(A), U = cageUp(A);
    bool flat = s.flat;
    for (const auto& st : s.stations)
        for (const auto& p : st)
            if (std::abs(p[A] - st.front()[A]) > 1e-9 * (1 + std::abs(p[A]))) flat = false;
    std::string t;
    for (size_t i = 0; i < s.stations.size(); ++i) {
        const auto& st = s.stations[i];
        if (i) t += "/";
        if (flat && !st.empty()) t += num(st.front()[A]) + ":";
        for (size_t j = 0; j < st.size(); ++j) {
            if (j) t += ";";
            const ON_3dPoint& p = st[j];
            t += flat ? num(p[C]) + "," + num(p[U]) : num(p.x) + "," + num(p.y) + "," + num(p.z);
        }
    }
    return t;
}

std::string creaseWord(const CageCrease& c)
{
    std::string w = c.name + "@" + (c.station ? "s" : "p") + std::to_string(c.index);
    if (c.from >= 0 && c.to >= 0) w += std::string(":") + (c.station ? "p" : "s") + std::to_string(c.from) + "-" + std::to_string(c.to);
    if (c.soft) w += ":soft";  // card CODEGEN2
    if (c.through) w += ":through";  // card CAGEFIX (2)
    if (c.tight > 0) w += ":tight=" + num(c.tight) + (c.tightSide > 0 ? ">" : c.tightSide < 0 ? "<" : "");  // card CAGE2 (7)
    return w;
}

// Card CAGE2: "a" (both caps) or "a,b" (start, end).
std::string pairWord(double a, double b) { return std::abs(a - b) < 1e-12 ? num(a) : num(a) + "," + num(b); }
bool readPair(const std::string& v, double& a, double& b)
{
    const auto parts = split(v, ',');
    if (parts.size() == 1) {
        const auto x = number(parts[0]);
        if (!x) return false;
        a = b = *x;
        return true;
    }
    if (parts.size() != 2) return false;
    const auto x = number(parts[0]), y = number(parts[1]);
    if (!x || !y) return false;
    a = *x, b = *y;
    return true;
}
std::string pointsWord(const std::vector<ON_3dPoint>& pts)
{
    std::string t;
    for (const auto& p : pts) t += (t.empty() ? "" : ";") + num(p.x) + "," + num(p.y) + "," + num(p.z);
    return t;
}
bool readPoints(const std::string& v, std::vector<ON_3dPoint>& out)
{
    out.clear();
    for (const std::string& pt : split(v, ';')) {
        if (pt.empty()) continue;
        const auto xs = split(pt, ',');
        if (xs.size() != 3) return false;
        const auto x = number(xs[0]), y = number(xs[1]), z = number(xs[2]);
        if (!x || !y || !z) return false;
        out.emplace_back(*x, *y, *z);
    }
    return true;
}

std::string openingWord(const CageOpening& o)
{
    std::string w = o.name + "@s" + std::to_string(o.s0) + "-" + std::to_string(o.s1) + ":p" + std::to_string(o.p0) + "-" + std::to_string(o.p1);
    if (o.depth > 0) w += ":d" + num(o.depth);
    if (o.rim > 0) w += ":r" + num(o.rim);
    if (o.round) w += ":round";
    if (o.arch > 0) w += ":arch=" + num(o.arch);
    if (o.hasArchAlong) w += ":ca=" + num(o.archAlong);
    if (o.hasArchUp) w += ":cu=" + num(o.archUp);
    if (o.rings > 0) w += ":rings=" + std::to_string(o.rings);  // card CAGE4
    if (o.ringGap > 0) w += ":rg=" + num(o.ringGap);
    if (!o.to.empty()) w += ":to=" + o.to;  // card GENERAL
    if (!o.crease) w += ":soft";
    return w;
}

bool parseCrease(const std::string& w, CageCrease& c, std::string& why)
{
    const size_t at = w.find('@');
    if (at == std::string::npos) return why = "crease \"" + w + "\": write name@pN (the line through point N) or name@sN (the ring at station N)", false;
    c.name = w.substr(0, at);
    if (!nameOk(c.name)) return why = "crease name \"" + c.name + "\": letters, digits, _ . - only", false;
    const auto parts = split(w.substr(at + 1), ':');
    if (lower(parts[0]).rfind("up=", 0) == 0) {  // card CAGE4: the line at a height, its point found when the cage is made
        const auto z = number(parts[0].substr(3));
        if (!z) return why = "crease \"" + w + "\": up=Z needs a height", false;
        c.station = false, c.index = -1, c.atUp = *z;
    } else {
        if (parts[0].size() < 2 || (parts[0][0] != 'p' && parts[0][0] != 's')) return why = "crease \"" + w + "\": after @ comes pN, sN or up=Z", false;
        c.station = parts[0][0] == 's';
        const auto i = number(parts[0].substr(1));
        if (!i) return why = "crease \"" + w + "\": " + parts[0] + " needs a number", false;
        c.index = int(*i);
    }
    for (size_t k = 1; k < parts.size(); ++k) {
        const std::string& r = parts[k];
        if (lower(r) == "soft") {  // card CODEGEN2: a named loop, not creased
            c.soft = true;
            continue;
        }
        if (lower(r) == "through") {  // card CAGEFIX (2): the limit surface through the line's points
            c.through = true;
            continue;
        }
        if (lower(r).rfind("tight=", 0) == 0) {  // card CAGE2 (7): support loops at a turn radius
            std::string t = r.substr(6);
            c.tightSide = 0;
            if (!t.empty() && (t.back() == '>' || t.back() == '<')) c.tightSide = t.back() == '>' ? 1 : -1, t.pop_back();
            const auto v = number(t);
            if (!v || *v <= 0) return why = "crease \"" + w + "\": tight=R takes the turn's radius (a length above 0; R> or R< for one side only)", false;
            c.tight = *v;
            continue;
        }
        if (r.size() < 2 || !range(r.substr(1), c.from, c.to))
            return why = "crease \"" + w + "\": the range is " + std::string(c.station ? "pA-B" : "sA-B") + " (:soft names the loop without creasing it, :tight=R turns it on a radius R with support loops, :soft:through puts the smooth surface through its points)", false;
    }
    if (c.through && !c.soft)
        return why = "crease \"" + w + "\": :through is for a soft line (:soft:through: the smooth surface passes through its points); a crease or a tight line already lies on its points", false;
    return true;
}

bool parseOpening(const std::string& w, bool recess, CageOpening& o, std::string& why)
{
    const size_t at = w.find('@');
    if (at == std::string::npos) return why = "\"" + w + "\": write name@sA-B:pC-D (stations A to B, points C to D)", false;
    o = CageOpening();
    o.recess = recess;
    o.name = w.substr(0, at);
    if (!nameOk(o.name)) return why = "name \"" + o.name + "\": letters, digits, _ . - only", false;
    bool gotS = false, gotP = false;
    for (const std::string& part : split(w.substr(at + 1), ':')) {
        if (part.empty()) continue;
        const std::string l = lower(part);
        if (l == "round") o.round = true;
        else if (l == "soft") o.crease = false;
        else if (l.rfind("rings=", 0) == 0 || l.rfind("rg=", 0) == 0) {
            // card CAGE4: concentric loops round the lip (rings=N, 0..4) and their spacing (rg=G)
            const auto v = number(part.substr(l.find('=') + 1));
            if (!v || *v < 0) return why = "\"" + w + "\": " + part + " needs a number (rings=N from 0 to 4, rg=G above 0)", false;
            if (l[1] == 'i') o.rings = std::clamp(int(std::lround(*v)), 0, 4);
            else o.ringGap = *v;
        }
        else if (l.rfind("arch=", 0) == 0 || l.rfind("ca=", 0) == 0 || l.rfind("cu=", 0) == 0) {
            // card CAGE3: a round arch of radius R (arch=R) round a centre (ca= along the axis, cu= its height)
            const size_t eq = l.find('=');
            const auto v = number(part.substr(eq + 1));
            if (!v || (l[0] == 'a' && *v <= 0)) return why = "\"" + w + "\": " + part + " needs a number (arch=R above 0, ca=A, cu=U)", false;
            if (l[0] == 'a') o.arch = *v, o.round = true;
            else if (l[1] == 'a') o.archAlong = *v, o.hasArchAlong = true;
            else o.archUp = *v, o.hasArchUp = true;
        }
        else if (l.rfind("to=", 0) == 0) {  // card GENERAL: a hole through to another opening's rim
            o.to = part.substr(3);
            if (!nameOk(o.to)) return why = "\"" + w + "\": to=NAME names the opening on the far side (letters, digits, _ . -)", false;
        }
        else if (l[0] == 's' && range(part.substr(1), o.s0, o.s1)) gotS = true;
        else if (l[0] == 'p' && range(part.substr(1), o.p0, o.p1)) gotP = true;
        else if (l[0] == 'd' && number(part.substr(1))) o.depth = *number(part.substr(1));
        else if (l[0] == 'r' && number(part.substr(1))) o.rim = *number(part.substr(1));
        else return why = "\"" + w + "\": \"" + part + "\" is not sA-B, pC-D, dDEPTH, rRIM, round, arch=R, ca=A, cu=U, rings=N, rg=G, to=NAME or soft", false;
    }
    if (!gotS || !gotP) return why = "\"" + w + "\": give both sA-B (stations) and pC-D (points)", false;
    return true;
}

}  // namespace

std::string cageSpecWords(const CageSpec& s)
{
    std::string w = std::string("Axis=") + axisWord(s.axis);
    if (s.closedLoops) w += " Closed=Yes";
    else w += std::string(" Mirror=") + (s.mirror ? "Yes" : "No");
    w += std::string(" Cap=") + (s.cap == 3 ? "Both" : s.cap == 1 ? "Start" : s.cap == 2 ? "End" : "None");
    if (s.closeBottom) w += " CloseBottom=Yes";
    if (s.bottomSegments > 0) w += " BottomSegments=" + std::to_string(s.bottomSegments);
    // Card CAGE2: the caps' shapes (one value for both, or start,end).
    const CageCapShape &c0 = s.caps[0], &c1 = s.caps[1];
    if (c0.bulge >= 0 || c1.bulge >= 0) w += " Bulge=" + pairWord(c0.bulge, c1.bulge);
    if (c0.round >= 0 || c1.round >= 0) w += " Round=" + pairWord(c0.round, c1.round);
    if (c0.plan >= 0 || c1.plan >= 0) w += " Plan=" + pairWord(c0.plan, c1.plan);
    if (c0.drop != 0 || c1.drop != 0) w += " Drop=" + pairWord(c0.drop, c1.drop);
    if (c0.corner >= 0 || c1.corner >= 0) w += " CapCorner=" + pairWord(c0.corner, c1.corner);
    if (s.capRows >= 0) w += " CapRows=" + std::to_string(s.capRows);
    if (!c0.edge.empty()) w += " StartEdge=" + pointsWord(c0.edge);
    if (!c1.edge.empty()) w += " EndEdge=" + pointsWord(c1.edge);
    if (s.resample) w += " Resample=Yes";
    if (s.points > 0) w += " Points=" + std::to_string(s.points);
    if (s.autoPointsDeg > 0) w += " Points=auto:" + num(s.autoPointsDeg) + (s.autoPointsSpan > 0 ? ":" + num(s.autoPointsSpan) : std::string());  // card CAGE4
    if (s.support >= 0) w += " Support=" + (s.support > 0 ? num(s.support) : std::string("auto"));
    if (s.fitLimit) w += " Fit=Limit";  // card CAGEFIX (3)
    w += " Table=" + tableWords(s);
    std::string cr;
    for (const auto& c : s.creases) cr += (cr.empty() ? "" : ",") + creaseWord(c);
    if (!cr.empty()) w += " Crease=" + cr;
    std::string re, op;
    for (const auto& o : s.openings) (o.recess ? re : op) += ((o.recess ? re : op).empty() ? "" : ",") + openingWord(o);
    if (!re.empty()) w += " Recess=" + re;
    if (!op.empty()) w += " Opening=" + op;
    return w;
}

bool cageOption(CageSpec& s, const std::string& nameIn, const std::string& v, std::string& why)
{
    why.clear();
    const std::string k = lower(nameIn);
    const std::string l = lower(v);
    if (k == "axis") {
        if (l != "x" && l != "y" && l != "z") return why = "Axis is X, Y or Z", false;
        const int a = l == "x" ? 0 : l == "y" ? 1 : 2;
        s.axis = a;
        return true;
    }
    if (k == "mirror") return s.mirror = yes(v), true;
    if (k == "closed") return s.closedLoops = yes(v), true;
    if (k == "cap") {
        if (l == "both" || l == "yes") s.cap = 3;
        else if (l == "start") s.cap = 1;
        else if (l == "end") s.cap = 2;
        else if (l == "none" || l == "no") s.cap = 0;
        else return why = "Cap is Both, Start, End or None", false;
        return true;
    }
    if (k == "closebottom") return s.closeBottom = yes(v), true;
    if (k == "bottomsegments") {
        const auto d = number(v);
        if (!d || *d < 0) return why = "BottomSegments is a whole number", false;
        return s.bottomSegments = int(*d), true;
    }
    if (k == "bulge" || k == "round" || k == "plan" || k == "drop" || k == "capcorner") {  // card CAGE2
        double a = 0, b = 0;
        if (!readPair(v, a, b))
            return why = (k == "bulge"   ? std::string("Bulge is a length (or start,end): how far the caps' middles reach beyond the end stations")
                          : k == "round" ? std::string("Round is a length (or start,end): how far in the caps roll from the sides")
                          : k == "plan"  ? std::string("Plan is 0..1 (or start,end): 0 the caps domed both ways, 1 swept in the top view only")
                          : k == "drop"  ? std::string("Drop is a length (or start,end): the caps' centres moved down (negative: up)")
                                         : std::string("CapCorner is a point of the sections (or start,end): the caps' top corners there")),
                   false;
        for (int e = 0; e < 2; ++e) {
            const double x = e ? b : a;
            CageCapShape& c = s.caps[e];
            if (k == "bulge") c.bulge = x;
            else if (k == "round") c.round = x;
            else if (k == "plan") c.plan = x < 0 ? -1 : std::clamp(x, 0.0, 1.0);
            else if (k == "drop") c.drop = x;
            else c.corner = x < 0 ? -1 : int(std::lround(x));
        }
        return true;
    }
    if (k == "caprows") {
        if (l == "auto") return s.capRows = -1, true;
        const auto d = number(v);
        if (!d || *d < 0) return why = "CapRows is Auto or a whole number (0: the plain patch, no rows)", false;
        return s.capRows = int(*d), true;
    }
    if (k == "startedge" || k == "endedge") {
        CageCapShape& c = s.caps[k[0] == 's' ? 0 : 1];
        if (l == "none" || v.empty()) return c.edge.clear(), true;
        if (!readPoints(v, c.edge) || c.edge.size() < 2) return why = nameIn + " is the edge curve's points x,y,z;x,y,z;... (two or more), or None", false;
        return true;
    }
    if (k == "resample") return s.resample = yes(v), true;
    if (k == "points" && l.rfind("auto", 0) == 0) {
        // card CAGE4: Points=auto[:DEG[:SPAN]]
        s.autoPointsDeg = 15, s.autoPointsSpan = 0;
        const auto parts = split(v, ':');
        if (parts.size() > 1 && !parts[1].empty()) {
            const auto d = number(parts[1]);
            if (!d || *d <= 0) return why = "Points=auto:DEG takes the degrees each span may turn (above 0; 12 when left out)", false;
            s.autoPointsDeg = *d;
        }
        if (parts.size() > 2 && !parts[2].empty()) {
            const auto d = number(parts[2]);
            if (!d || *d <= 0) return why = "Points=auto:DEG:SPAN takes the longest span (a length above 0)", false;
            s.autoPointsSpan = *d;
        }
        return true;
    }
    if (k == "support") {  // card CAGE4
        if (l == "auto" || l == "yes") return s.support = 0, true;
        if (l == "none" || l == "no") return s.support = -1, true;
        const auto d = number(v);
        if (!d || *d <= 0) return why = "Support is Auto, None or a radius (a length above 0): every crease made a tight pair of support loops", false;
        return s.support = *d, true;
    }
    if (k == "fit") {  // card CAGEFIX (3)
        if (l == "limit" || l == "yes") return s.fitLimit = true, true;
        if (l == "none" || l == "no") return s.fitLimit = false, true;
        return why = "Fit is Limit (the smooth surface through the table's points, the soft parts) or None", false;
    }
    if (k == "points") {
        if (v.find_first_of(",;:") != std::string::npos)  // card CAGE2: a station's points, told apart by their form
            return why = "Points=across,up;... is one station's points: give Station=K with it (Points=N alone is how many points to resample each section to)", false;
        const auto d = number(v);
        if (!d || *d < 3) return why = "Points is a whole number, 3 or more (or with Station=K one station's points across,up;...)", false;
        return s.points = int(*d), true;
    }
    if (k == "table") {
        std::vector<std::vector<ON_3dPoint>> t;
        bool flat = true;
        if (!parseCageTable(v, s.axis, t, flat, why)) return false;
        s.stations = std::move(t);
        s.flat = flat;
        return true;
    }
    if (k == "crease" || k == "creases") {
        // card CAGE4: Crease=+a,b adds to the creases the cage has (an edit by Id= need not type them all again)
        const bool add = !v.empty() && v[0] == '+';
        if (!add) s.creases.clear();
        if (l == "none" || v.empty()) return true;
        for (const std::string& w : split(add ? v.substr(1) : v, ',')) {
            if (w.empty()) continue;
            CageCrease c;
            if (!parseCrease(w, c, why)) return false;
            s.creases.push_back(c);
        }
        return true;
    }
    if (k == "recess" || k == "recesses" || k == "opening" || k == "openings") {
        const bool recess = k[0] == 'r';
        std::erase_if(s.openings, [&](const CageOpening& o) { return o.recess == recess; });
        if (l == "none" || v.empty()) return true;
        for (const std::string& w : split(v, ',')) {
            if (w.empty()) continue;
            CageOpening o;
            if (!parseOpening(w, recess, o, why)) return false;
            s.openings.push_back(o);
        }
        return true;
    }
    return false;
}

bool parseCageWords(const std::string& words, CageSpec& spec, std::string& why)
{
    std::istringstream in(words);
    std::string w;
    std::string table;
    std::vector<std::pair<std::string, std::string>> rest;
    while (in >> w) {
        const size_t eq = w.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = w.substr(0, eq), v = w.substr(eq + 1);
        if (lower(k) == "table") table = v;
        else rest.emplace_back(k, v);
    }
    // Axis first: the table's at:across,up reads by it.
    for (const auto& [k, v] : rest)
        if (lower(k) == "axis" && !cageOption(spec, k, v, why)) return false;
    for (const auto& [k, v] : rest)
        if (lower(k) != "axis" && !cageOption(spec, k, v, why) && !why.empty()) return false;
    if (!table.empty() && !cageOption(spec, "Table", table, why)) return false;
    return true;
}

bool parseCageJson(const std::string& text, CageSpec& s, std::string& why)
{
    std::string jwhy;
    const auto doc = json::parse(text, &jwhy);
    if (!doc || !doc->isObject()) return why = "the data is not a JSON object (" + jwhy + ")", false;
    const json::Value& d = *doc;
    if (const auto* a = d.get("axis"); a && a->isString() && !cageOption(s, "Axis", a->s, why)) return false;
    if (const auto* v = d.get("mirror")) s.mirror = v->isBool() ? v->b : (v->isString() ? yes(v->s) : s.mirror);
    if (const auto* v = d.get("closed"); v && v->isBool()) s.closedLoops = v->b;
    if (const auto* v = d.get("cap")) {
        if (v->isBool()) s.cap = v->b ? 3 : 0;
        else if (v->isString() && !cageOption(s, "Cap", v->s, why)) return false;
    }
    s.closeBottom = d.flag("close_bottom", s.closeBottom);
    s.bottomSegments = int(d.num("bottom_segments", s.bottomSegments));
    // Card CAGE2: the caps' shapes: a number for both, or [start, end].
    for (const char* key : {"bulge", "round", "plan", "drop", "cap_corner"}) {
        const json::Value* v = d.get(key);
        if (!v) continue;
        std::string w;
        if (v->isNumber()) w = num(v->n);
        else if (v->isArray() && v->items.size() == 2) w = num(v->items[0].n) + "," + num(v->items[1].n);
        else return why = std::string("\"") + key + "\" is a number or [start, end]", false;
        std::string name = key;
        name.erase(std::remove(name.begin(), name.end(), '_'), name.end());
        if (!cageOption(s, name, w, why)) return false;
    }
    if (const auto* v = d.get("cap_rows"); v && v->isNumber()) s.capRows = int(v->n);
    for (int e = 0; e < 2; ++e)
        if (const auto* v = d.get(e ? "end_edge" : "start_edge"); v && v->isArray()) {
            s.caps[e].edge.clear();
            for (const json::Value& p : v->items)
                if (p.isArray() && p.items.size() == 3) s.caps[e].edge.emplace_back(p.items[0].n, p.items[1].n, p.items[2].n);
        }
    s.resample = d.flag("resample", s.resample);
    if (const auto* v = d.get("points"); v && v->isString()) {  // card CAGE4: "auto" or "auto:12"
        if (!cageOption(s, "Points", v->s, why)) return false;
    } else {
        s.points = int(d.num("points", s.points));
    }
    if (const auto* v = d.get("fit")) {  // card CAGEFIX (3): "limit" or true
        if (v->isBool()) s.fitLimit = v->b;
        else if (v->isString() && !cageOption(s, "Fit", v->s, why)) return false;
    }
    if (const auto* v = d.get("support")) {
        if (v->isNumber()) s.support = v->n > 0 ? v->n : -1;
        else if (v->isString() && !cageOption(s, "Support", v->s, why)) return false;
    }
    const int A = s.axis, C = cageAcross(A), U = cageUp(A);
    const auto* st = d.get("stations");
    if (!st || !st->isArray() || st->items.empty()) return why = "the data needs \"stations\": [{\"at\": 0, \"points\": [[across, up], ...]}, ...]", false;
    s.stations.clear();
    bool anyFlat = false, any3d = false;
    for (size_t i = 0; i < st->items.size(); ++i) {
        const json::Value& e = st->items[i];
        const json::Value* pts = e.isArray() ? &e : e.get("points");
        if (!pts || !pts->isArray()) return why = "station " + std::to_string(i) + " has no \"points\"", false;
        const double at = e.isObject() ? e.num("at", 0) : 0;
        std::vector<ON_3dPoint> out;
        for (const json::Value& p : pts->items) {
            if (!p.isArray() || (p.items.size() != 2 && p.items.size() != 3)) return why = "station " + std::to_string(i) + ": a point is [across, up] or [x, y, z]", false;
            ON_3dPoint q(0, 0, 0);
            if (p.items.size() == 2) {
                q[A] = at, q[C] = p.items[0].n, q[U] = p.items[1].n;
                anyFlat = true;
            } else {
                q = ON_3dPoint(p.items[0].n, p.items[1].n, p.items[2].n);
                any3d = true;
            }
            out.push_back(q);
        }
        s.stations.push_back(std::move(out));
    }
    s.flat = anyFlat && !any3d;
    s.creases.clear();
    if (const auto* cs = d.get("creases"); cs && cs->isArray())
        for (const json::Value& c : cs->items) {
            CageCrease k;
            k.name = c.str("name");
            if (!nameOk(k.name)) return why = "a crease needs a \"name\" (letters, digits, _ . -)", false;
            if (c.get("point")) k.index = int(c.num("point")), k.station = false;
            else if (c.get("station")) k.index = int(c.num("station")), k.station = true;
            else return why = "crease " + k.name + ": give \"point\" (the lengthwise line) or \"station\" (the ring)", false;
            const json::Value* r = c.get(k.station ? "points" : "stations");
            if (r && r->isArray() && r->items.size() == 2) k.from = int(r->items[0].n), k.to = int(r->items[1].n);
            if (const json::Value* soft = c.get("soft"); soft && soft->isBool()) k.soft = soft->b;  // card CODEGEN2
            if (const json::Value* th = c.get("through"); th && th->isBool()) k.through = th->b, k.soft = k.soft || th->b;  // card CAGEFIX (2)
            k.tight = std::max(0.0, c.num("tight", 0));  // card CAGE2 (7)
            k.tightSide = int(c.num("tight_side", 0));
            s.creases.push_back(k);
        }
    s.openings.clear();
    if (const auto* os = d.get("openings"); os && os->isArray())
        for (const json::Value& o : os->items) {
            CageOpening k;
            k.name = o.str("name");
            if (!nameOk(k.name)) return why = "an opening needs a \"name\" (letters, digits, _ . -)", false;
            k.recess = o.str("kind", "recess") != "opening";
            const json::Value* sr = o.get("stations");
            const json::Value* pr = o.get("points");
            if (!sr || !pr || !sr->isArray() || !pr->isArray() || sr->items.size() != 2 || pr->items.size() != 2)
                return why = k.name + ": give \"stations\": [a, b] and \"points\": [c, d]", false;
            k.s0 = int(sr->items[0].n), k.s1 = int(sr->items[1].n), k.p0 = int(pr->items[0].n), k.p1 = int(pr->items[1].n);
            k.depth = o.num("depth", -1);
            k.rim = o.num("rim", -1);
            k.round = o.flag("round", false);
            k.crease = o.flag("crease", true);
            k.arch = o.num("arch", 0);  // card CAGE3
            if (k.arch > 0) k.round = true;
            if (o.get("arch_along")) k.archAlong = o.num("arch_along", 0), k.hasArchAlong = true;
            if (o.get("arch_up")) k.archUp = o.num("arch_up", 0), k.hasArchUp = true;
            k.rings = std::clamp(int(o.num("rings", 0)), 0, 4);  // card CAGE4
            k.ringGap = o.num("ring_gap", -1);
            k.to = o.str("to");  // card GENERAL
            if (!k.to.empty() && !nameOk(k.to)) return why = k.name + ": \"to\" names the opening on the far side (letters, digits, _ . -)", false;
            s.openings.push_back(k);
        }
    return true;
}

std::vector<ON_3dPoint> cageSectionFromCurve(const ON_Curve& c, int count, int axis, bool closedLoop, const std::vector<ON_3dPoint>* like)
{
    const int C = cageAcross(axis), U = cageUp(axis);
    std::vector<ON_3dPoint> pts;
    ON_SimpleArray<ON_3dPoint> corners;
    const ON_PolylineCurve* pl = ON_PolylineCurve::Cast(&c);
    const bool isPoly = pl ? true : c.IsPolyline(&corners) > 0;
    if (pl)
        for (int i = 0; i < pl->m_pline.Count(); ++i) pts.push_back(pl->m_pline[i]);
    else if (isPoly)
        for (int i = 0; i < corners.Count(); ++i) pts.push_back(corners[i]);
    const bool closed = c.IsClosed();
    if (closed && pts.size() > 1 && pts.front().DistanceTo(pts.back()) < 1e-9) pts.pop_back();
    const int want = count > 0 ? count : (isPoly ? int(pts.size()) : 7);
    if (!isPoly || int(pts.size()) != want) {
        // Densely along the curve, then evenly by length.
        std::vector<ON_3dPoint> dense;
        const int k = 400;
        for (int i = 0; i <= k; ++i) dense.push_back(c.PointAt(c.Domain().ParameterAt(double(i) / k)));
        pts = resampled(dense, closed ? want + 1 : want);
        if (closed) pts.pop_back();
    }
    if (pts.size() < 2) return pts;
    if (closedLoop) {
        size_t top = 0;
        for (size_t i = 1; i < pts.size(); ++i)
            if (pts[i][U] > pts[top][U] + 1e-12) top = i;
        std::rotate(pts.begin(), pts.begin() + std::ptrdiff_t(top), pts.end());
        auto area = [&](const std::vector<ON_3dPoint>& q) {
            double a = 0;
            for (size_t i = 0; i < q.size(); ++i) {
                const auto& p0 = q[i];
                const auto& p1 = q[(i + 1) % q.size()];
                a += p0[C] * p1[U] - p1[C] * p0[U];
            }
            return a;
        };
        const double want = like && like->size() > 2 ? area(*like) : 1.0;
        if ((area(pts) < 0) != (want < 0)) std::reverse(pts.begin() + 1, pts.end());
        return pts;
    }
    const double a = std::abs(pts.front()[C]), b = std::abs(pts.back()[C]);
    const double tol = 1e-3 * std::max({a, b, 1e-9});
    if (b + tol < a || (std::abs(a - b) <= tol && pts.back()[U] > pts.front()[U])) std::reverse(pts.begin(), pts.end());
    return pts;
}

void cageToRecord(const CageSpec& s, HistoryRecord& r, bool fromCurves)
{
    r.command = "SectionCage";
    r.values["axis"] = s.axis;
    r.values["mirror"] = s.mirror;
    r.values["closed"] = s.closedLoops;
    r.values["cap"] = s.cap;
    r.values["close_bottom"] = s.closeBottom;
    r.values["bottom_segments"] = s.bottomSegments;
    r.values["bulge"] = s.caps[0].bulge, r.values["bulge_end"] = s.caps[1].bulge;  // card CAGE2: the caps' shapes
    r.values["round"] = s.caps[0].round, r.values["round_end"] = s.caps[1].round;
    r.values["plan"] = s.caps[0].plan, r.values["plan_end"] = s.caps[1].plan;
    r.values["drop"] = s.caps[0].drop, r.values["drop_end"] = s.caps[1].drop;
    r.values["cap_corner"] = s.caps[0].corner, r.values["cap_corner_end"] = s.caps[1].corner;
    r.values["cap_rows"] = s.capRows;
    r.values["resample"] = s.resample;
    r.values["points"] = s.points;
    r.values["flat"] = s.flat;
    r.values["from_curves"] = fromCurves;
    for (const auto& c : s.creases) {
        const std::string k = "crease." + c.name + ".";
        r.values[k + (c.station ? "s" : "p")] = c.index;
        if (c.from >= 0 && c.to >= 0) r.values[k + "from"] = c.from, r.values[k + "to"] = c.to;
        if (c.soft) r.values[k + "soft"] = 1;
        if (c.through) r.values[k + "through"] = 1;  // card CAGEFIX (2)
        if (c.tight > 0) r.values[k + "tight"] = c.tight, r.values[k + "tight_side"] = c.tightSide;
    }
    for (const auto& o : s.openings) {
        const std::string k = std::string(o.recess ? "recess." : "opening.") + o.name + ".";
        r.values[k + "s0"] = o.s0, r.values[k + "s1"] = o.s1, r.values[k + "p0"] = o.p0, r.values[k + "p1"] = o.p1;
        r.values[k + "depth"] = o.depth, r.values[k + "rim"] = o.rim, r.values[k + "round"] = o.round, r.values[k + "crease"] = o.crease;
        if (o.arch > 0) r.values[k + "arch"] = o.arch;  // card CAGE3
        if (o.hasArchAlong) r.values[k + "arch_along"] = o.archAlong;
        if (o.hasArchUp) r.values[k + "arch_up"] = o.archUp;
        if (o.rings > 0) r.values[k + "rings"] = o.rings;  // card CAGE4
        if (o.ringGap > 0) r.values[k + "ring_gap"] = o.ringGap;
        if (!o.to.empty()) r.values["through." + o.name + "|" + o.to] = 1;  // card GENERAL (names have no '|')
    }
    if (s.support >= 0) r.values["support"] = s.support;  // card CAGE4
    if (s.fitLimit) r.values["fit_limit"] = 1;              // card CAGEFIX (3)
    r.numbers.clear();
    if (fromCurves) return;
    r.numbers.push_back(double(s.stations.size()));
    for (size_t i = 0; i < s.stations.size(); ++i) {
        const auto& st = s.stations[i];
        r.numbers.push_back(double(st.size()));
        for (const auto& p : st) r.numbers.insert(r.numbers.end(), {p.x, p.y, p.z});
        if (s.flat && !st.empty()) r.values["s" + std::to_string(i) + ".at"] = st.front()[s.axis];
    }
    // Card CAGE2: the caps' edge curves' points after the table.
    for (const auto& c : s.caps) {
        r.numbers.push_back(double(c.edge.size()));
        for (const auto& p : c.edge) r.numbers.insert(r.numbers.end(), {p.x, p.y, p.z});
    }
}

bool cageFromRecord(const HistoryRecord& r, CageSpec& s, std::string& why)
{
    s = CageSpec();
    s.axis = std::clamp(int(r.value("axis", 0)), 0, 2);
    s.mirror = r.value("mirror", 1) != 0;
    s.closedLoops = r.value("closed", 0) != 0;
    s.cap = int(r.value("cap", 3));
    s.closeBottom = r.value("close_bottom", 0) != 0;
    s.bottomSegments = int(r.value("bottom_segments", 0));
    s.caps[0].bulge = r.value("bulge", -1), s.caps[1].bulge = r.value("bulge_end", s.caps[0].bulge);  // card CAGE2
    s.caps[0].round = r.value("round", -1), s.caps[1].round = r.value("round_end", s.caps[0].round);
    s.caps[0].plan = r.value("plan", -1), s.caps[1].plan = r.value("plan_end", s.caps[0].plan);
    s.caps[0].drop = r.value("drop", 0), s.caps[1].drop = r.value("drop_end", s.caps[0].drop);
    s.caps[0].corner = int(r.value("cap_corner", -1)), s.caps[1].corner = int(r.value("cap_corner_end", s.caps[0].corner));
    s.capRows = int(r.value("cap_rows", -1));
    s.resample = r.value("resample", 0) != 0;
    s.points = int(r.value("points", 0));
    s.flat = r.value("flat", 1) != 0;
    s.support = r.value("support", -1);  // card CAGE4
    s.fitLimit = r.value("fit_limit", 0) != 0;  // card CAGEFIX (3)
    std::map<std::string, CageCrease> creases;
    std::map<std::string, CageOpening> openings;
    std::vector<std::pair<std::string, std::string>> through;  // card GENERAL
    for (const auto& [k, v] : r.values) {
        if (k.rfind("through.", 0) == 0) {
            const size_t bar = k.find('|');
            if (bar != std::string::npos) through.push_back({k.substr(8, bar - 8), k.substr(bar + 1)});
            continue;
        }
        const size_t dot = k.rfind('.');
        if (dot == std::string::npos) continue;
        const std::string field = k.substr(dot + 1);
        if (k.rfind("crease.", 0) == 0) {
            CageCrease& c = creases[k.substr(7, dot - 7)];
            c.name = k.substr(7, dot - 7);
            if (field == "p" || field == "s") c.station = field == "s", c.index = int(v);
            else if (field == "from") c.from = int(v);
            else if (field == "to") c.to = int(v);
            else if (field == "soft") c.soft = v != 0;
            else if (field == "through") c.through = v != 0;  // card CAGEFIX (2)
            else if (field == "tight") c.tight = v;
            else if (field == "tight_side") c.tightSide = int(v);
        } else if (k.rfind("recess.", 0) == 0 || k.rfind("opening.", 0) == 0) {
            const bool recess = k[0] == 'r';
            const size_t start = recess ? 7 : 8;
            const std::string name = k.substr(start, dot - start);
            CageOpening& o = openings[(recess ? "r:" : "o:") + name];
            o.name = name, o.recess = recess;
            if (field == "s0") o.s0 = int(v);
            else if (field == "s1") o.s1 = int(v);
            else if (field == "p0") o.p0 = int(v);
            else if (field == "p1") o.p1 = int(v);
            else if (field == "depth") o.depth = v;
            else if (field == "rim") o.rim = v;
            else if (field == "round") o.round = v != 0;
            else if (field == "crease") o.crease = v != 0;
            else if (field == "arch") o.arch = v;
            else if (field == "arch_along") o.archAlong = v, o.hasArchAlong = true;
            else if (field == "arch_up") o.archUp = v, o.hasArchUp = true;
            else if (field == "rings") o.rings = int(v);  // card CAGE4
            else if (field == "ring_gap") o.ringGap = v;
        }
    }
    for (auto& [k, c] : creases) s.creases.push_back(c);
    for (const auto& [a, b] : through)
        if (const auto it = openings.find("o:" + a); it != openings.end()) it->second.to = b;
    for (auto& [k, o] : openings) s.openings.push_back(o);
    if (r.value("from_curves", 0) != 0 || r.value("from_lines", 0) != 0) return true;
    size_t at = 0;
    const auto& n = r.numbers;
    if (n.empty()) return why = "the record has no table", false;
    const int count = int(n[at++]);
    for (int i = 0; i < count; ++i) {
        if (at >= n.size()) return why = "the record's table is cut short", false;
        const int m = int(n[at++]);
        if (at + size_t(3 * m) > n.size()) return why = "the record's table is cut short", false;
        std::vector<ON_3dPoint> st;
        for (int j = 0; j < m; ++j, at += 3) st.emplace_back(n[at], n[at + 1], n[at + 2]);
        // set_history_value s3.at: the station moved along the axis.
        const std::string key = "s" + std::to_string(i) + ".at";
        if (r.values.count(key) && !st.empty()) {
            const double d = r.values.at(key) - st.front()[s.axis];
            for (auto& p : st) p[s.axis] += d;
        }
        s.stations.push_back(std::move(st));
    }
    // Card CAGE2: the caps' edge curves (records made before it have none).
    for (auto& c : s.caps) {
        if (at >= n.size()) break;
        const int k = int(n[at++]);
        if (at + size_t(3 * k) > n.size()) break;
        for (int j = 0; j < k; ++j, at += 3) c.edge.emplace_back(n[at], n[at + 1], n[at + 2]);
    }
    return true;
}

std::string cageSummary(const CageResult& r)
{
    std::string s = std::to_string(r.stations) + " stations x " + std::to_string(r.points) + " points: " + std::to_string(r.faces) + " faces (" +
                    std::to_string(r.quads) + " quads), " + std::to_string(r.net.pts.size()) + " points, " + std::to_string(r.poles) + " poles (" +
                    std::to_string(r.capPoles) + " at the caps' corners), the most edges at a point " + std::to_string(r.maxValence) + ", " +
                    (r.closed ? "closed" : std::to_string(r.openEdges) + " open edges");
    // Card CAGE2: each cap, how it is made and how its faces compare with the spacing next to it.
    for (int e = 0; e < 2; ++e) {
        const CageCapInfo& c = r.caps[e];
        if (!c.made) continue;
        s += std::string("; ") + (e ? "end" : "start") + " cap: " +
             (c.shaped ? std::to_string(c.rows) + " row(s) rolling in (Round " + num(c.round) + "), corners at point " + std::to_string(c.corner) + ", its middle " + num(c.bulge) +
                             " beyond the station"
                       : std::string("a plain patch") + (c.bulge > 0 ? " bulged " + num(c.bulge) : "")) +
             ", faces up to " + num(c.ratio) + "x the size of the faces next to it (" + num(c.spacing) + ")";
    }
    if (!r.loops.empty()) {
        s += "; named loops:";
        for (const auto& [name, L] : r.loops) s += " " + name + " (" + std::to_string(L.edges.size()) + " edges)";
    }
    return s;
}

// ---------------------------------------------------------------- card CAGE2 (6): lines first

namespace {
std::vector<ON_3dPoint> denseOf(const ON_Curve& c, int k)
{
    std::vector<ON_3dPoint> out;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= k; ++i) out.push_back(c.PointAt(d.ParameterAt(double(i) / k)));
    return out;
}
}  // namespace

std::vector<double> cageStationsAlong(const std::vector<const ON_Curve*>& lines, int axis, int count)
{
    double lo = -1e300, hi = 1e300, ulo = 1e300, uhi = -1e300;
    for (const ON_Curve* c : lines) {
        if (!c) continue;
        double a = 1e300, b = -1e300;
        for (const auto& p : denseOf(*c, 400)) a = std::min(a, p[axis]), b = std::max(b, p[axis]);
        lo = std::max(lo, a), hi = std::min(hi, b), ulo = std::min(ulo, a), uhi = std::max(uhi, b);
    }
    if (!(hi > lo)) lo = ulo, hi = uhi;
    std::vector<double> at;
    count = std::max(count, 2);
    for (int i = 0; i < count; ++i) at.push_back(lo + (hi - lo) * i / (count - 1));
    return at;
}

bool cageTableFromLines(const std::vector<const ON_Curve*>& lines, const std::vector<double>& at, int axis, std::vector<std::vector<ON_3dPoint>>& out,
                        std::string& notes, std::string& why)
{
    out.clear();
    if (lines.size() < 3) return why = "lines first takes three lengthwise curves or more (one per column: the centre line first, round to the last)", false;
    if (at.size() < 2) return why = "lines first takes two stations or more", false;
    std::vector<std::vector<ON_3dPoint>> dense;
    for (const ON_Curve* c : lines) {
        if (!c) return why = "a line is not a curve", false;
        dense.push_back(denseOf(*c, 600));
    }
    std::map<size_t, int> clamped;
    for (double x : at) {
        std::vector<ON_3dPoint> st;
        for (size_t j = 0; j < dense.size(); ++j) {
            const auto& d = dense[j];
            bool found = false;
            ON_3dPoint q;
            for (size_t t = 1; t < d.size() && !found; ++t) {
                const double a = d[t - 1][axis] - x, b = d[t][axis] - x;
                if ((a <= 0 && b >= 0) || (a >= 0 && b <= 0)) {
                    const double w = std::abs(a - b) > 1e-12 ? a / (a - b) : 0.0;
                    q = d[t - 1] + w * (d[t] - d[t - 1]);
                    found = true;
                }
            }
            if (!found) {
                q = std::abs(d.front()[axis] - x) < std::abs(d.back()[axis] - x) ? d.front() : d.back();
                ++clamped[j];
            }
            q[axis] = x;
            st.push_back(q);
        }
        out.push_back(std::move(st));
    }
    for (const auto& [j, k] : clamped)
        notes += "line " + std::to_string(j) + " does not reach " + std::to_string(k) + " station(s): its nearer end is used there. ";
    return true;
}

std::vector<ON_3dPoint> cageEdgePoints(const ON_Curve& c) { return resampled(denseOf(c, 400), 25); }

bool cageAbsorb(CageSpec& spec, const SubDNet& now, std::string& why, int* moved, int* outside)
{
    const CageResult r = sectionCage(spec);
    if (!r.subd) return why = "its table does not make a cage now (" + r.why + ")", false;
    if (r.net.pts.size() != now.pts.size() || r.net.faces.size() != now.faces.size())
        return why = "its control net is not the one the table makes (" + std::to_string(now.pts.size()) + " points, " + std::to_string(now.faces.size()) +
                     " faces; the table makes " + std::to_string(r.net.pts.size()) + " and " + std::to_string(r.net.faces.size()) +
                     "): the topology was changed, so the moves cannot go back into the table",
               false;
    const int A = spec.axis, C = cageAcross(A);
    const double tol = 1e-6 * std::max(1.0, r.subd->BoundingBox().Diagonal().Length());
    std::set<int> table;
    int mv = 0;
    const int mt = r.tablePoints;
    for (size_t i = 0; i < r.tableAt.size() && i < spec.stations.size(); ++i) {
        auto& st = spec.stations[i];
        if (int(st.size()) != mt) st.resize(size_t(mt), st.empty() ? ON_3dPoint::Origin : st.back());
        for (int j = 0; j < mt && j < int(r.tableAt[i].size()); ++j) {
            const auto [a, b] = r.tableAt[i][size_t(j)];
            if (a < 0) continue;
            table.insert(a);
            ON_3dPoint p = now.pts[size_t(a)];
            if (b >= 0 && !spec.closedLoops) {
                table.insert(b);
                ON_3dPoint q = now.pts[size_t(b)];
                q[C] = -q[C];
                p = 0.5 * (p + q);
            }
            if (!spec.closedLoops && std::abs(r.net.pts[size_t(a)][C]) <= tol) p[C] = 0;  // on the plane: kept on it
            if (p.DistanceTo(r.net.pts[size_t(a)]) > tol) ++mv;
            // Card CAGEFIX: a fitted cage's control points are not the table's: the move is added to the table point.
            st[size_t(j)] = r.fitted > 0 ? st[size_t(j)] + (p - r.net.pts[size_t(a)]) : p;
        }
    }
    int out = 0;
    for (size_t k = 0; k < now.pts.size(); ++k)
        if (!table.count(int(k)) && now.pts[k].DistanceTo(r.net.pts[k]) > tol) ++out;
    if (moved) *moved = mv;
    if (outside) *outside = out;
    // Each station's points kept at one place along the axis when they all are (the table's at:across,up form).
    spec.resample = false, spec.points = 0;
    return true;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card LIKE-C (docs/commands/likeness.md): line likeness and line quality. A line is read the way the eye reads it:
// where it bends and how much, where it straightens, whether the bending grows and fades evenly (a taut line) or comes
// and goes (wobbles), and sudden turns (kinks). Curvature is taken at even steps of length, signed in the line's plane;
// "evenness" compares how much the curvature changes over short stretches with how much it changes over the whole line.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "core/FlowForms.h"
#include "core/Likeness.h"
#include "core/MeshSubDParts.h"

namespace dn {

namespace {

constexpr int kN = 240;

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.3g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string pc(double share)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.0f %%", 100 * share);
    return b;
}

double polyLength(const std::vector<ON_3dPoint>& p, bool closed)
{
    double L = 0;
    for (size_t i = 1; i < p.size(); ++i) L += p[i].DistanceTo(p[i - 1]);
    if (closed && p.size() > 2) L += p.back().DistanceTo(p.front());
    return L;
}

std::vector<ON_3dPoint> resample(const std::vector<ON_3dPoint>& p0, int n, bool closed)
{
    std::vector<ON_3dPoint> p = p0;
    if (closed && !p.empty()) p.push_back(p.front());
    std::vector<double> s(p.size(), 0);
    for (size_t i = 1; i < p.size(); ++i) s[i] = s[i - 1] + p[i].DistanceTo(p[i - 1]);
    std::vector<ON_3dPoint> out;
    if (p.size() < 2 || s.back() <= 0) return p0;
    const int m = closed ? n : n;
    size_t k = 1;
    for (int i = 0; i < m; ++i) {
        const double t = s.back() * (closed ? double(i) / n : double(i) / (n - 1));
        while (k + 1 < s.size() && s[k] < t) ++k;
        const double a = s[k - 1], b = s[k];
        const double f = b > a ? (t - a) / (b - a) : 0;
        out.push_back(p[k - 1] + f * (p[k] - p[k - 1]));
    }
    return out;
}

ON_3dVector bestNormal(const std::vector<ON_3dPoint>& p)
{
    if (p.size() < 3) return ON_3dVector(0, 0, 1);
    ON_3dPoint c(0, 0, 0);
    for (const auto& q : p) c += q;
    c = c / double(p.size());
    // Newell-like: the sum of cross products of successive chords from the centre; fall back to the chord's square
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i + 1 < p.size(); ++i) n += ON_CrossProduct(p[i] - c, p[i + 1] - c);
    if (n.Length() < 1e-12) {
        // a straight or symmetric line: any normal square to the chord
        ON_3dVector d = p.back() - p.front();
        if (d.Length() < 1e-12) return ON_3dVector(0, 0, 1);
        d.Unitize();
        n = ON_CrossProduct(d, std::abs(d.z) < 0.9 ? ON_3dVector(0, 0, 1) : ON_3dVector(1, 0, 0));
    }
    n.Unitize();
    return n;
}

std::vector<double> smooth(const std::vector<double>& v, int half, bool closed)
{
    const int n = int(v.size());
    std::vector<double> out(v.size(), 0);
    for (int i = 0; i < n; ++i) {
        double s = 0;
        int c = 0;
        for (int k = -half; k <= half; ++k) {
            int j = i + k;
            if (closed) j = (j % n + n) % n;
            else if (j < 0 || j >= n) continue;
            s += v[size_t(j)], ++c;
        }
        out[size_t(i)] = c ? s / c : 0;
    }
    return out;
}

struct Curv {
    std::vector<ON_3dPoint> pts;
    std::vector<double> turn;  // signed turning angle at each sample (radians)
    std::vector<double> k;     // signed curvature
    double h = 0, length = 0;
};

Curv curvatureOf(const std::vector<ON_3dPoint>& p0, bool closed, const ON_3dVector& n)
{
    Curv c;
    c.length = polyLength(p0, closed);
    c.pts = resample(p0, kN, closed);
    const int m = int(c.pts.size());
    c.h = closed ? c.length / kN : c.length / std::max(1, m - 1);
    c.turn.assign(size_t(m), 0), c.k.assign(size_t(m), 0);
    for (int i = 0; i < m; ++i) {
        int a = i - 1, b = i + 1;
        if (closed) a = (a + m) % m, b = b % m;
        else if (a < 0 || b >= m) continue;
        ON_3dVector d1 = c.pts[size_t(i)] - c.pts[size_t(a)], d2 = c.pts[size_t(b)] - c.pts[size_t(i)];
        // in the plane
        d1 = d1 - (d1 * n) * n, d2 = d2 - (d2 * n) * n;
        if (d1.Length() < 1e-15 || d2.Length() < 1e-15) continue;
        const double ang = std::atan2(ON_CrossProduct(d1, d2) * n, d1 * d2);
        c.turn[size_t(i)] = ang;
        c.k[size_t(i)] = c.h > 0 ? ang / c.h : 0;
    }
    if (!closed && m > 2) c.k[0] = c.k[1], c.k[size_t(m - 1)] = c.k[size_t(m - 2)];
    return c;
}

double median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

LineQuality qualityOf(const Curv& c, bool closed)
{
    LineQuality q;
    q.length = c.length;
    const int m = int(c.k.size());
    if (m < 8 || c.length <= 0) {
        q.why = "too few points";
        return q;
    }
    q.ok = true;
    const double deg = 180 / ON_PI;
    // kinks: a sample turning much more than those round it
    std::vector<bool> kink(size_t(m), false);
    for (int i = 0; i < m; ++i) {
        const double a = std::abs(c.turn[size_t(i)]) * deg;
        if (a < 4) continue;
        std::vector<double> around;
        for (int k = -10; k <= 10; ++k) {
            if (k == 0 || std::abs(k) <= 1) continue;
            int j = i + k;
            if (closed) j = (j % m + m) % m;
            else if (j < 0 || j >= m) continue;
            around.push_back(std::abs(c.turn[size_t(j)]) * deg);
        }
        const double med = median(around);
        bool peak = true;
        for (int k = -1; k <= 1; k += 2) {
            int j = i + k;
            if (closed) j = (j % m + m) % m;
            if (j >= 0 && j < m && std::abs(c.turn[size_t(j)]) > std::abs(c.turn[size_t(i)])) peak = false;
        }
        if (peak && a > 4 * std::max(med, 0.5)) {
            kink[size_t(i)] = true;
            q.kinks.push_back({double(i) / (m - 1), a});
        }
    }
    // curvature: kinks spread over their neighbours, then a light and a heavy smoothing
    std::vector<double> k = c.k;
    const std::vector<double> ks = smooth(k, 3, closed);
    const std::vector<double> kh = smooth(k, std::max(4, m / 10), closed);
    double maxK = 0, meanAbs = 0;
    for (double v : ks) maxK = std::max(maxK, std::abs(v)), meanAbs += std::abs(v);
    meanAbs /= m;
    q.maxCurvature = maxK;
    // inflections with hysteresis
    const double thr = std::max(0.08 * maxK, 1e-9);
    int state = 0;
    for (int i = 0; i < m; ++i) {
        const double v = ks[size_t(i)];
        const int s = v > thr ? 1 : v < -thr ? -1 : 0;
        if (s != 0 && state != 0 && s != state) {
            ++q.inflections;
            q.inflectionsAt.push_back({double(i) / (m - 1), 0});
        }
        if (s != 0) state = s;
    }
    // wobbles: the light smoothing's wiggles round the heavy one
    std::vector<double> res(static_cast<size_t>(m), 0.0);
    for (int i = 0; i < m; ++i) res[size_t(i)] = ks[size_t(i)] - kh[size_t(i)];
    const double wthr = std::max(0.15 * maxK, 1e-9);
    for (int i = 1; i + 1 < m; ++i) {
        const double v = res[size_t(i)];
        if (std::abs(v) < wthr) continue;
        bool kinkNear = false;
        for (int j = std::max(0, i - 5); j <= std::min(m - 1, i + 5); ++j) kinkNear = kinkNear || kink[size_t(j)];
        if (kinkNear) continue;
        if (std::abs(v) >= std::abs(res[size_t(i - 1)]) && std::abs(v) > std::abs(res[size_t(i + 1)])) {
            if (!q.wobbles.empty() && (double(i) / (m - 1) - q.wobbles.back().at) < 0.03) continue;
            q.wobbles.push_back({double(i) / (m - 1), v});
        }
    }
    // peaks of the bending (heavy smoothing)
    for (int i = 1; i + 1 < m; ++i) {
        const double v = std::abs(kh[size_t(i)]);
        if (v < 0.3 * maxK || v < 1e-12) continue;
        if (v >= std::abs(kh[size_t(i - 1)]) && v > std::abs(kh[size_t(i + 1)])) q.peaks.push_back({double(i) / (m - 1), kh[size_t(i)]});
    }
    // flat spots in a bent line: a stretch of 8 % or more nearly straight, with bending on both sides
    const double medAbs = [&] {
        std::vector<double> a;
        for (double v : ks) a.push_back(std::abs(v));
        return median(a);
    }();
    if (medAbs * c.length > 0.3) {
        int i = 0;
        while (i < m) {
            if (std::abs(ks[size_t(i)]) >= 0.15 * medAbs) {
                ++i;
                continue;
            }
            int j = i;
            while (j < m && std::abs(ks[size_t(j)]) < 0.15 * medAbs) ++j;
            const bool inside = i > 0 && j < m;
            if (inside && double(j - i) / m >= 0.08) q.flats.push_back({double(i + j) / 2 / (m - 1), double(j - i) / m});
            i = j;
        }
    }
    // evenness: how much the curvature changes over short stretches against over the whole line
    double tvRes = 0, tvH = 0;
    for (int i = 1; i < m; ++i) tvRes += std::abs(res[size_t(i)] - res[size_t(i - 1)]), tvH += std::abs(kh[size_t(i)] - kh[size_t(i - 1)]);
    double kinkTv = 0;
    for (const auto& kk : q.kinks) kinkTv += 2 * (kk.value / deg) / std::max(c.h, 1e-12);
    const double rough = (tvRes + kinkTv) / std::max(tvH + meanAbs + 1e-12, 1e-12);
    q.evenness = maxK * c.length < 0.02 ? 1.0 : 1.0 / (1.0 + 0.5 * rough);
    if (q.evenness > 1) q.evenness = 1;
    std::string v = maxK * c.length < 0.02 ? "straight" : q.evenness >= 0.7 ? "taut: the curvature changes evenly" : q.evenness >= 0.5 ? "a little uneven" : "uneven";
    if (!q.kinks.empty()) v += ", " + std::to_string(q.kinks.size()) + " kink(s)";
    if (!q.wobbles.empty()) v += ", " + std::to_string(q.wobbles.size()) + " wobble(s)";
    if (!q.flats.empty()) v += ", " + std::to_string(q.flats.size()) + " flat spot(s)";
    if (q.inflections) v += ", " + std::to_string(q.inflections) + " inflection(s)";
    q.verdict = v;
    return q;
}

double distToPolyline(const ON_3dPoint& p, const std::vector<ON_3dPoint>& L)
{
    double best = 1e300;
    for (size_t i = 1; i < L.size(); ++i) {
        const ON_Line s(L[i - 1], L[i]);
        double t = 0;
        s.ClosestPointTo(p, &t);
        t = std::clamp(t, 0.0, 1.0);
        best = std::min(best, p.DistanceTo(s.PointAt(t)));
    }
    if (L.size() == 1) best = p.DistanceTo(L[0]);
    return best;
}

}  // namespace

LineQuality lineQuality(const std::vector<ON_3dPoint>& pts, bool closed, const ON_3dVector* normal)
{
    if (pts.size() < 3) {
        LineQuality q;
        q.why = "a line needs 3 points or more";
        return q;
    }
    const ON_3dVector n = normal ? *normal : bestNormal(pts);
    return qualityOf(curvatureOf(pts, closed, n), closed);
}

LineCompare compareLines(const std::vector<ON_3dPoint>& ours0, const std::vector<ON_3dPoint>& ref0, const ON_3dVector* normal)
{
    LineCompare r;
    if (ours0.size() < 3 || ref0.size() < 3) {
        r.why = "each line needs 3 points or more";
        return r;
    }
    std::vector<ON_3dPoint> ours = ours0, ref = ref0;
    if (ours.front().DistanceTo(ref.front()) + ours.back().DistanceTo(ref.back()) > ours.front().DistanceTo(ref.back()) + ours.back().DistanceTo(ref.front()))
        std::reverse(ref.begin(), ref.end());
    const ON_3dVector n = normal ? *normal : bestNormal(ref);
    const Curv co = curvatureOf(ours, false, n), cr = curvatureOf(ref, false, n);
    r.ours = qualityOf(co, false);
    r.ref = qualityOf(cr, false);
    r.hasRef = true;
    r.ok = r.ours.ok && r.ref.ok;
    if (!r.ok) {
        r.why = r.ours.ok ? r.ref.why : r.ours.why;
        return r;
    }
    // position
    double sum = 0;
    for (size_t i = 0; i < co.pts.size(); ++i) {
        const double d = distToPolyline(co.pts[i], cr.pts);
        sum += d;
        if (d > r.maxOff) r.maxOff = d, r.maxOffAt = double(i) / (co.pts.size() - 1);
    }
    r.meanOff = sum / co.pts.size();
    r.offShare = r.maxOff / std::max(cr.length, 1e-12);
    // bending per tenth
    const int m = int(std::min(co.k.size(), cr.k.size()));
    const std::vector<double> ko = smooth(co.k, 4, false), kr = smooth(cr.k, 4, false);
    double meanR = 0;
    for (int i = 0; i < m; ++i) meanR += std::abs(kr[size_t(i)]);
    meanR /= std::max(1, m);
    const double eps = std::max(0.15 * meanR, 1e-12);
    for (int b = 0; b < 10; ++b) {
        double so = 0, sr = 0;
        const int i0 = b * m / 10, i1 = (b + 1) * m / 10;
        for (int i = i0; i < i1; ++i) so += std::abs(ko[size_t(i)]), sr += std::abs(kr[size_t(i)]);
        so /= std::max(1, i1 - i0), sr /= std::max(1, i1 - i0);
        if (sr < 0.5 * meanR && so < 0.5 * meanR) continue;  // both nearly straight here
        const double ratio = (so + eps) / (sr + eps);
        if (ratio > 0.67 && ratio < 1.5) continue;
        const bool flatter = ratio <= 0.67;
        if (!r.stretches.empty() && r.stretches.back().flatter == flatter && std::abs(r.stretches.back().to - b / 10.0) < 1e-9) {
            r.stretches.back().to = (b + 1) / 10.0;
            r.stretches.back().ratio = flatter ? std::min(r.stretches.back().ratio, ratio) : std::max(r.stretches.back().ratio, ratio);
        } else {
            r.stretches.push_back({b / 10.0, (b + 1) / 10.0, flatter, ratio});
        }
    }
    for (const auto& p : r.ref.peaks) {
        double best = 1, at = -1;
        for (const auto& q : r.ours.peaks)
            if (std::abs(q.at - p.at) < best && (q.value > 0) == (p.value > 0)) best = std::abs(q.at - p.at), at = q.at;
        r.peakShift.emplace_back(p.at, at);
        if (at < 0 || best > 0.15) r.notes.push_back("the reference bends most at " + pc(p.at) + "; ours does not bend there");
        else if (best > 0.04) r.notes.push_back("the reference bends most at " + pc(p.at) + ", ours at " + pc(at) + ": move the bend " + (at > p.at ? "back" : "forward") + " by " + pc(best) + " of the line");
    }
    auto unmatched = [&](const std::vector<CurvatureFeature>& a, const std::vector<CurvatureFeature>& b, const char* what) {
        for (const auto& x : a) {
            bool near = false;
            for (const auto& y : b) near = near || std::abs(x.at - y.at) < 0.05;
            if (!near) r.notes.push_back(std::string("ours has a ") + what + " at " + pc(x.at) + " the reference does not");
        }
    };
    unmatched(r.ours.kinks, r.ref.kinks, "kink");
    unmatched(r.ours.wobbles, r.ref.wobbles, "wobble");
    for (const auto& s : r.stretches)
        r.notes.push_back("from " + pc(s.from) + " to " + pc(s.to) + " ours is " + (s.flatter ? "flatter" : "tighter") + " (its curvature " + num(s.ratio) + " x the reference's)");
    if (r.ours.evenness + 0.1 < r.ref.evenness)
        r.notes.push_back("ours bends less evenly than the reference (evenness " + num(r.ours.evenness) + " against " + num(r.ref.evenness) + ")");
    return r;
}

namespace {

// A named loop of a SubD as points in order (one chain: the longest, or the one on the +side of a mirror).
// near (card CAGE5): the chain nearest these points is taken (a mirrored body's loop has one chain each side),
// distances taken with nearSkip's axis left out (a picture's line has no depth); none: the largest mean y.
std::vector<ON_3dPoint> loopPoints(const Object& o, const std::string& name, std::string& why, const std::vector<ON_3dPoint>* near = nullptr,
                                   int nearSkip = -1)
{
    const auto* sd = o.geometry ? ON_SubD::Cast(o.geometry.get()) : nullptr;
    if (!sd) {
        why = "#" + std::to_string(o.id) + " is not a SubD (named loops are a SectionCage's)";
        return {};
    }
    std::string v;
    for (const auto& kv : o.userStrings)
        if (kv.first == "cage.loop." + name) v = kv.second;
    if (v.empty()) {
        why = "#" + std::to_string(o.id) + " has no loop named " + name;
        return {};
    }
    const SubDNumbering num = subdNumbering(*sd);
    std::map<int, std::vector<int>> adj;
    std::string cur;
    for (char c : v + ",") {
        if (c == ',') {
            if (!cur.empty()) {
                const int e = std::atoi(cur.c_str());
                if (e >= 0 && e < int(num.edges.size())) {
                    adj[num.edges[size_t(e)].first].push_back(num.edges[size_t(e)].second);
                    adj[num.edges[size_t(e)].second].push_back(num.edges[size_t(e)].first);
                }
            }
            cur.clear();
        } else {
            cur += c;
        }
    }
    // the chains
    std::set<int> seen;
    std::vector<std::vector<int>> chains;
    auto walk = [&](int start) {
        std::vector<int> ch{start};
        seen.insert(start);
        int at = start;
        for (;;) {
            int next = -1;
            for (int q : adj[at])
                if (!seen.count(q)) {
                    next = q;
                    break;
                }
            if (next < 0) break;
            seen.insert(next);
            ch.push_back(next);
            at = next;
        }
        return ch;
    };
    for (const auto& [p, ns] : adj)
        if (ns.size() == 1 && !seen.count(p)) chains.push_back(walk(p));
    for (const auto& [p, ns] : adj)
        if (!seen.count(p)) chains.push_back(walk(p));
    if (chains.empty()) {
        why = "the loop " + name + " has no edges now";
        return {};
    }
    // Card GENERAL: against a target, a chain that turns a sharp corner (over 55 degrees at a net point: a line running
    // on into an end cap or round an end face) is split there, so the piece along the target is compared, not the
    // corner and the cap's rows beyond it (they read as kinks and a large distance at the line's end).
    if (near && !near->empty()) {
        std::vector<std::vector<int>> pieces;
        for (const auto& ch : chains) {
            std::vector<int> cur{ch.front()};
            for (size_t i = 1; i < ch.size(); ++i) {
                cur.push_back(ch[i]);
                if (i + 1 < ch.size()) {
                    ON_3dVector a = num.net.pts[size_t(ch[i])] - num.net.pts[size_t(ch[i - 1])], b = num.net.pts[size_t(ch[i + 1])] - num.net.pts[size_t(ch[i])];
                    if (a.Unitize() && b.Unitize() && a * b < std::cos(55.0 * ON_PI / 180)) {
                        pieces.push_back(cur);
                        cur = {ch[i]};
                    }
                }
            }
            pieces.push_back(cur);
        }
        // Card CAGEFIX (6): a piece of fewer than three points is no line to compare (a cap row's single edge): it
        // used to win the choice below and, too short to use, the whole uncut chain was compared instead.
        const bool anyLong = std::any_of(pieces.begin(), pieces.end(), [](const std::vector<int>& q) { return q.size() >= 3; });
        std::erase_if(pieces, [&](const std::vector<int>& q) { return q.size() < (anyLong ? 3u : 2u); });
        if (!pieces.empty()) chains = std::move(pieces);
    }
    // the limit points of the control net's points: the net points' positions on the subdivided surface are close
    // enough for reading a line; take the chain with the largest mean y (the +side of a mirrored body), then the longest
    size_t best = 0;
    double bestScore = -1e300;
    for (size_t c = 0; c < chains.size(); ++c) {
        double score = 0;
        if (near && !near->empty()) {
            // the mean distance to the nearest of the given points, negated (nearer is better); card CAGEFIX (6): and
            // the given points' mean distance to the chain, so a short piece near one end of the target does not beat
            // the one running along all of it
            for (int p : chains[c]) {
                ON_3dPoint a = num.net.pts[size_t(p)];
                double d = 1e300;
                for (ON_3dPoint b : *near) {
                    if (nearSkip >= 0) b[nearSkip] = a[nearSkip];
                    d = std::min(d, a.DistanceTo(b));
                }
                score -= d;
            }
            score /= chains[c].size();
            const size_t step = std::max<size_t>(1, near->size() / 60);
            double back = 0;
            int nb = 0;
            for (size_t t = 0; t < near->size(); t += step, ++nb) {
                double d = 1e300;
                for (size_t q = 0; q < chains[c].size(); ++q) {
                    ON_3dPoint b = (*near)[t];
                    const ON_3dPoint& a = num.net.pts[size_t(chains[c][q])];
                    if (nearSkip >= 0) b[nearSkip] = a[nearSkip];
                    d = std::min(d, q + 1 < chains[c].size() ? ON_Line(a, num.net.pts[size_t(chains[c][q + 1])]).MinimumDistanceTo(b) : a.DistanceTo(b));
                }
                back += d;
            }
            score -= back / std::max(nb, 1);
            score += 1e-6 * chains[c].size();
        } else {
            double y = 0;
            for (int p : chains[c]) y += num.net.pts[size_t(p)].y;
            score = y / chains[c].size() + 1e-6 * chains[c].size();
        }
        if (score > bestScore) bestScore = score, best = c;
    }
    std::vector<ON_3dPoint> pts;
    for (int p : chains[best]) pts.push_back(num.net.pts[size_t(p)]);
    // the limit surface's points: each net point's SurfacePoint
    ON_SubDVertexIterator vit(*sd);
    std::map<unsigned, ON_3dPoint> limit;
    for (const ON_SubDVertex* vx = vit.FirstVertex(); vx; vx = vit.NextVertex()) limit[vx->m_id] = vx->SurfacePoint();
    for (size_t i = 0; i < chains[best].size(); ++i) {
        const int p = chains[best][i];
        if (p >= 0 && size_t(p) < num.vertexIds.size())
            if (auto it = limit.find(num.vertexIds[size_t(p)]); it != limit.end()) pts[i] = it->second;
    }
    if (pts.size() >= 3) {
        std::vector<double> t(pts.size(), 0);
        for (size_t i = 1; i < pts.size(); ++i) t[i] = t[i - 1] + pts[i].DistanceTo(pts[i - 1]);
        if (t.back() > 0) {
            for (double& x : t) x /= t.back();
            if (auto c = flow::interpolateCubic(pts, t)) return flow::evenPoints(*c, 200, false);
        }
    }
    return pts;
}

std::vector<ON_3dPoint> curvePoints(const Document& doc, ObjectId id, bool& closed, std::string& why)
{
    const Object* o = doc.find(id);
    const ON_Curve* c = o && o->geometry ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) {
        why = "#" + std::to_string(id) + " is not a curve";
        return {};
    }
    closed = c->IsClosed();
    return flow::evenPoints(*c, 300, closed);
}

// Card CAGE5: a view's depth axis (the one a view flattens away), by name: side, top, front, rear, or a viewport's.
int viewDepthAxis(const std::string& name0, int L)
{
    std::string n;
    for (char c : name0) n += char(std::tolower(static_cast<unsigned char>(c)));
    const int A = L == 0 ? 1 : 0;
    if (name0 == "Front" || name0 == "Back") return 1;
    if (name0 == "Right" || name0 == "Left") return 0;
    if (name0 == "Top" || name0 == "Bottom") return 2;
    // card CAGEFIX (1): a tall subject (length up z): side is Front (looks along y), front is Right (along x)
    if (n == "side") return L == 2 ? 1 : A;
    if (n == "top" || n == "plan" || n == "bottom") return 2;
    if (n == "front" || n == "rear") return L == 2 ? 0 : L;
    return -1;
}

// the image placed for a view: its own name first, then one along the same depth axis
const LikenessImage* imageFor(const LikenessRequest& req, const std::string& view, int L)
{
    const LikenessImage* best = nullptr;
    const int d = viewDepthAxis(view, L);
    for (const auto& im : req.images) {
        if (im.view == view) return &im;
        if (!best && d >= 0 && viewDepthAxis(im.view, L) == d) best = &im;
    }
    return best;
}

// ours cut to the target's span (along the target's chord): a target traced over part of a longer line (a crease
// running the whole length, traced only where the picture shows it) is compared where it is
std::vector<ON_3dPoint> clipToSpan(const std::vector<ON_3dPoint>& ours, const std::vector<ON_3dPoint>& ref)
{
    if (ref.size() < 2) return ours;
    ON_3dVector d = ref.back() - ref.front();
    const double L = d.Length();
    if (L < 1e-9) return ours;
    d = d / L;
    // Card CAGEFIX (6): cut exactly at the target's ends (a point put where ours crosses them). The 2 % allowance of
    // before let ours run on up to 2 % of the target's length past an end it was traced to, read as that far off
    // (GENERAL's column: 33-38 at a ridge drawn only where the picture shows it).
    std::vector<ON_3dPoint> out;
    auto tOf = [&](const ON_3dPoint& p) { return (p - ref.front()) * d; };
    for (size_t i = 0; i < ours.size(); ++i) {
        const double t = tOf(ours[i]);
        if (i > 0) {
            const double t0 = tOf(ours[i - 1]);
            std::vector<double> at;  // where along this step it crosses an end, in order
            for (const double edge : {0.0, L})
                if ((t0 - edge) * (t - edge) < 0) at.push_back((edge - t0) / (t - t0));
            std::sort(at.begin(), at.end());
            for (double f : at) out.push_back(ours[i - 1] + f * (ours[i] - ours[i - 1]));
        }
        if (t >= 0 && t <= L) out.push_back(ours[i]);
    }
    return out.size() >= 3 ? out : ours;
}

LineCompare::ViewOff flatCompare(const std::vector<ON_3dPoint>& ours, const std::vector<ON_3dPoint>& ref, const std::string& view, int L)
{
    LineCompare::ViewOff v;
    v.view = view;
    const int d = viewDepthAxis(view, L);
    if (d < 0) {
        v.why = "no view named " + view;
        return v;
    }
    std::vector<ON_3dPoint> a = ours, b = ref;
    for (auto& p : a) p[d] = 0;
    for (auto& p : b) p[d] = 0;
    a = clipToSpan(a, b);
    ON_3dVector n(0, 0, 0);
    n[d] = 1;
    const LineCompare c = compareLines(a, b, &n);
    if (!c.hasRef) {
        v.why = c.why;
        return v;
    }
    v.ok = true, v.meanOff = c.meanOff, v.maxOff = c.maxOff, v.maxOffAt = c.maxOffAt;
    return v;
}

}  // namespace

void likenessLines(const Document& doc, const LikenessRequest& req, const std::vector<LikenessView>& views, int lengthAxis, LikenessResult& R)
{
    for (const auto& spec : req.lines) {
        LineCompare lc;
        lc.name = spec.name;
        std::string why;
        bool closed = false;
        std::vector<ON_3dPoint> ours = spec.oursPoints;
        if (ours.empty() && spec.oursId) {
            const Object* o = doc.find(spec.oursId);
            if (!o) why = "no object #" + std::to_string(spec.oursId);
            else if (!spec.oursLoop.empty()) ours = loopPoints(*o, spec.oursLoop, why);
            else ours = curvePoints(doc, spec.oursId, closed, why);
        }
        if (lc.name.empty()) lc.name = !spec.oursLoop.empty() ? spec.oursLoop : spec.oursId ? "#" + std::to_string(spec.oursId) : "line";
        if (ours.size() < 3) {
            lc.why = why.empty() ? "the line has too few points" : why;
            R.lines.push_back(lc);
            continue;
        }
        std::vector<ON_3dPoint> ref = spec.refPoints;
        ON_3dVector normal(0, 0, 0);
        bool haveNormal = false;
        // Card CAGE5: a target traced on a picture: its pixels onto the image's plane, compared in that view
        std::string flatView;
        if (ref.empty() && !spec.refPixels.empty()) {
            const LikenessImage* im = imageFor(req, spec.imageView, lengthAxis);
            if (!im || im->image.width <= 0 || im->image.height <= 0 || im->width <= 0) {
                lc.why = "no image placed for the view " + spec.imageView + " to read the traced line from";
                R.lines.push_back(lc);
                continue;
            }
            const double W = im->image.width, H = im->image.height;
            const double h = im->height > 0 ? im->height : im->width * H / W;
            for (const auto& q : spec.refPixels)
                ref.push_back(im->plane.origin + (q.x / W) * im->width * im->plane.xaxis + (1 - q.y / H) * h * im->plane.yaxis);
            lc.refWhat = "the line traced on the " + spec.imageView + " image";
            flatView = spec.imageView;
        }
        if (ref.empty() && spec.refId) {
            bool rc = false;
            ref = curvePoints(doc, spec.refId, rc, why);
            lc.refWhat = "curve #" + std::to_string(spec.refId);
        }
        if (ref.empty() && !spec.refView.empty()) {
            const LikenessView* V = nullptr;
            for (const auto& v : views)
                if (v.name == spec.refView && v.ok) V = &v;
            if (!V) why = "no measured view " + spec.refView + " to read the reference's outline from (add it to views)";
            else {
                // ours in the view
                double a = 1e300, b = -1e300, depth = 0;
                const int dAxis = 3 - V->uAxis - V->vAxis;
                for (const auto& p : ours) {
                    const double u = V->uSign * p[V->uAxis];
                    a = std::min(a, u), b = std::max(b, u), depth += p[dAxis];
                }
                depth /= ours.size();
                // the reference's top and bottom outline in that u range
                std::vector<ON_3dPoint> top, bottom;
                double dTop = 0, dBot = 0;
                int nT = 0;
                for (int i = 0; i < V->w; ++i) {
                    const double u = V->u0 + (i + 0.5) * V->px;
                    if (u < a || u > b) continue;
                    int jt = -1, jb = -1;
                    for (int j = 0; j < V->h; ++j)
                        if (V->refMask[size_t(j) * size_t(V->w) + size_t(i)]) {
                            if (jt < 0) jt = j;
                            jb = j;
                        }
                    if (jt < 0) continue;
                    const double vt = V->v1 - jt * V->px, vb = V->v1 - (jb + 1) * V->px;
                    auto to3 = [&](double vv) {
                        ON_3dPoint q(0, 0, 0);
                        q[V->uAxis] = V->uSign * u, q[V->vAxis] = V->vSign * vv, q[dAxis] = depth;
                        return q;
                    };
                    top.push_back(to3(vt)), bottom.push_back(to3(vb));
                    // ours' nearest point's v at this u
                    double best = 1e300, ov = 0;
                    for (const auto& p : ours) {
                        const double d = std::abs(V->uSign * p[V->uAxis] - u);
                        if (d < best) best = d, ov = V->vSign * p[V->vAxis];
                    }
                    dTop += std::abs(ov - vt), dBot += std::abs(ov - vb), ++nT;
                }
                const bool useTop = spec.refEdge == "top" || (spec.refEdge != "bottom" && dTop <= dBot);
                ref = useTop ? top : bottom;
                // the outline steps by pixels: smooth it a little (a 1 % window)
                if (ref.size() > 10) {
                    const int half = std::max(1, int(ref.size() / 100));
                    std::vector<ON_3dPoint> sm = ref;
                    for (size_t i = 0; i < ref.size(); ++i) {
                        ON_3dPoint s(0, 0, 0);
                        int c = 0;
                        for (int k = -half; k <= half; ++k) {
                            const int j = int(i) + k;
                            if (j < 0 || j >= int(ref.size())) continue;
                            s += ref[size_t(j)], ++c;
                        }
                        sm[i] = s / c;
                    }
                    ref = sm;
                }
                // ours flattened into the view's plane
                for (auto& p : ours) p[dAxis] = depth;
                normal = ON_3dVector(0, 0, 0);
                normal[dAxis] = 1;
                haveNormal = true;
                lc.refWhat = std::string("the reference's ") + (useTop ? "upper" : "lower") + " outline in the " + V->name + " view";
                (void)nT;
            }
        }
        if (ref.empty()) {
            if (!why.empty() && (spec.refId || !spec.refView.empty())) {
                lc.why = why;
                R.lines.push_back(lc);
                continue;
            }
            lc.ours = lineQuality(ours, closed);
            lc.ok = lc.ours.ok;
            lc.why = lc.ours.why;
            lc.refWhat = "none (line quality)";
            R.lines.push_back(lc);
            continue;
        }
        // card CAGE5: a named loop's chain: the one nearest the target (each side of a mirrored body has its own)
        if (!spec.oursLoop.empty() && spec.oursId && spec.oursPoints.empty())
            if (const Object* o = doc.find(spec.oursId)) {
                std::string w2;
                auto near = loopPoints(*o, spec.oursLoop, w2, &ref, flatView.empty() ? -1 : viewDepthAxis(flatView, lengthAxis));
                if (near.size() >= 3) ours = std::move(near);
            }
        LineCompare c;
        if (!flatView.empty()) {
            // a picture's line has no depth: compare in its view only
            const LineCompare::ViewOff v = flatCompare(ours, ref, flatView, lengthAxis);
            const int d = viewDepthAxis(flatView, lengthAxis);
            std::vector<ON_3dPoint> a = ours, b = ref;
            if (d >= 0) {
                for (auto& p : a) p[d] = 0;
                for (auto& p : b) p[d] = 0;
                normal = ON_3dVector(0, 0, 0), normal[d] = 1, haveNormal = true;
            }
            a = clipToSpan(a, b);
            c = compareLines(a, b, haveNormal ? &normal : nullptr);
            c.perView.push_back(v);
        } else {
            c = compareLines(ours, ref, haveNormal ? &normal : nullptr);
        }
        for (const auto& vn : spec.inViews)
            if (vn != flatView) c.perView.push_back(flatCompare(ours, ref, vn, lengthAxis));
        c.name = lc.name;
        c.refWhat = lc.refWhat;
        R.lines.push_back(c);
    }
}

}  // namespace dn

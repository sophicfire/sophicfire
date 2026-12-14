// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33B (docs/commands/ai_native_intents.md): the arithmetic of MCP's placement intents (see IntentPlace.h).
#include "core/IntentPlace.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <numeric>

namespace dn::intent {

std::vector<int> orderByCentre(const std::vector<Span>& spans)
{
    std::vector<int> order(spans.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return spans[size_t(a)].centre() < spans[size_t(b)].centre(); });
    return order;
}

std::vector<double> alignShifts(const std::vector<Span>& spans, Side side, std::optional<double> to)
{
    std::vector<double> out(spans.size(), 0.0);
    if (spans.empty()) return out;
    double lo = spans[0].min, hi = spans[0].max;
    for (const Span& s : spans) lo = std::min(lo, s.min), hi = std::max(hi, s.max);
    const double target = to ? *to : side == Side::Min ? lo : side == Side::Max ? hi : 0.5 * (lo + hi);
    for (size_t i = 0; i < spans.size(); ++i) {
        const double at = side == Side::Min ? spans[i].min : side == Side::Max ? spans[i].max : spans[i].centre();
        out[i] = target - at;
    }
    return out;
}

std::vector<double> distributeShifts(const std::vector<Span>& spans, Spread how, double value, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return std::vector<double>{};
    };
    if (spans.size() < 2) return fail("distribute needs at least two objects");
    if (how == Spread::Even && spans.size() < 3) return fail("distribute evenly needs at least three objects (the first and the last stay)");
    if (how == Spread::Step && !(value > 0)) return fail("step (centre to centre) must be more than 0");
    if (how == Spread::Gap && !(value >= 0)) return fail("spacing (the gap between neighbours) must not be negative");
    const std::vector<int> order = orderByCentre(spans);
    std::vector<double> out(spans.size(), 0.0);
    const Span& first = spans[size_t(order.front())];
    if (how == Spread::Step) {
        for (size_t k = 1; k < order.size(); ++k) {
            const Span& s = spans[size_t(order[k])];
            out[size_t(order[k])] = first.centre() + double(k) * value - s.centre();
        }
        return out;
    }
    double gap = value;
    if (how == Spread::Even) {
        const Span& last = spans[size_t(order.back())];
        double sizes = 0;
        for (size_t k = 1; k + 1 < order.size(); ++k) sizes += spans[size_t(order[k])].size();
        gap = (last.min - first.max - sizes) / double(order.size() - 1);
    }
    double at = first.max;
    const size_t end = how == Spread::Even ? order.size() - 1 : order.size();
    for (size_t k = 1; k < end; ++k) {
        const Span& s = spans[size_t(order[k])];
        out[size_t(order[k])] = at + gap - s.min;
        at += gap + s.size();
    }
    return out;
}

std::vector<double> respacePositions(const std::vector<double>& positions, double spacing, Keep keep)
{
    std::vector<int> order(positions.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return positions[size_t(a)] < positions[size_t(b)]; });
    std::vector<double> out(positions.size(), 0.0);
    if (positions.empty()) return out;
    const double n1 = double(positions.size() - 1);
    double start = positions[size_t(order.front())];
    if (keep == Keep::Last) start = positions[size_t(order.back())] - n1 * spacing;
    if (keep == Keep::Centre) {
        const double mid = 0.5 * (positions[size_t(order.front())] + positions[size_t(order.back())]);
        start = mid - 0.5 * n1 * spacing;
    }
    for (size_t k = 0; k < order.size(); ++k) out[size_t(order[k])] = start + double(k) * spacing;
    return out;
}

std::vector<int> respaceOrder(const std::vector<double>& positions, const std::vector<double>& moved)
{
    // A row that grows: the holes moving farthest (the outer ones) first, so each new place is free when it is drilled;
    // a row that shrinks: the ones moving least (next to the one that stays) first. Those that do not move come last.
    std::vector<int> order(positions.size());
    std::iota(order.begin(), order.end(), 0);
    if (positions.empty()) return order;
    const auto [lo, hi] = std::minmax_element(positions.begin(), positions.end());
    const auto [mlo, mhi] = std::minmax_element(moved.begin(), moved.end());
    const bool grows = (*mhi - *mlo) >= (*hi - *lo);
    auto dist = [&](int i) { return std::abs(moved[size_t(i)] - positions[size_t(i)]); };
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return grows ? dist(a) > dist(b) : dist(a) < dist(b); });
    std::stable_partition(order.begin(), order.end(), [&](int i) { return dist(i) > 1e-12; });
    return order;
}

bool rotationBetween(const ON_3dVector& fromIn, const ON_3dVector& toIn, ON_3dVector& axis, double& degrees, const ON_3dVector& hint)
{
    ON_3dVector from = fromIn, to = toIn;
    if (!from.Unitize() || !to.Unitize()) return false;
    ON_3dVector c = ON_CrossProduct(from, to);
    const double s = c.Length(), d = from * to;
    if (s > 1e-12) {
        c.Unitize();
        axis = c;
        degrees = std::atan2(s, d) * 180.0 / ON_PI;
        return true;
    }
    if (d > 0) {
        axis = ON_3dVector::ZAxis;
        degrees = 0;
        return true;
    }
    // A half turn: about an axis across `from`, across `hint` too when it can be.
    ON_3dVector a = hint.IsZero() ? ON_3dVector::ZeroVector : ON_CrossProduct(from, hint);
    if (a.Length() < 1e-9) {
        a = ON_CrossProduct(from, ON_3dVector::XAxis);
        if (a.Length() < 1e-6) a = ON_CrossProduct(from, ON_3dVector::YAxis);
    }
    // The axis itself must be across `from`: take a's part across it.
    a = a - (a * from) * from;
    if (!a.Unitize()) return false;
    axis = a;
    degrees = 180;
    return true;
}

double signedAngle(const ON_3dVector& aIn, const ON_3dVector& bIn, const ON_3dVector& nIn)
{
    ON_3dVector n = nIn;
    if (!n.Unitize()) return 0;
    ON_3dVector a = aIn - (aIn * n) * n, b = bIn - (bIn * n) * n;
    if (!a.Unitize() || !b.Unitize()) return 0;
    double deg = std::atan2(ON_CrossProduct(a, b) * n, a * b) * 180.0 / ON_PI;
    if (deg <= -180.0 + 1e-12) deg = 180.0;
    return deg;
}

double lineAngle(const ON_3dVector& a, const ON_3dVector& b, const ON_3dVector& n)
{
    double deg = signedAngle(a, b, n);
    if (deg > 90.0) deg -= 180.0;
    else if (deg <= -90.0) deg += 180.0;
    return deg;
}

ON_3dPoint mirrorPoint(const ON_3dPoint& p, const ON_3dPoint& origin, const ON_3dVector& normalIn)
{
    ON_3dVector n = normalIn;
    if (!n.Unitize()) return p;
    return p - 2.0 * ((p - origin) * n) * n;
}

ON_3dVector mirrorVector(const ON_3dVector& v, const ON_3dVector& normalIn)
{
    ON_3dVector n = normalIn;
    if (!n.Unitize()) return v;
    return v - 2.0 * (v * n) * n;
}

std::vector<ON_3dPoint> planePoints(const ON_3dPoint& origin, const ON_3dVector& normalIn, double size)
{
    ON_3dVector n = normalIn;
    n.Unitize();
    ON_3dVector u;
    u.PerpendicularTo(n);
    u.Unitize();
    const ON_3dVector v = ON_CrossProduct(n, u);
    const double s = size > 0 ? size : 1.0;
    return {origin, origin + s * u, origin + s * v};
}

std::vector<double> polarAngles(int count, double total)
{
    std::vector<double> out;
    if (count < 2) return out;
    const bool round = std::abs(std::abs(total) - 360.0) < 1e-9;
    const double step = round ? total / count : total / (count - 1);
    for (int k = 1; k < count; ++k) out.push_back(step * k);
    return out;
}

ON_3dPoint rotated(const ON_3dPoint& p, const ON_3dPoint& centre, const ON_3dVector& axis, double degrees)
{
    ON_Xform x;
    x.Rotation(degrees * ON_PI / 180.0, axis, centre);
    return x * p;
}

std::optional<ON_3dVector> axisWord(const std::string& wordIn)
{
    std::string w;
    for (char c : wordIn)
        if (!std::isspace(static_cast<unsigned char>(c))) w += char(std::tolower(static_cast<unsigned char>(c)));
    double sign = 1;
    if (!w.empty() && (w[0] == '-' || w[0] == '+')) {
        sign = w[0] == '-' ? -1 : 1;
        w.erase(0, 1);
    }
    if (w == "x") return ON_3dVector(sign, 0, 0);
    if (w == "y") return ON_3dVector(0, sign, 0);
    if (w == "z") return ON_3dVector(0, 0, sign);
    return std::nullopt;
}

int worldAxisOf(const ON_3dVector& vIn, double tol)
{
    ON_3dVector v = vIn;
    if (!v.Unitize()) return -1;
    for (int k = 0; k < 3; ++k)
        if (std::abs(std::abs(v[k]) - 1.0) <= tol) return k;
    return -1;
}

std::string numberText(double v)
{
    if (std::abs(v) < 5e-7) v = 0;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

std::string pointText(const ON_3dPoint& p) { return numberText(p.x) + "," + numberText(p.y) + "," + numberText(p.z); }

std::vector<std::string> placeOpsForQuery(const std::string& query)
{
    // Words that mean each op (whole words of the query, any case; a word ending in s or es counts as without).
    static const std::vector<std::pair<const char*, std::vector<const char*>>> words = {
        {"drop", {"drop", "ground", "fall", "land", "settle", "gravity"}},
        {"place", {"place", "put", "onto", "stand", "sit", "rest", "upon"}},
        {"gap", {"gap", "clearance", "apart"}},
        {"align", {"align", "flush", "lineup"}},
        {"distribute", {"distribute", "spread", "evenly", "spacing"}},
        {"pattern", {"pattern", "repeat", "copies", "circular", "polar"}},
        {"respace", {"respace", "pitch"}},
        {"mirror", {"mirror", "symmetric", "reflect"}},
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

}  // namespace dn::intent

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N: graph mapper curves, gradients, value lists, data dam and timeline (SpecialInputs.h).
#include "core/nodes/SpecialInputs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Tr.h"

namespace dn::nodes::special {

namespace {
constexpr double kPi = 3.14159265358979323846;
double clamp01(double v) { return std::min(1.0, std::max(0.0, v)); }

// The cubic Bezier from (0, y0) through handles (x1, y1), (x2, y2) to (1, y3): y where its x is `x` (x is kept
// increasing by clamping the handles' x to 0..1, so one t answers).
double bezierY(const std::vector<double>& p, double x)
{
    const double x1 = clamp01(p[1]), x2 = clamp01(p[3]);
    auto bx = [&](double t) { const double u = 1 - t; return 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t; };
    double lo = 0, hi = 1;
    for (int i = 0; i < 60; ++i) {
        const double m = (lo + hi) / 2;
        (bx(m) < x ? lo : hi) = m;
    }
    const double t = (lo + hi) / 2, u = 1 - t;
    return u * u * u * p[0] + 3 * u * u * t * p[2] + 3 * u * t * t * p[4] + t * t * t * p[5];
}

// Card NODEGAP2 (1-5, gap 15): a "free" graph is drawn through points a person places (x0, y0, x1, y1 ...): a smooth
// curve through them that does not swing past them between two (a monotone cubic: Fritsch and Carlson's slopes).
constexpr size_t kFreeMost = 32;
std::vector<std::pair<double, double>> freePoints(const std::vector<double>& p)
{
    std::vector<std::pair<double, double>> pts;
    for (size_t i = 0; i + 1 < p.size() && pts.size() < kFreeMost; i += 2) pts.push_back({clamp01(p[i]), p[i + 1]});
    std::stable_sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return pts;
}

double freeY(const std::vector<double>& p, double x)
{
    const auto pts = freePoints(p);
    if (pts.empty()) return x;
    if (pts.size() == 1 || x <= pts.front().first) return pts.front().second;
    if (x >= pts.back().first) return pts.back().second;
    const size_t n = pts.size();
    std::vector<double> h(n - 1), d(n - 1), m(n, 0.0);
    for (size_t i = 0; i + 1 < n; ++i) {
        h[i] = pts[i + 1].first - pts[i].first;
        d[i] = h[i] > 1e-12 ? (pts[i + 1].second - pts[i].second) / h[i] : 0.0;
    }
    m[0] = d[0], m[n - 1] = d[n - 2];
    for (size_t i = 1; i + 1 < n; ++i) m[i] = d[i - 1] * d[i] <= 0 ? 0.0 : (d[i - 1] + d[i]) / 2;
    for (size_t i = 0; i + 1 < n; ++i) {
        if (d[i] == 0) {
            m[i] = m[i + 1] = 0;
            continue;
        }
        const double a = m[i] / d[i], b = m[i + 1] / d[i], s = a * a + b * b;
        if (s > 9) {
            const double t = 3 / std::sqrt(s);
            m[i] = t * a * d[i], m[i + 1] = t * b * d[i];
        }
    }
    size_t k = 0;
    while (k + 2 < n && x > pts[k + 1].first) ++k;
    if (h[k] <= 1e-12) return pts[k + 1].second;
    const double t = (x - pts[k].first) / h[k], t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * pts[k].second + (t3 - 2 * t2 + t) * h[k] * m[k] + (-2 * t3 + 3 * t2) * pts[k + 1].second +
           (t3 - t2) * h[k] * m[k + 1];
}
}  // namespace

const std::vector<std::string>& graphTypes()
{
    static const std::vector<std::string> t = {"linear", "bezier", "sine", "parabola", "gaussian", "power", "sigmoid", "sqrt", "conic", "free"};
    return t;
}

std::vector<double> graphDefaults(const std::string& type)
{
    if (type == "linear") return {0, 1};
    if (type == "bezier") return {0, 0.4, 0, 0.6, 1, 1};
    if (type == "free") return {0, 0, 0.3, 0.55, 0.65, 0.35, 1, 1};
    if (type == "sine") return {0.5, 1, 0, 0.5};
    if (type == "parabola") return {0.5, 1, 4};
    if (type == "gaussian") return {0.5, 0.15, 1};
    if (type == "power") return {2};
    if (type == "sigmoid") return {0.5, 10};
    return {};
}

double graphValue(const std::string& type, const std::vector<double>& in, double x)
{
    std::vector<double> p = in;
    const auto d = graphDefaults(type);
    if (p.size() < d.size()) p.insert(p.end(), d.begin() + long(p.size()), d.end());
    if (type == "linear") return p[0] + (p[1] - p[0]) * x;
    if (type == "bezier") return bezierY(p, clamp01(x));
    if (type == "free") return freeY(in.size() >= 4 ? in : p, clamp01(x));
    if (type == "sine") return p[3] + p[0] * std::sin(2 * kPi * (p[1] * x + p[2]));
    if (type == "parabola") return p[1] - p[2] * (x - p[0]) * (x - p[0]);
    if (type == "gaussian") {
        const double s = std::max(1e-6, std::abs(p[1]));
        return p[2] * std::exp(-(x - p[0]) * (x - p[0]) / (2 * s * s));
    }
    if (type == "power") return x <= 0 ? 0 : std::pow(x, p[0]);
    if (type == "sigmoid") return 1 / (1 + std::exp(-p[1] * (x - p[0])));
    if (type == "sqrt") return x <= 0 ? 0 : std::sqrt(x);
    if (type == "conic") return std::sqrt(std::max(0.0, 1 - (1 - x) * (1 - x)));
    return x;
}

std::vector<std::pair<double, double>> graphHandles(const std::string& type, const std::vector<double>& in)
{
    std::vector<double> p = in;
    const auto d = graphDefaults(type);
    if (p.size() < d.size()) p.insert(p.end(), d.begin() + long(p.size()), d.end());
    if (type == "linear") return {{0, p[0]}, {1, p[1]}};
    if (type == "bezier") return {{0, p[0]}, {p[1], p[2]}, {p[3], p[4]}, {1, p[5]}};
    if (type == "free") {
        std::vector<std::pair<double, double>> h;
        for (size_t i = 0; i + 1 < in.size() && h.size() < kFreeMost; i += 2) h.push_back({clamp01(in[i]), in[i + 1]});
        return h.empty() ? freePoints(p) : h;  // in the order given (a handle keeps its number while dragged)
    }
    if (type == "sine") {
        const double f = std::max(1e-6, p[1]);
        double x0 = -p[2] / f;  // a zero crossing going up
        x0 -= std::floor(x0 * f) / f;
        return {{x0, p[3]}, {x0 + 0.25 / f, p[3] + p[0]}};
    }
    if (type == "parabola") return {{p[0], p[1]}, {p[0] + 0.25, p[1] - p[2] * 0.0625}};
    if (type == "gaussian") return {{p[0], p[2]}, {p[0] + p[1], p[2] * std::exp(-0.5)}};
    if (type == "power") return {{0.5, std::pow(0.5, p[0])}};
    if (type == "sigmoid") return {{p[0], 0.5}, {p[0] + 0.1, 1 / (1 + std::exp(-p[1] * 0.1))}};
    return {};
}

// The names MCP answers with (English, like the type names): not shown in the window.
std::vector<std::string> graphParamNames(const std::string& type)
{
    if (type == "linear") return {"y at 0", "y at 1"};  // i18n: not shown
    if (type == "bezier") return {"y0", "x1", "y1", "x2", "y2", "y3"};  // i18n: not shown
    if (type == "sine") return {"amplitude", "frequency", "phase", "offset"};  // i18n: not shown
    if (type == "parabola") return {"vertex x", "vertex y", "steepness"};  // i18n: not shown
    if (type == "gaussian") return {"centre", "width", "height"};  // i18n: not shown
    if (type == "power") return {"exponent"};  // i18n: not shown
    if (type == "sigmoid") return {"centre", "steepness"};  // i18n: not shown
    if (type == "free") return {"x0", "y0", "x1", "y1", "..."};  // i18n: not shown
    return {};
}

bool graphFromPoints(const std::string& type, std::vector<double> params, const std::string& points, std::vector<double>& out, std::string& why)
{
    if (std::find(graphTypes().begin(), graphTypes().end(), type) == graphTypes().end()) {
        why = tr("Unknown graph type: %1", type);
        return false;
    }
    const auto handles = graphHandles(type, params);
    if (handles.empty()) {
        why = tr("A %1 graph has no control points (it has no parameters).", type);
        return false;
    }
    std::vector<std::pair<double, double>> pts;
    std::string part;
    auto take = [&]() {
        if (part.find_first_not_of(" \t") == std::string::npos) return true;
        double x = 0, y = 0;
        char comma = 0;
        std::istringstream in(part);
        if (!(in >> x >> comma >> y) || comma != ',') {
            why = tr("A control point is written x,y (0..1 each way): \"%1\"", part);
            return false;
        }
        pts.push_back({x, y});
        part.clear();
        return true;
    };
    for (char c : points) {
        if (c == ';') {
            if (!take()) return false;
            part.clear();
        } else part += c;
    }
    if (!take()) return false;
    if (type == "free") {  // card NODEGAP2: the points given are the curve's points, however many (2 to 32)
        if (pts.size() < 2 || pts.size() > kFreeMost) {
            why = tr("A free graph goes through 2 to %1 points, given as x,y;x,y.", (long long)kFreeMost);
            return false;
        }
        out.clear();
        for (const auto& q : pts) out.push_back(clamp01(q.first)), out.push_back(q.second);
        return true;
    }
    if (pts.empty() || pts.size() > handles.size()) {
        why = tr("A %1 graph has %2 control points; give 1 to %2 as x,y;x,y.", type, (long long)handles.size());
        return false;
    }
    for (size_t i = 0; i < pts.size(); ++i) params = dragGraphHandle(type, params, int(i), pts[i].first, pts[i].second);
    out = params;
    return true;
}

std::vector<double> dragGraphHandle(const std::string& type, std::vector<double> p, int i, double x, double y)
{
    const auto d = graphDefaults(type);
    if (p.size() < d.size()) p.insert(p.end(), d.begin() + long(p.size()), d.end());
    x = clamp01(x);
    if (type == "free") {
        if (i >= 0 && size_t(2 * i + 1) < p.size()) p[size_t(2 * i)] = x, p[size_t(2 * i + 1)] = y;
        return p;
    }
    if (type == "linear") p[size_t(i == 0 ? 0 : 1)] = y;
    else if (type == "bezier") {
        if (i == 0) p[0] = y;
        else if (i == 1) p[1] = x, p[2] = y;
        else if (i == 2) p[3] = x, p[4] = y;
        else p[5] = y;
    } else if (type == "sine") {
        const auto h = graphHandles(type, p);
        if (i == 0) {
            p[3] = y;
            p[2] = -x * p[1];
        } else {
            const double quarter = std::max(0.01, x - h[0].first);
            p[1] = 0.25 / quarter;
            p[2] = -h[0].first * p[1];
            p[0] = y - p[3];
        }
    } else if (type == "parabola") {
        if (i == 0) p[0] = x, p[1] = y;
        else p[2] = (p[1] - y) / 0.0625;
    } else if (type == "gaussian") {
        if (i == 0) p[0] = x, p[2] = y;
        else p[1] = std::max(0.01, std::abs(x - p[0]));
    } else if (type == "power") {
        const double yy = std::min(0.999, std::max(0.001, y));
        p[0] = std::log(yy) / std::log(0.5);
    } else if (type == "sigmoid") {
        if (i == 0) p[0] = x;
        else {
            const double yy = std::min(0.999, std::max(0.501, y));
            p[1] = -std::log(1 / yy - 1) / 0.1;
        }
    }
    return p;
}

std::vector<double> addGraphPoint(std::vector<double> p, double x, double y)
{
    if (p.size() / 2 >= kFreeMost) return p;
    p.resize(p.size() / 2 * 2);
    p.push_back(clamp01(x));
    p.push_back(y);
    return p;
}

std::vector<double> removeGraphPoint(std::vector<double> p, int i)
{
    if (p.size() / 2 <= 2 || i < 0 || size_t(2 * i + 1) >= p.size()) return p;
    p.erase(p.begin() + 2 * i, p.begin() + 2 * i + 2);
    return p;
}

std::vector<double> readParams(const std::string& type, const std::string& text)
{
    if (type == "free") {  // card NODEGAP2: as many points as were placed
        std::vector<double> p;
        std::stringstream ss(text);
        std::string part;
        while (std::getline(ss, part, ',') && p.size() < 2 * kFreeMost) {
            char* end = nullptr;
            const double v = std::strtod(part.c_str(), &end);
            if (end != part.c_str() && std::isfinite(v)) p.push_back(v);
        }
        p.resize(p.size() / 2 * 2);
        return p.size() >= 4 ? p : graphDefaults(type);
    }
    std::vector<double> p = graphDefaults(type);
    std::stringstream ss(text);
    std::string part;
    for (size_t i = 0; std::getline(ss, part, ',') && i < p.size(); ++i) {
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if (end != part.c_str() && std::isfinite(v)) p[i] = v;
    }
    return p;
}

std::string paramsText(const std::vector<double>& p)
{
    std::string s;
    for (double v : p) {
        char b[48];
        std::snprintf(b, sizeof b, "%.6g", v);
        s += (s.empty() ? "" : ",") + std::string(b);
    }
    return s;
}

// ---- gradient

std::vector<Stop> readStops(const std::string& text)
{
    std::vector<Stop> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ';')) {
        const size_t c = part.find(':');
        if (c == std::string::npos) continue;
        const double t = std::strtod(part.substr(0, c).c_str(), nullptr);
        std::string h = part.substr(c + 1);
        while (!h.empty() && h[0] == ' ') h.erase(0, 1);
        if (h.size() != 7 || h[0] != '#') continue;
        out.push_back({clamp01(t), unsigned(std::strtoul(h.c_str() + 1, nullptr, 16))});
    }
    std::stable_sort(out.begin(), out.end(), [](const Stop& a, const Stop& b) { return a.t < b.t; });
    if (out.empty()) out = {{0, 0xff0000}, {0.5, 0xffff00}, {1, 0x00b000}};
    return out;
}

std::string stopsText(const std::vector<Stop>& stops)
{
    std::string s;
    for (const Stop& st : stops) {
        char b[48];
        std::snprintf(b, sizeof b, "%.4g:#%06x", st.t, st.rgb & 0xffffffu);
        s += (s.empty() ? "" : ";") + std::string(b);
    }
    return s;
}

const std::vector<std::pair<std::string, std::string>>& gradientPresets()
{
    static const std::vector<std::pair<std::string, std::string>> p = {
        {"Traffic", "0:#e02020;0.5:#f0d020;1:#20a040"},
        {"Heat", "0:#1020a0;0.33:#20c0e0;0.66:#f0e020;1:#e02010"},
        {"Greys", "0:#000000;1:#ffffff"},
        {"Ocean", "0:#06204a;0.5:#1a7ab8;1:#c8f0ff"},
        {"Earth", "0:#2a5a1a;0.4:#a8a050;0.75:#8a5a2a;1:#f4f4f4"},
        {"Spectrum", "0:#ff0000;0.2:#ffff00;0.4:#00ff00;0.6:#00ffff;0.8:#0000ff;1:#ff00ff"},
    };
    return p;
}

unsigned gradientAt(const std::vector<Stop>& stops, double t)
{
    if (stops.empty()) return 0;
    if (t <= stops.front().t) return stops.front().rgb;
    if (t >= stops.back().t) return stops.back().rgb;
    for (size_t i = 1; i < stops.size(); ++i)
        if (t <= stops[i].t) {
            const Stop &a = stops[i - 1], &b = stops[i];
            const double f = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0;
            auto ch = [&](int shift) {
                const double x = double((a.rgb >> shift) & 255), y = double((b.rgb >> shift) & 255);
                return unsigned(std::lround(x + (y - x) * f)) & 255u;
            };
            return (ch(16) << 16) | (ch(8) << 8) | ch(0);
        }
    return stops.back().rgb;
}

// ---- value list

std::vector<ListItem> readListItems(const std::string& text)
{
    std::vector<ListItem> out;
    std::stringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) out.push_back({line, line});
        else out.push_back({line.substr(0, eq), line.substr(eq + 1)});
    }
    return out;
}

std::vector<int> readSelection(const std::string& text, size_t count)
{
    std::vector<int> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ','))
        if (!part.empty()) {
            const long v = std::strtol(part.c_str(), nullptr, 10);
            if (v >= 0 && size_t(v) < count && std::find(out.begin(), out.end(), int(v)) == out.end()) out.push_back(int(v));
        }
    std::sort(out.begin(), out.end());
    if (out.empty() && count > 0) out.push_back(0);
    return out;
}

// ---- data dam

namespace {
std::mutex& damMutex()
{
    static std::mutex m;
    return m;
}
std::map<std::string, DamStore>& dams()
{
    static std::map<std::string, DamStore> d;
    return d;
}
}  // namespace

DamStore damGet(const std::string& key)
{
    std::lock_guard<std::mutex> lock(damMutex());
    const auto it = dams().find(key);
    return it == dams().end() ? DamStore{} : it->second;
}

void damPut(const std::string& key, const DamStore& s)
{
    std::lock_guard<std::mutex> lock(damMutex());
    dams()[key] = s;
}

// ---- timeline

std::vector<std::pair<double, double>> readKeys(const std::string& text)
{
    std::vector<std::pair<double, double>> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ';')) {
        const size_t c = part.find(':');
        if (c == std::string::npos) continue;
        out.emplace_back(clamp01(std::strtod(part.substr(0, c).c_str(), nullptr)), std::strtod(part.substr(c + 1).c_str(), nullptr));
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

double keysAt(const std::vector<std::pair<double, double>>& keys, double t)
{
    if (keys.empty()) return 0;
    if (t <= keys.front().first) return keys.front().second;
    if (t >= keys.back().first) return keys.back().second;
    for (size_t i = 1; i < keys.size(); ++i)
        if (t <= keys[i].first) {
            const auto &a = keys[i - 1], &b = keys[i];
            const double f = b.first > a.first ? (t - a.first) / (b.first - a.first) : 0;
            return a.second + (b.second - a.second) * f;
        }
    return keys.back().second;
}

}  // namespace dn::nodes::special

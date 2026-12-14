// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointInput.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace dn {

namespace {

std::string strip(const std::string& s)
{
    std::string out;
    for (char c : s)
        if (!std::isspace(static_cast<unsigned char>(c))) out += c;
    return out;
}

std::optional<double> number(const std::string& s)
{
    if (s.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end != s.c_str() + s.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<std::vector<double>> numbers(const std::string& s, char sep)
{
    std::vector<double> out;
    size_t start = 0;
    while (true) {
        const size_t pos = s.find(sep, start);
        auto v = number(s.substr(start, pos == std::string::npos ? std::string::npos : pos - start));
        if (!v) return std::nullopt;
        out.push_back(*v);
        if (pos == std::string::npos) break;
        start = pos + 1;
    }
    return out;
}

}  // namespace

ON_3dPoint squarePoint(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane)
{
    const ON_3dVector d = p - base;
    const double dx = d * cplane.xaxis, dy = d * cplane.yaxis;
    const double s = 0.5 * (std::abs(dx) + std::abs(dy));
    return base + (dx < 0 ? -s : s) * cplane.xaxis + (dy < 0 ? -s : s) * cplane.yaxis;
}

ON_3dPoint orthoPoint(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane)
{
    const ON_3dVector d = p - base;
    const double x = d * cplane.xaxis, y = d * cplane.yaxis;
    return std::abs(x) >= std::abs(y) ? base + x * cplane.xaxis : base + y * cplane.yaxis;
}

std::optional<double> parseNumber(const std::string& text)
{
    return number(strip(text));
}

std::optional<ON_3dPoint> parsePoint(const std::string& text, const ON_Plane& cplane,
                                     const std::optional<ON_3dPoint>& last)
{
    std::string s = strip(text);
    if (s.empty()) return std::nullopt;

    bool relative = false;
    if (s[0] == 'r' || s[0] == 'R' || s[0] == '@') {
        relative = true;
        s.erase(0, 1);
    }

    // Polar: distance<angle, measured in the construction plane from its x axis.
    if (const size_t lt = s.find('<'); lt != std::string::npos) {
        auto d = number(s.substr(0, lt));
        auto a = number(s.substr(lt + 1));
        if (!d || !a) return std::nullopt;
        const double rad = *a * ON_PI / 180.0;
        const ON_3dVector offset = *d * (std::cos(rad) * cplane.xaxis + std::sin(rad) * cplane.yaxis);
        if (relative && !last) return std::nullopt;
        const ON_3dPoint base = last ? *last : cplane.origin;
        return base + offset;
    }

    auto v = numbers(s, ',');
    if (!v || v->size() < 2 || v->size() > 3) return std::nullopt;
    const double x = (*v)[0], y = (*v)[1], z = v->size() == 3 ? (*v)[2] : 0.0;
    const ON_3dVector local = x * cplane.xaxis + y * cplane.yaxis + z * cplane.zaxis;
    if (relative) {
        if (!last) return std::nullopt;
        return *last + local;
    }
    return cplane.origin + local;
}

}  // namespace dn

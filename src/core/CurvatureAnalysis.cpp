// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurvatureAnalysis.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>

namespace dn {

const char* curvatureStyleName(CurvatureStyle s)
{
    switch (s) {
    case CurvatureStyle::Gaussian: return "Gaussian";
    case CurvatureStyle::Mean: return "Mean";
    case CurvatureStyle::MinRadius: return "MinRadius";
    case CurvatureStyle::MaxRadius: return "MaxRadius";
    }
    return "";
}

namespace {
using CurvatureCache = std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const CurvatureMesh>>>;
std::pair<std::mutex, CurvatureCache>& curvatureCache()
{
    static std::pair<std::mutex, CurvatureCache> c;
    return c;
}
}  // namespace

size_t clearCurvatureMeshes()
{
    auto& [m, cache] = curvatureCache();
    std::lock_guard<std::mutex> lock(m);
    size_t bytes = 0;
    for (const auto& [k, v] : cache)
        if (v.second) bytes += (v.second->mesh ? meshBytes(*v.second->mesh) : 0) + 2 * v.second->k1.size() * sizeof(double);
    cache.clear();
    return bytes;
}

std::shared_ptr<const CurvatureMesh> cachedCurvatureMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b) return nullptr;
    auto& [m, cache] = curvatureCache();
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    // The same fineness as the zebra stripes' mesh, which the colours need for the same reason.
    MeshSettings set = displaySettings(*b);
    set.maxAngle = 5;
    std::vector<MeshSource> sources;
    const ON_Mesh made = closedMesh(*b, set, nullptr, &sources);
    auto out = std::make_shared<CurvatureMesh>();
    out->mesh = std::make_shared<const DisplayMesh>(displayOf(made));
    const size_t n = out->mesh->vertices.size();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    out->k1.assign(n, nan);
    out->k2.assign(n, nan);
    for (size_t i = 0; i < n && i < sources.size(); ++i) {
        const ON_BrepFace& f = b->m_F[sources[i].face];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        ON_3dPoint p;
        ON_3dVector Su, Sv, Suu, Suv, Svv;
        if (!s->Ev2Der(sources[i].uv.x, sources[i].uv.y, p, Su, Sv, Suu, Suv, Svv)) continue;
        ON_3dVector normal = ON_CrossProduct(Su, Sv);
        if (!normal.Unitize()) continue;
        if (f.m_bRev) normal = -normal;
        double gauss = 0, mean = 0, k1 = 0, k2 = 0;
        ON_3dVector K1, K2;
        if (!ON_EvPrincipalCurvatures(Su, Sv, Suu, Suv, Svv, normal, &gauss, &mean, &k1, &k2, K1, K2)) continue;
        out->k1[i] = k1;
        out->k2[i] = k2;
    }
    cache[g.get()] = {g, out};
    return out;
}

double curvatureValue(CurvatureStyle s, double k1, double k2)
{
    const double inf = std::numeric_limits<double>::infinity();
    switch (s) {
    case CurvatureStyle::Gaussian: return k1 * k2;
    case CurvatureStyle::Mean: return 0.5 * (k1 + k2);
    case CurvatureStyle::MinRadius: {
        const double k = std::max(std::abs(k1), std::abs(k2));
        return k > 0 ? 1 / k : inf;
    }
    case CurvatureStyle::MaxRadius: {
        const double k = std::min(std::abs(k1), std::abs(k2));
        return k > 0 ? 1 / k : inf;
    }
    }
    return 0;
}

bool autoCurvatureRange(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, CurvatureStyle s, double& lo, double& hi)
{
    // Each vertex counts by the area around it: the mesh is finer where the surface bends, and counting vertices would
    // let one tight spot fill the 2% that is left out.
    std::vector<std::pair<double, double>> values;  // value, area
    double total = 0;
    for (const auto& g : objects) {
        const auto c = cachedCurvatureMesh(g);
        if (!c) continue;
        const DisplayMesh& m = *c->mesh;
        std::vector<double> area(m.vertices.size(), 0.0);
        for (const auto& f : m.faces) {
            const int corners = f[2] == f[3] ? 3 : 4;
            const ON_3dPoint &a = m.vertices[size_t(f[0])], &b = m.vertices[size_t(f[1])], &cc = m.vertices[size_t(f[2])], &d = m.vertices[size_t(f[3])];
            double fa = 0.5 * ON_CrossProduct(b - a, cc - a).Length();
            if (corners == 4) fa += 0.5 * ON_CrossProduct(cc - a, d - a).Length();
            for (int k = 0; k < corners; ++k) area[size_t(f[size_t(k)])] += fa / corners;
        }
        for (size_t i = 0; i < c->k1.size(); ++i) {
            const double v = curvatureValue(s, c->k1[i], c->k2[i]);
            if (std::isfinite(v) && area[i] > 0) {
                values.push_back({v, area[i]});
                total += area[i];
            }
        }
    }
    if (values.empty() || total <= 0) return false;
    std::sort(values.begin(), values.end());
    auto at = [&](double share) {
        double sum = 0;
        for (const auto& [v, w] : values) {
            sum += w;
            if (sum >= share * total) return v;
        }
        return values.back().first;
    };
    lo = at(0.02);
    hi = at(0.98);
    if (s == CurvatureStyle::Gaussian || s == CurvatureStyle::Mean) {
        const double m = std::max(std::abs(lo), std::abs(hi));
        lo = -m;
        hi = m;
    }
    if (hi - lo <= 1e-12 * std::max(1.0, std::abs(hi))) {
        const double pad = std::max(1e-6, 0.1 * std::abs(hi));
        lo -= pad;
        hi += pad;
    }
    return true;
}

double curvatureShade(CurvatureStyle s, double value, double lo, double hi)
{
    const bool radius = s == CurvatureStyle::MinRadius || s == CurvatureStyle::MaxRadius;
    double t;
    if (std::isinf(value)) t = value > 0 ? 1 : 0;
    else t = hi > lo ? (value - lo) / (hi - lo) : 0.5;
    t = std::clamp(t, 0.0, 1.0);
    return radius ? 1 - t : t;
}

void curvatureColour(double t, float rgb[3])
{
    // Round the colour wheel from blue through cyan, green and yellow to red, all bright.
    const double h = (1 - std::clamp(t, 0.0, 1.0)) * 240.0 / 60.0;  // 4 blue .. 0 red
    const double x = 1 - std::abs(std::fmod(h, 2.0) - 1);
    double r = 0, g = 0, b = 0;
    if (h < 1) r = 1, g = x;
    else if (h < 2) r = x, g = 1;
    else if (h < 3) g = 1, b = x;
    else b = 1, g = x;
    rgb[0] = float(r), rgb[1] = float(g), rgb[2] = float(b);
}

}  // namespace dn

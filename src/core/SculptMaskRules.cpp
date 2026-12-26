// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SCULPT-AI-G (docs/commands/sculpt_ai.md, section 9): masks made by rule and the mask's own operations. See
// SculptMaskRules.h.
#include "core/SculptMaskRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>

#include "core/Polygroups.h"

namespace dn {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

inline int cornersOf(const std::array<int, 4>& f) { return f[3] < 0 ? 3 : 4; }
inline bool alive(const std::array<int, 4>& f) { return f[0] >= 0; }

double faceArea(const SculptNet& net, const std::array<int, 4>& f)
{
    const ON_3dPoint& a = net.S[size_t(f[0])];
    const ON_3dPoint& b = net.S[size_t(f[1])];
    const ON_3dPoint& c = net.S[size_t(f[2])];
    double area = 0.5 * ON_CrossProduct(b - a, c - a).Length();
    if (f[3] >= 0) area += 0.5 * ON_CrossProduct(c - a, net.S[size_t(f[3])] - a).Length();
    return area;
}

// Each point's value from how far inside it lies (`f` > 0: inside): 0 or 1 away from the border; at the border the
// share of the point's own patch of the surface (half way to each neighbour) that is inside. The patch reaches half an
// edge towards the border, and along that edge `f` changes by about the largest difference to a neighbour: so the share
// is a half plus f over that difference. (Measured on a ball: the area of a part by its facing is right to under 1% on
// a mesh of 12 x 16 faces; taking the mean over all the neighbours instead was 20% short there.)
std::vector<float> coverage(const SculptNet& net, const std::vector<double>& f)
{
    const size_t np = net.P.size();
    std::vector<float> out(np, 0.f);
    for (size_t i = 0; i < np; ++i) {
        const double fi = f[i];
        if (!std::isfinite(fi)) {
            out[i] = fi > 0 ? 1.f : 0.f;
            continue;
        }
        double most = 0;
        for (int k = net.ringStart[i]; k < net.ringEnd[i]; ++k) {
            const double fj = f[size_t(net.ring[size_t(k)])];
            if (std::isfinite(fj)) most = std::max(most, std::abs(fj - fi));
        }
        out[i] = most > 0 ? float(std::clamp(0.5 + fi / most, 0.0, 1.0)) : fi > 0 ? 1.f : 0.f;
    }
    return out;
}

// The curvatures at a point from a paraboloid fitted to the points round it (its neighbours and theirs), in the frame
// of its normal. Positive bulges out. False when there are too few points round it.
bool curvatureAt(const SculptNet& net, size_t i, std::vector<int>& scratch, double& k1, double& k2)
{
    scratch.clear();
    for (int k = net.ringStart[i]; k < net.ringEnd[i]; ++k) scratch.push_back(net.ring[size_t(k)]);
    const size_t first = scratch.size();
    for (size_t r = 0; r < first; ++r) {
        const size_t j = size_t(scratch[r]);
        for (int k = net.ringStart[j]; k < net.ringEnd[j]; ++k) scratch.push_back(net.ring[size_t(k)]);
    }
    std::sort(scratch.begin(), scratch.end());
    scratch.erase(std::unique(scratch.begin(), scratch.end()), scratch.end());
    scratch.erase(std::remove(scratch.begin(), scratch.end(), int(i)), scratch.end());
    if (scratch.size() < 3) return false;
    const ON_3dVector n = net.N[i];
    ON_3dVector u;
    u.PerpendicularTo(n);
    if (!u.Unitize()) return false;
    const ON_3dVector v = ON_CrossProduct(n, u);
    const ON_3dPoint& o = net.S[i];
    // z = a x^2 + b x y + c y^2 (+ d x + e y when there are points enough: it takes up a normal that is a little off).
    const int m = scratch.size() >= 6 ? 5 : 3;
    double A[5][6] = {};
    for (int j : scratch) {
        const ON_3dVector w = net.S[size_t(j)] - o;
        const double x = w * u, y = w * v, z = w * n;
        const double row[5] = {x * x, x * y, y * y, x, y};
        for (int r = 0; r < m; ++r) {
            for (int c = 0; c < m; ++c) A[r][c] += row[r] * row[c];
            A[r][5] += row[r] * z;
        }
    }
    // Gauss with pivoting.
    for (int c = 0; c < m; ++c) {
        int p = c;
        for (int r = c + 1; r < m; ++r)
            if (std::abs(A[r][c]) > std::abs(A[p][c])) p = r;
        if (std::abs(A[p][c]) < 1e-300) return false;
        if (p != c) std::swap(A[p], A[c]);
        for (int r = 0; r < m; ++r) {
            if (r == c) continue;
            const double q = A[r][c] / A[c][c];
            if (q == 0) continue;
            for (int k = c; k < m; ++k) A[r][k] -= q * A[c][k];
            A[r][5] -= q * A[c][5];
        }
    }
    double s[5] = {};
    for (int r = 0; r < m; ++r) s[r] = A[r][5] / A[r][r];
    const double a = s[0], b = s[1], c = s[2], d = s[3], e = s[4];
    const double w = std::sqrt(1 + d * d + e * e);
    const double E = 1 + d * d, F = d * e, G = 1 + e * e, L = 2 * a / w, M = b / w, N = 2 * c / w;
    const double det = E * G - F * F;
    const double gauss = (L * N - M * M) / det, mean = (E * N - 2 * F * M + G * L) / (2 * det);
    const double root = std::sqrt(std::max(0.0, mean * mean - gauss));
    // The graph bends down where the surface bulges out: the signs turned.
    k1 = -(mean - root), k2 = -(mean + root);
    return std::isfinite(k1) && std::isfinite(k2);
}

double toSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double len2 = ab * ab;
    const double t = len2 > 0 ? std::clamp(((p - a) * ab) / len2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

// Each point's distance, across the net, to the mask's border (where its value crosses a half): negative inside the
// mask. The border is the line across each face between the places on its edges where the value crosses; a point's
// distance is to the nearest piece of that line, the pieces handed on from neighbour to neighbour. False: no border
// (all masked or nothing).
bool borderDistance(const MaskSurface& s, const std::vector<float>& mask, std::vector<double>& phi)
{
    const SculptNet& net = s.net;
    const size_t np = net.P.size();
    struct Segment {
        ON_3dPoint a, b;
    };
    std::vector<Segment> segments;
    phi.assign(np, kInf);
    using Entry = std::pair<double, std::pair<int, int>>;  // distance, (point, segment)
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    auto triangle = [&](int i0, int i1, int i2) {
        const int id[3] = {i0, i1, i2};
        double m[3];
        for (int k = 0; k < 3; ++k) m[k] = double(mask[size_t(id[k])]) - 0.5;
        ON_3dPoint cross[3];
        int n = 0;
        for (int k = 0; k < 3 && n < 2; ++k) {
            const int j = (k + 1) % 3;
            if ((m[k] >= 0) == (m[j] >= 0)) continue;
            // Where the border crosses this edge, as a part of it from k: a point at the border holds the share of
            // its patch that is inside (coverage above), so with the other end whole (0 or 1) the border lies that
            // share of an edge from it; otherwise (a ramp: both ends between) where the values pass a half.
            const double inner = m[k] >= 0 ? m[k] + 0.5 : m[j] + 0.5, outer = m[k] >= 0 ? m[j] + 0.5 : m[k] + 0.5;  // the values, 0..1
            double fromInner = 0.5;
            if (outer <= 0 && inner < 1) fromInner = inner - 0.5;
            else if (inner >= 1 && outer > 0) fromInner = 0.5 + outer;
            else if (inner > outer) fromInner = (inner - 0.5) / (inner - outer);
            const double t = m[k] >= 0 ? fromInner : 1.0 - fromInner;
            cross[n++] = net.S[size_t(id[k])] + t * (net.S[size_t(id[j])] - net.S[size_t(id[k])]);
        }
        if (n < 2) return;
        const int seg = int(segments.size());
        segments.push_back({cross[0], cross[1]});
        for (int k = 0; k < 3; ++k) {
            const double d = toSegment(net.S[size_t(id[k])], cross[0], cross[1]);
            if (d < phi[size_t(id[k])]) phi[size_t(id[k])] = d, queue.push({d, {id[k], seg}});
        }
    };
    for (const auto& f : net.faces) {
        if (!alive(f)) continue;
        triangle(f[0], f[1], f[2]);
        if (f[3] >= 0) triangle(f[0], f[2], f[3]);
    }
    if (segments.empty()) return false;
    while (!queue.empty()) {
        const auto [d, at] = queue.top();
        queue.pop();
        const size_t i = size_t(at.first);
        if (d > phi[i]) continue;
        const Segment& seg = segments[size_t(at.second)];
        for (int k = net.ringStart[i]; k < net.ringEnd[i]; ++k) {
            const size_t j = size_t(net.ring[size_t(k)]);
            const double dj = toSegment(net.S[j], seg.a, seg.b);
            if (dj < phi[j] * (1 - 1e-12)) phi[j] = dj, queue.push({dj, {int(j), at.second}});
        }
    }
    for (size_t i = 0; i < np; ++i)
        if (mask[i] >= 0.5f) phi[i] = std::isfinite(phi[i]) ? -phi[i] : -kInf;
    return true;
}

std::vector<float> insideOf(const SculptNet& net, const std::vector<double>& f) { return coverage(net, f); }

}  // namespace

std::optional<MaskSurface> maskSurfaceOf(const ON_Geometry& g)
{
    auto net = sculptNetOf(g);
    if (!net || net->P.empty()) return std::nullopt;
    MaskSurface s;
    s.net = std::move(*net);
    const size_t np = s.net.P.size();
    if (s.net.mask.size() != np) s.net.mask.assign(np, 0.f);
    s.pointArea.assign(np, 0.0);
    for (const auto& f : s.net.faces) {
        if (!alive(f)) continue;
        const double a = faceArea(s.net, f);
        const int n = cornersOf(f);
        s.area += a;
        for (int k = 0; k < n; ++k) s.pointArea[size_t(f[size_t(k)])] += a / n;
    }
    double sum = 0;
    size_t count = 0;
    for (size_t i = 0; i < np; ++i)
        for (int k = s.net.ringStart[i]; k < s.net.ringEnd[i]; ++k) sum += s.net.S[i].DistanceTo(s.net.S[size_t(s.net.ring[size_t(k)])]), ++count;
    s.edge = count ? sum / double(count) : 0;
    return s;
}

MaskReport maskReport(const MaskSurface& s, const std::vector<float>& mask)
{
    MaskReport r;
    r.points = int(s.net.P.size());
    r.area = s.area;
    for (size_t i = 0; i < mask.size() && i < s.net.P.size(); ++i) {
        const float m = mask[i];
        if (m > 0.f && m < 1.f) ++r.partly;
        r.maskedArea += double(m) * s.pointArea[i];
        if (m >= 0.5f) {
            ++r.masked;
            r.box.Set(s.net.S[i], r.box.IsValid());
        }
    }
    return r;
}

std::string maskReportText(const MaskReport& r)
{
    auto num = [](double v) {
        char b[48];
        std::snprintf(b, sizeof b, "%.6g", v);
        return std::string(b);
    };
    auto point = [&](const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); };
    if (!r.masked && !(r.maskedArea > 0)) return "nothing is masked (" + std::to_string(r.points) + " points)";
    std::string t = std::to_string(r.masked) + " of " + std::to_string(r.points) + " points masked";
    if (r.area > 0) t += ", " + num(100.0 * r.maskedArea / r.area) + "% of the area (" + num(r.maskedArea) + " of " + num(r.area) + ")";
    if (r.box.IsValid()) {
        const ON_3dVector d = r.box.Diagonal();
        t += ", the masked part " + num(d.x) + " x " + num(d.y) + " x " + num(d.z) + " from " + point(r.box.m_min) + " to " + point(r.box.m_max);
    }
    if (r.partly) t += "; " + std::to_string(r.partly) + " points partly (the border)";
    return t;
}

std::vector<float> maskByCurvature(const MaskSurface& s, MaskCurvature kind, double radius)
{
    const size_t np = s.net.P.size();
    const double limit = 1.0 / radius;
    std::vector<double> f(np, -kInf);
    std::vector<int> scratch;
    for (size_t i = 0; i < np; ++i) {
        double k1 = 0, k2 = 0;
        if (!curvatureAt(s.net, i, scratch, k1, k2)) continue;
        f[i] = kind == MaskCurvature::Convex ? k1 - limit : kind == MaskCurvature::Concave ? -k2 - limit : limit - std::max(std::abs(k1), std::abs(k2));
    }
    return insideOf(s.net, f);
}

std::vector<float> maskByNormal(const MaskSurface& s, const ON_3dVector& direction, double degrees)
{
    ON_3dVector d = direction;
    d.Unitize();
    const double limit = degrees * ON_PI / 180.0;
    std::vector<double> f(s.net.P.size());
    if (degrees >= 180) return std::vector<float>(f.size(), 1.f);  // every way of facing
    for (size_t i = 0; i < f.size(); ++i) f[i] = limit - std::acos(std::clamp(s.net.N[i] * d, -1.0, 1.0));
    return insideOf(s.net, f);
}

std::vector<float> maskByRange(const MaskSurface& s, const std::vector<double>& value, const std::optional<double>& from, const std::optional<double>& to)
{
    std::vector<double> f(s.net.P.size(), kInf);
    for (size_t i = 0; i < f.size() && i < value.size(); ++i) {
        double v = kInf;
        if (from) v = std::min(v, value[i] - *from);
        if (to) v = std::min(v, *to - value[i]);
        f[i] = v;
    }
    return insideOf(s.net, f);
}

std::vector<double> maskValuesAlongAxis(const MaskSurface& s, int axis)
{
    std::vector<double> v(s.net.P.size());
    for (size_t i = 0; i < v.size(); ++i) v[i] = s.net.S[i][axis];
    return v;
}

std::vector<double> maskValuesFromPoint(const MaskSurface& s, const ON_3dPoint& p)
{
    std::vector<double> v(s.net.P.size());
    for (size_t i = 0; i < v.size(); ++i) v[i] = s.net.S[i].DistanceTo(p);
    return v;
}

std::vector<double> maskValuesFromCurve(const MaskSurface& s, const ON_Curve& c)
{
    // The curve as a line of many short pieces (each span cut in 32), kept in cells of a grid so a point looks only at
    // the pieces near it.
    std::vector<ON_3dPoint> line;
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) knots = {c.Domain().Min(), c.Domain().Max()};
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int j = 0; j < 32; ++j) line.push_back(c.PointAt(knots[k] + (knots[k + 1] - knots[k]) * j / 32.0));
    line.push_back(c.PointAtEnd());
    std::vector<double> v(s.net.P.size(), kInf);
    if (line.size() < 2) return v;
    // A point's distance: to the nearest piece; found by the nearest of the pieces' ends first (a bound), then every
    // piece whose box comes within that bound.
    struct Piece {
        ON_BoundingBox box;
    };
    std::vector<Piece> pieces(line.size() - 1);
    for (size_t k = 0; k + 1 < line.size(); ++k) pieces[k].box.Set(line[k], false), pieces[k].box.Set(line[k + 1], true);
    // Groups of 16 pieces with their boxes, to skip most of the line.
    const size_t group = 16;
    std::vector<ON_BoundingBox> groups((pieces.size() + group - 1) / group);
    for (size_t k = 0; k < pieces.size(); ++k) groups[k / group].Union(pieces[k].box);
    for (size_t i = 0; i < v.size(); ++i) {
        const ON_3dPoint& p = s.net.S[i];
        double best = kInf;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (groups[gi].MinimumDistanceTo(p) >= best) continue;
            for (size_t k = gi * group; k < std::min(pieces.size(), (gi + 1) * group); ++k) best = std::min(best, toSegment(p, line[k], line[k + 1]));
        }
        v[i] = best;
    }
    return v;
}

std::vector<double> maskValuesFromPlane(const MaskSurface& s, const ON_Plane& plane)
{
    std::vector<double> v(s.net.P.size());
    for (size_t i = 0; i < v.size(); ++i) v[i] = (s.net.S[i] - plane.origin) * plane.zaxis;
    return v;
}

std::vector<float> maskByBox(const MaskSurface& s, const ON_3dPoint& min, const ON_3dPoint& max)
{
    std::vector<double> f(s.net.P.size());
    for (size_t i = 0; i < f.size(); ++i) {
        const ON_3dPoint& p = s.net.S[i];
        f[i] = std::min({p.x - min.x, max.x - p.x, p.y - min.y, max.y - p.y, p.z - min.z, max.z - p.z});
    }
    return insideOf(s.net, f);
}

std::vector<float> maskBySphere(const MaskSurface& s, const ON_3dPoint& centre, double radius)
{
    std::vector<double> f(s.net.P.size());
    for (size_t i = 0; i < f.size(); ++i) f[i] = radius - s.net.S[i].DistanceTo(centre);
    return insideOf(s.net, f);
}

std::vector<float> maskByGroups(const ON_Geometry& g, const MaskSurface& s, const std::vector<int>& groups, std::string& why)
{
    const size_t np = s.net.P.size();
    std::vector<double> in(np, 0.0), all(np, 0.0);
    std::set<int> there;
    auto wanted = [&](int group) { return std::find(groups.begin(), groups.end(), group) != groups.end(); };
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const std::vector<int> of = meshPolygroups(*m);
        if (of.empty() || of.size() != s.net.faces.size()) return why = "the mesh has no face groups (Polygroups makes them)", std::vector<float>{};
        for (size_t f = 0; f < s.net.faces.size(); ++f) {
            const auto& face = s.net.faces[f];
            if (!alive(face)) continue;
            there.insert(of[f]);
            const double a = faceArea(s.net, face);
            for (int k = 0; k < cornersOf(face); ++k) {
                all[size_t(face[size_t(k)])] += a;
                if (wanted(of[f])) in[size_t(face[size_t(k)])] += a;
            }
        }
    } else if (const auto* sd = ON_SubD::Cast(&g)) {
        const std::map<unsigned, int> of = subdPolygroups(*sd);
        if (of.empty()) return why = "the SubD has no face groups (Polygroups makes them)", std::vector<float>{};
        std::unordered_map<unsigned, int> index;
        for (size_t k = 0; k < s.net.subdIds.size(); ++k) index[s.net.subdIds[k]] = int(k);
        ON_SubDFaceIterator fit(*sd);
        for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
            const auto it = of.find(f->m_id);
            const int group = it == of.end() ? -1 : it->second;
            if (it != of.end()) there.insert(group);
            for (unsigned k = 0; k < f->EdgeCount(); ++k) {
                const ON_SubDVertex* v = f->Vertex(k);
                const auto at = v ? index.find(v->m_id) : index.end();
                if (at == index.end()) continue;
                all[size_t(at->second)] += 1;
                if (it != of.end() && wanted(group)) in[size_t(at->second)] += 1;
            }
        }
    } else {
        return why = "face groups are a mesh's or a SubD's", std::vector<float>{};
    }
    bool any = false;
    for (int group : groups) any = any || there.count(group);
    if (!any) {
        std::string list;
        int shown = 0;
        for (int group : there) {
            if (++shown > 24) {
                list += " ...";
                break;
            }
            list += (list.empty() ? "" : ", ") + std::to_string(group);
        }
        return why = "it has no such group; its groups are " + list, std::vector<float>{};
    }
    std::vector<float> out(np, 0.f);
    for (size_t i = 0; i < np; ++i) out[i] = all[i] > 0 ? float(in[i] / all[i]) : 0.f;
    return out;
}

std::vector<float> maskCombined(const MaskSurface& s, const std::vector<float>& old, const std::vector<float>& rule, MaskMode mode)
{
    std::vector<float> out(rule.size(), 0.f);
    if (mode == MaskMode::Replace) return rule;
    const SculptNet& net = s.net;
    auto at = [&](const std::vector<float>& m, size_t i) { return i < m.size() ? double(m[i]) : 0.0; };
    for (size_t i = 0; i < rule.size(); ++i) {
        const double a = at(old, i), b = rule[i];
        // A border point holds the share of its patch that is masked, and the two shares alone do not say how much of
        // the patch both parts hold: two parts that meet along one line from its two sides (two groups side by side)
        // hold a half each and nothing in common; the same part twice holds a half each and all of it in common. Which
        // it is shows in the neighbours: the two masks rise the same way, or opposite ways, or across one another.
        double common = std::min(a, b);
        if (a > 0 && a < 1 && b > 0 && b < 1 && i < net.ringStart.size()) {
            double ab = 0, aa = 0, bb = 0;
            for (int k = net.ringStart[i]; k < net.ringEnd[i]; ++k) {
                const size_t j = size_t(net.ring[size_t(k)]);
                const double da = at(old, j) - a, db = double(rule[j]) - b;
                ab += da * db, aa += da * da, bb += db * db;
            }
            const double c = aa > 0 && bb > 0 ? ab / std::sqrt(aa * bb) : 0.0;  // 1: the same way, -1: opposite
            const double across = a * b, same = std::min(a, b), opposite = std::max(0.0, a + b - 1.0);
            common = c >= 0 ? across + c * (same - across) : across - c * (opposite - across);
        }
        const double v = mode == MaskMode::Add ? a + b - common : mode == MaskMode::Subtract ? a - common : common;
        out[i] = float(std::clamp(v, 0.0, 1.0));
    }
    return out;
}

std::vector<float> maskGrown(const MaskSurface& s, const std::vector<float>& mask, double distance)
{
    std::vector<double> phi;
    if (!borderDistance(s, mask, phi)) return mask;
    std::vector<double> f(phi.size());
    for (size_t i = 0; i < f.size(); ++i) f[i] = distance - phi[i];
    return coverage(s.net, f);
}

std::vector<float> maskFeathered(const MaskSurface& s, const std::vector<float>& mask, double width)
{
    std::vector<double> phi;
    if (!borderDistance(s, mask, phi) || !(width > 0)) return mask;
    std::vector<float> out(mask.size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = float(std::clamp(0.5 - phi[i] / width, 0.0, 1.0));
    return out;
}

std::vector<float> maskSharpened(const MaskSurface& s, const std::vector<float>& mask)
{
    std::vector<double> f(mask.size());
    for (size_t i = 0; i < f.size(); ++i) f[i] = double(mask[i]) - 0.5;
    return coverage(s.net, f);
}

std::unique_ptr<ON_Geometry> withNetMask(const ON_Geometry& g, MaskSurface& s, const std::vector<float>& mask)
{
    const SculptNet& net = s.net;
    std::vector<float> layout;
    if (net.kind == SculptNet::Kind::Mesh) {
        layout.resize(net.vertexPoint.size());
        for (size_t v = 0; v < layout.size(); ++v) layout[v] = mask[size_t(net.vertexPoint[v])];
    } else if (net.kind == SculptNet::Kind::SubD) {
        layout = mask;
    } else {
        for (const auto& grid : net.grids)
            for (int p : grid.point) layout.push_back(mask[size_t(p)]);
    }
    std::unique_ptr<ON_Object> copy(g.Duplicate());
    ON_Geometry* out = ON_Geometry::Cast(copy.get());
    if (!out || !setSculptMask(*out, layout)) return nullptr;
    copy.release();
    s.net.mask = mask;
    return std::unique_ptr<ON_Geometry>(out);
}

std::unique_ptr<ON_Mesh> maskExtracted(const ON_Geometry& g, double thickness, std::string& why)
{
    if (!ON_Mesh::Cast(&g)) return why = "the masked part is made an object from a mesh (Sculpt's Remesh makes a mesh of a SubD or a surface)", nullptr;
    const auto s = maskSurfaceOf(g);
    if (!s) return why = "the mesh could not be read", nullptr;
    const SculptNet& net = s->net;
    std::vector<int> index(net.P.size(), -1);
    std::vector<int> used;
    std::vector<std::array<int, 4>> faces;
    for (const auto& f : net.faces) {
        if (!alive(f)) continue;
        bool all = true;
        for (int k = 0; k < cornersOf(f); ++k) all = all && net.mask[size_t(f[size_t(k)])] >= 0.5f;
        if (!all) continue;
        std::array<int, 4> q{-1, -1, -1, -1};
        for (int k = 0; k < cornersOf(f); ++k) {
            int& at = index[size_t(f[size_t(k)])];
            if (at < 0) at = int(used.size()), used.push_back(f[size_t(k)]);
            q[size_t(k)] = at;
        }
        faces.push_back(q);
    }
    if (faces.empty()) {
        bool any = false;
        for (float m : net.mask) any = any || m >= 0.5f;
        return why = any ? "no face has all its corners masked (the mask is narrower than a face)" : "nothing is masked", nullptr;
    }
    const int n = int(used.size());
    auto out = std::make_unique<ON_Mesh>();
    out->m_V.Reserve(2 * n), out->m_dV.Reserve(2 * n);
    for (int layer = 0; layer < 2; ++layer)
        for (int k = 0; k < n; ++k) {
            const ON_3dPoint p = net.S[size_t(used[size_t(k)])] + (layer ? thickness : 0.0) * net.N[size_t(used[size_t(k)])];
            out->m_V.Append(ON_3fPoint(p));
            out->m_dV.Append(p);
        }
    // The layer on the outside keeps the faces' turn, the other is turned over.
    const int outer = thickness > 0 ? n : 0, inner = thickness > 0 ? 0 : n;
    auto add = [&](int a, int b, int c, int d) {
        ON_MeshFace mf;
        mf.vi[0] = a, mf.vi[1] = b, mf.vi[2] = c, mf.vi[3] = d < 0 ? c : d;
        out->m_F.Append(mf);
    };
    std::set<std::pair<int, int>> edges;
    for (const auto& f : faces)
        for (int k = 0, c = cornersOf(f); k < c; ++k) edges.insert({f[size_t(k)], f[size_t((k + 1) % c)]});
    for (const auto& f : faces) {
        if (f[3] < 0) {
            add(outer + f[0], outer + f[1], outer + f[2], -1);
            add(inner + f[2], inner + f[1], inner + f[0], -1);
        } else {
            add(outer + f[0], outer + f[1], outer + f[2], outer + f[3]);
            add(inner + f[3], inner + f[2], inner + f[1], inner + f[0]);
        }
    }
    // A wall along each border edge (an edge of one face only), facing away from the part.
    for (const auto& e : edges) {
        if (edges.count({e.second, e.first})) continue;
        if (thickness > 0) add(e.first, e.second, n + e.second, n + e.first);
        else add(n + e.first, n + e.second, e.second, e.first);
    }
    out->ComputeFaceNormals();
    out->ComputeVertexNormals();
    return out;
}

}  // namespace dn

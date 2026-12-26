// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptMark / SculptEvaluate (core/SculptEvaluate.h; docs/commands/sculpt_ai.md, card SCULPT-AI-B).
#include "core/SculptEvaluate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <unordered_map>

#include "core/Sculpt.h"

namespace dn {

namespace {

int corners(const std::array<int, 4>& f) { return f[0] < 0 ? 0 : (f[3] >= 0 && f[3] != f[2] ? 4 : 3); }

// A closed net's volume (every side of a face shared by just one other face); false when it is open.
bool closedVolume(const SculptNet& net, double& volume)
{
    std::unordered_map<unsigned long long, int> sides;
    sides.reserve(net.faces.size() * 2);
    double six = 0;
    for (const auto& F : net.faces) {
        const int n = corners(F);
        if (!n) continue;
        for (int k = 0; k < n; ++k) {
            const unsigned long long a = static_cast<unsigned long long>(F[size_t(k)]), b = static_cast<unsigned long long>(F[size_t((k + 1) % n)]);
            if (a != b) ++sides[std::min(a, b) << 32 | std::max(a, b)];
        }
        const ON_3dVector A(net.S[size_t(F[0])]), B(net.S[size_t(F[1])]), C(net.S[size_t(F[2])]);
        six += ON_TripleProduct(A, B, C);
        if (n == 4) six += ON_TripleProduct(A, C, ON_3dVector(net.S[size_t(F[3])]));
    }
    if (sides.empty()) return false;
    for (const auto& s : sides)
        if (s.second != 2) return false;
    volume = std::abs(six) / 6;
    return true;
}

// The area each point stands for, measured across the way the surface moved: a third (a quarter) of each face round it.
// Same points: the faces as they were before (a face whose points rose by different amounts then counts its mean rise).
// Other points: the faces as they are now, each seen along the earlier surface's normal there (`along`), so a wall that
// a rise made at its rim, which stands along the move, adds nothing.
std::vector<double> pointAreas(const SculptNet& net, const std::vector<ON_3dVector>* along)
{
    std::vector<double> a(net.S.size(), 0.0);
    for (const auto& F : net.faces) {
        const int n = corners(F);
        if (!n) continue;
        ON_3dVector twice = ON_CrossProduct(net.S[size_t(F[1])] - net.S[size_t(F[0])], net.S[size_t(F[2])] - net.S[size_t(F[0])]);
        if (n == 4) twice += ON_CrossProduct(net.S[size_t(F[2])] - net.S[size_t(F[0])], net.S[size_t(F[3])] - net.S[size_t(F[0])]);
        double area = 0.5 * twice.Length();
        if (along) {
            ON_3dVector dir = ON_3dVector::ZeroVector;
            for (int k = 0; k < n; ++k) dir += (*along)[size_t(F[size_t(k)])];
            area = dir.Unitize() ? 0.5 * std::abs(twice * dir) : 0;
        }
        for (int k = 0; k < n; ++k) a[size_t(F[size_t(k)])] += area / n;
    }
    return a;
}

ON_BoundingBox boxOf(const SculptNet& net)
{
    ON_BoundingBox b;
    for (const ON_3dPoint& p : net.S) b.Set(p, b.IsValid());
    return b;
}

// The outline's area in one orthogonal view: the faces drawn into a grid over `box` (u, v: the view's two axes).
double outlineArea(const SculptNet& net, const ON_BoundingBox& box, int u, int v)
{
    const int n = 256;
    const double u0 = box.m_min[u], v0 = box.m_min[v], du = (box.m_max[u] - u0) / n, dv = (box.m_max[v] - v0) / n;
    if (!(du > 0) || !(dv > 0)) return 0;
    std::vector<char> grid(size_t(n) * n, 0);
    auto fill = [&](const ON_3dPoint& A, const ON_3dPoint& B, const ON_3dPoint& C) {
        const double ax = (A[u] - u0) / du, ay = (A[v] - v0) / dv, bx = (B[u] - u0) / du, by = (B[v] - v0) / dv, cx = (C[u] - u0) / du, cy = (C[v] - v0) / dv;
        const int x0 = std::max(0, int(std::floor(std::min({ax, bx, cx})))), x1 = std::min(n - 1, int(std::floor(std::max({ax, bx, cx}))));
        const int y0 = std::max(0, int(std::floor(std::min({ay, by, cy})))), y1 = std::min(n - 1, int(std::floor(std::max({ay, by, cy}))));
        const double det = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
        if (x1 - x0 <= 0 && y1 - y0 <= 0) {  // smaller than a cell: the cell its middle is in
            const int x = std::clamp(int((ax + bx + cx) / 3), 0, n - 1), y = std::clamp(int((ay + by + cy) / 3), 0, n - 1);
            grid[size_t(y) * n + x] = 1;
            return;
        }
        if (std::abs(det) < 1e-12) return;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double w0 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / det, w1 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / det;
                if (w0 >= -1e-9 && w1 >= -1e-9 && w0 + w1 <= 1 + 1e-9) grid[size_t(y) * n + x] = 1;
            }
    };
    for (const auto& F : net.faces) {
        const int c = corners(F);
        if (!c) continue;
        fill(net.S[size_t(F[0])], net.S[size_t(F[1])], net.S[size_t(F[2])]);
        if (c == 4) fill(net.S[size_t(F[0])], net.S[size_t(F[2])], net.S[size_t(F[3])]);
    }
    size_t on = 0;
    for (char g : grid) on += g ? 1 : 0;
    return double(on) * du * dv;
}

int decimalsFor(double size)
{
    if (!(size > 0)) return 3;
    return std::clamp(int(std::ceil(3 - std::log10(size))), 0, 6);
}
std::string fixed(double v, int d)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s = b;
    if (s.find_first_not_of("-0.") == std::string::npos) s = s[0] == '-' ? s.substr(1) : s;  // no "-0.00"
    return s;
}
std::string sign(double v, int d) { return (v > 0 ? "+" : "") + fixed(v, d); }
std::string general(double v)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}
std::string point(const ON_3dPoint& p, int d) { return "[" + fixed(p.x, d) + ", " + fixed(p.y, d) + ", " + fixed(p.z, d) + "]"; }

}  // namespace

SculptEvaluation sculptEvaluate(const ON_Geometry& before, const ON_Geometry& after, double tolerance)
{
    SculptEvaluation e;
    const auto a = sculptNetOf(before), b = sculptNetOf(after);
    if (!a || a->empty()) return e.why = "what it is compared with cannot be measured (meshes, SubDs, surfaces and polysurfaces can)", e;
    if (!b || b->empty()) return e.why = "the object cannot be measured (meshes, SubDs, surfaces and polysurfaces can)", e;
    const SculptNet& A = *a;
    const SculptNet& B = *b;
    e.approximate = B.kind != SculptNet::Kind::Mesh;
    e.points = int(B.S.size());
    e.samePoints = A.S.size() == B.S.size() && A.faces == B.faces;
    const ON_BoundingBox boxA = boxOf(A), boxB = boxOf(B);
    ON_BoundingBox both = boxA;
    both.Union(boxB);
    const double size = both.Diagonal().Length();
    e.threshold = std::max(tolerance, 1e-6 * size);
    e.boxMin = boxB.m_min - boxA.m_min;
    e.boxMax = boxB.m_max - boxA.m_max;

    // Each point's signed distance.
    std::vector<double> d(B.S.size(), 0.0);
    std::vector<ON_3dVector> along(B.S.size(), ON_3dVector::ZeroVector);  // other points: the earlier normal at the nearest place
    if (e.samePoints) {
        for (size_t i = 0; i < B.S.size(); ++i) {
            const ON_3dVector move = B.S[i] - A.S[i];
            d[i] = move * A.N[i];
            const double side = (move - d[i] * A.N[i]).Length();
            e.sideways = std::max(e.sideways, side);
            // A point that only slid counts as moved by how far it is from where it was, out or in by its small part.
            if (std::abs(d[i]) <= e.threshold && side > e.threshold) d[i] = 0;
        }
    } else {
        for (size_t i = 0; i < B.S.size(); ++i) {
            const auto near = sculptClosest(A, B.S[i]);
            if (!near) continue;
            const ON_3dVector off = B.S[i] - near->point;
            const double side = off * near->normal;
            d[i] = (side < 0 ? -1.0 : 1.0) * off.Length();
            along[i] = near->normal;
        }
        e.notes.push_back("The points and faces are not the same as before (remeshed, subdivided or another object): each point of the "
                          "object as it is now is measured to the nearest place of the earlier one; what was taken away where the object "
                          "now has no points near is not seen.");
    }
    const std::vector<double> area = e.samePoints ? pointAreas(A, nullptr) : pointAreas(B, &along);
    std::vector<double> moved;
    double sum = 0;
    int out = 0, in = 0;
    for (size_t i = 0; i < d.size(); ++i) {
        if (std::abs(d[i]) <= e.threshold) continue;
        moved.push_back(std::abs(d[i]));
        sum += d[i];
        (d[i] > 0 ? out : in)++;
        if (d[i] > e.maxOut) e.maxOut = d[i], e.maxOutAt = B.S[i];
        if (d[i] < e.maxIn) e.maxIn = d[i], e.maxInAt = B.S[i];
        (d[i] > 0 ? e.added : e.taken) += std::abs(d[i]) * area[i];
    }
    e.moved = int(moved.size());
    if (e.moved) {
        std::sort(moved.begin(), moved.end());
        e.mean = sum / e.moved;
        e.median = moved[moved.size() / 2];
        e.p90 = moved[std::min(moved.size() - 1, size_t(double(moved.size()) * 0.9))];
        e.outShare = double(out) / e.moved, e.inShare = double(in) / e.moved;
    }
    double va = 0, vb = 0;
    const bool ca = closedVolume(A, va), cb = closedVolume(B, vb);
    if (ca && cb) e.volumes = true, e.volumeBefore = va, e.volumeAfter = vb;
    else e.volumeWhy = !cb ? "the object is not closed" : "what it is compared with is not closed";

    // The places that changed: points that moved the same way and are neighbours.
    std::vector<int> region(B.S.size(), -1);
    std::vector<SculptEvaluation::Region> regions;
    std::vector<ON_BoundingBox> boxes;
    for (size_t s = 0; s < B.S.size(); ++s) {
        if (region[s] >= 0 || std::abs(d[s]) <= e.threshold) continue;
        const bool outward = d[s] > 0;
        SculptEvaluation::Region r;
        r.out = outward;
        ON_BoundingBox box;
        ON_3dVector weighted = ON_3dVector::ZeroVector;
        double weight = 0;
        std::vector<int> stack{int(s)};
        region[s] = int(regions.size());
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            ++r.points;
            box.Set(B.S[size_t(i)], box.IsValid());
            const double w = std::abs(d[size_t(i)]) * std::max(area[size_t(i)], 1e-300);
            weighted += w * ON_3dVector(B.S[size_t(i)]);
            weight += w;
            r.volume += std::abs(d[size_t(i)]) * area[size_t(i)];
            if (std::abs(d[size_t(i)]) > std::abs(r.peak)) r.peak = d[size_t(i)], r.peakAt = B.S[size_t(i)];
            for (int k = B.ringStart[size_t(i)]; k < B.ringEnd[size_t(i)]; ++k) {
                const int j = B.ring[size_t(k)];
                if (j < 0 || size_t(j) >= region.size() || region[size_t(j)] >= 0 || std::abs(d[size_t(j)]) <= e.threshold || (d[size_t(j)] > 0) != outward) continue;
                region[size_t(j)] = int(regions.size());
                stack.push_back(j);
            }
        }
        r.centre = weight > 0 ? ON_3dPoint(weighted / weight) : box.Center();
        r.size = box.Diagonal();
        regions.push_back(r);
    }
    e.regionCount = int(regions.size());
    std::sort(regions.begin(), regions.end(), [](const auto& x, const auto& y) { return x.volume > y.volume; });
    if (regions.size() > 8) regions.resize(8);
    e.regions = std::move(regions);

    // The outlines: Top looks down z (x across, y up), Front along y (x across, z up), Right along x (y across, z up).
    const struct {
        const char* name;
        int u, v;
    } views[3] = {{"Top", 0, 1}, {"Front", 0, 2}, {"Right", 1, 2}};
    for (int k = 0; k < 3; ++k) {
        auto& o = e.outlines[size_t(k)];
        o.view = views[k].name;
        o.widthBefore = boxA.m_max[views[k].u] - boxA.m_min[views[k].u], o.heightBefore = boxA.m_max[views[k].v] - boxA.m_min[views[k].v];
        o.widthAfter = boxB.m_max[views[k].u] - boxB.m_min[views[k].u], o.heightAfter = boxB.m_max[views[k].v] - boxB.m_min[views[k].v];
        o.areaBefore = outlineArea(A, both, views[k].u, views[k].v);
        o.areaAfter = outlineArea(B, both, views[k].u, views[k].v);
    }
    if (e.approximate)
        e.notes.push_back(B.kind == SculptNet::Kind::SubD ? "A SubD: measured on the net of its limit points."
                                                          : "A surface: measured at its control points' places on the surface.");
    e.at = B.S;
    e.distance = std::move(d);
    e.faces = B.faces;
    e.ok = true;
    return e;
}

std::string sculptEvaluationText(const SculptEvaluation& e, const std::string& what)
{
    if (!e.ok) return "SculptEvaluate: " + e.why + ".";
    double size = 0;
    for (const auto& o : e.outlines) size = std::max({size, o.widthAfter, o.heightAfter});
    const int dec = decimalsFor(size);
    std::string t = "SculptEvaluate: since " + what + ", ";
    if (!e.moved) {
        t += "nothing moved (" + std::to_string(e.points) + " points, none further than " + general(e.threshold) + ").";
        return t;
    }
    t += std::to_string(e.moved) + " of " + std::to_string(e.points) + " points moved (" + (e.samePoints ? "the same points, each along the normal it had" : "nearest places") + ").";
    t += "\n  along the normal: max " + sign(e.maxOut, dec) + (e.maxOut > 0 ? " at " + point(e.maxOutAt, dec) : "") + ", max in " + sign(e.maxIn, dec) +
         (e.maxIn < 0 ? " at " + point(e.maxInAt, dec) : "") + "; mean " + sign(e.mean, dec) + ", median distance " + fixed(e.median, dec) + ", 90% within " +
         fixed(e.p90, dec) + "; " + std::to_string(int(std::lround(e.outShare * 100))) + "% went out, " + std::to_string(int(std::lround(e.inShare * 100))) + "% in.";
    if (e.samePoints && e.sideways > e.threshold) t += "\n  sideways: up to " + fixed(e.sideways, dec) + " across the normal.";
    t += "\n  volume: added " + general(e.added) + ", taken " + general(e.taken) + " (net " + (e.added - e.taken >= 0 ? "+" : "") + general(e.added - e.taken) + ", from the distances)";
    if (e.volumes)
        t += "; measured " + general(e.volumeBefore) + " -> " + general(e.volumeAfter) + " (" + (e.volumeAfter - e.volumeBefore >= 0 ? "+" : "") +
             general(e.volumeAfter - e.volumeBefore) + ").";
    else t += "; the volume itself is not measured: " + e.volumeWhy + ".";
    t += "\n  places (" + std::to_string(e.regionCount) + (e.regionCount > int(e.regions.size()) ? ", the largest " + std::to_string(e.regions.size()) : "") + "):";
    for (size_t i = 0; i < e.regions.size(); ++i) {
        const auto& r = e.regions[i];
        t += "\n    " + std::to_string(i + 1) + ". " + (r.out ? "out" : "in") + " " + sign(r.peak, dec) + " at " + point(r.peakAt, dec) + ", centre " + point(r.centre, dec) +
             ", " + fixed(r.size.x, dec) + " x " + fixed(r.size.y, dec) + " x " + fixed(r.size.z, dec) + ", volume " + general(r.volume) + ", " + std::to_string(r.points) +
             " points.";
    }
    t += "\n  outlines (width x height, area):";
    for (const auto& o : e.outlines) {
        const double da = o.areaAfter - o.areaBefore;
        t += std::string("\n    ") + o.view + ": " + fixed(o.widthBefore, dec) + " x " + fixed(o.heightBefore, dec) + " -> " + fixed(o.widthAfter, dec) + " x " +
             fixed(o.heightAfter, dec) + ", area " + general(o.areaBefore) + " -> " + general(o.areaAfter) + " (" + (da >= 0 ? "+" : "") + general(da) + ").";
    }
    for (const std::string& n : e.notes) t += "\n  note: " + n;
    return t;
}

// ---- marks

namespace {
std::mutex& markLock()
{
    static std::mutex m;
    return m;
}
std::map<const Document*, std::vector<SculptMark>>& marks()
{
    static std::map<const Document*, std::vector<SculptMark>> m;
    return m;
}
unsigned long long& markSerial()
{
    static unsigned long long n = 0;
    return n;
}
void dropGone(const Document& doc, std::vector<SculptMark>& list)
{
    list.erase(std::remove_if(list.begin(), list.end(), [&](const SculptMark& m) { return !doc.find(m.id); }), list.end());
}
}  // namespace

std::string sculptAddMark(const Document& doc, ObjectId id, const std::string& name, std::shared_ptr<const ON_Geometry> g)
{
    std::lock_guard<std::mutex> hold(markLock());
    auto& list = marks()[&doc];
    dropGone(doc, list);
    list.erase(std::remove_if(list.begin(), list.end(), [&](const SculptMark& m) { return m.id == id && m.name == name; }), list.end());
    std::string dropped;
    if (list.size() >= 8) {
        dropped = list.front().name + " (object " + std::to_string(list.front().id) + ")";
        list.erase(list.begin());
    }
    list.push_back({name, id, std::move(g), ++markSerial()});
    return dropped;
}

std::vector<SculptMark> sculptMarksOf(const Document& doc)
{
    std::lock_guard<std::mutex> hold(markLock());
    auto& list = marks()[&doc];
    dropGone(doc, list);
    return list;
}

std::shared_ptr<const SculptMark> sculptFindMark(const Document& doc, ObjectId id, const std::string& name)
{
    std::lock_guard<std::mutex> hold(markLock());
    auto& list = marks()[&doc];
    for (auto it = list.rbegin(); it != list.rend(); ++it)
        if (it->id == id && (name.empty() || it->name == name)) return std::make_shared<SculptMark>(*it);
    return nullptr;
}

bool sculptDropMark(const Document& doc, ObjectId id, const std::string& name)
{
    std::lock_guard<std::mutex> hold(markLock());
    auto& list = marks()[&doc];
    const size_t n = list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const SculptMark& m) { return m.id == id && (name.empty() || m.name == name); }), list.end());
    return list.size() != n;
}

SculptEvaluateRun& lastSculptEvaluate()
{
    static SculptEvaluateRun r;
    return r;
}

}  // namespace dn

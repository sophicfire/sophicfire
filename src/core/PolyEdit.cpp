// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44B: polygon edits that remember where each element came from (PolyEdit.h). Our own code.
#include "core/PolyEdit.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace dn {

namespace {

unsigned long long dkey(int a, int b) { return (unsigned long long)(unsigned)a << 32 | (unsigned)b; }
unsigned long long ukey(int a, int b) { return a < b ? dkey(a, b) : dkey(b, a); }

// Undirected edge -> the faces using it.
std::unordered_map<unsigned long long, std::vector<int>> edgeFaces(const PolyMesh& pm)
{
    std::unordered_map<unsigned long long, std::vector<int>> m;
    m.reserve(pm.f.size() * 2);
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& F = pm.f[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = F[(i + 1) % F.size()];
            if (a == b) continue;
            auto& v = m[ukey(a, b)];
            if (v.empty() || v.back() != int(f)) v.push_back(int(f));
        }
    }
    return m;
}

ON_3dVector unit(ON_3dVector v)
{
    if (!v.Unitize()) return ON_3dVector(0, 0, 0);
    return v;
}

double sel(const std::vector<unsigned char>& s, size_t f) { return f < s.size() && s[f]; }

double perFace(const std::vector<double>& d, size_t f)
{
    if (d.empty()) return 0;
    return d[std::min(f, d.size() - 1)];
}

// The miter offset at corner v between edges p->v and v->q, inward (left of the edges about `n`), `width` from both.
ON_3dVector miter(const ON_3dPoint& p, const ON_3dPoint& v, const ON_3dPoint& q, const ON_3dVector& n, double width)
{
    const ON_3dVector d1 = unit(v - p), d2 = unit(q - v);
    const ON_3dVector l1 = unit(ON_CrossProduct(n, d1)), l2 = unit(ON_CrossProduct(n, d2));
    const double denom = 1 + l1 * l2;
    if (denom < 1e-3) return l1 * width;
    return (l1 + l2) * (width / denom);
}

// The region borders of the marked faces: directed edges a->b of a marked face whose other side is not marked.
std::vector<std::pair<int, int>> borderDirected(const PolyMesh& pm, const std::vector<unsigned char>& s,
                                                const std::unordered_map<unsigned long long, std::vector<int>>& ef, std::vector<int>* faceOf = nullptr)
{
    std::vector<std::pair<int, int>> out;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        if (!sel(s, f)) continue;
        const auto& F = pm.f[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = F[(i + 1) % F.size()];
            if (a == b) continue;
            bool inner = false;
            for (int g : ef.at(ukey(a, b)))
                if (g != int(f) && sel(s, size_t(g))) inner = true;
            if (!inner) {
                out.emplace_back(a, b);
                if (faceOf) faceOf->push_back(int(f));
            }
        }
    }
    return out;
}

}  // namespace

// ---- PolyEdit
void PolyEdit::begin()
{
    pm.parent.resize(pm.f.size());
    std::iota(pm.parent.begin(), pm.parent.end(), 0);
    ptSrc.resize(pm.v.size());
    std::iota(ptSrc.begin(), ptSrc.end(), 0);
    roles.clear();
}

int PolyEdit::addPoint(const ON_3dPoint& p, int src)
{
    pm.v.push_back(p);
    ptSrc.push_back(src);
    return int(pm.v.size()) - 1;
}

int PolyEdit::addFace(std::vector<int> corners, int parent)
{
    pm.f.push_back(std::move(corners));
    pm.parent.push_back(parent);
    for (auto& r : roles) r.second.push_back(0);
    return int(pm.f.size()) - 1;
}

size_t PolyEdit::role(const std::string& name)
{
    for (size_t i = 0; i < roles.size(); ++i)
        if (roles[i].first == name) return i;
    roles.emplace_back(name, std::vector<unsigned char>(pm.f.size(), 0));
    return roles.size() - 1;
}

const std::vector<unsigned char>* PolyEdit::flags(const std::string& name) const
{
    for (const auto& r : roles)
        if (r.first == name) return &r.second;
    return nullptr;
}

void PolyEdit::removeFaces(const std::vector<unsigned char>& gone)
{
    size_t k = 0;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        if (sel(gone, f)) continue;
        if (k != f) {
            pm.f[k] = std::move(pm.f[f]);
            pm.parent[k] = pm.parent[f];
            for (auto& r : roles) r.second[k] = r.second[f];
        }
        ++k;
    }
    pm.f.resize(k);
    pm.parent.resize(k);
    for (auto& r : roles) r.second.resize(k);
}

void PolyEdit::compact()
{
    std::vector<int> index(pm.v.size(), -1);
    for (const auto& F : pm.f)
        for (int c : F) index[size_t(c)] = 0;
    std::vector<ON_3dPoint> kept;
    std::vector<int> src;
    for (size_t i = 0; i < pm.v.size(); ++i)
        if (index[i] == 0) {
            index[i] = int(kept.size());
            kept.push_back(pm.v[i]);
            src.push_back(ptSrc[i]);
        }
    for (auto& F : pm.f)
        for (int& c : F) c = index[size_t(c)];
    pm.v = std::move(kept);
    ptSrc = std::move(src);
}

// ---- extrude
bool extrudeFaces(PolyEdit& e, const std::vector<unsigned char>& s, const std::vector<double>& distance, const ON_3dVector& direction,
                  bool separate, std::string& error)
{
    PolyMesh& pm = e.pm;
    const size_t nf = pm.f.size();
    const size_t top = e.role("top"), side = e.role("side");
    const bool free = !direction.IsTiny();
    if (separate) {
        for (size_t f = 0; f < nf; ++f) {
            if (!sel(s, f)) continue;
            const double d = perFace(distance, f);
            const ON_3dVector off = free ? direction * d : faceNormalOf(pm, int(f)) * d;
            const std::vector<int> old = pm.f[f];
            std::vector<int> moved;
            for (int c : old) moved.push_back(e.addPoint(pm.v[size_t(c)] + off, e.ptSrc[size_t(c)]));
            pm.f[f] = moved;
            e.mark(top, int(f));
            const int parent = pm.parent[f];
            for (size_t i = 0; i < old.size(); ++i) {
                const size_t j = (i + 1) % old.size();
                e.mark(side, e.addFace({old[i], old[j], moved[j], moved[i]}, parent));
            }
        }
        return true;
    }
    const auto ef = edgeFaces(pm);
    std::vector<int> faceOf;
    const auto border = borderDirected(pm, s, ef, &faceOf);
    // Each point of a marked face: its normal (the mean of its marked faces') and distance (their mean).
    std::unordered_map<int, std::pair<ON_3dVector, double>> acc;
    std::unordered_map<int, std::vector<ON_3dVector>> normals;
    std::unordered_map<int, int> count;
    for (size_t f = 0; f < nf; ++f) {
        if (!sel(s, f)) continue;
        const ON_3dVector n = faceNormalOf(pm, int(f));
        const double d = perFace(distance, f);
        for (int c : pm.f[f]) {
            auto& a = acc[c];
            a.first += n;
            a.second += d;
            ++count[c];
            normals[c].push_back(n);
        }
    }
    std::unordered_map<int, int> moved;
    std::vector<int> order;
    for (const auto& [c, _] : acc) order.push_back(c);
    std::sort(order.begin(), order.end());
    for (int c : order) {
        const auto& a = acc[c];
        const double d = a.second / count[c];
        ON_3dVector off;
        if (free) off = direction * d;
        else {
            const ON_3dVector n = unit(a.first);
            double least = 1;
            for (const ON_3dVector& fn : normals[c]) least = std::min(least, n * fn);
            off = n * (d / std::max(0.3, least));  // a corner keeps the walls the full distance out
        }
        moved[c] = e.addPoint(pm.v[size_t(c)] + off, e.ptSrc[size_t(c)]);
    }
    std::vector<std::pair<std::vector<int>, int>> sides;
    for (size_t k = 0; k < border.size(); ++k) {
        const auto [a, b] = border[k];
        sides.push_back({{a, b, moved[b], moved[a]}, pm.parent[size_t(faceOf[k])]});
    }
    for (size_t f = 0; f < nf; ++f) {
        if (!sel(s, f)) continue;
        for (int& c : pm.f[f]) c = moved[c];
        e.mark(top, int(f));
    }
    for (auto& [F, parent] : sides) e.mark(side, e.addFace(std::move(F), parent));
    e.compact();
    (void)error;
    return true;
}

// ---- inset
bool insetFaces(PolyEdit& e, const std::vector<unsigned char>& s, double width, double depth, bool separate, int* clamped, std::string& error)
{
    PolyMesh& pm = e.pm;
    const size_t nf = pm.f.size();
    const size_t inner = e.role("inner"), ring = e.role("ring");
    int clampedN = 0;
    if (separate) {
        for (size_t f = 0; f < nf; ++f) {
            if (!sel(s, f)) continue;
            const std::vector<int> old = pm.f[f];
            const ON_3dVector n = faceNormalOf(pm, int(f));
            const ON_3dPoint centre = faceCentre(pm, int(f));
            std::vector<int> in;
            for (size_t i = 0; i < old.size(); ++i) {
                const ON_3dPoint p = pm.v[size_t(old[(i + old.size() - 1) % old.size()])], v = pm.v[size_t(old[i])],
                                 q = pm.v[size_t(old[(i + 1) % old.size()])];
                ON_3dVector off = miter(p, v, q, n, width);
                const double most = 0.95 * centre.DistanceTo(v);
                if (off.Length() > most && off.Length() > 0) {
                    off = off * (most / off.Length());
                    ++clampedN;
                }
                in.push_back(e.addPoint(v + off + n * depth, e.ptSrc[size_t(old[i])]));
            }
            pm.f[f] = in;
            e.mark(inner, int(f));
            const int parent = pm.parent[f];
            for (size_t i = 0; i < old.size(); ++i) {
                const size_t j = (i + 1) % old.size();
                e.mark(ring, e.addFace({old[i], old[j], in[j], in[i]}, parent));
            }
        }
        if (clamped) *clamped = clampedN;
        return true;
    }
    const auto ef = edgeFaces(pm);
    std::vector<int> faceOf;
    const auto border = borderDirected(pm, s, ef, &faceOf);
    std::unordered_map<int, ON_3dVector> nsum;
    std::unordered_map<int, bool> touchesOther;
    for (size_t f = 0; f < nf; ++f) {
        const bool on = sel(s, f);
        const ON_3dVector n = on ? faceNormalOf(pm, int(f)) : ON_3dVector(0, 0, 0);
        for (int c : pm.f[f]) {
            if (on) nsum[c] += n;
            else touchesOther[c] = true;
        }
    }
    std::unordered_map<int, std::vector<int>> inOf, outOf;  // border edges into and out of each point
    for (const auto& [a, b] : border) {
        outOf[a].push_back(b);
        inOf[b].push_back(a);
    }
    std::unordered_map<int, int> moved;
    std::vector<int> order;
    for (const auto& [c, _] : nsum) order.push_back(c);
    std::sort(order.begin(), order.end());
    for (int c : order) {
        const ON_3dVector n = unit(nsum[c]);
        const ON_3dPoint v = pm.v[size_t(c)];
        const bool onBorder = inOf.count(c) || outOf.count(c);
        if (!onBorder) {
            if (!touchesOther.count(c)) pm.v[size_t(c)] = v + n * depth;  // inside the region: it only moves
            continue;
        }
        ON_3dVector off(0, 0, 0);
        double shortest = 1e300;
        if (inOf[c].size() == 1 && outOf[c].size() == 1) {
            const ON_3dPoint p = pm.v[size_t(inOf[c][0])], q = pm.v[size_t(outOf[c][0])];
            off = miter(p, v, q, n, width);
            shortest = std::min(p.DistanceTo(v), q.DistanceTo(v));
        } else {
            ON_3dVector sum(0, 0, 0);
            for (int p : inOf[c]) {
                sum += unit(ON_CrossProduct(n, unit(v - pm.v[size_t(p)])));
                shortest = std::min(shortest, v.DistanceTo(pm.v[size_t(p)]));
            }
            for (int q : outOf[c]) {
                sum += unit(ON_CrossProduct(n, unit(pm.v[size_t(q)] - v)));
                shortest = std::min(shortest, v.DistanceTo(pm.v[size_t(q)]));
            }
            off = unit(sum) * width;
        }
        const double most = 0.95 * shortest;
        if (off.Length() > most && off.Length() > 0) {
            off = off * (most / off.Length());
            ++clampedN;
        }
        moved[c] = e.addPoint(v + off + n * depth, e.ptSrc[size_t(c)]);
    }
    std::vector<std::pair<std::vector<int>, int>> rings;
    for (size_t k = 0; k < border.size(); ++k) {
        const auto [a, b] = border[k];
        rings.push_back({{a, b, moved[b], moved[a]}, pm.parent[size_t(faceOf[k])]});
    }
    for (size_t f = 0; f < nf; ++f) {
        if (!sel(s, f)) continue;
        for (int& c : pm.f[f])
            if (const auto it = moved.find(c); it != moved.end()) c = it->second;
        e.mark(inner, int(f));
    }
    for (auto& [F, parent] : rings) e.mark(ring, e.addFace(std::move(F), parent));
    e.compact();
    if (clamped) *clamped = clampedN;
    (void)error;
    return true;
}

// ---- bevel
std::vector<EdgeKey> regionBorderEdges(const PolyMesh& pm, const std::vector<unsigned char>& s)
{
    std::vector<EdgeKey> out;
    const auto ef = edgeFaces(pm);
    std::set<EdgeKey> seen;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        if (!sel(s, f)) continue;
        const auto& F = pm.f[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = F[(i + 1) % F.size()];
            const auto& fs = ef.at(ukey(a, b));
            if (fs.size() != 2) continue;
            const int g = fs[0] == int(f) ? fs[1] : fs[0];
            if (!sel(s, size_t(g)) && seen.insert(edgeKey(a, b)).second) out.push_back(edgeKey(a, b));
        }
    }
    return out;
}

bool bevelEdges(PolyEdit& e, const std::vector<EdgeKey>& edgesIn, double width, int* done, std::string& error)
{
    PolyMesh& pm = e.pm;
    const auto ef = edgeFaces(pm);
    std::unordered_set<unsigned long long> S;
    std::unordered_set<int> involved;
    for (const EdgeKey& k : edgesIn) {
        const auto it = ef.find(ukey(k.first, k.second));
        if (it == ef.end() || it->second.size() != 2) continue;
        S.insert(ukey(k.first, k.second));
        involved.insert(k.first);
        involved.insert(k.second);
    }
    if (done) *done = int(S.size());
    if (S.empty()) {
        error = "none of the edges given lies between two faces: nothing to bevel";
        return false;
    }
    const size_t nf = pm.f.size();
    // Pass 1: each corner at a point of a bevelled edge gets its new point.
    std::vector<std::vector<int>> cornerNew(nf);
    std::map<std::pair<int, int>, int> slid;  // (point, other end) -> the point slid along that edge
    auto slide = [&](int v, int other) {
        const auto k = std::make_pair(v, other);
        if (const auto it = slid.find(k); it != slid.end()) return it->second;
        const ON_3dPoint a = pm.v[size_t(v)], b = pm.v[size_t(other)];
        const double len = a.DistanceTo(b);
        const double t = len > 0 ? std::min(width, 0.45 * len) / len : 0;
        const int p = e.addPoint(a + (b - a) * t, e.ptSrc[size_t(v)]);
        slid[k] = p;
        return p;
    };
    std::unordered_map<int, int> keepers;
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int> F = pm.f[f];
        cornerNew[f].assign(F.size(), -1);
        for (size_t i = 0; i < F.size(); ++i) {
            const int v = F[i];
            if (!involved.count(v)) continue;
            const int p = F[(i + F.size() - 1) % F.size()], q = F[(i + 1) % F.size()];
            const bool sp = S.count(ukey(p, v)) != 0, sn = S.count(ukey(v, q)) != 0;
            if (sp && sn) {
                const ON_3dPoint P = pm.v[size_t(p)], V = pm.v[size_t(v)], Q = pm.v[size_t(q)];
                const ON_3dVector u1 = unit(P - V), u2 = unit(Q - V);
                const double sinT = ON_CrossProduct(u1, u2).Length();
                ON_3dVector off = sinT > 1e-6 ? (u1 + u2) * (width / sinT) : ON_3dVector(0, 0, 0);
                const double most = 0.45 * std::min(P.DistanceTo(V), Q.DistanceTo(V)) * 2;
                if (off.Length() > most && off.Length() > 0) off = off * (most / off.Length());
                cornerNew[f][i] = e.addPoint(V + off, e.ptSrc[size_t(v)]);
            } else if (sp) cornerNew[f][i] = slide(v, q);
            else if (sn) cornerNew[f][i] = slide(v, p);
            else ++keepers[v];
        }
    }
    // Pass 2: the faces with their new corners (a face that keeps the point gets the points slid along its edges).
    const std::vector<std::vector<int>> orig = pm.f;
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int>& F = orig[f];
        std::vector<int> G;
        for (size_t i = 0; i < F.size(); ++i) {
            const int v = F[i];
            if (cornerNew[f][i] >= 0) {
                G.push_back(cornerNew[f][i]);
                continue;
            }
            if (!involved.count(v)) {
                G.push_back(v);
                continue;
            }
            const int p = F[(i + F.size() - 1) % F.size()], q = F[(i + 1) % F.size()];
            const auto before = slid.find({v, p}), after = slid.find({v, q});
            const bool some = before != slid.end() || after != slid.end();
            if (before != slid.end()) G.push_back(before->second);
            if (keepers[v] >= 2 || !some) G.push_back(v);
            if (after != slid.end()) G.push_back(after->second);
        }
        pm.f[f] = G;
    }
    const size_t strip = e.role("strip"), corner = e.role("corner");
    // The new point face f got at its corner on point v (-1: none).
    auto newAt = [&](int f, int v) {
        const auto& F = orig[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i)
            if (F[i] == v) return cornerNew[size_t(f)][i];
        return -1;
    };
    auto runs = [&](int f, int a, int b) {
        const auto& F = orig[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i)
            if (F[i] == a && F[(i + 1) % F.size()] == b) return true;
        return false;
    };
    // Strips: one per edge, between the corners its two faces got at its ends.
    std::vector<unsigned long long> keys(S.begin(), S.end());
    std::sort(keys.begin(), keys.end());
    std::vector<std::pair<std::vector<int>, int>> made;
    for (unsigned long long k : keys) {
        int a = int(k >> 32), b = int(k & 0xffffffffu);
        const auto& fs = ef.at(k);
        int A = fs[0], B = fs[1];
        if (!runs(A, a, b)) std::swap(A, B);
        if (!runs(A, a, b)) std::swap(a, b);
        if (!runs(A, a, b)) continue;  // the two faces run the same way along it: no strip
        std::vector<int> q = {newAt(A, b), newAt(A, a), newAt(B, a), newAt(B, b)};
        if (std::find(q.begin(), q.end(), -1) != q.end()) continue;
        std::vector<int> clean;
        for (int x : q)
            if (std::find(clean.begin(), clean.end(), x) == clean.end()) clean.push_back(x);
        if (clean.size() >= 3) made.push_back({clean, pm.parent[size_t(A)]});
    }
    for (auto& [F, parent] : made) e.mark(strip, e.addFace(std::move(F), parent));
    // Corners: where the new points round a point are three or more, a face closes the gap between the strips.
    std::unordered_map<int, std::vector<int>> facesAt;
    for (size_t f = 0; f < nf; ++f)
        for (int c : orig[f])
            if (involved.count(c)) facesAt[c].push_back(int(f));
    std::vector<int> inv(involved.begin(), involved.end());
    std::sort(inv.begin(), inv.end());
    for (int v : inv) {
        std::vector<int> ring;
        ON_3dVector n(0, 0, 0);
        for (int f : facesAt[v]) {
            PolyMesh one;
            one.v = pm.v;
            one.f = {orig[size_t(f)]};
            n += faceNormalOf(one, 0);
            const int c = newAt(f, v);
            if (c >= 0 && std::find(ring.begin(), ring.end(), c) == ring.end()) ring.push_back(c);
        }
        if (keepers[v] >= 2) ring.push_back(v);
        if (ring.size() < 3) continue;
        n = unit(n);
        ON_3dPoint c(0, 0, 0);
        for (int x : ring) c += pm.v[size_t(x)];
        c = c / double(ring.size());
        ON_3dVector ax = pm.v[size_t(ring[0])] - c;
        ax = unit(ax - n * (ax * n));
        const ON_3dVector ay = ON_CrossProduct(n, ax);
        std::sort(ring.begin(), ring.end(), [&](int x, int y) {
            const ON_3dVector dx = pm.v[size_t(x)] - c, dy = pm.v[size_t(y)] - c;
            return std::atan2(dx * ay, dx * ax) < std::atan2(dy * ay, dy * ax);
        });
        e.mark(corner, e.addFace(ring, pm.parent[size_t(facesAt[v][0])]));
    }
    e.compact();
    return true;
}

}  // namespace dn

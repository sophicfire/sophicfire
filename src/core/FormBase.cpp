// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FORMUSE: a form language on a real base (FormBase.h).
#include "core/FormBase.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "core/Likeness.h"
#include "core/MeshSubDParts.h"
#include "core/PointsFromObjects.h"
#include "core/SectionCage.h"
#include "core/SubD.h"

namespace dn::form {

namespace {

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

std::vector<int> intsOf(const std::string& text)
{
    std::vector<int> out;
    std::string cur;
    for (char c : text + ",") {
        if (c == ',') {
            if (!cur.empty()) out.push_back(std::atoi(cur.c_str()));
            cur.clear();
        } else if (c != ' ') {
            cur += c;
        }
    }
    return out;
}

// Chains of a graph whose points have at most two neighbours (a line's points): each walked from an end (or anywhere on
// a cycle).
void chainsOf(const std::map<int, std::vector<int>>& adj, std::vector<std::vector<int>>& chains, std::vector<bool>& closed)
{
    std::set<int> seen;
    auto walk = [&](int start) {
        std::vector<int> c{start};
        seen.insert(start);
        int prev = -1, at = start;
        for (;;) {
            int next = -1;
            for (int n : adj.at(at))
                if (n != prev && !seen.count(n)) {
                    next = n;
                    break;
                }
            if (next < 0) break;
            c.push_back(next);
            seen.insert(next);
            prev = at, at = next;
        }
        bool cyc = false;
        if (c.size() > 2)
            for (int n : adj.at(c.back()))
                if (n == c.front()) cyc = true;
        chains.push_back(c);
        closed.push_back(cyc);
    };
    for (const auto& [v, ns] : adj)
        if (!seen.count(v) && ns.size() == 1) walk(v);
    for (const auto& [v, ns] : adj)
        if (!seen.count(v)) walk(v);
}

}  // namespace

std::vector<BaseLoop> baseLoopsOf(const ON_SubD& subd, const std::vector<std::pair<std::string, std::string>>& userStrings)
{
    std::vector<BaseLoop> out;
    CageSpec spec;
    bool hasSpec = false;
    std::string why;
    for (const auto& [k, v] : userStrings)
        if (k == "SectionCage") hasSpec = parseCageWords(v, spec, why);
    const SubDNumbering num = subdNumbering(subd);
    for (const auto& [k, v] : userStrings) {
        if (k.rfind("cage.loop.", 0) != 0) continue;
        BaseLoop L;
        L.name = k.substr(10);
        std::map<int, std::vector<int>> adj;
        for (int e : intsOf(v)) {
            if (e < 0 || e >= int(num.edges.size())) continue;
            const auto [a, b] = num.edges[size_t(e)];
            adj[a].push_back(b);
            adj[b].push_back(a);
        }
        if (adj.empty()) continue;
        std::vector<std::vector<int>> chains;
        std::vector<bool> closed;
        chainsOf(adj, chains, closed);
        for (size_t c = 0; c < chains.size(); ++c) {
            std::vector<ON_3dPoint> pts;
            for (int p : chains[c]) {
                if (p < 0 || p >= int(num.vertexIds.size())) continue;
                if (const ON_SubDVertex* sv = subd.VertexFromId(num.vertexIds[size_t(p)])) pts.push_back(sv->SurfacePoint());
            }
            if (pts.size() >= 2) {
                L.chains.push_back(std::move(pts));
                L.closed.push_back(closed[c]);
            }
        }
        if (L.chains.empty()) continue;
        L.rim = L.name.size() > 4 && L.name.compare(L.name.size() - 4, 4, ".rim") == 0;
        if (hasSpec)
            for (const CageCrease& c : spec.creases)
                if (lowered(c.name) == lowered(L.name)) {
                    L.ring = c.station;
                    L.soft = c.soft;
                    L.tight = c.tight > 0 ? c.tight : (spec.support > 0 ? spec.support : 0);
                }
        if (!hasSpec) L.ring = L.chains.size() == 1 && L.closed.front();
        out.push_back(std::move(L));
    }
    return out;
}

std::vector<BaseLoop> baseLoopsOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return {};
    const ON_SubD* s = ON_SubD::Cast(o->geometry.get());
    if (!s) return {};
    return baseLoopsOf(*s, o->userStrings);
}

std::vector<ON_3dPoint> loopPath(const BaseLoop& loop, const ON_Brep* body, bool& closed)
{
    closed = false;
    if (loop.chains.empty()) return {};
    // The longest closed chain as it is.
    int best = -1;
    for (size_t i = 0; i < loop.chains.size(); ++i)
        if (loop.closed[i] && (best < 0 || loop.chains[i].size() > loop.chains[size_t(best)].size())) best = int(i);
    if (best >= 0) {
        closed = true;
        return loop.chains[size_t(best)];
    }
    // A lengthwise line: its two longest open chains (mirror images) joined across the ends, the joins pulled onto the body.
    std::vector<size_t> order(loop.chains.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return loop.chains[a].size() > loop.chains[b].size(); });
    std::vector<ON_3dPoint> a = loop.chains[order[0]];
    if (order.size() < 2) return a;
    std::vector<ON_3dPoint> b = loop.chains[order[1]];
    // b runs the same way as a (start near start): reversed, so a then b closes a ring.
    if (a.front().DistanceTo(b.back()) < a.front().DistanceTo(b.front())) std::reverse(b.begin(), b.end());
    auto join = [&](const ON_3dPoint& p, const ON_3dPoint& q, std::vector<ON_3dPoint>& into) {
        const int n = 8;
        for (int k = 1; k < n; ++k) {
            ON_3dPoint m = p + (q - p) * (double(k) / n);
            ON_3dPoint on;
            if (body && closestPointOn(*body, m, on)) m = on;
            into.push_back(m);
        }
    };
    std::vector<ON_3dPoint> path = a;
    join(a.back(), b.back(), path);
    for (size_t i = b.size(); i-- > 0;) path.push_back(b[i]);
    join(b.front(), a.front(), path);
    closed = true;
    return path;
}

std::shared_ptr<const ON_Geometry> baseAsNurbs(const ON_SubD& subd, double tol, std::string& why, bool merge, SubDToBrepStats* stats)
{
    std::unique_ptr<ON_Brep> b = subdToBrep(subd, tol, nullptr, &why, merge, stats);
    if (!b) return nullptr;
    return std::shared_ptr<const ON_Geometry>(b.release());
}

double loopKept(const ON_Geometry& result, const BaseLoop& loop, double within)
{
    int on = 0, all = 0;
    for (const auto& c : loop.chains)
        for (const ON_3dPoint& p : c) {
            ON_3dPoint q;
            ++all;
            if (closestPointOn(result, p, q) && q.DistanceTo(p) <= within) ++on;
        }
    return all ? double(on) / all : 0;
}

BaseLikeness likenessToBase(const ON_Geometry& base, const ON_Geometry& result)
{
    BaseLikeness out;
    Document doc;
    const ObjectId b = doc.add(base), r = doc.add(result);
    if (!b || !r) return out.why = "the shapes could not be measured", out;
    LikenessRequest q;
    q.ours = {r};
    q.ref = {b};
    q.halfAxis = -1;
    q.resolution = 240;
    q.turns = false;
    const LikenessResult res = measureLikeness(doc, q);
    if (!res.why.empty()) return out.why = res.why, out;
    for (const LikenessView& v : res.views) {
        if (!v.ok) continue;
        out.views.push_back({v.name, v.iou});
        if (out.lowest < 0 || v.iou < out.lowest) out.lowest = v.iou, out.view = v.name;
    }
    if (out.lowest < 0) out.why = "no view could be measured";
    return out;
}

namespace {

std::string n1(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

}  // namespace

std::string testBaseLine(const std::string& which)
{
    // Stations at the outline's turns (not evenly), the same points in the same order at each, a structure line at
    // each turn sized by its radius (a tight pair where it is crisp, a soft named line where it is gentle or where a
    // later split line will go); Points=auto evens the density by the angle each span turns.
    std::string table;
    if (which == "shell") {
        // A hand-held product shell along x: the nose, the top's rise, the grip's waist, the widest, the tail's turn,
        // the end. Each half section from the top's centre round the side to the bottom's centre: top centre, top flat's
        // edge, shoulder (crisp), widest side, belt (where a split line will go), base edge (crisp), bottom, bottom centre.
        // The top rises without a dip (the waist is in plan only): check base_surface's fair_lines then finds one wobble
        // at most, and its density row passes (93 % of the area at 8-20 deg a span).
        const double st[][3] = {{0, 15, 15}, {8, 22, 20}, {30, 25, 22.5}, {62, 22.5, 23.5}, {95, 26, 24}, {120, 24, 22}, {130, 17, 17}};
        for (const auto& s : st) {
            const double w = s[1], h = s[2];
            const double p[8][2] = {{0, h}, {0.55 * w, h}, {0.9 * w, 0.92 * h}, {w, 0.6 * h}, {0.98 * w, 0.38 * h}, {0.88 * w, 0.06 * h}, {0.45 * w, 0}, {0, 0}};
            if (!table.empty()) table += "/";
            table += n1(s[0]) + ":";
            for (int i = 0; i < 8; ++i) table += (i ? ";" : "") + n1(p[i][0]) + "," + n1(p[i][1]);
        }
        return "SectionCage Axis=X Mirror=Yes Cap=Both Bulge=3 Points=auto Table=" + table +
               " Crease=shoulder@p2:tight=2.5,belt@p4:soft,base_edge@p5:tight=1.5";
    }
    if (which == "vessel") {
        // A lamp or vessel body standing on z: foot, foot ring (crisp), the lower belly, the widest, the shoulder (gentle),
        // the neck (crisp), the lip's rise, the lip (crisp). Half sections round from the plane x = 0.
        // A station where the belly turns into the shoulder (z 59: the density row asked for it there), the lip's flare
        // over 6 rather than 4 and the caps bulged 1: density good on all the area.
        const double st[][2] = {{0, 26}, {4, 28}, {20, 36}, {46, 42}, {59, 39}, {72, 33}, {84, 18}, {94, 17}, {100, 19}};
        const double c[9][2] = {{0, 1}, {0.38, 0.92}, {0.71, 0.71}, {0.92, 0.38}, {1, 0}, {0.92, -0.38}, {0.71, -0.71}, {0.38, -0.92}, {0, -1}};
        for (const auto& s : st) {
            if (!table.empty()) table += "/";
            table += n1(s[0]) + ":";
            for (int i = 0; i < 9; ++i) table += (i ? ";" : "") + n1(c[i][0] * s[1]) + "," + n1(c[i][1] * s[1]);
        }
        return "SectionCage Axis=Z Mirror=Yes Cap=Both Bulge=1 Points=auto Table=" + table +
               " Crease=foot@s1:tight=2,shoulder@s5:soft,neck@s6:tight=3,lip@s8:tight=1.5";
    }
    return {};
}

}  // namespace dn::form

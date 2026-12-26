// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptStroke (docs/commands/sculpt_ai.md, card SCULPT-AI-A): see SculptStroke.h.
#include "core/SculptStroke.h"

#include "core/SculptLevels.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

#include "core/AnnotationStyles.h"   // objectVolume
#include "core/PointsFromObjects.h"  // closestPointOn

namespace dn {

SculptStrokeRun& lastSculptStroke()
{
    static SculptStrokeRun r;
    return r;
}

namespace {

using Kind = SculptNet::Kind;

bool depthBrush(SculptBrush b)
{
    return b == SculptBrush::Clay || b == SculptBrush::Standard || b == SculptBrush::Inflate || b == SculptBrush::Crease;
}
bool grabBrush(SculptBrush b) { return b == SculptBrush::Move || b == SculptBrush::SnakeHook; }
// Card SCULPT-AI-H: the brushes that work against one plane for the whole stroke, and those that take dynamic topology
// when it is asked for.
bool planeBrush(SculptBrush b) { return b == SculptBrush::Trim || b == SculptBrush::Planar; }
bool topoBrush(SculptBrush b) { return depthBrush(b) || b == SculptBrush::Trim; }

// At most this many dabs in one stroke (a slip in Spacing or Radius would otherwise run for minutes).
constexpr int kMaxDabs = 4000;

bool alive(const SculptNet& net, size_t i) { return net.faceStart[i] < net.faceEnd[i]; }

// A closed net's volume (every side of a face shared by just one other face); false when it is open.
bool netVolume(const SculptNet& net, double& volume)
{
    std::unordered_map<unsigned long long, int> sides;
    sides.reserve(net.faces.size() * 2);
    double six = 0;
    for (const auto& F : net.faces) {
        if (F[0] < 0) continue;
        const int n = F[3] >= 0 && F[3] != F[2] ? 4 : 3;
        for (int k = 0; k < n; ++k) {
            const unsigned long long a = static_cast<unsigned long long>(F[size_t(k)]), b = static_cast<unsigned long long>(F[size_t((k + 1) % n)]);
            if (a == b) continue;
            ++sides[std::min(a, b) << 32 | std::max(a, b)];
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

ON_BoundingBox netBox(const SculptNet& net)
{
    ON_BoundingBox box;
    for (size_t i = 0; i < net.S.size(); ++i)
        if (alive(net, i)) box.Set(net.S[i], true);
    return box;
}

// The mean length of the edges at the points within `radius` of the centres (0: none there).
double edgeLengthNear(const SculptNet& net, const std::vector<ON_3dPoint>& centres, double radius)
{
    std::vector<char> seen(net.P.size(), 0);
    double sum = 0;
    long n = 0;
    for (const auto& c : centres)
        for (int i : sculptPointsNear(net, c, radius)) {
            if (seen[size_t(i)]) continue;
            seen[size_t(i)] = 1;
            for (int k = net.ringStart[size_t(i)]; k < net.ringEnd[size_t(i)]; ++k) sum += net.S[size_t(i)].DistanceTo(net.S[size_t(net.ring[size_t(k)])]), ++n;
        }
    return n ? sum / double(n) : 0;
}

// Card SCULPT-AI-H: dynamic topology under a brush that may be smaller than the faces it is on. Such a brush has no
// point within its radius and dynamic topology would find nothing to work on: it is first run with a reach that takes in
// the face under each such centre, at a detail half that reach, again and again (each time the faces there halve) until
// points lie under the brush; then at the brush's own radius and the detail asked. Long sides are cut and nothing else
// (no side merged, no point evened out): what the stroke has built so far stays where it is.
bool refineUnder(SculptNet& net, const std::vector<ON_3dPoint>& centres, double r, double detail)
{
    if (net.kind != Kind::Mesh || !(detail > 0) || centres.empty()) return false;
    bool changed = false;
    for (int pass = 0; pass < 14; ++pass) {
        double reach = 0;
        for (const auto& c : centres) {
            if (!sculptPointsNear(net, c, r).empty()) continue;
            const auto near = sculptClosest(net, c);
            if (!near || near->distance > r) continue;  // nothing of the object is under this dab
            for (int k : near->corner)
                if (k >= 0) reach = std::max(reach, c.DistanceTo(net.S[size_t(k)]));
        }
        if (!(reach > r)) break;
        if (!sculptDynamicTopology(net, centres, reach * 1.01, std::max(detail, 0.5 * reach), nullptr, 20000, true).changed()) break;
        changed = true;
    }
    for (int pass = 0; pass < 6; ++pass) {
        if (!sculptDynamicTopology(net, centres, r, detail, nullptr, 20000, true).changed()) break;
        changed = true;
    }
    return changed;
}

// One trial of the stroke on a copy of the net.
struct Sim {
    SculptNet net;
    std::unique_ptr<ON_Geometry> made;  // a SubD or brep as last made again
    bool failed = false;                // it could not be made again
    bool dirty = false;
    int sinceMade = 0;
    bool topo = false;  // faces changed (dynamic topology)
    int dabs = 0, empty = 0, copies = 1;
    std::vector<int> slot;
    // Per given point: how far it was from the surface when the stroke came to it, and whether nothing was in reach.
    std::vector<double> away;
    std::vector<char> givenEmpty;
    // Dabs with nothing in reach: after which given point the first and last were, and the furthest from the surface.
    int emptyFrom = -1, emptyTo = -1;
    double emptyAway = 0;
    std::vector<ON_3dPoint> path;  // where the dabs were put
    double reach = 0;  // how far either side of the surface as it was the stroke can have taken it (for measuring)
};

struct Plan {
    const ON_Geometry& g;
    const SculptNet& start;
    const SculptStrokeRequest& rq;
    const ON_Plane& cplane;
    const ON_Plane& frame;
    // Where the dabs go: the place, and the given point it is (or -1) and the one before it.
    struct Target {
        ON_3dPoint at;
        int given = -1;
        int after = 0;
        // The nearest place on the object as it was, how far `at` is from it, and the triangle of the net it lies in.
        ON_3dPoint on = ON_3dPoint::UnsetPoint;
        double away = 0;
        std::optional<SculptNearest> tri;
    };
    std::vector<Target> targets;
    ON_3dVector by = ON_3dVector::ZeroVector;  // Move, SnakeHook
    double detail = 0;                         // SnakeHook's face size
    int every = 1;                             // a SubD or brep made again after this many dabs
    // Card SCULPT-AI-H: the stroke's plane (Trim, Planar), Trim filling instead of cutting, and whether the faces are
    // refined under the brush (Clay, Standard, Inflate, Crease, Trim).
    bool hasPlane = false;
    ON_3dPoint planeAt = ON_3dPoint::Origin;
    ON_3dVector planeN = ON_3dVector::ZAxis;
    bool fill = false;
    bool topo = false;
    double polishSpread = 0;  // Polish: how far the face's points lay from its plane, at most
};

SculptSettings settingsOf(const SculptStrokeRequest& rq, double strength)
{
    SculptSettings s;
    s.brush = rq.brush;
    s.radius = rq.radius;
    s.strength = strength;
    s.falloff = rq.falloff;
    s.invert = false;
    s.symX = rq.symX, s.symY = rq.symY, s.symZ = rq.symZ;
    s.symFrame = rq.symFrame;
    s.spacing = rq.spacing;
    s.dynTopo = rq.dynTopo;
    s.detail = rq.detail;
    s.polishAngle = rq.angle;
    return s;
}

// Where a place of the start net (a triangle's corners and weights) is in a trial's net.
ON_3dPoint placeIn(const SculptNet& net, const SculptNearest& at)
{
    ON_3dVector p(0, 0, 0);
    for (size_t k = 0; k < 3; ++k) p += ON_3dVector(net.S[size_t(at.corner[k])]) * at.weight[k];
    return ON_3dPoint(p);
}

// Where a dab aimed at `t` goes in a trial: with On=Surface the place on the object it was brought to, carried along
// with the surface as the stroke so far has moved it (so the brush rides on what it has raised, and does not slide off
// sideways to whatever is nearest); with On=Space the point itself.
ON_3dPoint centreOf(const Plan& pl, const Sim& sim, const Plan::Target& t)
{
    if (!pl.rq.onSurface || !t.tri) return t.at;
    // (With dynamic topology too: a stroke only cuts sides, so the triangle's corners are still there, and they are
    // carried as any point is. Where the surface now meets the normal is not asked: a brush riding on its own crest
    // climbs higher with every dab.)
    return t.on + (placeIn(sim.net, *t.tri) - placeIn(pl.start, *t.tri));
}

// The nearest place on the object, and how far `p` is from it.
ON_3dPoint nearestOn(const ON_Geometry& g, const SculptNet& net, const ON_Geometry* made, const ON_3dPoint& p, double& away)
{
    const auto c = sculptClosest(net, p);
    away = c ? c->distance : 0;
    ON_3dPoint at = c ? c->point : p;
    // A surface's net is of its control points' places: the surface itself is asked.
    if (net.kind == Kind::Brep) {
        ON_3dPoint q;
        if (closestPointOn(made ? *made : g, p, q)) at = q, away = q.DistanceTo(p);
    }
    return at;
}

// The points moved since the last time put through: normals, places and the tree brought up to date. A mesh at once; a
// SubD or brep by making it again (every few dabs on a big one, and when `now`).
void refresh(const Plan& pl, Sim& sim, const std::vector<int>& moved, bool now)
{
    if (sim.net.kind == Kind::Mesh) {
        if (moved.empty()) return;
        sculptRefresh(sim.net, &moved);
        sculptRefit(sim.net, &moved);
        return;
    }
    sim.dirty = sim.dirty || !moved.empty();
    if (!sim.dirty) return;
    if (!now && ++sim.sinceMade < pl.every) return;
    auto made = sculptRebuild(sim.net.kind == Kind::Brep || !sim.made ? pl.g : *sim.made, sim.net);
    if (!made) {
        sim.failed = true;
        return;
    }
    sculptRefresh(sim.net, nullptr, made.get());
    sculptRefit(sim.net, nullptr);
    sim.made = std::move(made);
    sim.sinceMade = 0;
    sim.dirty = false;
}

// A dab and its symmetric copies, worked out from the same state and applied together (as Sculpt does).
std::vector<SculptDab> dab(const Plan& pl, Sim& sim, const SculptSettings& st, bool invert, const ON_3dPoint& c, const ON_3dVector& drag,
                           std::vector<int>& moved)
{
    SculptDab first{c, drag, false};
    if (pl.hasPlane) first.hasPlane = true, first.planeAt = pl.planeAt, first.planeNormal = pl.planeN;
    const auto copies = sculptSymmetric(first, st, pl.cplane, pl.frame);
    sim.copies = int(copies.size());
    SculptStep step;
    for (const auto& d : copies) sculptDab(sim.net, st, pl.rq.brush, invert, d, step, sim.slot);
    for (int p : step.points) sim.slot[size_t(p)] = -1;
    moved = sculptApply(sim.net, step);
    return copies;
}

void noteReach(Sim& sim, const Plan::Target& t, const ON_3dPoint& at, double away, bool nothing)
{
    ++sim.dabs;
    sim.path.push_back(at);
    if (t.given >= 0) sim.away[size_t(t.given)] = away, sim.givenEmpty[size_t(t.given)] = nothing ? 1 : 0;
    if (!nothing) return;
    ++sim.empty;
    if (sim.emptyFrom < 0) sim.emptyFrom = t.after;
    sim.emptyTo = t.after;
    sim.emptyAway = std::max(sim.emptyAway, away);
}

// `strength`: the brush's; `gain`: Move's share of By at the brush's middle (0: from the strength, as Sculpt).
Sim simulate(const Plan& pl, double strength, bool invert, double gain)
{
    const SculptStrokeRequest& rq = pl.rq;
    Sim sim;
    sim.net = sculptCopy(pl.start);
    sim.slot.assign(sim.net.P.size(), -1);
    sim.away.assign(rq.points.size(), 0);
    sim.givenEmpty.assign(rq.points.size(), 0);
    SculptSettings st = settingsOf(rq, strength);
    const double r = rq.radius;
    std::vector<int> moved;
    sim.reach = 4 * (r + (rq.depth ? std::abs(*rq.depth) : 0.0));

    if (rq.brush == SculptBrush::Move) {
        // The points under the brush where it takes hold follow By, each by its falloff (Sculpt's Move).
        const double away = pl.targets[0].away;
        const ON_3dPoint c0 = centreOf(pl, sim, pl.targets[0]);
        const auto copies = sculptSymmetric({c0, pl.by, false}, st, pl.cplane, pl.frame);
        sim.copies = int(copies.size());
        const double g = gain > 0 ? gain : std::min(strength, 100.0) / 50;
        SculptStep step;
        std::vector<int> at(sim.net.P.size(), -1);
        bool any = false;
        for (size_t k = 0; k < copies.size(); ++k)
            for (int p : sculptPointsNear(sim.net, copies[k].centre, r)) {
                if (k == 0) any = true;
                const double t = 1 - sim.net.S[size_t(p)].DistanceTo(copies[k].centre) / r;
                const double w = sculptFalloffValue(t, rq.falloff, 0) * g * (1 - std::clamp(double(sim.net.mask[size_t(p)]), 0.0, 1.0));
                if (!(w > 0)) continue;
                if (at[size_t(p)] < 0) {
                    at[size_t(p)] = int(step.points.size());
                    step.points.push_back(p);
                    step.delta.push_back(ON_3dVector::ZeroVector);
                    step.maskDelta.push_back(0.f);
                }
                step.delta[size_t(at[size_t(p)])] += copies[k].drag * w;
            }
        noteReach(sim, pl.targets[0], c0, away, !any);
        moved = sculptApply(sim.net, step);
        refresh(pl, sim, moved, true);
        return sim;
    }

    if (rq.brush == SculptBrush::SnakeHook || rq.brush == SculptBrush::Twist) {
        // Brushes that go by how far the brush moved: one dab a step, halfway along it (Sculpt's).
        const bool topo = rq.brush == SculptBrush::SnakeHook && rq.dynTopo && sim.net.kind == Kind::Mesh && pl.detail > 0;
        // (Sculpt: SnakeHook's own curve pulls a hair once new points are made under it; a smooth one pulls a tube.)
        if (topo && st.falloff == SculptFalloff::Brush) st.falloff = SculptFalloff::Smooth;
        const bool follow = rq.brush == SculptBrush::Twist && rq.onSurface;  // Twist stays on the surface; SnakeHook leaves it
        ON_3dPoint last;
        ON_3dVector shift = ON_3dVector::ZeroVector;  // SnakeHook: the way goes on from where the first point was brought to
        for (size_t k = 0; k < pl.targets.size(); ++k) {
            const Plan::Target& t = pl.targets[k];
            const double away = t.away;
            const ON_3dPoint c = follow || (k == 0 && rq.onSurface) ? centreOf(pl, sim, t) : t.at + shift;
            if (k == 0) {
                last = c;
                if (!follow) shift = c - t.at;
                noteReach(sim, t, c, away, sculptPointsNear(sim.net, c, r).empty());
                continue;
            }
            const ON_3dVector delta = c - last;
            if (delta.Length() <= 1e-12 * (1 + r)) continue;
            const ON_3dPoint mid = last + 0.5 * delta;
            noteReach(sim, t, mid, rq.brush == SculptBrush::Twist ? away : 0, sculptPointsNear(sim.net, mid, r).empty());
            const auto copies = dab(pl, sim, st, invert, mid, delta, moved);
            refresh(pl, sim, moved, false);
            if (topo && !moved.empty()) {
                std::vector<ON_3dPoint> centres;
                for (const auto& d : copies) centres.push_back(d.centre), centres.push_back(d.centre + 0.5 * d.drag);
                const auto res = sculptDynamicTopology(sim.net, centres, r, pl.detail, &moved);
                if (res.changed()) {
                    sim.topo = true;
                    sim.slot.assign(sim.net.P.size(), -1);
                }
            }
            last = c;
            if (sim.failed) return sim;
        }
        refresh(pl, sim, {}, true);
        return sim;
    }

    // The others: a dab at each place along the stroke.
    const bool topo = pl.topo && sim.net.kind == Kind::Mesh && pl.detail > 0;
    for (const Plan::Target& t : pl.targets) {
        const double away = t.away;
        const ON_3dPoint c = centreOf(pl, sim, t);
        std::vector<ON_3dPoint> centres;
        // Card SCULPT-AI-H: after each dab the faces it stretched are brought back to the detail size (they were
        // brought to it under the whole stroke before the first).
        if (topo)
            for (const auto& d : sculptSymmetric({c, ON_3dVector::ZeroVector, false}, st, pl.cplane, pl.frame)) centres.push_back(d.centre);
        noteReach(sim, t, c, away, sculptPointsNear(sim.net, c, r).empty());
        dab(pl, sim, st, invert, c, ON_3dVector::ZeroVector, moved);
        refresh(pl, sim, moved, false);
        // (Sides are only cut, never merged: every point the stroke goes by stays.)
        if (topo && !moved.empty() && sculptDynamicTopology(sim.net, centres, r, pl.detail, &moved, 20000, true).changed()) sim.topo = true, sim.slot.assign(sim.net.P.size(), -1);
        if (sim.failed) return sim;
    }
    refresh(pl, sim, {}, true);
    return sim;
}

// The sides of the faces under the centres: their mean and their longest length.
void edgesUnder(const SculptNet& net, const std::vector<ON_3dPoint>& centres, double& mean, double& longest)
{
    double sum = 0;
    long n = 0;
    mean = longest = 0;
    const size_t step = std::max<size_t>(1, centres.size() / 200);
    for (size_t i = 0; i < centres.size(); i += step) {
        const auto near = sculptClosest(net, centres[i]);
        if (!near) continue;
        for (int k = 0; k < 3; ++k) {
            const int a = near->corner[size_t(k)], b = near->corner[size_t((k + 1) % 3)];
            if (a < 0 || b < 0) continue;
            const double len = net.S[size_t(a)].DistanceTo(net.S[size_t(b)]);
            sum += len, ++n, longest = std::max(longest, len);
        }
    }
    mean = n ? sum / double(n) : 0;
}

// Card SCULPT-AI-H, Line through SculptStroke: the whole groove at once, since the whole line is known. Every point
// within half the width of the stroke's line goes down along its own normal by depth x (1 - across / half width): a V,
// sharp at the bottom and at both rims. On a mesh the faces are first made to fit it (unless DynamicTopology=No): where
// the faces are much larger than the groove they are brought down to about its width; then the points nearest the
// stroke's line are slid along the surface onto it and every side of a face that still crosses it is cut in two there,
// and the same at the two rims. So the bottom and the rims are rows of points joined by sides, and the groove has the
// depth and the width asked however the faces lay before.
struct LineMade {
    double depth = 0, width = 0;  // as made: the deepest point; the width between the rims
    int onLine = 0, onRims = 0;   // points on the groove's bottom line and on its rims
    int lowered = 0;
    double detail = 0;            // the faces were brought down to this first (0: not)
    bool cut = false;             // the faces were cut to the line and the rims
    ON_BoundingBox where;
    std::vector<int> points;      // the groove's points: those lowered and those on its rims
};

Sim simulateLine(const Plan& pl, LineMade& made)
{
    const SculptStrokeRequest& rq = pl.rq;
    Sim sim;
    sim.net = sculptCopy(pl.start);
    SculptNet& net = sim.net;
    sim.away.assign(rq.points.size(), 0);
    sim.givenEmpty.assign(rq.points.size(), 0);
    const SculptSettings st = settingsOf(rq, 50);
    const double hw = rq.radius, depth = -*rq.depth;  // positive: in
    const bool mesh = net.kind == Kind::Mesh, fit = mesh && rq.dynTopo;
    sim.reach = 4 * (hw + std::abs(depth));
    // The stroke's lines on the surface as it is: the stroke's own and one a symmetric copy.
    std::vector<std::vector<ON_3dPoint>> lines;
    std::vector<ON_3dPoint> all;
    for (const Plan::Target& t : pl.targets) {
        const ON_3dPoint c = rq.onSurface ? t.on : t.at;
        const auto copies = sculptSymmetric({c, ON_3dVector::ZeroVector, false}, st, pl.cplane, pl.frame);
        lines.resize(copies.size());
        for (size_t k = 0; k < copies.size(); ++k) lines[k].push_back(copies[k].centre), all.push_back(copies[k].centre);
        const auto near = sculptClosest(net, c);
        noteReach(sim, t, c, t.away, !near || near->distance > hw);
    }
    sim.copies = int(lines.size());
    double meanEdge = 0, longest = 0;
    edgesUnder(net, all, meanEdge, longest);
    if (fit) {
        made.detail = pl.detail > 0 ? pl.detail : meanEdge > 4 * hw ? 2 * hw : 0.0;
        if (made.detail > 0 && refineUnder(net, all, hw + made.detail, made.detail)) {
            sim.topo = true;
            edgesUnder(net, all, meanEdge, longest);
        }
    }
    // Each point near the lines: how far across from the nearest of them, which way, and on which side.
    struct Across {
        double x = 1e300;
        ON_3dVector v = ON_3dVector::ZeroVector;  // from the line to the point, along the surface
        int side = 0;                              // +1 / -1: left or right of the line; 0: on it, or past its ends
        bool inner = false;                        // beside the line itself, not round one of its ends
        int line = -1;
    };
    std::vector<Across> ac(net.P.size());
    std::vector<int> near;
    const double reach = hw + 2 * longest + 1e-9;
    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        const int last = int(line.size()) - 1;
        for (int k = 0; k <= last; ++k)
            for (int i : sculptPointsNear(net, line[size_t(k)], reach)) {
                const size_t u = size_t(i);
                if (!alive(net, u)) continue;
                Across& a = ac[u];
                if (!(a.x < 1e299)) near.push_back(i);
                auto take = [&](const ON_3dPoint& q, const ON_3dVector& along, bool inner) {
                    ON_3dVector v = net.S[u] - q;
                    v -= net.N[u] * (v * net.N[u]);
                    const double x = v.Length();
                    if (!(x < a.x)) return;
                    a.x = x, a.v = v, a.inner = inner, a.line = int(li);
                    const double s = v * ON_CrossProduct(along, net.N[u]);
                    a.side = !inner || x <= 0 ? 0 : s > 0 ? 1 : s < 0 ? -1 : 0;
                };
                if (last == 0) take(line[0], ON_3dVector::ZeroVector, false);
                for (int seg : {k - 1, k}) {
                    if (seg < 0 || seg >= last) continue;
                    ON_3dVector d = line[size_t(seg) + 1] - line[size_t(seg)];
                    const double len2 = d * d;
                    if (!(len2 > 0)) continue;
                    const double s = ((net.S[u] - line[size_t(seg)]) * d) / len2;
                    const bool inner = !(seg == 0 && s <= 0) && !(seg == last - 1 && s >= 1);
                    take(line[size_t(seg)] + d * std::clamp(s, 0.0, 1.0), d, inner);
                }
            }
    }
    std::vector<int> moved;
    // (Quads first into triangles: a quad cut at a side gets a new side across it, which may cross the line itself.)
    if (fit && sculptTriangulateAt(net, near) > 0) sim.topo = true;
    if (fit) {
        auto edgeAt = [&](size_t u) {
            double sum = 0;
            int n = 0;
            for (int k = net.ringStart[u]; k < net.ringEnd[u]; ++k) sum += net.S[u].DistanceTo(net.S[size_t(net.ring[size_t(k)])]), ++n;
            return n ? sum / n : 0.0;
        };
        // Slides the points close to `target` across onto it; then cuts the sides that still cross it.
        auto bring = [&](double target, int& count) {
            SculptStep step;
            std::vector<int> order = near;
            std::sort(order.begin(), order.end(), [&](int a, int b) { return std::abs(ac[size_t(a)].x - target) < std::abs(ac[size_t(b)].x - target); });
            std::vector<ON_3dPoint> to(net.P.size(), ON_3dPoint::UnsetPoint);
            for (int i : order) {
                const size_t u = size_t(i);
                Across& a = ac[u];
                const double off = a.x - target, e = edgeAt(u);
                if (off == 0 || !(e > 0) || std::abs(off) >= 0.2 * e) continue;
                if (net.mask[u] > 0 || (target == 0 && !a.inner)) continue;
                ON_3dVector dir = a.v;
                if (!dir.Unitize()) continue;
                const ON_3dPoint goal = net.S[u] - dir * off;
                bool taken = false;  // a neighbour is there already
                for (int k = net.ringStart[u]; k < net.ringEnd[u] && !taken; ++k) {
                    const size_t w = size_t(net.ring[size_t(k)]);
                    taken = (to[w].IsValid() ? to[w] : net.S[w]).DistanceTo(goal) < 0.25 * e;
                }
                if (taken) continue;
                to[u] = goal;
                step.points.push_back(i), step.delta.push_back(goal - net.S[u]), step.maskDelta.push_back(0.f);
                a.x = target, a.v = dir * target;
                if (target == 0) a.side = 0;
                ++count;
            }
            if (!step.points.empty()) {
                const auto went = sculptApply(net, step);
                moved.insert(moved.end(), went.begin(), went.end());
                sculptRefresh(net, &went);
            }
            std::vector<SculptEdgeCut> cuts;
            std::vector<int> lineOf;
            for (int i : near) {
                const size_t u = size_t(i);
                const Across& a = ac[u];
                for (int k = net.ringStart[u]; k < net.ringEnd[u]; ++k) {
                    const int j = net.ring[size_t(k)];
                    const Across& b = ac[size_t(j)];
                    if (j < i || !(b.x < 1e299) || a.line != b.line) continue;
                    if (target == 0) {
                        if (!a.inner || !b.inner || a.side * b.side != -1) continue;
                        // (Both beside the line, one either side of it: not two sides of a turn in it far apart.)
                        if (a.x + b.x > 1.05 * net.S[u].DistanceTo(net.S[size_t(j)])) continue;
                        cuts.push_back({i, j, a.x / (a.x + b.x)});
                    } else {
                        if (!((a.x - target) * (b.x - target) < 0) || a.side * b.side == -1) continue;
                        cuts.push_back({i, j, (target - a.x) / (b.x - a.x)});
                    }
                    lineOf.push_back(a.line);
                }
            }
            if (cuts.empty()) return;
            const auto made2 = sculptCutEdges(net, cuts);
            ac.resize(net.P.size());
            for (size_t c = 0; c < cuts.size(); ++c) {
                const int m = made2[c];
                if (m < 0) continue;
                Across& a = ac[size_t(m)];
                if (a.x < 1e299) continue;  // (the same side listed twice)
                const Across &p = ac[size_t(cuts[c].a)], &q = ac[size_t(cuts[c].b)];
                a.x = target, a.inner = true, a.line = lineOf[c];
                a.side = target == 0 ? 0 : p.side != 0 ? p.side : q.side;
                a.v = target == 0 ? ON_3dVector::ZeroVector : p.v * (1 - cuts[c].t) + q.v * cuts[c].t;
                near.push_back(m);
                ++count;
            }
            sim.topo = true;
            made.cut = true;
        };
        bring(0, made.onLine);
        bring(hw, made.onRims);
    }
    // Down.
    SculptStep step;
    double rimSum = 0;
    long rims = 0;
    std::vector<char> low(net.P.size(), 0);
    for (int i : near) {
        const size_t u = size_t(i);
        const double free = 1 - std::clamp(double(net.mask[u]), 0.0, 1.0);
        const double go = ac[u].x < hw ? depth * (1 - ac[u].x / hw) * free : 0.0;
        if (go == 0) continue;
        low[u] = 1;
        // Along the normal the surface had there before its faces were cut: after the cuts the faces round a point are of
        // unlike sizes, and on a round form the point's own normal leans (the bottom line would wander sideways).
        ON_3dVector way = net.N[u];
        if (made.cut)
            if (const auto on = sculptClosest(pl.start, net.S[u])) {
                ON_3dVector n(0, 0, 0);
                for (size_t k = 0; k < 3; ++k)
                    if (on->corner[k] >= 0) n += pl.start.N[size_t(on->corner[k])] * on->weight[k];
                if (n.Unitize()) way = n;
            }
        step.points.push_back(i), step.delta.push_back(way * -go), step.maskDelta.push_back(0.f);
        ++made.lowered;
        if (std::abs(go) > std::abs(made.depth)) made.depth = go;
        made.where.Set(net.S[u] - way * go, true);
    }
    // The width as made: between the first points either side that stayed where they were.
    std::vector<char> counted(net.P.size(), 0);
    for (int i : near) {
        const size_t u = size_t(i);
        if (!low[u]) continue;
        for (int k = net.ringStart[u]; k < net.ringEnd[u]; ++k) {
            const size_t w = size_t(net.ring[size_t(k)]);
            if (!low[w] && !counted[w] && ac[w].x < 1e299 && net.mask[w] <= 0) rimSum += ac[w].x, ++rims, counted[w] = 1;
        }
    }
    made.width = rims ? 2 * rimSum / double(rims) : 2 * hw;
    for (int i : near)
        if (low[size_t(i)] || counted[size_t(i)]) made.points.push_back(i);
    if (!step.points.empty()) {
        const auto went = sculptApply(net, step);
        moved.insert(moved.end(), went.begin(), went.end());
    }
    std::sort(moved.begin(), moved.end());
    moved.erase(std::unique(moved.begin(), moved.end()), moved.end());
    refresh(pl, sim, moved, true);
    return sim;
}

// Card SCULPT-AI-H: the sharpest turn of a mesh net's surface at the points within `radius` of `centres`: the largest
// angle between two of the faces round one point, where, and the length the turn is made within (the faces round it).
SculptStrokeReport::Edge sharpestTurn(const SculptNet& net, const std::vector<ON_3dPoint>& centres, double radius, const std::vector<int>* given = nullptr)
{
    SculptStrokeReport::Edge out;
    if (net.kind != Kind::Mesh) return out;
    // The points under the stroke (or those given), and of the faces only those with every corner among them (a face that
    // reaches out of the brush belongs to what the stroke left as it was).
    std::vector<char> under(net.P.size(), 0);
    std::vector<int> points;
    if (given) {
        for (int i : *given)
            if (i >= 0 && size_t(i) < under.size() && !under[size_t(i)]) under[size_t(i)] = 1, points.push_back(i);
    } else
        for (const auto& c : centres)
            for (int i : sculptPointsNear(net, c, radius))
                if (!under[size_t(i)]) under[size_t(i)] = 1, points.push_back(i);
    auto whole = [&](int f) {
        const auto& F = net.faces[size_t(f)];
        if (F[0] < 0) return false;
        for (int k = 0; k < 4; ++k)
            if (F[size_t(k)] >= 0 && !under[size_t(F[size_t(k)])]) return false;
        return net.faceN[size_t(f)].LengthSquared() > 0;
    };
    double least = 1;  // the cosine
    int at = -1, flatAt = -1;  // (flatAt: a point with two whole faces round it, should no two faces turn at all)
    std::vector<ON_3dVector> normals;
    for (int i : points) {
        const size_t u = size_t(i);
        normals.clear();
        for (int j = net.faceStart[u]; j < net.faceEnd[u]; ++j)
            if (const int f = net.faceOf[size_t(j)]; whole(f)) {
                ON_3dVector n = net.faceN[size_t(f)];  // (kept with the face's area as its length)
                n.Unitize();
                normals.push_back(n);
            }
        for (size_t j = 0; j < normals.size(); ++j)
            for (size_t k = j + 1; k < normals.size(); ++k)
                if (const double cs = normals[j] * normals[k]; cs < least) least = cs, at = i;
        if (flatAt < 0 && normals.size() >= 2) flatAt = i;
    }
    // (All in one plane: said as a turn of 0, so that "flat" and "not measured" are not the same answer.)
    if (at < 0) at = flatAt;
    if (at < 0) return out;
    const size_t u = size_t(at);
    out.has = true;
    out.turn = std::acos(std::clamp(least, -1.0, 1.0)) * 180.0 / ON_PI;
    out.at = net.S[u];
    double span = 0, lean = 0;
    int n = 0;
    for (int k = net.ringStart[u]; k < net.ringEnd[u]; ++k) {
        const ON_3dVector d = net.S[size_t(net.ring[size_t(k)])] - net.S[u];
        span += d.Length(), lean += d * net.N[u], ++n;
    }
    out.within = n ? 2 * span / n : 0;
    out.radius = out.turn > 1e-6 ? out.within / (out.turn * ON_PI / 180.0) : 0;
    out.convex = lean <= 0;
    return out;
}

// What a trial did, measured against the net as it was.
struct Measured {
    int moved = 0, maskChanged = 0;
    int places = 0;  // places on the surface that moved
    double middle = 0;
    bool hasMiddle = false;
    double maxOut = 0, maxIn = 0, mean = 0, sideways = 0;
    int out = 0, in = 0;
    ON_BoundingBox where;
};

// `line`: the places of the stroke's middle line on the net as it was.
// `before`: a surface or polysurface as it was (else null): its middle line is measured on the surface itself, since
// between the net's places a ridge stands higher than they do.
Measured measure(const SculptNet& start, const Sim& sim, const std::vector<SculptNearest>& line, bool maskBrush, const ON_Geometry* before = nullptr)
{
    Measured m;
    const size_t n = std::min(start.P.size(), sim.net.P.size());
    const double eps = 1e-9 * std::max(start.size, 1e-12);
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        if (sim.net.mask[i] != start.mask[i]) {
            ++m.maskChanged;
            if (maskBrush) m.where.Set(sim.net.S[i], true);
        }
        if (!alive(sim.net, i)) continue;  // merged into a neighbour (dynamic topology)
        if (sim.net.P[i].DistanceTo(start.P[i]) > eps) ++m.moved;
        const ON_3dVector d = sim.net.S[i] - start.S[i];
        if (d.Length() <= eps) continue;
        const double a = d * start.N[i];
        ++m.places;
        sum += a;
        m.maxOut = std::max(m.maxOut, a);
        m.maxIn = std::min(m.maxIn, a);
        if (a > eps) ++m.out;
        else if (a < -eps) ++m.in;
        m.sideways = std::max(m.sideways, (d - a * start.N[i]).Length());
        m.where.Set(sim.net.S[i], true);
    }
    if (m.places) m.mean = sum / double(m.places);
    // The middle line: how far the surface went at each of its places (found again by the place's triangle), along the
    // normal it had there.
    std::vector<double> mid;
    for (const SculptNearest& at : line) {
        ON_3dVector d(0, 0, 0), normal(0, 0, 0);
        bool there = true;
        for (size_t k = 0; k < 3; ++k) {
            const size_t c = size_t(at.corner[k]);
            if (c >= n || !alive(sim.net, c)) there = false;
            else d += (sim.net.S[c] - start.S[c]) * at.weight[k], normal += start.N[c] * at.weight[k];
        }
        if (!there && !sim.topo) continue;
        if (!there || !normal.Unitize()) normal = at.normal;
        double went = d * normal;
        if (sim.topo && sim.net.kind == Kind::Mesh) {
            // The faces changed (dynamic topology): where the surface now meets the normal there, from outside.
            const double reach = sim.reach > 0 ? sim.reach : start.size > 0 ? start.size : 1.0;
            const auto hit = sculptRayHit(sim.net, ON_Line(at.point + normal * reach, at.point - normal * reach));
            if (!hit) continue;
            went = (hit->point - at.point) * normal;
        }
        if (before && sim.made) {
            // The place on the surface as it was, and where the surface now meets the normal there (two steps towards it).
            ON_3dPoint p0, q;
            if (closestPointOn(*before, at.point, p0)) {
                for (int step = 0; step < 2; ++step)
                    if (closestPointOn(*sim.made, p0 + normal * went, q)) went = (q - p0) * normal;
            }
        }
        mid.push_back(went);
    }
    if (!mid.empty()) {
        std::sort(mid.begin(), mid.end());
        m.middle = mid.size() % 2 ? mid[mid.size() / 2] : 0.5 * (mid[mid.size() / 2 - 1] + mid[mid.size() / 2]);
        m.hasMiddle = true;
    }
    return m;
}

// Numbers as the report writes them: lengths to a hundredth of the radius or so.
int decimalsFor(double radius)
{
    if (!(radius > 0)) return 2;
    return std::clamp(int(std::ceil(-std::log10(radius))) + 2, 1, 9);
}
std::string fixed(double v, int decimals)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find_first_not_of("-0.") == std::string::npos) {  // "-0.00"
        std::snprintf(buf, sizeof buf, "%.*f", decimals, 0.0);
        s = buf;
    }
    return s;
}
std::string signedText(double v, int decimals)
{
    const std::string s = fixed(v, decimals);
    return (s[0] != '-' && s.find_first_not_of("0.") != std::string::npos ? "+" : "") + s;
}
std::string general(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return buf;
}
std::string triple(const ON_3dVector& v, int decimals)
{
    return fixed(v.x, decimals) + ", " + fixed(v.y, decimals) + ", " + fixed(v.z, decimals);
}

std::string symmetryWord(const SculptStrokeRequest& rq)
{
    std::string t;
    if (rq.symX) t += "X";
    if (rq.symY) t += "Y";
    if (rq.symZ) t += "Z";
    return t.empty() ? "Off" : t;
}

}  // namespace

std::string sculptStrokeProblem(const SculptStrokeRequest& rq)
{
    const std::string brush = sculptBrushName(rq.brush);
    if (rq.points.empty()) return "Points= is missing: the places of the stroke, x,y,z;x,y,z in model coordinates.";
    for (const auto& p : rq.points)
        if (!p.IsValid()) return "A point of Points= is not a point (x,y,z in model coordinates).";
    if (!(rq.radius > 0) || !std::isfinite(rq.radius)) return "Radius= is a length more than 0, in model units.";
    if (!(rq.spacing >= 0.01 && rq.spacing <= 2)) return "Spacing= is a part of the radius from 0.01 to 2.";
    if (rq.strength && !(*rq.strength >= 1 && *rq.strength <= kSculptMaxStrength)) return "Strength= is a number from 1 to 500.";
    if (rq.detail < 0) return "Detail= is a length, 0 or more (0: the mesh's own).";
    const bool hard = planeBrush(rq.brush) || rq.brush == SculptBrush::Line;
    if (rq.depth) {
        if (!depthBrush(rq.brush) && !hard)
            return "Depth= is for Clay, Standard, Inflate, Crease, Line, Trim and Planar. " + brush + (grabBrush(rq.brush) ? " takes By=dx,dy,dz." : " takes Strength= (1 to 500).");
        if (!std::isfinite(*rq.depth) || (*rq.depth == 0 && rq.brush != SculptBrush::Planar))
            return "Depth= is how far out (negative: in) the stroke's middle goes, in model units: not 0.";
        if (rq.strength && !hard) return "Give Depth= (the strength is found for it) or Strength=, not both.";
        if (rq.invert) return "Depth= has its own sign (negative: in): leave Invert out.";
    }
    // Card SCULPT-AI-H.
    if (rq.hasPlane) {
        if (!planeBrush(rq.brush)) return "Plane= is for Trim and Planar. " + brush + " does not take a plane.";
        if (!rq.planeAt.IsValid() || !rq.planeNormal.IsValid() || rq.planeNormal.Length() <= 0) return "Plane= is ox,oy,oz;nx,ny,nz: a point of the plane and its normal (not 0,0,0).";
        if (rq.depth) return "Give Plane= (the plane itself) or Depth= (the plane of the surface under the first point, moved that far), not both.";
    }
    if (rq.normal) {
        if (rq.brush != SculptBrush::Polish) return "Normal= is for Polish (the direction the polished face must have). " + brush + " does not take it.";
        if (!rq.normal->IsValid() || rq.normal->Length() <= 0) return "Normal= is nx,ny,nz: not 0,0,0.";
    }
    if (rq.brush == SculptBrush::Polish && !(rq.angle >= 1 && rq.angle <= 89)) return "Angle= is in degrees, from 1 to 89 (a point is of the face when its normal is within it).";
    if (rq.brush == SculptBrush::Line) {
        if (!rq.depth) return "Line needs Depth= (how deep the groove is, in model units; negative: in, positive: a ridge) and Width= (how wide).";
        if (rq.width < 0 || !std::isfinite(rq.width)) return "Width= is the groove's width in model units, more than 0.";
    } else if (rq.width != 0) return "Width= is for Line (the groove's width). " + brush + " takes Radius=.";
    if (rq.by) {
        if (!grabBrush(rq.brush)) return "By= is for Move and SnakeHook. " + brush + (depthBrush(rq.brush) ? " takes Depth=." : " takes Strength= (1 to 500).");
        if (!rq.by->IsValid() || rq.by->Length() <= 0) return "By= is how far the place under the brush goes, dx,dy,dz in model units: not 0,0,0.";
    } else if (grabBrush(rq.brush) && rq.points.size() < 2)
        return brush + " needs By=dx,dy,dz (how far the place at the point goes), or two points: from, to.";
    if (rq.brush == SculptBrush::Twist && rq.points.size() < 2) return "Twist needs two points or more: it turns by how far the brush goes.";
    return {};
}

SculptStrokeResult sculptStroke(const ON_Geometry& g, const SculptStrokeRequest& rq, const ON_Plane& cplane, const ON_Plane& objectFrame)
{
    SculptStrokeResult out;
    out.why = sculptStrokeProblem(rq);
    if (!out.why.empty()) return out;
    auto read = sculptNetOf(g);
    if (!read) {
        out.why = "This object cannot be sculpted (meshes, SubDs, surfaces and polysurfaces can).";
        return out;
    }
    // (Card SCULPT-AI-H: with dynamic topology asked for, the faces under the stroke are cut down to the detail size
    // before anything else; the net is then this finer one of the same surface, for the trials and for measuring.)
    const SculptNet& start = *read;
    const int pointsAtFirst = int(start.P.size());
    double edgeAtFirst = 0;
    bool refined = false;
    const double r = rq.radius;
    const double step = std::max(1e-9, rq.spacing * r);
    const int dec = decimalsFor(r);

    Plan pl{g, start, rq, cplane, objectFrame, {}, ON_3dVector::ZeroVector, 0, start.P.size() <= 5000 ? 1 : 4};
    // Where the dabs go: each given point, and between two of them places a step apart on the straight line (brought
    // onto the surface as the stroke comes to them, with On=Surface).
    const bool grab = grabBrush(rq.brush);
    if (grab) pl.by = rq.by ? *rq.by : rq.points.back() - rq.points.front();
    {
        std::vector<ON_3dPoint> line = rq.points;
        if (grab && rq.by) line = {rq.points[0], rq.points[0] + *rq.by};
        if (rq.brush == SculptBrush::Move) line.resize(1);
        pl.targets.push_back({line[0], 0, 0, {}, 0, {}});
        for (size_t k = 1; k < line.size(); ++k) {
            const double len = line[k].DistanceTo(line[k - 1]);
            const int n = std::max(1, int(std::ceil(len / step - 1e-9)));
            if (int(pl.targets.size()) + n > kMaxDabs) {
                out.why = "This stroke would take more than " + std::to_string(kMaxDabs) + " dabs: use a larger Spacing= or Radius=, or a shorter stroke.";
                return out;
            }
            for (int i = 1; i <= n; ++i)
                pl.targets.push_back({line[k - 1] + (line[k] - line[k - 1]) * (double(i) / n), i == n && !(grab && rq.by) ? int(k) : -1, int(k - 1), {}, 0, {}});
        }
    }
    if (rq.brush == SculptBrush::SnakeHook) pl.detail = rq.detail > 0 ? rq.detail : std::min(sculptMeanEdgeLength(start), 0.5 * r);
    // Card SCULPT-AI-H: dynamic topology for the brushes that build up or cut, when asked; Line's own refining.
    const bool mesh = start.kind == Kind::Mesh;
    if (mesh && topoBrush(rq.brush) && rq.dynTopoGiven && rq.dynTopo) {
        pl.topo = true;
        // (A fifth of the radius: sides may be up to 1.5 x the detail long, and a brush needs some points across it.)
        pl.detail = rq.detail > 0 ? rq.detail : std::min(sculptMeanEdgeLength(start), r / 5);
    }
    if (mesh && rq.brush == SculptBrush::Line && rq.dynTopo) pl.detail = rq.detail;  // (0: Line chooses, see simulateLine)

    // The stroke's middle line on the object as it is: the dabs' places and their symmetric copies. (Move, SnakeHook:
    // where the brush takes hold.)
    const SculptSettings sym = settingsOf(rq, 50);
    std::vector<ON_3dPoint> centres;
    std::vector<SculptNearest> middle;  // the middle line's places on the net (those the surface is within the radius of)
    const ON_Geometry* const onSurfaceItself = start.kind == Kind::Brep ? &g : nullptr;
    std::optional<SculptNearest> hold;  // Move, SnakeHook: the place taken hold of
    {
        for (Plan::Target& t : pl.targets) t.on = nearestOn(g, start, nullptr, t.at, t.away);
        if (pl.topo) {
            std::vector<ON_3dPoint> under;
            for (const Plan::Target& t : pl.targets)
                for (const auto& d : sculptSymmetric({rq.onSurface ? t.on : t.at, ON_3dVector::ZeroVector, false}, sym, cplane, objectFrame)) under.push_back(d.centre);
            double longest = 0;
            edgesUnder(start, under, edgeAtFirst, longest);
            refined = refineUnder(*read, under, r, pl.detail);
        }
        for (Plan::Target& t : pl.targets) t.tri = sculptClosest(start, t.on);
        const size_t count = grab ? 1 : pl.targets.size();
        for (size_t k = 0; k < count; ++k) {
            const ON_3dPoint c = rq.onSurface ? pl.targets[k].on : pl.targets[k].at;
            if (k == 0 && grab) hold = sculptClosest(start, c);
            for (const auto& d : sculptSymmetric({c, ON_3dVector::ZeroVector, false}, sym, cplane, objectFrame)) {
                centres.push_back(d.centre);
                if (const auto at = sculptClosest(start, d.centre); at && at->distance <= r) middle.push_back(*at);
            }
        }
    }
    // Card SCULPT-AI-H: Trim's and Planar's plane, one for the whole stroke.
    if (planeBrush(rq.brush)) {
        pl.hasPlane = true;
        if (rq.hasPlane) {
            pl.planeAt = rq.planeAt, pl.planeN = rq.planeNormal;
            pl.planeN.Unitize();
            pl.fill = rq.invert;
        } else {
            const ON_3dPoint c0 = rq.onSurface ? pl.targets[0].on : pl.targets[0].at;
            if (!sculptRegionPlane(start, c0, r, pl.planeAt, pl.planeN)) {
                if (!pl.targets[0].tri) {
                    out.why = "Nothing of the object is near the first point: the plane cannot be taken from the surface there. Give Plane=ox,oy,oz;nx,ny,nz.";
                    return out;
                }
                pl.planeN = pl.targets[0].tri->normal;
            }
            // Through the place under the first point (not the average of the region, which on a round form lies inside).
            pl.planeAt = c0;
            const double by = rq.depth ? *rq.depth : rq.brush == SculptBrush::Trim ? -0.2 * r : 0.0;
            pl.planeAt = pl.planeAt + pl.planeN * by;
            pl.fill = rq.brush == SculptBrush::Trim && (rq.depth ? by > 0 : rq.invert);
        }
    }
    // Polish: one plane for the whole stroke, the one that fits the face under all its dabs.
    if (rq.brush == SculptBrush::Polish) {
        std::vector<ON_3dPoint> under;
        for (const auto& t : pl.targets) under.push_back(rq.onSurface ? t.on : t.at);
        if (!sculptPolishPlane(start, under, r, rq.angle, rq.normal ? &*rq.normal : nullptr, pl.planeAt, pl.planeN, &pl.polishSpread)) {
            out.why = rq.normal ? "Polish: no point under the stroke faces within " + general(rq.angle) + " degrees of Normal=: there is no such face there to polish."
                                : "Polish: nothing of the object is within the radius of the stroke's points.";
            return out;
        }
        pl.hasPlane = true;
    }
    // SnakeHook: the point nearest where it takes hold is followed.
    int followed = -1;
    if (rq.brush == SculptBrush::SnakeHook && hold) {
        double best = 1e300;
        for (int i : sculptPointsNear(start, hold->point, r))
            if (const double d = start.S[size_t(i)].DistanceToSquared(hold->point); d < best) best = d, followed = i;
    }
    // How far the place taken hold of went in a trial.
    auto travelled = [&](const Sim& sim) -> ON_3dVector {
        if (!hold) return ON_3dVector::ZeroVector;
        if (rq.brush == SculptBrush::Move) return placeIn(sim.net, *hold) - placeIn(start, *hold);
        if (followed >= 0 && size_t(followed) < sim.net.P.size() && alive(sim.net, size_t(followed)))
            return sim.net.S[size_t(followed)] - start.S[size_t(followed)];
        // The followed point was merged away: the point that went furthest along By instead.
        ON_3dVector b = pl.by, far = ON_3dVector::ZeroVector;
        b.Unitize();
        double most = 0;
        for (size_t i = 0; i < std::min(start.P.size(), sim.net.P.size()); ++i)
            if (alive(sim.net, i))
                if (const double d = (sim.net.S[i] - start.S[i]) * b; d > most) most = d, far = sim.net.S[i] - start.S[i];
        return far;
    };

    SculptStrokeReport& rep = out.report;
    rep.brush = rq.brush;
    rep.radius = r;
    const bool maskBrush = rq.brush == SculptBrush::Mask;

    // ---- the stroke, with its strength found by trying where a depth or a move was asked
    Sim sim;
    Measured got;
    std::string shortWhy;  // why what was asked was not reached
    bool reached = true;
    LineMade lineMade;
    if (rq.brush == SculptBrush::Line) {
        sim = simulateLine(pl, lineMade);
        rep.strength = rq.strength ? *rq.strength : 50;
        if (!sim.failed) {
            got = measure(start, sim, middle, false, onSurfaceItself);
            // Its own points are the measure: the middle line of the start net's faces does not see a groove this narrow.
            got.middle = -lineMade.depth, got.hasMiddle = lineMade.lowered > 0;
            got.maxIn = std::min(got.maxIn, -lineMade.depth), got.maxOut = std::max(got.maxOut, -lineMade.depth);
            if (lineMade.where.IsValid()) got.where.Union(lineMade.where);
            got.moved = std::max(got.moved, lineMade.lowered);
        }
    } else if (planeBrush(rq.brush) || rq.brush == SculptBrush::Polish) {
        rep.strength = rq.strength ? *rq.strength : 50;
        sim = simulate(pl, rep.strength, pl.fill, 0);
        if (!sim.failed) got = measure(start, sim, middle, false, onSurfaceItself);
    } else if (rq.depth) {
        const double want = *rq.depth;
        // Crease goes in when it is not inverted; the others out.
        const bool invert = (want < 0) != (rq.brush == SculptBrush::Crease);
        double s = 50, bestErr = 1e300, sPrev = 0, mPrev = 0;
        bool havePrev = false, atLimit = false;
        // (With dynamic topology the faces differ from one strength to the next and the answer is not as even: more
        // tries, and once one strength gave too little and one too much, never outside the two.)
        const int tries = pl.topo ? 10 : 4;
        double under = 0, over = 0;  // strengths that gave too little / too much (0: none yet)
        for (int k = 0; k < tries; ++k) {
            Sim trial = simulate(pl, s, invert, 0);
            ++rep.tries;
            if (trial.failed) {
                sim = std::move(trial);
                break;
            }
            const Measured m = measure(start, trial, middle, false, onSurfaceItself);
            const double err = std::abs(m.middle - want);
            const double sNow = s;
            if (err < bestErr) bestErr = err, got = m, sim = std::move(trial), rep.strength = sNow;
            if (err <= 0.01 * std::abs(want)) break;
            // The next strength: along the line through the last two trials, else in proportion.
            double next = 0;
            if (havePrev && std::abs(m.middle - mPrev) > 1e-12 * std::abs(want)) next = sNow + (want - m.middle) * (sNow - sPrev) / (m.middle - mPrev);
            else if (m.middle * want > 0) next = sNow * want / m.middle;
            else break;  // it did not go that way at all
            sPrev = sNow, mPrev = m.middle, havePrev = true;
            if (pl.topo) {
                if (std::abs(m.middle) < std::abs(want) || m.middle * want <= 0) under = under > 0 ? std::max(under, sNow) : sNow;
                else over = over > 0 ? std::min(over, sNow) : sNow;
                if (under > 0 && over > 0 && !(next > std::min(under, over) && next < std::max(under, over))) next = 0.5 * (under + over);
            }
            next = std::clamp(next, 0.01, kSculptMaxStrength);
            if (std::abs(next - sNow) <= 1e-9 * sNow) {
                atLimit = true;
                break;
            }
            atLimit = next >= kSculptMaxStrength || next <= 0.01;
            s = next;
        }
        rep.strengthFound = true;
        reached = !sim.failed && bestErr <= 0.05 * std::abs(want);
        if (!reached && !sim.failed) {
            int masked = 0;
            for (const auto& at : middle) {
                double m = 0;
                for (size_t k = 0; k < 3; ++k) m += start.mask[size_t(at.corner[k])] * at.weight[k];
                if (m > 0.5) ++masked;
            }
            double edge = edgeLengthNear(start, centres, r);
            if (!(edge > 0)) edge = sculptMeanEdgeLength(start);
            if (got.places == 0 && sim.empty == sim.dabs) shortWhy = "nothing was within the radius";
            else if (masked * 2 > int(middle.size())) shortWhy = "the stroke's middle is masked";
            else if (r < 1.5 * edge) shortWhy = "there are too few points under the brush for this radius";
            else if (atLimit && rep.strength >= kSculptMaxStrength * 0.999)
                shortWhy = "the strength is at its upper limit (500): stroke over it again, or use a larger Radius or a smaller Spacing";
            else if (atLimit) shortWhy = "the strength is at its lower limit: use a larger Spacing or fewer points";
            else shortWhy = "the brush did not answer evenly to its strength in " + std::to_string(rep.tries) + " tries";
        }
    } else if (grab && !rq.strength) {
        const double want = pl.by.Length();
        ON_3dVector b = pl.by;
        b.Unitize();
        if (rq.brush == SculptBrush::Move) {
            // Linear in its gain: tried once at 1, then at what makes the place taken hold of go just By.
            double gain = 1;
            for (int k = 0; k < 3; ++k) {
                sim = simulate(pl, 50, rq.invert, gain);
                ++rep.tries;
                if (sim.failed) break;
                const double went = travelled(sim) * b;
                if (std::abs(went - want) <= 1e-9 * want) break;
                if (!(went > 1e-9 * want)) break;
                gain *= want / went;
            }
            rep.strength = 50 * gain;
        } else {
            double s = 100.0 / 3, bestErr = 1e300, sPrev = 0, mPrev = 0;
            bool havePrev = false;
            for (int k = 0; k < 4; ++k) {
                Sim trial = simulate(pl, s, rq.invert, 0);
                ++rep.tries;
                if (trial.failed) {
                    sim = std::move(trial);
                    break;
                }
                const double went = travelled(trial) * b;
                const double err = std::abs(went - want);
                const double sNow = s;
                if (err < bestErr) bestErr = err, sim = std::move(trial), rep.strength = sNow;
                if (err <= 0.01 * want) break;
                double next = 0;
                if (havePrev && std::abs(went - mPrev) > 1e-12 * want) next = sNow + (want - went) * (sNow - sPrev) / (went - mPrev);
                else if (went > 0) next = sNow * want / went;
                else break;
                sPrev = sNow, mPrev = went, havePrev = true;
                next = std::clamp(next, 1.0, 100.0);  // past 100 SnakeHook follows no further (Sculpt)
                if (std::abs(next - sNow) <= 1e-9 * sNow) break;
                s = next;
            }
        }
        rep.strengthFound = true;
        if (!sim.failed) got = measure(start, sim, middle, false, onSurfaceItself);
    } else {
        rep.strength = rq.strength.value_or(50);
        sim = simulate(pl, rep.strength, rq.invert, 0);
        rep.tries = 0;
        if (!sim.failed) got = measure(start, sim, middle, maskBrush, onSurfaceItself);
    }
    if (sim.failed) {
        out.why = "The object could not be made again after the stroke (a trimmed face's edges could not be made again): nothing was changed.";
        return out;
    }

    // ---- the report
    rep.dabs = sim.dabs;
    rep.copies = sim.copies;
    rep.dabsEmpty = sim.empty;
    rep.path = sim.path;
    rep.pointsMoved = got.moved;
    rep.maskChanged = got.maskChanged;
    rep.changed = got.moved > 0 || got.maskChanged > 0 || sim.topo;
    rep.normal.measured = got.places > 0 || got.hasMiddle;
    rep.normal.middle = got.middle;
    if (!planeBrush(rq.brush)) rep.normal.asked = rq.depth;  // (Trim's and Planar's Depth= places the plane)
    rep.normal.maxOut = got.maxOut;
    rep.normal.maxIn = got.maxIn;
    rep.normal.mean = got.mean;
    if (got.places) rep.normal.outShare = double(got.out) / got.places, rep.normal.inShare = double(got.in) / got.places;
    rep.sideways = got.sideways;
    if (grab) {
        rep.byAsked = pl.by;
        rep.byMoved = travelled(sim);
    }
    if (got.where.IsValid()) {
        rep.hasWhere = true;
        rep.whereCentre = got.where.Center();
        rep.whereSize = got.where.Diagonal();
    }
    {
        const ON_BoundingBox a = netBox(start), b = netBox(sim.net);
        if (a.IsValid() && b.IsValid()) rep.boxMin = b.m_min - a.m_min, rep.boxMax = b.m_max - a.m_max;
    }
    if (refined) sim.topo = true;  // the faces are not the object's own any more
    {
        int before = 0, after = 0;
        for (size_t i = 0; i < start.P.size(); ++i) before += alive(start, i);
        for (size_t i = 0; i < sim.net.P.size(); ++i) after += alive(sim.net, i);
        if (refined) before = pointsAtFirst;
        rep.pointsAdded = after - before;
    }

    // Card SCULPT-AI-H: what the hard-surface brushes and dynamic topology did, in numbers.
    if (sim.topo || pl.topo) {
        rep.detail = rq.brush == SculptBrush::Line ? lineMade.detail : pl.detail;
        rep.edgeBefore = edgeAtFirst > 0 ? edgeAtFirst : edgeLengthNear(start, centres, r);
        if (!(rep.edgeBefore > 0)) {
            double longest = 0;
            edgesUnder(start, centres, rep.edgeBefore, longest);
        }
        rep.edgeNow = edgeLengthNear(sim.net, sim.path.empty() ? centres : sim.path, r);
        if (!(rep.edgeNow > 0)) rep.edgeNow = edgeLengthNear(sim.net, centres, r);
    }
    if (rq.brush == SculptBrush::Line) {
        rep.line.has = true;
        rep.line.depth = lineMade.depth, rep.line.width = lineMade.width;
        rep.line.onLine = lineMade.onLine, rep.line.onRims = lineMade.onRims;
    }
    if (pl.hasPlane) {
        // Where the surface under the dabs (as they were made) now lies against the plane. Polish: its own face's
        // points only below (what else lies under the plane is another face and stays).
        rep.plane.has = true;
        rep.plane.at = pl.planeAt, rep.plane.normal = pl.planeN;
        const bool polish = rq.brush == SculptBrush::Polish;
        const double cosMove = std::cos(std::clamp(rq.angle, 1.0, 89.0) * ON_PI / 180.0);
        // (Polish: a point of the polished face is a corner of a face that now lies the plane's way.)
        auto ofTheFace = [&](size_t u) {
            for (int j = sim.net.faceStart[u]; j < sim.net.faceEnd[u]; ++j) {
                const ON_3dVector& fn = sim.net.faceN[size_t(sim.net.faceOf[size_t(j)])];
                if (fn.LengthSquared() > 0 && fn * pl.planeN >= cosMove * fn.Length()) return true;
            }
            return false;
        };
        std::vector<char> seen(sim.net.P.size(), 0);
        bool any = false;
        for (const auto& c : sim.path)
            for (int i : sculptPointsNear(sim.net, c, r)) {
                const size_t u = size_t(i);
                if (seen[u] || sim.net.mask[u] > 0 || !alive(sim.net, u)) continue;
                seen[u] = 1;
                const double h = (sim.net.S[u] - pl.planeAt) * pl.planeN;
                if (!any) rep.plane.highest = rep.plane.lowest = 0, any = true;
                rep.plane.highest = std::max(rep.plane.highest, h);
                if (!polish || ofTheFace(u)) rep.plane.lowest = std::min(rep.plane.lowest, h);
            }
    }
    if (rq.brush == SculptBrush::Trim || rq.brush == SculptBrush::Polish || rq.brush == SculptBrush::Planar || rq.brush == SculptBrush::Line ||
        rq.brush == SculptBrush::Crease || rq.brush == SculptBrush::Flatten || rq.brush == SculptBrush::Pinch)
    {
        // (Under the dabs where they were made, and where the stroke was asked.)
        std::vector<ON_3dPoint> at = centres;
        at.insert(at.end(), sim.path.begin(), sim.path.end());
        rep.edge = rq.brush == SculptBrush::Line ? sharpestTurn(sim.net, at, r, &lineMade.points) : sharpestTurn(sim.net, at, r * 1.02);
    }

    // The geometry after the stroke.
    if (rep.changed) {
        if (start.kind == Kind::Mesh) {
            if (sim.topo) {
                const auto* m = ON_Mesh::Cast(&g);
                SculptNet compact = sculptCopy(sim.net);
                sculptCompact(compact);
                out.geometry = sculptMeshFromNet(compact, false, m && m->HasDoublePrecisionVertices());
                if (out.geometry) keepSculptLevels(g, *out.geometry);  // card SCULPT-AI-F: they say that the faces changed
            } else out.geometry = sculptRebuild(g, sim.net);
        } else if (sim.made) out.geometry = std::move(sim.made);
        else out.geometry = sculptRebuild(g, sim.net);  // only its mask changed
        if (!out.geometry) {
            out.why = "The object could not be made again after the stroke: nothing was changed.";
            return out;
        }
    }

    // Volume: a closed mesh's (and a SubD's, of the net of its limit points) from the net; a solid's from its surfaces.
    if (start.kind == Kind::Brep) {
        double before = 0, after = 0;
        if (objectVolume(g, before) && (!out.geometry || objectVolume(*out.geometry, after))) {
            rep.volume.measured = true;
            rep.volume.before = before;
            rep.volume.after = out.geometry ? after : before;
        } else rep.volume.why = "the object is not closed";
    } else {
        double before = 0, after = 0;
        if (netVolume(start, before) && netVolume(sim.net, after)) {
            rep.volume.measured = true;
            rep.volume.before = before;
            rep.volume.after = after;
            rep.volume.approximate = start.kind == Kind::SubD;
        } else rep.volume.why = "the object is not closed";
    }

    // ---- notes
    auto& notes = rep.notes;
    const std::string on = rq.onSurface ? "Surface" : "Space";
    if (!rq.onSurface) {
        for (size_t k = 0; k < rq.points.size() && notes.size() < 4; ++k)
            if (sim.givenEmpty[k] && !(grab && k > 0))
                notes.push_back("Nothing within the radius at point " + std::to_string(k + 1) + ": the nearest surface is " + fixed(sim.away[k], dec) +
                                " away. (On=Surface brings the points onto the object.)");
    } else {
        for (size_t k = 0; k < rq.points.size() && notes.size() < 4; ++k)
            if (sim.away[k] > r && !(grab && k > 0))
                notes.push_back("Point " + std::to_string(k + 1) + " was " + fixed(sim.away[k], dec) +
                                " from the surface (more than the radius): it was brought onto the nearest place. Check that it is the place meant.");
    }
    if (sim.empty > 0 && sim.dabs > 0) {
        std::string t = std::to_string(sim.empty) + " of " + std::to_string(sim.dabs) + " dabs had nothing within the radius";
        if (!rq.onSurface && rq.points.size() > 1 && !grab)
            t += sim.emptyFrom == sim.emptyTo
                     ? " (between points " + std::to_string(sim.emptyFrom + 1) + " and " + std::to_string(sim.emptyFrom + 2) + " the straight line leaves the surface, up to " +
                           fixed(sim.emptyAway, dec) + " away; On=Surface follows the surface)"
                     : " (the straight lines between the points leave the surface, up to " + fixed(sim.emptyAway, dec) + " away; On=Surface follows the surface)";
        notes.push_back(t + ".");
    }
    if (!rep.changed && sim.empty < sim.dabs) notes.push_back(maskBrush ? "The mask did not change." : "Nothing moved.");
    // Coarse: the brush is small against the edges under it.
    {
        double edge = edgeLengthNear(start, centres, r);
        if (!(edge > 0)) edge = sculptMeanEdgeLength(start);
        if (edge > 0 && r < 1.5 * edge && !maskBrush && !pl.topo && !lineMade.cut) {
            const ON_3dPoint at = centres.empty() ? rq.points[0] : centres[0];
            std::string t = "Coarse here: the radius " + general(r) + " is under 1.5 x the edges' mean length " + fixed(edge, dec) +
                            ", so few points are under the brush and the shape is rough.";
            if (start.kind != Kind::Brep) {
                const double patch = std::max(2 * r, 1.5 * edge);
                // (Its brush is given as a typed stroke, looking against the surface's normal there.)
                ON_3dVector look = middle.empty() ? ON_3dVector(0, 0, -1) : -middle[0].normal;
                // Each click there cuts the long edges in two once: as many as bring them down to a third of the radius.
                const int passes = std::clamp(int(std::ceil(std::log2(edge / (r / 3)))), 1, 5);
                const std::string click = " Stroke=" + general(at.x) + "," + general(at.y) + "," + general(at.z);
                rep.suggest = "SculptSubdividePatch Radius=" + general(patch) + " EdgeLength=" + general(r / 3) + " Symmetry=" + symmetryWord(rq) + " StrokeView=" +
                              general(look.x) + "," + general(look.y) + "," + general(look.z);
                for (int k = 0; k < passes; ++k) rep.suggest += click;
                rep.suggest += " Enter";
                t += " More points there first (the object selected): " + rep.suggest;
                if (start.kind == Kind::Mesh && topoBrush(rq.brush))
                    t += " Or let this stroke add them: DynamicTopology=Yes (Detail=" + general(r / 3) + ": the edge length under the brush).";
            } else t += " A surface has only its control points: Rebuild it with more, or sculpt a mesh or SubD of it.";
            notes.push_back(t);
        }
    }
    if (rq.depth && !reached)
        notes.push_back("Depth: asked " + signedText(*rq.depth, dec) + ", reached " + signedText(got.middle, dec) + ", because " + shortWhy + ".");
    if (!maskBrush) {
        // Masked points under the brush.
        std::vector<char> seen(start.P.size(), 0);
        int under = 0, full = 0, part = 0;
        for (const auto& c : centres)
            for (int i : sculptPointsNear(start, c, r)) {
                if (seen[size_t(i)]) continue;
                seen[size_t(i)] = 1;
                ++under;
                if (start.mask[size_t(i)] >= 0.999f) ++full;
                else if (start.mask[size_t(i)] > 0) ++part;
            }
        if (full || part) {
            std::string t = "Masked: " + std::to_string(full) + " of the " + std::to_string(under) + " points under the brush are masked and stayed";
            if (part) t += ", " + std::to_string(part) + " more are partly masked and moved less";
            notes.push_back(t + " (MaskClear takes the mask off).");
        }
    }
    if (grab && rep.byMoved) {
        const ON_3dVector off = *rep.byMoved - pl.by;
        const bool exact = rq.brush == SculptBrush::Move ? off.Length() <= 1e-6 * pl.by.Length() : off.Length() <= 0.05 * pl.by.Length();
        if (!exact && !rq.strength) {
            std::string why = got.places == 0 ? "nothing was within the radius where it takes hold"
                              : rep.copies > 1 ? "the symmetric copies overlap there, or the points there are masked"
                                               : rq.brush == SculptBrush::SnakeHook ? "SnakeHook's pull was not reached in 4 tries (its strength stops at 100)"
                                                                                    : "the points there are masked";
            notes.push_back("By: asked " + triple(pl.by, dec) + ", the place went " + triple(*rep.byMoved, dec) + ", because " + why + ".");
        }
    }
    if (sim.topo) {
        std::string t = rq.brush == SculptBrush::Line
                            ? "The mesh's faces were cut to the groove's line and rims (" + std::string(rep.pointsAdded >= 0 ? "+" : "") + std::to_string(rep.pointsAdded) + " points)"
                            : "Dynamic topology changed the mesh's faces under the brush (" + std::string(rep.pointsAdded >= 0 ? "+" : "") + std::to_string(rep.pointsAdded) + " points)";
        if (rep.detail > 0 && rep.edgeBefore > 0 && rep.edgeNow > 0)
            t += ": the edges there were " + general(rep.edgeBefore) + " long on average and are " + general(rep.edgeNow) + " now (Detail " + general(rep.detail) + ")";
        notes.push_back(t + ".");
    } else if (pl.topo)
        notes.push_back("Dynamic topology found nothing to change: the edges under the brush (" + general(rep.edgeNow) + " on average) already fit Detail " +
                        general(rep.detail) + ".");
    if (rq.brush == SculptBrush::Polish && pl.polishSpread > 0.1 * r)
        notes.push_back("The face under the stroke was not flat: its points lay up to " + general(pl.polishSpread) + " from the plane that fits it (the radius is " +
                        general(r) + "). Polish presses a face flat both ways, which on a round form leaves a step at the brush's rim; Trim cuts a flat face "
                        "and raises nothing.");
    if (rq.brush == SculptBrush::Line && start.kind != Kind::Mesh)
        notes.push_back("A groove this narrow needs points of its own: on a SubD or a surface only the control points there are move, so it comes out as wide and "
                        "soft as they are apart. On a mesh Line adds the points itself.");
    if (rq.brush == SculptBrush::Line && start.kind == Kind::Mesh && !lineMade.cut && rep.changed)
        notes.push_back("DynamicTopology=No: the groove is pressed into the points there are; it has the depth and the width asked only where they lie on its line "
                        "and its rims.");
    out.ok = true;
    return out;
}

std::string sculptStrokeText(const SculptStrokeReport& r)
{
    const int dec = decimalsFor(r.radius);
    std::string t = std::string(sculptBrushName(r.brush)) + ", radius " + general(r.radius) + ", strength " + general(std::round(r.strength * 100) / 100) +
                    (r.strengthFound ? " (found)" : "") + ", " + std::to_string(r.dabs) + (r.dabs == 1 ? " dab" : " dabs");
    if (r.copies > 1) t += " (x" + std::to_string(r.copies) + " symmetry)";
    if (r.brush == SculptBrush::Mask) t += ", mask changed on " + std::to_string(r.maskChanged) + (r.maskChanged == 1 ? " point." : " points.");
    else t += ", " + std::to_string(r.pointsMoved) + (r.pointsMoved == 1 ? " point moved." : " points moved.");
    if (r.byAsked && r.byMoved)
        t += "\n  the place taken hold of went " + triple(*r.byMoved, dec) + " (asked " + triple(*r.byAsked, dec) + ").";
    if (r.normal.measured && r.brush != SculptBrush::Mask) {
        t += "\n  along the normal: " + signedText(r.normal.middle, dec) + " at the stroke's middle";
        if (r.normal.asked) t += " (asked " + signedText(*r.normal.asked, dec) + ")";
        t += ", max " + signedText(r.normal.maxOut, dec) + ", mean " + signedText(r.normal.mean, dec);
        if (r.normal.maxIn < 0 && r.normal.maxOut > 0)
            t += "; in at most " + signedText(r.normal.maxIn, dec) + " (" + std::to_string(int(std::lround(r.normal.inShare * 100))) + "% of the places went in)";
        else if (r.normal.maxIn < 0) t += "; deepest " + signedText(r.normal.maxIn, dec) + "; nothing went out";
        else t += "; nothing went in";
        t += ".";
        if (r.sideways > 0.005 * r.radius) t += " Sideways: up to " + fixed(r.sideways, dec) + ".";
    }
    // Card SCULPT-AI-H.
    if (r.line.has)
        t += "\n  groove: " + general(std::abs(r.line.depth)) + (r.line.depth >= 0 ? " deep" : " high") + ", " + general(r.line.width) + " wide (asked " +
             (r.normal.asked ? general(std::abs(*r.normal.asked)) : std::string("?")) + " and " + general(2 * r.radius) + "); " + std::to_string(r.line.onLine) +
             " points on its line, " + std::to_string(r.line.onRims) + " on its rims.";
    if (r.plane.has)
        t += "\n  plane: through " + general(r.plane.at.x) + "," + general(r.plane.at.y) + "," + general(r.plane.at.z) + ", normal " + general(r.plane.normal.x) + "," +
             general(r.plane.normal.y) + "," + general(r.plane.normal.z) + "; under the stroke the surface now lies from " + signedText(r.plane.lowest, dec + 2) + " to " +
             signedText(r.plane.highest, dec + 2) + " of it (+ above)" + (r.brush == SculptBrush::Polish ? "; below: the polished face's own points" : "") + ".";
    if (r.edge.has && r.edge.turn < 1) t += "\n  no turn under the stroke: the faces there lie in one plane (to within 1 degree).";
    if (r.edge.has && r.edge.turn >= 1)
        t += "\n  sharpest turn under the stroke: " + general(std::round(r.edge.turn * 10) / 10) + " degrees between the faces round " + general(r.edge.at.x) + "," +
             general(r.edge.at.y) + "," + general(r.edge.at.z) + " (" + (r.edge.convex ? "a convex" : "a concave") + " edge of " + general(std::round((180 - r.edge.turn) * 10) / 10) +
             " degrees), made within " + general(r.edge.within) + ": rounded by a radius of at most " + general(r.edge.radius) + ".";
    if (r.brush != SculptBrush::Mask) {
        t += "\n  ";
        if (r.volume.measured) {
            const double change = r.volume.after - r.volume.before;
            t += "volume " + general(r.volume.before) + " -> " + general(r.volume.after) + " (" + (change >= 0 ? "+" : "") + general(change) + ")" +
                 (r.volume.approximate ? " of the net of its limit points" : "");
        } else t += "volume not given: " + r.volume.why;
        const ON_3dVector grew = r.boxMax - r.boxMin;
        std::string box;
        const char* axis[3] = {"x", "y", "z"};
        const double tiny = 0.5 * std::pow(10.0, -dec);
        for (int a = 0; a < 3; ++a)
            if (std::abs(grew[a]) >= tiny) box += (box.empty() ? "" : ", ") + signedText(grew[a], dec) + " in " + axis[a];
        t += box.empty() ? "; box unchanged." : "; box " + std::string(grew.x + grew.y + grew.z >= 0 ? "grew " : "changed ") + box + ".";
    }
    if (r.hasWhere)
        t += "\n  where: centre [" + triple(ON_3dVector(r.whereCentre), dec) + "], " + fixed(r.whereSize.x, dec) + " x " + fixed(r.whereSize.y, dec) + " x " +
             fixed(r.whereSize.z, dec) + ".";
    for (const auto& n : r.notes) t += "\n  note: " + n;
    return t;
}

}  // namespace dn

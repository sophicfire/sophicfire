// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72H parts 1 and 2: discrete aggregation, phyllotaxis, iterated function systems and strange attractors. See
// Generative.h. Our own code.
#include "core/nodes/Generative.h"
#include "core/SameRandom.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <random>
#include <sstream>
#include <tuple>

#include "core/VoxelField.h"

namespace dn::nodes::gen {

namespace {

constexpr double kPi = ON_PI;

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// "Name12" -> ("Name", 12); "Name*" or "Name" -> ("Name", -1); "*" -> ("", -1).
void splitSide(const std::string& side, std::string& name, int& conn)
{
    std::string s = trim(side);
    conn = -1;
    if (!s.empty() && s.back() == '*') s.pop_back();
    else {
        size_t i = s.size();
        while (i > 0 && std::isdigit(static_cast<unsigned char>(s[i - 1]))) --i;
        if (i < s.size()) {
            conn = std::stoi(s.substr(i));
            s = s.substr(0, i);
        }
    }
    s = trim(s);
    if (!s.empty() && (s.back() == '.' || s.back() == ':' || s.back() == '|')) s.pop_back();
    if (s == "*") s.clear();
    name = s;
}

bool nameMatches(const std::string& want, const std::string& name)
{
    if (want.empty()) return true;
    if (want.size() != name.size()) return false;
    for (size_t i = 0; i < want.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(want[i])) != std::tolower(static_cast<unsigned char>(name[i]))) return false;
    return true;
}

struct PartInfo {
    const AggPart* part = nullptr;
    std::unique_ptr<TriangleTree> tree;
    ON_BoundingBox box;
    ON_3dPoint centre;
    double radius = 0;  // bounding sphere round the centre
    std::vector<ON_3dPoint> samples;  // inside the part, a little in from its skin
    bool boxOnly = false;              // an open mesh: taken as its (slightly shrunk) box
    bool inside(const ON_3dPoint& q) const
    {
        if (!box.IsPointIn(q)) return false;
        if (boxOnly) {
            ON_BoundingBox b = box;
            const ON_3dVector d = 0.03 * b.Diagonal();
            b.m_min += d, b.m_max -= d;
            return b.IsPointIn(q);
        }
        return tree->winding(q) > 0.5;
    }
};

PartInfo info(const AggPart& p)
{
    PartInfo r;
    r.part = &p;
    r.tree = std::make_unique<TriangleTree>(trianglesOfMeshes({&p.mesh}));
    r.box = p.mesh.BoundingBox();
    r.centre = r.box.Center();
    r.radius = 0.5 * r.box.Diagonal().Length();
    // Points inside: a 5^3 grid over the box shrunk a little, those the skin winds round; face centres moved a little
    // towards the inside along the face's normal; and the centre.
    const ON_3dVector d = r.box.Diagonal();
    const double in = 0.03 * std::max({d.x, d.y, d.z, 1e-9});
    const int n = 5;
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const ON_3dPoint q(r.box.m_min.x + d.x * (0.06 + 0.88 * i / (n - 1)), r.box.m_min.y + d.y * (0.06 + 0.88 * j / (n - 1)),
                                   r.box.m_min.z + d.z * (0.06 + 0.88 * k / (n - 1)));
                if (r.tree->winding(q) > 0.5) r.samples.push_back(q);
            }
    const auto& tris = r.tree->triangles();
    const size_t stepT = std::max<size_t>(1, tris.size() / 200);
    for (size_t t = 0; t < tris.size(); t += stepT) {
        const ON_3dPoint c = (tris[t][0] + tris[t][1] + tris[t][2]) / 3.0;
        const ON_3dVector nrm = r.tree->normal(int(t));
        const ON_3dPoint q = c - nrm * in;
        if (r.tree->winding(q) > 0.5) r.samples.push_back(q);
    }
    if (r.tree->winding(r.centre) > 0.5) r.samples.push_back(r.centre);
    if (r.samples.size() < 4) {
        // Not closed (or too thin to sample): its box stands for it.
        r.boxOnly = true;
        r.samples.clear();
        for (int k = 0; k < 3; ++k)
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i)
                    r.samples.push_back(ON_3dPoint(r.box.m_min.x + d.x * (0.1 + 0.4 * i), r.box.m_min.y + d.y * (0.1 + 0.4 * j),
                                                   r.box.m_min.z + d.z * (0.1 + 0.4 * k)));
    }
    return r;
}

// The frame a connector of a new part must take to meet `open`: the same origin, z the other way, x turned `turn` of
// `turns` about the axis.
ON_Plane meetFrame(const ON_Plane& open, int turn, int turns)
{
    ON_Plane f = open;
    f.zaxis = -open.zaxis;
    ON_3dVector x = open.xaxis;
    if (turns > 1 && turn > 0) x.Rotate(2 * kPi * turn / turns, open.zaxis);
    f.xaxis = x;
    f.yaxis = ON_CrossProduct(f.zaxis, f.xaxis);
    f.yaxis.Unitize();
    f.UpdateEquation();
    return f;
}

ON_Plane cleanPlane(const ON_Plane& p)
{
    ON_Plane q = p;
    q.zaxis.Unitize();
    q.xaxis = q.xaxis - (q.xaxis * q.zaxis) * q.zaxis;
    if (!q.xaxis.Unitize()) {
        q.xaxis.PerpendicularTo(q.zaxis);
        q.xaxis.Unitize();
    }
    q.yaxis = ON_CrossProduct(q.zaxis, q.xaxis);
    q.UpdateEquation();
    return q;
}

}  // namespace

std::vector<ON_Plane> boxConnectors(const ON_BoundingBox& b)
{
    const ON_3dPoint c = b.Center();
    std::vector<ON_Plane> out;
    auto add = [&](const ON_3dPoint& o, const ON_3dVector& z, const ON_3dVector& x) {
        ON_Plane p;
        p.origin = o;
        p.zaxis = z;
        p.xaxis = x;
        out.push_back(cleanPlane(p));
    };
    add(ON_3dPoint(b.m_max.x, c.y, c.z), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0));
    add(ON_3dPoint(b.m_min.x, c.y, c.z), ON_3dVector(-1, 0, 0), ON_3dVector(0, -1, 0));
    add(ON_3dPoint(c.x, b.m_max.y, c.z), ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0));
    add(ON_3dPoint(c.x, b.m_min.y, c.z), ON_3dVector(0, -1, 0), ON_3dVector(1, 0, 0));
    add(ON_3dPoint(c.x, c.y, b.m_max.z), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0));
    add(ON_3dPoint(c.x, c.y, b.m_min.z), ON_3dVector(0, 0, -1), ON_3dVector(1, 0, 0));
    return out;
}

std::vector<AggRule> parseAggRules(const std::string& text, std::string& why)
{
    std::vector<AggRule> rules;
    std::string cur;
    auto flush = [&]() {
        const std::string t = trim(cur);
        cur.clear();
        if (t.empty()) return true;
        const size_t gt = t.find('>');
        if (gt == std::string::npos) {
            why = "A rule is written A0>B1 (connector 0 of part A takes connector 1 of part B); '" + t + "' has no '>'.";
            return false;
        }
        AggRule r;
        std::string l = t.substr(0, gt), rr = t.substr(gt + 1);
        if (!l.empty() && l.back() == '-') l.pop_back();  // "A0->B1"
        if (!rr.empty() && rr.front() == '>') rr.erase(rr.begin());
        splitSide(l, r.a, r.ca);
        splitSide(rr, r.b, r.cb);
        rules.push_back(r);
        return true;
    };
    for (char ch : text) {
        if (ch == ';' || ch == '\n' || ch == ',') {
            if (!flush()) return {};
        } else cur += ch;
    }
    if (!flush()) return {};
    return rules;
}

AggResult aggregate(const std::vector<AggPart>& parts, const std::vector<AggRule>& rulesIn, const AggOptions& o)
{
    AggResult res;
    if (parts.empty()) return res.why = "No parts.", res;
    std::vector<PartInfo> pi;
    for (const AggPart& p : parts) pi.push_back(info(p));
    std::vector<AggRule> rules = rulesIn;
    if (rules.empty()) rules.push_back(AggRule{});
    double size = 0;
    for (const PartInfo& p : pi) size = std::max(size, 2 * p.radius);
    const double tol = std::max(1e-9, 1e-4 * size);
    const int turns = std::clamp(o.turns, 1, 12);
    std::mt19937 rng(o.seed ? o.seed : 1u);
    auto uni = [&]() { return dn::UniformReal(0, 1)(rng); };

    struct Placed {
        int part;
        ON_Xform xf, inv;
        ON_3dPoint centre;
        double radius;
    };
    std::vector<Placed> placed;
    struct Open {
        int placed, conn;
        ON_Plane plane;  // in the world
        bool free = true;
    };
    std::vector<Open> open;

    auto connectorWorld = [&](int part, int c, const ON_Xform& xf) {
        ON_Plane p = parts[size_t(part)].connectors[size_t(c)];
        p.Transform(xf);
        return cleanPlane(p);
    };
    // Whether part `part` placed by `xf` passes into a placed part (or leaves the boundary).
    auto fits = [&](int part, const ON_Xform& xf, int skipCollideWith = -1) {
        (void)skipCollideWith;
        const PartInfo& P = pi[size_t(part)];
        ON_3dPoint c = P.centre;
        c.Transform(xf);
        if (o.boundary) {
            for (const ON_3dPoint& s : P.samples) {
                ON_3dPoint q = s;
                q.Transform(xf);
                if (o.boundary->winding(q) < 0.5) {
                    ++res.outside;
                    return false;
                }
            }
        }
        if (!o.collide) return true;
        ON_Xform inv = xf;
        inv.Invert();
        for (size_t k = 0; k < placed.size(); ++k) {
            const Placed& Q = placed[k];
            if (c.DistanceTo(Q.centre) > P.radius + Q.radius) continue;
            const PartInfo& QI = pi[size_t(Q.part)];
            // Our points in it, its points in us.
            for (const ON_3dPoint& s : P.samples) {
                ON_3dPoint q = s;
                q.Transform(xf);
                if (q.DistanceTo(Q.centre) > Q.radius) continue;
                q.Transform(Q.inv);
                if (QI.inside(q)) {
                    ++res.clashes;
                    return false;
                }
            }
            for (const ON_3dPoint& s : QI.samples) {
                ON_3dPoint q = s;
                q.Transform(Q.xf);
                if (q.DistanceTo(c) > P.radius) continue;
                q.Transform(inv);
                if (P.inside(q)) {
                    ++res.clashes;
                    return false;
                }
            }
        }
        return true;
    };
    auto place = [&](int part, const ON_Xform& xf, int parent, int usedConn, int openIndex) {
        Placed p;
        p.part = part;
        p.xf = xf;
        p.inv = xf;
        p.inv.Invert();
        p.centre = pi[size_t(part)].centre;
        p.centre.Transform(xf);
        p.radius = pi[size_t(part)].radius;
        placed.push_back(p);
        const int me = int(placed.size()) - 1;
        res.placed.push_back({part, xf, parent});
        if (parent >= 0) res.links.push_back({parent, me});
        if (openIndex >= 0) open[size_t(openIndex)].free = false;
        for (int c = 0; c < int(parts[size_t(part)].connectors.size()); ++c) {
            if (c == usedConn) continue;
            const ON_Plane w = connectorWorld(part, c, xf);
            // A connector that meets a free one of another part (same place, facing it) closes both.
            bool met = false;
            for (Open& op : open) {
                if (!op.free || op.placed == me) continue;
                if (op.plane.origin.DistanceTo(w.origin) <= 10 * tol && op.plane.zaxis * w.zaxis < -0.99) {
                    op.free = false;
                    met = true;
                    res.links.push_back({op.placed, me});
                    break;
                }
            }
            if (!met) open.push_back({me, c, w, true});
        }
    };

    // The first part, its drawing's origin moved to the start plane.
    const int start = std::clamp(o.start, 0, int(parts.size()) - 1);
    {
        ON_Xform x;
        x.Rotation(ON_Plane::World_xy, o.startPlane);
        if (!fits(start, x)) return res.why = "The first part does not fit (outside the boundary?).", res;
        place(start, x, -1, -1, -1);
    }
    // A candidate: open connector `oi` takes part `part`'s connector `c`, turned `turn`.
    struct Cand {
        int oi, part, c, turn;
        double score;
    };
    auto xformFor = [&](const Cand& k) {
        const ON_Plane target = meetFrame(open[size_t(k.oi)].plane, k.turn, turns);
        ON_Xform x;
        x.Rotation(cleanPlane(parts[size_t(k.part)].connectors[size_t(k.c)]), target);
        return x;
    };
    // The (part, connector) pairs that may join open connector `op` by rule `r` (forward: op is the rule's left side).
    auto options = [&](const Open& op, const AggRule& r, bool forward, std::vector<std::pair<int, int>>& out) {
        const std::string& myName = parts[size_t(placed[size_t(op.placed)].part)].name;
        const std::string& wantMe = forward ? r.a : r.b;
        const int wantMyConn = forward ? r.ca : r.cb;
        if (!nameMatches(wantMe, myName) || (wantMyConn >= 0 && wantMyConn != op.conn)) return;
        const std::string& wantNew = forward ? r.b : r.a;
        const int wantNewConn = forward ? r.cb : r.ca;
        for (int p = 0; p < int(parts.size()); ++p) {
            if (!nameMatches(wantNew, parts[size_t(p)].name)) continue;
            for (int c = 0; c < int(parts[size_t(p)].connectors.size()); ++c)
                if (wantNewConn < 0 || wantNewConn == c) out.push_back({p, c});
        }
    };
    std::vector<ON_3dPoint> pulls = o.attractors;
    const ON_3dPoint home = placed[0].centre;
    auto scoreOf = [&](const Cand& k) {
        ON_3dPoint c = pi[size_t(k.part)].centre;
        c.Transform(xformFor(k));
        double d = 1e300;
        if (pulls.empty()) d = c.DistanceTo(home);
        for (const ON_3dPoint& a : pulls) d = std::min(d, c.DistanceTo(a));
        return d + o.randomness * size * uni();
    };

    int ruleTurn = 0, idleRules = 0;
    const int count = std::max(1, o.count);
    int attempts = 0;
    std::set<std::tuple<int, int, int, int>> dead;  // (open connector, part, its connector, turn) that did not fit
    const int maxAttempts = 50 * count + 500;
    while (int(placed.size()) < count && attempts < maxAttempts) {
        if (o.stop && o.stop()) return res.why = "Stopped.", res;
        ++attempts;
        std::vector<int> free;
        for (int i = 0; i < int(open.size()); ++i)
            if (open[size_t(i)].free) free.push_back(i);
        if (free.empty()) break;
        bool done = false;
        if (o.mode == AggMode::Grammar) {
            // Rule ruleTurn on the oldest connector it fits.
            const AggRule& r = rules[size_t(ruleTurn % int(rules.size()))];
            ++ruleTurn;
            for (int oi : free) {
                std::vector<std::pair<int, int>> opts;
                options(open[size_t(oi)], r, true, opts);
                for (const auto& [p, c] : opts) {
                    for (int t = 0; t < turns && !done; ++t) {
                        ++res.tried;
                        const Cand k{oi, p, c, t, 0};
                        const ON_Xform x = xformFor(k);
                        if (fits(p, x)) {
                            place(p, x, open[size_t(oi)].placed, c, oi);
                            done = true;
                        }
                    }
                    if (done) break;
                }
                if (done) break;
            }
            idleRules = done ? 0 : idleRules + 1;
            if (idleRules >= int(rules.size())) break;  // no rule fits anywhere
            continue;
        }
        // Random: one free connector at a time, every way a part may join it in random order; Field: the free
        // connectors (at most 64), every way, best score first. Placed parts and the boundary never go away, so a way
        // that failed once fails for good: it is not tried again, and a connector with no way left is closed.
        dn::sameShuffle(free.begin(), free.end(), rng);
        free.resize(o.mode == AggMode::Field ? std::min<size_t>(free.size(), 64) : 1);
        std::vector<Cand> cands;
        for (int oi : free) {
            const size_t before = cands.size();
            for (const AggRule& r : rules)
                for (int dir = 0; dir < 2; ++dir) {
                    std::vector<std::pair<int, int>> opts;
                    options(open[size_t(oi)], r, dir == 0, opts);
                    for (const auto& [p, c] : opts)
                        for (int t = 0; t < turns; ++t)
                            if (!dead.count(std::make_tuple(oi, p, c, t))) cands.push_back({oi, p, c, t, 0});
                }
            if (cands.size() == before) open[size_t(oi)].free = false;  // nothing fits it (or no rule takes it)
        }
        if (o.mode == AggMode::Field) {
            for (Cand& k : cands) k.score = scoreOf(k);
            std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score < y.score; });
        } else dn::sameShuffle(cands.begin(), cands.end(), rng);
        const size_t tryAt = std::min<size_t>(cands.size(), 256);
        for (size_t i = 0; i < tryAt && !done; ++i) {
            ++res.tried;
            const Cand& k = cands[i];
            const ON_Xform x = xformFor(k);
            if (fits(k.part, x)) {
                place(k.part, x, open[size_t(k.oi)].placed, k.c, k.oi);
                done = true;
            } else dead.insert(std::make_tuple(k.oi, k.part, k.c, k.turn));
        }
    }
    for (const Open& op : open)
        if (op.free) res.open.push_back(op.plane);
    return res;
}

// ---------------------------------------------------------------- phyllotaxis

namespace {

void sizesFromNeighbours(std::vector<PhylloPoint>& pts)
{
    // Half the distance to the nearest other point (a grid hash).
    if (pts.size() < 2) return;
    ON_BoundingBox b;
    for (const auto& p : pts) b.Set(p.p, true);
    const double cell = std::max(1e-9, b.Diagonal().Length() / std::sqrt(double(pts.size())));
    std::map<std::tuple<long, long, long>, std::vector<int>> grid;
    auto key = [&](const ON_3dPoint& p) {
        return std::make_tuple(long(std::floor(p.x / cell)), long(std::floor(p.y / cell)), long(std::floor(p.z / cell)));
    };
    for (int i = 0; i < int(pts.size()); ++i) grid[key(pts[size_t(i)].p)].push_back(i);
    for (int i = 0; i < int(pts.size()); ++i) {
        const auto [x, y, z] = key(pts[size_t(i)].p);
        double best = 1e300;
        for (int reach = 1; reach <= 4 && best == 1e300; ++reach)
            for (long dx = -reach; dx <= reach; ++dx)
                for (long dy = -reach; dy <= reach; ++dy)
                    for (long dz = -reach; dz <= reach; ++dz) {
                        auto it = grid.find({x + dx, y + dy, z + dz});
                        if (it == grid.end()) continue;
                        for (int j : it->second)
                            if (j != i) best = std::min(best, pts[size_t(i)].p.DistanceTo(pts[size_t(j)].p));
                    }
        pts[size_t(i)].size = best < 1e300 ? best / 2 : cell / 2;
    }
}

}  // namespace

std::vector<PhylloPoint> phyllotaxis(const PhylloOptions& o)
{
    std::vector<PhylloPoint> out;
    const int n = std::max(1, o.count);
    const double a = o.angle * kPi / 180;
    for (int k = 0; k < n; ++k) {
        PhylloPoint p;
        const double th = k * a;
        switch (o.shape) {
        case PhylloShape::Disc: {
            const double r = o.spacing * std::sqrt(double(k));
            p.p = ON_3dPoint(r * std::cos(th), r * std::sin(th), 0);
            p.normal = ON_3dVector(0, 0, 1);
            break;
        }
        case PhylloShape::Sphere: {
            // Equal area: even steps in z.
            const double z = 1 - (2.0 * k + 1) / n, rr = std::sqrt(std::max(0.0, 1 - z * z));
            p.normal = ON_3dVector(rr * std::cos(th), rr * std::sin(th), z);
            p.p = ON_3dPoint(0, 0, 0) + p.normal * o.radius;
            break;
        }
        case PhylloShape::Cylinder: {
            const double z = o.height * (k + 0.5) / n;
            p.normal = ON_3dVector(std::cos(th), std::sin(th), 0);
            p.p = ON_3dPoint(o.radius * std::cos(th), o.radius * std::sin(th), z);
            break;
        }
        case PhylloShape::Cone: {
            // Apex at the top: equal area down the slant means the slant distance grows as sqrt(k).
            const double f = std::sqrt((k + 0.5) / n);
            const double r = o.radius * f, z = o.height * (1 - f);
            const double slant = std::hypot(o.radius, o.height);
            p.normal = ON_3dVector(std::cos(th) * o.height / slant, std::sin(th) * o.height / slant, o.radius / slant);
            p.p = ON_3dPoint(r * std::cos(th), r * std::sin(th), z);
            break;
        }
        }
        out.push_back(p);
    }
    sizesFromNeighbours(out);
    return out;
}

std::vector<PhylloPoint> phyllotaxisOnSurface(const ON_Surface& s, int count, double angleDeg)
{
    std::vector<PhylloPoint> out;
    const int n = std::max(1, count);
    const ON_Interval U = s.Domain(0), V = s.Domain(1);
    // The area up to each of m strips along v (each strip's area from a row of small quads).
    const int m = 200, cu = 48;
    std::vector<double> cum(m + 1, 0);
    for (int j = 0; j < m; ++j) {
        double a = 0;
        for (int i = 0; i < cu; ++i) {
            const ON_3dPoint p00 = s.PointAt(U.ParameterAt(double(i) / cu), V.ParameterAt(double(j) / m));
            const ON_3dPoint p10 = s.PointAt(U.ParameterAt(double(i + 1) / cu), V.ParameterAt(double(j) / m));
            const ON_3dPoint p01 = s.PointAt(U.ParameterAt(double(i) / cu), V.ParameterAt(double(j + 1) / m));
            const ON_3dPoint p11 = s.PointAt(U.ParameterAt(double(i + 1) / cu), V.ParameterAt(double(j + 1) / m));
            a += 0.5 * (ON_CrossProduct(p10 - p00, p01 - p00).Length() + ON_CrossProduct(p10 - p11, p01 - p11).Length());
        }
        cum[size_t(j) + 1] = cum[size_t(j)] + a;
    }
    const double total = cum[size_t(m)];
    if (!(total > 0)) return out;
    const double turn = angleDeg / 360.0;
    for (int k = 0; k < n; ++k) {
        const double want = total * (k + 0.5) / n;
        const size_t j = size_t(std::upper_bound(cum.begin(), cum.end(), want) - cum.begin());
        const size_t j0 = std::clamp<size_t>(j, 1, size_t(m)) - 1;
        const double span = cum[j0 + 1] - cum[j0];
        const double fv = (double(j0) + (span > 0 ? (want - cum[j0]) / span : 0)) / m;
        double fu = k * turn;
        fu -= std::floor(fu);
        const double u = U.ParameterAt(fu), v = V.ParameterAt(fv);
        PhylloPoint p;
        p.p = s.PointAt(u, v);
        p.normal = s.NormalAt(u, v);
        out.push_back(p);
    }
    sizesFromNeighbours(out);
    return out;
}

std::vector<ON_Polyline> parastichies(const std::vector<PhylloPoint>& pts, int* first, int* second)
{
    std::vector<ON_Polyline> out;
    const int n = int(pts.size());
    if (n < 8) return out;
    // Fibonacci steps; for each the mean distance k -> k + F over the outer half (where the families are seen).
    std::vector<int> fib = {1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233, 377};
    std::vector<std::pair<double, int>> score;
    for (int F : fib) {
        if (F >= n / 2) break;
        double sum = 0;
        int c = 0;
        for (int k = n / 2; k + F < n; ++k) {
            sum += pts[size_t(k)].p.DistanceTo(pts[size_t(k + F)].p) / std::max(1e-12, pts[size_t(k)].size * 2);
            ++c;
        }
        if (c) score.push_back({sum / c, F});
    }
    if (score.size() < 2) return out;
    std::sort(score.begin(), score.end());
    const int f1 = std::min(score[0].second, score[1].second), f2 = std::max(score[0].second, score[1].second);
    if (first) *first = f1;
    if (second) *second = f2;
    for (int F : {f1, f2})
        for (int s = 0; s < F; ++s) {
            ON_Polyline l;
            for (int k = s; k < n; k += F) {
                // A family line breaks where the next point is far (near the middle the families change).
                if (l.Count() && pts[size_t(k)].p.DistanceTo(l[l.Count() - 1]) > 3.0 * std::max(pts[size_t(k)].size, 1e-12) * 2) {
                    if (l.Count() >= 3) out.push_back(l);
                    l.Empty();
                }
                l.Append(pts[size_t(k)].p);
            }
            if (l.Count() >= 3) out.push_back(l);
        }
    return out;
}

// ---------------------------------------------------------------- iterated function systems

bool ifsIsCurve(IfsPreset p) { return p == IfsPreset::Dragon || p == IfsPreset::Levy || p == IfsPreset::Koch || p == IfsPreset::Arrowhead; }

std::vector<AffineMap> ifsMaps(IfsPreset p)
{
    switch (p) {
    case IfsPreset::Fern:  // Barnsley's fern (Barnsley, Fractals Everywhere, 1988)
        return {{0, 0, 0, 0.16, 0, 0, 0.01}, {0.85, 0.04, -0.04, 0.85, 0, 1.6, 0.85}, {0.2, -0.26, 0.23, 0.22, 0, 1.6, 0.07},
                {-0.15, 0.28, 0.26, 0.24, 0, 0.44, 0.07}};
    case IfsPreset::Sierpinski:
        return {{0.5, 0, 0, 0.5, 0, 0, 1}, {0.5, 0, 0, 0.5, 0.5, 0, 1}, {0.5, 0, 0, 0.5, 0.25, 0.5 * std::sqrt(3.0) / 2, 1}};
    case IfsPreset::Carpet: {
        std::vector<AffineMap> m;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
                if (!(i == 1 && j == 1)) m.push_back({1.0 / 3, 0, 0, 1.0 / 3, i / 3.0, j / 3.0, 1});
        return m;
    }
    case IfsPreset::Tree:  // a trunk and three turned, shrunk copies
        return {{0, 0, 0, 0.5, 0, 0, 0.05}, {0.42, -0.42, 0.42, 0.42, 0, 0.2, 0.4}, {0.42, 0.42, -0.42, 0.42, 0, 0.2, 0.4},
                {0.1, 0, 0, 0.1, 0, 0.2, 0.15}};
    case IfsPreset::Maple:
        return {{0.14, 0.01, 0, 0.51, -0.08, -1.31, 0.1}, {0.43, 0.52, -0.45, 0.5, 1.49, -0.75, 0.35},
                {0.45, -0.49, 0.47, 0.47, -1.62, -0.74, 0.35}, {0.49, 0, 0, 0.51, 0.02, 1.62, 0.2}};
    default:
        return {};
    }
}

std::vector<AffineMap> parseMaps(const std::string& text, std::string& why)
{
    std::vector<AffineMap> out;
    std::string part;
    std::stringstream all(text);
    while (std::getline(all, part, ';')) {
        for (char& c : part)
            if (c == ',' || c == '\n') c = ' ';
        std::stringstream ss(part);
        std::vector<double> v;
        double x;
        while (ss >> x) v.push_back(x);
        if (v.empty()) continue;
        if (v.size() != 6 && v.size() != 7) {
            why = "Each map is six numbers a b c d e f (x' = a x + b y + e, y' = c x + d y + f) and maybe a weight, maps separated by ';'.";
            return {};
        }
        AffineMap m{v[0], v[1], v[2], v[3], v[4], v[5], v.size() == 7 ? v[6] : -1};
        out.push_back(m);
    }
    return out;
}

std::vector<ON_2dPoint> chaosGame(const std::vector<AffineMap>& mapsIn, int count, unsigned seed)
{
    std::vector<ON_2dPoint> out;
    if (mapsIn.empty() || count <= 0) return out;
    std::vector<AffineMap> maps = mapsIn;
    // Weights not given: by the map's area (|det|), at least a little.
    std::vector<double> w;
    for (AffineMap& m : maps) {
        if (m.p < 0) m.p = std::max(0.01, std::abs(m.a * m.d - m.b * m.c));
        w.push_back(std::max(0.0, m.p));
    }
    std::discrete_distribution<int> pick(w.begin(), w.end());
    std::mt19937 rng(seed ? seed : 1u);
    double x = 0, y = 0;
    out.reserve(size_t(count));
    for (int i = 0; i < count + 30; ++i) {
        const AffineMap& m = maps[size_t(pick(rng))];
        const double nx = m.a * x + m.b * y + m.e, ny = m.c * x + m.d * y + m.f;
        x = nx, y = ny;
        if (i >= 30) out.push_back(ON_2dPoint(x, y));
    }
    return out;
}

std::vector<ON_2dPoint> ifsCurve(IfsPreset p, int iterations)
{
    // Turtle rewriting: F draw, + left, - right; each preset's axiom, rules and angle.
    std::string s, rf, rx, ry;
    double ang = 90;
    switch (p) {
    case IfsPreset::Dragon:
        s = "FX", rx = "X+YF+", ry = "-FX-Y", ang = 90;
        break;
    case IfsPreset::Levy:
        s = "F", rf = "+F--F+", ang = 45;
        break;
    case IfsPreset::Koch:
        s = "F--F--F", rf = "F+F--F+F", ang = 60;
        break;
    case IfsPreset::Arrowhead:
        s = "XF", rx = "YF+XF+Y", ry = "XF-YF-X", ang = 60;
        break;
    default:
        return {};
    }
    for (int i = 0; i < iterations && s.size() < 4000000; ++i) {
        std::string t;
        t.reserve(s.size() * 3);
        for (char c : s) {
            if (c == 'F' && !rf.empty()) t += rf;
            else if (c == 'X' && !rx.empty()) t += rx;
            else if (c == 'Y' && !ry.empty()) t += ry;
            else t += c;
        }
        s.swap(t);
    }
    std::vector<ON_2dPoint> out = {ON_2dPoint(0, 0)};
    double x = 0, y = 0, h = 0;
    const double a = ang * kPi / 180;
    for (char c : s) {
        if (c == 'F') {
            x += std::cos(h), y += std::sin(h);
            out.push_back(ON_2dPoint(x, y));
        } else if (c == '+') h += a;
        else if (c == '-') h -= a;
    }
    return out;
}

// ---------------------------------------------------------------- strange attractors

namespace {

ON_3dVector flow(AttractorType t, const ON_3dPoint& p)
{
    const double x = p.x, y = p.y, z = p.z;
    switch (t) {
    case AttractorType::Lorenz:
        return ON_3dVector(10 * (y - x), x * (28 - z) - y, x * y - 8.0 / 3 * z);
    case AttractorType::Rossler:
        return ON_3dVector(-y - z, x + 0.2 * y, 0.2 + z * (x - 5.7));
    case AttractorType::Aizawa: {
        const double a = 0.95, b = 0.7, c = 0.6, d = 3.5, e = 0.25, f = 0.1;
        return ON_3dVector((z - b) * x - d * y, d * x + (z - b) * y, c + a * z - z * z * z / 3 - (x * x + y * y) * (1 + e * z) + f * z * x * x * x);
    }
    case AttractorType::Thomas: {
        const double b = 0.208186;
        return ON_3dVector(std::sin(y) - b * x, std::sin(z) - b * y, std::sin(x) - b * z);
    }
    case AttractorType::Halvorsen: {
        const double a = 1.89;
        return ON_3dVector(-a * x - 4 * y - 4 * z - y * y, -a * y - 4 * z - 4 * x - z * z, -a * z - 4 * x - 4 * y - x * x);
    }
    case AttractorType::Chen:
        return ON_3dVector(5 * x - y * z, -10 * y + x * z, -0.38 * z + x * y / 3);
    case AttractorType::Dadras:
        return ON_3dVector(y - 3 * x + 2.7 * y * z, 1.7 * y - x * z + z, 2 * x * y - 9 * z);
    }
    return ON_3dVector(0, 0, 0);
}

}  // namespace

double attractorStep(AttractorType t)
{
    switch (t) {
    case AttractorType::Lorenz: return 0.005;
    case AttractorType::Rossler: return 0.02;
    case AttractorType::Aizawa: return 0.01;
    case AttractorType::Thomas: return 0.05;
    case AttractorType::Halvorsen: return 0.005;
    case AttractorType::Chen: return 0.005;
    case AttractorType::Dadras: return 0.005;
    }
    return 0.01;
}

ON_3dPoint attractorStart(AttractorType t)
{
    switch (t) {
    case AttractorType::Lorenz: return ON_3dPoint(1, 1, 1);
    case AttractorType::Rossler: return ON_3dPoint(1, 1, 0);
    case AttractorType::Aizawa: return ON_3dPoint(0.1, 0, 0);
    case AttractorType::Thomas: return ON_3dPoint(1.1, 1.1, -0.01);
    case AttractorType::Halvorsen: return ON_3dPoint(-1.48, -1.51, 2.04);
    case AttractorType::Chen: return ON_3dPoint(-7, -5, -10);
    case AttractorType::Dadras: return ON_3dPoint(1.1, 2.1, -2);
    }
    return ON_3dPoint(1, 1, 1);
}

std::vector<ON_Polyline> attractorTrails(AttractorType t, int trails, int steps, double dt, int skip, const ON_3dPoint& start, unsigned seed)
{
    std::vector<ON_Polyline> out;
    if (!(dt > 0)) dt = attractorStep(t);
    std::mt19937 rng(seed ? seed : 1u);
    std::normal_distribution<double> jit(0, 0.05);
    for (int k = 0; k < std::max(1, trails); ++k) {
        ON_3dPoint p = start;
        if (k > 0) p += ON_3dVector{jit(rng), jit(rng), jit(rng)};
        ON_Polyline l;
        for (int i = 0; i < skip + steps; ++i) {
            const ON_3dVector k1 = flow(t, p), k2 = flow(t, p + 0.5 * dt * k1), k3 = flow(t, p + 0.5 * dt * k2), k4 = flow(t, p + dt * k3);
            p += (dt / 6) * (k1 + 2 * k2 + 2 * k3 + k4);
            if (!p.IsValid() || std::abs(p.x) > 1e6 || std::abs(p.y) > 1e6 || std::abs(p.z) > 1e6) break;
            if (i >= skip) l.Append(p);
        }
        if (l.Count() >= 2) out.push_back(l);
    }
    return out;
}

}  // namespace dn::nodes::gen

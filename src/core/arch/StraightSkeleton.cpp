// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45A: the weighted straight skeleton (StraightSkeleton.h). See docs/commands/procedural_architecture.md, 直骨架.
#include "core/arch/StraightSkeleton.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>

namespace dn::arch::skel {

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0, n = p.size(); i < n; ++i) {
        const ON_2dPoint& u = p[i];
        const ON_2dPoint& v = p[(i + 1) % n];
        a += u.x * v.y - v.x * u.y;
    }
    return a / 2;
}

bool pointInLoop(const ON_2dPoint& q, const std::vector<ON_2dPoint>& p)
{
    bool in = false;
    for (size_t i = 0, n = p.size(), j = n - 1; i < n; j = i++) {
        const ON_2dPoint& a = p[i];
        const ON_2dPoint& b = p[j];
        if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

std::vector<int> nestingDepth(const std::vector<Loop>& loops)
{
    std::vector<int> depth(loops.size(), 0);
    for (size_t i = 0; i < loops.size(); ++i) {
        if (loops[i].pts.empty()) continue;
        // A point just inside the loop's first edge's middle would be safer than its first point against shared
        // corners; the middle of the first edge is good enough for loops that do not touch.
        const ON_2dPoint q = loops[i].pts.size() > 1 ? (loops[i].pts[0] + loops[i].pts[1]) * 0.5 : loops[i].pts[0];
        for (size_t j = 0; j < loops.size(); ++j)
            if (j != i && loops[j].pts.size() >= 3 && pointInLoop(q, loops[j].pts)) ++depth[i];
    }
    return depth;
}

namespace {

double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }
ON_2dVector dirOf(const Line& l) { return ON_2dVector(l.n.y, -l.n.x); }

struct Vtx {
    ON_2dPoint o;
    double t0 = 0;
    ON_2dVector v = ON_2dVector(0, 0);
    int in = -1, out = -1, prev = -1, next = -1, node = -1;
    bool alive = true, degenerate = false, reflex = false, ready = false;
    ON_2dPoint at(double t) const { return o + v * (t - t0); }
};

struct Ev {
    double t = 0;
    int type = 0;  // 0 an edge shrinks to nothing (a -> b), 1 corner a reaches line `line`
    double key = 0;
    int a = -1, b = -1, line = -1;
};
struct EvLater {
    bool operator()(const Ev& x, const Ev& y) const
    {
        if (x.t != y.t) return x.t > y.t;
        if (x.type != y.type) return x.type > y.type;
        return x.key > y.key;
    }
};

// One edge of a cleaned loop.
struct CEdge {
    ON_2dPoint p;  // its start
    double speed = 1;
    std::vector<std::pair<int, int>> sources;
};

class Engine {
public:
    Result& R;
    double maxTime;
    double scale = 1, epsLen = 1e-12;
    double now = 0;
    std::vector<Vtx> vs;
    std::vector<std::vector<int>> piecesOf;  // per line: vertices whose out is the line (some may be dead)
    std::priority_queue<Ev, std::vector<Ev>, EvLater> q;
    int aliveCount = 0;
    bool failed = false;

    Engine(Result& r, double mt) : R(r), maxTime(mt) {}

    int newNode(const ON_2dPoint& p)
    {
        R.nodes.push_back({p, now});
        return int(R.nodes.size()) - 1;
    }

    int newVertex(const ON_2dPoint& p, int in, int out, int prev, int next, int node)
    {
        Vtx w;
        w.o = p, w.t0 = now, w.in = in, w.out = out, w.prev = prev, w.next = next, w.node = node;
        vs.push_back(w);
        const int i = int(vs.size()) - 1;
        if (prev >= 0) vs[size_t(prev)].next = i;
        if (next >= 0) vs[size_t(next)].prev = i;
        piecesOf[size_t(out)].push_back(i);
        ++aliveCount;
        return i;
    }

    void kill(int i, int node)
    {
        Vtx& v = vs[size_t(i)];
        if (!v.alive) return;
        v.alive = false;
        --aliveCount;
        if (node != v.node) R.arcs.push_back({v.node, node, v.in, v.out, v.reflex});
    }

    // 0: fine (`vel` set); 1: parallel, same side, different speeds (needs a wall); 2: parallel, facing.
    int velocity(int li, int lo, ON_2dVector& vel) const
    {
        const Line& a = R.lines[size_t(li)];
        const Line& b = R.lines[size_t(lo)];
        const double det = a.n.x * b.n.y - a.n.y * b.n.x;
        if (std::fabs(det) > 1e-10) {
            vel.x = (a.speed * b.n.y - a.n.y * b.speed) / det;
            vel.y = (a.n.x * b.speed - b.n.x * a.speed) / det;
            return 0;
        }
        if (a.n * b.n > 0) {
            if (std::fabs(a.speed - b.speed) <= 1e-12 * std::max(1.0, std::max(a.speed, b.speed))) {
                ON_2dVector n = a.n + b.n;
                n.Unitize();
                vel = n * a.speed;
                return 0;
            }
            return 1;
        }
        vel = ON_2dVector(0, 0);
        return 2;
    }

    void pushEdge(int ai)
    {
        if (ai < 0) return;
        const Vtx& a = vs[size_t(ai)];
        if (!a.alive) return;
        const int bi = a.next;
        if (bi == ai) return;
        const Vtx& b = vs[size_t(bi)];
        if (a.degenerate || b.degenerate || !a.ready || !b.ready) return;
        const ON_2dVector d = dirOf(R.lines[size_t(a.out)]);
        const double len = d * (b.at(now) - a.at(now));
        const double rate = d * (b.v - a.v);
        double t;
        if (rate < -1e-12) t = now + std::max(len, 0.0) / -rate;
        else if (len <= epsLen && rate <= 1e-12) t = now;
        else return;
        if (!std::isfinite(t)) return;
        q.push({t, 0, std::max(len, 0.0), ai, bi, -1});
    }

    void pushSplits(int vi)
    {
        const Vtx& v = vs[size_t(vi)];
        const ON_2dPoint p = v.at(now);
        for (size_t li = 0; li < R.lines.size(); ++li) {
            if (int(li) == v.in || int(li) == v.out || piecesOf[li].empty()) continue;
            const Line& l = R.lines[li];
            const double closing = l.speed - l.n * v.v;
            if (closing <= 1e-12) continue;
            const double gap = l.n * p - (l.c + l.speed * now);
            if (gap < -epsLen) continue;
            const double t = now + std::max(gap, 0.0) / closing;
            if (!std::isfinite(t) || t > maxTime) continue;
            q.push({t, 1, 0, vi, -1, int(li)});
        }
    }

    // A wall (a line of speed 0) between two parallel edges on the same side moving at different speeds.
    void insertWall(int wi)
    {
        const Vtx w = vs[size_t(wi)];
        const Line li = R.lines[size_t(w.in)];
        const Line lo = R.lines[size_t(w.out)];
        const ON_2dVector d = dirOf(li);
        Line wall;
        wall.n = li.speed > lo.speed ? d : -d;
        wall.c = wall.n * ON_2dVector(w.o);
        wall.speed = 0;
        wall.startNode = wall.endNode = w.node;
        R.lines.push_back(wall);
        piecesOf.emplace_back();
        const int wl = int(R.lines.size()) - 1;
        vs[size_t(wi)].alive = false;  // replaced at once, no arc
        --aliveCount;
        const int v1 = newVertex(w.o, w.in, wl, w.prev, -1, w.node);
        const int v2 = newVertex(w.o, wl, w.out, v1, w.next, w.node);
        settle(v1);
        settle(v2);
    }

    // Two corners left: the two pieces between them lie on each other; the last ridge between them.
    void finishPair(int wi)
    {
        const int ci = vs[size_t(wi)].next;
        const Vtx& w = vs[size_t(wi)];
        const ON_2dPoint pc = vs[size_t(ci)].at(now);
        const ON_2dPoint pw = w.at(now);
        const int nw = w.t0 == now ? w.node : newNode(pw);
        const int m = pw.DistanceTo(pc) <= epsLen ? nw : newNode(pc);
        const int in = w.in, out = w.out;
        kill(wi, nw);
        kill(ci, m);
        if (m != nw) R.arcs.push_back({nw, m, in, out, false});
    }

    void resolveDegenerate(int wi)
    {
        const Vtx w = vs[size_t(wi)];
        const int p = w.prev, nx = w.next;
        if (p == nx) return finishPair(wi);
        const ON_2dPoint qp = vs[size_t(p)].at(now), qn = vs[size_t(nx)].at(now);
        if (w.o.DistanceTo(qp) <= w.o.DistanceTo(qn)) {
            const int n = newNode(qp);
            const Vtx pv = vs[size_t(p)];
            kill(wi, n);
            kill(p, n);
            const int u = newVertex(qp, pv.in, w.out, pv.prev, nx, n);
            settle(u);
        } else {
            const int n = newNode(qn);
            const Vtx nv = vs[size_t(nx)];
            kill(wi, n);
            kill(nx, n);
            const int u = newVertex(qn, w.in, nv.out, p, nv.next, n);
            settle(u);
        }
    }

    void settle(int wi)
    {
        if (failed || !vs[size_t(wi)].alive) return;
        if (++depthGuard > 200000) {
            failed = true;
            R.why = "the skeleton did not settle (too many steps at one time)";
            return;
        }
        Vtx& w = vs[size_t(wi)];
        if (w.next == wi) {
            kill(wi, w.node);
            return;
        }
        if (w.in == w.out) {  // two pieces of one line meet: one piece again
            const int p = w.prev, nx = w.next;
            w.alive = false;
            --aliveCount;
            vs[size_t(p)].next = nx;
            vs[size_t(nx)].prev = p;
            if (p == nx) return settle(p);
            pushEdge(p);
            return;
        }
        if (vs[size_t(w.next)].next == wi) return finishPair(wi);
        ON_2dVector vel;
        const int r = velocity(w.in, w.out, vel);
        if (r == 1) return insertWall(wi);
        if (r == 2) {
            w.degenerate = true;
            w.v = ON_2dVector(0, 0);
            return resolveDegenerate(wi);
        }
        w.v = vel;
        w.ready = true;
        w.reflex = cross(dirOf(R.lines[size_t(w.in)]), dirOf(R.lines[size_t(w.out)])) < -1e-10;
        const int p = w.prev;
        pushEdge(p);
        pushEdge(wi);
        if (w.reflex) pushSplits(wi);
    }
    long depthGuard = 0;

    bool edgeEvent(const Ev& e)
    {
        const int ai = e.a, bi = e.b;
        if (!vs[size_t(ai)].alive || !vs[size_t(bi)].alive || vs[size_t(ai)].next != bi) return false;
        const Vtx a = vs[size_t(ai)], b = vs[size_t(bi)];
        const ON_2dPoint p = (a.at(now) + b.at(now)) * 0.5;
        const int n = newNode(p);
        if (b.next == ai) {  // the last two: both pieces go
            kill(ai, n);
            kill(bi, n);
            return true;
        }
        kill(ai, n);
        kill(bi, n);
        const int w = newVertex(p, a.in, b.out, a.prev, b.next, n);
        settle(w);
        return true;
    }

    bool splitEvent(const Ev& e)
    {
        const int vi = e.a;
        if (!vs[size_t(vi)].alive || vs[size_t(vi)].degenerate) return false;
        const Vtx v = vs[size_t(vi)];
        const ON_2dPoint P = v.at(now);
        const Line& l = R.lines[size_t(e.line)];
        const ON_2dVector d = dirOf(l);
        if (std::fabs(l.n * P - (l.c + l.speed * now)) > 1e3 * epsLen + 1e-9 * std::fabs(l.c)) return false;
        const double tol = 1e2 * epsLen;
        int best = -1;
        double bestScore = -1e300;
        auto& ps = piecesOf[size_t(e.line)];
        for (size_t k = 0; k < ps.size(); ++k) {
            const int ai = ps[k];
            const Vtx& a = vs[size_t(ai)];
            if (!a.alive || a.out != e.line) continue;
            const int bi = a.next;
            if (ai == vi || bi == vi) continue;
            const ON_2dPoint A = a.at(now), B = vs[size_t(bi)].at(now);
            const double s = d * (P - A), len = d * (B - A);
            if (s < -tol || s > len + tol) continue;
            const double score = std::min(s, len - s);
            if (score > bestScore) bestScore = score, best = ai;
        }
        // Tidy the list now and then.
        if (ps.size() > 8) ps.erase(std::remove_if(ps.begin(), ps.end(), [&](int i) { return !vs[size_t(i)].alive || vs[size_t(i)].out != e.line; }), ps.end());
        if (best < 0) return false;
        const int ai = best, bi = vs[size_t(ai)].next;
        const int n = newNode(P);
        kill(vi, n);
        const int v1 = newVertex(P, v.in, e.line, v.prev, bi, n);
        const int v2 = newVertex(P, e.line, v.out, ai, v.next, n);
        settle(v1);
        settle(v2);
        return true;
    }
};

double edgeLen(const ON_2dPoint& a, const ON_2dPoint& b) { return a.DistanceTo(b); }

// Cleans a loop: no repeated points, no spikes, collinear runs of one speed one edge. Edges keep their sources.
std::vector<CEdge> cleanLoop(const Loop& L, int loopIndex, double eps)
{
    std::vector<CEdge> es;
    const size_t n = L.pts.size();
    for (size_t i = 0; i < n; ++i) {
        CEdge e;
        e.p = L.pts[i];
        e.speed = i < L.speeds.size() ? L.speeds[i] : (L.speeds.empty() ? 1.0 : L.speeds.back());
        e.sources = {{loopIndex, int(i)}};
        es.push_back(e);
    }
    bool changed = true;
    while (changed && es.size() >= 3) {
        changed = false;
        // Repeated points: the edge of length 0 goes.
        for (size_t i = 0; i < es.size() && es.size() >= 3; ++i) {
            const size_t j = (i + 1) % es.size();
            if (edgeLen(es[i].p, es[j].p) <= eps) {
                es.erase(es.begin() + long(i));
                changed = true;
                break;
            }
        }
        if (changed) continue;
        for (size_t i = 0; i < es.size() && es.size() >= 3; ++i) {
            const size_t m = es.size();
            const size_t h = (i + m - 1) % m, j = (i + 1) % m;
            ON_2dVector d0 = es[i].p - es[h].p, d1 = es[j].p - es[i].p;
            d0.Unitize();
            d1.Unitize();
            if (std::fabs(cross(d0, d1)) > 1e-10) continue;
            if (d0 * d1 > 0) {
                if (std::fabs(es[h].speed - es[i].speed) > 1e-12 * std::max(1.0, es[h].speed)) continue;  // a wall later
                for (const auto& s : es[i].sources) es[h].sources.push_back(s);
                es.erase(es.begin() + long(i));
            } else {
                // A spike: the point turns straight back. Drop it; the shorter edge is lost.
                es.erase(es.begin() + long(i));
            }
            changed = true;
            break;
        }
    }
    if (es.size() < 3) es.clear();
    return es;
}

}  // namespace

Result compute(const std::vector<Loop>& loopsIn, const Options& opt)
{
    Result R;
    // Scale and checks.
    ON_BoundingBox box;
    size_t total = 0;
    for (const Loop& l : loopsIn)
        for (size_t i = 0; i < l.pts.size(); ++i) {
            const ON_2dPoint& p = l.pts[i];
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                R.why = "a point is not a finite number";
                return R;
            }
            box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
            ++total;
        }
    for (const Loop& l : loopsIn)
        for (double s : l.speeds)
            if (!std::isfinite(s) || s < 0) {
                R.why = "a speed (weight) is negative or not a number";
                return R;
            }
    if (!box.IsValid() || total < 3) {
        R.why = "there is no polygon (fewer than three points)";
        return R;
    }
    const double scale = std::max(box.Diagonal().Length(), 1e-9);
    const double eps = 1e-9 * scale;

    // Orientation: outer loops counterclockwise, holes clockwise.
    const std::vector<int> depth = nestingDepth(loopsIn);
    std::vector<std::vector<CEdge>> loops;
    for (size_t i = 0; i < loopsIn.size(); ++i) {
        Loop l = loopsIn[i];
        if (l.pts.size() < 3) continue;
        std::vector<std::pair<int, int>> idx;
        const bool ccw = signedArea(l.pts) > 0;
        const bool wantCcw = depth[i] % 2 == 0;
        auto es = cleanLoop(l, int(i), eps);
        if (es.empty()) continue;
        if (ccw != wantCcw) {
            // Reverse: edge k (p_k -> p_k+1) becomes the edge from p_k+1 to p_k.
            std::vector<CEdge> r;
            const size_t m = es.size();
            for (size_t k = 0; k < m; ++k) {
                CEdge e;
                const size_t from = (m - k) % m;           // points in reverse
                const size_t edgeIdx = (from + m - 1) % m;  // the edge that ended at that point
                e.p = es[from].p;
                e.speed = es[edgeIdx].speed;
                e.sources = es[edgeIdx].sources;
                r.push_back(e);
            }
            es = r;
        }
        loops.push_back(es);
    }
    if (loops.empty()) {
        R.why = "the outline has no area";
        return R;
    }

    Engine E(R, opt.maxTime);
    E.scale = scale;
    E.epsLen = eps;
    // Lines.
    std::vector<std::vector<int>> lineOf(loops.size());
    for (size_t li = 0; li < loops.size(); ++li) {
        const auto& es = loops[li];
        for (size_t k = 0; k < es.size(); ++k) {
            const ON_2dPoint a = es[k].p, b = es[(k + 1) % es.size()].p;
            ON_2dVector d = b - a;
            d.Unitize();
            Line l;
            l.n = ON_2dVector(-d.y, d.x);
            l.c = l.n * ON_2dVector(a);
            l.speed = es[k].speed;
            l.sources = es[k].sources;
            R.lines.push_back(l);
            E.piecesOf.emplace_back();
            lineOf[li].push_back(int(R.lines.size()) - 1);
        }
    }
    // Corners: corner k between edge k-1 and edge k.
    std::vector<int> firstVertices;
    for (size_t li = 0; li < loops.size(); ++li) {
        const auto& es = loops[li];
        const size_t m = es.size();
        const int base = int(E.vs.size());
        for (size_t k = 0; k < m; ++k) {
            const int node = E.newNode(es[k].p);
            const int in = lineOf[li][(k + m - 1) % m], out = lineOf[li][k];
            R.lines[size_t(out)].startNode = node;
            R.lines[size_t(in)].endNode = node;
            Vtx w;
            w.o = es[k].p, w.t0 = 0, w.in = in, w.out = out, w.node = node;
            w.prev = base + int((k + m - 1) % m);
            w.next = base + int((k + 1) % m);
            E.vs.push_back(w);
            E.piecesOf[size_t(out)].push_back(int(E.vs.size()) - 1);
            ++E.aliveCount;
            firstVertices.push_back(int(E.vs.size()) - 1);
        }
    }
    for (int v : firstVertices) E.settle(v);

    const int maxEvents = opt.maxEvents > 0 ? opt.maxEvents : int(200 * total + 10000);
    while (!E.q.empty() && E.aliveCount > 0 && !E.failed) {
        const Ev e = E.q.top();
        if (e.t > opt.maxTime) break;
        E.q.pop();
        const double t = std::max(E.now, e.t);
        const double was = E.now;
        E.now = t;
        const bool done = e.type == 0 ? E.edgeEvent(e) : E.splitEvent(e);
        if (!done) {
            E.now = was > t ? was : t;
            continue;
        }
        R.endTime = E.now;
        if (++R.events > maxEvents) {
            R.why = "too many events (the outline may cross itself)";
            return R;
        }
    }
    if (E.failed) return R;
    if (E.aliveCount > 0) {
        if (!std::isfinite(opt.maxTime)) {
            R.why = "part of the outline never closes (its edges do not move: every speed there is 0)";
            return R;
        }
        // Stopped: what is left at maxTime.
        E.now = opt.maxTime;
        R.endTime = opt.maxTime;
        std::vector<int> endNode(E.vs.size(), -1);
        for (size_t i = 0; i < E.vs.size(); ++i)
            if (E.vs[i].alive) endNode[i] = E.newNode(E.vs[i].at(E.now));
        std::vector<char> seen(E.vs.size(), 0);
        for (size_t i = 0; i < E.vs.size(); ++i) {
            if (!E.vs[i].alive || seen[i]) continue;
            std::vector<int> loop, lines;
            int k = int(i);
            int guard = 0;
            do {
                seen[size_t(k)] = 1;
                loop.push_back(endNode[size_t(k)]);
                lines.push_back(E.vs[size_t(k)].out);
                k = E.vs[size_t(k)].next;
            } while (k != int(i) && ++guard < int(E.vs.size()) + 2);
            R.top.push_back(loop);
            R.topLines.push_back(lines);
        }
        for (size_t i = 0; i < E.vs.size(); ++i)
            if (E.vs[i].alive) E.kill(int(i), endNode[i]);
    }

    // Faces: each line's segments with its face on the left, chained by node.
    std::vector<std::vector<std::pair<int, int>>> segs(R.lines.size());
    for (size_t li = 0; li < R.lines.size(); ++li)
        if (R.lines[li].startNode != R.lines[li].endNode) segs[li].push_back({R.lines[li].startNode, R.lines[li].endNode});
    for (const Arc& a : R.arcs) {
        if (a.left >= 0) segs[size_t(a.left)].push_back({a.a, a.b});
        if (a.right >= 0) segs[size_t(a.right)].push_back({a.b, a.a});
    }
    for (size_t k = 0; k < R.top.size(); ++k) {
        const auto& loop = R.top[k];
        for (size_t i = 0; i < loop.size(); ++i) segs[size_t(R.topLines[k][i])].push_back({loop[(i + 1) % loop.size()], loop[i]});
    }
    for (size_t li = 0; li < R.lines.size(); ++li) {
        auto& s = segs[li];
        if (s.empty()) continue;
        std::multimap<int, size_t> from;
        for (size_t i = 0; i < s.size(); ++i) from.insert({s[i].first, i});
        std::vector<char> used(s.size(), 0);
        for (size_t start = 0; start < s.size(); ++start) {
            if (used[start]) continue;
            std::vector<int> nodes;
            size_t cur = start;
            bool closed = false;
            for (size_t step = 0; step <= s.size(); ++step) {
                used[cur] = 1;
                nodes.push_back(s[cur].first);
                const int to = s[cur].second;
                if (to == s[start].first) {
                    closed = true;
                    break;
                }
                auto range = from.equal_range(to);
                size_t nxt = SIZE_MAX;
                for (auto it = range.first; it != range.second; ++it)
                    if (!used[it->second]) {
                        nxt = it->second;
                        break;
                    }
                if (nxt == SIZE_MAX) break;
                cur = nxt;
            }
            if (closed && nodes.size() >= 3) R.faces.push_back({int(li), nodes});
        }
    }
    R.ok = true;
    return R;
}

std::vector<OffsetLoop> offsetMitred(const std::vector<Loop>& loopsIn, double d, std::string* why)
{
    std::vector<OffsetLoop> out;
    std::vector<Loop> loops;
    for (const Loop& l : loopsIn) {
        Loop c;
        c.pts = l.pts;
        loops.push_back(c);  // offsets move every edge at speed 1
    }
    if (std::fabs(d) < 1e-300) {
        for (size_t i = 0; i < loops.size(); ++i) {
            OffsetLoop o;
            o.pts = loops[i].pts;
            for (size_t k = 0; k < o.pts.size(); ++k) o.sources.push_back({int(i), int(k)});
            out.push_back(o);
        }
        return out;
    }
    int boxLoop = -1;
    if (d > 0) {
        ON_BoundingBox box;
        for (const Loop& l : loops)
            for (const auto& p : l.pts) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
        if (!box.IsValid()) return out;
        const double m = 2 * d + 0.1 * box.Diagonal().Length() + 1e-9;
        Loop b;
        b.pts = {ON_2dPoint(box.m_min.x - m, box.m_min.y - m), ON_2dPoint(box.m_max.x + m, box.m_min.y - m),
                 ON_2dPoint(box.m_max.x + m, box.m_max.y + m), ON_2dPoint(box.m_min.x - m, box.m_max.y + m)};
        boxLoop = int(loops.size());
        loops.push_back(b);
    }
    Options o;
    o.maxTime = std::fabs(d);
    const Result r = compute(loops, o);
    if (!r.ok) {
        if (why) *why = r.why;
        return out;
    }
    for (size_t k = 0; k < r.top.size(); ++k) {
        OffsetLoop ol;
        bool fromBox = false;
        for (size_t i = 0; i < r.top[k].size(); ++i) {
            ol.pts.push_back(r.nodes[size_t(r.top[k][i])].p);
            const Line& l = r.lines[size_t(r.topLines[k][i])];
            const auto s = l.sources.empty() ? std::pair<int, int>{-1, -1} : l.sources.front();
            if (s.first == boxLoop && boxLoop >= 0) fromBox = true;
            ol.sources.push_back(s);
        }
        if (fromBox) continue;
        // Drop repeated points (with their edge).
        OffsetLoop clean;
        for (size_t i = 0; i < ol.pts.size(); ++i) {
            const auto& nx = ol.pts[(i + 1) % ol.pts.size()];
            if (ol.pts[i].DistanceTo(nx) <= 1e-12 * (1 + std::fabs(d))) continue;
            clean.pts.push_back(ol.pts[i]);
            clean.sources.push_back(ol.sources[i]);
        }
        if (clean.pts.size() < 3) continue;
        if (d > 0) {
            // Around the complement: turn back to the polygon's own sense.
            OffsetLoop rv;
            const size_t m = clean.pts.size();
            for (size_t i = 0; i < m; ++i) {
                const size_t from = (m - i) % m;
                rv.pts.push_back(clean.pts[from]);
                rv.sources.push_back(clean.sources[(from + m - 1) % m]);
            }
            clean = rv;
        }
        out.push_back(clean);
    }
    return out;
}

std::vector<AxisLine> medialAxis(const std::vector<Loop>& loopsIn, bool extendEnds, double prune, std::string* why)
{
    std::vector<AxisLine> out;
    std::vector<Loop> loops;
    for (const Loop& l : loopsIn) {
        Loop c;
        c.pts = l.pts;
        loops.push_back(c);
    }
    const Result r = compute(loops);
    if (!r.ok) {
        if (why) *why = r.why;
        return out;
    }
    double scale = 0;
    for (const auto& n : r.nodes) scale = std::max(scale, std::max(std::fabs(n.p.x), std::fabs(n.p.y)));
    const double eps = 1e-9 * std::max(scale, 1.0);
    // Graph of the inner arcs (no zero-length ones; nodes at one place joined).
    std::map<int, int> rep;
    std::vector<int> repNode;
    auto key = [&](int n) {
        auto it = rep.find(n);
        if (it != rep.end()) return it->second;
        for (size_t k = 0; k < repNode.size(); ++k)
            if (r.nodes[size_t(repNode[k])].p.DistanceTo(r.nodes[size_t(n)].p) <= eps * 10) return rep[n] = int(k);
        repNode.push_back(n);
        return rep[n] = int(repNode.size()) - 1;
    };
    std::vector<std::pair<int, int>> edges;
    for (const Arc& a : r.arcs) {
        const Node& A = r.nodes[size_t(a.a)];
        const Node& B = r.nodes[size_t(a.b)];
        if (A.p.DistanceTo(B.p) <= eps * 10) continue;
        const bool touches = A.t <= eps || B.t <= eps;
        if (touches) continue;
        const int u = key(a.a), v = key(a.b);
        if (u != v) edges.push_back({u, v});
    }
    const size_t nn = repNode.size();
    std::vector<std::vector<size_t>> adj(nn);
    for (size_t i = 0; i < edges.size(); ++i) {
        adj[size_t(edges[i].first)].push_back(i);
        adj[size_t(edges[i].second)].push_back(i);
    }
    std::vector<char> gone(edges.size(), 0);
    auto degree = [&](size_t n) {
        int d = 0;
        for (size_t e : adj[n]) d += !gone[e];
        return d;
    };
    auto P = [&](int k) { return r.nodes[size_t(repNode[size_t(k)])].p; };
    auto T = [&](int k) { return r.nodes[size_t(repNode[size_t(k)])].t; };
    // Pruning: short dead-end chains go (once).
    if (prune > 0) {
        for (size_t n = 0; n < nn; ++n) {
            if (degree(n) != 1) continue;
            std::vector<size_t> chain;
            double len = 0;
            size_t cur = n;
            int prevE = -1;
            while (true) {
                size_t nextE = SIZE_MAX;
                for (size_t e : adj[cur])
                    if (!gone[e] && int(e) != prevE) nextE = e;
                if (nextE == SIZE_MAX) break;
                chain.push_back(nextE);
                const size_t other = size_t(edges[nextE].first) == cur ? size_t(edges[nextE].second) : size_t(edges[nextE].first);
                len += P(int(cur)).DistanceTo(P(int(other)));
                prevE = int(nextE);
                cur = other;
                if (degree(cur) != 2) break;
            }
            if (degree(cur) >= 3 && len < prune)
                for (size_t e : chain) gone[e] = 1;
        }
    }
    // Chains between nodes of degree other than 2.
    std::vector<char> used(edges.size(), 0);
    auto walk = [&](size_t startNode, size_t firstEdge) {
        AxisLine line;
        size_t cur = startNode, e = firstEdge;
        line.pts.push_back(P(int(cur)));
        line.width.push_back(2 * T(int(cur)));
        while (true) {
            used[e] = 1;
            const size_t other = size_t(edges[e].first) == cur ? size_t(edges[e].second) : size_t(edges[e].first);
            line.pts.push_back(P(int(other)));
            line.width.push_back(2 * T(int(other)));
            cur = other;
            if (degree(cur) != 2) break;
            size_t nextE = SIZE_MAX;
            for (size_t k : adj[cur])
                if (!gone[k] && !used[k]) nextE = k;
            if (nextE == SIZE_MAX) break;
            e = nextE;
        }
        return line;
    };
    for (size_t n = 0; n < nn; ++n) {
        if (degree(n) == 2) continue;
        for (size_t e : adj[n])
            if (!gone[e] && !used[e]) out.push_back(walk(n, e));
    }
    for (size_t e = 0; e < edges.size(); ++e)  // closed rings
        if (!gone[e] && !used[e]) out.push_back(walk(size_t(edges[e].first), e));
    // Join straight-on points (collinear interior points) and carry dead ends to the outline.
    for (AxisLine& l : out) {
        if (extendEnds && l.pts.size() >= 2) {
            for (int end = 0; end < 2; ++end) {
                const size_t i0 = end == 0 ? 0 : l.pts.size() - 1, i1 = end == 0 ? 1 : l.pts.size() - 2;
                // Degree of this end in the graph: only dead ends (one line) are carried on.
                int deg = 0;
                for (const AxisLine& o : out)
                    for (size_t j : {size_t(0), o.pts.size() - 1})
                        if (o.pts[j].DistanceTo(l.pts[i0]) <= eps * 10) ++deg;
                if (deg != 1) continue;
                ON_2dVector dir = l.pts[i0] - l.pts[i1];
                if (!dir.Unitize()) continue;
                // Nearest crossing of the ray with the outline.
                double best = 1e300;
                for (const Loop& lp : loops)
                    for (size_t j = 0; j < lp.pts.size(); ++j) {
                        const ON_2dPoint a = lp.pts[j], b = lp.pts[(j + 1) % lp.pts.size()];
                        const ON_2dVector e = b - a;
                        const double den = cross(dir, e);
                        if (std::fabs(den) < 1e-14) continue;
                        const ON_2dVector w = a - l.pts[i0];
                        const double t = cross(w, e) / den, u = cross(w, dir) / den;
                        if (t > eps && u >= -1e-9 && u <= 1 + 1e-9) best = std::min(best, t);
                    }
                if (best < 1e299) {
                    const ON_2dPoint q = l.pts[i0] + dir * best;
                    if (end == 0) {
                        l.pts.insert(l.pts.begin(), q);
                        l.width.insert(l.width.begin(), l.width.front());
                    } else {
                        l.pts.push_back(q);
                        l.width.push_back(l.width.back());
                    }
                }
            }
        }
        // Straight runs as one segment.
        AxisLine s;
        for (size_t i = 0; i < l.pts.size(); ++i) {
            if (i > 0 && i + 1 < l.pts.size()) {
                ON_2dVector a = l.pts[i] - s.pts.back(), b = l.pts[i + 1] - l.pts[i];
                if (a.Unitize() && b.Unitize() && std::fabs(cross(a, b)) < 1e-9 && a * b > 0) continue;
            }
            s.pts.push_back(l.pts[i]);
            s.width.push_back(l.width[i]);
        }
        l = s;
    }
    return out;
}

}  // namespace dn::arch::skel

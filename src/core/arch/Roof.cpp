// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45A: roofs from the weighted straight skeleton (Roof.h). See docs/commands/procedural_architecture.md, 屋顶.
#include "core/arch/Roof.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

#include "core/SketchModel.h"
#include "core/UrbanPlan.h"
#include "core/arch/StraightSkeleton.h"

namespace dn::arch::roof {

namespace skel = dn::arch::skel;
using skel::Arc;
using skel::Line;
using skel::Loop;
using skel::Node;
using skel::nestingDepth;
using skel::offsetMitred;
using skel::pointInLoop;
using skel::signedArea;

bool typeFromName(const std::string& nameIn, Type& t)
{
    std::string n;
    for (char c : nameIn)
        if (c != ' ' && c != '_' && c != '-') n += char(std::tolower(static_cast<unsigned char>(c)));
    if (n == "hip" || n == "四坡" || n == "庑殿") t = Type::Hip;
    else if (n == "gable" || n == "双坡" || n == "硬山" || n == "悬山") t = Type::Gable;
    else if (n == "shed" || n == "mono" || n == "单坡") t = Type::Shed;
    else if (n == "hipandgable" || n == "xieshan" || n == "歇山" || n == "dutchgable") t = Type::HipAndGable;
    else if (n == "halfhip" || n == "jerkinhead" || n == "半歇山") t = Type::HalfHip;
    else if (n == "flattop" || n == "luding" || n == "盝顶" || n == "hippedflat") t = Type::FlatTop;
    else if (n == "mansard" || n == "孟莎") t = Type::Mansard;
    else return false;
    return true;
}

const char* typeName(Type t)
{
    switch (t) {
    case Type::Hip: return "hip";
    case Type::Gable: return "gable";
    case Type::Shed: return "shed";
    case Type::HipAndGable: return "hip-and-gable";
    case Type::HalfHip: return "half-hip";
    case Type::FlatTop: return "flat-top";
    case Type::Mansard: return "mansard";
    }
    return "hip";
}

const char* faceKindName(FaceKind k)
{
    switch (k) {
    case FaceKind::Slope: return "slope";
    case FaceKind::Gable: return "gable";
    case FaceKind::Flat: return "flat";
    case FaceKind::Fascia: return "fascia";
    case FaceKind::Soffit: return "soffit";
    }
    return "slope";
}

namespace {

constexpr double kDeg = ON_PI / 180;

double cross2(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }

// The outline oriented (outer loops counterclockwise, holes clockwise), with each oriented edge's index in the input.
struct Plan {
    std::vector<std::vector<ON_2dPoint>> loops;
    std::vector<std::vector<int>> edge;
    std::vector<bool> outer;
    int edgeCount = 0;
};

Plan orient(const std::vector<std::vector<ON_2dPoint>>& in)
{
    Plan P;
    std::vector<Loop> ls;
    std::vector<int> base;
    int count = 0;
    for (const auto& l0 : in) {
        Loop l;
        l.pts = l0;
        if (l.pts.size() > 1 && l.pts.front().DistanceTo(l.pts.back()) <= 1e-12 * (1 + std::fabs(l.pts.front().x) + std::fabs(l.pts.front().y)))
            l.pts.pop_back();
        base.push_back(count);
        count += int(l.pts.size());
        ls.push_back(l);
    }
    P.edgeCount = count;
    const auto depth = nestingDepth(ls);
    for (size_t i = 0; i < ls.size(); ++i) {
        const auto& pts = ls[i].pts;
        const size_t m = pts.size();
        if (m < 3) continue;
        const bool want = depth[i] % 2 == 0;
        std::vector<ON_2dPoint> q;
        std::vector<int> e;
        if ((signedArea(pts) > 0) == want) {
            q = pts;
            for (size_t k = 0; k < m; ++k) e.push_back(base[i] + int(k));
        } else {
            for (size_t k = 0; k < m; ++k) {
                q.push_back(pts[(m - k) % m]);
                e.push_back(base[i] + int((2 * m - k - 1) % m));
            }
        }
        P.loops.push_back(q);
        P.edge.push_back(e);
        P.outer.push_back(want);
    }
    return P;
}

int lineEdge(const skel::Result& r, int line, const std::vector<std::vector<int>>& loopEdges)
{
    const Line& l = r.lines[size_t(line)];
    if (l.sources.empty()) return -1;
    const auto s = l.sources.front();
    if (s.first < 0 || size_t(s.first) >= loopEdges.size() || s.second < 0 || size_t(s.second) >= loopEdges[size_t(s.first)].size()) return -1;
    return loopEdges[size_t(s.first)][size_t(s.second)];
}

ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n * 0.5;
}

void dedupe(std::vector<ON_3dPoint>& p, double tol)
{
    std::vector<ON_3dPoint> q;
    for (const auto& x : p)
        if (q.empty() || q.back().DistanceTo(x) > tol) q.push_back(x);
    while (q.size() > 1 && q.front().DistanceTo(q.back()) <= tol) q.pop_back();
    p = q;
}

// One run of the skeleton over loops whose edges map to outline edges.
struct Stage {
    skel::Result r;
    std::vector<std::vector<int>> loopEdges;
    double z = 0;
};

Stage runStage(const std::vector<std::vector<ON_2dPoint>>& loops, const std::vector<std::vector<int>>& loopEdges, double pitch,
               const std::vector<char>& gable, double z, double maxTime)
{
    Stage s;
    s.loopEdges = loopEdges;
    s.z = z;
    const double sp = 1 / std::tan(std::clamp(pitch, 1.0, 89.9) * kDeg);
    std::vector<Loop> ls;
    for (size_t i = 0; i < loops.size(); ++i) {
        Loop l;
        l.pts = loops[i];
        for (size_t k = 0; k < loops[i].size(); ++k) {
            const int e = loopEdges[i][k];
            l.speeds.push_back(e >= 0 && size_t(e) < gable.size() && gable[size_t(e)] ? 0.0 : sp);
        }
        ls.push_back(l);
    }
    skel::Options o;
    o.maxTime = maxTime > 0 ? maxTime : std::numeric_limits<double>::infinity();
    s.r = skel::compute(ls, o);
    return s;
}

// The loops of a stage's top (the wavefront where it stopped), with their edges.
void topLoops(const Stage& s, std::vector<std::vector<ON_2dPoint>>& loops, std::vector<std::vector<int>>& edges)
{
    loops.clear(), edges.clear();
    for (size_t k = 0; k < s.r.top.size(); ++k) {
        std::vector<ON_2dPoint> l;
        std::vector<int> e;
        for (size_t i = 0; i < s.r.top[k].size(); ++i) {
            l.push_back(s.r.nodes[size_t(s.r.top[k][i])].p);
            e.push_back(lineEdge(s.r, s.r.topLines[k][i], s.loopEdges));
        }
        if (l.size() >= 3 && std::fabs(signedArea(l)) > 1e-18) {
            loops.push_back(l);
            edges.push_back(e);
        }
    }
}

// Loops (outer counterclockwise, holes clockwise) gathered into faces with holes.
std::vector<std::pair<std::vector<ON_3dPoint>, std::vector<std::vector<ON_3dPoint>>>> withHoles(const std::vector<std::vector<ON_3dPoint>>& loops)
{
    std::vector<std::pair<std::vector<ON_3dPoint>, std::vector<std::vector<ON_3dPoint>>>> out;
    auto flat = [](const std::vector<ON_3dPoint>& p) {
        std::vector<ON_2dPoint> q;
        for (const auto& x : p) q.push_back(ON_2dPoint(x.x, x.y));
        return q;
    };
    std::vector<size_t> outers;
    for (size_t i = 0; i < loops.size(); ++i)
        if (signedArea(flat(loops[i])) > 0) {
            outers.push_back(out.size());
            out.push_back({loops[i], {}});
        }
    for (size_t i = 0; i < loops.size(); ++i) {
        const auto f = flat(loops[i]);
        if (signedArea(f) > 0) continue;
        size_t best = SIZE_MAX;
        double bestArea = 1e300;
        for (size_t o : outers) {
            const auto of = flat(out[o].first);
            const double a = signedArea(of);
            if (a < bestArea && pointInLoop((f[0] + f[1]) * 0.5, of)) best = o, bestArea = a;
        }
        if (best != SIZE_MAX) out[best].second.push_back(loops[i]);
    }
    return out;
}

}  // namespace

std::vector<int> autoGables(const std::vector<std::vector<ON_2dPoint>>& loopsIn)
{
    const Plan P = orient(loopsIn);
    std::vector<int> chosen;
    for (size_t li = 0; li < P.loops.size(); ++li) {
        if (!P.outer[li]) continue;
        const auto& p = P.loops[li];
        const size_t m = p.size();
        std::vector<double> len(m);
        std::vector<ON_2dVector> d(m);
        for (size_t k = 0; k < m; ++k) {
            d[k] = p[(k + 1) % m] - p[k];
            len[k] = d[k].Length();
            d[k].Unitize();
        }
        auto squareCorner = [&](size_t a, size_t b) {  // edge a then b: a convex corner near a right angle
            return cross2(d[a], d[b]) > 0 && std::fabs(d[a] * d[b]) < 0.5;
        };
        std::vector<size_t> cand;
        for (size_t k = 0; k < m; ++k) {
            const size_t h = (k + m - 1) % m, j = (k + 1) % m;
            if (!squareCorner(h, k) || !squareCorner(k, j)) continue;
            if (len[k] > 1.0001 * std::min(len[h], len[j])) continue;
            cand.push_back(k);
        }
        std::stable_sort(cand.begin(), cand.end(), [&](size_t a, size_t b) { return len[a] < len[b]; });
        std::vector<char> on(m, 0);
        for (size_t k : cand) {
            if (on[(k + m - 1) % m] || on[(k + 1) % m]) continue;
            on[k] = 1;
        }
        for (size_t k = 0; k < m; ++k)
            if (on[k]) chosen.push_back(P.edge[li][k]);
    }
    std::sort(chosen.begin(), chosen.end());
    return chosen;
}

Result build(const std::vector<std::vector<ON_2dPoint>>& loopsIn, const Params& p, double tol)
{
    Result R;
    tol = std::max(tol, 1e-9);
    const Plan P = orient(loopsIn);
    if (P.loops.empty()) {
        R.why = "the outline has no closed loop of three or more points";
        return R;
    }
    double planArea = 0;
    for (const auto& l : P.loops) planArea += signedArea(l);
    if (planArea <= tol * tol) {
        R.why = "the outline has no area";
        return R;
    }
    const double pitch = std::clamp(p.pitch, 1.0, 85.0);
    const double lowerPitch = std::clamp(p.lowerPitch, 1.0, 85.0);
    const bool wantsGables = p.type == Type::Gable || p.type == Type::HipAndGable || p.type == Type::HalfHip;
    std::vector<char> gable(size_t(P.edgeCount), 0);
    if (wantsGables) {
        std::vector<int> g = p.gableEdges;
        if (g.empty() && p.autoGables) g = autoGables(loopsIn);
        for (int e : g)
            if (e >= 0 && e < P.edgeCount) gable[size_t(e)] = 1, R.gableEdges.push_back(e);
        if (g.empty()) R.warnings.push_back("no edge was found to stand as a gable: the roof is hipped all round");
    }
    const double firstPitch = p.type == Type::Mansard ? lowerPitch : pitch;
    const double o = std::max(0.0, p.overhang);
    const double z0 = p.wallTop - o * std::tan(firstPitch * kDeg);
    R.eaveZ = z0;

    // The eave outline: the plan offset out by the overhang (mitred), each edge still knowing its plan edge.
    std::vector<std::vector<ON_2dPoint>> eave = P.loops;
    std::vector<std::vector<int>> eaveEdges = P.edge;
    if (o > tol) {
        std::vector<Loop> ls;
        for (const auto& l : P.loops) ls.push_back({l, {}});
        std::string why;
        const auto off = offsetMitred(ls, o, &why);
        if (off.empty()) {
            R.why = "the eaves could not be offset: " + why;
            return R;
        }
        eave.clear(), eaveEdges.clear();
        for (const auto& ol : off) {
            eave.push_back(ol.pts);
            std::vector<int> e;
            for (const auto& s : ol.sources)
                e.push_back(s.first >= 0 && size_t(s.first) < P.edge.size() && s.second >= 0 && size_t(s.second) < P.edge[size_t(s.first)].size()
                                ? P.edge[size_t(s.first)][size_t(s.second)]
                                : -1);
            eaveEdges.push_back(e);
        }
    }

    std::vector<Stage> stages;
    const double inf = 0;
    if (p.type == Type::Shed) {
        // A single plane over the outline, low along one edge.
        int low = p.shedLowEdge;
        ON_2dPoint a, b;
        int lowEdge = -1;
        bool found = false;
        double longest = -1;
        for (size_t li = 0; li < P.loops.size(); ++li)
            for (size_t k = 0; k < P.loops[li].size(); ++k) {
                const ON_2dPoint s = P.loops[li][k], e = P.loops[li][(k + 1) % P.loops[li].size()];
                const int ge = P.edge[li][k];
                if ((low >= 0 && ge == low) || (low < 0 && P.outer[li] && s.DistanceTo(e) > longest)) {
                    longest = s.DistanceTo(e);
                    a = s, b = e, found = true, lowEdge = ge;
                    if (low >= 0) break;
                }
            }
        if (!found) {
            R.why = "the low edge of the shed is not an edge of the outline";
            return R;
        }
        ON_2dVector d = b - a;
        d.Unitize();
        const ON_2dVector m(-d.y, d.x);  // into the plan, uphill
        const double tp = std::tan(pitch * kDeg);
        auto zAt = [&](const ON_2dPoint& q) { return p.wallTop + tp * (m * (q - a)); };
        double zmin = 1e300, zmax = -1e300;
        for (const auto& l : eave)
            for (const auto& q : l) zmin = std::min(zmin, zAt(q)), zmax = std::max(zmax, zAt(q));
        R.eaveZ = zmin;
        const double zb = zmin - std::max(0.0, p.fascia);
        std::vector<std::vector<ON_3dPoint>> topL, botL;
        for (size_t li = 0; li < eave.size(); ++li) {
            std::vector<ON_3dPoint> t, bt;
            const auto& l = eave[li];
            for (const auto& q : l) t.push_back(ON_3dPoint(q.x, q.y, zAt(q)));
            for (size_t k = l.size(); k-- > 0;) bt.push_back(ON_3dPoint(l[k].x, l[k].y, zb));
            topL.push_back(t);
            botL.push_back(bt);
            for (size_t k = 0; k < l.size(); ++k) {
                const ON_2dPoint s = l[k], e = l[(k + 1) % l.size()];
                Face f;
                f.outer = {ON_3dPoint(s.x, s.y, zb), ON_3dPoint(e.x, e.y, zb), ON_3dPoint(e.x, e.y, zAt(e)), ON_3dPoint(s.x, s.y, zAt(s))};
                const bool low1 = std::fabs(zAt(s) - zmin) <= tol && std::fabs(zAt(e) - zmin) <= tol;
                f.kind = low1 ? FaceKind::Fascia : FaceKind::Gable;
                f.edge = eaveEdges[li][k];
                f.pitch = 90;
                R.faces.push_back(f);
                if (low1) R.eaves.push_back(ON_Line(ON_3dPoint(s.x, s.y, zmin), ON_3dPoint(e.x, e.y, zmin)));
                else if (std::fabs(zAt(s) - zmax) <= tol && std::fabs(zAt(e) - zmax) <= tol)
                    R.ridges.push_back(ON_Line(ON_3dPoint(s.x, s.y, zmax), ON_3dPoint(e.x, e.y, zmax)));
            }
        }
        for (auto& [outer, holes] : withHoles(topL)) {
            Face f;
            f.outer = outer, f.holes = holes;
            f.kind = FaceKind::Slope;
            f.edge = lowEdge;
            f.pitch = pitch;
            f.downhill = ON_3dVector(-m.x, -m.y, 0);
            R.faces.push_back(f);
        }
        // The soffit: loops reversed are clockwise outers and counterclockwise holes.
        std::vector<std::vector<ON_3dPoint>> flipped;
        for (auto& l : botL) {
            std::reverse(l.begin(), l.end());
            flipped.push_back(l);
        }
        for (auto& [outer, holes] : withHoles(flipped)) {
            Face f;
            f.outer = outer;
            std::reverse(f.outer.begin(), f.outer.end());
            for (auto h : holes) {
                std::reverse(h.begin(), h.end());
                f.holes.push_back(h);
            }
            f.kind = FaceKind::Soffit;
            R.faces.push_back(f);
        }
        R.topZ = zmax;
    } else {
        // Stages: the lower part, then (two-part roofs) the upper one on what is left.
        struct Part {
            double pitch;
            bool gables;
        };
        Part lowerPart{firstPitch, p.type == Type::Gable || p.type == Type::HalfHip};
        bool two = p.type == Type::HipAndGable || p.type == Type::HalfHip || p.type == Type::Mansard;
        Part upperPart{pitch, p.type == Type::HipAndGable};
        double ratio = p.breakRatio;
        if (ratio < 0) ratio = p.type == Type::HipAndGable ? 0.5 : p.type == Type::HalfHip ? 0.75 : p.type == Type::FlatTop ? 0.45 : p.type == Type::Mansard ? 0.2 : 1;
        ratio = std::clamp(ratio, 0.01, 1.0);
        const std::vector<char> none(gable.size(), 0);
        double h1 = 0;
        if (two || p.type == Type::FlatTop) {
            const Stage full = runStage(eave, eaveEdges, lowerPart.pitch, lowerPart.gables ? gable : none, z0, inf);
            if (!full.r.ok) {
                R.why = full.r.why;
                return R;
            }
            h1 = ratio * full.r.endTime;
        }
        double limit1 = h1 > 0 ? h1 : 0;
        if (p.ridgeLimit > 0 && (limit1 <= 0 || p.ridgeLimit < limit1)) {
            limit1 = p.ridgeLimit;
            two = false;
        }
        Stage s1 = runStage(eave, eaveEdges, lowerPart.pitch, lowerPart.gables ? gable : none, z0, limit1);
        if (!s1.r.ok) {
            R.why = s1.r.why;
            return R;
        }
        stages.push_back(std::move(s1));
        if (two && !stages[0].r.top.empty()) {
            std::vector<std::vector<ON_2dPoint>> tl;
            std::vector<std::vector<int>> te;
            topLoops(stages[0], tl, te);
            const double limit2 = p.ridgeLimit > 0 ? p.ridgeLimit - limit1 : 0;
            if (!tl.empty()) {
                Stage s2 = runStage(tl, te, upperPart.pitch, upperPart.gables ? gable : none, z0 + limit1, limit2);
                if (!s2.r.ok) {
                    R.why = s2.r.why;
                    return R;
                }
                // The break between the parts is a horizontal line round the roof.
                for (const auto& l : tl)
                    for (size_t k = 0; k < l.size(); ++k) {
                        const ON_2dPoint a = l[k], b = l[(k + 1) % l.size()];
                        if (a.DistanceTo(b) > tol) R.ridges.push_back(ON_Line(ON_3dPoint(a.x, a.y, z0 + limit1), ON_3dPoint(b.x, b.y, z0 + limit1)));
                    }
                stages.push_back(std::move(s2));
            }
        }
        // Faces of every stage.
        double top = z0;
        for (const Stage& s : stages) {
            const skel::Result& r = s.r;
            for (const auto& f : r.faces) {
                Face F;
                for (int n : f.nodes) {
                    const Node& N = r.nodes[size_t(n)];
                    F.outer.push_back(ON_3dPoint(N.p.x, N.p.y, s.z + N.t));
                    top = std::max(top, s.z + N.t);
                }
                const Line& l = r.lines[size_t(f.line)];
                F.edge = lineEdge(r, f.line, s.loopEdges);
                if (l.speed <= 0) {
                    F.kind = FaceKind::Gable;
                    F.pitch = 90;
                } else {
                    F.kind = FaceKind::Slope;
                    F.pitch = std::atan(1 / l.speed) / kDeg;
                    F.downhill = ON_3dVector(-l.n.x, -l.n.y, 0);
                }
                R.faces.push_back(F);
            }
            for (const Arc& a : r.arcs) {
                const Node& A = r.nodes[size_t(a.a)];
                const Node& B = r.nodes[size_t(a.b)];
                const ON_Line seg(ON_3dPoint(A.p.x, A.p.y, s.z + A.t), ON_3dPoint(B.p.x, B.p.y, s.z + B.t));
                if (seg.Length() <= tol) continue;
                const bool gableSide = (a.left >= 0 && r.lines[size_t(a.left)].speed <= 0) || (a.right >= 0 && r.lines[size_t(a.right)].speed <= 0);
                if (std::fabs(A.t - B.t) <= tol && A.t > tol) R.ridges.push_back(seg);
                else if (a.reflex) R.valleys.push_back(seg);
                else if (!gableSide || std::fabs(A.p.x - B.p.x) + std::fabs(A.p.y - B.p.y) > tol) R.hips.push_back(seg);
            }
        }
        // The flat top where the last stage stopped.
        const Stage& last = stages.back();
        if (!last.r.top.empty()) {
            std::vector<std::vector<ON_3dPoint>> tl;
            for (const auto& loop : last.r.top) {
                std::vector<ON_3dPoint> l;
                for (int n : loop) {
                    const Node& N = last.r.nodes[size_t(n)];
                    l.push_back(ON_3dPoint(N.p.x, N.p.y, last.z + N.t));
                }
                dedupe(l, tol);
                if (l.size() >= 3) tl.push_back(l);
            }
            for (auto& [outer, holes] : withHoles(tl)) {
                Face f;
                f.outer = outer, f.holes = holes;
                f.kind = FaceKind::Flat;
                R.faces.push_back(f);
                top = std::max(top, outer.front().z);
            }
        }
        R.topZ = top;
        // The eave's edges as the first stage's lines have them (collinear runs joined), the fascia and the soffit.
        const skel::Result& r0 = stages.front().r;
        std::map<int, int> nextOf;  // start node -> end node
        std::map<int, int> lineAt;
        for (size_t li = 0; li < r0.lines.size(); ++li) {
            const Line& l = r0.lines[li];
            if (l.startNode == l.endNode) continue;
            nextOf[l.startNode] = l.endNode;
            lineAt[l.startNode] = int(li);
        }
        std::vector<std::vector<ON_3dPoint>> botLoops;
        std::map<int, char> done;
        const double f = std::max(0.0, p.fascia);
        const double zb = z0 - f;
        for (const auto& [start, end] : nextOf) {
            if (done[start]) continue;
            std::vector<ON_3dPoint> loop;
            int n = start;
            for (size_t guard = 0; guard <= nextOf.size() && !done[n]; ++guard) {
                done[n] = 1;
                const ON_2dPoint a = r0.nodes[size_t(n)].p;
                loop.push_back(ON_3dPoint(a.x, a.y, zb));
                auto it = nextOf.find(n);
                if (it == nextOf.end()) break;
                const int m = it->second;
                const ON_2dPoint b = r0.nodes[size_t(m)].p;
                const int li = lineAt[n];
                if (r0.lines[size_t(li)].speed > 0) R.eaves.push_back(ON_Line(ON_3dPoint(a.x, a.y, z0), ON_3dPoint(b.x, b.y, z0)));
                if (f > tol && a.DistanceTo(b) > tol) {
                    Face F;
                    F.outer = {ON_3dPoint(a.x, a.y, zb), ON_3dPoint(b.x, b.y, zb), ON_3dPoint(b.x, b.y, z0), ON_3dPoint(a.x, a.y, z0)};
                    F.kind = FaceKind::Fascia;
                    F.edge = lineEdge(r0, li, stages.front().loopEdges);
                    F.pitch = 90;
                    R.faces.push_back(F);
                }
                n = m;
            }
            dedupe(loop, tol);
            if (loop.size() >= 3) botLoops.push_back(loop);
        }
        for (auto& [outer, holes] : withHoles(botLoops)) {
            Face F;
            F.outer = outer;
            std::reverse(F.outer.begin(), F.outer.end());
            for (auto h : holes) {
                std::reverse(h.begin(), h.end());
                F.holes.push_back(h);
            }
            F.kind = FaceKind::Soffit;
            R.faces.push_back(F);
        }
    }

    // Card 73C: the ridge moved off the middle: each point's distance across the ridge stretched on one side of it and
    // squeezed on the other (piecewise linear, the eaves fixed), so each slope stays a plane and the vertical faces stay
    // in their planes.
    if (std::fabs(p.ridgeShift) > tol && !R.ridges.empty()) {
        ON_3dVector d = R.ridges.front().Direction();
        d.z = 0;
        bool straight = d.Unitize();
        const ON_3dPoint o = R.ridges.front().from;
        ON_3dVector c(-d.y, d.x, 0);
        if (c.y < -1e-6 || (std::fabs(c.y) <= 1e-6 && c.x < 0)) c = -c;  // + north, or east
        for (const ON_Line& l : R.ridges) {
            const ON_3dVector e(l.to.x - l.from.x, l.to.y - l.from.y, 0);
            straight = straight && std::fabs((ON_3dPoint(l.from.x, l.from.y, o.z) - o) * c) <= 10 * tol && std::fabs(e * c) <= 10 * tol;
        }
        double vmin = 1e300, vmax = -1e300;
        for (const auto& F : R.faces)
            for (const auto& q : F.outer) vmin = std::min(vmin, (q - o) * c), vmax = std::max(vmax, (q - o) * c);
        if (!straight || !(vmin < -tol) || !(vmax > tol)) {
            R.warnings.push_back("the ridge is not one straight line over the roof: it stays in the middle");
        } else {
            const double dv = std::clamp(p.ridgeShift, -0.8 * (-vmin), 0.8 * vmax);
            auto mapV = [&](double v) { return v <= 0 ? vmin + (v - vmin) * (dv - vmin) / (-vmin) : vmax - (vmax - v) * (vmax - dv) / vmax; };
            auto mapP = [&](ON_3dPoint& q) {
                const double v = (q - o) * c;
                q = q + c * (mapV(v) - v);
            };
            for (auto& F : R.faces) {
                for (auto& q : F.outer) mapP(q);
                for (auto& h : F.holes)
                    for (auto& q : h) mapP(q);
                if (F.kind == FaceKind::Slope) {
                    ON_3dVector nn = newell(F.outer);
                    if (nn.Unitize()) F.pitch = std::acos(std::clamp(std::fabs(nn.z), 0.0, 1.0)) / kDeg;
                }
            }
            for (auto* ls : {&R.ridges, &R.eaves})
                for (ON_Line& l : *ls) mapP(l.from), mapP(l.to);
        }
    }

    // Card 74G: 举折. Heights between the eaves and the top remapped through g(t) = (1 - c) t + c t^2 (t the share of the
    // way up), sampled at six levels so each slope's strip between two levels stays a plane (z' linear in z there). The
    // slopes are cut along the level lines (level lines on a plane are straight); the vertical faces and the hips get
    // points where they cross a level; then every point's height is mapped.
    if (p.curve > 0 && R.topZ > R.eaveZ + 10 * tol && p.type != Type::Mansard) {
        const double c = 0.6 * std::clamp(p.curve, 0.0, 1.0), z0 = R.eaveZ, H = R.topZ - R.eaveZ;
        const int K = 6;
        std::vector<double> lv;
        for (int k = 1; k < K; ++k) lv.push_back(z0 + H * k / K);
        auto g = [&](double t) { return (1 - c) * t + c * t * t; };
        auto mapZ = [&](double z) {
            const double t = (z - z0) / H;
            if (t <= 0 || t >= 1) return z;
            const int k = std::min(K - 1, int(t * K));
            const double ta = double(k) / K, tb = double(k + 1) / K;
            return z0 + H * (g(ta) + (g(tb) - g(ta)) * (t - ta) / (tb - ta));
        };
        // Points where a polyline crosses the levels, put in.
        auto crossLevels = [&](std::vector<ON_3dPoint>& loop, bool closed) {
            std::vector<ON_3dPoint> out;
            const size_t n = loop.size();
            for (size_t i = 0; i < n; ++i) {
                out.push_back(loop[i]);
                if (!closed && i + 1 == n) break;
                const ON_3dPoint a = loop[i], b = loop[(i + 1) % n];
                std::vector<double> ts;
                for (double z : lv)
                    if ((a.z - z) * (b.z - z) < 0 && std::fabs(a.z - z) > tol && std::fabs(b.z - z) > tol) ts.push_back((z - a.z) / (b.z - a.z));
                std::sort(ts.begin(), ts.end());
                for (double t : ts) out.push_back(a + (b - a) * t);
            }
            loop = out;
        };
        std::vector<Face> cut;
        for (Face& F : R.faces) {
            const ON_3dVector nn = newell(F.outer);
            const double nl = nn.Length();
            const bool sloped = F.kind == FaceKind::Slope && nl > 0 && std::fabs(nn.z) > 1e-6 * nl && std::fabs(nn.z) < (1 - 1e-9) * nl;
            if (!sloped) {
                crossLevels(F.outer, true);
                for (auto& h : F.holes) crossLevels(h, true);
                cut.push_back(F);
                continue;
            }
            // z = q.z + gx (x - q.x) + gy (y - q.y) on the face's plane.
            const ON_3dPoint q = F.outer.front();
            const double gx = -nn.x / nn.z, gy = -nn.y / nn.z, gg = gx * gx + gy * gy;
            auto zAt = [&](const ON_2dPoint& u) { return q.z + gx * (u.x - q.x) + gy * (u.y - q.y); };
            dn::urban::Region reg;
            for (const auto& v : F.outer) reg.outer.push_back(ON_2dPoint(v.x, v.y));
            for (const auto& h : F.holes) {
                dn::urban::Ring hr;
                for (const auto& v : h) hr.push_back(ON_2dPoint(v.x, v.y));
                reg.holes.push_back(hr);
            }
            if (dn::urban::signedArea(reg.outer) < 0) {
                std::reverse(reg.outer.begin(), reg.outer.end());
                for (auto& h : reg.holes) std::reverse(h.begin(), h.end());
            }
            double lo = 1e300, hi = -1e300;
            for (const auto& v : F.outer) lo = std::min(lo, v.z), hi = std::max(hi, v.z);
            std::vector<dn::urban::Seg> segs;
            dn::urban::addSegments(reg, segs);
            double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
            for (const auto& v : reg.outer) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
            const double diag = std::hypot(x1 - x0, y1 - y0) + 1;
            int lines = 0;
            for (double z : lv) {
                if (!(z > lo + tol && z < hi - tol) || !(gg > 0)) continue;
                // The level line: through the point of height z nearest q, along the face's level direction.
                const ON_2dPoint at(q.x + gx * (z - q.z) / gg, q.y + gy * (z - q.z) / gg);
                ON_2dVector d(-gy, gx);
                d.Unitize();
                const ON_2dVector toMid(0.5 * (x0 + x1) - at.x, 0.5 * (y0 + y1) - at.y);
                const ON_2dPoint mid = at + d * (toMid.x * d.x + toMid.y * d.y);
                segs.push_back({mid - d * diag, mid + d * diag});
                ++lines;
            }
            if (!lines) {
                cut.push_back(F);
                continue;
            }
            dn::urban::Arrangement arr(segs, tol);
            std::vector<int> label(size_t(arr.faceCount()), -1);
            int k = 0;
            for (int f = 0; f < arr.faceCount(); ++f)
                if (reg.contains(arr.faceInside(f))) label[size_t(f)] = k++;
            const auto parts = arr.dissolve(label, k);
            bool any = false;
            for (const auto& v : parts)
                for (const dn::urban::Region& piece : v) {
                    if (!(piece.area() > 100 * tol * tol)) continue;
                    Face S = F;
                    S.outer.clear(), S.holes.clear();
                    for (const auto& u : piece.outer) S.outer.push_back(ON_3dPoint(u.x, u.y, zAt(u)));
                    for (const auto& h : piece.holes) {
                        std::vector<ON_3dPoint> hl;
                        for (const auto& u : h) hl.push_back(ON_3dPoint(u.x, u.y, zAt(u)));
                        S.holes.push_back(hl);
                    }
                    cut.push_back(S);
                    any = true;
                }
            if (!any) cut.push_back(F);
        }
        for (Face& F : cut) {
            for (auto& v : F.outer) v.z = mapZ(v.z);
            for (auto& h : F.holes)
                for (auto& v : h) v.z = mapZ(v.z);
            if (F.kind == FaceKind::Slope) {
                ON_3dVector nn = newell(F.outer);
                if (nn.Unitize()) F.pitch = std::acos(std::clamp(std::fabs(nn.z), 0.0, 1.0)) / kDeg;
            }
        }
        R.faces = cut;
        // The hips and valleys as broken lines through the levels.
        for (auto* ls : {&R.hips, &R.valleys}) {
            std::vector<ON_Line> out;
            for (const ON_Line& l : *ls) {
                std::vector<ON_3dPoint> pl{l.from, l.to};
                crossLevels(pl, false);
                for (size_t i = 0; i + 1 < pl.size(); ++i) {
                    ON_3dPoint a = pl[i], b = pl[i + 1];
                    a.z = mapZ(a.z), b.z = mapZ(b.z);
                    out.push_back(ON_Line(a, b));
                }
            }
            *ls = out;
        }
    }

    // The eave corners turned up (Params::cornerLift): a map of the points near each convex eave corner that is a hip's
    // foot, piecewise linear in u (the distance in from the corner along its bisector) between K cut lines, so every
    // strip of a face between two cuts moves by one affine map and stays planar.
    if ((p.cornerLift > tol || p.cornerPush > tol) && p.cornerReach > tol && !R.hips.empty()) {
        struct Corner {
            ON_3dPoint c;
            ON_3dVector bis;  // level, outward
            double U = 0;     // how far in along the bisector the map reaches
        };
        std::vector<Corner> corners;
        const double near = std::max(10 * tol, 1e-6);
        for (size_t i = 0; i < R.eaves.size(); ++i)
            for (int e = 0; e < 2; ++e) {
                const ON_3dPoint P = e ? R.eaves[i].to : R.eaves[i].from, o1 = e ? R.eaves[i].from : R.eaves[i].to;
                // the other eave at P (one, after this one in the list: each corner once)
                int other = -1;
                ON_3dPoint o2;
                for (size_t j = 0; j < R.eaves.size(); ++j) {
                    if (j == i) continue;
                    if (R.eaves[j].from.DistanceTo(P) < near) other = int(j), o2 = R.eaves[j].to;
                    else if (R.eaves[j].to.DistanceTo(P) < near) other = int(j), o2 = R.eaves[j].from;
                    if (other >= 0) break;
                }
                if (other < int(i)) continue;
                bool hipFoot = false;
                for (const ON_Line& h : R.hips) hipFoot = hipFoot || h.from.DistanceTo(P) < near || h.to.DistanceTo(P) < near;
                if (!hipFoot) continue;
                ON_3dVector d1 = P - o1, d2 = P - o2;
                d1.z = d2.z = 0;
                const double l1 = d1.Length(), l2 = d2.Length();
                if (!(l1 > 10 * tol) || !(l2 > 10 * tol)) continue;
                d1 = d1 / l1, d2 = d2 / l2;
                ON_3dVector bis = d1 + d2;
                if (!bis.Unitize()) continue;
                const double cosHalf = d1 * bis;  // the eave's way in along the bisector per unit along it
                if (!(cosHalf > 0.2)) continue;
                const double reach = std::min({p.cornerReach, 0.4 * l1, 0.4 * l2});
                if (!(reach > 10 * tol)) continue;
                corners.push_back({P, bis, reach * cosHalf});
            }
        const int K = 6;
        auto fallOff = [&](double u, double U) {  // (1 - t)^2 at the cuts, linear between them
            const double t = std::clamp(u / U, 0.0, 1.0) * K;
            const int k = std::min(K - 1, int(t));
            auto f = [&](int j) { const double s = 1.0 - double(j) / K; return s * s; };
            return f(k) + (f(k + 1) - f(k)) * (t - k);
        };
        for (const Corner& C : corners) {
            const ON_3dVector g = -C.bis;  // u grows inwards
            auto uOf = [&](const ON_3dPoint& q) { return (q - C.c) * g; };
            // Cut every face that reaches inside U along the lines u = U k / K, in the face's own plane.
            std::vector<Face> cut;
            for (Face& F : R.faces) {
                double umin = 1e300;
                for (const auto& v : F.outer) umin = std::min(umin, uOf(v));
                if (!(umin < C.U - tol)) {
                    cut.push_back(F);
                    continue;
                }
                ON_3dVector nn = newell(F.outer);
                if (!nn.Unitize()) {
                    cut.push_back(F);
                    continue;
                }
                ON_3dVector e1 = std::fabs(nn.z) < 0.9 ? ON_CrossProduct(ON_3dVector::ZAxis, nn) : ON_CrossProduct(nn, ON_3dVector::XAxis);
                e1.Unitize();
                const ON_3dVector e2 = ON_CrossProduct(nn, e1);
                const ON_3dPoint O = F.outer.front();
                auto to2 = [&](const ON_3dPoint& q) { return ON_2dPoint((q - O) * e1, (q - O) * e2); };
                auto to3 = [&](const ON_2dPoint& a) { return O + e1 * a.x + e2 * a.y; };
                const ON_2dVector gr(e1 * g, e2 * g);  // u's gradient in the face
                const double gl = std::hypot(gr.x, gr.y);
                if (!(gl > 1e-6)) {
                    cut.push_back(F);
                    continue;
                }
                dn::urban::Region reg;
                for (const auto& v : F.outer) reg.outer.push_back(to2(v));
                for (const auto& h : F.holes) {
                    dn::urban::Ring hr;
                    for (const auto& v : h) hr.push_back(to2(v));
                    reg.holes.push_back(hr);
                }
                if (dn::urban::signedArea(reg.outer) < 0) {
                    std::reverse(reg.outer.begin(), reg.outer.end());
                    for (auto& h : reg.holes) std::reverse(h.begin(), h.end());
                }
                double umax = -1e300, x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
                for (const auto& v : F.outer) umax = std::max(umax, uOf(v));
                for (const auto& v : reg.outer) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
                const double diag = std::hypot(x1 - x0, y1 - y0) + 1;
                const double u0 = uOf(O);
                const ON_2dVector gn(gr.x / gl, gr.y / gl), dl(-gn.y, gn.x);
                std::vector<dn::urban::Seg> segs;
                dn::urban::addSegments(reg, segs);
                int lines = 0;
                for (int k = 1; k <= K; ++k) {
                    const double uk = C.U * k / K;
                    if (!(uk > umin + tol && uk < umax - tol)) continue;
                    const ON_2dPoint at(gn.x * (uk - u0) / gl, gn.y * (uk - u0) / gl);
                    const ON_2dVector toMid(0.5 * (x0 + x1) - at.x, 0.5 * (y0 + y1) - at.y);
                    const ON_2dPoint mid = at + dl * (toMid.x * dl.x + toMid.y * dl.y);
                    segs.push_back({mid - dl * diag, mid + dl * diag});
                    ++lines;
                }
                if (!lines) {
                    cut.push_back(F);
                    continue;
                }
                dn::urban::Arrangement arr(segs, tol);
                std::vector<int> label(size_t(arr.faceCount()), -1);
                int nl = 0;
                for (int f = 0; f < arr.faceCount(); ++f)
                    if (reg.contains(arr.faceInside(f))) label[size_t(f)] = nl++;
                const auto parts = arr.dissolve(label, nl);
                bool any = false;
                for (const auto& v : parts)
                    for (const dn::urban::Region& piece : v) {
                        if (!(piece.area() > 100 * tol * tol)) continue;
                        Face S = F;
                        S.outer.clear(), S.holes.clear();
                        // the region's outline turns counterclockwise about +n's e1 x e2 = n: as the face's
                        for (const auto& a : piece.outer) S.outer.push_back(to3(a));
                        for (const auto& h : piece.holes) {
                            std::vector<ON_3dPoint> hl;
                            for (const auto& a : h) hl.push_back(to3(a));
                            S.holes.push_back(hl);
                        }
                        cut.push_back(S);
                        any = true;
                    }
                if (!any) cut.push_back(F);
            }
            auto mapP = [&](ON_3dPoint& q) {
                const double u = uOf(q);
                if (u >= C.U || u < -C.U) return;
                const double f = fallOff(std::max(0.0, u), C.U);
                q = q + C.bis * (p.cornerPush * f) + ON_3dVector(0, 0, p.cornerLift * f);
            };
            for (Face& F : cut) {
                for (auto& v : F.outer) mapP(v);
                for (auto& h : F.holes)
                    for (auto& v : h) mapP(v);
                if (F.kind == FaceKind::Slope) {
                    ON_3dVector nn = newell(F.outer);
                    if (nn.Unitize()) F.pitch = std::acos(std::clamp(std::fabs(nn.z), 0.0, 1.0)) / kDeg;
                }
            }
            R.faces = cut;
            // The hips broken at the cuts and mapped; the eaves' ends mapped (their corners found by the dressing).
            std::vector<ON_Line> hips;
            for (const ON_Line& l : R.hips) {
                std::vector<double> ts{0.0, 1.0};
                const double ua = uOf(l.from), ub = uOf(l.to);
                for (int k = 1; k <= K; ++k) {
                    const double uk = C.U * k / K;
                    if ((ua - uk) * (ub - uk) < 0) ts.push_back((uk - ua) / (ub - ua));
                }
                std::sort(ts.begin(), ts.end());
                for (size_t i = 0; i + 1 < ts.size(); ++i) {
                    ON_3dPoint a = l.PointAt(ts[i]), b = l.PointAt(ts[i + 1]);
                    mapP(a), mapP(b);
                    hips.push_back(ON_Line(a, b));
                }
            }
            R.hips = hips;
            for (ON_Line& l : R.eaves) mapP(l.from), mapP(l.to);
            ++R.liftedCorners;
        }
    }

    // Tidy every face: repeated points out, no slivers of no area, points other faces have on an edge put in (so
    // neighbouring faces share their edges exactly), normals out of the solid.
    std::vector<ON_3dPoint> allPts;
    for (auto& F : R.faces) {
        dedupe(F.outer, tol);
        for (auto& h : F.holes) dedupe(h, tol);
        for (const auto& q : F.outer) allPts.push_back(q);
        for (const auto& h : F.holes)
            for (const auto& q : h) allPts.push_back(q);
    }
    {
        std::vector<ON_3dPoint> uniq;
        std::sort(allPts.begin(), allPts.end(), [](const ON_3dPoint& a, const ON_3dPoint& b) { return a.x < b.x || (a.x == b.x && (a.y < b.y || (a.y == b.y && a.z < b.z))); });
        for (const auto& q : allPts)
            if (uniq.empty() || uniq.back().DistanceTo(q) > tol) uniq.push_back(q);
        allPts = uniq;
    }
    auto splitEdges = [&](std::vector<ON_3dPoint>& loop) {
        std::vector<ON_3dPoint> out;
        for (size_t i = 0; i < loop.size(); ++i) {
            const ON_3dPoint a = loop[i], b = loop[(i + 1) % loop.size()];
            out.push_back(a);
            ON_3dVector d = b - a;
            const double len = d.Length();
            if (len <= 2 * tol) continue;
            d = d / len;
            std::vector<std::pair<double, ON_3dPoint>> on;
            // allPts sorted by x: only those in the segment's x range.
            const double x0 = std::min(a.x, b.x) - tol, x1 = std::max(a.x, b.x) + tol;
            auto it = std::lower_bound(allPts.begin(), allPts.end(), x0, [](const ON_3dPoint& q, double x) { return q.x < x; });
            for (; it != allPts.end() && it->x <= x1; ++it) {
                const double s = (*it - a) * d;
                if (s <= tol || s >= len - tol) continue;
                if ((a + d * s).DistanceTo(*it) <= tol) on.push_back({s, *it});
            }
            std::sort(on.begin(), on.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            for (const auto& q : on) out.push_back(q.second);
        }
        loop = out;
    };
    std::vector<Face> kept;
    for (auto& F : R.faces) {
        splitEdges(F.outer);
        for (auto& h : F.holes) splitEdges(h);
        if (F.outer.size() < 3) continue;
        ON_3dVector A = newell(F.outer);
        for (const auto& h : F.holes) A = A + newell(h);
        F.area = A.Length();
        if (F.area <= tol * tol) continue;
        ON_3dVector want = ON_3dVector::ZAxis;
        if (F.kind == FaceKind::Soffit) want = -ON_3dVector::ZAxis;
        else if (F.kind == FaceKind::Gable || F.kind == FaceKind::Fascia) {
            want = A;  // vertical: the loop's own sense (made going round with the plan inside on the left)
        }
        if (A * want < 0) {
            std::reverse(F.outer.begin(), F.outer.end());
            for (auto& h : F.holes) std::reverse(h.begin(), h.end());
            A = -A;
        }
        F.normal = A / F.area;
        R.volume += (ON_3dVector(F.outer.front()) * A) / 3;
        kept.push_back(F);
    }
    R.faces = kept;

    SketchModel sm(tol, ON_PI / 180);
    std::map<int, int> faceOfSketch;
    for (size_t i = 0; i < R.faces.size(); ++i) {
        const int si = sm.addFaceRaw(R.faces[i].outer, R.faces[i].holes, R.faces[i].normal);
        if (si >= 0) faceOfSketch[si] = int(i);
    }
    std::vector<int> fob;
    R.solid = sm.toBrep(&fob, true);
    if (!R.solid) {
        R.why = "no faces were made";
        return R;
    }
    for (int sf : fob) {
        auto it = faceOfSketch.find(sf);
        R.faceOfBrepFace.push_back(it == faceOfSketch.end() ? -1 : it->second);
    }
    R.closed = R.solid->IsSolid();
    if (R.closed && R.solid->SolidOrientation() < 0) R.solid->Flip();
    if (!R.closed) R.warnings.push_back("the roof's faces do not close up into a solid");
    R.ok = true;
    return R;
}

}  // namespace dn::arch::roof

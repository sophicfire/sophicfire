// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurvatureGraph.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>

namespace dn {

namespace {

const double kFlat = 1e-9;  // a tooth this short is no tooth

struct Builder {
    CombSet& out;
    double lineTolerance;  // how far the tips may stray from a straight piece, as a length of tooth; 0 never refines
    CombRun run;
    Builder(CombSet& s, double tolerance) : out(s), lineTolerance(tolerance) {}
    void tooth(const ON_3dPoint& p, const ON_3dVector& t)
    {
        run.at.push_back(p);
        run.tooth.push_back(t);
    }
    void linePoint(const ON_3dPoint& p, const ON_3dVector& t)
    {
        run.lineAt.push_back(p);
        run.lineTooth.push_back(t);
    }
    // Ends the run; one with nothing but flat samples is dropped (a straight line has no comb).
    void close()
    {
        const bool curved = std::any_of(run.tooth.begin(), run.tooth.end(), [](const ON_3dVector& t) { return t.Length() > kFlat; });
        if (run.at.size() > 1 && curved) out.runs.push_back(std::move(run));
        run = CombRun();
    }
};

// Where a parameter lands and its tooth, or false if there is nothing there. `side` is the side a knot is read from.
using CombSampler = std::function<bool(double t, int side, ON_3dPoint& p, ON_3dVector& tooth)>;

// Halves a piece of the tip line until the tooth in the middle is where a straight piece would put it.
void refineLine(const CombSampler& sample, double ta, const ON_3dVector& a, double tb, const ON_3dVector& b, int depth, Builder& out)
{
    if (depth <= 0 || out.lineTolerance <= 0) return;
    const double tm = 0.5 * (ta + tb);
    ON_3dPoint p;
    ON_3dVector m;
    if (!sample(tm, 1, p, m) || (m - 0.5 * (a + b)).Length() <= out.lineTolerance) return;
    refineLine(sample, ta, a, tm, m, depth - 1, out);
    out.linePoint(p, m);
    refineLine(sample, tm, m, tb, b, depth - 1, out);
}

// One knot span: evenly spaced teeth, and the tip line with more points wherever it needs them.
void appendSpan(const CombSampler& sample, double from, double to, int perSpan, Builder& out)
{
    bool have = false;
    double prevT = 0;
    ON_3dVector prev;
    for (int i = 0; i <= perSpan; ++i) {
        const double t = from + (to - from) * i / perSpan;
        ON_3dPoint p;
        ON_3dVector tooth;
        if (!sample(t, i == perSpan ? -1 : 1, p, tooth)) {
            out.close();
            have = false;
            continue;
        }
        if (have) refineLine(sample, prevT, prev, t, tooth, 6, out);
        out.tooth(p, tooth);
        out.linePoint(p, tooth);
        have = true;
        prevT = t;
        prev = tooth;
    }
}

void appendCurve(const ON_Curve& c, int perSpan, Builder& b)
{
    if (const auto* poly = ON_PolyCurve::Cast(&c)) {
        for (int i = 0; i < poly->Count(); ++i)
            if (const ON_Curve* seg = poly->SegmentCurve(i)) appendCurve(*seg, perSpan, b);
        return;
    }
    if (ON_LineCurve::Cast(&c) || ON_PolylineCurve::Cast(&c)) perSpan = 1;  // straight between its points
    else if (ON_ArcCurve::Cast(&c)) perSpan *= 8;                           // a whole arc in one span
    const int spans = c.SpanCount();
    if (spans < 1) return;
    std::vector<double> knots(static_cast<size_t>(spans + 1));
    if (!c.GetSpanVector(knots.data())) return;
    const CombSampler sample = [&c](double t, int side, ON_3dPoint& p, ON_3dVector& tooth) {
        ON_3dVector d1, d2, tangent, k;
        if (!c.Ev2Der(t, p, d1, d2, side) || !ON_EvCurvature(d1, d2, tangent, k)) return false;
        tooth = -k;  // away from the centre of curvature
        return true;
    };
    for (int s = 0; s < spans; ++s) appendSpan(sample, knots[size_t(s)], knots[size_t(s + 1)], perSpan, b);
}

// The loops of a trimmed face in its parameter plane; a point is inside by the even-odd rule.
struct FaceOutline {
    std::vector<std::vector<ON_2dPoint>> loops;
    explicit FaceOutline(const ON_BrepFace& f)
    {
        for (int l = 0; l < f.LoopCount(); ++l) {
            const ON_BrepLoop* loop = f.Loop(l);
            if (!loop) continue;
            std::vector<ON_2dPoint> pts;
            for (int t = 0; t < loop->TrimCount(); ++t) {
                const ON_BrepTrim* trim = loop->Trim(t);
                if (!trim) continue;
                const ON_Interval d = trim->Domain();
                const int n = 16 * std::max(1, trim->SpanCount());
                for (int i = 0; i < n; ++i) {
                    const ON_3dPoint q = trim->PointAt(d.ParameterAt(double(i) / n));
                    pts.push_back(ON_2dPoint(q.x, q.y));
                }
            }
            if (pts.size() > 2) loops.push_back(std::move(pts));
        }
    }
    bool inside(double u, double v) const
    {
        bool in = false;
        for (const auto& l : loops)
            for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++)
                if ((l[i].y > v) != (l[j].y > v) && u < l[i].x + (v - l[i].y) / (l[j].y - l[i].y) * (l[j].x - l[i].x)) in = !in;
        return in;
    }
};

// A line on a surface: running along parameter `dir` with the other parameter at `c`.
struct SurfaceLine {
    int face = 0, dir = 0;
    double c = 0;
};

void appendLine(const ON_Surface& s, const FaceOutline* outline, const SurfaceLine& line, int perSpan, Builder& b)
{
    const int dir = line.dir, other = 1 - dir;
    const int spans = s.SpanCount(dir);
    if (spans < 1) return;
    std::vector<double> knots(static_cast<size_t>(spans + 1));
    if (!s.GetSpanVector(dir, knots.data())) return;
    const ON_Interval across = s.Domain(other);
    const int acrossSide = line.c >= across.Max() - 1e-12 * across.Length() ? -1 : 1;
    const CombSampler sample = [&](double t, int alongSide, ON_3dPoint& p, ON_3dVector& tooth) {
        const double u = dir == 0 ? t : line.c, v = dir == 0 ? line.c : t;
        if (outline && !outline->inside(u, v)) return false;
        const int du = dir == 0 ? alongSide : acrossSide, dv = dir == 0 ? acrossSide : alongSide;
        const int quadrant = du > 0 ? (dv > 0 ? 1 : 4) : (dv > 0 ? 2 : 3);
        ON_3dVector Su, Sv, Suu, Suv, Svv;
        if (!s.Ev2Der(u, v, p, Su, Sv, Suu, Suv, Svv, quadrant)) return false;
        const ON_3dVector St = dir == 0 ? Su : Sv, Stt = dir == 0 ? Suu : Svv;
        ON_3dVector n = ON_CrossProduct(Su, Sv);
        const double speed2 = St * St;
        if (!n.Unitize() || speed2 < 1e-24) return false;  // a side collapsed to a point
        tooth = (-(Stt * n) / speed2) * n;  // the bending along this line only, measured along the surface's normal
        return true;
    };
    for (int sp = 0; sp < spans; ++sp) appendSpan(sample, knots[size_t(sp)], knots[size_t(sp + 1)], perSpan, b);
    b.close();
}

void lineValues(const ON_Surface& s, int across, bool withEnds, std::vector<double>& out)
{
    const int spans = s.SpanCount(across);
    if (spans < 1) return;
    std::vector<double> knots(static_cast<size_t>(spans + 1));
    if (!s.GetSpanVector(across, knots.data())) return;
    for (int i = 0; i <= spans; ++i) {
        const bool end = i == 0 || i == spans;
        if (end && !withEnds) continue;
        if (i == spans && s.IsClosed(across)) continue;  // the same line as the first
        out.push_back(knots[size_t(i)]);
    }
    if (spans == 1) out.push_back(0.5 * (knots[0] + knots[1]));  // no knots inside to put a line on
}

}  // namespace

namespace {

CombSet buildCombs(const ON_Geometry& g, const CombOptions& options, double lineTolerance)
{
    CombSet out;
    const int perSpan = 8 * std::clamp(options.density, 1, 10);
    Builder b(out, lineTolerance);
    if (const auto* c = ON_Curve::Cast(&g)) {
        appendCurve(*c, perSpan, b);
        b.close();
        return out;
    }
    const auto* brep = ON_Brep::Cast(&g);
    if (!brep) return out;
    std::vector<SurfaceLine> lines;
    std::vector<char> trimmedEdge(static_cast<size_t>(brep->m_E.Count()), 0);
    for (int f = 0; f < brep->m_F.Count(); ++f) {
        const ON_Surface* s = brep->m_F[f].SurfaceOf();
        if (!s) continue;
        const bool whole = brep->FaceIsSurface(f);
        if (!whole) {
            const ON_BrepFace& face = brep->m_F[f];
            for (int l = 0; l < face.LoopCount(); ++l)
                for (int t = 0; t < face.Loop(l)->TrimCount(); ++t)
                    if (const ON_BrepEdge* e = face.Loop(l)->Trim(t)->Edge()) trimmedEdge[size_t(e->m_edge_index)] = 1;
        }
        for (int dir = 0; dir < 2; ++dir) {
            if ((options.surface == 1 && dir != 0) || (options.surface == 2 && dir != 1)) continue;
            std::vector<double> values;
            lineValues(*s, 1 - dir, whole, values);
            for (double c : values) lines.push_back({f, dir, c});
        }
    }
    out.lines = int(lines.size());
    std::vector<SurfaceLine> kept = lines;
    if (int(lines.size()) > kMaxCombLinesPerObject) {
        kept.clear();
        for (int i = 0; i < kMaxCombLinesPerObject; ++i) kept.push_back(lines[size_t(i * (int(lines.size()) - 1) / (kMaxCombLinesPerObject - 1))]);
    }
    out.linesShown = int(kept.size());
    std::map<int, std::unique_ptr<FaceOutline>> outlines;
    for (const SurfaceLine& line : kept) {
        const ON_BrepFace& face = brep->m_F[line.face];
        const FaceOutline* outline = nullptr;
        if (!brep->FaceIsSurface(line.face)) {
            auto& slot = outlines[line.face];
            if (!slot) slot = std::make_unique<FaceOutline>(face);
            outline = slot.get();
        }
        appendLine(*face.SurfaceOf(), outline, line, perSpan, b);
    }
    // A trimmed face's outline is not a line of the surface: its edges as curves.
    for (int e = 0; e < brep->m_E.Count(); ++e)
        if (trimmedEdge[size_t(e)]) {
            appendCurve(brep->m_E[e], perSpan, b);
            b.close();
        }
    return out;
}

// The tall teeth of a set of combs, leaving out the very tallest.
double tallTooth(std::vector<double>& sizes)
{
    if (sizes.empty()) return 0;
    const size_t at = size_t(0.98 * double(sizes.size() - 1));
    std::nth_element(sizes.begin(), sizes.begin() + std::ptrdiff_t(at), sizes.end());
    return sizes[at];
}

}  // namespace

CombSet curvatureCombs(const ON_Geometry& g, const CombOptions& options)
{
    // Once with the teeth alone to see how tall they are, then with the tip line as fine as that size calls for.
    CombSet teeth = buildCombs(g, options, 0);
    std::vector<double> sizes;
    for (const CombRun& run : teeth.runs)
        for (const ON_3dVector& t : run.tooth)
            if (t.Length() > kFlat) sizes.push_back(t.Length());
    const double tall = tallTooth(sizes);
    return tall > 0 ? buildCombs(g, options, 0.004 * tall) : teeth;
}

std::shared_ptr<const CombSet> cachedCombs(const std::shared_ptr<const ON_Geometry>& g, const CombOptions& options)
{
    if (!g) return nullptr;
    struct Entry {
        std::weak_ptr<const ON_Geometry> owner;
        CombOptions options;
        std::shared_ptr<const CombSet> combs;
    };
    static std::mutex m;
    static std::map<const ON_Geometry*, Entry> cache;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && it->second.owner.lock() == g && it->second.options == options) return it->second.combs;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.owner.expired() ? cache.erase(e) : std::next(e);
    auto made = std::make_shared<CombSet>(curvatureCombs(*g, options));
    cache[g.get()] = {g, options, made};
    return made;
}

double autoCombFactor(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, const CombOptions& options)
{
    std::vector<double> sizes, diagonals;
    for (const auto& g : objects) {
        if (!g) continue;
        const ON_BoundingBox box = g->BoundingBox();
        if (box.IsValid()) diagonals.push_back(box.Diagonal().Length());
        if (const auto combs = cachedCombs(g, options))
            for (const CombRun& run : combs->runs)
                for (const ON_3dVector& t : run.tooth)
                    if (t.Length() > kFlat) sizes.push_back(t.Length());
    }
    const double tall = tallTooth(sizes);
    if (tall <= 0 || diagonals.empty()) return 0;
    std::nth_element(diagonals.begin(), diagonals.begin() + std::ptrdiff_t(diagonals.size() / 2), diagonals.end());
    return 0.10 * diagonals[diagonals.size() / 2] / tall;
}

}  // namespace dn

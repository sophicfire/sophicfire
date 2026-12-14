// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57 (docs/commands/batch57_plan.md): what is written on a drawing. Card 57A: its title under it. Card 57B: what
// is read off the model: grid lines and their bubbles (35A grids, else batch 53 columns' rows), dimension chains (a plan's
// grid spacing or facade openings and its overall size, below and to the left; a section's or elevation's storey heights
// and overall height on the right), level marks, room names and areas (35A rooms), where the set's sections cut a plan,
// a north arrow, the title (number, name, scale, a plan's level).
//
// Sizes on paper (millimetres) times Drawing::unitsPerMm: text 2 to 3.5 mm high, chains 7 mm apart, whatever the scale.
#include <algorithm>
#include <cmath>
#include <map>

#include "core/Annotation.h"
#include "core/ArchDrawings.h"
#include "core/ArchDrawingsImpl.h"
#include "core/Document.h"
#include "core/arch/ArchObject.h"

namespace dn::drawings {

using namespace detail;

namespace {

ON_BoundingBox workBox(const Drawing& d)
{
    ON_BoundingBox b;
    auto grow = [&](const ON_2dPoint& p) { b.Set(ON_3dPoint(p.x, p.y, 0), b.IsValid() ? TRUE : FALSE); };
    for (const auto& l : d.lines)
        if (l.pen != Pen::Ground && l.pen != Pen::Thin)
            for (const auto& p : l.pts) grow(p);
    for (const auto& f : d.fills)
        for (const auto& r : f.rings)
            for (const auto& p : r) grow(p);
    return b;
}

std::vector<ON_2dPoint> circle(const ON_2dPoint& c, double r, int n = 36)
{
    std::vector<ON_2dPoint> out;
    for (int i = 0; i < n; ++i) out.push_back(c + ON_2dVector(r * std::cos(2 * ON_PI * i / n), r * std::sin(2 * ON_PI * i / n)));
    return out;
}

void text(Drawing& d, const std::string& s, const ON_2dPoint& at, double h, int align, const std::string& what, double angle = 0, bool bold = false)
{
    Label t;
    t.text = s, t.at = at, t.height = h, t.align = align, t.what = what, t.angle = angle, t.bold = bold;
    d.labels.push_back(t);
}

void line(Drawing& d, const ON_2dPoint& a, const ON_2dPoint& b, Pen p) { d.lines.push_back({{a, b}, false, p}); }

std::string mmText(double modelLength, double M)
{
    const double mm = modelLength / M * 1000.0;
    return fmt("%.0f", std::round(mm));
}

std::string levelText(double z, double M)
{
    const double m = z / M;
    if (std::abs(m) < 0.0005) return "±0.000";
    return (m > 0 ? "+" : "-") + fmt("%.3f", std::abs(m));
}

// Merge values closer than `tol`, sorted.
std::vector<double> merged(std::vector<double> v, double tol)
{
    std::sort(v.begin(), v.end());
    std::vector<double> out;
    for (double x : v)
        if (out.empty() || x - out.back() > tol) out.push_back(x);
    return out;
}

// Pieces too short for their number (a column's edge beside a wall's face) go into their neighbour: the chain still
// adds up to the whole, and no numbers crowd at its ends.
void dropShort(std::vector<double>& at, double shortest)
{
    for (bool again = true; again && at.size() > 2;) {
        again = false;
        for (size_t i = 1; i + 1 < at.size(); ++i) {
            if (std::min(at[i] - at[i - 1], at[i + 1] - at[i]) < shortest) {
                at.erase(at.begin() + long(i));
                again = true;
                break;
            }
        }
    }
}

// A dimension chain along a direction: the values (positions along `along` from the chain's origin), at the chain's line.
// Horizontal (angle 0) or vertical (text turned a quarter).
void chain(Drawing& d, std::vector<double> at, double lineAt, bool vertical, double M, double textSide)
{
    if (at.size() < 2) return;
    const double k = d.unitsPerMm;
    dropShort(at, 4.5 * k);
    auto P = [&](double s, double t) { return vertical ? ON_2dPoint(t, s) : ON_2dPoint(s, t); };
    line(d, P(at.front() - 1.5 * k, lineAt), P(at.back() + 1.5 * k, lineAt), Pen::Thin);
    for (size_t i = 0; i < at.size(); ++i) {
        // A short extension line across the chain and a 45 degree tick.
        line(d, P(at[i], lineAt - 1.5 * k * textSide), P(at[i], lineAt + 2.5 * k * textSide), Pen::Thin);
        const ON_2dVector t = vertical ? ON_2dVector(-1, 1) : ON_2dVector(1, 1);
        line(d, P(at[i], lineAt) - t * (0.9 * k), P(at[i], lineAt) + t * (0.9 * k), Pen::Near);
        if (i + 1 == at.size()) break;
        const double len = at[i + 1] - at[i];
        const std::string s = mmText(len, M);
        const double tw = roughTextWidth(s) * 2.0 * k;
        // Text over the middle of its segment; where it does not fit, set a little further off the line.
        const double off = (tw + 1.0 * k > len ? 3.4 : 0.9) * k * textSide;
        // Turned a quarter, a word's letters stand to the left of its baseline.
        if (vertical) text(d, s, P(0.5 * (at[i] + at[i + 1]), lineAt + off + (textSide > 0 ? 2.0 * k : 0.0)), 2.0, 1, "dim", ON_PI / 2);
        else text(d, s, P(0.5 * (at[i] + at[i + 1]), lineAt + off + (textSide < 0 ? -2.0 * k : 0.0)), 2.0, 1, "dim");
    }
}

struct GridLine {
    std::string name;
    ON_3dPoint a, b;  // in the model
};

// The grids: 35A grid objects; else rows of batch 53 columns (at least two in a row).
std::vector<GridLine> gridLines(const Document& doc)
{
    std::vector<GridLine> out;
    for (const Object& o : doc.objects()) {
        if (arch::kindOf(o) != arch::Kind::Grid || !doc.isVisible(o)) continue;
        const auto g = arch::dataOf(o);
        if (!g || g->pts.size() < 2) continue;
        out.push_back({o.name, g->pts[0], g->pts[1]});
    }
    if (!out.empty()) return out;
    std::vector<ON_3dPoint> cols;
    for (const Object& o : doc.objects())
        if (arch::kindOf(o) == arch::Kind::Column && doc.isVisible(o))
            if (const auto c = arch::dataOf(o); c && !c->pts.empty()) cols.push_back(c->pts[0]);
    if (cols.size() < 4) return out;
    const double tol = 0.1 * ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    std::vector<double> xs, ys;
    for (const auto& p : cols) xs.push_back(p.x), ys.push_back(p.y);
    auto rows = [&](const std::vector<double>& v, bool x) {
        for (double c : merged(v, tol)) {
            int n = 0;
            double lo = 1e300, hi = -1e300;
            for (const auto& p : cols)
                if (std::abs((x ? p.x : p.y) - c) <= tol) ++n, lo = std::min(lo, x ? p.y : p.x), hi = std::max(hi, x ? p.y : p.x);
            if (n < 2) continue;
            out.push_back({"", x ? ON_3dPoint(c, lo, 0) : ON_3dPoint(lo, c, 0), x ? ON_3dPoint(c, hi, 0) : ON_3dPoint(hi, c, 0)});
        }
    };
    rows(xs, true);
    rows(ys, false);
    return out;
}

// Names for unnamed grids: across x (running up the page) 1, 2, 3 ... by x; along x A, B, C ... by y.
void nameGrids(std::vector<GridLine>& g)
{
    std::vector<GridLine*> up, along;
    for (auto& l : g) {
        const ON_3dVector v = l.b - l.a;
        (std::abs(v.y) >= std::abs(v.x) ? up : along).push_back(&l);
    }
    std::sort(up.begin(), up.end(), [](GridLine* a, GridLine* b) { return a->a.x + a->b.x < b->a.x + b->b.x; });
    std::sort(along.begin(), along.end(), [](GridLine* a, GridLine* b) { return a->a.y + a->b.y < b->a.y + b->b.y; });
    for (size_t i = 0; i < up.size(); ++i)
        if (up[i]->name.empty()) up[i]->name = std::to_string(i + 1);
    for (size_t i = 0; i < along.size(); ++i)
        if (along[i]->name.empty()) along[i]->name = i < 26 ? std::string(1, char('A' + i)) : "A" + std::to_string(i - 25);
}

void bubble(Drawing& d, const ON_2dPoint& c, const std::string& name)
{
    const double k = d.unitsPerMm;
    d.lines.push_back({circle(c, 4 * k), true, Pen::Thin});
    text(d, name, ON_2dPoint(c.x, c.y - 1.25 * k), 2.5, 1, "grid");
}

// ---- plan

void planGrids(Drawing& d, const std::vector<GridLine>& grids, const ON_BoundingBox& work, double& below, double& left)
{
    const double k = d.unitsPerMm;
    const double ext = (below + 6) * k;  // grid lines run past the dimension chains to their bubbles
    for (const auto& g : grids) {
        const ON_2dPoint a(g.a.x, g.a.y), b(g.b.x, g.b.y);
        const ON_2dVector v = b - a;
        if (std::abs(v.y) >= std::abs(v.x)) {
            const double x = 0.5 * (a.x + b.x);
            if (x < work.m_min.x - 1e-6 || x > work.m_max.x + 1e-6) continue;
            line(d, ON_2dPoint(x, work.m_min.y - ext), ON_2dPoint(x, work.m_max.y + 4 * k), Pen::Grid);
            bubble(d, ON_2dPoint(x, work.m_min.y - ext - 4 * k), g.name);
        } else {
            const double y = 0.5 * (a.y + b.y);
            if (y < work.m_min.y - 1e-6 || y > work.m_max.y + 1e-6) continue;
            const double ex = (left + 6) * k;
            line(d, ON_2dPoint(work.m_min.x - ex, y), ON_2dPoint(work.m_max.x + 4 * k, y), Pen::Grid);
            bubble(d, ON_2dPoint(work.m_min.x - ex - 4 * k, y), g.name);
        }
    }
}

// The plan's chains below (along x) and left (along y): grid spacing, else the outer walls' openings and corners; then
// the overall size. `below` / `left`: how far out (mm) the last chain lies.
void planDims(Drawing& d, const std::vector<GridLine>& grids, const ON_BoundingBox& work, double M, double& below, double& left)
{
    const double k = d.unitsPerMm;
    ON_BoundingBox cut;
    for (const auto& f : d.fills)
        if (f.what == "poche")
            for (const auto& r : f.rings)
                for (const auto& p : r) cut.Set(ON_3dPoint(p.x, p.y, 0), cut.IsValid() ? TRUE : FALSE);
    if (!cut.IsValid()) cut = work;
    // Openings: the corners of the cut lying in a band along the facade (as deep as a thick wall).
    const double band = 0.6 * M, merge = 0.05 * M;
    std::vector<double> sx, sy;
    for (const auto& f : d.fills) {
        if (f.what != "poche") continue;
        for (const auto& r : f.rings)
            for (const auto& p : r) {
                if (p.y <= cut.m_min.y + band) sx.push_back(p.x);
                if (p.x <= cut.m_min.x + band) sy.push_back(p.y);
            }
    }
    std::vector<double> gx, gy;
    for (const auto& g : grids) {
        const ON_3dVector v = g.b - g.a;
        if (std::abs(v.y) >= std::abs(v.x)) gx.push_back(0.5 * (g.a.x + g.b.x));
        else gy.push_back(0.5 * (g.a.y + g.b.y));
    }
    auto chains = [&](std::vector<double> openings, std::vector<double> gridAt, double lo, double hi, bool vertical, double edge, double& out) {
        std::vector<std::vector<double>> list;
        openings = merged(openings, merge);
        dropShort(openings, 4.5 * k);  // what is left of a facade without openings is the overall chain again
        if (openings.size() > 2 && openings.size() <= 40) list.push_back(openings);
        gridAt = merged(gridAt, merge);
        if (gridAt.size() >= 2) {
            std::vector<double> g = gridAt;
            list.push_back(g);
        }
        list.push_back({lo, hi});
        double at = 8;
        for (const auto& c : list) {
            chain(d, c, vertical ? edge - at * k : edge - at * k, vertical, M, -1);
            out = at;
            at += 7;
        }
    };
    chains(sx, gx, cut.m_min.x, cut.m_max.x, false, work.m_min.y, below);
    chains(sy, gy, cut.m_min.y, cut.m_max.y, true, work.m_min.x, left);
}

void planRooms(const Document& doc, Drawing& d, double M)
{
    const double k = d.unitsPerMm;
    int n = 0;
    double total = 0;
    for (const auto& [id, outline] : arch::roomOutlines(doc)) {
        const Object* o = doc.find(id);
        if (!o || outline.size() < 3 || !doc.isVisible(*o)) continue;
        if (std::abs(outline[0].z - d.floorZ) > 0.5 * M) continue;
        std::vector<ON_2dPoint> r;
        for (const auto& p : outline) r.push_back(ON_2dPoint(p.x, p.y));
        double a = 0;
        for (size_t i = 0; i < r.size(); ++i) a += r[i].x * r[(i + 1) % r.size()].y - r[(i + 1) % r.size()].x * r[i].y;
        a = std::abs(a) / 2;
        // The point inside furthest from the outline (a coarse search, then a finer one round the best).
        ON_BoundingBox b;
        for (const auto& p : r) b.Set(ON_3dPoint(p.x, p.y, 0), b.IsValid() ? TRUE : FALSE);
        auto inside = [&](const ON_2dPoint& p) {
            bool in = false;
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                if ((r[i].y > p.y) != (r[j].y > p.y) && p.x < (r[j].x - r[i].x) * (p.y - r[i].y) / (r[j].y - r[i].y) + r[i].x) in = !in;
            return in;
        };
        auto clearance = [&](const ON_2dPoint& p) {
            double m = 1e300;
            for (size_t i = 0; i < r.size(); ++i) {
                const ON_2dPoint a0 = r[i], a1 = r[(i + 1) % r.size()];
                const ON_2dVector e = a1 - a0;
                const double t = std::clamp(((p - a0) * e) / std::max(1e-30, e * e), 0.0, 1.0);
                m = std::min(m, p.DistanceTo(a0 + e * t));
            }
            return m;
        };
        ON_2dPoint best(b.Center().x, b.Center().y);
        double bestC = inside(best) ? clearance(best) : -1;
        double sx = (b.m_max.x - b.m_min.x) / 16, sy = (b.m_max.y - b.m_min.y) / 16;
        ON_2dPoint c0(b.m_min.x, b.m_min.y);
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i <= 16; ++i)
                for (int j = 0; j <= 16; ++j) {
                    const ON_2dPoint p(c0.x + sx * i, c0.y + sy * j);
                    if (!inside(p)) continue;
                    const double c = clearance(p);
                    if (c > bestC) bestC = c, best = p;
                }
            c0 = ON_2dPoint(best.x - 2 * sx, best.y - 2 * sy);
            sx /= 4, sy /= 4;
        }
        if (bestC < 0) continue;
        std::string name = o->name;
        if (name.empty())
            if (const auto rd = arch::dataOf(*o)) name = rd->params.str("use");
        if (name.empty()) name = "Room";
        const double area = a / (M * M);
        text(d, name, ON_2dPoint(best.x, best.y + 0.6 * k), 2.5, 1, "room");
        text(d, fmt("%.1f m²", area), ON_2dPoint(best.x, best.y - 2.8 * k), 2.0, 1, "room");
        ++n, total += area;
    }
    if (n) d.numbers.push_back(std::to_string(n) + " rooms, " + fmt("%.1f m2", total));
}

void planMarks(const Document& doc, Drawing& d, const std::vector<View>& set, const ON_BoundingBox& work)
{
    const double k = d.unitsPerMm;
    int index = 0;
    for (const View& s : set) {
        if (s.kind != Kind::Section) continue;
        ++index;
        const auto ab = sectionLine(doc, s);
        if (!ab) continue;
        ON_2dPoint a((*ab)[0].x, (*ab)[0].y), b((*ab)[1].x, (*ab)[1].y);
        ON_2dVector dir = b - a;
        const double len = dir.Length();
        if (len <= 0) continue;
        dir = dir / len;
        const ON_2dVector look(-dir.y, dir.x);
        // The line's ends just outside the drawing: where it leaves the work box, plus 3 mm.
        double t0 = -1e300, t1 = 1e300;
        for (int ax = 0; ax < 2; ++ax) {
            const double o = ax ? a.y : a.x, v = ax ? dir.y : dir.x;
            const double lo = (ax ? work.m_min.y : work.m_min.x) - 3 * k, hi = (ax ? work.m_max.y : work.m_max.x) + 3 * k;
            if (std::abs(v) < 1e-12) {
                if (o < lo || o > hi) t0 = 1, t1 = 0;
                continue;
            }
            double ta = (lo - o) / v, tb = (hi - o) / v;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
        }
        if (t0 >= t1) continue;
        std::string label = s.name;
        if (const size_t sp = label.find_last_of(' '); sp != std::string::npos && sp + 1 < label.size() && label.size() - sp <= 3) label = label.substr(sp + 1);
        else label = std::to_string(index);
        for (int end = 0; end < 2; ++end) {
            const ON_2dPoint p = a + dir * (end ? t1 : t0);
            const ON_2dPoint q = p + dir * ((end ? -1 : 1) * 7 * k);
            line(d, p, q, Pen::Mark);
            // An arrow the way it looks, and its name.
            const ON_2dPoint tip = p + look * (4 * k);
            Fill f;
            f.what = "mark";
            f.rings.push_back({p + dir * (1.3 * k), p - dir * (1.3 * k), tip});
            d.fills.push_back(f);
            line(d, p, tip, Pen::Thin);
            const ON_2dPoint lt = p - dir * ((end ? -1 : 1) * 3.2 * k) + look * (1.4 * k);
            text(d, label, ON_2dPoint(lt.x, lt.y - 1.4 * k), 3.0, 1, "mark", 0, true);
        }
    }
}

void northArrow(Drawing& d, const ON_BoundingBox& work)
{
    const double k = d.unitsPerMm;
    const ON_2dPoint c(work.m_max.x + 10 * k, work.m_max.y - 6 * k);
    d.lines.push_back({circle(c, 5 * k), true, Pen::Thin});
    Fill f;
    f.what = "north";
    f.rings.push_back({c + ON_2dVector(0, 5 * k), c + ON_2dVector(2 * k, -3.5 * k), c, c + ON_2dVector(-2 * k, -3.5 * k)});
    d.fills.push_back(f);
    text(d, "N", ON_2dPoint(c.x, c.y + 6.5 * k), 3.0, 1, "north", 0, true);
}

// ---- section and elevation

void sideLevels(Drawing& d, const std::vector<Level>& lv, const ON_BoundingBox& work, double M, bool levels, bool dims)
{
    const double k = d.unitsPerMm;
    const double x0 = work.m_max.x + 4 * k;
    std::vector<double> zs;
    for (const Level& l : lv) {
        const double y = l.z - d.origin.z;
        if (y < work.m_min.y - 1e-6 || y > work.m_max.y + 1e-6) continue;
        zs.push_back(y);
        if (!levels) continue;
        // A line out to the right, a small filled triangle standing on it, the height and the name above.
        line(d, ON_2dPoint(work.m_max.x + 1 * k, y), ON_2dPoint(x0 + 16 * k, y), Pen::Thin);
        Fill f;
        f.what = "level";
        const ON_2dPoint t(x0 + 3 * k, y);
        f.rings.push_back({t, t + ON_2dVector(-1.6 * k, 2.2 * k), t + ON_2dVector(1.6 * k, 2.2 * k)});
        d.fills.push_back(f);
        text(d, levelText(l.z, M), ON_2dPoint(x0 + 5.5 * k, y + 0.7 * k), 2.0, 0, "level");
        text(d, l.name, ON_2dPoint(x0 + 5.5 * k, y - 2.8 * k), 2.0, 0, "level");
    }
    if (!dims) return;
    const double top = work.m_max.y, ground = d.groundZ - d.origin.z;
    std::vector<double> storeys = zs;
    storeys.push_back(top);
    storeys.push_back(ground);
    storeys = merged(storeys, 0.05 * M);
    chain(d, storeys, levels ? x0 + 22 * k : work.m_max.x + 8 * k, true, M, 1);
    // The overall height, when the storeys are more than one piece.
    const std::vector<double> whole{std::min(ground, work.m_min.y), top};
    if (storeys.size() > 2 || std::abs(storeys.front() - whole.front()) > 0.05 * M)
        chain(d, whole, (levels ? x0 + 31 * k : work.m_max.x + 17 * k), true, M, 1);
}

void sideGrids(Drawing& d, const std::vector<GridLine>& grids, const ON_BoundingBox& work)
{
    const double k = d.unitsPerMm;
    const double ground = d.groundZ - d.origin.z;
    for (const auto& g : grids) {
        ON_3dVector v = g.b - g.a;
        v.z = 0;
        if (!v.Unitize() || std::abs(v * d.right) > 0.2) continue;  // only grids crossing the view
        const double x = (g.a - d.origin) * d.right;
        if (x < work.m_min.x - 1e-6 || x > work.m_max.x + 1e-6) continue;
        const double bottom = std::min(ground, work.m_min.y) - 8 * k;
        line(d, ON_2dPoint(x, bottom), ON_2dPoint(x, work.m_max.y + 3 * k), Pen::Grid);
        bubble(d, ON_2dPoint(x, bottom - 4 * k), g.name);
    }
}

// Under the drawing: its number in a circle, its title (bold), its scale and (a plan) its level; a rule under them.
void addTitle(Drawing& d, const ON_BoundingBox& below, double M)
{
    const double k = d.unitsPerMm;
    const View& v = d.view;
    const std::string title = v.title.empty() ? (v.name.empty() ? kindTitle(v.kind) : v.name) : v.title;
    double x = below.m_min.x;
    const double y = below.m_min.y - 9 * k;
    if (v.number > 0) {
        const ON_2dPoint c(x + 4.5 * k, y + 1.6 * k);
        d.lines.push_back({circle(c, 4.5 * k), true, Pen::Near});
        text(d, std::to_string(v.number), ON_2dPoint(c.x, c.y - 1.5 * k), 3.0, 1, "title", 0, true);
        x += 12 * k;
    }
    text(d, title, ON_2dPoint(x, y), 3.5, 0, "title", 0, true);
    const double w = roughTextWidth(title) * 3.5 * k * 1.08;
    std::string scale = "1:" + std::to_string(v.scale);
    if (v.kind == Kind::Plan) scale += "   " + levelText(d.floorZ, M);
    text(d, scale, ON_2dPoint(x + w + 4 * k, y), 2.5, 0, "title");
    const double end = x + w + 4 * k + roughTextWidth(scale) * 2.5 * k;
    line(d, ON_2dPoint(below.m_min.x, y - 2 * k), ON_2dPoint(end, y - 2 * k), Pen::Mark);
}

ON_BoundingBox allBox(const Drawing& d)
{
    ON_BoundingBox b;
    auto grow = [&](const ON_2dPoint& p) { b.Set(ON_3dPoint(p.x, p.y, 0), b.IsValid() ? TRUE : FALSE); };
    for (const auto& l : d.lines)
        for (const auto& p : l.pts) grow(p);
    for (const auto& f : d.fills)
        for (const auto& r : f.rings)
            for (const auto& p : r) grow(p);
    for (const auto& t : d.labels) {
        const double w = roughTextWidth(t.text) * t.height * d.unitsPerMm;
        if (std::abs(t.angle) > 1e-9) {
            grow(t.at + ON_2dVector(-t.height * d.unitsPerMm, -w / 2)), grow(t.at + ON_2dVector(0.3 * t.height * d.unitsPerMm, w / 2));
            continue;
        }
        const double x0 = t.align == 0 ? t.at.x : t.align == 1 ? t.at.x - w / 2 : t.at.x - w;
        grow(ON_2dPoint(x0, t.at.y - 0.3 * t.height * d.unitsPerMm)), grow(ON_2dPoint(x0 + w, t.at.y + 1.2 * t.height * d.unitsPerMm));
    }
    return b;
}

}  // namespace

void annotate(const Document& doc, Drawing& d, const std::vector<View>* set)
{
    const ON_BoundingBox work = workBox(d);
    if (!work.IsValid()) return;
    const double M = metre(doc);
    const Annotate& a = d.view.annotate;
    auto grids = a.grids ? gridLines(doc) : std::vector<GridLine>{};
    nameGrids(grids);
    if (d.view.kind == Kind::Plan) {
        double below = 0, left = 0;
        if (a.dims) planDims(d, a.grids ? grids : std::vector<GridLine>{}, work, M, below, left);
        if (a.grids && !grids.empty()) planGrids(d, grids, work, below, left);
        if (a.rooms) planRooms(doc, d, M);
        if (a.marks && set) planMarks(doc, d, *set, work);
        if (a.north) northArrow(d, work);
    } else {
        if (a.grids && !grids.empty()) sideGrids(d, grids, work);
        if (a.levels || a.dims) sideLevels(d, levels(doc), work, M, a.levels, a.dims);
    }
    if (a.title) addTitle(d, allBox(d), M);
}

}  // namespace dn::drawings

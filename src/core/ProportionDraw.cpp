// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): the proportion drawings in the diagram grammar (core/Diagram.h, the lineage
// style): white ground, black lines for what is there, red for the relations and the construction, fine lines, no
// dashes (black dashes mean "the step before" in that grammar). A sheet of one tile that diagramSvg writes and the app
// paints.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Proportion.h"

namespace dn::proportion {

namespace {

constexpr double kSheetW = 940, kDrawW = 860, kDrawH = 540, kLeft = 40, kTop = 34;

struct Mapper {
    double x0 = 0, y1 = 0, s = 1, X0 = kLeft, Y0 = kTop;
    ON_2dPoint operator()(double x, double y) const { return ON_2dPoint(X0 + (x - x0) * s, Y0 + (y1 - y) * s); }
    ON_2dPoint operator()(const ON_2dPoint& p) const { return (*this)(p.x, p.y); }
};

Mapper fit(double x0, double y0, double x1, double y1, double drawW = kDrawW, double drawH = kDrawH)
{
    Mapper m;
    const double w = std::max(x1 - x0, 1e-9), h = std::max(y1 - y0, 1e-9);
    m.s = std::min(drawW / w, drawH / h);
    m.x0 = x0, m.y1 = y1;
    m.X0 = kLeft + (drawW - w * m.s) / 2;
    m.Y0 = kTop;
    return m;
}

DiagramItem polyline(const std::vector<ON_2dPoint>& pts, const DiagramColor& c, double width, const std::string& layer, double opacity = 1)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Polyline;
    it.layer = layer;
    it.rings = {pts};
    it.stroke = true;
    it.strokeColor = c;
    it.width = width;
    it.strokeOpacity = opacity;
    it.round = true;
    return it;
}
DiagramItem rectItem(const Mapper& m, const Rect& r, const DiagramColor& c, double width, const std::string& layer)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Polygon;
    it.layer = layer;
    it.rings = {{m(r.x0, r.y0), m(r.x1, r.y0), m(r.x1, r.y1), m(r.x0, r.y1)}};
    it.stroke = true;
    it.strokeColor = c;
    it.width = width;
    it.round = true;
    return it;
}
DiagramItem circle(const ON_2dPoint& c, double r, const DiagramColor& col, double width, const std::string& layer, bool filled = false)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Circle;
    it.layer = layer;
    it.center = c;
    it.radius = r;
    it.stroke = true;
    it.strokeColor = col;
    it.width = width;
    if (filled) it.fill = true, it.fillColor = col;
    else it.fill = true, it.fillColor = DiagramColor{255, 255, 255};
    return it;
}
DiagramItem text(const std::string& s, const ON_2dPoint& at, double size, const DiagramColor& c, double weight = 400, bool end = false)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Text;
    it.layer = "text";
    it.text = s;
    it.center = at;
    it.size = size;
    it.fill = true;
    it.fillColor = c;
    it.weight = weight;
    it.anchorEnd = end;
    return it;
}

std::string shorten(const std::string& s, size_t n)
{
    if (s.size() <= n) return s;
    // cut at a character boundary (UTF-8)
    size_t k = n;
    while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;
    return s.substr(0, k) + "...";
}
std::string fmt1(double v, int d = 1)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    return b;
}

// The text band under the drawing: the title, a caption, then lines.
double band(DiagramTile& t, const DiagramStyle& st, double y, const std::string& title, const std::string& caption, const std::vector<std::string>& lines,
            const std::vector<bool>& red = {})
{
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), op = st.color("op");
    y += 30;
    t.items.push_back(text("01", ON_2dPoint(kLeft, y), st.number.size > 0 ? st.number.size : 10, op, 600));
    t.items.push_back(text(title, ON_2dPoint(kLeft + 28, y), st.title.size > 0 ? st.title.size : 10, ink, 600));
    y += 16;
    if (!caption.empty()) {
        t.items.push_back(text(caption, ON_2dPoint(kLeft, y), 9, ink2));
        y += 14;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        // long lines wrapped at a space (about 160 characters fit the sheet)
        std::string rest = lines[i];
        while (!rest.empty()) {
            size_t cut = rest.size();
            if (cut > 160) {
                cut = rest.rfind(' ', 160);
                if (cut == std::string::npos || cut < 40) cut = 160;
            }
            y += 12.5;
            t.items.push_back(text(rest.substr(0, cut), ON_2dPoint(kLeft, y), 8.4, i < red.size() && red[i] ? op : ink2));
            rest = cut < rest.size() ? "     " + rest.substr(cut + (rest[cut] == ' ' ? 1 : 0)) : std::string();
        }
    }
    return y + 22;
}

}  // namespace

DiagramSheet analysisSheet(const Analysis& a, const std::string& title, const std::string& caption)
{
    const DiagramStyle& st = diagramStyle("lineage");
    DiagramSheet sh;
    sh.style = &st;
    DiagramTile t;
    t.index = 0;
    t.number = "01";
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), op = st.color("op");
    const Rect* outline = nullptr;
    for (const Rect& r : a.layout.rects)
        if (r.kind == "outline") outline = &r;
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    if (outline) x0 = outline->x0, y0 = outline->y0, x1 = outline->x1, y1 = outline->y1;
    else if (!a.layout.rects.empty()) {
        x0 = y0 = 1e300, x1 = y1 = -1e300;
        for (const Rect& r : a.layout.rects) x0 = std::min(x0, r.x0), y0 = std::min(y0, r.y0), x1 = std::max(x1, r.x1), y1 = std::max(y1, r.y1);
    }
    // room round the outline for the labels
    const double padX = (x1 - x0) * 0.04, padY = (y1 - y0) * 0.06;
    const Mapper m = fit(x0 - padX, y0 - padY, x1 + padX, y1 + padY);
    sh.scale = m.s;
    // what is there, in black: storeys and bays fine, parts and windows, the outline last
    for (const char* kind : {"storey", "bay", "part", "opening"})
        for (const Rect& r : a.layout.rects)
            if (r.kind == kind) {
                const bool fine = std::string(kind) == "storey" || std::string(kind) == "bay";
                t.items.push_back(rectItem(m, r, fine ? ink2 : ink, fine ? 0.45 : 0.9, "line"));
            }
    if (outline) t.items.push_back(rectItem(m, *outline, ink, 1.5, "line"));
    for (const KeyPoint& p : a.layout.points) t.items.push_back(circle(m(p.x, p.y), 1.6, ink, 0.6, "line", true));
    // the relations in red: the best ones drawn, numbered as in the table
    const int maxDrawn = 14;
    int n = 0;
    std::vector<ON_BoundingBox> placed;  // labels already set: a new one moves down until it is clear of them
    for (const Relation& r : a.relations) {
        if (n >= maxDrawn) break;
        ++n;
        const bool edges = r.kind == "equal";
        for (const auto& [p, q] : r.lines) t.items.push_back(polyline({m(p), m(q)}, op, edges ? 1.2 : 0.75, "overlay", edges ? 0.85 : 0.95));
        for (const ON_2dPoint& p : r.marks) t.items.push_back(circle(m(p), r.kind == "row" ? 2.0 : 2.8, op, 0.8, "mark"));
        const std::string label = std::to_string(n) + (r.label.empty() ? "" : " " + r.label);
        ON_2dPoint at = m(r.labelAt);
        at.x += 3, at.y -= 3;
        const double w = 5.2 * double(label.size()), h = 9;
        for (int tries = 0; tries < 12; ++tries) {
            const ON_BoundingBox b(ON_3dPoint(at.x, at.y - h, 0), ON_3dPoint(at.x + w, at.y, 0));
            bool clear = true;
            for (const ON_BoundingBox& o : placed) clear = clear && !(b.m_min.x < o.m_max.x && o.m_min.x < b.m_max.x && b.m_min.y < o.m_max.y && o.m_min.y < b.m_max.y);
            if (clear) {
                placed.push_back(b);
                break;
            }
            at.y += h + 1;
        }
        t.items.push_back(text(label, at, 8, op, 500));
    }
    double y = kTop + (y1 - y0 + 2 * padY) * m.s;
    std::vector<std::string> lines;
    std::vector<bool> red;
    const Baseline& b = a.baseline;
    if (b.trials > 0) {
        lines.push_back("found " + std::to_string(a.relations.size()) + " relations within " + fmt1(a.tolerance * 100, 1) + "%;  random layouts of the same parts: " +
                        fmt1(b.mean) + " on average, 90% at most " + std::to_string(b.p90) + "  ->  " + b.verdict);
        red.push_back(true);
    }
    int i = 0;
    for (const Relation& r : a.relations) {
        if (++i > 22) {
            lines.push_back("... " + std::to_string(a.relations.size() - 22) + " more (see the table / JSON)");
            red.push_back(false);
            break;
        }
        char head[24];
        std::snprintf(head, sizeof head, "%2d %-13s ", i, r.kind.c_str());
        lines.push_back(std::string(head) + shorten(r.text, 128));
        red.push_back(false);
    }
    y = band(t, st, y, title.empty() ? "PROPORTIONS  比例分析" : title,
             caption.empty() ? shorten(a.layout.source, 140) : caption, lines, red);
    t.x = 0, t.y = 0, t.w = kSheetW, t.h = y;
    t.drawingBottom = kTop + kDrawH;
    t.title = title;
    t.caption = caption;
    sh.width = kSheetW;
    sh.height = y;
    sh.tiles.push_back(std::move(t));
    return sh;
}

DiagramSheet graphSheet(const tracery::Graph& g, const tracery::Evaluation& e, const std::string& title, const std::string& caption)
{
    const DiagramStyle& st = diagramStyle("lineage");
    DiagramSheet sh;
    sh.style = &st;
    DiagramTile t;
    t.number = "01";
    const DiagramColor ink = st.color("ink"), op = st.color("op");
    // the curves in the plane, sampled
    struct Drawn {
        std::vector<ON_2dPoint> pts;
        bool construction = false;
        bool heavy = false;
    };
    std::vector<Drawn> drawn;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const tracery::ProductResult& pr : e.products) {
        const bool c = pr.name.rfind("c_", 0) == 0;
        const bool heavy = pr.name.rfind("w_", 0) == 0;
        for (const tracery::ProductCurve& pc : pr.curves) {
            Drawn d;
            d.construction = c, d.heavy = heavy;
            if (pc.isArc) {
                const double sweep = pc.full ? 2 * ON_PI : pc.sweep;
                const int nseg = std::max(8, int(std::ceil(std::fabs(sweep) / (ON_PI / 90))));
                for (int k = 0; k <= nseg; ++k) {
                    const double ang = pc.a0 + sweep * k / nseg;
                    d.pts.push_back(ON_2dPoint(pc.c.x + pc.r * std::cos(ang), pc.c.y + pc.r * std::sin(ang)));
                }
            } else {
                d.pts = {ON_2dPoint(pc.p0.x, pc.p0.y), ON_2dPoint(pc.p1.x, pc.p1.y)};
            }
            for (const ON_2dPoint& p : d.pts) x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
            drawn.push_back(std::move(d));
        }
    }
    // labelled points (a step whose note starts "label:")
    struct Label {
        ON_2dPoint at;
        std::string text;
    };
    std::vector<Label> labels;
    for (const tracery::Item& it : g.items) {
        if (it.note.rfind("label:", 0) != 0) continue;
        const tracery::ItemResult* r = e.item(it.name);
        if (!r || r->value.kind != tracery::Value::Kind::Point) continue;
        std::string s = it.note.substr(6);
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        labels.push_back({ON_2dPoint(r->value.p.x, r->value.p.y), s});
        x0 = std::min(x0, r->value.p.x), x1 = std::max(x1, r->value.p.x);
    }
    if (drawn.empty()) x0 = y0 = 0, x1 = y1 = 1;
    const double pad = std::max(x1 - x0, y1 - y0) * 0.05;
    const Mapper m = fit(x0 - pad, y0 - pad, x1 + pad, y1 + pad, kDrawW, 600);
    sh.scale = m.s;
    // construction first (under), then what is built
    for (int pass = 0; pass < 2; ++pass)
        for (const Drawn& d : drawn) {
            if (d.construction != (pass == 0)) continue;
            std::vector<ON_2dPoint> q;
            for (const ON_2dPoint& p : d.pts) q.push_back(m(p));
            if (d.construction) t.items.push_back(polyline(q, op, 0.6, "overlay", 0.9));
            else t.items.push_back(polyline(q, ink, d.heavy ? 1.6 : 1.0, "line"));
        }
    for (const Label& l : labels) {
        ON_2dPoint at = m(l.at);
        t.items.push_back(circle(at, 1.8, op, 0.7, "mark", true));
        t.items.push_back(text(l.text, ON_2dPoint(at.x - 5, at.y - 4), 8.5, op, 500, true));
    }
    const double y = kTop + (y1 - y0 + 2 * pad) * m.s;
    std::vector<std::string> lines;
    int steps = 0, roots = 0;
    for (const tracery::Item& it : g.items) (it.root() ? roots : steps)++;
    lines.push_back(std::to_string(roots) + " roots, " + std::to_string(steps) + " construction steps, " + std::to_string(g.products.size()) +
                    " products; red: the construction, black: what is built" + (e.ok() ? "" : "; FAILED at " + e.firstFailure));
    const double end = band(t, st, y, title, caption, lines);
    t.w = kSheetW, t.h = end;
    sh.width = kSheetW, sh.height = end;
    sh.tiles.push_back(std::move(t));
    return sh;
}

}  // namespace dn::proportion

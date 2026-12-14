// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48D (docs/commands/proportions.md section 10): using an armature (core/DynamicSymmetry.h): the drawing in the
// user's diagram grammar, the graph put into the document, the reverse reading of a layout against the armatures with a
// random baseline, compose (where a named point lies in a picture's frame) and the script words.
#include <algorithm>
#include "SameRandom.h"
#include <cmath>
#include <cstdio>
#include <numeric>
#include <random>
#include <sstream>

#include "core/Document.h"
#include "core/DynamicSymmetry.h"
#include "core/TraceryDoc.h"

namespace dn::proportion::dynamic {

namespace {

constexpr double kSheetW = 940, kDrawW = 860, kDrawH = 560, kLeft = 40, kTop = 34;

std::string fmt(double v, int d = 2)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    return b;
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct Mapper {
    double x0 = 0, y1 = 0, s = 1, X0 = kLeft, Y0 = kTop;
    ON_2dPoint operator()(double x, double y) const { return ON_2dPoint(X0 + (x - x0) * s, Y0 + (y1 - y) * s); }
    ON_2dPoint operator()(const Vec2& p) const { return (*this)(p.x, p.y); }
};
Mapper fitTo(double x0, double y0, double x1, double y1, double drawW = kDrawW, double drawH = kDrawH)
{
    Mapper m;
    const double w = std::max(x1 - x0, 1e-9), h = std::max(y1 - y0, 1e-9);
    m.s = std::min(drawW / w, drawH / h);
    m.x0 = x0, m.y1 = y1;
    m.X0 = kLeft + (drawW - w * m.s) / 2;
    m.Y0 = kTop;
    return m;
}
DiagramItem poly(const std::vector<ON_2dPoint>& pts, const DiagramColor& c, double width, const std::string& layer, double opacity = 1)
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
DiagramItem ring(const ON_2dPoint& c, double r, const DiagramColor& col, double width, const std::string& layer, bool filled = false)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Circle;
    it.layer = layer;
    it.center = c;
    it.radius = r;
    it.stroke = true;
    it.strokeColor = col;
    it.width = width;
    it.fill = true;
    it.fillColor = filled ? col : DiagramColor{255, 255, 255};
    return it;
}
DiagramItem label(const std::string& s, const ON_2dPoint& at, double size, const DiagramColor& c, double weight = 400)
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
    return it;
}
double band(DiagramTile& t, const DiagramStyle& st, double y, const std::string& title, const std::string& caption, const std::vector<std::string>& lines,
            const std::vector<bool>& red = {})
{
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), op = st.color("op");
    y += 30;
    t.items.push_back(label("01", ON_2dPoint(kLeft, y), 10, op, 600));
    t.items.push_back(label(title, ON_2dPoint(kLeft + 28, y), 10, ink, 600));
    y += 16;
    for (std::string rest = caption; !rest.empty();) {  // wrapped at a space, about 140 characters a line
        size_t cut = rest.size();
        if (cut > 140) {
            cut = rest.rfind(' ', 140);
            if (cut == std::string::npos || cut < 40) cut = 140;
        }
        t.items.push_back(label(rest.substr(0, cut), ON_2dPoint(kLeft, y), 9, ink2));
        y += 14;
        rest = cut < rest.size() ? rest.substr(cut + (rest[cut] == ' ' ? 1 : 0)) : std::string();
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string rest = lines[i];
        while (!rest.empty()) {
            size_t cut = rest.size();
            if (cut > 150) {
                cut = rest.rfind(' ', 150);
                if (cut == std::string::npos || cut < 40) cut = 150;
            }
            y += 12.5;
            t.items.push_back(label(rest.substr(0, cut), ON_2dPoint(kLeft, y), 8.4, i < red.size() && red[i] ? op : ink2));
            rest = cut < rest.size() ? "     " + rest.substr(cut + (rest[cut] == ' ' ? 1 : 0)) : std::string();
        }
    }
    return y + 22;
}
std::vector<ON_2dPoint> arcPoints(const Arc& a, const Mapper& m)
{
    std::vector<ON_2dPoint> q;
    const int n = std::max(8, int(std::ceil(std::fabs(a.sweep) / (ON_PI / 90))));
    for (int k = 0; k <= n; ++k) {
        const double t = a.a0 + a.sweep * k / n;
        q.push_back(m(a.c.x + a.r * std::cos(t), a.c.y + a.r * std::sin(t)));
    }
    return q;
}
std::string armatureName(const std::string& id)
{
    const ArmatureInfo* a = findArmature(id);
    return a ? a->name : id;
}

// The labels of the picked points, moved down until clear of each other.
struct Labels {
    std::vector<ON_BoundingBox> placed;
    ON_2dPoint place(ON_2dPoint at, double w, double h = 9)
    {
        if (at.x + w > kSheetW - 8) at.x = std::max(4.0, at.x - 12 - w);  // near the right edge: on the left of its point
        for (int tries = 0; tries < 14; ++tries) {
            const ON_BoundingBox b(ON_3dPoint(at.x, at.y - h, 0), ON_3dPoint(at.x + w, at.y, 0));
            bool clear = true;
            for (const ON_BoundingBox& o : placed) clear = clear && !(b.m_min.x < o.m_max.x && o.m_min.x < b.m_max.x && b.m_min.y < o.m_max.y && o.m_min.y < b.m_max.y);
            if (clear) {
                placed.push_back(b);
                return at;
            }
            at.y += h + 1;
        }
        return at;
    }
};

// Draws the set's lines and arcs: grid faintest, the armature grey (faint when something is picked), the frame ink, the
// picked red; `hits` red as well (the analysis).
void drawSet(DiagramTile& t, const DiagramStyle& st, const Set& s, const Mapper& m, const std::vector<std::string>& red, double ox = 0, double oy = 0,
             bool fainter = false)
{
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), op = st.color("op");
    const DiagramColor grey{150, 153, 158}, pale{200, 202, 206}, palest{222, 223, 226};
    auto isRed = [&](const std::string& n) { return std::find(red.begin(), red.end(), n) != red.end(); };
    const bool any = !red.empty() || fainter;
    auto mp = [&](const Vec2& p) { return m(p.x + ox, p.y + oy); };
    for (int pass = 0; pass < 2; ++pass) {
        for (const Line& l : s.lines) {
            const bool r = isRed(l.name);
            if (r != (pass == 1)) continue;
            const bool frame = l.group == "frame" || l.group == "crop";
            if (!r && !frame && (l.extra || s.spec.show == "picked")) continue;
            std::vector<ON_2dPoint> q = {mp(l.a), mp(l.b)};
            if (r) t.items.push_back(poly(q, op, 1.15, "overlay"));
            else if (frame) t.items.push_back(poly(q, ink, fainter ? 0.6 : 1.3, "line", fainter ? 0.5 : 1));
            else if (l.group == "grid") t.items.push_back(poly(q, palest, 0.35, "line"));
            else t.items.push_back(poly(q, any ? pale : (l.weight >= 2 ? ink2 : grey), any ? 0.45 : (l.weight >= 2 ? 0.8 : 0.55), "line"));
        }
        for (const Arc& a : s.arcs) {
            const bool r = isRed(a.name);
            if (r != (pass == 1)) continue;
            if (!r && s.spec.show == "picked") continue;
            std::vector<ON_2dPoint> q;
            for (ON_2dPoint p : arcPoints(a, m)) q.push_back(ON_2dPoint(p.x + ox * m.s, p.y - oy * m.s));
            t.items.push_back(poly(q, r ? op : any ? pale : ink2, r ? 1.15 : any ? 0.45 : 0.7, r ? "overlay" : "line"));
        }
    }
}

}  // namespace

// ---------------------------------------------------------------- drawing

DiagramSheet sheet(const Set& s, const std::string& title, const std::string& caption)
{
    const DiagramStyle& st = diagramStyle("lineage");
    DiagramSheet sh;
    sh.style = &st;
    DiagramTile t;
    t.number = "01";
    const DiagramColor op = st.color("op"), ink2 = st.color("ink2");
    const double padX = s.W * 0.04, padY = s.H * 0.05;
    const Mapper m = fitTo(-padX, -padY, s.W + padX, s.H + padY);
    sh.scale = m.s;
    std::vector<std::string> red;
    for (const std::string& n : s.picked)
        if (s.line(n) || s.arc(n)) red.push_back(n);
    drawSet(t, st, s, m, red);
    // picked rectangles: their outlines red
    for (const std::string& n : s.picked)
        if (const SubRect* r = s.rect(n)) {
            DiagramItem it;
            it.kind = DiagramItem::Kind::Polygon;
            it.layer = "overlay";
            it.rings = {{m(r->x0, r->y0), m(r->x1, r->y0), m(r->x1, r->y1), m(r->x0, r->y1)}};
            it.stroke = true, it.strokeColor = op, it.width = 1.6, it.round = true;
            t.items.push_back(it);
            t.items.push_back(label(r->name, ON_2dPoint(m(r->x0, r->y1).x + 4, m(r->x0, r->y1).y + 11), 7.8, op, 500));
        }
    // picked points: red rings with their names
    Labels labels;
    for (const std::string& n : s.picked)
        if (const Point* p = s.point(n)) {
            const ON_2dPoint at = m(p->p);
            t.items.push_back(ring(at, 3.4, op, 1.0, "mark"));
            t.items.push_back(ring(at, 0.9, op, 0.5, "mark", true));
            const ON_2dPoint lat = labels.place(ON_2dPoint(at.x + 6, at.y - 5), 5.0 * double(n.size()));
            t.items.push_back(label(n, lat, 7.8, op, 500));
        }
    const double y = kTop + (s.H + 2 * padY) * m.s;
    std::vector<std::string> lines;
    std::vector<bool> reds;
    std::string params;
    const ArmatureInfo* ai = findArmature(s.spec.armature);
    if (ai)
        for (const std::string& p : ai->params) {
            if (p == "increment") params += "  increment " + std::to_string(s.spec.increment);
            if (p == "mad") params += "  MAD " + std::to_string(s.spec.mad);
            if (p == "n") params += "  N " + std::to_string(s.spec.n);
            if (p == "eye") params += "  eye " + s.spec.eye;
        }
    int crossings = 0;
    for (const Point& p : s.points) crossings += p.kind == "crossing";
    lines.push_back("root " + s.rootName + " (" + fmt(s.spec.ratio, 4) + (s.spec.portrait ? ", upright" : "") + ")" + params + ";  " +
                    std::to_string(s.lines.size()) + " lines, " + std::to_string(s.arcs.size()) + " arcs, " + std::to_string(crossings) + " crossings, " +
                    std::to_string(s.rects.size()) + " sub-rectangles, all named; exact construction steps (TraceryGraph)");
    reds.push_back(false);
    if (!s.picked.empty()) {
        std::string pk;
        for (size_t i = 0; i < s.picked.size() && i < 24; ++i) pk += (i ? ", " : "") + s.picked[i];
        if (s.picked.size() > 24) pk += " ... (" + std::to_string(s.picked.size()) + ")";
        lines.push_back("picked (red): " + pk);
        reds.push_back(true);
    }
    for (const std::string& n : s.notes) lines.push_back(n), reds.push_back(false);
    for (const std::string& n : s.pickNotes) lines.push_back(n), reds.push_back(false);
    (void)ink2;
    const std::string ttl = title.empty() ? s.rootName + "  " + (ai ? ai->name : s.spec.armature) + "  " + (ai ? ai->nameZh : std::string()) : title;
    const double end = band(t, st, y, ttl, caption.empty() ? (ai ? ai->what : std::string()) : caption, lines, reds);
    t.w = kSheetW, t.h = end;
    sh.width = kSheetW, sh.height = end;
    sh.tiles.push_back(std::move(t));
    return sh;
}

// ---------------------------------------------------------------- into the document

std::vector<ObjectId> addSet(Document& doc, Set& s, const ON_Plane& plane, std::string* name)
{
    s.graph.plane = plane;
    // the name numbered and free
    const auto names = tracery::graphNames(doc);
    std::string base = s.graph.name.empty() ? std::string("Armature") : s.graph.name;
    if (std::find(names.begin(), names.end(), base) != names.end() || base.empty() || !std::isdigit(static_cast<unsigned char>(base.back()))) {
        while (!base.empty() && std::isdigit(static_cast<unsigned char>(base.back()))) base.pop_back();
        s.graph.name = nextGraphName(doc, base.empty() ? "Armature" : base);
    }
    const bool own = !doc.recording();
    if (own) doc.beginUndo("Proportions");
    // Proportions::dynamic
    auto child = [&](const std::string& n, int parent, ON_Color c) {
        const auto& L = doc.layers();
        for (size_t i = 0; i < L.size(); ++i)
            if (L[i].parent == parent && L[i].name == n) return int(i);
        Layer l;
        l.name = n, l.color = c, l.parent = parent;
        return doc.addLayer(l);
    };
    const int top = child("Proportions", -1, ON_Color(170, 60, 44));
    const int li = child("dynamic", top, ON_Color(232, 71, 43));
    const tracery::ApplyResult r = tracery::applyGraph(doc, s.graph, "Proportions", li);
    for (const auto& [id, keyName] : tracery::productObjects(doc, r.graph.name)) {
        std::string k = keyName;
        if (const auto cut = k.find_first_of("#/~"); cut != std::string::npos) k = k.substr(0, cut);
        const auto it = s.role.find(k);
        const std::string role = it == s.role.end() ? "line" : it->second;
        ON_Color c(90, 92, 96);
        if (role == "picked" || role == "mark") c = ON_Color(232, 71, 43);
        else if (role == "frame") c = ON_Color(23, 25, 28);
        // faint: a little darker than the viewport's grey, so they read as reference behind the picked red and the
        // model's black (a light grey stands out bright on the grey ground)
        else if (role == "grid") c = ON_Color(150, 152, 157);
        else if (role == "faint") c = ON_Color(128, 131, 136);
        doc.setObjectColor(id, c);
    }
    if (own) doc.endUndo();
    if (name) *name = r.graph.name;
    s.graph.name = r.graph.name;
    return r.objects;
}

// ---------------------------------------------------------------- reverse

namespace {

struct Feature {
    std::string what;
    int kind = 0;  // 0 a key point, 1 a part's centre, 2 a part's corner, 3 an upright edge, 4 a level edge
    Vec2 p;        // point; edge: x (upright) or y (level) in p.x / p.y
    double lo = 0, hi = 0;  // edge: its span
    int part = -1;          // the rect it belongs to (random layouts move it)
    Vec2 off;               // from the part's lower left corner
};

struct Catalogue {
    struct P {
        std::string name, kind;
        Vec2 p;
    };
    std::vector<P> pts;
    std::vector<std::pair<double, std::string>> ups, levels;  // upright and level lines (x, y), and eyes' x / y
    struct L {
        std::string name;
        Vec2 a, b;
    };
    std::vector<L> slants;
    double D = 1;
};

Catalogue catalogueOf(const Set& s)
{
    Catalogue c;
    c.D = std::hypot(s.W, s.H);
    const double e = 1e-9 * c.D;
    for (const Point& p : s.points) c.pts.push_back({p.name, p.kind, p.p});
    for (const Line& l : s.lines) {
        if (l.extra || l.group == "frame" || l.group == "crop") continue;
        if (std::fabs(l.a.x - l.b.x) <= e) c.ups.push_back({l.a.x, l.name});
        else if (std::fabs(l.a.y - l.b.y) <= e) c.levels.push_back({l.a.y, l.name});
        else c.slants.push_back({l.name, l.a, l.b});
    }
    for (const Point& p : s.points)
        if (p.kind == "eye" || (p.kind == "derived" && p.name.find(".eye_") != std::string::npos))
            c.ups.push_back({p.p.x, "the upright through " + p.name}), c.levels.push_back({p.p.y, "the level through " + p.name});
    return c;
}

double segDist(Vec2 p, Vec2 a, Vec2 b)
{
    const double dx = b.x - a.x, dy = b.y - a.y, L2 = dx * dx + dy * dy;
    double t = L2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / L2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

// The best hit of each feature (none: kind empty), and the score.
double score(const Catalogue& c, const std::vector<Feature>& fs, double tol, std::vector<Hit>* hits)
{
    const double lim = tol * c.D;
    double total = 0;
    for (const Feature& f : fs) {
        Hit best;
        double bestErr = 1e300, w = 0;
        if (f.kind <= 2) {
            for (const Catalogue::P& p : c.pts) {
                const double d = std::hypot(p.p.x - f.p.x, p.p.y - f.p.y);
                // a named point (not a crossing) wins a tie
                const double rank = d - (p.kind != "crossing" ? lim * 0.2 : 0);
                if (d <= lim && rank < bestErr) {
                    bestErr = rank, best.kind = "point", best.element = p.name, best.error = d / c.D, best.at = p.p;
                    w = f.kind == 2 ? 0.75 : 1;
                }
            }
            if (best.kind.empty() && f.kind == 2)
                for (const Catalogue::L& l : c.slants) {
                    const double d = segDist(f.p, l.a, l.b);
                    if (d <= lim && d < bestErr) bestErr = d, best.kind = "line", best.element = l.name, best.error = d / c.D, best.at = f.p, w = 0.25;
                }
        } else {
            const auto& list = f.kind == 3 ? c.ups : c.levels;
            const double v = f.kind == 3 ? f.p.x : f.p.y;
            for (const auto& [x, name] : list) {
                const double d = std::fabs(x - v);
                if (d <= lim && d < bestErr) bestErr = d, best.kind = "edge", best.element = name, best.error = d / c.D, best.at = f.p, w = 0.5;
            }
        }
        if (best.kind.empty()) continue;
        total += w;
        if (hits) {
            best.what = f.what;
            hits->push_back(best);
        }
    }
    return total;
}

std::string partLabel(const Rect& r, int i)
{
    if (!r.name.empty()) return r.name;
    return r.kind + " " + std::to_string(i + 1);
}

std::vector<Feature> featuresOf(const Layout& l, const Rect& outline)
{
    std::vector<Feature> fs;
    const double ox = outline.x0, oy = outline.y0;
    for (size_t i = 0; i < l.rects.size(); ++i) {
        const Rect& r = l.rects[i];
        if (&r == &outline || r.kind == "outline") continue;
        const std::string n = partLabel(r, int(i));
        const double x0 = r.x0 - ox, x1 = r.x1 - ox, y0 = r.y0 - oy, y1 = r.y1 - oy;
        auto f = [&](const std::string& what, int kind, Vec2 p, double lo = 0, double hi = 0) {
            Feature x;
            x.what = what, x.kind = kind, x.p = p, x.lo = lo, x.hi = hi, x.part = int(i), x.off = {p.x - x0, p.y - y0};
            fs.push_back(x);
        };
        f("the centre of " + n, 1, {(x0 + x1) / 2, (y0 + y1) / 2});
        f("corner LL of " + n, 2, {x0, y0}), f("corner LR of " + n, 2, {x1, y0}), f("corner UR of " + n, 2, {x1, y1}), f("corner UL of " + n, 2, {x0, y1});
        // the edges (an edge on the outline's own edge says nothing)
        const double e = 1e-6 * std::hypot(outline.w(), outline.h());
        if (x0 > e) f("the left edge of " + n, 3, {x0, (y0 + y1) / 2}, y0, y1);
        if (x1 < outline.w() - e) f("the right edge of " + n, 3, {x1, (y0 + y1) / 2}, y0, y1);
        if (y0 > e) f("the bottom of " + n, 4, {(x0 + x1) / 2, y0}, x0, x1);
        if (y1 < outline.h() - e) f("the top of " + n, 4, {(x0 + x1) / 2, y1}, x0, x1);
    }
    for (const KeyPoint& p : l.points) {
        Feature x;
        x.what = "point " + (p.name.empty() ? std::string("(unnamed)") : p.name), x.kind = 0, x.p = {p.x - ox, p.y - oy};
        fs.push_back(x);
    }
    return fs;
}

// The same parts placed at random in the outline (sizes kept), and the points.
std::vector<Feature> shuffled(const std::vector<Feature>& fs, const Layout& l, const Rect& outline, std::mt19937& rng)
{
    dn::UniformReal u(0, 1);
    std::map<int, Vec2> at;  // part -> new lower left
    for (size_t i = 0; i < l.rects.size(); ++i) {
        const Rect& r = l.rects[i];
        if (r.kind == "outline") continue;
        const double fx = std::max(0.0, outline.w() - r.w()), fy = std::max(0.0, outline.h() - r.h());
        at[int(i)] = {r.w() < outline.w() ? u(rng) * fx : r.x0 - outline.x0, r.h() < outline.h() ? u(rng) * fy : r.y0 - outline.y0};
    }
    std::vector<Feature> out;
    for (const Feature& f : fs) {
        Feature g = f;
        if (f.part >= 0) {
            const Vec2 o = at[f.part];
            g.p = {o.x + f.off.x, o.y + f.off.y};
            // an edge that now lies on the outline's edge says nothing: dropped as it would be in a real layout
            const double e = 1e-6 * std::hypot(outline.w(), outline.h());
            if ((f.kind == 3 && (g.p.x <= e || g.p.x >= outline.w() - e)) || (f.kind == 4 && (g.p.y <= e || g.p.y >= outline.h() - e))) continue;
        } else {
            g.p = {u(rng) * outline.w(), u(rng) * outline.h()};
        }
        out.push_back(g);
    }
    return out;
}

}  // namespace

Analysis analyze(const Layout& layout, const AnalyzeOptions& o)
{
    Analysis a;
    a.layout = layout;
    const Rect* outline = nullptr;
    for (const Rect& r : layout.rects)
        if (r.kind == "outline") outline = &r;
    Rect box;
    if (!outline) {
        if (layout.rects.empty()) return a.why = "no rectangles to read", a;
        box.kind = "outline", box.name = "outline";
        box.x0 = box.y0 = 1e300, box.x1 = box.y1 = -1e300;
        for (const Rect& r : layout.rects) box.x0 = std::min(box.x0, r.x0), box.y0 = std::min(box.y0, r.y0), box.x1 = std::max(box.x1, r.x1), box.y1 = std::max(box.y1, r.y1);
        a.layout.rects.insert(a.layout.rects.begin(), box);
        a.notes.push_back("No outline given: the box round all the parts is the frame.");
        outline = &a.layout.rects.front();
    } else {
        for (const Rect& r : a.layout.rects)
            if (r.kind == "outline") outline = &r;
    }
    if (!(outline->w() > 0) || !(outline->h() > 0)) return a.why = "the outline has no area", a;
    a.ratio = std::max(outline->w(), outline->h()) / std::min(outline->w(), outline->h());
    // the root: the outline's own (the nearest root named), or one given (then the armature is drawn on the outline
    // anyway, and the misfit said)
    const Root* nearest = nullptr;
    for (const Root& r : roots())
        if (!nearest || std::fabs(std::log(a.ratio / r.value)) < std::fabs(std::log(a.ratio / nearest->value))) nearest = &r;
    if (nearest) a.rootError = a.ratio / nearest->value - 1;
    if (o.root.empty() || lower(o.root) == "auto") {
        a.root = nearest && std::fabs(a.rootError) < 0.01 ? nearest->name : "custom " + fmt(a.ratio, 3);
        if (nearest)
            a.notes.push_back("The outline is " + fmt(a.ratio, 4) + ": the nearest root is " + nearest->name + " (" + fmt(a.rootError * 100, 2) + "%)" +
                              (std::fabs(a.rootError) < 0.01 ? "." : "; not a root rectangle, so the armatures are read on its own ratio."));
    } else {
        const auto r = findRoot(o.root);
        if (!r) return a.why = "no root \"" + o.root + "\"", a;
        a.root = r->name;
        const double err = a.ratio / r->value - 1;
        if (std::fabs(err) > 0.01) a.notes.push_back("The outline is " + fmt(a.ratio, 4) + ", not " + r->name + " (" + fmt(err * 100, 1) + "%): the armature is drawn on the outline as it is.");
    }
    std::vector<std::string> arms = o.armatures;
    if (arms.empty() || (arms.size() == 1 && (lower(arms[0]) == "all" || lower(arms[0]) == "auto")))
        for (const ArmatureInfo& ai : armatures()) arms.push_back(ai.id);
    arms.erase(std::remove_if(arms.begin(), arms.end(), [](const std::string& x) { return lower(x) == "all" || lower(x) == "auto"; }), arms.end());
    const std::vector<Feature> fs = featuresOf(a.layout, *outline);
    if (fs.empty()) return a.why = "nothing to read: give parts (rectangles) or key points besides the outline", a;
    for (const std::string& name : arms) {
        const ArmatureInfo* ai = findArmature(name);
        if (!ai) return a.why = "no armature \"" + name + "\"", a;
        std::vector<std::string> eyes = {o.eye.empty() ? std::string("UR") : o.eye};
        if (ai->id == "whirling" && o.eye.empty()) eyes = {"UR", "UL", "LR", "LL"};
        std::vector<Set> sets;
        std::vector<Catalogue> cats;
        for (const std::string& e : eyes) {
            Spec s;
            s.armature = ai->id, s.width = outline->w(), s.height = outline->h(), s.increment = o.increment, s.mad = o.mad, s.n = o.n, s.eye = e;
            std::string why;
            auto set = build(s, "Analysis", &why);
            if (!set) return a.why = why, a;
            set->rootName = a.root;
            cats.push_back(catalogueOf(*set));
            sets.push_back(std::move(*set));
        }
        // the design's score (the best eye for the whirl), then random layouts scored the same way
        ArmatureResult res;
        res.armature = ai->id, res.name = ai->name;
        size_t bestEye = 0;
        double best = -1;
        for (size_t k = 0; k < cats.size(); ++k) {
            const double sc = score(cats[k], fs, o.tolerance, nullptr);
            if (sc > best) best = sc, bestEye = k;
        }
        res.score = best;
        score(cats[bestEye], fs, o.tolerance, &res.hits);
        std::stable_sort(res.hits.begin(), res.hits.end(), [](const Hit& x, const Hit& y) {
            auto w = [](const Hit& h) { return h.kind == "point" ? 0 : h.kind == "edge" ? 1 : 2; };
            return w(x) < w(y) || (w(x) == w(y) && x.error < y.error);
        });
        res.eye = ai->id == "whirling" ? eyes[bestEye] : std::string();
        std::mt19937 rng(o.seed + unsigned(std::hash<std::string>{}(ai->id) % 1000));
        std::vector<double> rs;
        for (int t = 0; t < o.trials; ++t) {
            const auto g = shuffled(fs, a.layout, *outline, rng);
            double m = 0;
            for (const Catalogue& c : cats) m = std::max(m, score(c, g, o.tolerance, nullptr));
            rs.push_back(m);
        }
        if (!rs.empty()) {
            std::sort(rs.begin(), rs.end());
            res.randomMean = std::accumulate(rs.begin(), rs.end(), 0.0) / double(rs.size());
            res.randomP90 = rs[std::min(rs.size() - 1, size_t(std::floor(0.9 * double(rs.size()))))];
            const double spread = std::max(1.0, res.randomP90 - res.randomMean);
            res.verdict = res.score <= res.randomP90 ? "no better than chance" : res.score <= res.randomP90 + spread ? "a little above chance" : "well beyond chance";
        } else {
            res.verdict = "not compared with chance (no trials)";
        }
        // the hits in words
        const Set& set = sets[bestEye];
        const std::string arm = "the " + a.root + " " + lower(ai->name);
        for (Hit& h : res.hits) {
            const std::string where = whereWords(set, h.at);
            if (h.kind == "point")
                h.text = h.what + " is on " + h.element + " of " + arm + ", " + where + " (off by " + fmt(h.error * 100, 2) + "% of the diagonal)";
            else if (h.kind == "edge")
                h.text = h.what + " lies on " + h.element + " of " + arm + " (off by " + fmt(h.error * 100, 2) + "%)";
            else
                h.text = h.what + " lies on the line " + h.element + " of " + arm + " (off by " + fmt(h.error * 100, 2) + "%)";
        }
        res.set = sets[bestEye];
        a.armatures.push_back(std::move(res));
    }
    std::stable_sort(a.armatures.begin(), a.armatures.end(), [](const ArmatureResult& x, const ArmatureResult& y) {
        return x.score - x.randomP90 > y.score - y.randomP90;
    });
    if (a.armatures.size() > 1)
        a.notes.push_back("Read against " + std::to_string(a.armatures.size()) +
                          " armatures: one of them looking a little above chance is what luck gives about once in ten; read the hits only where the verdict is well beyond chance.");
    a.notes.push_back("Symmetry is not asked for: one-sided hits count the same.");
    a.ok = true;
    return a;
}

std::string reportText(const Analysis& a, int maxHits)
{
    if (!a.ok) return "Dynamic symmetry: " + a.why;
    std::ostringstream o;
    o << "Dynamic symmetry (root " << a.root << ", outline " << fmt(a.ratio, 4) << "):\n";
    for (const ArmatureResult& r : a.armatures) {
        o << "  " << r.name << (r.eye.empty() ? "" : " (eye " + r.eye + ")") << ": " << fmt(r.score, 2) << " against random " << fmt(r.randomMean, 2)
          << ", 90% at most " << fmt(r.randomP90, 2) << " -> " << r.verdict << " (" << r.hits.size() << " hits)\n";
    }
    if (!a.armatures.empty()) {
        const ArmatureResult& b = a.armatures.front();
        o << "  Best: " << b.name << " -- " << b.verdict << ".\n";
        int n = 0;
        for (const Hit& h : b.hits) {
            if (++n > maxHits) {
                o << "    ... " << b.hits.size() - size_t(maxHits) << " more\n";
                break;
            }
            o << "    " << h.text << "\n";
        }
    }
    for (const std::string& n : a.notes) o << "  " << n << "\n";
    std::string s = o.str();
    if (!s.empty() && s.back() == '\n') s.pop_back();
    return s;
}

json::Value analysisJson(const Analysis& a)
{
    using J = json::Value;
    J o = J::object();
    o.set("ok", J::boolean(a.ok));
    if (!a.ok) {
        o.set("error", J::string(a.why));
        return o;
    }
    o.set("root", J::string(a.root));
    o.set("ratio", J::number(a.ratio));
    o.set("root_error", J::number(a.rootError));
    J arms = J::array();
    for (const ArmatureResult& r : a.armatures) {
        J x = J::object();
        x.set("armature", J::string(r.armature)), x.set("name", J::string(r.name));
        if (!r.eye.empty()) x.set("eye", J::string(r.eye));
        x.set("score", J::number(r.score)), x.set("random_mean", J::number(r.randomMean)), x.set("random_p90", J::number(r.randomP90));
        x.set("verdict", J::string(r.verdict));
        J hs = J::array();
        for (const Hit& h : r.hits) {
            J y = J::object();
            y.set("what", J::string(h.what)), y.set("kind", J::string(h.kind)), y.set("element", J::string(h.element)), y.set("error", J::number(h.error));
            y.set("text", J::string(h.text));
            hs.push(y);
        }
        x.set("hits", hs);
        arms.push(x);
    }
    o.set("armatures", arms);
    J notes = J::array();
    for (const std::string& n : a.notes) notes.push(J::string(n));
    o.set("notes", notes);
    o.set("text", J::string(reportText(a)));
    return o;
}

DiagramSheet analysisSheet(const Analysis& a, const std::string& title)
{
    const DiagramStyle& st = diagramStyle("lineage");
    DiagramSheet sh;
    sh.style = &st;
    DiagramTile t;
    t.number = "01";
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), op = st.color("op");
    const Rect* outline = nullptr;
    for (const Rect& r : a.layout.rects)
        if (r.kind == "outline") outline = &r;
    if (!a.ok || !outline || a.armatures.empty() || !a.armatures.front().set) {
        sh.width = kSheetW, sh.height = 100;
        return sh;
    }
    const ArmatureResult& best = a.armatures.front();
    const Set& s = *best.set;
    const double padX = outline->w() * 0.04, padY = outline->h() * 0.05;
    const Mapper m = fitTo(outline->x0 - padX, outline->y0 - padY, outline->x1 + padX, outline->y1 + padY);
    sh.scale = m.s;
    // the armature faint, the lines the parts' edges lie on red (a corner merely touching a slanting line is listed, not
    // drawn: drawn, every such touch makes a red web that claims more than it shows)
    std::vector<std::string> red;
    for (const Hit& h : best.hits)
        if (h.kind == "edge" && s.line(h.element)) red.push_back(h.element);
    drawSet(t, st, s, m, red, outline->x0, outline->y0, true);
    // the layout black
    for (const Rect& r : a.layout.rects) {
        if (r.kind == "outline") continue;
        const bool fine = r.kind == "storey" || r.kind == "bay";
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = "line";
        it.rings = {{m(r.x0, r.y0), m(r.x1, r.y0), m(r.x1, r.y1), m(r.x0, r.y1)}};
        it.stroke = true, it.strokeColor = fine ? ink2 : ink, it.width = fine ? 0.45 : 1.0, it.round = true;
        t.items.push_back(it);
    }
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = "line";
        it.rings = {{m(outline->x0, outline->y0), m(outline->x1, outline->y0), m(outline->x1, outline->y1), m(outline->x0, outline->y1)}};
        it.stroke = true, it.strokeColor = ink, it.width = 1.5, it.round = true;
        t.items.push_back(it);
    }
    for (const KeyPoint& p : a.layout.points) {
        t.items.push_back(ring(m(p.x, p.y), 1.8, ink, 0.6, "line", true));
        t.items.push_back(label(p.name, ON_2dPoint(m(p.x, p.y).x - 4, m(p.x, p.y).y + 12), 7.5, ink));
    }
    // the hit points red, numbered
    Labels labels;
    int n = 0;
    std::vector<std::string> lines;
    std::vector<bool> reds;
    lines.push_back(best.name + (best.eye.empty() ? "" : " (eye " + best.eye + ")") + ": score " + fmt(best.score, 2) + ", random layouts of the same parts " +
                    fmt(best.randomMean, 2) + " on average, 90% at most " + fmt(best.randomP90, 2) + "  ->  " + best.verdict);
    reds.push_back(true);
    // one ring a point, its hits' numbers together ("2,3 eye_LR")
    std::vector<std::pair<std::string, std::string>> rings;  // element -> numbers
    for (const Hit& h : best.hits) {
        ++n;
        if (h.kind == "point") {
            auto it = std::find_if(rings.begin(), rings.end(), [&](const auto& r) { return r.first == h.element; });
            if (it == rings.end()) rings.push_back({h.element, std::to_string(n)});
            else it->second += "," + std::to_string(n);
        }
        if (n <= 14) lines.push_back(std::to_string(n) + "  " + h.text), reds.push_back(false);
    }
    for (const auto& [element, numbers] : rings)
        if (const Point* p = s.point(element)) {
            const ON_2dPoint at = m(p->p.x + outline->x0, p->p.y + outline->y0);
            t.items.push_back(ring(at, 3.6, op, 1.0, "mark"));
            const std::string lb = numbers + " " + element;
            t.items.push_back(label(lb, labels.place(ON_2dPoint(at.x + 6, at.y - 5), 5.0 * double(lb.size())), 7.8, op, 500));
        }
    if (best.hits.size() > 14) lines.push_back("... " + std::to_string(best.hits.size() - 14) + " more"), reds.push_back(false);
    for (size_t i = 1; i < a.armatures.size() && i < 6; ++i) {
        const ArmatureResult& r = a.armatures[i];
        lines.push_back("also " + r.name + ": " + fmt(r.score, 2) + " against " + fmt(r.randomMean, 2) + " (90% " + fmt(r.randomP90, 2) + ") -> " + r.verdict);
        reds.push_back(false);
    }
    const double y = kTop + (outline->h() + 2 * padY) * m.s;
    const double end = band(t, st, y, title.empty() ? "DYNAMIC SYMMETRY  动态对称分析" : title,
                            "root " + a.root + " (outline " + fmt(a.ratio, 4) + "); red: the armature's lines and points the design uses; grey: the rest", lines, reds);
    t.w = kSheetW, t.h = end;
    sh.width = kSheetW, sh.height = end;
    sh.tiles.push_back(std::move(t));
    return sh;
}

// ---------------------------------------------------------------- compose

Composition compose(const std::string& root, const std::string& armature, const std::string& at, double width, double height, const std::string& eye)
{
    Composition c;
    if (!(width > 0) || !(height > 0)) return c.why = "the picture has no size", c;
    Spec s;
    s.armature = armature.empty() ? "whirling" : armature;
    s.eye = eye.empty() ? "UR" : eye;
    s.n = 6;
    double fw = width, fh = height;
    if (root.empty() || lower(root) == "auto" || lower(root) == "picture") {
        s.width = width, s.height = height;
    } else {
        const auto r = findRoot(root);
        if (!r) return c.why = "no root \"" + root + "\"", c;
        // the root rectangle, the long side the picture's long side, as large as fits, centred
        const bool land = width >= height;
        if (land) {
            fw = std::min(width, height * r->value), fh = fw / r->value;
        } else {
            fh = std::min(height, width * r->value), fw = fh / r->value;
        }
        s.root = r->id == "custom" ? r->name : r->id;
        s.width = fw, s.portrait = !land;
        s.height = 0;
    }
    std::string why;
    auto set = build(s, "Compose", &why);
    if (!set) return c.why = why, c;
    c.frameW = set->W, c.frameH = set->H, c.frameX = (width - set->W) / 2, c.frameY = (height - set->H) / 2;
    // the point: a name, or u,v fractions
    if (const auto comma = at.find(','); comma != std::string::npos && at.find('&') == std::string::npos) {
        try {
            c.u = std::stod(at.substr(0, comma)), c.v = std::stod(at.substr(comma + 1));
        } catch (...) {
            return c.why = "at: a point's name (eye_UR, centre, x_LL_UR__recip_LR ...) or u,v fractions", c;
        }
        c.point = at;
    } else {
        const Point* p = set->point(at.empty() ? std::string("eye_UR") : at);
        if (!p) return c.why = "no point \"" + at + "\" in the " + armatureName(s.armature) + " on " + set->rootName + " (eye_UR, eye_LL, centre, wc2a, square_R.centre ...)", c;
        c.point = p->name;
        c.u = p->p.x / set->W, c.v = p->p.y / set->H;
    }
    c.px = c.frameX + c.u * c.frameW;
    c.py = c.frameY + (1 - c.v) * c.frameH;
    c.ok = true;
    return c;
}

// ---------------------------------------------------------------- script words

bool specFrom(const json::Value& a, Spec& s, std::string& why)
{
    if (a.get("root")) s.root = a.str("root", s.root);
    if (a.get("armature")) s.armature = a.str("armature", s.armature);
    if (a.get("width")) s.width = a.num("width");
    if (a.get("height")) s.height = a.num("height");
    if (a.get("portrait")) s.portrait = a.flag("portrait");
    if (a.get("increment")) s.increment = int(a.num("increment", 1));
    if (a.get("mad")) s.mad = int(a.num("mad", 4));
    if (a.get("n")) s.n = int(a.num("n", 4));
    if (a.get("eye")) s.eye = a.str("eye", "UR");
    if (a.get("crop")) s.crop = a.str("crop");
    if (const json::Value* p = a.get("pick")) {
        if (p->isString()) s.pick = p->s;
        else if (p->isArray()) {
            s.pick.clear();
            for (const json::Value& x : p->items)
                if (x.isString()) s.pick += (s.pick.empty() ? "" : ",") + x.s;
        }
    }
    if (a.get("show")) s.show = a.str("show", "all");
    if (a.get("grid")) s.grid = a.flag("grid", true);
    Spec probe = s;
    return resolve(probe, why);
}

bool analyzeOptionsFrom(const json::Value& a, AnalyzeOptions& o, std::string& why)
{
    if (const json::Value* v = a.get("armature")) {
        o.armatures.clear();
        if (v->isString()) {
            std::stringstream ss(v->s);
            for (std::string x; std::getline(ss, x, ',');)
                if (!x.empty()) o.armatures.push_back(x);
        } else if (v->isArray())
            for (const json::Value& x : v->items)
                if (x.isString()) o.armatures.push_back(x.s);
        for (const std::string& x : o.armatures)
            if (lower(x) != "all" && lower(x) != "auto" && !findArmature(x)) return why = "no armature \"" + x + "\"", false;
    }
    if (a.get("root")) o.root = a.str("root", "auto");
    if (a.get("increment")) o.increment = int(a.num("increment", 1));
    if (a.get("mad")) o.mad = int(a.num("mad", 4));
    if (a.get("n")) o.n = int(a.num("n", 4));
    if (a.get("eye")) o.eye = a.str("eye");
    if (a.get("point_tolerance")) {
        const double t = a.num("point_tolerance", 0.5);
        if (!(t > 0) || t > 10) return why = "point_tolerance is a percentage of the outline's diagonal, above 0, at most 10", false;
        o.tolerance = t / 100;
    }
    if (a.get("trials")) o.trials = std::clamp(int(a.num("trials", 200)), 0, 2000);
    return true;
}

}  // namespace dn::proportion::dynamic

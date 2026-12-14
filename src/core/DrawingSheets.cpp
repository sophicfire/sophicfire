// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57, card 57C (docs/commands/batch57_plan.md): sheets (core/DrawingSheets.h): paper, border, title block, scale
// bar; drawings at their scale, diagram views fitted, pictures; laid out in rows round the title block.
#include "core/DrawingSheets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>

#include "core/Annotation.h"
#include "core/ArchDrawingsImpl.h"
#include "core/DiagramViews.h"
#include "core/Document.h"
#include "core/Hatch.h"
#include "core/Layouts.h"
#include "core/nodes/ModelContent.h"

namespace dn::drawings {

using namespace detail;

// ---------------------------------------------------------------- the window's hooks

namespace {
PictureReader& readerHook()
{
    static PictureReader r;
    return r;
}
PictureWriter& writerHook()
{
    static PictureWriter w;
    return w;
}
}  // namespace

void setPictureHooks(PictureReader read, PictureWriter write)
{
    readerHook() = std::move(read);
    writerHook() = std::move(write);
}
const PictureReader& pictureReader() { return readerHook(); }
const PictureWriter& pictureWriter() { return writerHook(); }

// ---------------------------------------------------------------- paper

const std::vector<PaperSpec>& papers()
{
    static const std::vector<PaperSpec> p = {{"A0", 1189, 841}, {"A1", 841, 594}, {"A2", 594, 420}, {"A3", 420, 297}, {"A4", 297, 210}};
    return p;
}

const PaperSpec* findPaper(const std::string& name)
{
    const std::string n = lower(name);
    for (const auto& p : papers())
        if (lower(p.name) == n) return &p;
    return nullptr;
}

// ---------------------------------------------------------------- JSON

json::Value sheetJson(const SheetDef& s)
{
    using json::Value;
    Value o = Value::object();
    o.set("name", Value::string(s.name));
    o.set("paper", Value::string(s.paper));
    if (s.portrait) o.set("portrait", Value::boolean(true));
    if (!s.title.empty()) o.set("title", Value::string(s.title));
    if (!s.number.empty()) o.set("number", Value::string(s.number));
    if (!s.date.empty()) o.set("date", Value::string(s.date));
    if (!s.author.empty()) o.set("author", Value::string(s.author));
    Value items = Value::array();
    for (const auto& it : s.items) {
        Value i = Value::object();
        if (!it.view.empty()) i.set("view", Value::string(it.view));
        if (!it.image.empty()) i.set("image", Value::string(it.image));
        if (it.at) i.set("at", Value::array({Value::number(it.at->x), Value::number(it.at->y)}));
        if (it.width > 0) i.set("width", Value::number(it.width));
        if (!it.caption.empty()) i.set("caption", Value::string(it.caption));
        items.push(i);
    }
    o.set("items", items);
    return o;
}

namespace {

bool bad(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

bool parseItem(const json::Value& v, SheetItem& it, std::string* why)
{
    if (v.isString()) {
        it.view = v.s;
        return true;
    }
    if (!v.isObject()) return bad(why, "an item is a view's name or {view | image, at, width, caption}");
    for (const auto& [k, x] : v.fields) {
        if (k == "view" && x.isString()) it.view = x.s;
        else if (k == "image" && x.isString()) it.image = x.s;
        else if (k == "at") {
            if (x.isNull()) it.at.reset();
            else if (x.isArray() && x.items.size() == 2 && x.items[0].isNumber() && x.items[1].isNumber()) it.at = ON_2dPoint(x.items[0].n, x.items[1].n);
            else return bad(why, "an item's at is [x, y] (mm from the paper's lower left)");
        } else if (k == "width" && x.isNumber() && x.n >= 0) it.width = x.n;
        else if (k == "caption" && x.isString()) it.caption = x.s;
        else return bad(why, "item." + k + ": not a key or the wrong kind of value (view, image, at, width, caption)");
    }
    if (it.view.empty() == it.image.empty()) return bad(why, "an item has a view or an image (one of them)");
    return true;
}

}  // namespace

bool parseSheet(const json::Value& v, SheetDef& out, std::string* why)
{
    if (!v.isObject()) return bad(why, "a sheet is an object {name, paper, items, ...}");
    SheetDef r = out;
    for (const auto& [k, x] : v.fields) {
        if (k == "name") {
            if (!x.isString()) return bad(why, "name is text");
            r.name = x.s;
        } else if (k == "paper") {
            if (!x.isString() || !findPaper(x.s)) return bad(why, "paper is A0, A1, A2, A3 or A4");
            r.paper = findPaper(x.s)->name;
        } else if (k == "portrait") {
            if (!x.isBool()) return bad(why, "portrait is true or false");
            r.portrait = x.b;
        } else if (k == "orientation") {
            const std::string s = x.isString() ? lower(x.s) : std::string();
            if (s != "portrait" && s != "landscape") return bad(why, "orientation is landscape or portrait");
            r.portrait = s == "portrait";
        } else if (k == "title" || k == "number" || k == "date" || k == "author") {
            if (!x.isString()) return bad(why, k + " is text");
            (k == "title" ? r.title : k == "number" ? r.number : k == "date" ? r.date : r.author) = x.s;
        } else if (k == "items" || k == "views") {
            if (!x.isArray()) return bad(why, k + " is a list of view names or {view | image, at, width, caption}");
            r.items.clear();
            for (const auto& i : x.items) {
                SheetItem it;
                if (!parseItem(i, it, why)) return false;
                r.items.push_back(it);
            }
        } else if (k == "about") {
        } else {
            return bad(why, k + ": no such key (name, paper, portrait, title, number, date, author, items)");
        }
    }
    out = r;
    return true;
}

std::string describe(const SheetDef& s)
{
    std::string out = s.name + " (" + s.paper + (s.portrait ? " portrait" : "") + ": ";
    for (size_t i = 0; i < s.items.size(); ++i) out += (i ? ", " : "") + (s.items[i].view.empty() ? s.items[i].image : s.items[i].view);
    return out + ")";
}

// ---------------------------------------------------------------- putting things on paper

namespace {

PrintPath path(std::vector<ON_2dPoint> pts, double width, bool closed = false, ON_Color c = ON_Color(0, 0, 0), const std::string& layer = "sheet")
{
    PrintPath p;
    p.layer = layer;
    p.points = std::move(pts);
    p.width = width;
    p.closed = closed;
    p.color = c;
    return p;
}

PrintPath filled(std::vector<ON_2dPoint> pts, ON_Color c, const std::string& layer = "sheet")
{
    PrintPath p;
    p.layer = layer;
    p.points = std::move(pts);
    p.filled = true;
    p.color = c;
    return p;
}

std::vector<ON_2dPoint> rect(double x0, double y0, double x1, double y1)
{
    return {ON_2dPoint(x0, y0), ON_2dPoint(x1, y0), ON_2dPoint(x1, y1), ON_2dPoint(x0, y1)};
}

double textWidth(const std::string& s, double h, bool bold) { return roughTextWidth(s) * h * (bold ? 1.08 : 1.0); }

void words(PrintSheet& page, const std::string& s, ON_2dPoint at, double h, int align = 0, bool bold = false, double angle = 0,
           ON_Color c = ON_Color(0, 0, 0), const std::string& layer = "sheet")
{
    if (s.empty()) return;
    const double w = textWidth(s, h, bold);
    const ON_2dVector dir(std::cos(angle), std::sin(angle));
    if (align == 1) at = at - dir * (w / 2);
    if (align == 2) at = at - dir * w;
    PrintText t;
    t.text = s, t.at = at, t.height = h, t.angle = angle, t.color = c, t.bold = bold, t.layer = layer;
    page.texts.push_back(t);
}

ON_Color blend(const DiagramColor& c, double a)
{
    a = std::clamp(a, 0.0, 1.0);
    auto m = [&](unsigned char v) { return int(std::lround(v * a + 255 * (1 - a))); };
    return ON_Color(m(c.r), m(c.g), m(c.b));
}

// A 51D diagram (y down, its own units) on paper: its lower left at `at`, `s` mm per unit.
void addDiagram(PrintSheet& page, const DiagramSheet& sh, const ON_2dPoint& at, double s)
{
    auto P = [&](const ON_2dPoint& p) { return ON_2dPoint(at.x + p.x * s, at.y + (sh.height - p.y) * s); };
    for (const auto& tile : sh.tiles)
        for (const auto& it : tile.items) {
            if (it.kind == DiagramItem::Kind::Text) {
                const double h = it.size * 0.72 * s;
                std::string text = it.text;
                const ON_2dPoint a = P(it.center);
                words(page, text, a, h, it.anchorEnd ? 2 : 0, it.weight >= 600, 0, blend(it.fillColor, it.opacity * (it.fill ? it.fillOpacity : 1)), "diagram");
                continue;
            }
            std::vector<std::vector<ON_2dPoint>> rings;
            if (it.kind == DiagramItem::Kind::Circle) {
                std::vector<ON_2dPoint> c;
                for (int i = 0; i < 32; ++i) c.push_back(P(it.center + ON_2dVector(it.radius * std::cos(2 * ON_PI * i / 32), it.radius * std::sin(2 * ON_PI * i / 32))));
                rings.push_back(c);
            } else {
                for (const auto& r : it.rings) {
                    std::vector<ON_2dPoint> q;
                    for (const auto& p : r) q.push_back(P(p));
                    rings.push_back(q);
                }
            }
            if (rings.empty()) continue;
            const bool closed = it.kind != DiagramItem::Kind::Polyline;
            if (it.fill && closed) {
                PrintPath f = filled(rings[0], blend(it.fillColor, it.fillOpacity * it.opacity), "diagram");
                for (size_t i = 1; i < rings.size(); ++i) f.holes.push_back(rings[i]);
                page.paths.push_back(f);
            }
            if (it.stroke)
                for (const auto& r : rings) {
                    PrintPath p = path(r, std::max(0.05, it.width * s), closed, blend(it.strokeColor, it.strokeOpacity * it.opacity), "diagram");
                    for (double v : it.dash) p.dash.push_back(v * s);
                    page.paths.push_back(p);
                }
        }
}

std::string today()
{
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[16];
    std::strftime(b, sizeof b, "%Y-%m-%d", &tm);
    return b;
}

struct Frame {
    double left, right, top, bottom, tbW, tbH;
};
Frame frameFor(const std::string& paper)
{
    if (paper == "A4") return {12, 6, 6, 6, 150, 30};
    if (paper == "A3") return {15, 7, 7, 7, 170, 34};
    return {20, 10, 10, 10, 180, 40};
}

// A bar of five equal parts, black and white in turn, `length` metres on paper at 1:n; its lower left at `at`.
void scaleBar(PrintSheet& page, const ON_2dPoint& at, int scale)
{
    static const double steps[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000};
    double L = 1;
    for (double s : steps)
        if (s * 1000.0 / scale <= 90) L = s;
    const double w = L * 1000.0 / scale, h = 1.6;
    for (int i = 0; i < 5; ++i) {
        const double x0 = at.x + w * i / 5, x1 = at.x + w * (i + 1) / 5;
        if (i % 2 == 0) page.paths.push_back(filled(rect(x0, at.y, x1, at.y + h), ON_Color(0, 0, 0)));
    }
    page.paths.push_back(path(rect(at.x, at.y, at.x + w, at.y + h), 0.18, true));
    auto label = [&](double x, double v) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v);
        words(page, b, ON_2dPoint(x, at.y + h + 1.2), 1.8, 1);
    };
    label(at.x, 0), label(at.x + w / 2, L / 2);
    char b[32];
    std::snprintf(b, sizeof b, "%g m", L);
    words(page, b, ON_2dPoint(at.x + w, at.y + h + 1.2), 1.8, 1);
    words(page, "1:" + std::to_string(scale), ON_2dPoint(at.x + w + 3, at.y + 0.1), 2.0, 0);
}

void titleBlock(PrintSheet& page, double x0, double y0, double w, double h, const std::string& project, const std::string& title,
                const std::string& number, const std::string& scale, const std::string& date, const std::string& author,
                const std::string& pageText)
{
    const double x1 = x0 + w, y1 = y0 + h;
    page.paths.push_back(path(rect(x0, y0, x1, y1), 0.5, true));
    const double r1 = y1 - 0.3 * h, r2 = y0 + 0.36 * h;
    page.paths.push_back(path({ON_2dPoint(x0, r1), ON_2dPoint(x1, r1)}, 0.18));
    page.paths.push_back(path({ON_2dPoint(x0, r2), ON_2dPoint(x1, r2)}, 0.18));
    const ON_Color grey(110, 110, 110);
    const double lab = std::max(1.4, h * 0.042), pad = 2;
    words(page, "PROJECT  项目", ON_2dPoint(x0 + pad, y1 - pad - lab), lab, 0, false, 0, grey);
    words(page, project, ON_2dPoint(x0 + pad, r1 + 0.18 * (y1 - r1)), std::min(3.2, 0.3 * (y1 - r1)), 0, true);
    words(page, "SHEET  图名", ON_2dPoint(x0 + pad, r1 - pad - lab), lab, 0, false, 0, grey);
    words(page, title, ON_2dPoint(x0 + pad, r2 + 0.2 * (r1 - r2)), std::min(4.2, 0.3 * (r1 - r2)), 0, true);
    const char* labels[] = {"NO.  图号", "SCALE  比例", "DATE  日期", "DRAWN  设计", "PAGE  页"};
    const std::string values[] = {number, scale, date, author, pageText};
    const double cw[] = {0.22, 0.2, 0.22, 0.2, 0.16};
    double x = x0;
    for (int i = 0; i < 5; ++i) {
        const double ww = w * cw[i];
        if (i) page.paths.push_back(path({ON_2dPoint(x, y0), ON_2dPoint(x, r2)}, 0.18));
        words(page, labels[i], ON_2dPoint(x + 1.5, r2 - 1.5 - lab), lab, 0, false, 0, grey);
        words(page, values[i], ON_2dPoint(x + 1.5, y0 + 0.22 * (r2 - y0)), std::min(2.8, 0.26 * (r2 - y0)), 0, i == 0);
        x += ww;
    }
}

}  // namespace

void addDrawing(PrintSheet& page, const Drawing& d, const ON_2dPoint& at)
{
    if (!d.box.IsValid()) return;
    const double k = d.unitsPerMm;
    auto P = [&](const ON_2dPoint& p) { return ON_2dPoint(at.x + (p.x - d.box.m_min.x) / k, at.y + (p.y - d.box.m_min.y) / k); };
    for (const Fill& f : d.fills) {
        if (f.rings.empty()) continue;
        std::vector<ON_2dPoint> outer;
        for (const auto& p : f.rings[0]) outer.push_back(P(p));
        PrintPath pp = filled(outer, f.color, f.what);
        for (size_t i = 1; i < f.rings.size(); ++i) {
            std::vector<ON_2dPoint> h;
            for (const auto& p : f.rings[i]) h.push_back(P(p));
            pp.holes.push_back(h);
        }
        page.paths.push_back(pp);
    }
    for (const Line& l : d.lines) {
        std::vector<ON_2dPoint> pts;
        for (const auto& p : l.pts) pts.push_back(P(p));
        const PenStyle& s = penStyle(l.pen);
        PrintPath p = path(pts, s.width, l.closed, s.color, s.name);
        p.dash = s.dash;
        page.paths.push_back(p);
    }
    for (const Label& t : d.labels) words(page, t.text, P(t.at), t.height, t.align, t.bold, t.angle, ON_Color(0, 0, 0), "text-" + t.what);
}

RenderedSheet renderSheet(const Document& doc, const Set& set, const SheetDef& sheet, const SheetSources& src, int index, int count)
{
    const auto t0 = std::chrono::steady_clock::now();
    RenderedSheet r;
    const PaperSpec* paper = findPaper(sheet.paper);
    if (!paper) paper = findPaper("A1");
    const double W = sheet.portrait ? paper->height : paper->width, H = sheet.portrait ? paper->width : paper->height;
    PrintSheet& page = r.page;
    page.name = sheet.name, page.width = W, page.height = H;
    const Frame f = frameFor(paper->name);
    page.paths.push_back(path(rect(f.left, f.bottom, W - f.right, H - f.top), 0.7, true));
    const double tbX = W - f.right - f.tbW, tbY = f.bottom;
    // The room for drawings: inside the border, 8 mm in; the title block's corner (and the scale bar over it) kept clear.
    const double gap = 12, ax0 = f.left + 8, ax1 = W - f.right - 8, ay0 = f.bottom + 8, ay1 = H - f.top - 8;
    const double clearTop = tbY + f.tbH + 14, clearLeft = tbX - 8;

    struct Planned {
        const SheetItem* item;
        std::string kind;
        Drawing drawing;
        DiagramSheet diagram;
        double s = 1;
        PrintImage image;
        double w = 0, h = 0;
        double secs = 0;
    };
    std::vector<Planned> plan;
    const auto dset = dviews::read(doc);
    int number = 0;
    std::map<int, int> scales;
    for (const SheetItem& it : sheet.items) {
        Planned p;
        p.item = &it;
        const auto ti = std::chrono::steady_clock::now();
        if (!it.view.empty()) {
            const int vi = set.findView(it.view);
            if (vi >= 0) {
                View v = set.views[size_t(vi)];
                if (v.number == 0) v.number = ++number;
                p.drawing = draw(doc, v, &set.views);
                if (!p.drawing.ok) {
                    r.notes.push_back(v.name + ": " + (p.drawing.notes.empty() ? std::string("draws nothing") : p.drawing.notes.front()));
                    continue;
                }
                p.kind = kindName(v.kind);
                p.w = p.drawing.paperWidth(), p.h = p.drawing.paperHeight();
                scales[v.scale]++;
            } else if (const int di = dset.findView(it.view); di >= 0) {
                auto dr = dviews::draw(doc, dset.views[size_t(di)]);
                if (dr.sheet.width <= 0 || dr.sheet.height <= 0) {
                    r.notes.push_back(it.view + ": the diagram draws nothing");
                    continue;
                }
                p.kind = "diagram";
                p.diagram = std::move(dr.sheet);
                p.w = it.width > 0 ? it.width : 0.25 * W;
                p.s = p.w / p.diagram.width;
                p.h = p.diagram.height * p.s;
            } else if (const int si = dset.findSheet(it.view); si >= 0) {
                auto dr = dviews::drawSheet(doc, dset, dset.sheets[size_t(si)]);
                if (dr.sheet.width <= 0) {
                    r.notes.push_back(it.view + ": the diagram sheet draws nothing");
                    continue;
                }
                p.kind = "diagram";
                p.diagram = std::move(dr.sheet);
                p.w = it.width > 0 ? it.width : 0.4 * W;
                p.s = p.w / p.diagram.width;
                p.h = p.diagram.height * p.s;
            } else {
                r.notes.push_back(it.view + ": there is no drawing or diagram view of that name");
                continue;
            }
        } else {
            int iw = 0, ih = 0;
            std::vector<std::uint8_t> rgb;
            const PictureReader& read = src.image ? src.image : pictureReader();
            if (!read || !read(it.image, iw, ih, rgb) || iw <= 0 || ih <= 0) {
                r.notes.push_back(it.image + ": the picture cannot be read");
                continue;
            }
            p.kind = "image";
            p.w = it.width > 0 ? it.width : 0.25 * W;
            p.h = p.w * ih / iw;
            p.image.width = iw, p.image.height = ih, p.image.rgb = std::move(rgb);
        }
        p.secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - ti).count();
        plan.push_back(std::move(p));
    }
    // Rows from the top left; a row whose foot reaches down beside the title block ends before it.
    // Each drawing goes into the first row with room for it (only the last row may grow taller), else a new row below.
    struct Row { double top, h, x; };
    std::vector<Row> rows;
    auto limit = [&](double bottom) { return bottom < clearTop ? clearLeft : ax1; };
    for (Planned& p : plan) {
        const double captionH = (p.kind == "image" || (p.kind == "diagram" && !p.item->caption.empty())) ? 7 : 0;
        const double w = p.w, h = p.h + captionH;
        ON_2dPoint at;
        if (p.item->at) {
            at = *p.item->at;
        } else {
            Row* in = nullptr;
            for (size_t i = 0; i < rows.size() && !in; ++i) {
                Row& row = rows[i];
                const bool last = i + 1 == rows.size();
                if (h > row.h && !(last && row.top - h >= ay0)) continue;
                if (row.x + w <= limit(row.top - std::max(row.h, h))) in = &row;
            }
            if (!in) {
                const double top = rows.empty() ? ay1 : rows.back().top - rows.back().h - gap;
                if (ax0 + w <= limit(top - h) && top - h >= ay0) rows.push_back({top, 0, ax0}), in = &rows.back();
            }
            if (!in) {
                const double top = rows.empty() ? ay1 : rows.back().top - rows.back().h - gap;
                char b[300];
                std::snprintf(b, sizeof b, "%s needs %.0f x %.0f mm; the room left on %s %s is %.0f x %.0f mm: try a smaller scale, a larger paper or another sheet",
                              p.item->view.empty() ? p.item->image.c_str() : p.item->view.c_str(), w, h, paper->name.c_str(),
                              sheet.portrait ? "portrait" : "landscape", std::max(0.0, limit(top - h) - ax0), std::max(0.0, top - ay0));
                r.notes.push_back(b);
                continue;
            }
            at = ON_2dPoint(in->x, in->top - h + captionH);
            in->x += w + gap, in->h = std::max(in->h, h);
        }
        PlacedItem placed;
        placed.name = p.item->view.empty() ? p.item->image : p.item->view;
        placed.kind = p.kind;
        placed.rect = ON_BoundingBox(ON_3dPoint(at.x, at.y - captionH, 0), ON_3dPoint(at.x + p.w, at.y + p.h, 0));
        placed.seconds = p.secs;
        if (p.kind == "diagram") {
            addDiagram(page, p.diagram, at, p.s);
            if (!p.item->caption.empty()) words(page, p.item->caption, ON_2dPoint(at.x, at.y - 5), 3.0, 0, true);
        } else if (p.kind == "image") {
            p.image.rect = ON_BoundingBox(ON_3dPoint(at.x, at.y, 0), ON_3dPoint(at.x + p.w, at.y + p.h, 0));
            page.images.push_back(std::move(p.image));
            page.paths.push_back(path(rect(at.x, at.y, at.x + p.w, at.y + p.h), 0.18, true));
            words(page, p.item->caption.empty() ? std::string() : p.item->caption, ON_2dPoint(at.x, at.y - 5), 3.0, 0, true);
        } else {
            addDrawing(page, p.drawing, at);
            placed.scale = p.drawing.view.scale;
        }
        r.placed.push_back(placed);
    }
    // The scale: the drawings' one, or "as shown" when they differ; a bar for the commonest.
    int main = 0, most = 0;
    for (const auto& [s, n] : scales)
        if (n > most) most = n, main = s;
    r.scaleText = scales.empty() ? std::string("-") : scales.size() == 1 ? "1:" + std::to_string(main) : std::string("as shown");
    if (main > 0) scaleBar(page, ON_2dPoint(tbX + 2, tbY + f.tbH + 5), main);
    const std::string sheetNumber = sheet.number.empty() ? fmt("A-%.0f", 101.0 + index) : sheet.number;
    titleBlock(page, tbX, tbY, f.tbW, f.tbH, set.project.empty() ? std::string("Project") : set.project,
               sheet.title.empty() ? sheet.name : sheet.title, sheetNumber, r.scaleText, sheet.date.empty() ? today() : sheet.date,
               sheet.author.empty() ? std::string("Sophicfire") : sheet.author, std::to_string(index + 1) + " / " + std::to_string(std::max(count, index + 1)));
    r.ok = !r.placed.empty();
    if (!r.ok && r.notes.empty()) r.notes.push_back("the sheet places nothing");
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

std::vector<RenderedSheet> renderSheets(const Document& doc, const Set& set, const std::vector<std::string>& names, const SheetSources& src)
{
    std::vector<const SheetDef*> list;
    if (names.empty())
        for (const auto& s : set.sheets) list.push_back(&s);
    else
        for (const auto& n : names)
            if (const int i = set.findSheet(n); i >= 0) list.push_back(&set.sheets[size_t(i)]);
    std::vector<RenderedSheet> out;
    // Page numbers count the sheets of the whole set, in its order.
    for (const SheetDef* s : list) {
        int index = 0;
        for (size_t i = 0; i < set.sheets.size(); ++i)
            if (&set.sheets[i] == s) index = int(i);
        out.push_back(renderSheet(doc, set, *s, src, index, int(set.sheets.size())));
    }
    return out;
}

// ---------------------------------------------------------------- onto a page layout

ON_UUID toLayout(Document& doc, const RenderedSheet& r, const std::string& name, int* objects)
{
    ON_UUID pageId = ON_nil_uuid;
    for (const Page& p : doc.pages())
        if (lower(p.name) == lower(name)) pageId = p.id;
    if (ON_UuidIsNil(pageId)) {
        Page p;
        p.name = name, p.width = r.page.width, p.height = r.page.height;
        pageId = addPage(doc, p);
    } else {
        auto list = doc.pages();
        for (Page& p : list)
            if (p.id == pageId) p.width = r.page.width, p.height = r.page.height;
        doc.setPages(list);
    }
    const std::string tagValue = "sheet:" + name;
    std::vector<ObjectId> old;
    for (const Object& o : doc.objects())
        if (o.space == pageId && userText(o, kPlacedKey) == tagValue) old.push_back(o.id);
    for (ObjectId id : old) doc.remove(id);
    const int layer = nodes::model::ensureLayer(doc, "Sheets::" + name);
    int n = 0;
    auto put = [&](ObjectId id, const ON_Color& c) {
        if (!id) return;
        doc.setObjectSpace(id, pageId);
        doc.setObjectColor(id, c);
        doc.setObjectUserStrings(id, {{kPlacedKey, tagValue}});
        ++n;
    };
    for (const PrintPath& p : r.page.paths) {
        if (p.points.size() < 2) continue;
        if (p.filled) {
            std::vector<std::unique_ptr<ON_Curve>> rings;
            std::vector<const ON_Curve*> list;
            auto ring = [&](const std::vector<ON_2dPoint>& pts) {
                ON_Polyline pl;
                for (const auto& q : pts) pl.Append(ON_3dPoint(q.x, q.y, 0));
                if (pl.Count() < 3) return;
                pl.Append(pl[0]);
                rings.push_back(std::make_unique<ON_PolylineCurve>(pl));
                list.push_back(rings.back().get());
            };
            ring(p.points);
            for (const auto& h : p.holes) ring(h);
            for (auto& h : makeHatches(list, ON_xy_plane, 0, 0, 1, 1e-6)) put(doc.add(*h, layer), p.color);
            continue;
        }
        ON_Polyline pl;
        for (const auto& q : p.points) pl.Append(ON_3dPoint(q.x, q.y, 0));
        if (p.closed && pl.Count() > 2) pl.Append(pl[0]);
        const ON_PolylineCurve c(pl);
        const ObjectId id = doc.add(c, layer);
        if (id) doc.setObjectPrintWidth(id, p.width);
        put(id, p.color);
    }
    for (const PrintText& t : r.page.texts) {
        const ON_3dVector a(std::cos(t.angle), std::sin(t.angle), 0), b(-std::sin(t.angle), std::cos(t.angle), 0);
        auto text = makeText(t.text, ON_Plane(ON_3dPoint(t.at.x, t.at.y, 0), a, b), t.height);
        if (text) put(doc.add(*text, layer), t.color);
    }
    if (objects) *objects = n;
    return pageId;
}

}  // namespace dn::drawings

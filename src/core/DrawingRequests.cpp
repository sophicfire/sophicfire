// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57, card 57E (docs/commands/batch57_plan.md, "57E MCP"): the drawings tool's work, in the core so it is tested
// without a window: list, create, change, delete, draw, export and make_set on the drawings and sheets kept in the file.
// The window (src/MainWindowDrawings.cpp) turns MCP's JSON into a call here and gives the pictures (PNG) back.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/DiagramViews.h"
#include "core/Document.h"
#include "core/DrawingSheets.h"

namespace dn::drawings {

namespace {

std::string lowerText(std::string s)
{
    for (auto& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}
std::string fmt(const char* f, double a, double b = 0, double c = 0)
{
    char buf[160];
    std::snprintf(buf, sizeof buf, f, a, b, c);
    return buf;
}
const json::Value* field(const json::Value& v, const char* k) { return v.get(k); }
std::string str(const json::Value& v, const char* k, const std::string& d = {})
{
    const auto* f = field(v, k);
    return f && f->isString() ? f->s : d;
}
double numOr(const json::Value& v, const char* k, double d)
{
    const auto* f = field(v, k);
    return f && f->isNumber() ? f->n : d;
}
bool boolOr(const json::Value& v, const char* k, bool d)
{
    const auto* f = field(v, k);
    return f && f->isBool() ? f->b : d;
}

std::string drawingText(const Drawing& d)
{
    std::string s = describe(d.view);
    s += fmt(": %.0f x %.0f mm on paper", d.paperWidth(), d.paperHeight());
    s += ", " + std::to_string(d.cutObjects) + " cut, " + std::to_string(d.seenObjects) + " seen";
    s += ", " + std::to_string(d.lines.size()) + " lines, " + std::to_string(d.fills.size()) + " fills, " + std::to_string(d.labels.size()) + " labels";
    s += fmt(", %.2f s", d.seconds);
    for (const auto& n : d.numbers) s += "\n    " + n;
    for (const auto& n : d.notes) s += "\n    note: " + n;
    return s;
}

std::string sheetText(const RenderedSheet& r)
{
    std::string s = r.page.name + fmt(": %.0f x %.0f mm, ", r.page.width, r.page.height) + std::to_string(r.placed.size()) + " placed, scale " +
                    r.scaleText + fmt(", %.2f s", r.seconds);
    for (const auto& p : r.placed) {
        s += "\n    " + p.name + " (" + p.kind + (p.scale ? ", 1:" + std::to_string(p.scale) : std::string()) + ")" +
             fmt(" at %.0f,%.0f mm, %.0f", p.rect.m_min.x, p.rect.m_min.y, p.rect.m_max.x - p.rect.m_min.x) +
             fmt(" x %.0f mm", p.rect.m_max.y - p.rect.m_min.y);
    }
    for (const auto& n : r.notes) s += "\n    note: " + n;
    return s;
}

std::string listText(const Document& doc, const Set& set)
{
    std::string s;
    if (!set.project.empty()) s += "project: " + set.project + "\n";
    const auto lv = levels(doc);
    s += "levels:";
    if (lv.empty()) s += " none (plans take the lowest floor; give z)";
    for (const auto& l : lv) s += " " + l.name + fmt(" (%.0f)", l.z);
    s += "\ndrawings: " + std::to_string(set.views.size());
    for (const auto& v : set.views) s += "\n  " + describe(v);
    s += "\nsheets: " + std::to_string(set.sheets.size());
    for (const auto& sh : set.sheets) s += "\n  " + describe(sh);
    const auto dset = dviews::read(doc);
    if (!dset.views.empty()) {
        s += "\ndiagram views (51D, for sheets):";
        for (const auto& v : dset.views) s += " " + v.name + " (" + dviews::kindName(v.kind) + ");";
    }
    return s;
}

// The page of one drawing alone (its picture): the drawing on paper its size and a margin.
PrintSheet drawingPage(const Drawing& d)
{
    PrintSheet p;
    p.name = d.view.name;
    p.width = d.paperWidth() + 20, p.height = d.paperHeight() + 20;
    addDrawing(p, d, ON_2dPoint(10, 10));
    return p;
}

}  // namespace

// ---------------------------------------------------------------- make_set

MadeSet makeSet(Document& doc, const MakeSetOptions& o)
{
    const auto t0 = std::chrono::steady_clock::now();
    MadeSet made;
    Set set = read(doc);
    if (!o.project.empty()) set.project = o.project;
    // The floors: every level (or those asked), each with something cut.
    std::vector<View> plans, cuts;
    const auto lv = levels(doc);
    std::vector<std::string> floors;
    if (o.levels.empty() || (o.levels.size() == 1 && lowerText(o.levels[0]) == "all")) {
        for (size_t i = 0; i < lv.size(); ++i) floors.push_back(std::to_string(i + 1) + "F");  // 1F, 2F ...: short names, read as levels from the bottom
        if (floors.empty()) floors.push_back("");
    } else {
        floors = o.levels;
    }
    auto keep = [&](View v, std::vector<View>& into) {
        v.scale = o.scale > 0 ? o.scale : 100;
        v.annotate = o.annotate;
        into.push_back(v);
    };
    for (const auto& f : floors) {
        View v;
        v.kind = Kind::Plan;
        v.level = f;
        v.name = (f.empty() ? std::string("Ground") : f) + " Plan";
        // A floor with nothing cut (a roof level) is left out.
        Drawing d = draw(doc, v);
        if (!d.ok || d.cutObjects == 0) {
            made.notes.push_back(v.name + ": nothing cut at " + (f.empty() ? std::string("the lowest floor") : f) + ", left out");
            continue;
        }
        keep(v, plans);
    }
    const char* letters = "ABCDEFGH";
    for (int i = 0; i < std::clamp(o.sections, 0, 4); ++i) {
        View v;
        v.kind = Kind::Section;
        v.name = std::string("Section ") + letters[i];
        // Across first (the cut along y, looking east... the shorter side), then along.
        v.axis = i % 2 == 0 ? "x" : "y";
        keep(v, cuts);
    }
    for (const auto& f : o.elevations) {
        View v;
        v.kind = Kind::Elevation;
        v.facing = lowerText(f);
        std::string n = v.facing;
        if (!n.empty()) n[0] = char(std::toupper((unsigned char)n[0]));
        v.name = n + " Elevation";
        keep(v, cuts);
    }
    // Into the set: views of the same names replaced (or given free names).
    auto put = [&](View v) {
        const int at = set.findView(v.name);
        if (at >= 0 && o.replace) set.views[size_t(at)] = v;
        else {
            if (at >= 0) v.name = freeName(set, v.name);
            set.views.push_back(v);
        }
        made.views.push_back(v.name);
        return v.name;
    };
    std::vector<std::string> sheet1, sheet2;
    for (auto& v : plans) sheet1.push_back(put(v));
    for (auto& v : cuts) sheet2.push_back(put(v));
    // The axon: a 51D diagram view.
    if (o.axon) {
        auto dset = dviews::read(doc);
        dviews::View a;
        a.kind = dviews::Kind::Axon;
        a.name = "Axon";
        const int at = dset.findView(a.name);
        if (at < 0) dset.views.push_back(a);
        else if (o.replace) dset.views[size_t(at)].kind = dviews::Kind::Axon;
        dviews::store(doc, dset, "Drawings make_set");
        made.diagrams.push_back(a.name);
        sheet1.push_back(a.name);
    }
    // The sheets: plans (and the axon), then sections and elevations; a drawing set too big for one sheet spills onto
    // the next of its kind.
    auto addSheet = [&](const std::string& number, const std::string& title, const std::vector<std::string>& names) {
        if (names.empty()) return;
        SheetDef s;
        s.name = number;
        s.number = number;
        s.title = title;
        s.paper = o.paper;
        for (const auto& n : names) {
            SheetItem it;
            it.view = n;
            s.items.push_back(it);
        }
        const int at = set.findSheet(s.name);
        if (at >= 0) set.sheets[size_t(at)] = s;
        else set.sheets.push_back(s);
        made.sheets.push_back(s.name);
    };
    addSheet("A-101", "Plans", sheet1);
    addSheet("A-201", "Sections and elevations", sheet2);
    // The scale: the largest (1:n with the smallest n) at which each sheet places everything.
    if (o.scale <= 0) {
        static const int scales[] = {50, 100, 200, 250, 500, 1000};
        for (const auto& sn : made.sheets) {
            const int si = set.findSheet(sn);
            int chosen = 0;
            for (int sc : scales) {
                for (const auto& it : set.sheets[size_t(si)].items)
                    if (const int vi = set.findView(it.view); vi >= 0) set.views[size_t(vi)].scale = sc;
                const auto r = renderSheet(doc, set, set.sheets[size_t(si)]);
                if (r.placed.size() == set.sheets[size_t(si)].items.size()) {
                    chosen = sc;
                    break;
                }
            }
            if (!chosen) made.notes.push_back(sn + ": does not fit even at 1:1000; try a larger paper");
        }
    }
    store(doc, set, "Drawings make_set");
    made.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return made;
}

// ---------------------------------------------------------------- requests

Reply request(Document& doc, const json::Value& req, const RequestHooks& hooks)
{
    Reply out;
    auto fail = [&](const std::string& why) {
        out.ok = false;
        out.error = "drawings: " + why;
        return out;
    };
    const std::string op = str(req, "op", "list");
    const std::string step = hooks.ai ? "[AI] drawings " + op : "drawings " + op;
    Set set = read(doc);
    std::string why;
    if (op == "list") {
        out.ok = true;
        out.text = listText(doc, set);
        return out;
    }
    if (op == "create" || op == "change") {
        const json::Value* dv = field(req, "drawing");
        const json::Value* sv = field(req, "sheet");
        const std::string name = str(req, "name");
        if (const auto* p = field(req, "project"); p && p->isString()) set.project = p->s;
        std::string said;
        if (dv && dv->isObject()) {
            View v;
            int at = -1;
            if (op == "change") {
                at = set.findView(name.empty() ? str(*dv, "name") : name);
                if (at < 0) return fail("there is no drawing " + name + " (op=list)");
                v = set.views[size_t(at)];
            }
            if (!parseView(*dv, v, &why)) return fail(why);
            if (op == "create") {
                if (v.name.empty())
                    v.name = freeName(set, v.kind == Kind::Plan ? (v.level.empty() ? std::string("Ground") : v.level) + " Plan"
                                           : v.kind == Kind::Section ? std::string("Section")
                                                                     : v.facing + " elevation");
                else if (set.findView(v.name) >= 0 || set.findSheet(v.name) >= 0)
                    return fail(v.name + " is taken (op=change changes it)");
                set.views.push_back(v);
            } else {
                if (lowerText(v.name) != lowerText(set.views[size_t(at)].name) && set.findView(v.name) >= 0) return fail(v.name + " is taken");
                // Renamed: the sheets follow.
                for (auto& s : set.sheets)
                    for (auto& it : s.items)
                        if (lowerText(it.view) == lowerText(set.views[size_t(at)].name)) it.view = v.name;
                set.views[size_t(at)] = v;
            }
            const Drawing d = draw(doc, v, &set.views);
            said = (op == "create" ? "created " : "changed ") + drawingText(d);
        } else if (sv && sv->isObject()) {
            SheetDef s;
            int at = -1;
            if (op == "change") {
                at = set.findSheet(name.empty() ? str(*sv, "name") : name);
                if (at < 0) return fail("there is no sheet " + name + " (op=list)");
                s = set.sheets[size_t(at)];
            }
            if (!parseSheet(*sv, s, &why)) return fail(why);
            if (!findPaper(s.paper)) return fail("paper is A0, A1, A2, A3 or A4");
            s.paper = findPaper(s.paper)->name;
            if (op == "create") {
                if (s.name.empty()) s.name = freeName(set, "Sheet");
                else if (set.findSheet(s.name) >= 0 || set.findView(s.name) >= 0)
                    return fail(s.name + " is taken (op=change changes it)");
                set.sheets.push_back(s);
            } else {
                set.sheets[size_t(at)] = s;
            }
            const auto r = renderSheets(doc, set, {s.name});
            said = (op == "create" ? "created " : "changed ") + (r.empty() ? s.name : sheetText(r.front()));
        } else if (op == "change" && field(req, "project")) {
            said = "project: " + set.project;
        } else {
            return fail("give drawing={...} or sheet={...}");
        }
        store(doc, set, step);
        out.ok = true;
        out.text = said;
        return out;
    }
    if (op == "delete") {
        const std::string name = str(req, "name");
        if (const int vi = set.findView(name); vi >= 0) {
            set.views.erase(set.views.begin() + vi);
            int dropped = 0;
            for (auto& s : set.sheets) {
                const size_t before = s.items.size();
                s.items.erase(std::remove_if(s.items.begin(), s.items.end(), [&](const SheetItem& it) { return lowerText(it.view) == lowerText(name); }),
                              s.items.end());
                dropped += int(before - s.items.size());
            }
            store(doc, set, step);
            out.ok = true;
            out.text = "deleted the drawing " + name + (dropped ? " (taken off " + std::to_string(dropped) + " sheet(s))" : std::string());
            return out;
        }
        if (const int si = set.findSheet(name); si >= 0) {
            set.sheets.erase(set.sheets.begin() + si);
            store(doc, set, step);
            out.ok = true;
            out.text = "deleted the sheet " + name;
            return out;
        }
        return fail("there is no drawing or sheet " + name + " (op=list)");
    }
    if (op == "draw") {
        const std::string name = str(req, "name");
        if (const int vi = set.findView(name); vi >= 0) {
            const Drawing d = draw(doc, set.views[size_t(vi)], &set.views);
            out.text = drawingText(d);
            if (boolOr(req, "place", false) && d.ok) {
                const auto ids = place(doc, d, defaultPlace(doc, d));
                out.text += "\nplaced in the model: " + std::to_string(ids.size()) + " objects on Drawings::" + d.view.name;
            }
            if (boolOr(req, "image", false) && d.ok) out.picture = drawingPage(d);
            out.ok = true;
            return out;
        }
        if (const int si = set.findSheet(name); si >= 0) {
            const auto r = renderSheets(doc, set, {set.sheets[size_t(si)].name});
            out.text = sheetText(r.front());
            if (boolOr(req, "layout", false)) {
                int n = 0;
                toLayout(doc, r.front(), set.sheets[size_t(si)].name, &n);
                out.text += "\non the page layout " + set.sheets[size_t(si)].name + ": " + std::to_string(n) + " objects";
            }
            if (boolOr(req, "image", false)) out.picture = r.front().page;
            out.ok = true;
            return out;
        }
        return fail("there is no drawing or sheet " + name + " (op=list)");
    }
    if (op == "make_set") {
        MakeSetOptions o;
        if (const auto* l = field(req, "levels"); l && l->isString() && lowerText(l->s) != "all") o.levels.push_back(l->s);
        if (const auto* l = field(req, "levels"); l && l->isArray())
            for (const auto& e : l->items) {
                if (e.isString()) o.levels.push_back(e.s);
                else if (e.isNumber()) o.levels.push_back(std::to_string(int(e.n)));
            }
        o.sections = int(numOr(req, "sections", 2));
        if (const auto* e = field(req, "elevations"); e && e->isArray()) {
            o.elevations.clear();
            for (const auto& x : e->items)
                if (x.isString()) o.elevations.push_back(x.s);
        }
        o.axon = boolOr(req, "axon", true);
        o.paper = str(req, "paper", "A1");
        if (!findPaper(o.paper)) return fail("paper is A0, A1, A2, A3 or A4");
        o.paper = findPaper(o.paper)->name;
        o.scale = int(numOr(req, "scale", 0));
        o.replace = boolOr(req, "replace", true);
        o.project = str(req, "project");
        if (const auto* a = field(req, "annotate"); a && a->isObject()) {
            View tmp;
            json::Value w = json::Value::object();
            w.set("annotate", *a);
            if (!parseView(w, tmp, &why)) return fail(why);
            o.annotate = tmp.annotate;
        }
        const MadeSet m = makeSet(doc, o);
        set = read(doc);
        out.text = fmt("make_set: %.0f drawings, %.0f diagram views, %.0f sheets", double(m.views.size()), double(m.diagrams.size()), double(m.sheets.size())) +
                   fmt(" in %.2f s", m.seconds);
        for (const auto& n : m.notes) out.text += "\nnote: " + n;
        const auto rs = renderSheets(doc, set, m.sheets);
        for (const auto& r : rs) out.text += "\n" + sheetText(r);
        const std::string path = str(req, "path");
        if (!path.empty()) {
            const auto t0 = std::chrono::steady_clock::now();
            std::vector<std::string> written;
            if (!writeSheets(rs, path, &written, &why, int(numOr(req, "dpi", 100)))) return fail(why);
            out.text += "\nwritten:";
            for (const auto& w : written) out.text += " " + w;
            out.text += fmt(" (%.2f s)", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            out.written = written;
        }
        if (boolOr(req, "image", false) && !rs.empty()) out.picture = rs.front().page;
        out.ok = true;
        return out;
    }
    if (op == "export") {
        std::vector<std::string> names;
        if (const auto* s = field(req, "sheets"); s && s->isArray())
            for (const auto& e : s->items)
                if (e.isString()) {
                    if (set.findSheet(e.s) < 0) return fail("there is no sheet " + e.s + " (op=list)");
                    names.push_back(e.s);
                }
        if (set.sheets.empty()) return fail("no sheets yet (op=make_set, or op=create sheet={...})");
        const auto t0 = std::chrono::steady_clock::now();
        const auto rs = renderSheets(doc, set, names);
        const double drawn = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::vector<std::string> written;
        const std::string path = str(req, "path");
        if (!writeSheets(rs, path, &written, &why, int(numOr(req, "dpi", 100)))) return fail(why);
        const double all = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        out.text = fmt("exported %.0f sheet(s): drawn in %.2f s, written in %.2f s", double(rs.size()), drawn, all - drawn);
        for (const auto& r : rs) out.text += "\n" + sheetText(r);
        out.text += "\nwritten:";
        for (const auto& w : written) out.text += " " + w;
        out.written = written;
        if (boolOr(req, "image", false) && !rs.empty()) out.picture = rs.front().page;
        out.ok = true;
        return out;
    }
    return fail("op is list, create, change, delete, draw, export or make_set");
}

}  // namespace dn::drawings

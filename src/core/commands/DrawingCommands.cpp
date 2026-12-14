// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57 (docs/commands/batch57_plan.md): the drawing commands.
//   DrawingView New=Plan Level=1F Scale=100 Name="1F Plan"     a plan cut 1.2 m above the first floor (Cut= metres)
//   DrawingView New=Section Axis=x At=12000                     a section along x (or the selected line: it looks left)
//   DrawingView New=Elevation Facing=south                      the south elevation
//   DrawingView List | Delete=<name> | Place=<name>             list; delete; lay it flat in the model beside everything
// Drawings are kept as how they are made (core/ArchDrawings.h) and drawn again from the model each time.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/ArchDrawings.h"
#include "core/DrawingSheets.h"
#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

namespace dw = dn::drawings;

std::string lowerText(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }

// A command of Name=Value options that runs on Enter.
class OptionCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string&) override
    {
        Prompt p = prompt();
        (void)ctx;  // Enter runs it: a value with spaces (Name="Ground floor") is typed after the options given with the name
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) {
            if (m_waiting) {
                const std::string n = *m_waiting;
                m_waiting.reset();
                m_values[n] = in.text;
                return cont(prompt());
            }
            const size_t eq = in.text.find('=');
            const std::string n = eq == std::string::npos ? in.text : in.text.substr(0, eq);
            const std::string key = known(n);
            if (key.empty()) return cont(prompt(), tr("%1: unknown input \"%2\" (options are Name=Value).", name(), in.text));
            if (eq != std::string::npos) {
                m_values[key] = in.text.substr(eq + 1);
                return cont(prompt());
            }
            if (flagLike(key)) {
                m_values[key] = "Yes";
                return cont(prompt());
            }
            m_waiting = key;
            return cont(prompt(), key + " <" + value(key) + ">:");
        }
        return cont(prompt());
    }

protected:
    virtual std::vector<std::string> keys() const = 0;
    virtual bool flagLike(const std::string&) const { return false; }
    virtual std::string promptText() const = 0;
    virtual Step run(CommandContext& ctx) = 0;
    std::string value(const std::string& k) const
    {
        auto it = m_values.find(k);
        return it == m_values.end() ? std::string() : it->second;
    }
    bool has(const std::string& k) const { return m_values.count(k) > 0; }
    std::string known(const std::string& n) const
    {
        for (const auto& k : keys())
            if (lowerText(k) == lowerText(n)) return k;
        return {};
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = promptText();
        for (const auto& k : keys()) p.options.push_back({k, value(k).empty() ? "-" : value(k)});
        return p;
    }
    std::map<std::string, std::string> m_values;
    std::optional<std::string> m_waiting;
};

bool yes(const std::string& v)
{
    const std::string l = lowerText(v);
    return l == "yes" || l == "true" || l == "on" || l == "1";
}

class DrawingViewCommand : public OptionCommand {
public:
    const char* name() const override { return "DrawingView"; }

protected:
    std::vector<std::string> keys() const override
    {
        return {"New", "Name", "Level", "Cut", "Axis", "At", "Facing", "Scale", "Hidden", "Overhead", "Poche", "List", "Delete", "Place"};
    }
    bool flagLike(const std::string& k) const override { return k == "List" || k == "Hidden" || k == "Overhead"; }
    std::string promptText() const override
    {
        return tr("New=Plan|Section|Elevation (with Level=, Axis=, Facing=, Scale=), List, Delete=<name> or Place=<name>; Enter to run");
    }
    Step run(CommandContext& ctx) override
    {
        Document& doc = ctx.doc;
        dw::Set set = dw::read(doc);
        if (has("Delete")) {
            const int i = set.findView(value("Delete"));
            if (i < 0) return done(tr("DrawingView: there is no drawing %1.", value("Delete")));
            set.views.erase(set.views.begin() + i);
            dw::store(doc, set, "DrawingView Delete");
            return done(tr("DrawingView: deleted %1.", value("Delete")));
        }
        std::string placed, said;
        if (has("New")) {
            const auto kind = dw::kindFromName(value("New"));
            if (!kind) return done(tr("DrawingView: New is Plan, Section or Elevation."));
            dw::View v;
            v.kind = *kind;
            std::string why;
            json::Value patch = json::Value::object();
            if (has("Level")) patch.set("level", json::Value::string(value("Level")));
            if (has("Cut")) patch.set("cut", json::Value::number(parseNumber(value("Cut")).value_or(1.2)));
            if (has("Axis")) patch.set("axis", json::Value::string(value("Axis")));
            if (has("At")) {
                const auto n = parseNumber(value("At"));
                if (!n) return done(tr("DrawingView: At takes a number."));
                patch.set("at", json::Value::number(*n));
            }
            if (has("Facing")) patch.set("facing", json::Value::string(value("Facing")));
            if (has("Scale")) {  // 50 or 1:50
                std::string t = value("Scale");
                if (t.rfind("1:", 0) == 0) t = t.substr(2);
                patch.set("scale", json::Value::number(parseNumber(t).value_or(100)));
            }
            if (has("Hidden")) patch.set("hidden", json::Value::boolean(yes(value("Hidden"))));
            if (has("Overhead")) patch.set("overhead", json::Value::boolean(yes(value("Overhead"))));
            if (has("Poche")) patch.set("poche", json::Value::string(lowerText(value("Poche"))));
            if (!dw::parseView(patch, v, &why)) return done(tr("DrawingView: %1.", why));
            // A selected line is the section's cut line.
            if (v.kind == dw::Kind::Section)
                for (ObjectId id : doc.selected())
                    if (const Object* o = doc.find(id); o && ON_Curve::Cast(o->geometry.get())) {
                        const auto* c = ON_Curve::Cast(o->geometry.get());
                        v.line = std::array<ON_3dPoint, 2>{c->PointAtStart(), c->PointAtEnd()};
                        break;
                    }
            std::string base = value("Name");
            if (base.empty()) {
                if (v.kind == dw::Kind::Plan) base = (v.level.empty() ? std::string("Ground") : v.level) + " Plan";
                else if (v.kind == dw::Kind::Section) base = "Section " + std::string(1, char('A' + std::count_if(set.views.begin(), set.views.end(), [](const dw::View& x) { return x.kind == dw::Kind::Section; }) % 26));
                else {
                    std::string f = v.facing;
                    if (!f.empty()) f[0] = char(std::toupper((unsigned char)f[0]));
                    base = f + " Elevation";
                }
            }
            const int at = set.findView(base);
            v.name = at >= 0 && has("Name") ? set.views[size_t(at)].name : dw::freeName(set, base);
            const dw::Drawing d = dw::draw(doc, v, &set.views);
            if (at >= 0 && has("Name")) set.views[size_t(at)] = v;
            else set.views.push_back(v);
            dw::store(doc, set, "DrawingView New");
            std::string msg = tr("DrawingView: %1 kept (%2).", v.name, dw::describe(v));
            if (d.ok) {
                char b[120];
                std::snprintf(b, sizeof b, " %.0f x %.0f mm at 1:%d, %.2f s", d.paperWidth(), d.paperHeight(), v.scale, d.seconds);
                msg += b;
            }
            for (const auto& n : d.notes) msg += " " + n + ".";
            if (has("Place") && yes(value("Place"))) placed = v.name;
            if (placed.empty()) return done(msg);
            said = msg + "\n";
        }
        if (has("Place") && placed.empty()) placed = value("Place");
        if (!placed.empty()) {
            const int i = set.findView(placed);
            if (i < 0) return done(tr("DrawingView: there is no drawing %1.", placed));
            const dw::Drawing d = dw::draw(doc, set.views[size_t(i)], &set.views);
            if (!d.ok) return done(tr("DrawingView: %1 draws nothing: %2", placed, d.notes.empty() ? std::string("-") : d.notes.front()));
            const auto ids = dw::place(doc, d, dw::defaultPlace(doc, d));
            doc.setSelection(std::vector<ObjectId>(ids.begin(), ids.end()));
            return done(said + tr("DrawingView: %1 placed in the model (%2 objects on Drawings::%1).", set.views[size_t(i)].name, std::to_string(ids.size())));
        }
        // List.
        if (set.views.empty()) return done(tr("DrawingView: no drawings yet (New=Plan|Section|Elevation)."));
        std::string msg = tr("Drawings:");
        for (const auto& v : set.views) msg += "\n  " + dw::describe(v);
        return done(msg);
    }
};

// Card 57C: sheets.
//   DrawingSheet New="A-101 Plans" Paper=A1 Items="1F Plan,2F Plan,Axon"   a sheet of these (drawings, diagram views)
//   DrawingSheet Name="A-101 Plans" Add="Section A" | Remove="2F Plan"      change one
//   DrawingSheet List | Delete=<name> | Layout=<name> | Project=<text>       list; delete; put on a page layout; the project
std::vector<std::string> splitList(const std::string& text)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= text.size()) {
        size_t comma = text.find(',', at);
        if (comma == std::string::npos) comma = text.size();
        std::string n = text.substr(at, comma - at);
        n.erase(0, n.find_first_not_of(' '));
        n.erase(n.find_last_not_of(' ') + 1);
        if (!n.empty()) out.push_back(n);
        at = comma + 1;
    }
    return out;
}

std::string renderedText(const dw::RenderedSheet& r)
{
    std::string s;
    char b[200];
    std::snprintf(b, sizeof b, "%s %.0f x %.0f mm, %zu placed, scale %s, %.2f s", r.page.name.c_str(), r.page.width, r.page.height, r.placed.size(),
                  r.scaleText.c_str(), r.seconds);
    s = b;
    for (const auto& p : r.placed) {
        std::snprintf(b, sizeof b, "\n  %s (%s%s) at %.0f,%.0f mm, %.0f x %.0f mm", p.name.c_str(), p.kind.c_str(),
                      p.scale ? (", 1:" + std::to_string(p.scale)).c_str() : "", p.rect.m_min.x, p.rect.m_min.y, p.rect.m_max.x - p.rect.m_min.x,
                      p.rect.m_max.y - p.rect.m_min.y);
        s += b;
    }
    for (const auto& n : r.notes) s += "\n  note: " + n;
    return s;
}

class DrawingSheetCommand : public OptionCommand {
public:
    const char* name() const override { return "DrawingSheet"; }

protected:
    std::vector<std::string> keys() const override
    {
        return {"New", "Name", "Paper", "Orientation", "Items", "Add", "Remove", "Title", "Number", "Project", "List", "Delete", "Layout"};
    }
    bool flagLike(const std::string& k) const override { return k == "List"; }
    std::string promptText() const override
    {
        return tr("New=<name> (with Paper=, Items=), Name=<sheet> Add= / Remove=, List, Delete=<name> or Layout=<name>; Enter to run");
    }
    Step run(CommandContext& ctx) override
    {
        Document& doc = ctx.doc;
        dw::Set set = dw::read(doc);
        if (has("Project")) {
            set.project = value("Project");
            if (!has("New") && !has("Name")) {
                dw::store(doc, set, "DrawingSheet Project");
                return done(tr("DrawingSheet: the project is %1.", set.project));
            }
        }
        if (has("Delete")) {
            const int i = set.findSheet(value("Delete"));
            if (i < 0) return done(tr("DrawingSheet: there is no sheet %1.", value("Delete")));
            set.sheets.erase(set.sheets.begin() + i);
            dw::store(doc, set, "DrawingSheet Delete");
            return done(tr("DrawingSheet: deleted %1.", value("Delete")));
        }
        if (has("Layout")) {
            const int i = set.findSheet(value("Layout"));
            if (i < 0) return done(tr("DrawingSheet: there is no sheet %1.", value("Layout")));
            const auto r = dw::renderSheets(doc, set, {set.sheets[size_t(i)].name});
            int n = 0;
            dw::toLayout(doc, r.front(), set.sheets[size_t(i)].name, &n);
            return done(tr("DrawingSheet: %1 put on the page layout %1 (%2 objects).", set.sheets[size_t(i)].name, std::to_string(n)));
        }
        if (has("New") || has("Name")) {
            const bool isNew = has("New");
            const std::string target = isNew ? value("New") : value("Name");
            int at = set.findSheet(target);
            if (!isNew && at < 0) return done(tr("DrawingSheet: there is no sheet %1.", target));
            dw::SheetDef s = at >= 0 ? set.sheets[size_t(at)] : dw::SheetDef{};
            if (at < 0) s.name = target.empty() ? dw::freeName(set, "Sheet") : target;
            if (has("Paper")) {
                if (!dw::findPaper(value("Paper"))) return done(tr("DrawingSheet: Paper is A0, A1, A2, A3 or A4."));
                s.paper = dw::findPaper(value("Paper"))->name;
            }
            if (has("Orientation")) s.portrait = lowerText(value("Orientation")) == "portrait";
            if (has("Title")) s.title = value("Title");
            if (has("Number")) s.number = value("Number");
            auto item = [](const std::string& n) {
                dw::SheetItem it;
                it.view = n;
                return it;
            };
            if (has("Items")) {
                s.items.clear();
                for (const auto& n : splitList(value("Items"))) s.items.push_back(item(n));
            }
            if (has("Add"))
                for (const auto& n : splitList(value("Add"))) s.items.push_back(item(n));
            if (has("Remove"))
                for (const auto& n : splitList(value("Remove")))
                    s.items.erase(std::remove_if(s.items.begin(), s.items.end(), [&](const dw::SheetItem& it) { return lowerText(it.view) == lowerText(n); }), s.items.end());
            if (at >= 0) set.sheets[size_t(at)] = s;
            else set.sheets.push_back(s);
            dw::store(doc, set, isNew ? "DrawingSheet New" : "DrawingSheet");
            const auto r = dw::renderSheets(doc, set, {s.name});
            return done(tr("DrawingSheet: %1 kept.", s.name) + "\n" + (r.empty() ? std::string() : renderedText(r.front())));
        }
        if (set.sheets.empty()) return done(tr("DrawingSheet: no sheets yet (New=<name> Items=<drawings>)."));
        std::string msg = tr("Sheets:");
        for (const auto& s : set.sheets) msg += "\n  " + dw::describe(s);
        return done(msg);
    }
};

// Card 57D: the sheets written out.
//   ExportSheets Path=/x/drawings.pdf [Sheets="A-101,A-201"] [Dpi=150]    .pdf: one page each; .svg / .png: a file each
class ExportSheetsCommand : public OptionCommand {
public:
    const char* name() const override { return "ExportSheets"; }

protected:
    std::vector<std::string> keys() const override { return {"Path", "Sheets", "Dpi"}; }
    bool flagLike(const std::string&) const override { return false; }
    std::string promptText() const override { return tr("Path=<file .pdf, .svg or .png> [Sheets=<names>] [Dpi=100]; Enter to write"); }
    Step run(CommandContext& ctx) override
    {
        const dw::Set set = dw::read(ctx.doc);
        if (set.sheets.empty()) return done(tr("ExportSheets: no sheets yet (DrawingSheet New=<name> Items=<drawings>)."));
        if (!has("Path") || value("Path").empty()) return done(tr("ExportSheets: give Path=<file .pdf, .svg or .png>."));
        std::vector<std::string> names = has("Sheets") ? splitList(value("Sheets")) : std::vector<std::string>{};
        for (const auto& n : names)
            if (set.findSheet(n) < 0) return done(tr("DrawingSheet: there is no sheet %1.", n));
        const auto t0 = std::chrono::steady_clock::now();
        const auto rs = dw::renderSheets(ctx.doc, set, names);
        std::vector<std::string> written;
        std::string why;
        int dpi = 100;
        if (has("Dpi")) dpi = std::max(20, std::atoi(value("Dpi").c_str()));
        if (!dw::writeSheets(rs, value("Path"), &written, &why, dpi)) return done(tr("ExportSheets: %1", why));
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::string list;
        for (const auto& w : written) list += (list.empty() ? "" : ", ") + w;
        char b[64];
        std::snprintf(b, sizeof b, "%.2f", secs);
        return done(tr("ExportSheets: %1 sheet(s) written to %2 in %3 s.", std::to_string(rs.size()), list, b));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("DrawingView", dn::DrawingViewCommand())
DN_COMMAND("DrawingSheet", dn::DrawingSheetCommand())
DN_COMMAND("ExportSheets", dn::ExportSheetsCommand())

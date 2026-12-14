// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Page layouts and details (docs/commands/layouts_details.md): NewLayout, Layout, Detail, ChangeSpace, LayoutProperties,
// ImportLayout, HideInDetail, ShowInDetail, ShowSelectedInDetail, HideLayersInDetail, ShowLayersInDetail. The Layouts
// panel and the tabs under the viewports are the window's (MainWindowLayouts.cpp).
#include <algorithm>
#include <filesystem>
#include <cctype>
#include <set>
#include <string>

#include "core/Command.h"
#include "core/File3dm.h"
#include "core/Layouts.h"
#include "core/LayoutTemplates.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
std::string objects(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// "Key=Value" words of a macro, a value may be quoted ("Name=\"Plan 1\"").
std::vector<std::pair<std::string, std::string>> words(const std::string& args)
{
    std::vector<std::pair<std::string, std::string>> out;
    size_t i = 0;
    while (i < args.size()) {
        while (i < args.size() && std::isspace(static_cast<unsigned char>(args[i]))) ++i;
        if (i >= args.size()) break;
        std::string key, value;
        bool quoted = false;
        while (i < args.size() && !std::isspace(static_cast<unsigned char>(args[i])) && args[i] != '=') key += args[i++];
        if (i < args.size() && args[i] == '=') {
            ++i;
            if (i < args.size() && args[i] == '"') {
                quoted = true;
                ++i;
                while (i < args.size() && args[i] != '"') value += args[i++];
                if (i < args.size()) ++i;
            } else {
                while (i < args.size() && !std::isspace(static_cast<unsigned char>(args[i]))) value += args[i++];
            }
        }
        (void)quoted;
        out.emplace_back(key, value);
    }
    return out;
}

// "Key=Value" typed at a prompt: the key (lower case) and the value.
std::pair<std::string, std::string> keyValue(const std::string& typed)
{
    const size_t eq = typed.find('=');
    if (eq == std::string::npos) return {lower(trim(typed)), {}};
    std::string v = trim(typed.substr(eq + 1));
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
    return {lower(trim(typed.substr(0, eq))), v};
}

bool startsWith(const std::string& word, const char* option)
{
    const std::string o = lower(option);
    return !word.empty() && o.rfind(word, 0) == 0;
}

const Page* pageNamed(const Document& doc, const std::string& name)
{
    for (const Page& p : doc.pages())
        if (lower(p.name) == lower(trim(name))) return &p;
    return nullptr;
}

// The detail the in-detail commands work on: the active one, else the only detail selected on the page.
ObjectId workingDetail(const Document& doc)
{
    if (const ObjectId d = doc.activeDetail()) return d;
    ObjectId found = 0;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && isDetail(*o->geometry)) {
            if (found) return 0;
            found = id;
        }
    return found;
}

const ON_DetailView* detailGeometry(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? asDetail(o->geometry.get()) : nullptr;
}

// ---------------------------------------------------------------- NewLayout

class NewLayoutCommand : public Command {
public:
    const char* name() const override { return "NewLayout"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_name = newPageName(ctx.doc);
        if (!trim(args).empty()) {
            std::string msg;
            for (const auto& [k, v] : words(args)) {
                // "1 Detail", "4 details" (the Viewport Layout toolbar): the number says how many; the word is no option.
                if (v.empty() && (lower(k) == "detail" || lower(k) == "details")) continue;
                if (!set(v.empty() ? k : k + "=" + v)) msg = "Unknown option: \"" + k + "\"";
            }
            if (!msg.empty()) return cancelled(msg);
            if (m_picking) return cont(prompt());  // "Template" alone: the list first (the Layouts panel's From Template)
            return make(ctx);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_picking) {  // back to the page's options
                m_picking = false;
                return cont(prompt());
            }
            return cancelled();
        }
        if (m_picking) {  // a template (or None) picked from the list
            if (in.kind == Input::Kind::Enter) {
                m_picking = false;
                return cont(prompt());
            }
            if (in.kind == Input::Kind::Text) {
                if (!pickTemplate(in.text)) return cont(prompt(), "No template \"" + trim(in.text) + "\".");
                m_picking = false;
            }
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return make(ctx);
        if (in.kind == Input::Kind::Text) {
            if (set(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        }
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_picking) {
            p.text = "Template for the new page";
            p.options.push_back({"None", ""});
            for (const LayoutTemplate& t : layoutTemplates()) p.options.push_back({t.name, ""});
            return p;
        }
        p.text = "New page layout. Press Enter to make it";
        p.options = {{"Name", m_name}, {"Template", m_template.empty() ? "None" : m_template}};
        if (m_template.empty()) {  // a template brings its own paper and details
            p.options.push_back({"Size", m_size});
            p.options.push_back({"Width", num(m_width)});
            p.options.push_back({"Height", num(m_height)});
            p.options.push_back({"Orientation", m_landscape ? "Landscape" : "Portrait"});
            p.options.push_back({"Details", std::to_string(m_details)});
        }
        return p;
    }
    // Layout templates (docs/commands/layouts_details.md, 修正：模版): a built-in or saved one, or None.
    bool pickTemplate(const std::string& typed)
    {
        const std::string t = trim(typed);
        if (lower(t) == "none" || lower(t) == "no") {
            m_template.clear();
            return true;
        }
        const auto found = findLayoutTemplate(t);
        if (!found) return false;
        m_template = found->name;
        return true;
    }
    bool set(const std::string& typed)
    {
        auto [k, v] = keyValue(typed);
        if (k.empty()) return false;
        if (k.size() > 1 && startsWith(k, "template")) {
            if (v.empty()) {
                m_picking = true;
                return true;
            }
            return pickTemplate(v);
        }
        if (v.empty() && findLayoutTemplate(k)) return pickTemplate(k);  // a template's name typed alone
        if (const PaperSize* ps = findPaperSize(k); ps && v.empty()) return setSize(ps);
        if (k == "landscape" || k == "portrait") {
            m_landscape = k == "landscape";
            return true;
        }
        if (v.empty() && k.size() == 1 && k[0] >= '0' && k[0] <= '4') {
            m_details = k[0] - '0';
            return true;
        }
        if (startsWith(k, "name")) {
            if (trim(v).empty()) return false;
            m_name = trim(v);
            return true;
        }
        if (startsWith(k, "size")) {
            if (const PaperSize* ps = findPaperSize(v)) return setSize(ps);
            if (lower(v) == "custom") {
                m_size = "Custom";
                return true;
            }
            return false;
        }
        if (startsWith(k, "orientation")) {
            if (v.empty()) m_landscape = !m_landscape;
            else if (startsWith(lower(v), "landscape")) m_landscape = true;
            else if (startsWith(lower(v), "portrait")) m_landscape = false;
            else return false;
            return true;
        }
        if (startsWith(k, "details")) {
            try {
                const int n = std::stoi(v);
                if (n < 0 || n > 4) return false;
                m_details = n;
                return true;
            } catch (...) {
                return false;
            }
        }
        if (startsWith(k, "width") || startsWith(k, "height")) {
            try {
                const double d = std::stod(v);
                if (!(d > 0)) return false;
                (k[0] == 'w' ? m_width : m_height) = d;
                m_size = "Custom";
                return true;
            } catch (...) {
                return false;
            }
        }
        return false;
    }
    bool setSize(const PaperSize* ps)
    {
        m_size = ps->name;
        m_width = ps->width;
        m_height = ps->height;
        return true;
    }
    Step make(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        if (!m_template.empty()) {
            const auto t = findLayoutTemplate(m_template);
            if (!t) return cancelled("No template \"" + m_template + "\".");
            std::string error;
            const ON_UUID id = addPageFromTemplate(doc, *t, m_name, &error);
            if (ON_UuidIsNil(id)) return cancelled(error);
            doc.setCurrentPage(id);
            const Page& pg = *doc.page(id);
            const size_t n = pageDetails(doc, id).size();
            return done("Page \"" + pg.name + "\" from template " + t->name + ": " + paperSizeName(pg.width, pg.height) + " " +
                        num(pg.width) + " x " + num(pg.height) + " mm, " + std::to_string(n) + (n == 1 ? " detail." : " details."));
        }
        Page page;
        page.name = pageNamed(doc, m_name) ? newPageName(doc) : m_name;
        const double a = std::min(m_width, m_height), b = std::max(m_width, m_height);
        page.width = m_landscape ? b : a;
        page.height = m_landscape ? a : b;
        const ON_UUID id = addPage(doc, page);
        const auto details = addStandardDetails(doc, id, m_details);
        doc.setCurrentPage(id);
        return done("Page \"" + page.name + "\": " + paperSizeName(page.width, page.height) + " " + num(page.width) + " x " +
                    num(page.height) + " mm, " + std::to_string(details.size()) + (details.size() == 1 ? " detail." : " details."));
    }
    std::string m_name, m_size = "A3";
    double m_width = 297, m_height = 420;
    bool m_landscape = true;
    int m_details = 4;
    std::string m_template;  // empty: none
    bool m_picking = false;  // the template list shown
};

// ---------------------------------------------------------------- Layout

// Layout: with a page's name (or number, or Model) shows it; alone, makes a new page as NewLayout does (the View menu's
// New Layout runs it). Switching pages changes nothing to undo.
class LayoutCommand : public Command {
public:
    const char* name() const override { return "Layout"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // "one detail" / "four details" (the Drafting toolbar's Layout button): a new page with that many details.
        if (const int n = detailsAsked(args); n >= 0) {
            m_new = std::make_unique<NewLayoutCommand>();
            return m_new->start(ctx, std::to_string(n) + " details");
        }
        if (!trim(args).empty()) return go(ctx, args);
        m_new = std::make_unique<NewLayoutCommand>();
        return m_new->start(ctx, args);
    }
    // "<number> detail(s)", the number in figures or words (0 to 4); -1 when the words are not that.
    static int detailsAsked(const std::string& args)
    {
        const auto w = words(args);
        if (w.size() != 2 || !w[0].second.empty() || !w[1].second.empty()) return -1;
        const std::string unit = lower(w[1].first);
        if (unit != "detail" && unit != "details") return -1;
        static const char* const names[] = {"zero", "one", "two", "three", "four"};
        const std::string n = lower(w[0].first);
        for (int i = 0; i <= 4; ++i)
            if (n == names[i] || n == std::to_string(i)) return i;
        return -1;
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_new) return m_new->input(ctx, in);
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const Step s = go(ctx, in.text);
            if (s.state == Step::State::Done) return s;
            return cont(prompt(ctx.doc), s.message);
        }
        return cont(prompt(ctx.doc));
    }

private:
    Prompt prompt(const Document& doc) const
    {
        Prompt p;
        p.text = "Page layout to show";
        p.options.push_back({"Model", ""});
        for (const Page& pg : doc.pages()) p.options.push_back({pg.name, ""});
        return p;
    }
    Step go(CommandContext& ctx, const std::string& typed)
    {
        const std::string t = trim(typed);
        if (lower(t) == "model") {
            ctx.doc.setCurrentPage(ON_nil_uuid);
            return done("Model.");
        }
        const Page* p = pageNamed(ctx.doc, t);
        if (!p) {
            // A number: the page at that place in the tabs.
            try {
                size_t used = 0;
                const int n = std::stoi(t, &used);
                if (used == t.size() && n >= 1 && n <= int(ctx.doc.pages().size())) p = &ctx.doc.pages()[size_t(n - 1)];
            } catch (...) {
            }
        }
        if (!p) return cancelled("No page layout \"" + t + "\".");
        const std::string name = p->name;
        ctx.doc.setCurrentPage(p->id);
        return done("Page \"" + name + "\".");
    }
    std::unique_ptr<NewLayoutCommand> m_new;
};

// ---------------------------------------------------------------- Detail

class DetailCommand : public Command {
public:
    const char* name() const override { return "Detail"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        Document& doc = ctx.doc;
        const std::string a = trim(args);
        m_target = workingDetail(doc);
        // "Add" (the Drafting toolbar's Detail button): a new detail on the page, even while working in one.
        if (lower(a) == "add") {
            if (ON_UuidIsNil(doc.currentPage())) return cancelled("Detail works on a page layout: NewLayout or Layout first.");
            m_target = 0;
            if (doc.activeDetail()) doc.setActiveDetail(0);  // back on the page, where the corners are picked
            return cont(cornerPrompt());
        }
        if (!a.empty() && ON_UuidIsNotNil(doc.currentPage())) {
            // From a macro: "Lock", "Unlock", "Enable", "Disable", "Scale=1:50", "View=Front", "Display=Shaded" on the
            // detail worked in; or options for a new one.
            std::string msg, said;
            for (const auto& [k, v] : words(a)) {
                const std::string word = v.empty() ? k : k + "=" + v;
                if (m_target) {
                    if (!change(doc, word)) msg = "Unknown option: \"" + k + "\"";
                    else if (!m_message.empty()) said = m_message;
                } else if (!setNew(word)) {
                    msg = "Unknown option: \"" + k + "\"";
                }
            }
            if (!msg.empty()) return cancelled(msg);
            if (m_target) return done(said.empty() ? summary(doc) : said);
        }
        if (ON_UuidIsNil(doc.currentPage())) return cancelled("Detail works on a page layout: NewLayout or Layout first.");
        if (m_target && a.empty()) return cont(editPrompt(doc));
        m_target = 0;
        return cont(cornerPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Document& doc = ctx.doc;
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_target) {
            if (in.kind == Input::Kind::Enter) return done(summary(doc));
            if (in.kind == Input::Kind::Text) {
                if (!change(doc, in.text)) return cont(editPrompt(doc), "Unknown option: \"" + in.text + "\"");
                if (m_enabled) return done(m_message);
                return cont(editPrompt(doc), m_message);
            }
            return cont(editPrompt(doc));
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            // A corner typed in page millimetres (x,y), as Add from a script or an AI client gives it (card B-A).
            if (const auto p = parsePoint(in.text, ON_xy_plane, std::nullopt)) return input(ctx, Input::picked(*p));
            if (!setNew(in.text)) return cont(cornerPrompt(), "Unknown option: \"" + in.text + "\"");
            return cont(cornerPrompt());
        }
        if (in.kind != Input::Kind::Point || !in.point.IsValid()) return cont(cornerPrompt());
        if (!m_first) {
            m_first = in.point;
            return cont(cornerPrompt());
        }
        const ON_2dPoint a(m_first->x, m_first->y), b(in.point.x, in.point.y);
        if (std::abs(a.x - b.x) < 1e-6 || std::abs(a.y - b.y) < 1e-6) return cont(cornerPrompt(), "The detail needs a width and a height.");
        ON_DetailView d = makeDetail(a, b, m_view, modelFrame(doc), doc.units(), m_scale);
        d = detailWithDisplayMode(d, m_display);
        const ObjectId id = doc.add(d);
        if (!id) return cancelled("The detail could not be made.");
        doc.setObjectSpace(id, doc.currentPage());
        const ON_DetailView* made = detailGeometry(doc, id);
        return done("Detail " + m_view + (made && detailScale(*made) > 0 ? ", " + scaleText(detailScale(*made)) + " (" +
                                                                              scaleMeaning(detailScale(*made)) + ")"
                                                                        : std::string()) +
                    ".");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_target && m_first && cursor.IsValid()) {
            PreviewPolyline pl;
            const ON_3dPoint a = *m_first;
            pl.push_back(a);
            pl.push_back(ON_3dPoint(cursor.x, a.y, 0));
            pl.push_back(ON_3dPoint(cursor.x, cursor.y, 0));
            pl.push_back(ON_3dPoint(a.x, cursor.y, 0));
            pl.push_back(a);
            pv.shapes.push_back(pl);
        }
        return pv;
    }

private:
    Prompt cornerPrompt() const
    {
        Prompt p;
        p.text = m_first ? "Other corner of the detail" : "First corner of the detail";
        p.options = {{"View", m_view}, {"Scale", m_scale > 0 ? scaleText(m_scale) : std::string("Fit")}, {"Display", m_display}};
        return p;
    }
    Prompt editPrompt(const Document& doc) const
    {
        Prompt p;
        const ON_DetailView* d = detailGeometry(doc, m_target);
        p.text = "Detail options. Press Enter when done";
        if (!d) return p;
        p.options = {{"Enable", ""},
                     {"Lock", detailLocked(*d) ? "Yes" : "No"},
                     {"Scale", detailScale(*d) > 0 ? scaleText(detailScale(*d)) : std::string("-")},
                     {"View", detailViewName(*d)},
                     {"Display", detailDisplayMode(*d)}};
        return p;
    }
    std::string summary(const Document& doc) const
    {
        const ON_DetailView* d = detailGeometry(doc, m_target);
        if (!d) return {};
        std::string s = "Detail " + detailViewName(*d);
        if (detailScale(*d) > 0) s += ", " + scaleText(detailScale(*d)) + " (" + scaleMeaning(detailScale(*d)) + ")";
        s += detailLocked(*d) ? ", locked." : ".";
        return s;
    }
    bool setNew(const std::string& typed)
    {
        auto [k, v] = keyValue(typed);
        if (k.empty()) return false;
        if (startsWith(k, "view") && !v.empty()) return setView(v);
        if (v.empty() && setView(k)) return true;
        if (startsWith(k, "scale")) {
            if (lower(v) == "fit") {
                m_scale = 0;
                return true;
            }
            const auto s = parseScale(v);
            if (!s) return false;
            m_scale = *s;
            return true;
        }
        if (v.empty())
            if (const auto s = parseScale(k); s && k.find(':') != std::string::npos) {
                m_scale = *s;
                return true;
            }
        if (startsWith(k, "display") && !v.empty()) {
            m_display = displayName(v);
            return !m_display.empty() || (m_display = "Wireframe", false);
        }
        return false;
    }
    bool setView(const std::string& v)
    {
        for (const std::string& n : detailViewNames())
            if (lower(n) == lower(v)) {
                m_view = n;
                return true;
            }
        return false;
    }
    static std::string displayName(const std::string& v)
    {
        for (const char* m : {"Wireframe", "Shaded", "Ghosted", "XRay", "Monochrome", "Pen", "Technical", "Artistic", "Rendered"})
            if (lower(m) == lower(v)) return m;
        return {};
    }
    // An option on the detail worked in; false when it is no option. One undo step with the command.
    bool change(Document& doc, const std::string& typed)
    {
        m_message.clear();
        const Object* o = doc.find(m_target);
        const ON_DetailView* d = o ? asDetail(o->geometry.get()) : nullptr;
        if (!d) return false;
        auto [k, v] = keyValue(typed);
        if (k.empty()) return false;
        if (startsWith(k, "enable") || k == "activate") {
            doc.setActiveDetail(m_target);
            m_enabled = true;
            m_message = "Working in the detail (" + detailViewName(*d) + "). Double-click outside it to go back to the page.";
            return true;
        }
        if (startsWith(k, "disable") || k == "page") {
            doc.setActiveDetail(0);
            m_enabled = true;
            m_message = "Back on the page.";
            return true;
        }
        if (k == "lock" || k == "unlock") {
            const bool lock = k == "lock" ? (v.empty() || lower(v) == "yes") : false;
            doc.replace(m_target, detailWithLock(*d, lock));
            m_message = lock ? "Detail locked: its scale and view stay." : "Detail unlocked.";
            return true;
        }
        if (startsWith(k, "scale") || (v.empty() && k.find(':') != std::string::npos)) {
            if (detailLocked(*d)) {
                m_message = "The detail is locked: Unlock first.";
                return true;
            }
            const auto s = parseScale(v.empty() ? k : v);
            if (!s) return false;
            if (!detailParallel(*d)) {
                m_message = "A perspective detail has no scale.";
                return true;
            }
            doc.replace(m_target, detailWithScale(*d, *s, doc.units()));
            m_message = "Scale " + scaleText(*s) + " (" + scaleMeaning(*s) + ").";
            return true;
        }
        if (startsWith(k, "view") || (v.empty() && [&] {
                for (const std::string& n : detailViewNames())
                    if (lower(n) == k) return true;
                return false;
            }())) {
            const std::string view = v.empty() ? k : v;
            if (detailLocked(*d)) {
                m_message = "The detail is locked: Unlock first.";
                return true;
            }
            const ON_DetailView changed = detailWithView(*d, view, modelFrame(doc), doc.units());
            if (detailViewName(changed) == detailViewName(*d) && lower(view) != lower(detailViewName(*d))) return false;
            doc.replace(m_target, changed);
            return true;
        }
        if (startsWith(k, "display") && !v.empty()) {
            const std::string m = displayName(v);
            if (m.empty()) return false;
            doc.replace(m_target, detailWithDisplayMode(*d, m));
            return true;
        }
        return false;
    }
    ObjectId m_target = 0;
    bool m_enabled = false;
    std::string m_message;
    std::optional<ON_3dPoint> m_first;
    std::string m_view = "Top", m_display = "Wireframe";
    double m_scale = 0;
};

// ---------------------------------------------------------------- ChangeSpace

class ChangeSpaceCommand : public Command {
public:
    const char* name() const override { return "ChangeSpace"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        Document& doc = ctx.doc;
        if (ON_UuidIsNil(doc.currentPage())) return cancelled("ChangeSpace works on a page layout: objects between its page and the model.");
        m_toPage = doc.activeDetail() != 0;
        if (!doc.selected().empty()) return chosen(ctx);
        Prompt p;
        p.selectObjects = true;
        p.text = m_toPage ? "Select model objects to move to the page. Press Enter when done"
                          : "Select page objects to move to the model. Press Enter when done";
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Document& doc = ctx.doc;
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind == Input::Kind::Enter) {
                if (doc.selected().empty()) return cancelled("Nothing selected.");
                return chosen(ctx);
            }
            Prompt p;
            p.selectObjects = true;
            p.text = "Select objects. Press Enter when done";
            return cont(p);
        }
        // Page to model: the detail they go through, by a click inside it.
        if (in.kind == Input::Kind::Point && in.point.IsValid()) {
            for (ObjectId id : pageDetails(doc, doc.currentPage())) {
                const ON_BoundingBox r = detailRect(*detailGeometry(doc, id));
                if (in.point.x >= r.m_min.x && in.point.x <= r.m_max.x && in.point.y >= r.m_min.y && in.point.y <= r.m_max.y)
                    return move(doc, id);
            }
            return cont(detailPrompt(), "No detail there.");
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        return cont(detailPrompt());
    }

private:
    Prompt detailPrompt() const
    {
        Prompt p;
        p.text = "Click inside the detail to move them through";
        p.noSnap = true;
        return p;
    }
    Step chosen(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        m_ids = doc.selected();
        std::erase_if(m_ids, [&](ObjectId id) {
            const Object* o = doc.find(id);
            return !o || isDetail(*o->geometry);
        });
        if (m_ids.empty()) return cancelled("A detail stays on its page.");
        if (m_toPage) return move(doc, doc.activeDetail());
        const auto details = pageDetails(doc, doc.currentPage());
        std::vector<ObjectId> parallel;
        for (ObjectId id : details)
            if (detailScale(*detailGeometry(doc, id)) > 0) parallel.push_back(id);
        if (parallel.empty()) return cancelled("The page has no detail with a scale to move them through.");
        if (parallel.size() == 1) return move(doc, parallel.front());
        return cont(detailPrompt());
    }
    Step move(Document& doc, ObjectId detail)
    {
        const ON_DetailView* d = detailGeometry(doc, detail);
        if (!d || detailScale(*d) <= 0) return cancelled("A perspective detail has no scale: objects cannot go through it.");
        const int n = changeSpace(doc, m_ids, detail, m_toPage);
        if (!n) return cancelled("Nothing moved.");
        return done(objects(size_t(n)) + (m_toPage ? " moved to the page." : " moved to the model."));
    }
    bool m_toPage = false;
    std::vector<ObjectId> m_ids;
};

// ---------------------------------------------------------------- LayoutProperties

class LayoutPropertiesCommand : public Command {
public:
    const char* name() const override { return "LayoutProperties"; }
    // Card 77G: options typed on its line (LayoutProperties Size=A3 Orientation=Portrait) are applied at once; the generic
    // Name=Value hold took them, so it still waited for an Enter.
    bool takesArguments() const override { return true; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const Page* p = ctx.doc.page(ctx.doc.currentPage());
        if (!p) return cancelled("LayoutProperties works on the page layout shown: Layout first.");
        m_page = *p;
        m_landscape = p->width >= p->height;
        if (!trim(args).empty()) {
            for (const auto& [k, v] : words(args)) {
                if (v.empty() && lower(k) == "enter") continue;  // "... Enter", as the guide wrote it before
                if (!set(v.empty() ? k : k + "=" + v)) return cancelled("Unknown option: \"" + k + "\"");
            }
            return apply(ctx);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Text) {
            if (set(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        }
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Page layout properties. Press Enter when done";
        p.options = {{"Name", m_page.name},
                     {"Size", paperSizeName(m_page.width, m_page.height)},
                     {"Width", num(m_page.width)},
                     {"Height", num(m_page.height)},
                     {"Orientation", m_page.width >= m_page.height ? "Landscape" : "Portrait"},
                     {"Units", "Millimeters"},
                     {"Left", num(m_page.left)},
                     {"Right", num(m_page.right)},
                     {"Top", num(m_page.top)},
                     {"Bottom", num(m_page.bottom)}};
        return p;
    }
    bool set(const std::string& typed)
    {
        auto [k, v] = keyValue(typed);
        if (k.empty()) return false;
        const PaperSize* ps = findPaperSize(v.empty() ? k : v);
        if (ps && (v.empty() || startsWith(k, "size"))) {
            const bool land = m_page.width >= m_page.height;
            m_page.width = land ? ps->height : ps->width;
            m_page.height = land ? ps->width : ps->height;
            return true;
        }
        if (startsWith(k, "name")) {
            if (trim(v).empty()) return false;
            m_page.name = trim(v);
            return true;
        }
        if (k == "landscape" || k == "portrait" || startsWith(k, "orientation")) {
            const bool land = k == "landscape" || (startsWith(k, "orientation") &&
                                                   (v.empty() ? m_page.width < m_page.height : startsWith(lower(v), "landscape")));
            if (land != (m_page.width >= m_page.height)) std::swap(m_page.width, m_page.height);
            return true;
        }
        double* field = startsWith(k, "width") ? &m_page.width : startsWith(k, "height") ? &m_page.height
                        : startsWith(k, "left")  ? &m_page.left
                        : startsWith(k, "right") ? &m_page.right
                        : startsWith(k, "top")   ? &m_page.top
                        : startsWith(k, "bottom") ? &m_page.bottom
                                                  : nullptr;
        if (!field || v.empty()) return false;
        try {
            const double d = std::stod(v);
            if (d < 0 || ((field == &m_page.width || field == &m_page.height) && !(d > 0))) return false;
            *field = d;
            return true;
        } catch (...) {
            return false;
        }
    }
    Step apply(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        for (const Page& q : doc.pages())
            if (q.id != m_page.id && lower(q.name) == lower(m_page.name)) return cancelled("Another page is named \"" + m_page.name + "\".");
        auto list = doc.pages();
        for (Page& q : list)
            if (q.id == m_page.id) q = m_page;
        doc.setPages(std::move(list));
        return done("Page \"" + m_page.name + "\": " + paperSizeName(m_page.width, m_page.height) + " " + num(m_page.width) + " x " +
                    num(m_page.height) + " mm.");
    }
    Page m_page;
    bool m_landscape = true;
};

// ---------------------------------------------------------------- ImportLayout

class ImportLayoutCommand : public Command {
public:
    const char* name() const override { return "ImportLayout"; }
    bool takesArguments() const override { return true; }  // card 77N: the file typed on its line was dropped
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string path = trim(args), wanted;
        // "<file> Page=<name>" from a macro.
        if (const size_t at = lower(path).find(" page="); at != std::string::npos) {
            wanted = trim(path.substr(at + 6));
            if (wanted.size() >= 2 && wanted.front() == '"' && wanted.back() == '"') wanted = wanted.substr(1, wanted.size() - 2);
            path = trim(path.substr(0, at));
        }
        if (path.size() >= 2 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
        if (path.empty()) {
            if (!ctx.askModelFile || !ctx.windows()) return cancelled("ImportLayout: give the file to import from.");
            const auto chosen = ctx.askModelFile();
            if (!chosen) return cancelled();
            path = *chosen;
        }
        std::string error;
        if (!read3dm(m_from, path, &error)) return cancelled("Could not read " + path + (error.empty() ? "" : ": " + error));
        if (m_from.pages().empty()) return cancelled("The file has no page layouts.");
        if (!wanted.empty()) return take(ctx, wanted);
        if (m_from.pages().size() == 1) return take(ctx, m_from.pages()[0].name);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const Step s = take(ctx, in.text);
            if (s.state == Step::State::Done) return s;
            return cont(prompt(), s.message);
        }
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Page layout to import";
        p.options.push_back({"All", ""});
        for (const Page& pg : m_from.pages()) p.options.push_back({pg.name, ""});
        return p;
    }
    Step take(CommandContext& ctx, const std::string& typed)
    {
        std::vector<ON_UUID> pages;
        if (lower(trim(typed)) == "all")
            for (const Page& p : m_from.pages()) pages.push_back(p.id);
        else if (const Page* p = pageNamed(m_from, typed))
            pages.push_back(p->id);
        if (pages.empty()) return cancelled("The file has no page layout \"" + trim(typed) + "\".");
        ON_UUID first = ON_nil_uuid;
        size_t objectsIn = 0;
        for (const ON_UUID& id : pages) {
            const ON_UUID made = importLayout(ctx.doc, m_from, id);
            if (ON_UuidIsNil(first)) first = made;
            objectsIn += pageObjects(ctx.doc, made).size();
        }
        ctx.doc.setCurrentPage(first);
        return done(std::to_string(pages.size()) + (pages.size() == 1 ? " page layout" : " page layouts") + " imported, with " +
                    objects(objectsIn) + ".");
    }
    Document m_from;
};

// ---------------------------------------------------------------- hiding and showing in a detail

class InDetailCommand : public Command {
public:
    enum class Kind { Hide, Show, ShowSelected, HideLayers, ShowLayers };
    explicit InDetailCommand(Kind k) : m_kind(k) {}
    ~InDetailCommand() override
    {
        if (m_revealing) m_revealing->setDetailReveal(false);
    }
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Hide: return "HideInDetail";
        case Kind::Show: return "ShowInDetail";
        case Kind::ShowSelected: return "ShowSelectedInDetail";
        case Kind::HideLayers: return "HideLayersInDetail";
        case Kind::ShowLayers: return "ShowLayersInDetail";
        }
        return "HideInDetail";
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        Document& doc = ctx.doc;
        m_detail = workingDetail(doc);
        if (!m_detail) return cancelled(std::string(name()) + " works in a detail: double-click one on the page (or select one) first.");
        const ON_DetailView& d = *detailGeometry(doc, m_detail);
        switch (m_kind) {
        case Kind::Show: {
            const size_t n = detailHiddenObjects(d).size();
            if (!n) return done("Nothing is hidden in this detail.");
            doc.replace(m_detail, detailWithHidden(d, {}, detailHiddenLayers(d)));
            return done(objects(n) + " shown in this detail.");
        }
        case Kind::ShowSelected:
            if (detailHiddenObjects(d).empty()) return done("Nothing is hidden in this detail.");
            doc.setDetailReveal(true);
            m_revealing = &doc;
            return cont(selectPrompt());
        case Kind::ShowLayers:
            if (detailHiddenLayers(d).empty()) return done("No layer is hidden in this detail.");
            if (!trim(args).empty()) return showLayers(doc, trim(args));
            return cont(layersPrompt(doc));
        case Kind::Hide:
        case Kind::HideLayers:
            if (doc.activeDetail() && !doc.selected().empty()) return apply(doc);
            if (!trim(args).empty() && m_kind == Kind::HideLayers) return hideLayerNamed(doc, trim(args));
            return cont(selectPrompt());
        }
        return cancelled();
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Document& doc = ctx.doc;
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_kind == Kind::ShowLayers) {
            if (in.kind == Input::Kind::Enter) return showLayers(doc, "All");
            if (in.kind == Input::Kind::Text) {
                const Step s = showLayers(doc, in.text);
                if (s.state == Step::State::Done) return s;
                return cont(layersPrompt(doc), s.message);
            }
            return cont(layersPrompt(doc));
        }
        if (in.kind == Input::Kind::Text && m_kind == Kind::HideLayers) return hideLayerNamed(doc, in.text);
        if (in.kind == Input::Kind::Enter) {
            if (doc.selected().empty()) return cancelled("Nothing selected.");
            return apply(doc);
        }
        return cont(selectPrompt());
    }

private:
    Prompt selectPrompt() const
    {
        Prompt p;
        p.selectObjects = true;
        switch (m_kind) {
        case Kind::Hide: p.text = "Select objects to hide in this detail. Press Enter when done"; break;
        case Kind::ShowSelected: p.text = "Select objects to show again in this detail. Press Enter when done"; break;
        case Kind::HideLayers: p.text = "Select objects on the layers to hide in this detail (or type a layer's name). Press Enter when done"; break;
        default: break;
        }
        return p;
    }
    Prompt layersPrompt(const Document& doc) const
    {
        Prompt p;
        p.text = "Layer to show in this detail. Press Enter for all";
        p.options.push_back({"All", ""});
        if (const ON_DetailView* d = detailGeometry(doc, m_detail))
            for (const std::string& l : detailHiddenLayers(*d)) p.options.push_back({l, ""});
        return p;
    }
    Step apply(Document& doc)
    {
        const ON_DetailView& d = *detailGeometry(doc, m_detail);
        std::vector<ON_UUID> hidden = detailHiddenObjects(d);
        std::vector<std::string> layers = detailHiddenLayers(d);
        const auto sel = doc.selected();
        size_t n = 0;
        if (m_kind == Kind::Hide) {
            for (ObjectId id : sel)
                if (const Object* o = doc.find(id); o && ON_UuidIsNil(o->space)) hidden.push_back(o->uuid), ++n;
        } else if (m_kind == Kind::ShowSelected) {
            std::set<std::string> drop;
            for (ObjectId id : sel)
                if (const Object* o = doc.find(id)) {
                    const auto before = hidden.size();
                    std::erase_if(hidden, [&](const ON_UUID& u) { return u == o->uuid; });
                    n += before - hidden.size();
                }
        } else if (m_kind == Kind::HideLayers) {
            std::set<std::string> names;
            for (ObjectId id : sel)
                if (const Object* o = doc.find(id); o && ON_UuidIsNil(o->space)) names.insert(layerFullName(doc, o->layer));
            for (const std::string& l : names)
                if (std::find(layers.begin(), layers.end(), l) == layers.end()) layers.push_back(l), ++n;
        }
        doc.clearSelection();
        doc.replace(m_detail, detailWithHidden(d, hidden, layers));
        switch (m_kind) {
        case Kind::Hide: return done(objects(n) + " hidden in this detail.");
        case Kind::ShowSelected: return done(objects(n) + " shown again in this detail.");
        default: return done(std::to_string(n) + (n == 1 ? " layer" : " layers") + " hidden in this detail.");
        }
    }
    Step hideLayerNamed(Document& doc, const std::string& typed)
    {
        const std::string name = trim(typed);
        int layer = layerByFullName(doc, name);
        if (layer < 0)
            for (int i = 0; i < int(doc.layers().size()); ++i)
                if (lower(doc.layers()[size_t(i)].name) == lower(name)) layer = i;
        if (layer < 0) return cont(selectPrompt(), "No layer \"" + name + "\".");
        const ON_DetailView& d = *detailGeometry(doc, m_detail);
        std::vector<std::string> layers = detailHiddenLayers(d);
        const std::string full = layerFullName(doc, layer);
        if (std::find(layers.begin(), layers.end(), full) == layers.end()) layers.push_back(full);
        doc.replace(m_detail, detailWithHidden(d, detailHiddenObjects(d), layers));
        return done("Layer \"" + full + "\" hidden in this detail.");
    }
    Step showLayers(Document& doc, const std::string& typed)
    {
        const ON_DetailView& d = *detailGeometry(doc, m_detail);
        std::vector<std::string> layers = detailHiddenLayers(d);
        const size_t before = layers.size();
        if (lower(trim(typed)) == "all") layers.clear();
        else
            std::erase_if(layers, [&](const std::string& l) {
                return lower(l) == lower(trim(typed)) || lower(l.substr(l.rfind(':') == std::string::npos ? 0 : l.rfind(':') + 1)) == lower(trim(typed));
            });
        if (layers.size() == before) return cancelled("No layer \"" + trim(typed) + "\" is hidden in this detail.");
        doc.replace(m_detail, detailWithHidden(d, detailHiddenObjects(d), layers));
        const size_t n = before - layers.size();
        return done(std::to_string(n) + (n == 1 ? " layer" : " layers") + " shown in this detail.");
    }
    Kind m_kind;
    ObjectId m_detail = 0;
    Document* m_revealing = nullptr;
};


// ---------------------------------------------------------------- SaveLayoutTemplate

// SaveLayoutTemplate (docs/commands/layouts_details.md, 修正：模版): the page shown saved as a template, a 3dm file of
// its own in the templates folder, offered by NewLayout's Template= from then on. The model is not changed.
class SaveLayoutTemplateCommand : public Command {
public:
    const char* name() const override { return "SaveLayoutTemplate"; }
    bool takesArguments() const override { return true; }  // card 77N: "SaveLayoutTemplate Name=MySheet" saves at once
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_page = ctx.doc.currentPage();
        if (ON_UuidIsNil(m_page) || !ctx.doc.page(m_page)) return cancelled("SaveLayoutTemplate: show the page to save first (Layout).");
        if (layoutTemplateFolder().empty()) return cancelled("SaveLayoutTemplate: no templates folder.");
        m_name = ctx.doc.page(m_page)->name;
        if (!trim(args).empty()) {
            for (const auto& [k, v] : words(args))
                if (!set(v.empty() ? k : k + "=" + v)) return cancelled("Unknown option: \"" + k + "\"");
            return save(ctx);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return save(ctx);
        if (in.kind == Input::Kind::Text) {
            if (set(in.text)) return cont(prompt());
            // Text that is no option: the template's name.
            if (in.text.find('=') == std::string::npos && !trim(in.text).empty()) {
                m_name = trim(in.text);
                return save(ctx);
            }
            return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        }
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Template name. Press Enter to save";
        p.options = {{"Name", m_name}};
        return p;
    }
    bool set(const std::string& typed)
    {
        auto [k, v] = keyValue(typed);
        if (startsWith(k, "name") && !trim(v).empty()) {
            m_name = trim(v);
            return true;
        }
        return false;
    }
    Step save(CommandContext& ctx)
    {
        const std::string file = layoutTemplateFileName(m_name);
        for (const LayoutTemplate& t : builtInLayoutTemplates())
            if (lower(t.name) == lower(file)) return cancelled("\"" + file + "\" is a built-in template's name: give another.");
        const std::string path = layoutTemplatePath(file);
        const bool existed = layoutTemplateFileExists(path);
        std::string error;
        if (!saveLayoutTemplate(ctx.doc, m_page, path, &error)) return cancelled("Could not save the template: " + error);
        return done("Template \"" + file + "\" " + (existed ? "replaced" : "saved") + " (NewLayout Template=" + file + "): " + path);
    }
    ON_UUID m_page = ON_nil_uuid;
    std::string m_name;
};

}  // namespace

}  // namespace dn

DN_COMMAND("NewLayout", dn::NewLayoutCommand())
DN_COMMAND("Layout", dn::LayoutCommand())
DN_COMMAND("Detail", dn::DetailCommand())
DN_COMMAND("ChangeSpace", dn::ChangeSpaceCommand())
DN_COMMAND("LayoutProperties", dn::LayoutPropertiesCommand())
DN_COMMAND("ImportLayout", dn::ImportLayoutCommand())
DN_COMMAND("SaveLayoutTemplate", dn::SaveLayoutTemplateCommand())
DN_COMMAND("HideInDetail", dn::InDetailCommand(dn::InDetailCommand::Kind::Hide))
DN_COMMAND("ShowInDetail", dn::InDetailCommand(dn::InDetailCommand::Kind::Show))
DN_COMMAND("ShowSelectedInDetail", dn::InDetailCommand(dn::InDetailCommand::Kind::ShowSelected))
DN_COMMAND("HideLayersInDetail", dn::InDetailCommand(dn::InDetailCommand::Kind::HideLayers))
DN_COMMAND("ShowLayersInDetail", dn::InDetailCommand(dn::InDetailCommand::Kind::ShowLayers))

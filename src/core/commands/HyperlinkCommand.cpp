// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Hyperlink (docs/commands/scripting_extensions.md): a link (http, https or mailto) and its description kept on the
// selected objects (Attach, one undo step), opened in the system's browser (Open), taken off (Detach), listed (View
// Hyperlinks) or used to select objects (Select Objects by Hyperlink). The Tools > Hyperlink menu gives the mode as its
// option text ("Attach Hyperlink" ...). Kept in the 3dm as the object attributes' URL and URL tag.
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Hyperlink.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Words of typed text, a "quoted part" kept whole (its quotes taken off).
std::vector<std::string> words(const std::string& text)
{
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, any = false;
    for (char c : text) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
            continue;
        }
        if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
            if (any || !cur.empty()) out.push_back(cur);
            cur.clear();
            any = false;
            continue;
        }
        cur.push_back(c);
    }
    if (any || !cur.empty()) out.push_back(cur);
    return out;
}

std::string plural(int n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

enum class Mode { Attach, Detach, Open, View, Select };

// The mode a menu's option text or a typed word names, and how many words it took ("Select Objects by Hyperlink": 4).
bool modeOf(const std::vector<std::string>& w, size_t at, Mode& mode, size_t& used)
{
    auto is = [&](size_t i, const char* s) { return i < w.size() && lower(w[i]) == s; };
    const bool link = is(at + 1, "hyperlink") || is(at + 1, "hyperlinks") || is(at + 1, "link");
    used = link ? 2 : 1;
    if (is(at, "attach")) return mode = Mode::Attach, true;
    if (is(at, "detach") || is(at, "remove")) return mode = Mode::Detach, true;
    if (is(at, "open")) return mode = Mode::Open, true;
    if (is(at, "view") || is(at, "list")) return mode = Mode::View, true;
    if (is(at, "select")) {
        mode = Mode::Select;
        used = 1;
        if (is(at + 1, "objects") && is(at + 2, "by") && (is(at + 3, "hyperlink") || is(at + 3, "hyperlinks"))) used = 4;
        else if (link) used = 2;
        return true;
    }
    return false;
}

class HyperlinkCommand : public Command {
public:
    const char* name() const override { return "Hyperlink"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // A mode first (from the menu, or typed), the rest is the link or the text to look for.
        const std::vector<std::string> w = words(args);
        size_t used = 0;
        if (!w.empty() && modeOf(w, 0, m_mode, used)) {
            std::string rest;
            for (size_t i = used; i < w.size(); ++i) rest += (rest.empty() ? "" : " ") + quoted(w[i]);
            m_pending = rest;
        } else {
            m_pending = args;
        }
        if (m_mode == Mode::View) return view(ctx);
        if (m_mode == Mode::Select) {
            if (!m_pending.empty()) return selectBy(ctx, m_pending);
            m_stage = Stage::Find;
            return cont(findPrompt());
        }
        if (ctx.doc.selected().empty()) return cont(selectPrompt());
        return chosen(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Enter) {
                if (ctx.doc.selected().empty()) return cancelled("Nothing selected.");
                return chosen(ctx);
            }
            if (in.kind == Input::Kind::Text) {
                const std::vector<std::string> w = words(in.text);
                size_t used = 0;
                if (w.size() >= 1 && modeOf(w, 0, m_mode, used) && used == w.size()) return cont(selectPrompt());
                m_pending += (m_pending.empty() ? "" : " ") + in.text;
                return cont(selectPrompt());
            }
            return cont(selectPrompt(), "Select objects in a viewport, then press Enter.");
        case Stage::Find:
            if (in.kind == Input::Kind::Enter) return selectBy(ctx, {});
            if (in.kind == Input::Kind::Text) {
                // "Select Objects by Hyperlink" typed word by word (a macro): its words are not the text to look for.
                const std::string l = lower(in.text);
                if (l == "objects" || l == "by" || l == "hyperlink" || l == "hyperlinks") return cont(findPrompt());
                return selectBy(ctx, in.text);
            }
            return cont(findPrompt());
        case Stage::Description:
            if (in.kind == Input::Kind::Text) m_description = in.text, m_descriptionGiven = true;
            if (in.kind == Input::Kind::Enter) m_description.clear(), m_descriptionGiven = true;
            m_stage = Stage::Link;
            return cont(linkPrompt(ctx));
        case Stage::Link:
            break;
        }
        if (in.kind == Input::Kind::Enter) {
            // Only the description changed: set on the objects that have a link.
            if (m_descriptionGiven) {
                int n = 0;
                for (ObjectId id : ctx.doc.selected())
                    if (const Object* o = ctx.doc.find(id); o && !o->url.empty()) n += ctx.doc.setObjectHyperlink(id, o->url, m_description) ? 1 : 0;
                if (n > 0) return done("Description of " + plural(n) + "'s link set.");
            }
            return cancelled("No link given: nothing changed.");
        }
        if (in.kind != Input::Kind::Text) return cont(linkPrompt(ctx));
        if (std::optional<Step> s = take(ctx, in.text)) return *s;
        return cont(linkPrompt(ctx));
    }

private:
    enum class Stage { Select, Link, Description, Find };

    static std::string quoted(const std::string& w) { return w.find(' ') != std::string::npos ? "\"" + w + "\"" : w; }

    // The objects are chosen: what the mode does with them.
    Step chosen(CommandContext& ctx)
    {
        if (m_mode == Mode::Open) return open(ctx);
        if (m_mode == Mode::Detach) return detach(ctx);
        m_stage = Stage::Link;
        if (!m_pending.empty()) {
            const std::string pending = m_pending;
            m_pending.clear();
            if (std::optional<Step> s = take(ctx, pending)) return *s;
        }
        return cont(linkPrompt(ctx));
    }

    // Options and a link typed together ("Description=Spec https://example.com", "Open", "Detach"): a step when the
    // command ends (or must say something), nothing when it goes on asking for the link.
    std::optional<Step> take(CommandContext& ctx, const std::string& text)
    {
        const std::vector<std::string> w = words(text);
        for (size_t i = 0; i < w.size(); ++i) {
            const std::string l = lower(w[i]);
            Mode m;
            size_t used = 0;
            if (modeOf(w, i, m, used) && m != Mode::Attach) {
                if (m == Mode::Open) return open(ctx);
                if (m == Mode::Detach) return detach(ctx);
                if (m == Mode::View) return view(ctx);
                m_mode = Mode::Select;
                m_stage = Stage::Find;
                return cont(findPrompt());
            }
            if (modeOf(w, i, m, used)) {  // "Attach (Hyperlink)": the link follows
                i += used - 1;
                continue;
            }
            if (l == "hyperlink" || l == "hyperlinks") continue;  // a menu's words typed one by one (a macro)
            if (l.rfind("description=", 0) == 0) {
                m_description = w[i].substr(12);
                m_descriptionGiven = true;
                continue;
            }
            if (l == "description") {
                m_stage = Stage::Description;
                Prompt p;
                p.text = "Description of the link (Enter: none)";
                return cont(p);
            }
            std::string why;
            const std::string url = hyperlinkOf(w[i], &why);
            if (url.empty()) return cont(linkPrompt(ctx), why);
            return attach(ctx, url);
        }
        return std::nullopt;
    }

    Step attach(CommandContext& ctx, const std::string& url)
    {
        int n = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const std::string tag = m_descriptionGiven ? m_description : (o->url == url ? o->urlTag : std::string());
            n += ctx.doc.setObjectHyperlink(id, url, tag) ? 1 : 0;
        }
        const int all = int(ctx.doc.selected().size());
        if (n == 0) return done(plural(all) + " already had the link " + url + ".");
        return done("Link " + url + " kept on " + plural(n) + ".");
    }

    Step detach(CommandContext& ctx)
    {
        int n = 0;
        for (ObjectId id : ctx.doc.selected()) n += ctx.doc.setObjectHyperlink(id, {}, {}) ? 1 : 0;
        if (n == 0) return done("None of the selected objects had a link.");
        return done("Link taken off " + plural(n) + ".");
    }

    Step open(CommandContext& ctx)
    {
        const Object* o = firstLinked(ctx.doc, ctx.doc.selected());
        if (!o) return cancelled("None of the selected objects has a link.");
        if (!hyperlinkOpens(o->url)) return cancelled("The link " + o->url + " is not opened (only http, https and mailto are).");
        if (!ctx.openUrl || !ctx.openUrl(o->url)) return cancelled("Could not open " + o->url + ".");
        return {Step::State::Done, {}, "Opened " + o->url + (o->urlTag.empty() ? std::string() : " (" + o->urlTag + ")") + "."};
    }

    // The links of the selected objects (none selected: of all objects), in a window and on the command line.
    Step view(CommandContext& ctx)
    {
        const std::vector<ObjectId> sel = ctx.doc.selected();
        std::string text;
        int n = 0;
        for (const Object& o : ctx.doc.objects()) {
            if (o.url.empty()) continue;
            if (!sel.empty() && std::find(sel.begin(), sel.end(), o.id) == sel.end()) continue;
            ++n;
            const char* kind = o.geometry && o.geometry->ClassId() ? o.geometry->ClassId()->ClassName() : "object";
            text += (o.name.empty() ? std::string(kind) : o.name) + " " + std::to_string(o.id) + ": " + o.url;
            if (!o.urlTag.empty()) text += "  (" + o.urlTag + ")";
            text += "\n";
        }
        if (n == 0) return done(sel.empty() ? "No object has a link." : "None of the selected objects has a link.");
        if (ctx.showText && ctx.windows()) ctx.showText("Hyperlinks", text);
        return {Step::State::Done, {}, plural(n) + " with links:\n" + text.substr(0, text.size() - 1)};
    }

    // Selects the objects whose link or description holds `text` (empty: every object with a link).
    Step selectBy(CommandContext& ctx, const std::string& typed)
    {
        std::string t = lower(typed);
        if (t.size() > 1 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
        int n = 0;
        for (const Object& o : ctx.doc.objects()) {
            if (o.url.empty() || o.hidden || o.locked) continue;
            if (!t.empty() && lower(o.url).find(t) == std::string::npos && lower(o.urlTag).find(t) == std::string::npos) continue;
            if (!ctx.doc.isSelected(o.id)) ctx.doc.select(o.id);
            ++n;
        }
        if (n == 0) return done(t.empty() ? "No object has a link." : "No link holds \"" + typed + "\".");
        return done(plural(n) + " selected by their link.");
    }

    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = m_mode == Mode::Open     ? "Select an object whose link to open. Press Enter when done"
                 : m_mode == Mode::Detach ? "Select objects to take their links off. Press Enter when done"
                                          : "Select objects for the link. Press Enter when done";
        p.selectObjects = true;
        return p;
    }

    Prompt findPrompt() const
    {
        Prompt p;
        p.text = "Text the link holds (Enter: every object with a link)";
        return p;
    }

    Prompt linkPrompt(const CommandContext& ctx) const
    {
        Prompt p;
        const Object* linked = firstLinked(ctx.doc, ctx.doc.selected());
        p.text = "Link for " + plural(int(ctx.doc.selected().size())) + " (http, https or mailto)";
        if (linked) p.text += "; now " + linked->url;
        std::string desc = m_descriptionGiven ? m_description : (linked ? linked->urlTag : std::string());
        p.options.push_back({"Description", desc.empty() ? std::string("None") : desc});
        if (linked) {
            p.options.push_back({"Open", {}});
            p.options.push_back({"Detach", {}});
        }
        return p;
    }

    Mode m_mode = Mode::Attach;
    Stage m_stage = Stage::Select;
    std::string m_pending, m_description;
    bool m_descriptionGiven = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Hyperlink", dn::HyperlinkCommand())

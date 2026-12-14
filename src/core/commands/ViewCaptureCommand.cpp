// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ViewCaptureCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

#include "core/Command.h"
#include "core/PointInput.h"

namespace dn {

ViewCaptureSettings& rememberedCaptureSettings()
{
    static ViewCaptureSettings s;
    return s;
}

namespace {

std::string key(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
        if (!std::isspace(c) && c != '_' && c != '-') out.push_back(char(std::tolower(c)));
    return out;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = key(typed), n = key(name);
    return !t.empty() && n.rfind(t, 0) == 0;
}

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool act(CommandContext& ctx, const std::string& op, double value = 0) { return ctx.viewAction && ctx.viewAction(op, value); }

// The corner a typed word names ("NE", "Northeast", "north east"), or empty.
std::string corner(const std::string& typed)
{
    const std::string k = key(typed);
    if (k == "ne" || k == "northeast" || k == "northeastview") return "northeast";
    if (k == "nw" || k == "northwest" || k == "northwestview") return "northwest";
    if (k == "se" || k == "southeast" || k == "southeastview") return "southeast";
    if (k == "sw" || k == "southwest" || k == "southwestview") return "southwest";
    return {};
}

// Isometric (a corner to choose, SW when Enter) and the four corner views (the corner given).
class IsometricCommand : public Command {
public:
    IsometricCommand(const char* name, std::string corner) : m_name(name), m_corner(std::move(corner)) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!m_corner.empty()) return go(ctx, m_corner);
        if (!args.empty()) {
            const std::string c = corner(args);
            if (!c.empty()) return go(ctx, c);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return go(ctx, "southwest");
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string c = corner(in.text);
        if (c.empty()) return cont(prompt(), "NE, NW, SE or SW.");
        return go(ctx, c);
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Isometric view from <SW>";
        for (const char* o : {"NE", "NW", "SE", "SW"}) p.options.push_back({o, {}});
        return p;
    }
    static Step go(CommandContext& ctx, const std::string& c)
    {
        if (!act(ctx, "isometric:" + c)) return {Step::State::Cancelled, {}, "No viewport to do that in."};
        return done({});
    }
    const char* m_name;
    std::string m_corner;
};

// OneView, CloseViewport, Zoom1To1: one action, with its own words when it cannot be done.
class ViewLayoutCommand : public Command {
public:
    ViewLayoutCommand(const char* name, const char* op, const char* refused) : m_name(name), m_op(op), m_refused(refused) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!act(ctx, m_op)) return {Step::State::Cancelled, {}, m_refused};
        return done({});
    }
    Step input(CommandContext&, const Input&) override { return done({}); }

private:
    const char *m_name, *m_op, *m_refused;
};

bool imageName(const std::string& t)
{
    std::string k;
    for (unsigned char c : t) k.push_back(char(std::tolower(c)));
    auto ends = [&](const char* e) {
        const std::string s = e;
        return k.size() > s.size() && k.compare(k.size() - s.size(), s.size(), s) == 0;
    };
    return ends(".png") || ends(".jpg") || ends(".jpeg");
}

// ViewCaptureToFile / ViewCaptureToClipboard: the options on the command line, Enter to capture (ToFile then asks for
// the file). A file name typed (ending .png or .jpg) captures at once to it.
class ViewCaptureCommand : public Command {
public:
    explicit ViewCaptureCommand(bool clipboard) : m_clipboard(clipboard), m_set(rememberedCaptureSettings()) {}
    const char* name() const override { return m_clipboard ? "ViewCaptureToClipboard" : "ViewCaptureToFile"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.viewCapture || !ctx.viewSize) return {Step::State::Cancelled, {}, "No viewport to capture."};
        const auto [w, h] = ctx.viewSize();
        if (w < 1 || h < 1) return {Step::State::Cancelled, {}, "No viewport to capture."};
        m_width = w, m_height = h;
        if (!args.empty()) return text(ctx, args);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_field || m_askingFile) {
                m_field = 0;
                m_askingFile = false;
                return cont(prompt());
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_field) {
                m_field = 0;
                return cont(prompt());
            }
            if (m_askingFile) return cont(prompt(), "Type a file name ending .png or .jpg.");
            return capture(ctx);
        }
        if (in.kind != Input::Kind::Text) return cont(prompt());
        return text(ctx, in.text);
    }

private:
    enum Field { None = 0, Width, Height, Scale };

    Prompt prompt() const
    {
        Prompt p;
        if (m_askingFile) {
            p.text = "File name to save (.png or .jpg)";
            return p;
        }
        if (m_field) {
            p.text = m_field == Width    ? "Width in pixels <" + std::to_string(m_width) + ">"
                     : m_field == Height ? "Height in pixels <" + std::to_string(m_height) + ">"
                                         : "Scale, 1 to 4 <" + std::to_string(m_set.scale) + ">";
            return p;
        }
        p.text = m_clipboard ? "Press Enter to copy the view to the clipboard" : "Press Enter to save the view to a file";
        p.options.push_back({"Width", std::to_string(m_width)});
        p.options.push_back({"Height", std::to_string(m_height)});
        p.options.push_back({"Scale", std::to_string(m_set.scale)});
        p.options.push_back({"TransparentBackground", m_set.transparent ? "Yes" : "No"});
        p.options.push_back({"DrawGrid", m_set.grid ? "Yes" : "No"});
        p.options.push_back({"DrawAxes", m_set.axes ? "Yes" : "No"});
        return p;
    }

    // A number for a field; empty when taken, else what is wrong.
    std::string setField(int f, const std::string& value)
    {
        const auto n = parseNumber(value);
        if (!n || *n != std::floor(*n)) return "Type a whole number.";
        if (f == Scale) {
            if (*n < 1 || *n > 4) return "The scale is 1 to 4.";
            m_set.scale = int(*n);
            return {};
        }
        if (*n < 1 || *n > 10000) return "Type a size from 1 to 10000 pixels.";
        (f == Width ? m_width : m_height) = int(*n);
        return {};
    }

    Step text(CommandContext& ctx, const std::string& t)
    {
        if (m_askingFile || imageName(t)) {
            std::string path = t;
            if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
            if (!imageName(path)) return cont(prompt(), "Type a file name ending .png or .jpg.");
            return save(ctx, path);
        }
        if (m_field) {
            const std::string why = setField(m_field, t);
            if (!why.empty()) return cont(prompt(), why);
            m_field = 0;
            return cont(prompt());
        }
        // Several words at once (a macro): "Width=1920 Height=1080 Scale=2".
        if (t.find(' ') != std::string::npos) {
            size_t at = 0;
            Step last = cont(prompt());
            while (at < t.size()) {
                const size_t sp = t.find(' ', at);
                const std::string word = t.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
                at = sp == std::string::npos ? t.size() : sp + 1;
                if (word.empty()) continue;
                last = text(ctx, word);
                if (last.state != Step::State::Continue) return last;
            }
            return last;
        }
        // "Width=1920" in one.
        const size_t eq = t.find('=');
        const std::string name = eq == std::string::npos ? t : t.substr(0, eq);
        const std::string value = eq == std::string::npos ? std::string() : t.substr(eq + 1);
        struct Num {
            const char* name;
            int field;
        };
        for (const Num& n : {Num{"Width", Width}, Num{"Height", Height}, Num{"Scale", Scale}})
            if (isOption(name, n.name)) {
                if (value.empty()) {
                    m_field = n.field;
                    return cont(prompt());
                }
                const std::string why = setField(n.field, value);
                return cont(prompt(), why);
            }
        struct Flag {
            const char* name;
            bool* on;
        };
        for (const Flag& f : {Flag{"TransparentBackground", &m_set.transparent}, Flag{"DrawGrid", &m_set.grid},
                              Flag{"DrawAxes", &m_set.axes}})
            if (isOption(name, f.name)) {
                const std::string v = key(value);
                *f.on = value.empty() ? !*f.on : (v == "yes" || v == "y" || v == "true" || v == "on" || v == "1");
                return cont(prompt());
            }
        return cont(prompt(), "Unknown input: \"" + t + "\"");
    }

    Step capture(CommandContext& ctx)
    {
        if (m_clipboard) return save(ctx, {});
        if (ctx.askImageFile && ctx.windows()) {
            const auto path = ctx.askImageFile("view.png");
            if (!path) return {Step::State::Cancelled, {}, {}};
            return save(ctx, *path);
        }
        m_askingFile = true;
        return cont(prompt());
    }

    Step save(CommandContext& ctx, const std::string& path)
    {
        ViewCaptureRequest r;
        r.width = m_width, r.height = m_height, r.scale = m_set.scale;
        r.transparent = m_set.transparent, r.grid = m_set.grid, r.axes = m_set.axes;
        r.clipboard = m_clipboard;
        r.path = path;
        const std::string why = ctx.viewCapture(r);
        if (!why.empty()) return {Step::State::Cancelled, {}, why};
        rememberedCaptureSettings() = m_set;
        const std::string size = std::to_string(m_width * m_set.scale) + " x " + std::to_string(m_height * m_set.scale);
        return done(m_clipboard ? "A " + size + " picture of the view is on the clipboard." : "Saved a " + size + " picture of the view: " + path);
    }

    bool m_clipboard;
    ViewCaptureSettings m_set;
    int m_width = 0, m_height = 0;
    int m_field = None;
    bool m_askingFile = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Isometric", dn::IsometricCommand("Isometric", std::string()))
DN_COMMAND("NortheastView", dn::IsometricCommand("NortheastView", "northeast"))
DN_COMMAND("NorthwestView", dn::IsometricCommand("NorthwestView", "northwest"))
DN_COMMAND("SoutheastView", dn::IsometricCommand("SoutheastView", "southeast"))
DN_COMMAND("Southwestview", dn::IsometricCommand("Southwestview", "southwest"))
DN_COMMAND("OneView", dn::ViewLayoutCommand("OneView", "oneview", "No viewport to do that in."))
DN_COMMAND("CloseViewport", dn::ViewLayoutCommand("CloseViewport", "closeviewport",
                                                  "This is the only viewport open; it stays (4View brings the others back)."))
DN_COMMAND("Zoom1To1", dn::ViewLayoutCommand("Zoom1To1", "zoom1to1", "No viewport, or the screen's size is unknown."))
DN_COMMAND("ViewCaptureToFile", dn::ViewCaptureCommand(false))
DN_COMMAND("ViewCaptureToClipboard", dn::ViewCaptureCommand(true))

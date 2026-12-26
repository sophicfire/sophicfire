// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71B (docs/commands/batch71_blender_unreal.md, "71B"): LiveExport, the live sync folder turned on and off
// (core/LiveExport.h does the work; the window writes each round as changes settle).
//   LiveExport Folder=/whole/path [Format=Usd|Gltf] [Scope=Selected|Layer|All] [Layer=name] [Quality=...]   on
//   LiveExport Off                                                                                           off
//   LiveExport Status                                                                                        the line
// Typed alone it asks for the folder (or, when it is on, says so and offers Off). Not an undo step.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

#include "core/Command.h"
#include "core/FullPath.h"
#include "core/LiveExport.h"

namespace dn {

namespace {

// Remembered between runs: each run works on its own copy (m_*) and writes it back when it turns sync on, so two runs
// side by side don't change each other's options (options_5_click_equals_typing).
bool g_usd = true;
LiveScope g_scope = LiveScope::Selected;
int g_quality = 1;
const char* kQuality[3] = {"Coarse", "Medium", "Fine"};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const char* scopeWord(LiveScope s) { return s == LiveScope::Selected ? "Selected" : s == LiveScope::Layer ? "Layer" : "All"; }

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string unquote(std::string t)
{
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    if (t.size() > 1 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    return t;
}

class LiveExportCommand : public Command {
public:
    const char* name() const override { return "LiveExport"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        LiveExport& live = liveExportOf(ctx.doc);
        std::string folder;
        bool off = false, status = false;
        size_t at = 0;
        while (at < args.size()) {
            while (at < args.size() && std::isspace(static_cast<unsigned char>(args[at]))) ++at;
            if (at >= args.size()) break;
            if (isFullPath(std::string_view(args).substr(at)) || args[at] == '~' || args[at] == '"') {  // a bare path: the rest of the line
                folder = unquote(args.substr(at));
                break;
            }
            // A word, or Name=Value with the value in quotes when it holds spaces (Layer="构件 Parts").
            size_t end = args.find(' ', at);
            if (end == std::string::npos) end = args.size();
            std::string word = args.substr(at, end - at);
            const size_t eq = word.find('=');
            if (eq != std::string::npos && eq + 1 < word.size() && word[eq + 1] == '"') {
                const size_t q = args.find('"', at + eq + 2);
                end = q == std::string::npos ? args.size() : q + 1;
                word = word.substr(0, eq + 1) + unquote(args.substr(at + eq + 1, end - at - eq - 1));
            }
            at = end;
            if (eq != std::string::npos && lower(word.substr(0, eq)) == "folder") {
                folder = word.substr(eq + 1);
                continue;
            }
            const std::string l = lower(word);
            if (l == "off" || l == "stop") off = true;
            else if (l == "status") status = true;
            else if (l == "on") {
            } else {
                std::string why;
                if (!option(word, why)) return {Step::State::Cancelled, {}, why};
            }
        }
        if (off) return turnOff(live);
        if (status) return {Step::State::Done, {}, live.status()};
        if (!folder.empty()) {
            // Card 77N: the options typed after the folder (Folder=/x Format=Gltf Scope=All) are given after start, one by
            // one: the folder waits for them. It went on at once with the remembered ones and said they were not used.
            if (ctx.optionsWaiting) {
                m_folder = folder;
                Prompt p = prompt(live);
                p.enterAfterOptions = true;
                return cont(p);
            }
            return turnOn(ctx, live, folder);
        }
        return cont(prompt(live));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        LiveExport& live = liveExportOf(ctx.doc);
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter && !m_folder.empty()) return turnOn(ctx, live, m_folder);
        if (in.kind == Input::Kind::Enter) return {Step::State::Done, {}, live.status()};
        if (in.kind != Input::Kind::Text) return cont(prompt(live));
        const std::string t = unquote(in.text);
        const std::string l = lower(t);
        if (l == "off" || l == "stop") return turnOff(live);
        if (l == "status") return {Step::State::Done, {}, live.status()};
        if (!t.empty() && (isFullPath(t) || t[0] == '~')) return turnOn(ctx, live, t);
        // Folder= is given like the other options typed with the name (the command line, an AI client): with more of them
        // to come it waits for the last, so that Format and Scope typed after it are used.
        if (l.rfind("folder=", 0) == 0) {
            m_folder = unquote(t.substr(7));
            return ctx.optionsWaiting ? cont(prompt(live)) : turnOn(ctx, live, m_folder);
        }
        std::string why;
        if (!option(t, why)) return m_folder.clear(), cont(prompt(live), why);
        if (!m_folder.empty() && !ctx.optionsWaiting) return turnOn(ctx, live, m_folder);
        return cont(prompt(live));
    }

private:
    std::string m_folder;  // card 77N: the folder typed on the line, while its options are given
    std::string m_layer;
    bool m_usd = g_usd;
    LiveScope m_scope = g_scope;
    int m_quality = g_quality;

    Prompt prompt(const LiveExport& live) const
    {
        Prompt p;
        p.text = live.on() ? live.status() + " Off stops it; a folder's whole path starts again there; Enter keeps it"
                           : "Folder to keep in step for Blender and Unreal (its whole path)";
        p.options.push_back({"Format", m_usd ? "Usd" : "Gltf"});
        p.options.push_back({"Scope", scopeWord(m_scope)});
        if (m_scope == LiveScope::Layer) p.options.push_back({"Layer", m_layer});
        p.options.push_back({"Quality", kQuality[m_quality]});
        if (live.on()) p.options.push_back({"Off", ""});
        return p;
    }

    // Name=Value, or a name alone (Format flips, Scope and Quality step on).
    bool option(const std::string& text, std::string& why)
    {
        const size_t eq = text.find('=');
        const std::string n = lower(text.substr(0, eq));
        const std::string v = eq == std::string::npos ? std::string() : unquote(text.substr(eq + 1));
        const std::string lv = lower(v);
        if (n == "format") {
            if (v.empty()) return m_usd = !m_usd, true;
            if (lv == "usd" || lv == "usda") return m_usd = true, true;
            if (lv == "gltf" || lv == "glb") return m_usd = false, true;
            return why = "Format is Usd (a root .usda referencing one .usda per object) or Gltf (one .glb per object).", false;
        }
        if (n == "scope") {
            if (v.empty()) return m_scope = LiveScope((int(m_scope) + 1) % 3), true;
            if (lv.rfind("sel", 0) == 0) return m_scope = LiveScope::Selected, true;
            if (lv.rfind("lay", 0) == 0) return m_scope = LiveScope::Layer, true;
            if (lv == "all" || lv == "shown") return m_scope = LiveScope::All, true;
            return why = "Scope is Selected (the objects selected now), Layer (a layer and its sublayers, Layer=name) or All (every shown object).", false;
        }
        if (n == "layer") {
            if (v.empty()) return why = "Layer=name: the layer to follow (its sublayers too).", false;
            m_layer = v;
            m_scope = LiveScope::Layer;
            return true;
        }
        if (n == "quality") {
            if (v.empty()) return m_quality = (m_quality + 1) % 3, true;
            for (int q = 0; q < 3; ++q)
                if (lower(kQuality[q]).rfind(lv, 0) == 0 || v == std::to_string(q)) return m_quality = q, true;
            return why = "Quality is Coarse, Medium or Fine.", false;
        }
        why = "Unknown option: " + text.substr(0, eq) + " (Folder, Format, Scope, Layer, Quality; Off, Status).";
        return false;
    }

    Step turnOff(LiveExport& live)
    {
        if (!live.on()) return {Step::State::Done, {}, "Live sync was not on."};
        const std::string folder = live.settings().folder;
        live.stop();
        return {Step::State::Done, {}, "Live sync off: nothing more is written to " + folder + " (its files stay)."};
    }

    Step turnOn(CommandContext& ctx, LiveExport& live, std::string folder)
    {
        if (folder.rfind("~/", 0) == 0)
            if (const char* home = std::getenv("HOME")) folder = std::string(home) + folder.substr(1);
        LiveExportSettings s;
        s.folder = folder;
        s.usd = m_usd;
        s.scope = m_scope;
        s.layer = m_layer;
        if (s.scope == LiveScope::Layer && s.layer.empty()) return {Step::State::Cancelled, {}, "Scope=Layer needs Layer=name."};
        if (s.scope == LiveScope::Selected) s.ids = ctx.doc.selected();
        s.exportOptions.quality = m_quality;
        g_usd = m_usd, g_scope = m_scope, g_quality = m_quality;  // remembered for the next run
        std::string why;
        if (!live.start(ctx.doc, s, why)) return {Step::State::Cancelled, {}, why};
        std::string msg = live.status();
        msg += s.usd ? " Unreal: open " + live.rootFile() + " in its USD Stage (it reloads when the files change); Blender: File > Import > Universal Scene Description."
                     : " Blender or Unreal: import the .glb files in " + live.settings().folder + "/objects (" + "sophicfire_live.json lists them and what changed).";
        msg += " LiveExport Off stops it.";
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("LiveExport", dn::LiveExportCommand())

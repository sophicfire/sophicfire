// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71A (docs/commands/batch71_blender_unreal.md, "71A"): ExportGltf (.glb, .gltf) and ExportUsd (.usda, .usdz). The
// selected objects (or select them, then Enter), then the file's whole path typed on the command line; options as
// Name=Value. The writing and the read-back check are core/SceneExport.h's.

#include <algorithm>
#include <cctype>
#include <string>

#include "core/Command.h"
#include "core/SceneExport.h"

namespace dn {

namespace {

// Remembered between runs, as Mesh's: each run works on its own copy (m_*) and writes it back when it exports, so
// two runs side by side don't change each other's options (options_5_click_equals_typing).
int g_quality = 1;
bool g_subdCage = true, g_curves = false;
bool g_textures = true;  // card UVMAT
const char* kQuality[3] = {"Coarse", "Medium", "Fine"};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool yes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "y" || l == "true" || l == "on" || l == "1";
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

class SceneExportCommand : public Command {
public:
    explicit SceneExportCommand(bool usd) : m_usd(usd) {}
    const char* name() const override { return m_usd ? "ExportUsd" : "ExportGltf"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string rest = args;
        // Options and a path typed after the name ("ExportUsd SubD=Mesh /tmp/a.usda").
        std::string path;
        size_t at = 0;
        while (at < rest.size()) {
            while (at < rest.size() && std::isspace(static_cast<unsigned char>(rest[at]))) ++at;
            if (at >= rest.size()) break;
            size_t end;
            std::string word;
            if (rest[at] == '"') {
                end = rest.find('"', at + 1);
                if (end == std::string::npos) end = rest.size();
                word = rest.substr(at + 1, end - at - 1);
                at = end + 1;
            } else if (rest.find('=', at) != std::string::npos && rest.find('=', at) < rest.find(' ', at) && std::isalpha(static_cast<unsigned char>(rest[at]))) {
                end = rest.find(' ', at);
                if (end == std::string::npos) end = rest.size();
                word = rest.substr(at, end - at);
                at = end;
                std::string why;
                if (!option(word, why)) return {Step::State::Cancelled, {}, why};
                continue;
            } else {
                word = rest.substr(at);  // a path: the rest of the line (it may hold spaces)
                while (!word.empty() && std::isspace(static_cast<unsigned char>(word.back()))) word.pop_back();
                at = rest.size();
            }
            path = word;
        }
        if (!path.empty()) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected: select the objects to export first."};
            return run(ctx, path);
        }
        if (!ctx.doc.selected().empty()) return askFile();
        return cont(selectPrompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string t = in.text;
            if (t.size() > 1 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
            std::string why;
            if (isOptionWord(t) || (t.find('=') != std::string::npos && std::isalpha(static_cast<unsigned char>(t[0])) && t.find('/') == std::string::npos)) {
                if (!option(t, why)) return cont(current(), why);
                return cont(current());
            }
            if (!m_askFile) return cont(current(), "Select objects, then press Enter; then type the file's path.");
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected: nothing exported."};
            return run(ctx, t);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_askFile) return {Step::State::Cancelled, {}, "No file given: nothing exported."};
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected: nothing exported."};
            return askFile();
        }
        return cont(current());
    }

private:
    bool m_usd;
    bool m_askFile = false;
    int m_quality = g_quality;
    bool m_subdCage = g_subdCage, m_curves = g_curves;
    bool m_textures = g_textures;

    const char* endings() const { return m_usd ? ".usda or .usdz" : ".glb or .gltf"; }

    void addOptions(Prompt& p) const
    {
        p.options.push_back({"Quality", kQuality[m_quality]});
        p.options.push_back({"Textures", m_textures ? "Yes" : "No"});  // card UVMAT: texture coordinates and the materials' images
        if (m_usd) {
            p.options.push_back({"SubD", m_subdCage ? "Cage" : "Mesh"});
            p.options.push_back({"Curves", m_curves ? "Yes" : "No"});
        }
    }
    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = "Select objects to export. Press Enter when done";
        p.selectObjects = true;
        addOptions(p);
        return p;
    }
    Prompt filePrompt() const
    {
        Prompt p;
        p.text = std::string("File to export to (its whole path, ending ") + endings() + ")";
        addOptions(p);
        return p;
    }
    Prompt current() const { return m_askFile ? filePrompt() : selectPrompt(); }
    Step askFile()
    {
        m_askFile = true;
        return cont(filePrompt());
    }

    bool isOptionWord(const std::string& t) const
    {
        const std::string l = lower(t);
        return l == "quality" || l == "textures" || (m_usd && (l == "subd" || l == "curves"));
    }

    // Name=Value, or a name alone (Quality steps on, SubD and Curves flip).
    bool option(const std::string& text, std::string& why)
    {
        const size_t eq = text.find('=');
        const std::string n = lower(text.substr(0, eq));
        const std::string v = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (n == "quality") {
            if (v.empty()) return m_quality = (m_quality + 1) % 3, true;
            for (int q = 0; q < 3; ++q)
                if (lower(kQuality[q]).rfind(lower(v), 0) == 0 || v == std::to_string(q)) return m_quality = q, true;
            return why = "Quality is Coarse, Medium or Fine.", false;
        }
        if (n == "textures") {
            m_textures = v.empty() ? !m_textures : yes(v);
            return true;
        }
        if (m_usd && n == "subd") {
            if (v.empty()) return m_subdCage = !m_subdCage, true;
            if (lower(v).rfind("c", 0) == 0) return m_subdCage = true, true;
            if (lower(v).rfind("m", 0) == 0 || lower(v).rfind("s", 0) == 0) return m_subdCage = false, true;
            return why = "SubD is Cage (the control net, marked catmullClark) or Mesh (subdivided).", false;
        }
        if (m_usd && n == "curves") {
            m_curves = v.empty() ? !m_curves : yes(v);
            return true;
        }
        why = "Unknown option: " + text.substr(0, eq) + (m_usd ? " (Quality, Textures, SubD, Curves)." : " (Quality, Textures).");
        return false;
    }

    Step run(CommandContext& ctx, const std::string& path)
    {
        const auto f = sceneFormatOf(path);
        if (!f || (m_usd != (*f == SceneFormat::Usda || *f == SceneFormat::Usdz)))
            return cont(filePrompt(), std::string(name()) + " writes " + endings() + " files: give the path with one of those endings.");
        SceneExportOptions o;
        o.quality = m_quality;
        o.subdCage = m_subdCage;
        o.curves = m_curves;
        o.textures = m_textures;
        g_quality = m_quality, g_subdCage = m_subdCage, g_curves = m_curves, g_textures = m_textures;  // remembered for the next run
        const SceneExportResult r = exportScene(ctx.doc, ctx.doc.selected(), path, o);
        return {r.ok ? Step::State::Done : Step::State::Cancelled, {}, r.report};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ExportGltf", dn::SceneExportCommand(false))
DN_COMMAND("ExportUsd", dn::SceneExportCommand(true))

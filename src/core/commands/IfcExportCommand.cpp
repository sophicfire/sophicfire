// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExportIfc: selected objects (or select them, then Enter) written as IFC4. A block instance is one
// IfcElementAssembly; units follow the document; IfcName / IfcType / IfcDescription user text is kept.

#include <cctype>
#include <string>

#include "core/Command.h"
#include "core/IfcExport.h"

namespace dn {

namespace {

int g_quality = 1;
const char* kQuality[3] = {"Coarse", "Medium", "Fine"};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

class IfcExportCommand : public Command {
public:
    const char* name() const override { return "ExportIfc"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string rest = args;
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
            } else if (rest.find('=', at) != std::string::npos && rest.find('=', at) < rest.find(' ', at) &&
                       std::isalpha(static_cast<unsigned char>(rest[at]))) {
                end = rest.find(' ', at);
                if (end == std::string::npos) end = rest.size();
                word = rest.substr(at, end - at);
                at = end;
                std::string why;
                if (!option(word, why)) return {Step::State::Cancelled, {}, why};
                continue;
            } else {
                word = rest.substr(at);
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
            if (isOptionWord(t) || (t.find('=') != std::string::npos && std::isalpha(static_cast<unsigned char>(t[0])) &&
                                    t.find('/') == std::string::npos && t.find('\\') == std::string::npos)) {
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
    bool m_askFile = false;
    int m_quality = g_quality;

    void addOptions(Prompt& p) const { p.options.push_back({"Quality", kQuality[m_quality]}); }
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
        p.text = "File to export to (its whole path, ending .ifc)";
        addOptions(p);
        return p;
    }
    Prompt current() const { return m_askFile ? filePrompt() : selectPrompt(); }
    Step askFile()
    {
        m_askFile = true;
        return cont(filePrompt());
    }
    bool isOptionWord(const std::string& t) const { return lower(t) == "quality"; }

    bool option(const std::string& text, std::string& why)
    {
        const size_t eq = text.find('=');
        const std::string n = lower(text.substr(0, eq));
        const std::string v = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (n == "quality") {
            if (v.empty()) return m_quality = (m_quality + 1) % 3, true;
            for (int q = 0; q < 3; ++q)
                if (lower(kQuality[q]).rfind(lower(v), 0) == 0 || v == std::to_string(q)) return m_quality = q, true;
            why = "Quality is Coarse, Medium or Fine.";
            return false;
        }
        why = "Unknown option: " + text.substr(0, eq) + " (Quality).";
        return false;
    }

    Step run(CommandContext& ctx, const std::string& path)
    {
        const std::string l = lower(path);
        if (l.size() < 4 || l.compare(l.size() - 4, 4, ".ifc") != 0)
            return cont(filePrompt(), "ExportIfc writes .ifc files: give the path with that ending.");
        g_quality = m_quality;
        std::string report;
        const bool ok = exportIfc(ctx.doc, ctx.doc.selected(), path, m_quality, report);
        return {ok ? Step::State::Done : Step::State::Cancelled, {}, report};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ExportIfc", dn::IfcExportCommand())

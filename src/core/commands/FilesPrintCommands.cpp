// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExportWithOrigin (docs/commands/files_print.md): objects, a base point, then the file (typed after the command, or
// asked for by the window when it has finished). The model is not moved; the exported copies are.
#include <cctype>

#include "core/Command.h"
#include "core/FileOps.h"
#include "core/PointInput.h"

namespace dn {
namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
std::string trim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

class ExportWithOriginCommand : public Command {
public:
    const char* name() const override { return "ExportWithOrigin"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        pendingExportWithOrigin().reset();
        m_path = trim(args);
        if (!ctx.doc.selected().empty()) return takeObjects(ctx);
        return cont(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : takeObjects(ctx);
            return cont(selectPrompt());
        }
        if (m_base) {  // card 77N: the file typed after the base point
            std::string path = trim(in.kind == Input::Kind::Text ? in.text : std::string());
            if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
            if (path.empty()) return cont(filePrompt());
            std::string report;
            if (!exportWithOrigin(ctx.doc, m_ids, *m_base, path, report)) return cancelled(report);
            return done(report);
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        else if (in.kind == Input::Kind::Enter) return cancelled();
        if (!p) return cont(basePrompt(), "Pick the point to put at the origin of the exported file, or type it (x,y,z).");
        ctx.lastPoint = p;
        if (m_path.empty() && ctx.lineWordsLeft > 0) return m_base = *p, cont(filePrompt());  // card 77N: it follows on the line
        if (m_path.empty()) {  // the window asks for the file
            pendingExportWithOrigin() = ExportWithOriginRequest{m_ids, *p};
            return done(std::string());
        }
        std::string report;
        if (!exportWithOrigin(ctx.doc, m_ids, *p, m_path, report)) return cancelled(report);
        return done(report);
    }

private:
    std::vector<ObjectId> m_ids;
    std::string m_path;
    std::optional<ON_3dPoint> m_base;
    static Prompt filePrompt()
    {
        Prompt p;
        p.text = "File to write (its whole path, ending .3dm, .stl or .obj)";
        return p;
    }
    Step takeObjects(CommandContext& ctx)
    {
        m_ids = ctx.doc.selected();
        return cont(basePrompt());
    }
    static Prompt selectPrompt()
    {
        Prompt p;
        p.text = "Select objects to export. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    static Prompt basePrompt()
    {
        Prompt p;
        p.text = "Base point (it goes to the exported file's origin)";
        return p;
    }
};

}  // namespace
}  // namespace dn

DN_COMMAND("ExportWithOrigin", dn::ExportWithOriginCommand())

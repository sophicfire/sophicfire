// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MeshRepair (batch 29B, docs/commands/mcp_ai_round3.md; the panel: docs/commands/views_windows.md): checks the selected
// meshes, says on the command line what is wrong with each and the command that mends it, and shows the MeshRepair
// panel (CommandContext::showPanel). Over MCP the answer is the list; the AI runs the commands it names.
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/ViewImages.h"

namespace dn {

namespace {

std::vector<ObjectId> selectedMeshes(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && ON_Mesh::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

class MeshRepairCommand : public Command {
public:
    const char* name() const override { return "MeshRepair"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedMeshes(ctx.doc).empty()) return run(ctx);
        return {Step::State::Continue, prompt(), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (selectedMeshes(ctx.doc).empty()) return {Step::State::Cancelled, {}, "MeshRepair: no mesh selected."};
            return run(ctx);
        }
        return {Step::State::Continue, prompt(), "Select a mesh, then press Enter."};
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select meshes to check. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        return p;
    }
    static Step run(CommandContext& ctx)
    {
        std::string msg;
        for (ObjectId id : selectedMeshes(ctx.doc)) {
            const Object* o = ctx.doc.find(id);
            const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
            const MeshRepairReport r = meshRepairReport(*m);
            std::string line = "MeshRepair: mesh id " + std::to_string(id) + (o->name.empty() ? "" : " \"" + o->name + "\"") + " (" +
                               std::to_string(r.faces) + (r.faces == 1 ? " face, " : " faces, ") + (r.closed ? "closed" : "open") + "): ";
            const std::vector<RepairStep> steps = repairSteps(r);
            if (steps.empty()) line += "no problems found.";
            for (size_t i = 0; i < steps.size(); ++i) {
                line += (i ? "; " : "") + steps[i].problem;
                if (!steps[i].command.empty())
                    line += " - mend with " + steps[i].command + (steps[i].args.empty() ? "" : " " + steps[i].args);
            }
            if (!steps.empty()) line += ".";
            msg += (msg.empty() ? "" : "\n") + line;
        }
        if (ctx.showPanel) ctx.showPanel("MeshRepair");
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("MeshRepair", dn::MeshRepairCommand())

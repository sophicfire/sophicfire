// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ProjectToCPlaneCommand.h"

#include <algorithm>
#include <cctype>

#include "core/Document.h"
#include "core/ProjectToCPlane.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Kept while the program runs (docs/commands/project_to_cplane.md, item 1); saved when the command finishes.
bool& deleteInput()
{
    static bool d = true;
    return d;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

Prompt ProjectToCPlaneCommand::prompt() const
{
    Prompt p;
    p.text = "Select objects to project to the construction plane. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"DeleteInput", m_delete ? "Yes" : "No"}};
    return p;
}

Step ProjectToCPlaneCommand::start(CommandContext& ctx, const std::string&)
{
    m_delete = deleteInput();
    if (!ctx.doc.selected().empty()) {
        // Batch 27B (docs/commands/mcp_ai_modeling.md): options typed with the name are given first.
        if (!ctx.optionsWaiting) return press(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return {Step::State::Continue, p, {}};
    }
    return {Step::State::Continue, prompt(), {}};
}

Step ProjectToCPlaneCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : press(ctx);
    if (in.kind == Input::Kind::Text && lower(in.text) == "deleteinput") m_delete = !m_delete;
    else if (in.kind == Input::Kind::Text) return {Step::State::Continue, prompt(), "Select objects, then press Enter."};
    return {Step::State::Continue, prompt(), {}};
}

Step ProjectToCPlaneCommand::press(CommandContext& ctx)
{
    Document& doc = ctx.doc;
    const double tol = doc.absoluteTolerance();
    const std::vector<ObjectId> picked = doc.selected();
    std::vector<ObjectId> result;
    size_t skipped = 0, points = 0;
    for (ObjectId id : picked) {
        const Object* o = doc.find(id);
        if (!o) continue;
        std::unique_ptr<ON_Geometry> flat;
        switch (flattenOnto(*o->geometry, ctx.cplane, tol, flat)) {
        case Flattened::Skipped: ++skipped; continue;
        case Flattened::Point: ++points; continue;
        case Flattened::Done: break;
        }
        if (m_delete) {
            doc.replace(id, *flat);
            result.push_back(id);
        } else {
            const int layer = o->layer, linetype = o->linetype;  // (o may move when the copy is added)
            const std::string name = o->name;
            const ON_Color color = o->color;
            if (ObjectId c = doc.add(*flat, layer)) {
                doc.copyAttributes(c, linetype, name, color);
                result.push_back(c);
            }
        }
    }
    std::string msg;
    if (!result.empty()) msg = count(result.size(), "object", "objects") + " projected to the construction plane.";
    if (skipped) msg += (msg.empty() ? "" : " ") + count(skipped, "surface", "surfaces or polysurfaces") + " skipped: use Make2D for an outline.";
    if (points) msg += (msg.empty() ? "" : " ") + count(points, "curve", "curves") + " would become a point: skipped.";
    if (result.empty()) return {Step::State::Cancelled, {}, msg.empty() ? std::string("Nothing to project.") : msg};
    deleteInput() = m_delete;
    doc.setSelection(result);
    return {Step::State::Done, {}, msg};
}

}  // namespace dn

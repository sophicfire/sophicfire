// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtractSrfCommand.h"

#include <algorithm>
#include <cctype>
#include <map>

#include "core/ExtractSrf.h"
#include "core/Picking.h"

namespace dn {

namespace {

bool isOption(const std::string& typed, const char* name)
{
    std::string t = typed, n = name;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !t.empty() && n.rfind(t, 0) == 0;
}
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

Prompt ExtractSrfCommand::prompt() const
{
    Prompt p;
    p.text = "Select faces to extract. Press Enter when done";
    p.pickFaces = true;
    p.options = {{"Copy", m_copy ? "Yes" : "No"}};
    return p;
}

Step ExtractSrfCommand::start(CommandContext& ctx, const std::string&)
{
    // Faces picked before the command (Ctrl+Shift clicks, or MCP select_parts: card N-D, docs/commands/node_editor_gh.md)
    // are the ones it extracts, at once; a single surface has nothing to extract.
    std::string note;
    for (const auto& [id, fi] : ctx.doc.faceParts()) {
        const ON_Brep* b = brepOf(ctx, id);
        if (!b || fi < 0 || fi >= b->m_F.Count()) continue;
        if (b->m_F.Count() < 2) {
            note = "A single surface is one already; nothing to extract from it.";
            continue;
        }
        if (std::find(m_faces.begin(), m_faces.end(), std::make_pair(id, fi)) == m_faces.end()) m_faces.emplace_back(id, fi);
    }
    ctx.doc.clearSelection();
    if (!m_faces.empty()) {
        // Options typed with the name (Copy=Yes) are given first, then it runs.
        if (ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return {Step::State::Continue, p, {}};
        }
        return make(ctx);
    }
    return {Step::State::Continue, prompt(), note};
}

Step ExtractSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "copy")) {
            m_copy = !m_copy;
            return {Step::State::Continue, prompt(), {}};
        }
        return {Step::State::Continue, prompt(), "Unknown input: \"" + in.text + "\""};
    }
    if (in.kind == Input::Kind::Face) {
        const ON_Brep* b = in.object ? brepOf(ctx, in.object) : nullptr;
        if (!b) return {Step::State::Continue, prompt(), {}};
        if (b->m_F.Count() < 2) return {Step::State::Continue, prompt(), "That is a single surface already; nothing to extract."};
        const auto key = std::make_pair(ObjectId(in.object), in.part);
        auto it = std::find(m_faces.begin(), m_faces.end(), key);
        if (it == m_faces.end()) m_faces.push_back(key);
        else m_faces.erase(it);
        return {Step::State::Continue, prompt(), {}};
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Click faces, then press Enter."};
    if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
    return make(ctx);
}

Step ExtractSrfCommand::make(CommandContext& ctx)
{
    std::map<ObjectId, std::vector<int>> byObject;
    for (const auto& [id, fi] : m_faces) byObject[id].push_back(fi);
    std::vector<ObjectId> made;
    for (const auto& [id, faces] : byObject) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = brepOf(ctx, id);
        if (!o || !b) continue;
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        const bool broken = o->broken;  // a broken one's pieces may be broken too: kept, marked
        Extracted e = extractFaces(*b, faces);
        if (!m_copy) {
            // The rest keeps the object (its id, layer and groups); further pieces become objects beside it.
            if (e.rest.empty()) ctx.doc.remove(id);
            else {
                ctx.doc.replace(id, *e.rest[0]);
                for (size_t i = 1; i < e.rest.size(); ++i) ctx.doc.add(*e.rest[i], layer, &frame, broken);
            }
        }
        for (const auto& f : e.faces)
            if (ObjectId nid = ctx.doc.add(*f, layer, &frame, broken)) made.push_back(nid);
    }
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, count(made.size(), "surface", "surfaces") + (m_copy ? " copied out." : " extracted.")};
}

Preview ExtractSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    // The chosen faces' outlines, highlighted.
    Preview pv;
    for (const auto& [id, fi] : m_faces)
        if (const ON_Brep* b = brepOf(ctx, id); b && fi >= 0 && fi < b->m_F.Count()) {
            std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
            if (!one) continue;
            for (int i = 0; i < one->m_E.Count(); ++i)
                if (ON_Curve* c = one->m_E[i].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
        }
    pv.highlight = true;
    return pv;
}

}  // namespace dn

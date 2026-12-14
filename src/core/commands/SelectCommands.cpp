// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SelectCommands.h"

#include <map>
#include <set>

#include "core/ExtractSrf.h"
#include "core/MeshSubDParts.h"
#include "core/SubDEdit.h"
#include "core/KnotEdit.h"
#include "core/Tr.h"

namespace dn {

namespace {
std::string countText(size_t n)
{
    return n == 1 ? tr("%1 object", n) : tr("%1 objects", n);
}
std::string userStringOf(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
// Card 77I (B10, batch58_scores 23): what SelAll leaves out, said so a "select all, delete" that leaves things is not a
// surprise: hidden objects, and those on layers turned off or locked (as in Rhino, they are not selected).
std::string leftOutText(const Document& d)
{
    size_t hidden = 0, offLayer = 0, locked = 0;
    for (const Object& o : d.objects()) {
        if (!o.geometry || d.isSelectable(o) || !d.inSpace(o)) continue;
        if (!d.layerShown(o.layer)) ++offLayer;
        else if (o.hidden) ++hidden;
        else if (o.locked || d.layerLocked(o.layer)) ++locked;
    }
    std::string t;
    auto add = [&t](const std::string& what) { t += (t.empty() ? "" : ", ") + what; };
    if (offLayer) add(tr("%1 on layers turned off", countText(offLayer)));
    if (hidden) add(tr("%1 hidden", countText(hidden)));
    if (locked) add(tr("%1 locked", countText(locked)));
    return t.empty() ? t : " " + tr("Not selected: %1.", t);
}
}  // namespace

const char* SelectionCommand::name() const
{
    switch (m_kind) {
    case Kind::All: return "SelAll";
    case Kind::None: return "SelNone";
    case Kind::Invert: return "Invert";
    case Kind::Cancel: return "Cancel";
    }
    return "";
}

Step SelectionCommand::start(CommandContext& ctx, const std::string&)
{
    Document& d = ctx.doc;
    switch (m_kind) {
    case Kind::All: {
        std::vector<ObjectId> ids;
        for (const Object& o : d.objects())
            if (d.isSelectable(o)) ids.push_back(o.id);
        d.setSelection(ids);
        return {Step::State::Done, {}, tr("%1 selected.", countText(ids.size())) + leftOutText(d)};
    }
    case Kind::Invert: {
        std::vector<ObjectId> ids;
        for (const Object& o : d.objects())
            if (d.isSelectable(o) && !d.isSelected(o.id)) ids.push_back(o.id);
        d.setSelection(ids);
        return {Step::State::Done, {}, tr("%1 selected.", countText(ids.size()))};
    }
    case Kind::None:
    case Kind::Cancel:  // the runner has already cancelled any running command before starting this one
        d.clearSelection();
        d.setSubDParts({});        // picked SubD vertices, edges and faces too (docs/commands/subd_select.md)
        d.clearPointSelection();   // and picked control points
        return {Step::State::Done, {}, {}};
    }
    return {Step::State::Done, {}, {}};
}

Step DeleteCommand::deleteSelected(CommandContext& ctx)
{
    const auto ids = ctx.doc.selected();
    // Card MEM1: the window told once, not once per object (twelve buildings, 1650 objects: 23 s, and the panels' work
    // each time took 600 MB more for a moment).
    // Card 77I (B10, batch58_scores 23): a building BuildingFromMass made keeps its floor areas for the schedule on a
    // layer turned off; deleting the whole building (select all, delete) left them behind, unseen, still counted by
    // read_building. When none of a building's pieces stays on a shown layer, its pieces on layers turned off go too.
    const char* kRun = "mass.building.run";
    std::set<std::string> runs;
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id))
            if (std::string r = userStringOf(*o, kRun); !r.empty()) runs.insert(r);
    ctx.doc.holdNotify(true);
    for (ObjectId id : ids) ctx.doc.remove(id);
    std::vector<ObjectId> dependents;
    if (!runs.empty()) {
        std::set<std::string> kept;
        for (const Object& o : ctx.doc.objects())
            if (ctx.doc.layerShown(o.layer))
                if (std::string r = userStringOf(o, kRun); runs.count(r)) kept.insert(r);
        for (const Object& o : ctx.doc.objects())
            if (!ctx.doc.layerShown(o.layer))
                if (std::string r = userStringOf(o, kRun); runs.count(r) && !kept.count(r)) dependents.push_back(o.id);
        for (ObjectId id : dependents) ctx.doc.remove(id);
    }
    ctx.doc.holdNotify(false);
    std::string said = tr("%1 deleted.", countText(ids.size()));
    if (!dependents.empty())
        said += " " + tr("With them %1 of the deleted building on its layer turned off (its floor areas for the schedule).", countText(dependents.size()));
    return {Step::State::Done, {}, said};
}

Step DeleteCommand::deleteFaces(CommandContext& ctx)
{
    std::map<ObjectId, std::vector<int>> byObject;
    for (const auto& [id, fi] : ctx.doc.faceParts()) byObject[id].push_back(fi);
    ctx.doc.clearSelection();
    size_t removed = 0;
    for (const auto& [id, faces] : byObject) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        const bool broken = o->broken;
        Extracted e = extractFaces(*b, faces);
        removed += e.faces.size();
        // What is left keeps the object (its id, layer and groups); further pieces become objects beside it.
        if (e.rest.empty()) ctx.doc.remove(id);
        else {
            ctx.doc.replace(id, *e.rest[0]);
            for (size_t i = 1; i < e.rest.size(); ++i) ctx.doc.add(*e.rest[i], layer, &frame, broken);
        }
    }
    if (!removed) return {Step::State::Cancelled, {}, {}};
    return {Step::State::Done, {}, std::to_string(removed) + (removed == 1 ? " face deleted." : " faces deleted.")};
}

Step DeleteCommand::deletePoints(CommandContext& ctx)
{
    int removed = 0;
    double deviation = 0;
    std::string note;
    bool rows = false;
    const double tol = ctx.doc.absoluteTolerance();
    for (const auto& [id, indices] : ctx.doc.selectedPoints()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        DeletedPoints d = deleteControlPoints(*o->geometry, indices, tol);
        if (!d.why.empty()) note = d.why;
        if (!d.geometry) continue;
        rows = rows || ON_Brep::Cast(o->geometry.get());
        ctx.doc.replace(id, *d.geometry);
        removed += d.removed;
        deviation = std::max(deviation, d.deviation);
    }
    ctx.doc.clearPointSelection();
    if (!removed) return {Step::State::Cancelled, {}, note};
    std::string msg = "Deleted " + std::to_string(removed) + (rows ? " row" : " control point") + (removed == 1 ? "." : "s.");
    msg += " Maximum deviation " + lengthText(ctx.doc, deviation, 4) + ".";
    if (!note.empty()) msg += " " + note;
    return {Step::State::Done, {}, msg};
}

Step DeleteCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return deleteSelected(ctx);
    // SubD parts picked on their own (docs/commands/subd_select.md): faces out, edges dissolved.
    if (ctx.doc.hasSubDParts()) {
        const std::string said = deleteSubDParts(ctx.doc);
        return {said.empty() ? Step::State::Cancelled : Step::State::Done, {}, said};
    }
    // Batch 30C (docs/commands/ai_native_schema.md): a mesh's faces picked on their own: only they go.
    if (const auto faces = ctx.doc.meshFaceParts(); !faces.empty()) {
        const std::string said = deleteMeshFaces(ctx.doc, faces);
        return {said.empty() ? Step::State::Cancelled : Step::State::Done, {}, said};
    }
    // Card N-D (docs/commands/node_editor_gh.md): faces of polysurfaces picked on their own (Ctrl+Shift clicks, MCP
    // select_parts): only they go; the rest stays, open where they were.
    if (!ctx.doc.faceParts().empty()) return deleteFaces(ctx);
    if (ctx.doc.hasSelectedPoints()) return deletePoints(ctx);
    Prompt p;
    p.text = "Select objects to delete. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step DeleteCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return deleteSelected(ctx);
    }
    Prompt p;
    p.text = "Select objects to delete. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, "Select objects in a viewport, then press Enter."};
}

Step ZoomSelectedCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return {Step::State::Done, {}, {}};
    Prompt p;
    p.text = "Select objects to zoom to. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step ZoomSelectedCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return {Step::State::Done, {}, {}};
    }
    Prompt p;
    p.text = "Select objects to zoom to. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, "Select objects in a viewport, then press Enter."};
}

}  // namespace dn

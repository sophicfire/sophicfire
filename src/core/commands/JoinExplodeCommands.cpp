// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "JoinExplodeCommands.h"

#include "core/Blocks.h"

#include "core/CurveTools.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {
std::string curves(size_t n) { return std::to_string(n) + (n == 1 ? " curve" : " curves"); }
}  // namespace

const char* JoinExplodeCommand::name() const
{
    switch (m_kind) {
    case Kind::Join: return "Join";
    case Kind::JoinCopy: return "JoinCopy";
    case Kind::Explode: return "Explode";
    }
    return "";
}

Prompt JoinExplodeCommand::prompt() const
{
    Prompt p;
    p.text = m_kind == Kind::Explode ? "Select curves, polysurfaces or block instances to explode. Press Enter when done"
                                     : "Select curves or surfaces to join. Press Enter when done";
    p.selectObjects = true;
    return p;
}

Step JoinExplodeCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    return {Step::State::Continue, prompt(), {}};
}

Step JoinExplodeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }
    return {Step::State::Continue, prompt(), "Select curves in a viewport, then press Enter."};
}

Step JoinExplodeCommand::run(CommandContext& ctx)
{
    std::vector<ObjectId> curveIds, surfaceIds, meshIds, blockIds;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id)) {
            if (instanceRef(*o)) blockIds.push_back(id);  // block instances (docs/commands/blocks.md)
            else if (ON_Curve::Cast(o->geometry.get())) curveIds.push_back(id);
            else if (ON_Brep::Cast(o->geometry.get())) surfaceIds.push_back(id);
            else if (ON_Mesh::Cast(o->geometry.get())) meshIds.push_back(id);
        }
    // Join: meshes too, put together into one mesh (nothing welded: Weld does that after, inside the one mesh).
    // Batch 29B (docs/commands/mcp_ai_round3.md): JoinCopy the same, keeping the meshes it joined.
    if ((m_kind == Kind::Join || m_kind == Kind::JoinCopy) && meshIds.size() >= 2) {
        const Object* first = ctx.doc.find(meshIds[0]);
        ON_Mesh joined(*ON_Mesh::Cast(first->geometry.get()));
        for (size_t i = 1; i < meshIds.size(); ++i) joined.Append(*ON_Mesh::Cast(ctx.doc.find(meshIds[i])->geometry.get()));
        const int layer = first->layer;
        const ON_Plane frame = first->frame;
        std::vector<ObjectId> made;
        if (ObjectId nid = ctx.doc.add(joined, layer, &frame)) {
            made.push_back(nid);
            if (m_kind == Kind::Join)
                for (ObjectId id : meshIds) ctx.doc.remove(id);
        }
        std::string msg = std::to_string(meshIds.size()) +
                          (m_kind == Kind::Join ? " meshes joined into one" : " meshes joined into one copy, the originals kept") +
                          " (Weld joins their vertices where they meet).";
        if (curveIds.size() >= 2) msg += " " + join(ctx, curveIds, made);
        if (surfaceIds.size() >= 2) msg += " " + joinSurfaces(ctx, surfaceIds, made);
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, msg};
    }
    // Explode on block instances: each replaced by what its block holds, one level (docs/commands/blocks.md).
    std::vector<ObjectId> fromBlocks;
    if (m_kind == Kind::Explode)
        for (ObjectId id : blockIds) {
            const auto parts = explodeInstance(ctx.doc, id);
            fromBlocks.insert(fromBlocks.end(), parts.begin(), parts.end());
        }
    const std::string blockMsg = blockIds.empty() || m_kind != Kind::Explode
                                     ? std::string()
                                     : std::to_string(blockIds.size()) + (blockIds.size() == 1 ? " block instance" : " block instances") +
                                           " exploded into " + std::to_string(fromBlocks.size()) + " objects.";
    if (m_kind == Kind::Explode && !blockIds.empty() && curveIds.empty() && surfaceIds.empty()) {
        ctx.doc.setSelection(fromBlocks);
        return {Step::State::Done, {}, blockMsg};
    }
    if (curveIds.empty() && surfaceIds.empty())
        return {Step::State::Done, {}, meshIds.size() == 1 ? "Select at least two meshes to join." : "No curves, surfaces or meshes selected."};
    // Curves with curves and surfaces with surfaces, in one go.
    std::vector<ObjectId> made;
    std::string msg;
    auto add = [&](const std::string& part) {
        if (!part.empty()) msg += (msg.empty() ? "" : " ") + part;
    };
    if (m_kind == Kind::Explode) {
        add(blockMsg);
        made.insert(made.end(), fromBlocks.begin(), fromBlocks.end());
        if (!curveIds.empty()) add(explode(ctx, curveIds, made));
        if (!surfaceIds.empty()) add(explodeSurfaces(ctx, surfaceIds, made));
        // Objects with nothing to split but held in a group (TextObject's letters) were taken out of it instead.
        if (!m_ungrouped.empty()) {
            made.insert(made.end(), m_ungrouped.begin(), m_ungrouped.end());
            const size_t k = m_ungrouped.size();
            add(std::to_string(k) + (k == 1 ? " object" : " objects") + " taken out of " + (k == 1 ? "its group." : "their group."));
        }
    } else {
        if (curveIds.size() == 1 && surfaceIds.empty()) return {Step::State::Done, {}, "Select at least two curves to join."};
        if (curveIds.size() >= 2) add(join(ctx, curveIds, made));
        if (surfaceIds.size() >= 2) add(joinSurfaces(ctx, surfaceIds, made));
        else if (surfaceIds.size() == 1 && curveIds.size() < 2) add("Select at least two surfaces to join.");
    }
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, msg};
}

std::string JoinExplodeCommand::explode(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& pieces)
{
    const double tol = ctx.doc.absoluteTolerance();
    size_t exploded = 0, kept = 0, before = pieces.size();
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        auto parts = explodeCurve(*ON_Curve::Cast(o->geometry.get()), tol);
        if (parts.size() < 2) {
            // Nothing to split, but held in a group (TextObject's letters): the group is what is taken apart.
            if (!o->groups.empty()) {
                ctx.doc.setGroups(id, {});
                m_ungrouped.push_back(id);
            } else {
                ++kept;
            }
            continue;
        }
        const int layer = o->layer;
        const ON_Plane frame = o->frame;  // the pieces keep the curve's direction
        ctx.doc.remove(id);
        for (const auto& p : parts)
            if (ObjectId nid = ctx.doc.add(*p, layer, &frame)) pieces.push_back(nid);
        ++exploded;
    }
    std::string msg;
    if (exploded) msg = curves(exploded) + " exploded into " + std::to_string(pieces.size() - before) + " pieces.";
    if (kept) msg += std::string(msg.empty() ? "" : " ") + curves(kept) + (kept == 1 ? " has" : " have") +
                     " only one piece and could not be exploded.";
    return msg;
}

std::string JoinExplodeCommand::explodeSurfaces(CommandContext& ctx, const std::vector<ObjectId>& ids,
                                                std::vector<ObjectId>& pieces)
{
    size_t exploded = 0, single = 0, before = pieces.size();
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        auto faces = explodeBrep(*ON_Brep::Cast(o->geometry.get()), o->broken);
        if (faces.size() < 2) {
            // Nothing to split, but held in a group (TextObject's letters): the group is what is taken apart.
            if (!o->groups.empty()) {
                ctx.doc.setGroups(id, {});
                m_ungrouped.push_back(id);
            } else {
                ++single;
            }
            continue;
        }
        const int layer = o->layer;
        const ON_Plane frame = o->frame;  // every face keeps the object's direction
        const bool broken = o->broken;    // a broken one's broken faces stay, marked (its good ones become good objects)
        ctx.doc.remove(id);
        for (const auto& f : faces)
            if (ObjectId nid = ctx.doc.add(*f, layer, &frame, broken)) pieces.push_back(nid);
        ++exploded;
    }
    std::string msg;
    const size_t n = pieces.size() - before;
    if (exploded)
        msg = std::to_string(exploded) + (exploded == 1 ? " polysurface" : " polysurfaces") + " exploded into " +
              std::to_string(n) + (n == 1 ? " surface." : " surfaces.");
    if (single)
        msg += std::string(msg.empty() ? "" : " ") + std::to_string(single) +
               (single == 1 ? " surface has only one face." : " surfaces have only one face.");
    return msg;
}

std::string JoinExplodeCommand::join(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& made)
{
    std::vector<const ON_Curve*> input;
    for (ObjectId id : ids) input.push_back(ON_Curve::Cast(ctx.doc.find(id)->geometry.get()));
    JoinResult r = joinCurves(input, ctx.doc.absoluteTolerance());

    std::vector<bool> joined(ids.size(), false);
    size_t closed = 0, count = 0;
    for (size_t k = 0; k < r.curves.size(); ++k) {
        const Object* firstInput = ctx.doc.find(ids[size_t(r.used[k][0])]);
        const int layer = firstInput->layer;
        const ON_Plane frame = firstInput->frame;  // the joined curve takes the first input's direction
        if (ObjectId nid = ctx.doc.add(*r.curves[k], layer, &frame)) {
            made.push_back(nid);
            ++count;
            closed += r.curves[k]->IsClosed() ? 1 : 0;
            for (int i : r.used[k]) joined[size_t(i)] = true;
        }
    }
    size_t inputsJoined = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!joined[i]) continue;
        ++inputsJoined;
        if (m_kind == Kind::Join) ctx.doc.remove(ids[i]);  // JoinCopy keeps the originals
    }
    if (!count) return "No curves could be joined: their ends do not meet.";
    std::string msg = curves(inputsJoined) + " joined into " + curves(count);
    if (closed) msg += " (" + std::to_string(closed) + " closed)";
    msg += ".";
    if (const size_t left = ids.size() - inputsJoined) msg += " " + curves(left) + " not joined.";
    return msg;
}

std::string JoinExplodeCommand::joinSurfaces(CommandContext& ctx, const std::vector<ObjectId>& ids,
                                             std::vector<ObjectId>& made)
{
    std::vector<const ON_Brep*> input;
    for (ObjectId id : ids) input.push_back(ON_Brep::Cast(ctx.doc.find(id)->geometry.get()));
    JoinBrepsResult r = joinBreps(input, ctx.doc.absoluteTolerance());
    std::vector<bool> joined(ids.size(), false);
    size_t solids = 0, count = 0;
    for (size_t k = 0; k < r.breps.size(); ++k) {
        const Object* firstInput = ctx.doc.find(ids[size_t(r.used[k][0])]);
        const int layer = firstInput->layer;
        const ON_Plane frame = firstInput->frame;
        if (ObjectId nid = ctx.doc.add(*r.breps[k], layer, &frame)) {
            made.push_back(nid);
            ++count;
            solids += r.breps[k]->IsSolid() ? 1 : 0;
            for (int i : r.used[k]) joined[size_t(i)] = true;
        }
    }
    size_t inputsJoined = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!joined[i]) continue;
        ++inputsJoined;
        if (m_kind == Kind::Join) ctx.doc.remove(ids[i]);
    }
    auto surfaces = [](size_t n) { return std::to_string(n) + (n == 1 ? " surface" : " surfaces"); };
    std::string msg = count ? surfaces(inputsJoined) + " joined into " + std::to_string(count) +
                                  (count == 1 ? " polysurface" : " polysurfaces") +
                                  (solids ? " (" + std::to_string(solids) + " closed)" : std::string()) + "."
                            : "No surfaces could be joined: no edges meet end to end.";
    if (const size_t left = ids.size() - inputsJoined; count && left) msg += " " + surfaces(left) + " not joined.";
    if (r.partial)
        msg += " " + std::to_string(r.partial) + (r.partial == 1 ? " place where edges" : " places where edges") +
               " only partly overlap (not joined).";
    return msg;
}

// ---- Card 58F: ExplodeBlock

Step ExplodeBlockCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    Prompt p;
    p.text = "Select block instances to explode all the way. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step ExplodeBlockCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }
    Prompt p;
    p.text = "Select block instances to explode all the way. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, "Select block instances in a viewport, then press Enter."};
}

Step ExplodeBlockCommand::run(CommandContext& ctx)
{
    std::vector<ObjectId> todo;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && instanceRef(*o)) todo.push_back(id);
    if (todo.empty()) return {Step::State::Done, {}, "No block instances selected."};
    const size_t instances = todo.size();
    std::vector<ObjectId> plain;
    int nested = 0;
    // Level by level: what an instance held that is an instance itself is exploded next (bounded, against a block that
    // holds itself).
    for (int level = 0; !todo.empty() && level < 64; ++level) {
        std::vector<ObjectId> next;
        for (ObjectId id : todo)
            for (ObjectId part : explodeInstance(ctx.doc, id)) {
                const Object* o = ctx.doc.find(part);
                if (o && instanceRef(*o)) {
                    next.push_back(part);
                    ++nested;
                } else if (o) {
                    plain.push_back(part);
                }
            }
        todo = std::move(next);
    }
    plain.insert(plain.end(), todo.begin(), todo.end());  // left as instances only past 64 levels
    ctx.doc.setSelection(plain);
    return {Step::State::Done, {},
            std::to_string(instances) + (instances == 1 ? " block instance" : " block instances") + " exploded into " +
                std::to_string(plain.size()) + " objects" +
                (nested ? " (" + std::to_string(nested) + (nested == 1 ? " nested instance" : " nested instances") + " exploded too)" : std::string()) + "."};
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtractCommands.h"

#include <algorithm>
#include <cctype>

#include "core/Picking.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}

std::string curves(size_t n) { return std::to_string(n) + (n == 1 ? " curve" : " curves"); }

const ON_BrepFace* faceOf(const Document& doc, std::uint64_t id, int face)
{
    const Object* o = doc.find(ObjectId(id));
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && face >= 0 && face < b->m_F.Count() ? &b->m_F[face] : nullptr;
}

}  // namespace

// ---- ExtractIsocurve

Prompt ExtractIsocurveCommand::prompt() const
{
    Prompt p;
    p.text = m_made.empty() ? "Point on a surface for the isocurve" : "Point on a surface for the isocurve. Press Enter when done";
    p.faceUnderCursor = true;
    p.options = {{"Direction", m_dir == Direction::U ? "U" : m_dir == Direction::V ? "V" : "Both"}, {"Toggle", {}}};
    return p;
}

Step ExtractIsocurveCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("both") != std::string::npos) m_dir = Direction::Both;
    else if (a.find("direction=v") != std::string::npos || a == "v") m_dir = Direction::V;
    ctx.doc.clearSelection();
    return cont(prompt());
}

std::vector<IsoLine> ExtractIsocurveCommand::linesAt(const ON_BrepFace& f, const ON_3dPoint& p) const
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s || !p.IsValid()) return {};
    double u = 0, v = 0;
    nearestOnSurface(*s, p, u, v);
    std::vector<IsoLine> out;
    // U: the line that runs along u (v fixed); V: along v (u fixed).
    if (m_dir != Direction::V) out.push_back({1, v});
    if (m_dir != Direction::U) out.push_back({0, u});
    return out;
}

Step ExtractIsocurveCommand::finish(CommandContext& ctx)
{
    if (m_made.empty()) return {Step::State::Cancelled, {}, {}};
    ctx.doc.setSelection(m_made);
    return {Step::State::Done, {}, curves(m_made.size()) + " made."};
}

Step ExtractIsocurveCommand::input(CommandContext& ctx, const Input& in)
{
    // Enter or Esc ends; what was made stays (one undo step takes it all back).
    if (in.kind == Input::Kind::Enter || in.kind == Input::Kind::Escape) return finish(ctx);
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "direction")) {
            m_dir = m_dir == Direction::U ? Direction::V : m_dir == Direction::V ? Direction::Both : Direction::U;
            return cont(prompt());
        }
        if (isOption(in.text, "toggle")) {
            m_dir = m_dir == Direction::U ? Direction::V : m_dir == Direction::V ? Direction::U : Direction::Both;
            return cont(prompt());
        }
        const std::string t = lower(in.text);
        if (t == "u") m_dir = Direction::U;
        else if (t == "v") m_dir = Direction::V;
        else if (t == "both" || t == "b") m_dir = Direction::Both;
        else return cont(prompt(), "Click a point on a surface.");
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a point on a surface.");
    const ON_BrepFace* f = faceOf(ctx.doc, in.object, in.part);
    if (!f) return cont(prompt(), "That is not on a surface.");
    size_t added = 0;
    for (const IsoLine& l : linesAt(*f, in.point))
        for (const auto& c : isoCurves(*f, l))
            if (ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer())) m_made.push_back(id), ++added;
    if (!added) return cont(prompt(), "No isocurve there.");
    return cont(prompt(), curves(added) + " made.");
}

Preview ExtractIsocurveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid() || !ctx.faceUnderCursor) return pv;
    const ON_BrepFace* f = faceOf(ctx.doc, ctx.faceUnderCursor->first, ctx.faceUnderCursor->second);
    if (!f) return pv;
    for (const IsoLine& l : linesAt(*f, cursor))
        for (auto& c : isoCurves(*f, l)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    pv.markers.push_back(cursor);
    pv.highlight = true;
    return pv;
}

// ---- ExtractWireframe

Step ExtractWireframeCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return make(ctx);
    Prompt p;
    p.text = "Select objects to extract the wireframe of. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step ExtractWireframeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) {
        Prompt p;
        p.text = "Select objects to extract the wireframe of. Press Enter when done";
        p.selectObjects = true;
        return cont(p, "Select objects in a viewport, then press Enter.");
    }
    return make(ctx);
}

Step ExtractWireframeCommand::make(CommandContext& ctx)
{
    const std::vector<ObjectId> chosen = ctx.doc.selected();
    if (chosen.empty()) return {Step::State::Cancelled, {}, {}};
    std::vector<std::unique_ptr<ON_Geometry>> out;
    int meshes = 0;
    for (ObjectId id : chosen) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const ON_Geometry& g = *o->geometry;
        if (ON_Mesh::Cast(&g)) {
            ++meshes;
        } else if (ON_Brep::Cast(&g)) {
            // Its edges (each once) and structure lines, as they are drawn.
            for (auto& c : wireCurves(g)) out.push_back(std::move(c));
        } else if (ON_Curve::Cast(&g) || ON_Point::Cast(&g)) {
            if (ON_Geometry* copy = ON_Geometry::Cast(g.Duplicate())) out.emplace_back(copy);
        }
    }
    std::vector<ObjectId> ids;
    for (const auto& g : out)
        if (ObjectId id = ctx.doc.add(*g, ctx.doc.currentLayer())) ids.push_back(id);
    const std::string skipped = meshes ? std::string(" Meshes are not taken (") + std::to_string(meshes) + ")." : "";
    if (ids.empty()) return {Step::State::Cancelled, {}, "Nothing to extract." + skipped};
    ctx.doc.setSelection(ids);
    return {Step::State::Done, {}, curves(ids.size()) + " made." + skipped};
}

}  // namespace dn

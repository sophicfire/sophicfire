// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// IntersectSelf, IntersectTwoSets, MeshIntersect and MeshOutline (docs/commands/more_intersections.md).
#include <algorithm>
#include <memory>

#include "core/Command.h"
#include "core/Document.h"
#include "core/MoreIntersect.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

Prompt selectPrompt(const std::string& text, unsigned kinds)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    p.selectKinds = kinds;
    return p;
}

// The curves and points made, added to the current layer and selected; the message says what was made.
Step finish(CommandContext& ctx, std::vector<std::unique_ptr<ON_Curve>> curves, const std::vector<ON_3dPoint>& points,
            const std::string& warning, const char* none = "No intersections.", const char* curveOne = "intersection curve",
            const char* curveMany = "intersection curves")
{
    std::vector<ObjectId> ids;
    size_t nc = 0, np = 0;
    for (const auto& c : curves)
        if (ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer())) ids.push_back(id), ++nc;
    for (const ON_3dPoint& p : points)
        if (ObjectId id = ctx.doc.add(ON_Point(p), ctx.doc.currentLayer())) ids.push_back(id), ++np;
    if (ids.empty()) return {Step::State::Done, {}, none};
    ctx.doc.setSelection(ids);
    std::string msg;
    if (nc) msg = count(nc, curveOne, curveMany);
    if (np) msg += (msg.empty() ? "" : " and ") + count(np, "intersection point", "intersection points");
    msg += " made.";
    if (!warning.empty()) msg += " " + warning;
    return {Step::State::Done, {}, msg};
}

// ---- IntersectSelf: where a curve or surface passes through itself.

class IntersectSelfCommand : public Command {
public:
    const char* name() const override { return "IntersectSelf"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!taken(ctx).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves or surfaces in a viewport, then press Enter.");
        if (taken(ctx).empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }

private:
    static constexpr unsigned kKinds = SelectCurves | SelectSurfaces | SelectPolysurfaces;
    static Prompt prompt() { return selectPrompt("Select curves, surfaces or polysurfaces to intersect with themselves. Press Enter when done", kKinds); }
    static std::vector<const Object*> taken(CommandContext& ctx)
    {
        std::vector<const Object*> v;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && (ON_Curve::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get())))
                v.push_back(o);
        return v;
    }
    Step run(CommandContext& ctx)
    {
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<std::unique_ptr<ON_Curve>> curves;
        std::vector<ON_3dPoint> points;
        for (const Object* o : taken(ctx)) {
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                for (const ON_3dPoint& p : curveSelfIntersections(*c, tol)) points.push_back(p);
            } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
                for (auto& c2 : brepSelfIntersections(*b, tol)) curves.push_back(std::move(c2));
            }
        }
        return finish(ctx, std::move(curves), points, {}, "No self-intersections.");
    }
};

// ---- IntersectTwoSets: only what lies between the first set and the second.

class IntersectTwoSetsCommand : public Command {
public:
    const char* name() const override { return "IntersectTwoSets"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        take(ctx);
        if (!m_first.empty()) {
            m_second = true;
            ctx.doc.clearSelection();
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        if (!m_second) {
            take(ctx);
            if (m_first.empty()) return {Step::State::Cancelled, {}, {}};
            m_second = true;
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        std::vector<ObjectId> second;
        for (ObjectId id : ctx.doc.selected())
            if (std::find(m_first.begin(), m_first.end(), id) == m_first.end()) second.push_back(id);
        if (second.empty()) return cont(prompt(), "Select at least one object for the second set.");
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<std::unique_ptr<ON_Curve>> curves;
        std::vector<ON_3dPoint> points;
        std::string warning;
        for (ObjectId a : m_first)
            for (ObjectId b : second) {
                const Object* oa = ctx.doc.find(a);
                const Object* ob = ctx.doc.find(b);
                if (!oa || !ob) continue;
                ObjectHits h = intersectObjects(*oa->geometry, *ob->geometry, tol);
                for (auto& c : h.curves) curves.push_back(std::move(c));
                for (const ON_3dPoint& p : h.points) points.push_back(p);
                if (!h.warning.empty()) warning = "Some surfaces touch tangentially; that part could not be traced reliably.";
            }
        return finish(ctx, std::move(curves), points, warning);
    }

private:
    Prompt prompt() const
    {
        return selectPrompt(m_second ? "Select the second set of objects. Press Enter when done"
                                     : "Select the first set of objects. Press Enter when done",
                            SelectCurves | SelectSurfaces | SelectPolysurfaces | SelectMeshes);
    }
    void take(CommandContext& ctx)
    {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id);
                o && (ON_Curve::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get())))
                m_first.push_back(id);
    }
    bool m_second = false;
    std::vector<ObjectId> m_first;
};

// ---- MeshIntersect: polylines where meshes cross, pair by pair.

class MeshIntersectCommand : public Command {
public:
    const char* name() const override { return "MeshIntersect"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (meshes(ctx).size() >= 2) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select meshes in a viewport, then press Enter.");
        const size_t n = meshes(ctx).size();
        if (n == 0) return {Step::State::Cancelled, {}, {}};
        if (n < 2) return cont(prompt(), "Select at least two meshes.");
        return run(ctx);
    }

private:
    static Prompt prompt() { return selectPrompt("Select meshes to intersect. Press Enter when done", SelectMeshes); }
    static std::vector<const ON_Mesh*> meshes(CommandContext& ctx)
    {
        std::vector<const ON_Mesh*> v;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id))
                if (const auto* m = ON_Mesh::Cast(o->geometry.get())) v.push_back(m);
        return v;
    }
    Step run(CommandContext& ctx)
    {
        const auto ms = meshes(ctx);
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (size_t i = 0; i < ms.size(); ++i)
            for (size_t j = i + 1; j < ms.size(); ++j)
                for (auto& c : meshIntersections(*ms[i], *ms[j], ctx.doc.absoluteTolerance())) curves.push_back(std::move(c));
        return finish(ctx, std::move(curves), {}, {});
    }
};

// ---- MeshOutline: the outline the view sees, on the construction plane.

class MeshOutlineCommand : public Command {
public:
    const char* name() const override { return "MeshOutline"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!taken(ctx).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select meshes in a viewport, then press Enter.");
        if (taken(ctx).empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }

private:
    static Prompt prompt()
    {
        return selectPrompt("Select meshes, surfaces or polysurfaces to outline. Press Enter when done",
                            SelectMeshes | SelectSurfaces | SelectPolysurfaces);
    }
    static std::vector<const Object*> taken(CommandContext& ctx)
    {
        std::vector<const Object*> v;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && (ON_Mesh::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get())))
                v.push_back(o);
        return v;
    }
    Step run(CommandContext& ctx)
    {
        const double tol = ctx.doc.absoluteTolerance();
        std::optional<Make2DView> view;
        if (ctx.viewNamed) view = ctx.viewNamed("");
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (const Object* o : taken(ctx)) {
            std::unique_ptr<ON_Mesh> made;
            const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
            if (!m)
                if (const auto* b = ON_Brep::Cast(o->geometry.get())) made = meshOfBrep(*b, tol), m = made.get();
            if (!m) continue;
            OutlineView ov;
            ov.plane = ctx.cplane;
            ov.direction = view ? view->forward : -ctx.cplane.zaxis;
            if (view && view->perspective) {
                // Through the object's middle, across the view.
                ov.perspective = true;
                ov.eye = view->eye;
                ov.plane = ON_Plane(m->BoundingBox().Center(), view->right, view->up);
            } else if (std::abs(ov.direction * ctx.cplane.zaxis) < 0.05) {
                // Looking along the construction plane: drawn across the view through the object's middle instead.
                ov.plane = view ? ON_Plane(m->BoundingBox().Center(), view->right, view->up) : ctx.cplane;
            }
            for (auto& c : meshOutline(*m, ov, tol)) curves.push_back(std::move(c));
        }
        return finish(ctx, std::move(curves), {}, {}, "No outline.", "outline curve", "outline curves");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("IntersectSelf", dn::IntersectSelfCommand())
DN_COMMAND("IntersectTwoSets", dn::IntersectTwoSetsCommand())
DN_COMMAND("MeshIntersect", dn::MeshIntersectCommand())
DN_COMMAND("MeshOutline", dn::MeshOutlineCommand())

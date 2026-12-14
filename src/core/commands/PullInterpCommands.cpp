// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pull and InterpCrvOnSrf (docs/commands/pull_interp_on_srf.md).
#include <algorithm>
#include <cctype>
#include <memory>

#include "core/Command.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// ---- Pull: curves and points to the nearest place on surfaces, polysurfaces and meshes.

class PullCommand : public Command {
public:
    const char* name() const override { return "Pull"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt = remembered();  // remembered when it is done (Esc keeps the last ones)
        if (lower(args).find("loose") != std::string::npos) m_opt.loose = true;
        take(ctx);
        if (!m_inputs.empty()) {
            m_stage = Stage::Targets;
            ctx.doc.clearSelection();
        }
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "deleteinput")) m_opt.deleteInput = !m_opt.deleteInput;
            else if (isOption(in.text, "loose")) m_opt.loose = !m_opt.loose;
            else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        if (m_stage == Stage::Inputs) {
            take(ctx);
            if (m_inputs.empty()) return {Step::State::Cancelled, {}, "No curves or points selected."};
            m_stage = Stage::Targets;
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        return make(ctx);
    }

private:
    struct Options {
        bool deleteInput = false;
        bool loose = false;
    };
    static Options& remembered()
    {
        static Options o;
        return o;
    }
    enum class Stage { Inputs, Targets };

    Prompt prompt() const
    {
        Prompt p;
        p.text = m_stage == Stage::Inputs ? "Select curves and points to pull. Press Enter when done"
                                          : "Select surfaces, polysurfaces or meshes to pull onto. Press Enter when done";
        p.selectObjects = true;
        // Step 1 takes curves and points only, step 2 only what they are pulled onto.
        p.selectKinds = m_stage == Stage::Inputs ? unsigned(SelectCurves | SelectPoints)
                                                 : unsigned(SelectSurfaces | SelectPolysurfaces | SelectMeshes);
        p.options = {{"DeleteInput", m_opt.deleteInput ? "Yes" : "No"}, {"Loose", m_opt.loose ? "Yes" : "No"}};
        return p;
    }

    void take(CommandContext& ctx)
    {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && (ON_Curve::Cast(o->geometry.get()) || ON_Point::Cast(o->geometry.get())))
                if (std::find(m_inputs.begin(), m_inputs.end(), id) == m_inputs.end()) m_inputs.push_back(id);
    }

    Step make(CommandContext& ctx)
    {
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<const ON_Brep*> breps;
        std::vector<const ON_Mesh*> meshes;
        for (ObjectId id : ctx.doc.selected()) {
            if (std::find(m_inputs.begin(), m_inputs.end(), id) != m_inputs.end()) continue;
            if (const Object* o = ctx.doc.find(id)) {
                if (const auto* b = ON_Brep::Cast(o->geometry.get())) breps.push_back(b);
                else if (const auto* m = ON_Mesh::Cast(o->geometry.get())) meshes.push_back(m);
            }
        }
        if (breps.empty() && meshes.empty()) return cont(prompt(), "Select at least one surface, polysurface or mesh.");
        const bool loose = m_opt.loose;
        std::vector<std::unique_ptr<ON_Geometry>> made;
        size_t missed = 0;
        for (ObjectId id : m_inputs) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (const auto* pt = ON_Point::Cast(o->geometry.get())) {
                // A point goes to the nearest place on each target.
                for (const ON_Brep* b : breps) made.push_back(std::make_unique<ON_Point>(nearestOnBrep(*b, pt->point, tol).point));
                for (const ON_Mesh* m : meshes) made.push_back(std::make_unique<ON_Point>(nearestOnMesh(*m, pt->point).point));
                continue;
            }
            const auto* c = ON_Curve::Cast(o->geometry.get());
            if (!c) continue;
            const size_t before = made.size();
            for (const ON_Brep* b : breps) {
                if (loose) {
                    if (auto r = pullControlPoints(*c, b, nullptr)) made.push_back(std::move(r));
                } else {
                    for (auto& r : pullCurve(*c, *b, tol)) made.push_back(std::move(r));
                }
            }
            for (const ON_Mesh* m : meshes) {
                auto r = loose ? pullControlPoints(*c, nullptr, m) : pullCurveToMesh(*c, *m, tol);
                if (r) made.push_back(std::move(r));
            }
            if (made.size() == before) ++missed;
        }
        if (made.empty()) return {Step::State::Cancelled, {}, "Nothing to pull: no part of the curves lies over the targets."};
        std::vector<ObjectId> ids;
        size_t bad = 0;
        for (const auto& g : made) {
            if (ObjectId id = ctx.doc.add(*g, ctx.doc.currentLayer())) ids.push_back(id);
            else ++bad;
        }
        if (ids.empty()) return {Step::State::Cancelled, {}, "The pulled curves came out invalid; nothing was made."};
        if (m_opt.deleteInput)
            for (ObjectId id : m_inputs) ctx.doc.remove(id);
        remembered() = m_opt;
        ctx.doc.setSelection(ids);
        std::string msg = count(ids.size(), "object", "objects") + " pulled" + (loose ? " (control points only)." : ".");
        if (missed) msg += " " + count(missed, "curve lies", "curves lie") + " past the targets' edges and gave nothing.";
        if (bad) msg += " " + count(bad, "piece came", "pieces came") + " out invalid and " + (bad == 1 ? "was" : "were") + " left out.";
        return {Step::State::Done, {}, msg};
    }

    Stage m_stage = Stage::Inputs;
    Options m_opt;
    std::vector<ObjectId> m_inputs;
};

// ---- InterpCrvOnSrf: a smooth curve through points picked on one surface, lying on it.

class InterpCrvOnSrfCommand : public Command {
public:
    const char* name() const override { return "InterpCrvOnSrf"; }

    Step start(CommandContext&, const std::string& args) override
    {
        if (lower(args).find("closed") != std::string::npos) m_closed = true;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_object) {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            const Object* o = in.kind == Input::Kind::Face && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click a surface, or a face of a polysurface.");
            m_object = ObjectId(in.object), m_face = in.part;
            return cont(prompt());
        }
        const ON_Surface* s = surface(ctx);
        if (!s) return {Step::State::Cancelled, {}, "The surface is gone."};
        std::optional<ON_3dPoint> p;
        switch (in.kind) {
        case Input::Kind::Enter: return make(ctx, *s);
        case Input::Kind::Text:
            if (isOption(in.text, "closed")) {
                m_closed = !m_closed;
                return cont(prompt());
            }
            if (isOption(in.text, "undo")) {
                if (!m_uv.empty()) m_uv.pop_back(), m_points.pop_back();
                return cont(prompt());
            }
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            break;
        case Input::Kind::Face:
            if (ObjectId(in.object) != m_object || in.part != m_face) return cont(prompt(), "Click on the chosen surface.");
            p = in.point;
            break;
        case Input::Kind::Point: p = in.point; break;
        default: break;
        }
        if (!p) return cont(prompt(), "Click on the surface.");
        double u = 0, v = 0;
        nearestOnSurface(*s, *p, u, v);
        m_uv.emplace_back(u, v);
        m_points.push_back(s->PointAt(u, v));
        ctx.lastPoint = m_points.back();
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.markers = m_points;
        const ON_Surface* s = surface(ctx);
        if (!s || m_uv.empty()) return pv;
        std::vector<ON_2dPoint> uv = m_uv;
        if (cursor.IsValid()) {
            double u = uv.back().x, v = uv.back().y;
            nearestOnSurface(*s, cursor, u, v);
            uv.emplace_back(u, v);
        }
        if (uv.size() >= 2) pv.shapes.push_back(interpPreviewOnSurface(*s, uv, m_closed && uv.size() >= 3));
        return pv;
    }

private:
    const ON_Surface* surface(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_object);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b && m_face < b->m_F.Count() ? &b->m_F[m_face] : nullptr;
    }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_object) {
            p.text = "Select a surface to draw on";
            p.pickFaces = true;
            return p;
        }
        p.text = m_uv.empty() ? "Start of curve on the surface"
                              : m_uv.size() < 2 ? "Next point" : "Next point. Press Enter when done";
        p.hoverFace = std::make_pair(std::uint64_t(m_object), m_face);
        p.options = {{"Closed", m_closed ? "Yes" : "No"}};
        if (!m_uv.empty()) p.options.push_back({"Undo", {}});
        return p;
    }

    Step make(CommandContext& ctx, const ON_Surface& s)
    {
        if (m_uv.size() < 2) return {Step::State::Cancelled, {}, "Pick at least two points."};
        const bool closed = m_closed && m_uv.size() >= 3;
        auto c = interpCurveOnSurface(s, m_uv, closed, ctx.doc.absoluteTolerance());
        if (!c) return {Step::State::Cancelled, {}, "No curve could be made through those points."};
        const ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer());
        if (!id) return {Step::State::Cancelled, {}, "The curve came out invalid; nothing was made."};
        ctx.doc.setSelection({id});
        std::string msg = "Curve on the surface through " + count(m_uv.size(), "point", "points") + (closed ? ", closed." : ".");
        if (m_closed && !closed) msg += " (Closed needs three points.)";
        return {Step::State::Done, {}, msg};
    }

    ObjectId m_object = 0;
    int m_face = -1;
    bool m_closed = false;
    std::vector<ON_2dPoint> m_uv;
    std::vector<ON_3dPoint> m_points;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Pull", dn::PullCommand())
DN_COMMAND("InterpCrvOnSrf", dn::InterpCrvOnSrfCommand())

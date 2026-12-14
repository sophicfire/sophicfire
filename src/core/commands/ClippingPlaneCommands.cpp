// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ClippingPlane, EnableClippingPlane, DisableClippingPlane, SelClippingPlane, SelClippingPlaneInViewport
// (docs/commands/clipping_planes.md).
#include <algorithm>
#include <cctype>
#include <optional>

#include "core/ClippingPlane.h"
#include "core/Command.h"
#include "core/SketchInfer.h"
#include "core/commands/RectangleCommand.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name, size_t least = 1)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return typed.size() >= least && n.rfind(typed, 0) == 0;
}

int activeIndex(const CommandContext& ctx)
{
    const int n = int(ctx.doc.viewportIds().size());
    const int i = ctx.activeViewport ? ctx.activeViewport() : 1;
    return std::clamp(i, 0, std::max(0, n - 1));
}

ON_UUID activeId(const CommandContext& ctx)
{
    return ctx.doc.viewportIds().empty() ? ON_nil_uuid : ctx.doc.viewportIds()[size_t(activeIndex(ctx))];
}

// The viewports a clipping plane is (un)set in: the active one, or all.
std::vector<ON_UUID> targetViewports(const CommandContext& ctx, bool all)
{
    if (all) return ctx.doc.viewportIds();
    return {activeId(ctx)};
}

// Remembered between runs: Viewports=All.
bool& allViewports()
{
    static bool all = false;
    return all;
}

class ClippingPlaneCommand : public Command {
public:
    ClippingPlaneCommand()
    {
        m_base.setBaseOnly();
        m_base.setBaseNoun("clipping plane");
    }
    const char* name() const override { return "ClippingPlane"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_all = allViewports();
        m_face.reset();
        m_first = true;
        return after(ctx, m_base.start(ctx, args));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Text && isOption(in.text, "Viewports", 2)) {
            m_all = !m_all;
            m_last.prompt = withOption(m_last.prompt);
            return {Step::State::Continue, m_last.prompt, {}};
        }
        // The first corner on a flat face: the clipping plane is drawn in that face's plane, its x and y those of drawing
        // on a face (flat faces the world X and Y; the user, 2026-11-15: snap to the face's xyz).
        Input use = in;
        if (in.kind == Input::Kind::Face) {
            ON_Plane fp;
            if (m_first && sketchFacePlane(ctx.doc, in.object, in.part, fp)) m_face = sketchDrawingPlane(in.point, fp.zaxis);
            use.kind = Input::Kind::Point;
        }
        if (use.kind == Input::Kind::Point || use.kind == Input::Kind::Text) m_first = false;
        const ON_Plane keep = ctx.cplane;
        if (m_face) ctx.cplane = *m_face;
        Step s = m_base.input(ctx, use);
        Step out = after(ctx, std::move(s));
        ctx.cplane = keep;
        return out;
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        if (!m_face) return m_base.preview(ctx, cursor);
        CommandContext c = ctx;
        c.cplane = *m_face;
        return m_base.preview(c, m_face->ClosestPointTo(cursor));
    }

private:
    Prompt withOption(Prompt p) const
    {
        p.options.erase(std::remove_if(p.options.begin(), p.options.end(), [](const OptionState& o) { return o.name == "Viewports"; }),
                        p.options.end());
        p.options.push_back({"Viewports", m_all ? "All" : "Current"});
        p.faceUnderCursor = true;  // a face under the first corner sets the plane
        p.pointOffFace = true;
        return p;
    }
    Step after(CommandContext& ctx, Step s)
    {
        if (s.state == Step::State::Continue) {
            s.prompt = withOption(s.prompt);
            m_last = s;
            return s;
        }
        if (s.state != Step::State::Done) return s;
        if (!m_base.base()) return {Step::State::Cancelled, {}, {}};
        RectangleCommand::Corners c = *m_base.base();
        ON_3dVector x = c[1] - c[0], y = c[3] - c[0];
        ON_3dVector n = ON_CrossProduct(x, y);
        // Its normal (the side cut away) along the construction plane's z: drawn in Top, it cuts away what is above; on a
        // face, along the face's normal (what is outside it).
        const ON_3dVector up = m_face ? m_face->zaxis : ctx.cplane.zaxis;
        if (n * up < 0) std::swap(x, y), std::swap(c[1], c[3]);
        const double w = x.Length(), h = y.Length();
        if (w <= ctx.doc.absoluteTolerance() || h <= ctx.doc.absoluteTolerance() || !x.Unitize() || !y.Unitize())
            return {Step::State::Cancelled, {}, "The clipping plane needs a width and a height."};
        const ON_Plane plane(c[0], x, y);
        allViewports() = m_all;  // remembered for the next run
        const ON_ClippingPlaneSurface cp = makeClippingPlane(plane, 0, w, 0, h, targetViewports(ctx, m_all));
        const ObjectId id = ctx.doc.add(cp);
        if (!id) return {Step::State::Cancelled, {}, "The clipping plane could not be made."};
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, m_all ? "Clipping plane on in all viewports." : "Clipping plane on in this viewport."};
    }
    RectangleCommand m_base;
    Step m_last;
    bool m_all = false;
    std::optional<ON_Plane> m_face;  // drawn on a face: its plane
    bool m_first = true;             // the first corner not given yet
};

// EnableClippingPlane / DisableClippingPlane: the selected clipping planes on (off) in the active viewport, or in all.
class SwitchClippingPlaneCommand : public Command {
public:
    explicit SwitchClippingPlaneCommand(bool on) : m_on(on) {}
    const char* name() const override { return m_on ? "EnableClippingPlane" : "DisableClippingPlane"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_all = allViewports();
        if (!planesIn(ctx, ctx.doc.selected()).empty()) return apply(ctx);
        ctx.doc.clearSelection();
        return {Step::State::Continue, prompt(), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Viewports", 2)) {
                m_all = !m_all;
                return {Step::State::Continue, prompt(), {}};
            }
            return {Step::State::Continue, prompt(), "Unknown input: \"" + in.text + "\""};
        }
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select clipping planes, then press Enter."};
        if (planesIn(ctx, ctx.doc.selected()).empty()) return {Step::State::Cancelled, {}, "No clipping plane selected."};
        return apply(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = std::string("Select clipping planes to ") + (m_on ? "enable" : "disable") + ". Press Enter when done";
        p.selectObjects = true;
        p.options = {{"Viewports", m_all ? "All" : "Current"}};
        return p;
    }
    static std::vector<ObjectId> planesIn(const CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ids)
            if (const Object* o = ctx.doc.find(id); o && o->geometry && isClippingPlane(*o->geometry)) out.push_back(id);
        return out;
    }
    Step apply(CommandContext& ctx)
    {
        allViewports() = m_all;
        const std::vector<ObjectId> ids = planesIn(ctx, ctx.doc.selected());
        int changed = 0;
        for (ObjectId id : ids) {
            const auto* c = asClippingPlane(*ctx.doc.find(id)->geometry);
            std::unique_ptr<ON_ClippingPlaneSurface> g = std::make_unique<ON_ClippingPlaneSurface>(*c);
            for (const ON_UUID& v : targetViewports(ctx, m_all)) g = withViewport(*g, v, m_on);
            if (g->m_clipping_plane.m_viewport_ids.Count() == c->m_clipping_plane.m_viewport_ids.Count() &&
                std::all_of(ctx.doc.viewportIds().begin(), ctx.doc.viewportIds().end(),
                            [&](const ON_UUID& v) { return isOnIn(*g, v) == isOnIn(*c, v); }))
                continue;
            if (ctx.doc.replace(id, *g)) ++changed;
        }
        ctx.doc.clearSelection();
        const std::string what = std::to_string(ids.size()) + (ids.size() == 1 ? " clipping plane " : " clipping planes ");
        return {Step::State::Done, {}, what + (m_on ? "enabled" : "disabled") + (m_all ? " in all viewports." : " in this viewport.")};
    }
    bool m_on;
    bool m_all = false;
};

// SelClippingPlane / SelClippingPlaneInViewport.
class SelClippingPlaneCommand : public Command {
public:
    explicit SelClippingPlaneCommand(bool inViewport) : m_inViewport(inViewport) {}
    const char* name() const override { return m_inViewport ? "SelClippingPlaneInViewport" : "SelClippingPlane"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const ON_UUID v = activeId(ctx);
        std::vector<ObjectId> ids = ctx.doc.selected();
        size_t added = 0;
        for (ObjectId id : clippingPlanesIn(ctx.doc, m_inViewport ? &v : nullptr))
            if (!ctx.doc.isSelected(id)) ids.push_back(id), ++added;
        if (!added) return {Step::State::Done, {}, "No clipping planes to add to the selection."};
        ctx.doc.setSelection(ids);
        return {Step::State::Done, {}, std::to_string(added) + (added == 1 ? " clipping plane" : " clipping planes") + " added to the selection."};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    bool m_inViewport;
};

}  // namespace

}  // namespace dn

DN_COMMAND("ClippingPlane", dn::ClippingPlaneCommand())
DN_COMMAND("EnableClippingPlane", dn::SwitchClippingPlaneCommand(true))
DN_COMMAND("DisableClippingPlane", dn::SwitchClippingPlaneCommand(false))
DN_COMMAND("SelClippingPlane", dn::SelClippingPlaneCommand(false))
DN_COMMAND("SelClippingPlaneInViewport", dn::SelClippingPlaneCommand(true))

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SelBoundary, SelRectangular, SelCircular, SelFence, SelVolumeSphere and SelChain (docs/commands/area_select.md).
//
// The area ones judge by what the active view shows, like a box selection; SelVolumeSphere judges in 3D. What they find
// is added to the selection (with Cmd held, taken out of it). Selecting is not an undo step.

#include <cctype>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "core/AreaSelect.h"
#include "core/Command.h"
#include "core/PointInput.h"

namespace dn {

namespace {

enum class AreaKind { Boundary, Rectangular, Circular, Fence, Sphere, Chain };


std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Make2DView activeView(const CommandContext& ctx)
{
    if (ctx.viewNamed)
        if (auto v = ctx.viewNamed("")) return *v;
    return Make2DView::standard("Top");
}

class AreaSelectCommand : public Command {
public:
    explicit AreaSelectCommand(AreaKind k) : m_kind(k) {}

    const char* name() const override
    {
        switch (m_kind) {
        case AreaKind::Boundary: return "SelBoundary";
        case AreaKind::Rectangular: return "SelRectangular";
        case AreaKind::Circular: return "SelCircular";
        case AreaKind::Fence: return "SelFence";
        case AreaKind::Sphere: return "SelVolumeSphere";
        case AreaKind::Chain: return "SelChain";
        }
        return "";
    }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext&, const std::string& args) override
    {
        const std::string a = lower(args);
        if (a.find("crossing") != std::string::npos) crossing() = true;
        if (a.find("window") != std::string::npos) crossing() = false;
        if (a == "g0" || a.find("position") != std::string::npos) m_tangency = false;
        if (a == "g1" || a == "g2" || a.find("tangency") != std::string::npos) m_tangency = true;
        return cont();
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(in.text)) return cont();
        switch (m_kind) {
        case AreaKind::Boundary: return boundary(ctx, in);
        case AreaKind::Chain: return chain(ctx, in);
        default: break;
        }
        // The others take points (and the circle and sphere a typed radius).
        const bool radiusStep = (m_kind == AreaKind::Circular || m_kind == AreaKind::Sphere) && m_points.size() == 1;
        if (in.kind == Input::Kind::Enter) {
            if (m_kind == AreaKind::Fence && m_points.size() >= 2) return finishFence(ctx);
            if (m_points.empty() && m_kind != AreaKind::Fence) return {Step::State::Cancelled, {}, {}};
            if (m_kind == AreaKind::Fence && m_points.empty()) return {Step::State::Cancelled, {}, {}};
            return cont();
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            if (radiusStep)
                if (auto r = parseNumber(in.text)) {
                    if (!(*r > 0)) return cont("The radius must be more than 0.");
                    return finishRadius(ctx, *r);
                }
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont("Type a point (x,y,z)" + std::string(radiusStep ? " or a radius." : "."));
            ctx.lastPoint = *p;
        }
        if (!p) return cont();
        if (radiusStep) return finishRadius(ctx, m_points[0].DistanceTo(*p), &*p);
        m_points.push_back(*p);
        if (m_kind == AreaKind::Rectangular && m_points.size() == 2) return finishRectangle(ctx);
        return cont();
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        for (const auto& p : m_points) pv.markers.push_back(p);
        for (ObjectId id : m_boundaries)
            if (const Object* o = ctx.doc.find(id))
                for (auto& w : wireframe(*o->geometry)) pv.shapes.push_back(std::move(w));
        pv.highlight = !m_boundaries.empty();
        if (m_points.empty() || !cursor.IsValid()) return pv;
        const Make2DView view = activeView(ctx);
        const Projector project = viewProjector(view);
        const ON_3dPoint a = m_points[0];
        switch (m_kind) {
        case AreaKind::Rectangular: {
            const ON_2dPoint s = project(a), t = project(cursor);
            pv.guides.push_back({a, viewUnproject(view, ON_2dPoint(t.x, s.y), a), viewUnproject(view, t, a),
                                 viewUnproject(view, ON_2dPoint(s.x, t.y), a), a});
            break;
        }
        case AreaKind::Circular: {
            const ON_2dPoint c = project(a);
            const double r = c.DistanceTo(project(cursor));
            PreviewPolyline ring;
            for (int i = 0; i <= 72; ++i) {
                const double t = 2 * ON_PI * i / 72;
                ring.push_back(viewUnproject(view, ON_2dPoint(c.x + r * std::cos(t), c.y + r * std::sin(t)), a));
            }
            pv.guides.push_back(ring);
            pv.guides.push_back({a, cursor});
            break;
        }
        case AreaKind::Fence: {
            PreviewPolyline line(m_points.begin(), m_points.end());
            line.push_back(cursor);
            pv.shapes.push_back(line);
            break;
        }
        case AreaKind::Sphere: {
            const double r = a.DistanceTo(cursor);
            if (r > 0) {
                pv.guides.push_back(circleGuide(a, ON_3dVector::ZAxis, ON_3dVector::XAxis, r));
                pv.guides.push_back(circleGuide(a, ON_3dVector::XAxis, ON_3dVector::YAxis, r));
                pv.guides.push_back(circleGuide(a, ON_3dVector::YAxis, ON_3dVector::ZAxis, r));
            }
            pv.guides.push_back({a, cursor});
            pv.readout = lengthText(ctx.doc, r);
            break;
        }
        default: break;
        }
        return pv;
    }

private:
    AreaKind m_kind;
    std::vector<ON_3dPoint> m_points;
    std::vector<ObjectId> m_boundaries;

    bool m_crossing = false;   // Mode=Crossing (each run starts with Window)
    bool m_tangency = false;   // SelChain's ChainContinuity=Tangency (each run starts with Position)
    bool& crossing() { return m_crossing; }
    bool hasMode() const { return m_kind != AreaKind::Fence && m_kind != AreaKind::Chain; }

    bool option(const std::string& text)
    {
        const std::string t = lower(text);
        if (hasMode()) {
            if (t == "mode") return crossing() = !crossing(), true;
            if (t == "window" || t == "mode=window") return crossing() = false, true;
            if (t == "crossing" || t == "mode=crossing") return crossing() = true, true;
        }
        if (m_kind == AreaKind::Chain) {
            if (t == "chaincontinuity") return m_tangency = !m_tangency, true;
            if (t == "position" || t == "g0" || t == "chaincontinuity=position") return m_tangency = false, true;
            if (t == "tangency" || t == "g1" || t == "g2" || t == "chaincontinuity=tangency") return m_tangency = true, true;
        }
        return false;
    }

    Step cont(std::string msg = {}) const
    {
        Prompt p;
        switch (m_kind) {
        case AreaKind::Boundary:
            p.text = m_boundaries.empty() ? "Select closed boundary curves" : "Select more boundary curves. Press Enter when done";
            p.pickCurve = true;
            break;
        case AreaKind::Rectangular: p.text = m_points.empty() ? "First corner of the rectangle" : "Other corner"; break;
        case AreaKind::Circular: p.text = m_points.empty() ? "Center of the circle" : "Radius"; break;
        case AreaKind::Fence:
            p.text = m_points.empty() ? "Start of the fence"
                                      : (m_points.size() == 1 ? "Next point of the fence" : "Next point of the fence. Press Enter when done");
            break;
        case AreaKind::Sphere: p.text = m_points.empty() ? "Center of the sphere" : "Radius"; break;
        case AreaKind::Chain: p.text = "Select a curve to start the chain"; p.pickCurve = true; break;
        }
        if (hasMode()) p.options.push_back({"Mode", m_crossing ? "Crossing" : "Window"});
        if (m_kind == AreaKind::Chain) p.options.push_back({"ChainContinuity", m_tangency ? "Tangency" : "Position"});
        return {Step::State::Continue, p, std::move(msg)};
    }

    // What was found, added to the selection (taken out with Cmd held) with the groups they are in.
    Step finish(CommandContext& ctx, const std::vector<ObjectId>& found) const
    {
        Document& d = ctx.doc;
        const bool removing = ctx.deselectHeld && ctx.deselectHeld();
        std::vector<ObjectId> ids;
        for (ObjectId id : d.withGroups(found))
            if (const Object* o = d.find(id); o && d.isSelectable(*o)) ids.push_back(id);
        size_t n = 0;
        if (removing) {
            for (ObjectId id : ids)
                if (d.isSelected(id)) d.select(id, false), ++n;
            return {Step::State::Done, {}, n ? std::to_string(n) + (n == 1 ? " object" : " objects") + " taken out of the selection."
                                               : "Nothing to take out of the selection."};
        }
        std::vector<ObjectId> fresh;
        for (ObjectId id : ids)
            if (!d.isSelected(id)) fresh.push_back(id);
        n = fresh.size();
        if (n) d.selectBatch(fresh);
        return {Step::State::Done, {}, n ? std::to_string(n) + (n == 1 ? " object" : " objects") + " added to the selection."
                                         : "No objects found to add to the selection."};
    }

    Step boundary(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Curve && in.object) {
            const Object* o = ctx.doc.find(in.object);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || !c->IsClosed()) return cont("Pick a closed curve.");
            if (std::find(m_boundaries.begin(), m_boundaries.end(), in.object) == m_boundaries.end())
                m_boundaries.push_back(in.object);
            return cont();
        }
        if (in.kind != Input::Kind::Enter) return cont();
        if (m_boundaries.empty()) return {Step::State::Cancelled, {}, {}};
        const Projector project = viewProjector(activeView(ctx));
        std::vector<std::vector<ON_2dPoint>> polygons;
        for (ObjectId id : m_boundaries)
            if (const Object* o = ctx.doc.find(id))
                for (auto& piece : screenPiecesOf(ctx.doc, *o, project)) polygons.push_back(std::move(piece));
        return finish(ctx, pickInPolygons(ctx.doc, project, polygons, m_crossing, m_boundaries));
    }

    Step chain(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Curve || !in.object) return cont();
        const Object* o = ctx.doc.find(in.object);
        if (!o || !ON_Curve::Cast(o->geometry.get())) return cont("Pick a curve.");
        return finish(ctx, curveChain(ctx.doc, in.object, m_tangency, ctx.doc.absoluteTolerance()));
    }

    Step finishRectangle(CommandContext& ctx)
    {
        const Projector project = viewProjector(activeView(ctx));
        const ON_2dPoint a = project(m_points[0]), b = project(m_points[1]);
        const std::vector<ON_2dPoint> rect{a, ON_2dPoint(b.x, a.y), b, ON_2dPoint(a.x, b.y)};
        return finish(ctx, pickInPolygons(ctx.doc, project, {rect}, m_crossing));
    }

    Step finishFence(CommandContext& ctx)
    {
        const Projector project = viewProjector(activeView(ctx));
        std::vector<ON_2dPoint> fence;
        for (const auto& p : m_points) fence.push_back(project(p));
        return finish(ctx, pickByFence(ctx.doc, project, fence));
    }

    // The circle's or sphere's radius, typed or given by a point (`through`).
    Step finishRadius(CommandContext& ctx, double r, const ON_3dPoint* through = nullptr)
    {
        if (!(r > 0)) return cont("The radius must be more than 0.");
        const ON_3dPoint c = m_points[0];
        if (m_kind == AreaKind::Sphere) return finish(ctx, pickInSphere(ctx.doc, c, r, m_crossing));
        const Make2DView view = activeView(ctx);
        const Projector project = viewProjector(view);
        const ON_2dPoint sc = project(c);
        // On screen the radius is the one seen: to the point given, or across the view at the centre's depth.
        const ON_2dPoint edge = through ? project(*through) : project(c + r * view.right);
        return finish(ctx, pickInCircle(ctx.doc, project, sc, sc.DistanceTo(edge), m_crossing));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SelBoundary", dn::AreaSelectCommand(dn::AreaKind::Boundary))
DN_COMMAND("SelRectangular", dn::AreaSelectCommand(dn::AreaKind::Rectangular))
DN_COMMAND("SelCircular", dn::AreaSelectCommand(dn::AreaKind::Circular))
DN_COMMAND("SelFence", dn::AreaSelectCommand(dn::AreaKind::Fence))
DN_COMMAND("SelVolumeSphere", dn::AreaSelectCommand(dn::AreaKind::Sphere))
DN_COMMAND("SelChain", dn::AreaSelectCommand(dn::AreaKind::Chain))

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Lasso, SelBrush, SelBrushPoints, SelBox and SelConnected (docs/commands/select_lasso_brush.md).
//
// Lasso and the brushes ask for a stroke in a viewport (Prompt::stroke): the window draws it, picks what it takes as a box
// selection would (core/StrokeSelect.h: objects, shown control points, or SubD parts in a part mode) and tells the
// command how many (Input::Kind::Stroke). SelBox and SelConnected work here: what they find is added to the selection
// (taken out with Cmd held). Selecting is not an undo step.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>
#include <string>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/StrokeSelect.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool startsOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

std::string number(double v)
{
    std::ostringstream s;
    s.precision(6);
    s << v;
    return s.str();
}

std::string things(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Objects found, added to the selection with their groups (taken out with Cmd held).
std::string addObjects(CommandContext& ctx, const std::vector<ObjectId>& found)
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
        return n ? things(n, "object", "objects") + " taken out of the selection." : "Nothing to take out of the selection.";
    }
    std::vector<ObjectId> fresh;
    for (ObjectId id : ids)
        if (!d.isSelected(id)) fresh.push_back(id);
    if (!fresh.empty()) d.selectBatch(fresh);
    return fresh.empty() ? "No objects found to add to the selection." : things(fresh.size(), "object", "objects") + " selected.";
}

// ---------------------------------------------------------------- Lasso, SelBrush, SelBrushPoints

class StrokeCommand : public Command {
public:
    enum class Kind { Lasso, Brush, BrushPoints };
    explicit StrokeCommand(Kind k) : m_kind(k) {}

    const char* name() const override
    {
        return m_kind == Kind::Lasso ? "Lasso" : m_kind == Kind::Brush ? "SelBrush" : "SelBrushPoints";
    }
    bool recordsUndo() const override { return false; }

    // The brush's radius in pixels the next run starts from (kept while the program runs).
    static double& brushSize()
    {
        static double r = 20;
        return r;
    }

    Step start(CommandContext&, const std::string& args) override
    {
        m_typed.clear();
        std::istringstream words(args);
        for (std::string w; words >> w;)
            if (!typedRadius(w)) option(w);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_askingSize) {
            if (in.kind == Input::Kind::Enter) {
                m_askingSize = false;
                return cont(prompt());
            }
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || *v < 1 || *v > 500) return cont(prompt(), "The brush size is a radius in pixels, from 1 to 500.");
            brushSize() = *v;
            m_askingSize = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Stroke) {
            const size_t n = in.part > 0 ? size_t(in.part) : 0;
            const char* one = m_kind == Kind::BrushPoints ? "point" : "item";
            const char* many = m_kind == Kind::BrushPoints ? "points" : "items";
            return {Step::State::Done, {}, n ? things(n, one, many) + " picked." : "Nothing picked."};
        }
        // Card 77G: the stroke typed (a command file, an AI client): its points one by one, then Enter. It is judged in plan
        // on the construction plane (a Top view of it): a lasso takes what lies wholly inside the loop, a brush what comes
        // within Radius= (model units) of the line.
        if (in.kind == Input::Kind::Enter) {
            if (m_typed.empty()) return {Step::State::Cancelled, {}, {}};
            return typedPick(ctx);
        }
        if (in.kind == Input::Kind::Text && typedRadius(in.text)) return cont(prompt());
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
        if (in.kind == Input::Kind::Text)
            if (const auto p = parsePoint(in.text, ctx.cplane, m_typed.empty() ? ctx.lastPoint : std::optional<ON_3dPoint>(m_typed.back()))) {
                m_typed.push_back(*p);
                ctx.lastPoint = *p;
                return cont(prompt());
            }
        return cont(prompt(), m_kind == Kind::Lasso ? "Drag a loop round what to select, or type its points and press Enter."
                                                    : "Drag the brush over what to select, or type its points (Radius=) and press Enter.");
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.noSnap = true;
        if (m_askingSize) {
            p.text = "Brush size in pixels <" + number(brushSize()) + ">";
            return p;
        }
        p.stroke = m_kind == Kind::Lasso ? 1 : 2;
        p.brushSize = brushSize();
        p.strokePoints = m_kind == Kind::BrushPoints;
        if (m_kind == Kind::Lasso) {
            p.text = "Drag a loop round what to select (Shift adds, Cmd takes out)";
        } else {
            p.text = m_kind == Kind::BrushPoints ? "Drag the brush over control points to select (Shift adds, Cmd takes out)"
                                                 : "Drag the brush over what to select (Shift adds, Cmd takes out)";
            p.options = {{"BrushSize", number(brushSize())}, {"Radius", number(m_radius)}};  // card 77G: Radius for a typed stroke
        }
        return p;
    }

    bool option(const std::string& text)
    {
        if (m_kind == Kind::Lasso) return false;
        std::string name = text, value;
        if (auto eq = text.find('='); eq != std::string::npos) name = text.substr(0, eq), value = text.substr(eq + 1);
        if (!startsOption(name, "BrushSize")) return false;
        if (value.empty()) {
            m_askingSize = true;
            return true;
        }
        const auto v = parseNumber(value);
        if (!v || *v < 1 || *v > 500) return false;
        brushSize() = *v;
        return true;
    }

    bool typedRadius(const std::string& text)
    {
        if (m_kind == Kind::Lasso) return false;
        const auto eq = text.find('=');
        if (eq == std::string::npos || !startsOption(text.substr(0, eq), "Radius") || text.substr(0, eq).size() < 2) return false;
        const auto v = parseNumber(text.substr(eq + 1));
        if (!v || *v <= 0) return false;
        m_radius = *v;
        return true;
    }
    Step typedPick(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        const ON_Plane plane = ctx.cplane;
        const Projector plan = [plane](const ON_3dPoint& p) {
            double u = 0, v = 0;
            plane.ClosestPointTo(p, &u, &v);
            return ON_2dPoint(u, v);
        };
        StrokeRequest r;
        r.shape = m_kind == Kind::Lasso ? StrokeShape::Lasso : StrokeShape::Brush;
        for (const ON_3dPoint& p : m_typed) r.path.push_back(plan(p));
        if (r.shape == StrokeShape::Lasso && r.path.size() < 3)
            return cont(prompt(), "A typed lasso needs three points or more.");
        if (r.shape == StrokeShape::Brush) {
            if (r.path.size() == 1) r.path.push_back(r.path.front());
            r.radius = m_radius > 0 ? m_radius : std::max(10 * d.absoluteTolerance(), 1e-6);
        }
        r.points = m_kind == Kind::BrushPoints;
        const StrokePick got = strokePick(d, plan, r);
        const bool removing = ctx.deselectHeld && ctx.deselectHeld();
        size_t n = 0;
        if (r.points) {
            for (const PointRef& pr : got.points)
                if (d.isPointSelected(pr.id, pr.index) == removing) d.selectPoint(pr.id, pr.index, !removing), ++n;
            return {Step::State::Done, {}, n ? things(n, "point", "points") + " picked." : "Nothing picked."};
        }
        return {Step::State::Done, {}, got.objects.empty() ? std::string("Nothing picked.") : addObjects(ctx, got.objects)};
    }

    Kind m_kind;
    bool m_askingSize = false;
    std::vector<ON_3dPoint> m_typed;  // card 77G: a typed stroke's points
    double m_radius = 0;              // card 77G: a typed brush's radius in model units (0: ten tolerances)
};

// ---------------------------------------------------------------- SelBox

class SelBoxCommand : public Command {
public:
    const char* name() const override { return "SelBox"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext&, const std::string& args) override
    {
        const std::string a = lower(args);
        if (a.find("crossing=yes") != std::string::npos || a == "crossing") m_crossing = true;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string name = in.text, value;
            if (auto eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = lower(in.text.substr(eq + 1));
            if (startsOption(name, "Crossing")) {
                m_crossing = value.empty() ? !m_crossing : startsOption(value, "yes");
                return cont(prompt());
            }
        }
        std::optional<ON_3dPoint> point;
        if (in.kind == Input::Kind::Point) point = in.point;
        if (!point && in.kind == Input::Kind::Text && m_corners.size() < 2)
            point = parsePoint(in.text, ctx.cplane, m_corners.empty() ? ctx.lastPoint : std::optional<ON_3dPoint>(m_corners.back()));
        if (m_corners.size() < 2) {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (!point) return cont(prompt(), "Click a corner of the box's base, or type it.");
            m_plane = ctx.cplane;
            if (m_corners.empty()) m_plane.origin = *point;
            m_corners.push_back(m_corners.empty() ? *point : ontoBase(*point));
            ctx.lastPoint = *point;
            return cont(prompt());
        }
        // The height: a point on the line up from the second corner, a typed number, or Enter for a flat box.
        double h = 0;
        if (point) h = (*point - m_corners[1]) * m_plane.zaxis;
        else if (in.kind == Input::Kind::Text) {
            const auto v = parseNumber(in.text);
            if (!v) return cont(prompt(), "Type the height, or click it.");
            h = *v;
        } else if (in.kind != Input::Kind::Enter) {
            return cont(prompt());
        }
        return finish(ctx, boxFromCorners(m_plane, m_corners[0], m_corners[1], h));
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_corners.empty() || !cursor.IsValid()) return pv;
        Box3 box = m_corners.size() == 1 ? boxFromCorners(m_plane, m_corners[0], ontoBase(cursor), 0)
                                         : boxFromCorners(m_plane, m_corners[0], m_corners[1], (cursor - m_corners[1]) * m_plane.zaxis);
        auto at = [&](double x, double y, double z) {
            return box.frame.origin + x * box.frame.xaxis + y * box.frame.yaxis + z * box.frame.zaxis;
        };
        for (double z : {box.z.Min(), box.z.Max()})
            pv.guides.push_back({at(box.x.Min(), box.y.Min(), z), at(box.x.Max(), box.y.Min(), z), at(box.x.Max(), box.y.Max(), z),
                                 at(box.x.Min(), box.y.Max(), z), at(box.x.Min(), box.y.Min(), z)});
        for (double x : {box.x.Min(), box.x.Max()})
            for (double y : {box.y.Min(), box.y.Max()}) pv.guides.push_back({at(x, y, box.z.Min()), at(x, y, box.z.Max())});
        pv.markers = m_corners;
        if (m_corners.size() == 2) pv.readout = lengthText(ctx.doc, box.z.Length());
        return pv;
    }

private:
    ON_3dPoint ontoBase(const ON_3dPoint& p) const { return m_plane.ClosestPointTo(p); }

    Prompt prompt() const
    {
        Prompt p;
        if (m_corners.empty()) p.text = "First corner of the box's base";
        else if (m_corners.size() == 1) {
            p.text = "Other corner of the base";
            p.orthoFrom = m_corners[0];
        } else {
            p.text = "Height. Press Enter for a flat box";
            p.constrainTo = ON_Line(m_corners[1], m_corners[1] + m_plane.zaxis);
        }
        p.options = {{"Crossing", m_crossing ? "Yes" : "No"}};
        return p;
    }

    Step finish(CommandContext& ctx, const Box3& box)
    {
        // Control points shown: the box picks points (as a box dragged in a view does).
        if (ctx.doc.anyPointsOn()) {
            const auto pts = controlPointsInBox(ctx.doc, box);
            const bool removing = ctx.deselectHeld && ctx.deselectHeld();
            for (const PointRef& r : pts) ctx.doc.selectPoint(r.id, r.index, !removing);
            return {Step::State::Done, {}, things(pts.size(), "control point", "control points") + (removing ? " taken out of the selection." : " selected.")};
        }
        return {Step::State::Done, {}, addObjects(ctx, pickInBox(ctx.doc, box, m_crossing))};
    }

    bool m_crossing = false;
    ON_Plane m_plane = ON_Plane::World_xy;
    std::vector<ON_3dPoint> m_corners;
};

// ---------------------------------------------------------------- SelConnected

class SelConnectedCommand : public Command {
public:
    const char* name() const override { return "SelConnected"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_tolerance = ctx.doc.absoluteTolerance();
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        // One object selected already: it is the start.
        if (ctx.doc.selected().size() == 1) return finish(ctx, ctx.doc.selected().front());
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_askingTolerance) {
            if (in.kind == Input::Kind::Enter) {
                m_askingTolerance = false;
                return cont(prompt());
            }
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || !(*v > 0)) return cont(prompt(), "The tolerance is a distance above 0.");
            m_tolerance = *v;
            m_askingTolerance = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().size() == 1) return finish(ctx, ctx.doc.selected().front());
            return {Step::State::Cancelled, {}, {}};
        }
        if (in.kind == Input::Kind::Curve && in.object) return finish(ctx, in.object);
        if (in.kind == Input::Kind::Face && in.object) return finish(ctx, in.object);
        return cont(prompt(), "Pick a curve or surface to start from.");
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_askingTolerance) {
            p.text = "Tolerance <" + number(m_tolerance) + ">";
            return p;
        }
        p.text = "Pick a curve or surface to start from";
        p.pickCurve = true;
        p.pickFaces = true;
        p.options = {{"Type", m_kind == ConnectKind::Curves ? "Curves" : m_kind == ConnectKind::Surfaces ? "Surfaces" : "Both"},
                     {"Tolerance", number(m_tolerance)}};
        return p;
    }

    bool option(const std::string& text)
    {
        std::string name = text, value;
        if (auto eq = text.find('='); eq != std::string::npos) name = text.substr(0, eq), value = lower(text.substr(eq + 1));
        if (startsOption(name, "Type")) {
            if (value.empty()) m_kind = ConnectKind((int(m_kind) + 1) % 3);
            else if (startsOption(value, "curves")) m_kind = ConnectKind::Curves;
            else if (startsOption(value, "surfaces")) m_kind = ConnectKind::Surfaces;
            else if (startsOption(value, "both")) m_kind = ConnectKind::Both;
            else return false;
            return true;
        }
        if (startsOption(name, "Tolerance")) {
            if (value.empty()) {
                m_askingTolerance = true;
                return true;
            }
            const auto v = parseNumber(value);
            if (!v || !(*v > 0)) return false;
            m_tolerance = *v;
            return true;
        }
        return false;
    }

    Step finish(CommandContext& ctx, ObjectId start)
    {
        const auto found = connectedObjects(ctx.doc, start, m_kind, m_tolerance);
        if (found.empty()) return {Step::State::Done, {}, "Nothing connected found."};
        const std::string msg = addObjects(ctx, found);
        return {Step::State::Done, {}, things(found.size(), "connected object", "connected objects") + " (with the one picked). " + msg};
    }

    ConnectKind m_kind = ConnectKind::Both;
    double m_tolerance = 0.001;
    bool m_askingTolerance = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Lasso", dn::StrokeCommand(dn::StrokeCommand::Kind::Lasso))
DN_COMMAND("SelBrush", dn::StrokeCommand(dn::StrokeCommand::Kind::Brush))
DN_COMMAND("SelBrushPoints", dn::StrokeCommand(dn::StrokeCommand::Kind::BrushPoints))
DN_COMMAND("SelBox", dn::SelBoxCommand())
DN_COMMAND("SelConnected", dn::SelConnectedCommand())

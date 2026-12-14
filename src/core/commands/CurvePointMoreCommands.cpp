// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Silhouette, PointGrid, MarkFoci, DrapePt, DupMeshEdge, ExtendDynamic, PointCloudSection and PointCloudContour
// (docs/commands/curve_point_more.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>

#include "core/Command.h"
#include "core/CurvePointMore.h"
#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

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

// "Name=value" typed: the value when the name is this option's.
std::optional<std::string> optionValue(const std::string& typed, const char* option)
{
    const auto eq = typed.find('=');
    if (eq == std::string::npos || eq == 0) return std::nullopt;
    if (!isOption(typed.substr(0, eq), option)) return std::nullopt;
    return typed.substr(eq + 1);
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::optional<ON_3dPoint> pointOf(CommandContext& ctx, const Input& in)
{
    std::optional<ON_3dPoint> p;
    if ((in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) && in.point.IsValid())
        p = in.point;
    else if (in.kind == Input::Kind::Text)
        p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (p) ctx.lastPoint = p;
    return p;
}

// How the active viewport looks (along the construction plane's normal when there is none: tests, scripts).
SightLine sightOf(const CommandContext& ctx)
{
    SightLine s;
    s.forward = -ctx.cplane.zaxis;
    if (ctx.viewNamed)
        if (const auto v = ctx.viewNamed("")) s.perspective = v->perspective, s.eye = v->eye, s.forward = v->forward;
    s.forward.Unitize();
    return s;
}

// The objects of these kinds among the selection.
std::vector<ObjectId> selectedOf(const CommandContext& ctx, unsigned kinds)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && o->geometry && selectKindAllows(kinds, *o->geometry)) out.push_back(id);
    return out;
}

// The new objects put in one group of their own (when there are two or more).
void groupTogether(Document& doc, const std::vector<ObjectId>& ids)
{
    if (ids.size() < 2) return;
    const GroupRef g{doc.newGroupId(), doc.newGroupName()};
    for (ObjectId id : ids) doc.setGroups(id, {g});
}

PreviewPolyline rectangle(const ON_Plane& plane, const ON_3dPoint& a, const ON_3dPoint& b)
{
    double ax, ay, bx, by;
    plane.ClosestPointTo(a, &ax, &ay);
    plane.ClosestPointTo(b, &bx, &by);
    return {plane.PointAt(ax, ay), plane.PointAt(bx, ay), plane.PointAt(bx, by), plane.PointAt(ax, by), plane.PointAt(ax, ay)};
}

constexpr unsigned kFaced = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;

// ---------------------------------------------------------------- Silhouette

class SilhouetteCommand : public Command {
public:
    const char* name() const override { return "Silhouette"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedOf(ctx, kFaced).empty()) return make(ctx);
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        if (selectedOf(ctx, kFaced).empty()) return cancelled("Nothing to take the outline of.");
        return make(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select surfaces, polysurfaces, meshes or SubDs for the outline. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = kFaced;
        return p;
    }
    Step make(CommandContext& ctx)
    {
        const SightLine sight = sightOf(ctx);
        const double tol = 10 * ctx.doc.absoluteTolerance();  // decided: ten times the file's tolerance
        std::vector<ObjectId> all;
        size_t without = 0;
        for (ObjectId id : selectedOf(ctx, kFaced)) {
            const Object* o = ctx.doc.find(id);
            const int layer = o->layer;
            auto curves = silhouetteCurves(*o->geometry, sight, tol);
            if (curves.empty()) ++without;
            std::vector<ObjectId> mine;
            for (const auto& c : curves)
                if (ObjectId made = ctx.doc.add(*c, layer)) mine.push_back(made);
            groupTogether(ctx.doc, mine);  // one object's outline together
            all.insert(all.end(), mine.begin(), mine.end());
        }
        ctx.doc.clearSelection();
        ctx.doc.setSelection(all);
        if (all.empty()) return done("No outline: nothing turns edge-on in this view.");
        std::string msg = plural(all.size(), "outline curve", "outline curves") + " made.";
        if (without) msg += " " + plural(without, "object has", "objects have") + " no outline in this view.";
        return done(msg);
    }
};

// ---------------------------------------------------------------- PointGrid

struct GridSettings {
    int rows = 3, columns = 3;
    double dx = 1, dy = 1;
};
GridSettings s_grid;

class PointGridCommand : public Command {
public:
    const char* name() const override { return "PointGrid"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_asking.empty() ? cancelled() : (m_asking.clear(), cont(prompt()));
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
            if (in.kind != Input::Kind::Text) return cont(prompt());
            const std::string what = m_asking;
            m_asking.clear();
            return set(what, in.text);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            for (const char* opt : {"Rows", "Columns", "XSpacing", "YSpacing"}) {
                if (auto v = optionValue(in.text, opt)) return set(opt, *v);
                if (isOption(in.text, opt)) return m_asking = opt, cont(prompt());
            }
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        std::vector<ObjectId> ids;
        for (const auto& q : pointGrid(ctx.cplane, *p, m_g.rows, m_g.columns, m_g.dx, m_g.dy))
            if (ObjectId id = ctx.doc.add(ON_Point(q))) ids.push_back(id);
        groupTogether(ctx.doc, ids);  // decided: the grid is one group
        ctx.doc.clearSelection();
        ctx.doc.setSelection(ids);
        s_grid = m_g;
        return done(plural(ids.size(), "point", "points") + " made (" + std::to_string(m_g.rows) + " rows, " +
                    std::to_string(m_g.columns) + " columns), grouped.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_asking.empty() || !cursor.IsValid()) return pv;
        pv.dots = pointGrid(ctx.cplane, cursor, m_g.rows, m_g.columns, m_g.dx, m_g.dy);
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking == "Rows") p.text = "Number of rows <" + std::to_string(m_g.rows) + ">";
        else if (m_asking == "Columns") p.text = "Number of columns <" + std::to_string(m_g.columns) + ">";
        else if (m_asking == "XSpacing") p.text = "Spacing along X <" + number(m_g.dx) + ">";
        else if (m_asking == "YSpacing") p.text = "Spacing along Y <" + number(m_g.dy) + ">";
        else p.text = "Base point of the grid";
        p.options = {{"Rows", std::to_string(m_g.rows)},
                     {"Columns", std::to_string(m_g.columns)},
                     {"XSpacing", number(m_g.dx)},
                     {"YSpacing", number(m_g.dy)}};
        return p;
    }
    Step set(const std::string& what, const std::string& text)
    {
        const auto n = parseNumber(text);
        if (what == "Rows" || what == "Columns") {
            if (!n || *n < 1 || *n > 1000 || std::floor(*n) != *n) return cont(prompt(), "Type a whole number from 1 to 1000.");
            (what == "Rows" ? m_g.rows : m_g.columns) = int(*n);
        } else {
            if (!n || !(*n > 0)) return cont(prompt(), "The spacing must be more than 0.");
            (what == "XSpacing" ? m_g.dx : m_g.dy) = *n;
        }
        return cont(prompt());
    }
    GridSettings m_g = s_grid;
    std::string m_asking;
};

// ---------------------------------------------------------------- MarkFoci

class MarkFociCommand : public Command {
public:
    const char* name() const override { return "MarkFoci"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedOf(ctx, SelectCurves).empty()) return make(ctx);
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves in a viewport, then press Enter.");
        if (selectedOf(ctx, SelectCurves).empty()) return cancelled("No curve selected.");
        return make(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select ellipses, parabolas or hyperbolas. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectCurves;
        return p;
    }
    Step make(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        size_t skipped = 0;
        for (ObjectId id : selectedOf(ctx, SelectCurves)) {
            const Object* o = ctx.doc.find(id);
            const auto* c = ON_Curve::Cast(o->geometry.get());
            const ConicFoci f = c ? conicFoci(*c, ctx.doc.absoluteTolerance()) : ConicFoci{};
            if (f.foci.empty()) {
                ++skipped;
                continue;
            }
            for (const auto& p : f.foci)
                if (ObjectId pid = ctx.doc.add(ON_Point(p), o->layer)) made.push_back(pid);
        }
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        if (made.empty()) return done("No foci: the curves are not ellipses, parabolas or hyperbolas.");
        std::string msg = plural(made.size(), "focus point", "focus points") + " marked.";
        if (skipped) msg += " " + plural(skipped, "curve is", "curves are") + " not a conic and were skipped.";
        return done(msg);
    }
};

// ---------------------------------------------------------------- DrapePt

double s_drapeSpacing = 1;

class DrapePtCommand : public Command {
public:
    const char* name() const override { return "DrapePt"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_targets = selectedOf(ctx, kFaced);
        if (m_targets.empty()) ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_asking ? (m_asking = false, cont(prompt())) : cancelled();
        if (m_targets.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select surfaces or meshes, then press Enter.");
            m_targets = selectedOf(ctx, kFaced);
            if (m_targets.empty()) return cancelled("Nothing to drape points onto.");
            return cont(prompt());
        }
        if (m_asking) {
            if (in.kind == Input::Kind::Enter) return m_asking = false, cont(prompt());
            return setSpacing(in.text);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (auto v = optionValue(in.text, "Spacing")) return setSpacing(*v);
            if (isOption(in.text, "Spacing")) return m_asking = true, cont(prompt());
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (!m_first) {
            m_first = p;
            m_plane = ON_Plane(*p, ctx.cplane.xaxis, ctx.cplane.yaxis);
            return cont(prompt());
        }
        std::vector<std::shared_ptr<const ON_Geometry>> targets;
        for (ObjectId id : m_targets)
            if (const Object* o = ctx.doc.find(id)) targets.push_back(o->geometry);
        int missed = 0;
        const auto pts = drapePoints(targets, m_plane, *m_first, *p, sightOf(ctx), m_spacing, ctx.doc.absoluteTolerance(), &missed);
        if (pts.empty()) {
            m_first.reset();
            return cont(prompt(), "No point of that area lands on the objects (or it holds no grid point). Pick the area again.");
        }
        std::vector<ObjectId> ids;
        for (const auto& q : pts)
            if (ObjectId id = ctx.doc.add(ON_Point(q))) ids.push_back(id);
        groupTogether(ctx.doc, ids);
        ctx.doc.clearSelection();
        ctx.doc.setSelection(ids);
        s_drapeSpacing = m_spacing;
        std::string msg = plural(ids.size(), "point", "points") + " draped onto the objects.";
        if (missed) msg += " " + plural(size_t(missed), "grid point misses", "grid points miss") + " them.";
        return done(msg);
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_first || !cursor.IsValid()) return pv;
        pv.markers = {*m_first};
        pv.shapes = {rectangle(m_plane, *m_first, cursor)};
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_targets.empty()) {
            p.text = "Select surfaces, polysurfaces, meshes or SubDs to drape points onto. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = kFaced;
            return p;
        }
        if (m_asking) {
            p.text = "Spacing between the points <" + number(m_spacing) + ">";
            return p;
        }
        p.text = m_first ? "Opposite corner of the area" : "First corner of the area";
        p.options = {{"Spacing", number(m_spacing)}};
        if (m_first) p.orthoFrom = *m_first, p.orthoSquare = true;
        return p;
    }
    Step setSpacing(const std::string& text)
    {
        m_asking = false;
        const auto n = parseNumber(text);
        if (!n || !(*n > 0)) return cont(prompt(), "The spacing must be more than 0.");
        m_spacing = *n;
        return cont(prompt());
    }
    std::vector<ObjectId> m_targets;
    std::optional<ON_3dPoint> m_first;
    ON_Plane m_plane;
    bool m_asking = false;
    double m_spacing = s_drapeSpacing;
};

// ---------------------------------------------------------------- DupMeshEdge

MeshEdges s_meshEdges = MeshEdges::Naked;  // decided: Naked by default

const char* edgesName(MeshEdges k) { return k == MeshEdges::Naked ? "Naked" : k == MeshEdges::Unwelded ? "Unwelded" : "All"; }

class DupMeshEdgeCommand : public Command {
public:
    const char* name() const override { return "DupMeshEdge"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedOf(ctx, SelectMeshes).empty()) {
            // Batch 29B (docs/commands/mcp_ai_round3.md): options typed with the name are given first.
            if (!ctx.optionsWaiting) return make(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p);
        }
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto v = optionValue(in.text, "Edges");
            if (v || isOption(in.text, "Edges")) {
                const std::string t = v ? lower(*v) : std::string();
                if (!v) m_kind = m_kind == MeshEdges::Naked ? MeshEdges::Unwelded : m_kind == MeshEdges::Unwelded ? MeshEdges::All : MeshEdges::Naked;
                else if (!t.empty() && std::string("naked").rfind(t, 0) == 0) m_kind = MeshEdges::Naked;
                else if (!t.empty() && std::string("unwelded").rfind(t, 0) == 0) m_kind = MeshEdges::Unwelded;
                else if (!t.empty() && std::string("all").rfind(t, 0) == 0) m_kind = MeshEdges::All;
                else return cont(prompt(), "Edges is Naked, Unwelded or All.");
                return cont(prompt());
            }
            for (MeshEdges k : {MeshEdges::Naked, MeshEdges::Unwelded, MeshEdges::All})
                if (isOption(in.text, edgesName(k))) return m_kind = k, cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select meshes in a viewport, then press Enter.");
        if (selectedOf(ctx, SelectMeshes).empty()) return cancelled("No mesh selected.");
        return make(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select meshes to duplicate edges of. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        p.options = {{"Edges", edgesName(m_kind)}};
        return p;
    }
    Step make(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        for (ObjectId id : selectedOf(ctx, SelectMeshes)) {
            const Object* o = ctx.doc.find(id);
            const auto* m = ON_Mesh::Cast(o->geometry.get());
            if (!m) continue;
            for (const auto& c : meshEdgeCurves(*m, m_kind))
                if (ObjectId cid = ctx.doc.add(*c, o->layer)) made.push_back(cid);
        }
        s_meshEdges = m_kind;
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        if (made.empty()) return done(std::string("The meshes have no ") + lower(edgesName(m_kind)) + " edges.");
        const std::string which = m_kind == MeshEdges::All ? "all the" : "the " + lower(edgesName(m_kind));
        return done(plural(made.size(), "polyline", "polylines") + " made from " + which + " edges.");
    }
    MeshEdges m_kind = s_meshEdges;
};

// ---------------------------------------------------------------- ExtendDynamic

ExtendKind s_extendKind = ExtendKind::Smooth;  // decided: Smooth by default

const char* extendName(ExtendKind k) { return k == ExtendKind::Smooth ? "Smooth" : k == ExtendKind::Line ? "Line" : "Arc"; }

class ExtendDynamicCommand : public Command {
public:
    const char* name() const override { return "ExtendDynamic"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto v = optionValue(in.text, "Type");
            if (v || isOption(in.text, "Type")) {
                const std::string t = v ? lower(*v) : std::string();
                if (!v) m_kind = m_kind == ExtendKind::Smooth ? ExtendKind::Line : m_kind == ExtendKind::Line ? ExtendKind::Arc : ExtendKind::Smooth;
                else if (!t.empty() && std::string("smooth").rfind(t, 0) == 0) m_kind = ExtendKind::Smooth;
                else if (!t.empty() && std::string("line").rfind(t, 0) == 0) m_kind = ExtendKind::Line;
                else if (!t.empty() && std::string("arc").rfind(t, 0) == 0) m_kind = ExtendKind::Arc;
                else return cont(prompt(), "Type is Smooth, Line or Arc.");
                return cont(prompt());
            }
        }
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(ObjectId(in.object)) : nullptr;
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c) return cont(prompt(), "Pick a curve near the end to extend.");
            if (c->IsClosed()) return cont(prompt(), "A closed curve has no end to extend.");
            m_curve = ObjectId(in.object);
            m_atEnd = !in.point.IsValid() || in.point.DistanceTo(c->PointAtEnd()) <= in.point.DistanceTo(c->PointAtStart());
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const ON_Curve* c = curve(ctx);
        if (!c) return cancelled("The curve is gone.");
        double length = 0;
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) length = *n;
        if (!(length > 0)) {
            const auto p = pointOf(ctx, in);
            if (!p) return cont(prompt(), "Pick where the extension ends, or type its length.");
            length = extensionToward(*c, m_atEnd, *p);
        }
        std::string why;
        auto r = extendByLength(*c, m_atEnd, length, m_kind, ctx.doc.absoluteTolerance(), why);
        if (!r) return cont(prompt(), why.empty() ? "Pick a point ahead of the end." : why);
        if (!ctx.doc.replace(m_curve, *r)) return cancelled("The curve could not be changed.");
        s_extendKind = m_kind;
        ctx.doc.clearSelection();
        ctx.doc.setSelection({m_curve});
        return done("Curve extended by " + number(length) + " (" + extendName(m_kind) + ").");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        const ON_Curve* c = curve(ctx);
        if (!c || !cursor.IsValid()) return pv;
        const double length = extensionToward(*c, m_atEnd, cursor);
        std::string why;
        if (auto r = extendByLength(*c, m_atEnd, length, m_kind, ctx.doc.absoluteTolerance(), why)) {
            pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.release()));
            pv.highlight = true;
            pv.readout = number(length);
        }
        return pv;
    }

private:
    const ON_Curve* curve(const CommandContext& ctx) const
    {
        const Object* o = m_curve ? ctx.doc.find(m_curve) : nullptr;
        return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_curve) {
            p.text = "Select a curve near the end to extend";
            p.pickCurve = true;
        } else {
            p.text = "End of the extension, or its length";
        }
        p.options = {{"Type", extendName(m_kind)}};
        return p;
    }
    ObjectId m_curve = 0;
    bool m_atEnd = true;
    ExtendKind m_kind = s_extendKind;
};

// ---------------------------------------------------------------- PointCloudSection, PointCloudContour

double s_cloudInterval = 1;

// The cloud picked (one), and its Thickness option: Auto (twice the average spacing, decided) or a typed width.
class CloudCommandBase : public Command {
protected:
    const ON_PointCloud* cloud(const CommandContext& ctx) const
    {
        const Object* o = m_cloud ? ctx.doc.find(m_cloud) : nullptr;
        return o ? ON_PointCloud::Cast(o->geometry.get()) : nullptr;
    }
    // From the selection: the one point cloud in it; a message when there is none or more.
    std::string takeCloud(CommandContext& ctx)
    {
        ObjectId found = 0;
        int n = 0;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_PointCloud::Cast(o->geometry.get())) found = id, ++n;
        if (n != 1) return n ? "Select only one point cloud." : "Select a point cloud.";
        m_cloud = found;
        m_spacing = averageSpacing(*cloud(ctx));
        if (!(m_spacing > 0)) {
            m_cloud = 0;
            return "The point cloud needs at least two points apart.";
        }
        ctx.doc.clearSelection();
        return {};
    }
    double thickness() const { return m_thickness > 0 ? m_thickness : 2 * m_spacing; }
    Prompt selectPrompt(const char* what) const
    {
        Prompt p;
        p.text = what;
        p.selectObjects = true;
        p.selectKinds = SelectPoints;
        return p;
    }
    OptionState thicknessOption() const
    {
        return {"Thickness", m_thickness > 0 ? number(m_thickness) : "Auto (" + number(2 * m_spacing) + ")"};
    }
    // Thickness typed as an option ("Thickness", "Thickness=0.5", "Thickness=Auto"); true when it was one.
    bool thicknessInput(const Input& in, std::string& msg)
    {
        if (m_askingThickness) {
            m_askingThickness = false;
            if (in.kind == Input::Kind::Enter) return true;
            return setThickness(in.text, msg), true;
        }
        if (in.kind != Input::Kind::Text) return false;
        if (auto v = optionValue(in.text, "Thickness")) return setThickness(*v, msg), true;
        if (isOption(in.text, "Thickness")) return m_askingThickness = true, true;
        return false;
    }
    void setThickness(const std::string& t, std::string& msg)
    {
        if (isOption(t, "Auto")) {
            m_thickness = 0;
            return;
        }
        const auto n = parseNumber(t);
        if (!n || !(*n > 0)) msg = "The thickness must be more than 0 (or Auto).";
        else m_thickness = *n;
    }
    Step finish(CommandContext& ctx, const std::vector<ObjectId>& made, int breaks, const char* what)
    {
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        if (made.empty()) return done(std::string("No ") + what + ": too few cloud points there (Thickness " + number(thickness()) + ").");
        std::string msg = plural(made.size(), what[0] == 's' ? "section curve" : "contour curve",
                                 what[0] == 's' ? "section curves" : "contour curves") + " made.";
        if (breaks) msg += " Broken in " + plural(size_t(breaks), "place", "places") + " where the points are too sparse.";
        return done(msg);
    }
    ObjectId m_cloud = 0;
    double m_spacing = 0, m_thickness = 0;  // 0: Auto
    bool m_askingThickness = false;
};

class PointCloudSectionCommand : public CloudCommandBase {
public:
    const char* name() const override { return "PointCloudSection"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) {
            std::string why = takeCloud(ctx);
            if (why.empty()) return cont(prompt());
        }
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_cloud) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select a point cloud, then press Enter.");
            std::string why = takeCloud(ctx);
            if (!why.empty()) return cancelled(why);
            return cont(prompt());
        }
        std::string msg;
        if (thicknessInput(in, msg)) return cont(prompt(), msg);
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (!m_start) return m_start = p, cont(prompt());
        const ON_PointCloud* c = cloud(ctx);
        if (!c) return cancelled("The point cloud is gone.");
        // The cutting plane holds the line and the view's direction.
        const SightLine sight = sightOf(ctx);
        ON_3dVector along = *p - *m_start;
        ON_3dVector normal = ON_CrossProduct(along, sight.forward);
        if (!normal.Unitize()) return cont(prompt(), "The line runs along the view; draw it across the view.");
        const CloudSection s = cloudSection(*c, ON_Plane(*m_start, normal), thickness(), m_spacing);
        std::vector<ObjectId> made;
        const int layer = ctx.doc.find(m_cloud)->layer;
        for (const auto& k : s.curves)
            if (ObjectId id = ctx.doc.add(*k, layer)) made.push_back(id);
        groupTogether(ctx.doc, made);
        return finish(ctx, made, s.breaks, "section");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_start && cursor.IsValid()) pv.markers = {*m_start}, pv.shapes = {{*m_start, cursor}};
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_cloud) return selectPrompt("Select a point cloud to section. Press Enter when done");
        Prompt p;
        if (m_askingThickness) p.text = "Thickness of the slice <" + number(thickness()) + ">";
        else p.text = m_start ? "End of the section line" : "Start of the section line";
        p.options = {thicknessOption()};
        return p;
    }
    std::optional<ON_3dPoint> m_start;
};

class PointCloudContourCommand : public CloudCommandBase {
public:
    const char* name() const override { return "PointCloudContour"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty())
            if (takeCloud(ctx).empty()) return cont(prompt());
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_cloud) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select a point cloud, then press Enter.");
            std::string why = takeCloud(ctx);
            if (!why.empty()) return cancelled(why);
            return cont(prompt());
        }
        std::string msg;
        if (thicknessInput(in, msg)) return cont(prompt(), msg);
        if (m_end) {
            // The interval: Enter keeps the one shown.
            if (in.kind == Input::Kind::Enter) return make(ctx, m_interval);
            std::string t = in.kind == Input::Kind::Text ? in.text : std::string();
            if (auto v = optionValue(t, "Interval")) t = *v;
            const auto n = parseNumber(t);
            if (!n || !(*n > 0)) return cont(prompt(), "The interval must be more than 0.");
            return make(ctx, *n);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (!m_base) return m_base = p, cont(prompt());
        if (p->DistanceTo(*m_base) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick a point away from the base point.");
        m_end = p;
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_base && !m_end && cursor.IsValid()) pv.markers = {*m_base}, pv.guides = {{*m_base, cursor}};
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_cloud) return selectPrompt("Select a point cloud to contour. Press Enter when done");
        Prompt p;
        if (m_askingThickness) p.text = "Thickness of each slice <" + number(thickness()) + ">";
        else if (!m_base) p.text = "Base point for the contours";
        else if (!m_end) p.text = "End of the direction square to the contour planes";
        else p.text = "Distance between contours <" + number(m_interval) + ">";
        p.options = {thicknessOption()};
        return p;
    }
    Step make(CommandContext& ctx, double interval)
    {
        const ON_PointCloud* c = cloud(ctx);
        if (!c) return cancelled("The point cloud is gone.");
        ON_3dVector dir = *m_end - *m_base;
        dir.Unitize();
        const auto offsets = cloudContourOffsets(*c, *m_base, dir, interval);
        if (offsets.empty()) return cont(prompt(), "No contour planes cross the cloud at that interval.");
        m_interval = s_cloudInterval = interval;
        const int layer = ctx.doc.find(m_cloud)->layer;
        std::vector<ObjectId> all;
        int breaks = 0;
        for (double d : offsets) {
            const CloudSection s = cloudSection(*c, ON_Plane(*m_base + d * dir, dir), thickness(), m_spacing);
            std::vector<ObjectId> plane;
            for (const auto& k : s.curves)
                if (ObjectId id = ctx.doc.add(*k, layer)) plane.push_back(id);
            groupTogether(ctx.doc, plane);  // one plane's curves together
            all.insert(all.end(), plane.begin(), plane.end());
            breaks += s.breaks;
        }
        return finish(ctx, all, breaks, "contours");
    }
    std::optional<ON_3dPoint> m_base, m_end;
    double m_interval = s_cloudInterval;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Silhouette", dn::SilhouetteCommand())
DN_COMMAND("PointGrid", dn::PointGridCommand())
DN_COMMAND("MarkFoci", dn::MarkFociCommand())
DN_COMMAND("DrapePt", dn::DrapePtCommand())
DN_COMMAND("DupMeshEdge", dn::DupMeshEdgeCommand())
DN_COMMAND("ExtendDynamic", dn::ExtendDynamicCommand())
DN_COMMAND("PointCloudSection", dn::PointCloudSectionCommand())
DN_COMMAND("PointCloudContour", dn::PointCloudContourCommand())

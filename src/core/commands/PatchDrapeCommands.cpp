// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Patch, Drape, Heightfield, TweenSurfaces, SrfPtGrid and DevLoft (docs/commands/surface_patch_drape.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Command.h"
#include "core/Meshing.h"
#include "core/PatchDrape.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n(name);
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

std::string num(double v)
{
    char s[32];
    std::snprintf(s, sizeof s, "%g", v);
    return s;
}
const char* yesNo(bool b) { return b ? "Yes" : "No"; }

// The wireframe of a would-be surface, for the preview.
void addWire(Preview& pv, const ON_Geometry* g)
{
    if (!g) return;
    for (auto& c : wireCurves(*g)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
}

// A number typed for an option: lo..hi, whole when `whole`.
std::optional<double> numberIn(const Input& in, double lo, double hi, bool whole)
{
    if (in.kind != Input::Kind::Text) return std::nullopt;
    const auto v = parseNumber(in.text);
    if (!v || *v < lo || *v > hi || (whole && std::floor(*v) != *v)) return std::nullopt;
    return v;
}

// A rectangle's outline in a plane from corner a to b (for the previews).
PreviewPolyline rectangle(const ON_Plane& plane, const ON_3dPoint& a, const ON_3dPoint& b)
{
    double ax, ay, bx, by;
    plane.ClosestPointTo(a, &ax, &ay);
    plane.ClosestPointTo(b, &bx, &by);
    return {plane.PointAt(ax, ay), plane.PointAt(bx, ay), plane.PointAt(bx, by), plane.PointAt(ax, by), plane.PointAt(ax, ay)};
}

std::optional<ON_3dPoint> pointOf(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face ||
        in.kind == Input::Kind::Edge)
        if (in.point.IsValid()) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

// --- Patch -----------------------------------------------------------------------------------------------------------

PatchOptions s_patch;

class PatchCommand : public Command {
public:
    const char* name() const override { return "Patch"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (take(ctx, ctx.doc.selected())) m_stage = Stage::Edges;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Number) return m_stage = Stage::Options, cont(prompt());
            ctx.doc.clearSelection();
            return cancelled();
        }
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Enter) {
                take(ctx, ctx.doc.selected());
                m_stage = Stage::Edges;
                return cont(prompt());
            }
            return cont(prompt(), "Select curves and points, then press Enter.");
        case Stage::Edges:
            if (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Edges) {
                std::vector<std::pair<std::uint64_t, int>> parts = in.parts;
                if (in.kind == Input::Kind::Edge) parts = {{in.object, in.part}};
                int added = 0;
                for (const auto& [id, e] : parts) added += addEdge(ctx, id, e);
                return cont(prompt(), added ? std::string() : "Click an edge of a surface.");
            }
            if (in.kind == Input::Kind::Curve) {
                if (in.object && take(ctx, {in.object})) return cont(prompt());
                return cont(prompt(), "Click an edge of a surface.");
            }
            if (in.kind == Input::Kind::Enter) {
                if (m_curves.empty() && m_points.empty() && m_edges.empty()) {
                    ctx.doc.clearSelection();
                    return {Step::State::Cancelled, {}, "Nothing to patch."};
                }
                m_stage = Stage::Options;
                return cont(prompt(), refresh(ctx));
            }
            return cont(prompt());
        case Stage::Number: {
            if (in.kind == Input::Kind::Enter) return m_stage = Stage::Options, cont(prompt());
            const bool spans = m_asking != 2;
            const auto v = spans ? numberIn(in, 1, 100, true) : numberIn(in, 0.001, 1000, false);
            if (!v) return cont(prompt(), spans ? "The spans are a whole number from 1 to 100." : "Stiffness is a number from 0.001 to 1000.");
            if (m_asking == 0) m_o.uSpans = int(*v);
            else if (m_asking == 1) m_o.vSpans = int(*v);
            else m_o.stiffness = *v;
            m_stage = Stage::Options;
            return cont(prompt(), refresh(ctx));
        }
        case Stage::Options:
            if (in.kind == Input::Kind::Text) {
                if (isOption(in.text, "USpans")) return m_asking = 0, m_stage = Stage::Number, cont(prompt());
                if (isOption(in.text, "VSpans")) return m_asking = 1, m_stage = Stage::Number, cont(prompt());
                if (isOption(in.text, "Stiffness")) return m_asking = 2, m_stage = Stage::Number, cont(prompt());
                if (isOption(in.text, "AdjustTangency")) return m_o.adjustTangency = !m_o.adjustTangency, cont(prompt(), refresh(ctx));
                if (isOption(in.text, "AutoTrim")) return m_o.autoTrim = !m_o.autoTrim, cont(prompt(), refresh(ctx));
                return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            }
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to make the patch, or change the options.");
            {
                const std::string why = refresh(ctx);
                if (!m_result.brep) return cont(prompt(), why);
                s_patch = m_o;
                int layer = 0;
                if (!m_ids.empty())
                    if (const Object* o = ctx.doc.find(m_ids.front())) layer = o->layer;
                const ObjectId id = ctx.doc.add(*m_result.brep, layer);
                ctx.doc.setSelection({id});
                const ON_NurbsSurface* n = ON_NurbsSurface::Cast(m_result.brep->m_S.Count() ? m_result.brep->m_S[0] : nullptr);
                std::string said = "Patch made";
                if (n) said += " (" + std::to_string(n->CVCount(0)) + " x " + std::to_string(n->CVCount(1)) + " control points)";
                said += m_result.trimmed ? ", trimmed by its outer curve" : "";
                said += "; the inputs are within " + lengthText(ctx.doc, m_result.deviation, 4) + " of it.";
                return done(said);
            }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage != Stage::Options && m_stage != Stage::Number) return pv;
        pv.highlight = true;
        addWire(pv, m_result.brep.get());
        return pv;
    }

private:
    enum class Stage { Select, Edges, Options, Number };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select curves and points to fit the patch through. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves | SelectPoints;
            return p;
        case Stage::Edges:
            p.text = "Select surface edges to fit the patch to as well. Press Enter when done";
            p.pickEdges = true;
            return p;
        case Stage::Number:
            p.text = m_asking == 0 ? "Spans in u <" + std::to_string(m_o.uSpans) + ">"
                     : m_asking == 1 ? "Spans in v <" + std::to_string(m_o.vSpans) + ">"
                                     : "Stiffness <" + num(m_o.stiffness) + ">";
            return p;
        case Stage::Options:
            p.text = "Press Enter to make the patch";
            p.options = {{"USpans", std::to_string(m_o.uSpans)},
                         {"VSpans", std::to_string(m_o.vSpans)},
                         {"Stiffness", num(m_o.stiffness)},
                         {"AdjustTangency", yesNo(m_o.adjustTangency)},
                         {"AutoTrim", yesNo(m_o.autoTrim)}};
            return p;
        }
        return p;
    }
    bool take(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        bool any = false;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (ON_Curve::Cast(o->geometry.get())) m_curves.push_back(o->geometry), any = true;
            else if (const auto* pt = ON_Point::Cast(o->geometry.get())) m_points.push_back(pt->point), any = true;
            else if (const auto* pc = ON_PointCloud::Cast(o->geometry.get())) {
                for (int i = 0; i < pc->PointCount(); ++i) m_points.push_back(pc->m_P[i]);
                any = true;
            } else continue;
            m_ids.push_back(id);
        }
        return any;
    }
    int addEdge(CommandContext& ctx, std::uint64_t id, int e)
    {
        const Object* o = ctx.doc.find(id);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || e < 0 || e >= b->m_E.Count()) return 0;
        for (const auto& have : m_edges)
            if (have.first.get() == o->geometry.get() && have.second == e) return 0;
        m_edges.emplace_back(o->geometry, e);
        m_ids.push_back(id);
        return 1;
    }
    std::string refresh(const CommandContext& ctx)
    {
        PatchInput in;
        for (const auto& g : m_curves) in.curves.push_back(ON_Curve::Cast(g.get()));
        in.points = m_points;
        for (const auto& [g, e] : m_edges) {
            const auto* b = ON_Brep::Cast(g.get());
            const ON_BrepEdge& edge = b->m_E[e];
            in.edges.push_back(&edge);
            const ON_BrepTrim* t = edge.TrimCount() ? edge.Trim(0) : nullptr;
            in.edgeFaces.push_back(t ? t->Face() : nullptr);
        }
        m_result = patchSurface(in, m_o, ctx.cplane.zaxis, ctx.doc.absoluteTolerance());
        if (!m_result.brep) return m_result.why;
        return "The inputs are within " + lengthText(ctx.doc, m_result.deviation, 4) + " of the patch.";
    }

    Stage m_stage = Stage::Select;
    int m_asking = 0;
    PatchOptions m_o = s_patch;
    std::vector<std::shared_ptr<const ON_Geometry>> m_curves;
    std::vector<ON_3dPoint> m_points;
    std::vector<std::pair<std::shared_ptr<const ON_Geometry>, int>> m_edges;
    std::vector<ObjectId> m_ids;
    PatchResult m_result;
};

// --- Drape -----------------------------------------------------------------------------------------------------------

bool s_autoSpacing = true;
double s_spacing = 1;

class DrapeCommand : public Command {
public:
    const char* name() const override { return "Drape"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_asking) return m_asking = false, cont(prompt());
            return cancelled();
        }
        if (m_asking) {
            if (in.kind == Input::Kind::Enter) return m_asking = false, cont(prompt());
            const auto v = numberIn(in, 1e-6, 1e9, false);
            if (!v) return cont(prompt(), "The spacing is a length above 0.");
            m_spacing = *v, m_auto = false, m_asking = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "AutoSpacing")) return m_auto = !m_auto, cont(prompt());
            if (isOption(in.text, "Spacing")) return m_asking = true, cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = p;
        if (!m_first) {
            m_first = p;
            m_plane = ON_Plane(*p, ctx.cplane.xaxis, ctx.cplane.yaxis);
            return cont(prompt());
        }
        DrapeView view;
        view.forward = -ctx.cplane.zaxis;
        if (ctx.viewNamed)
            if (const auto v = ctx.viewNamed("")) view.perspective = v->perspective, view.eye = v->eye, view.forward = v->forward;
        std::vector<std::shared_ptr<const DisplayMesh>> meshes;
        for (const Object& o : ctx.doc.objects())
            if (ctx.doc.isVisible(o))
                if (auto m = cachedMesh(o.geometry)) meshes.push_back(m);
        const DrapeResult r = drapeSurface(meshes, m_plane, *m_first, *p, view, m_auto ? 0 : m_spacing);
        if (!r.brep) return cont(prompt(), r.why + " Pick the opposite corner again.");
        s_autoSpacing = m_auto, s_spacing = m_spacing;
        const ObjectId id = ctx.doc.add(*r.brep);
        ctx.doc.setSelection({id});
        return done("Drape made: " + std::to_string(r.columns) + " x " + std::to_string(r.rows) + " control points, " +
                    std::to_string(r.hits) + " of them on objects.");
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
        if (m_asking) {
            p.text = "Spacing between sample points <" + num(m_spacing) + ">";
            return p;
        }
        p.text = m_first ? "Opposite corner of the area to drape over" : "First corner of the area to drape over";
        p.options = {{"AutoSpacing", yesNo(m_auto)}};
        if (!m_auto) p.options.push_back({"Spacing", num(m_spacing)});
        else p.options.push_back({"Spacing", "Auto"});
        if (m_first) p.orthoFrom = *m_first, p.orthoSquare = true;
        return p;
    }
    std::optional<ON_3dPoint> m_first;
    ON_Plane m_plane;
    bool m_asking = false, m_auto = s_autoSpacing;
    double m_spacing = s_spacing;
};

// --- Heightfield -----------------------------------------------------------------------------------------------------

int s_hfColumns = 64, s_hfRows = 64;
bool s_hfMesh = false;

class HeightfieldCommand : public Command {
public:
    // dialog: the picture asked for in a window (Heightfield); without, its name typed (-Heightfield, scripts).
    explicit HeightfieldCommand(bool dialog) : m_dialog(dialog) {}
    const char* name() const override { return "Heightfield"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.readImage) return {Step::State::Cancelled, {}, "Pictures cannot be read here."};
        if (!args.empty()) return open(ctx, args);
        if (m_dialog && ctx.askImageToOpen && ctx.windows()) {
            const auto path = ctx.askImageToOpen();
            if (!path) return cancelled();
            return open(ctx, *path);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Number) return m_stage = m_back, cont(prompt());
            return cancelled();
        }
        switch (m_stage) {
        case Stage::File:
            if (in.kind == Input::Kind::Text) return open(ctx, in.text);
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt());
        case Stage::First:
        case Stage::Second: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
            const auto p = pointOf(ctx, in);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            ctx.lastPoint = p;
            if (m_stage == Stage::First) {
                m_a = *p;
                m_plane = ON_Plane(*p, ctx.cplane.xaxis, ctx.cplane.yaxis);
                m_stage = Stage::Second;
                return cont(prompt());
            }
            double ax, ay, bx, by;
            m_plane.ClosestPointTo(m_a, &ax, &ay);
            m_plane.ClosestPointTo(*p, &bx, &by);
            const double shorter = std::min(std::abs(bx - ax), std::abs(by - ay));
            if (shorter <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The rectangle has no area; pick another corner.");
            m_b = *p;
            if (!m_heightTyped) m_height = shorter / 5;
            m_stage = Stage::Options;
            return cont(prompt(), refresh());
        }
        case Stage::Number: {
            if (in.kind == Input::Kind::Enter) return m_stage = m_back, cont(prompt());
            const auto v = m_asking == 2 ? numberIn(in, -1e9, 1e9, false) : numberIn(in, 2, 1000, true);
            if (!v) return cont(prompt(), m_asking == 2 ? "The height is a number." : "The points are a whole number from 2 to 1000.");
            if (m_asking == 0) m_columns = int(*v);
            else if (m_asking == 1) m_rows = int(*v);
            else m_height = *v, m_heightTyped = true;
            m_stage = m_back;
            return cont(prompt(), m_stage == Stage::Options ? refresh() : std::string());
        }
        case Stage::Options:
            if (in.kind == Input::Kind::Text) {
                if (option(in.text)) return cont(prompt(), m_stage == Stage::Options ? refresh() : std::string());
                return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            }
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to make the heightfield, or change the options.");
            {
                const std::string why = refresh();
                if (!m_result.brep && !m_result.mesh) return cont(prompt(), why);
                s_hfColumns = m_columns, s_hfRows = m_rows, s_hfMesh = m_mesh;
                const ObjectId id = m_result.mesh ? ctx.doc.add(*m_result.mesh) : ctx.doc.add(*m_result.brep);
                ctx.doc.setSelection({id});
                return done("Heightfield made: " + std::to_string(m_columns) + " x " + std::to_string(m_rows) +
                            (m_mesh ? " points as a mesh." : " control points."));
            }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == Stage::Second && cursor.IsValid()) {
            pv.markers = {m_a};
            pv.shapes = {rectangle(m_plane, m_a, cursor)};
        } else if (m_stage == Stage::Options || m_stage == Stage::Number) {
            pv.highlight = true;
            if (m_result.brep) addWire(pv, m_result.brep.get());
            else if (m_result.mesh) {
                // A mesh's rows and columns, every few of them.
                const ON_Mesh& m = *m_result.mesh;
                const int step = std::max(1, std::max(m_columns, m_rows) / 32);
                for (int j = 0; j < m_rows; j += step) {
                    PreviewPolyline row;
                    for (int i = 0; i < m_columns; ++i) row.push_back(m.m_V[j * m_columns + i]);
                    pv.shapes.push_back(row);
                }
                for (int i = 0; i < m_columns; i += step) {
                    PreviewPolyline col;
                    for (int j = 0; j < m_rows; ++j) col.push_back(m.m_V[j * m_columns + i]);
                    pv.shapes.push_back(col);
                }
            }
        }
        return pv;
    }

private:
    enum class Stage { File, First, Second, Options, Number };
    // An option typed: a number asked for (Columns, Rows, Height), or Output switched. False when it is none of them.
    bool option(const std::string& text)
    {
        const bool height = m_stage == Stage::Options && isOption(text, "Height");
        if (isOption(text, "Columns") || isOption(text, "Rows") || height) {
            m_asking = height ? 2 : isOption(text, "Columns") ? 0 : 1;
            m_back = m_stage, m_stage = Stage::Number;
            return true;
        }
        if (isOption(text, "Output")) return m_mesh = !m_mesh, true;
        return false;
    }
    Step open(CommandContext& ctx, const std::string& path)
    {
        auto img = ctx.readImage(path);
        if (!img || img->width <= 0) return {Step::State::Cancelled, {}, "The picture \"" + path + "\" could not be read."};
        m_image = std::move(*img);
        m_stage = Stage::First;
        return cont(prompt(), "Picture " + std::to_string(m_image.width) + " x " + std::to_string(m_image.height) + " pixels.");
    }
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::File: p.text = "Name of the picture file (png, jpg)"; return p;
        case Stage::First: p.text = "First corner of the heightfield"; break;
        case Stage::Second:
            p.text = "Opposite corner of the heightfield";
            p.orthoFrom = m_a, p.orthoSquare = true;
            break;
        case Stage::Number:
            p.text = m_asking == 0 ? "Points across (columns) <" + std::to_string(m_columns) + ">"
                     : m_asking == 1 ? "Points along (rows) <" + std::to_string(m_rows) + ">"
                                     : "Height of white <" + num(m_height) + ">";
            return p;
        case Stage::Options: p.text = "Press Enter to make the heightfield"; break;
        }
        p.options = {{"Columns", std::to_string(m_columns)}, {"Rows", std::to_string(m_rows)}};
        if (m_stage == Stage::Options) p.options.push_back({"Height", num(m_height)});
        p.options.push_back({"Output", m_mesh ? "Mesh" : "Surface"});
        return p;
    }
    std::string refresh()
    {
        m_result = heightfield(m_image, m_plane, m_a, m_b, m_columns, m_rows, m_height, m_mesh);
        return m_result.why;
    }
    bool m_dialog = true;
    Stage m_stage = Stage::File, m_back = Stage::Options;
    GrayImage m_image;
    ON_3dPoint m_a, m_b;
    ON_Plane m_plane;
    int m_columns = s_hfColumns, m_rows = s_hfRows, m_asking = 0;
    double m_height = 1;
    bool m_heightTyped = false, m_mesh = s_hfMesh;
    HeightfieldResult m_result;
};

// --- TweenSurfaces ---------------------------------------------------------------------------------------------------

int s_tweenCount = 1, s_tweenSamples = 10;
TweenSrfMatch s_tweenMatch = TweenSrfMatch::Refit;

const char* matchName(TweenSrfMatch m)
{
    return m == TweenSrfMatch::None ? "None" : m == TweenSrfMatch::Refit ? "Refit" : "SamplePoints";
}

const ON_Surface* surfaceOf(const ON_Geometry* g)
{
    const auto* b = ON_Brep::Cast(g);
    if (b && b->m_F.Count() == 1) return &b->m_F[0];
    return ON_Surface::Cast(g);
}

class TweenSurfacesCommand : public Command {
public:
    const char* name() const override { return "TweenSurfaces"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (take(ctx)) return m_stage = Stage::Options, cont(prompt(), refresh(ctx));
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Number) return m_stage = Stage::Options, cont(prompt());
            ctx.doc.clearSelection();
            return cancelled();
        }
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select two surfaces, then press Enter.");
            if (!take(ctx)) return cont(prompt(), "Select exactly two surfaces.");
            m_stage = Stage::Options;
            return cont(prompt(), refresh(ctx));
        case Stage::Number: {
            if (in.kind == Input::Kind::Enter) return m_stage = Stage::Options, cont(prompt());
            const auto v = m_asking == 0 ? numberIn(in, 1, 1000, true) : numberIn(in, 2, 200, true);
            if (!v) return cont(prompt(), m_asking == 0 ? "The number of surfaces is a whole number from 1." : "The samples are a whole number from 2 to 200.");
            (m_asking == 0 ? m_count : m_samples) = int(*v);
            m_stage = Stage::Options;
            return cont(prompt(), refresh(ctx));
        }
        case Stage::Options:
            if (in.kind == Input::Kind::Text) {
                if (isOption(in.text, "Number")) return m_asking = 0, m_stage = Stage::Number, cont(prompt());
                if (isOption(in.text, "SampleNumber")) return m_asking = 1, m_stage = Stage::Number, cont(prompt());
                if (isOption(in.text, "Matching")) {
                    m_match = m_match == TweenSrfMatch::None ? TweenSrfMatch::Refit
                              : m_match == TweenSrfMatch::Refit ? TweenSrfMatch::SamplePoints
                                                                : TweenSrfMatch::None;
                    return cont(prompt(), refresh(ctx));
                }
                return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            }
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to make the surfaces, or change the options.");
            {
                const std::string why = refresh(ctx);
                if (m_result.surfaces.empty()) return cont(prompt(), why);
                s_tweenCount = m_count, s_tweenSamples = m_samples, s_tweenMatch = m_match;
                const Object* first = ctx.doc.find(m_a);
                const int layer = first ? first->layer : 0;
                std::vector<ObjectId> made;
                for (const auto& srf : m_result.surfaces) {
                    ON_Brep b;
                    {
                    ON_Surface* raw = srf->Duplicate();
                    b.Create(raw);
                }
                    made.push_back(ctx.doc.add(b, layer));
                }
                ctx.doc.setSelection(made);
                return done(std::to_string(made.size()) + (made.size() == 1 ? " surface made." : " surfaces made."));
            }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage != Stage::Options && m_stage != Stage::Number) return pv;
        pv.highlight = true;
        for (const auto& srf : m_result.surfaces) {
            ON_Brep b;
            {
                    ON_Surface* raw = srf->Duplicate();
                    b.Create(raw);
                }
            addWire(pv, &b);
        }
        return pv;
    }

private:
    enum class Stage { Select, Options, Number };
    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Number) {
            p.text = m_asking == 0 ? "Number of surfaces between <" + std::to_string(m_count) + ">"
                                   : "Sample points each way <" + std::to_string(m_samples) + ">";
            return p;
        }
        if (m_stage == Stage::Select) {
            p.text = "Select the start and end surfaces. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces;
        } else {
            p.text = "Press Enter to make the surfaces";
        }
        p.options = {{"Number", std::to_string(m_count)}, {"Matching", matchName(m_match)}};
        if (m_match == TweenSrfMatch::SamplePoints) p.options.push_back({"SampleNumber", std::to_string(m_samples)});
        return p;
    }
    bool take(CommandContext& ctx)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && surfaceOf(o->geometry.get())) ids.push_back(id);
        if (ids.size() != 2) return false;
        m_a = ids[0], m_b = ids[1];
        return true;
    }
    std::string refresh(const CommandContext& ctx)
    {
        m_result = {};
        const Object *a = ctx.doc.find(m_a), *b = ctx.doc.find(m_b);
        const ON_Surface *sa = a ? surfaceOf(a->geometry.get()) : nullptr, *sb = b ? surfaceOf(b->geometry.get()) : nullptr;
        if (!sa || !sb) return "The surfaces are gone.";
        m_result = tweenSurfaces(*sa, *sb, m_count, m_match, m_samples);
        return m_result.why;
    }
    Stage m_stage = Stage::Select;
    int m_asking = 0, m_count = s_tweenCount, m_samples = s_tweenSamples;
    TweenSrfMatch m_match = s_tweenMatch;
    ObjectId m_a = 0, m_b = 0;
    TweenSurfacesResult m_result;
};

// --- SrfPtGrid -------------------------------------------------------------------------------------------------------

int s_gridColumns = 4, s_gridRows = 4;
bool s_gridThrough = true;

class SrfPtGridCommand : public Command {
public:
    const char* name() const override { return "SrfPtGrid"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && isOption(in.text, "Through")) {
            m_through = !m_through;
            return cont(prompt());
        }
        if (m_stage == Stage::Columns || m_stage == Stage::Rows) {
            if (in.kind != Input::Kind::Enter) {
                const auto v = numberIn(in, 2, 200, true);
                if (!v) return cont(prompt(), "The number of points is a whole number from 2 to 200.");
                (m_stage == Stage::Columns ? m_columns : m_rows) = int(*v);
            }
            m_stage = m_stage == Stage::Columns ? Stage::Rows : Stage::Points;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = p;
        m_points.push_back(*p);
        if (int(m_points.size()) < m_columns * m_rows) return cont(prompt());
        std::vector<std::vector<ON_3dPoint>> grid{size_t(m_rows)};
        for (int r = 0; r < m_rows; ++r)
            grid[size_t(r)].assign(m_points.begin() + r * m_columns, m_points.begin() + (r + 1) * m_columns);
        auto srf = surfaceFromGrid(grid, m_through, 3);
        if (!srf) {
            m_points.pop_back();
            return cont(prompt(), "These points do not make a surface (two at one place?); pick the last one again.");
        }
        s_gridColumns = m_columns, s_gridRows = m_rows, s_gridThrough = m_through;
        ON_Brep b;
        ON_Surface* raw = srf.release();
        b.Create(raw);
        const ObjectId id = ctx.doc.add(b);
        ctx.doc.setSelection({id});
        return done(std::string("Surface made ") + (m_through ? "through" : "on") + " the " + std::to_string(m_columns * m_rows) +
                    " points.");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_points.empty()) return pv;
        pv.markers = m_points;
        // The rows given so far, the one being given running to the cursor.
        for (size_t r = 0; r * size_t(m_columns) < m_points.size(); ++r) {
            PreviewPolyline row(m_points.begin() + long(r) * m_columns,
                                m_points.begin() + long(std::min(m_points.size(), (r + 1) * size_t(m_columns))));
            if (row.size() < size_t(m_columns) && cursor.IsValid()) row.push_back(cursor);
            pv.shapes.push_back(row);
        }
        for (int c = 0; c < m_columns; ++c) {
            PreviewPolyline col;
            for (size_t k = size_t(c); k < m_points.size(); k += size_t(m_columns)) col.push_back(m_points[k]);
            if (col.size() > 1) pv.guides.push_back(col);
        }
        return pv;
    }

private:
    enum class Stage { Columns, Rows, Points };
    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Columns) p.text = "Number of points in a row (u) <" + std::to_string(m_columns) + ">";
        else if (m_stage == Stage::Rows) p.text = "Number of rows (v) <" + std::to_string(m_rows) + ">";
        else {
            const int k = int(m_points.size());
            p.text = "Point " + std::to_string(k % m_columns + 1) + " of row " + std::to_string(k / m_columns + 1) + " (" +
                     std::to_string(m_columns) + " x " + std::to_string(m_rows) + ")";
        }
        p.options = {{"Through", yesNo(m_through)}};
        return p;
    }
    Stage m_stage = Stage::Columns;
    int m_columns = s_gridColumns, m_rows = s_gridRows;
    bool m_through = s_gridThrough;
    std::vector<ON_3dPoint> m_points;
};

// --- DevLoft ---------------------------------------------------------------------------------------------------------

class DevLoftCommand : public Command {
public:
    const char* name() const override { return "DevLoft"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            ctx.doc.clearSelection();
            return cancelled();
        }
        if (m_stage == Stage::Confirm) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to make the surface.");
            if (!m_result.brep) return cont(prompt(), m_result.why);
            const Object* first = ctx.doc.find(m_a);
            const ObjectId id = ctx.doc.add(*m_result.brep, first ? first->layer : 0);
            ctx.doc.setSelection({id});
            return done(m_result.deviation < 1e-4 ? std::string("Developable loft made; it unrolls flat.")
                                                : "Developable loft made; it turns by up to " + num(std::round(m_result.deviation * 100) / 100) +
                                                      " degrees along a ruling, so it does not unroll exactly flat.");
        }
        if (in.kind == Input::Kind::Enter) {
            ctx.doc.clearSelection();
            return cancelled();
        }
        const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
        if (!o || !ON_Curve::Cast(o->geometry.get())) return cont(prompt(), "Click a curve.");
        if (m_stage == Stage::First) {
            m_a = in.object;
            ctx.doc.setSelection({m_a});
            m_stage = Stage::Second;
            return cont(prompt());
        }
        if (in.object == m_a) return cont(prompt(), "Pick another curve.");
        m_b = in.object;
        const auto* a = ON_Curve::Cast(ctx.doc.find(m_a)->geometry.get());
        m_result = developableLoft(*a, *ON_Curve::Cast(o->geometry.get()), ctx.doc.absoluteTolerance());
        if (!m_result.brep) return cont(prompt(), m_result.why);
        ctx.doc.setSelection({m_a, m_b});
        m_stage = Stage::Confirm;
        return cont(prompt(), m_result.deviation < 1e-4 ? std::string("Developable: it unrolls flat.")
                                                      : "Not quite developable: it turns by up to " +
                                                            num(std::round(m_result.deviation * 100) / 100) + " degrees along a ruling.");
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage != Stage::Confirm) return pv;
        pv.highlight = true;
        addWire(pv, m_result.brep.get());
        for (const auto& l : m_result.rulings) pv.guides.push_back({l.from, l.to});
        return pv;
    }

private:
    enum class Stage { First, Second, Confirm };
    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Confirm) p.text = "Press Enter to make the surface";
        else {
            p.text = m_stage == Stage::First ? "Select the first curve" : "Select the second curve";
            p.pickCurve = true;
        }
        return p;
    }
    Stage m_stage = Stage::First;
    ObjectId m_a = 0, m_b = 0;
    DevLoftResult m_result;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Patch", dn::PatchCommand())
DN_COMMAND("Drape", dn::DrapeCommand())
DN_COMMAND("Heightfield", dn::HeightfieldCommand(true))
DN_COMMAND("-Heightfield", dn::HeightfieldCommand(false))
DN_COMMAND("TweenSurfaces", dn::TweenSurfacesCommand())
DN_COMMAND("SrfPtGrid", dn::SrfPtGridCommand())
DN_COMMAND("DevLoft", dn::DevLoftCommand())

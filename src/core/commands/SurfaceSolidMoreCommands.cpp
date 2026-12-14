// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Paraboloid, PlanarBoolean, SrfSeam, SplitRefitSurface, SetSurfaceTangent and UnrollSrfUV
// (docs/commands/surface_solid_more.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Command.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceSolidMore.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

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

void addWire(Preview& pv, const ON_Geometry* g)
{
    if (!g) return;
    for (auto& c : wireCurves(*g)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
}

std::optional<ON_3dPoint> pointOf(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face ||
        in.kind == Input::Kind::Edge)
        if (in.point.IsValid()) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

std::optional<double> numberIn(const Input& in, double lo, double hi, bool whole)
{
    if (in.kind != Input::Kind::Text) return std::nullopt;
    const auto v = parseNumber(in.text);
    if (!v || *v < lo || *v > hi || (whole && std::floor(*v) != *v)) return std::nullopt;
    return v;
}

const ON_Brep* oneFace(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && b->m_F.Count() == 1 ? b : nullptr;
}

// The isocurve of a one-face brep's NURBS form at parameter t of `dir` (running the other way), for previews.
std::shared_ptr<const ON_Curve> isoOf(const ON_Brep& b, int dir, double t)
{
    ON_NurbsSurface n;
    if (b.m_F.Count() != 1 || !b.m_F[0].SurfaceOf()->GetNurbForm(n)) return nullptr;
    return std::shared_ptr<const ON_Curve>(n.IsoCurve(1 - dir, t));
}

// --- Paraboloid ------------------------------------------------------------------------------------------------------

bool s_paraVertex = false, s_paraSolid = true;

class ParaboloidCommand : public Command {
public:
    const char* name() const override { return "Paraboloid"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (m_stage == Stage::First && isOption(in.text, "Vertex")) return m_vertex = !m_vertex, cont(prompt());
            if (isOption(in.text, "Solid")) return m_solid = !m_solid, cont(prompt());
            // Vertex first: a typed number is the focal length (along the construction plane's normal) or the depth.
            if (m_vertex && m_stage != Stage::First)
                if (const auto v = numberIn(in, 1e-12, 1e12, false)) {
                    if (m_stage == Stage::Second) {
                        m_second = m_first + *v * ctx.cplane.zaxis;
                        m_stage = Stage::End;
                        return cont(prompt());
                    }
                    ParaboloidShape s = vertexShape();
                    s.depth = *v;
                    return make(ctx, s);
                }
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = p;
        switch (m_stage) {
        case Stage::First:
            m_first = *p;
            m_stage = Stage::Second;
            return cont(prompt());
        case Stage::Second:
            if (p->DistanceTo(m_first) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick a point away from the first.");
            m_second = *p;
            m_stage = Stage::End;
            return cont(prompt());
        case Stage::End: {
            ParaboloidShape s;
            if (!shapeTo(*p, s)) return cont(prompt(), m_vertex ? "Pick a point above the vertex." : "Pick a point off the axis, for the rim.");
            return make(ctx, s);
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == Stage::First || !cursor.IsValid()) return pv;
        pv.markers = {m_first};
        if (m_stage == Stage::Second) {
            pv.guides = {{m_first, cursor}};
            return pv;
        }
        pv.markers.push_back(m_second);
        ParaboloidShape s;
        if (!shapeTo(cursor, s)) return pv;
        std::string why;
        auto b = paraboloidBrep(s, false, ctx.doc.absoluteTolerance(), why);
        addWire(pv, b.get());
        pv.readout = "r " + lengthText(ctx.doc, s.radius()) + ", depth " + lengthText(ctx.doc, s.depth);
        return pv;
    }

private:
    enum class Stage { First, Second, End };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::First:
            p.text = m_vertex ? "Vertex of the paraboloid" : "Focus of the paraboloid";
            p.options = {{"Vertex", yesNo(m_vertex)}, {"Solid", yesNo(m_solid)}};
            return p;
        case Stage::Second:
            p.text = m_vertex ? "Focus (or type the focal length)" : "Direction it opens";
            p.orthoFrom = m_first;
            p.options = {{"Solid", yesNo(m_solid)}};
            return p;
        case Stage::End:
            p.text = m_vertex ? "Depth of the end (or type it)" : "A point on the rim of the end";
            if (m_vertex) p.constrainTo = ON_Line(m_first, m_second);
            p.options = {{"Solid", yesNo(m_solid)}};
            return p;
        }
        return p;
    }
    ParaboloidShape vertexShape() const
    {
        ParaboloidShape s;
        s.vertex = m_first;
        s.axis = m_second - m_first;
        s.focal = s.axis.Length();
        s.axis.Unitize();
        return s;
    }
    bool shapeTo(const ON_3dPoint& p, ParaboloidShape& s) const
    {
        if (!m_vertex) return paraboloidFromFocus(m_first, m_second - m_first, p, s);
        s = vertexShape();
        s.depth = (p - m_first) * s.axis;
        return s.depth > 0 && s.focal > 0;
    }
    Step make(CommandContext& ctx, const ParaboloidShape& s)
    {
        std::string why;
        auto b = paraboloidBrep(s, m_solid, ctx.doc.absoluteTolerance(), why);
        if (!b) return cont(prompt(), why);
        s_paraVertex = m_vertex, s_paraSolid = m_solid;
        const ObjectId id = ctx.doc.add(*b);
        ctx.doc.setSelection({id});
        return done("Paraboloid made: focal length " + lengthText(ctx.doc, s.focal, 4) + ", rim radius " +
                    lengthText(ctx.doc, s.radius(), 4) + ", depth " + lengthText(ctx.doc, s.depth, 4) +
                    (b->IsSolid() ? " (closed solid)." : " (open)."));
    }
    Stage m_stage = Stage::First;
    bool m_vertex = s_paraVertex, m_solid = s_paraSolid;
    ON_3dPoint m_first, m_second;
};

// --- PlanarBoolean ---------------------------------------------------------------------------------------------------

PlanarOp s_planarOp = PlanarOp::Union;
bool s_planarDelete = true;
const char* opName(PlanarOp o)
{
    return o == PlanarOp::Union ? "Union" : o == PlanarOp::Intersection ? "Intersection" : "Difference";
}

class PlanarBooleanCommand : public Command {
public:
    const char* name() const override { return "PlanarBoolean"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        for (const auto& [id, batch] : ctx.doc.selectionOrder()) take(ctx, id);
        if (m_ids.size() >= 2) m_stage = Stage::Options;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            ctx.doc.clearSelection();
            return cancelled();
        }
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Union")) return m_op = PlanarOp::Union, cont(prompt());
            if (isOption(in.text, "Intersection")) return m_op = PlanarOp::Intersection, cont(prompt());
            if (isOption(in.text, "Difference")) return m_op = PlanarOp::Difference, cont(prompt());
            if (isOption(in.text, "DeleteInput")) return m_delete = !m_delete, cont(prompt());
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == Stage::Select) {
            m_ids.clear(), m_regions.clear();
            for (const auto& [id, batch] : ctx.doc.selectionOrder()) take(ctx, id);
            if (m_ids.size() < 2) {
                ctx.doc.clearSelection();
                return cancelled("Select at least two flat surfaces or closed planar curves in one plane.");
            }
            m_stage = Stage::Options;
            return cont(prompt());
        }
        const double tol = ctx.doc.absoluteTolerance();
        PlanarBooleanResult r = planarBoolean(m_regions, m_op, ctx.cplane.zaxis, tol);
        if (r.breps.empty()) {
            ctx.doc.clearSelection();
            return cancelled(r.why);
        }
        s_planarOp = m_op, s_planarDelete = m_delete;
        int layer = -1;
        if (const Object* o = ctx.doc.find(m_ids.front())) layer = o->layer;
        std::vector<ObjectId> made;
        for (const auto& b : r.breps) made.push_back(ctx.doc.add(*b, layer));
        if (m_delete)
            for (ObjectId id : m_ids) ctx.doc.remove(id);
        ctx.doc.setSelection(made);
        return done(std::string("PlanarBoolean ") + opName(m_op) + ": " + std::to_string(made.size()) +
                    (made.size() == 1 ? " surface" : " surfaces") + ", area " + num(r.area) + ".");
    }

private:
    enum class Stage { Select, Options };
    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Select flat surfaces or closed planar curves in one plane (the first is what Difference cuts from). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectCurves;
        } else {
            p.text = std::string("Press Enter for the ") + opName(m_op);
        }
        p.options = {{"Operation", opName(m_op)}, {"Union", {}}, {"Intersection", {}}, {"Difference", {}},
                     {"DeleteInput", yesNo(m_delete)}};
        return p;
    }
    void take(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        if (!o || std::find(m_ids.begin(), m_ids.end(), id) != m_ids.end()) return;
        FlatRegion reg;
        if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
            if (!flatRegionOfBrep(*b, reg)) return;
        } else if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
            if (!c->IsClosed() || !c->IsPlanar(nullptr, ctx.doc.absoluteTolerance())) return;
            reg.loops.push_back(std::shared_ptr<const ON_Curve>(o->geometry, c));
        } else {
            return;
        }
        m_ids.push_back(id);
        m_regions.push_back(std::move(reg));
    }
    Stage m_stage = Stage::Select;
    PlanarOp m_op = s_planarOp;
    bool m_delete = s_planarDelete;
    std::vector<ObjectId> m_ids;
    std::vector<FlatRegion> m_regions;
};

// --- picking one surface, shared ---------------------------------------------------------------------------------

class OneSurfaceCommand : public Command {
protected:
    // Takes the single selected surface if there is one.
    std::optional<Step> takeSelected(CommandContext& ctx)
    {
        const auto sel = ctx.doc.selected();
        if (sel.size() != 1 || !oneFace(ctx, sel[0])) return std::nullopt;
        return takeSurface(ctx, sel[0], ON_3dPoint::UnsetPoint);
    }
    // Input while asking for the surface; nullopt when the input was not a pick.
    std::optional<Step> pickInput(CommandContext& ctx, const Input& in)
    {
        if (in.kind != Input::Kind::Face) return std::nullopt;
        if (!oneFace(ctx, in.object)) return cont(surfacePrompt(), "Select a single surface (not a polysurface).");
        return takeSurface(ctx, in.object, in.point);
    }
    Prompt surfacePrompt() const
    {
        Prompt p;
        p.text = surfaceText();
        p.pickFaces = true;
        return p;
    }
    virtual std::string surfaceText() const = 0;
    virtual Step takeSurface(CommandContext& ctx, ObjectId id, const ON_3dPoint& at) = 0;
    ObjectId m_object = 0;
};

// --- SrfSeam ---------------------------------------------------------------------------------------------------------

class SrfSeamCommand : public OneSurfaceCommand {
public:
    const char* name() const override { return "SrfSeam"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (auto s = takeSelected(ctx)) return *s;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_object) {
            if (auto s = pickInput(ctx, in)) return *s;
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt());
        }
        const ON_Brep* b = oneFace(ctx, m_object);
        if (!b) return cancelled();
        if (in.kind == Input::Kind::Text && m_closed == 2 && isOption(in.text, "Direction")) {
            m_dir = 1 - m_dir;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_at) return cancelled();
            std::string why;
            auto out = moveSurfaceSeam(*b, m_dir, *m_at, why);
            if (!out) return cont(prompt(), why);
            ctx.doc.replace(m_object, *out);
            ctx.doc.setSelection({m_object});
            return done("Seam moved; the surface's shape is unchanged.");
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        m_at = *p;
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        const ON_Brep* b = m_object ? oneFace(ctx, m_object) : nullptr;
        if (!b) return pv;
        PreviewMarks old;
        old.color = ON_Color(150, 150, 150);
        old.width = 2;
        if (auto c = seamCurve(*b, m_dir)) old.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
        pv.marks.push_back(old);
        const ON_3dPoint at = cursor.IsValid() ? cursor : (m_at ? *m_at : ON_3dPoint::UnsetPoint);
        double u = 0, v = 0;
        if (at.IsValid() && nurbsParamsAt(*b, at, u, v)) {
            PreviewMarks seam;
            seam.color = ON_Color(30, 110, 230);
            if (auto c = isoOf(*b, m_dir, m_dir == 0 ? u : v)) seam.curves.push_back(c);
            pv.marks.push_back(seam);
        }
        return pv;
    }

private:
    std::string surfaceText() const override { return "Select a closed surface to move its seam"; }
    Step takeSurface(CommandContext& ctx, ObjectId id, const ON_3dPoint&) override
    {
        const ON_Brep* b = oneFace(ctx, id);
        const int closed = b ? closedDirection(*b) : -1;
        if (closed < 0) return cont(prompt(), "That surface is not closed: SrfSeam takes a closed surface (a cylinder, a revolved surface).");
        if (!b->FaceIsSurface(0)) return cont(prompt(), "That surface is trimmed: SrfSeam takes an untrimmed closed surface.");
        ctx.doc.clearSelection();
        m_object = id;
        m_closed = closed;
        m_dir = closed == 1 ? 1 : 0;
        return cont(prompt());
    }
    Prompt prompt() const
    {
        if (!m_object) return surfacePrompt();
        Prompt p;
        p.text = m_at ? "Click to move the seam again, or press Enter to keep it there" : "Click where the seam should be";
        p.hoverFace = std::make_pair(std::uint64_t(m_object), 0);
        if (m_closed == 2) p.options = {{"Direction", m_dir ? "V" : "U"}};
        return p;
    }
    int m_closed = -1, m_dir = 0;
    std::optional<ON_3dPoint> m_at;
};

// --- SplitRefitSurface -----------------------------------------------------------------------------------------------

SplitRefitOptions s_refit;
const char* const kContinuity[3] = {"G0", "G1", "G2"};

class SplitRefitSurfaceCommand : public OneSurfaceCommand {
public:
    const char* name() const override { return "SplitRefitSurface"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (auto s = takeSelected(ctx)) return *s;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_asking >= 0) return m_asking = -1, cont(prompt());
            return cancelled();
        }
        if (!m_object) {
            if (auto s = pickInput(ctx, in)) return *s;
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt());
        }
        const ON_Brep* b = oneFace(ctx, m_object);
        if (!b) return cancelled();
        if (m_asking >= 0) {
            if (in.kind == Input::Kind::Enter) return m_asking = -1, cont(prompt());
            const auto v = m_asking == 0 ? numberIn(in, 2, 200, true) : numberIn(in, 1, 11, true);
            if (!v) return cont(prompt(), m_asking == 0 ? "The point count is a whole number from 2 to 200." : "The degree is a whole number from 1 to 11.");
            (m_asking == 0 ? m_o.pointCount : m_o.degree) = int(*v);
            m_asking = -1;
            return cont(prompt(), refresh(ctx));
        }
        if (in.kind == Input::Kind::Text) {
            if (m_params.empty() && isOption(in.text, "Direction")) return m_o.dir = 1 - m_o.dir, cont(prompt());
            if (isOption(in.text, "PointCount")) return m_asking = 0, cont(prompt());
            if (isOption(in.text, "Degree")) return m_asking = 1, cont(prompt());
            if (isOption(in.text, "Continuity")) return m_o.continuity = (m_o.continuity + 1) % 3, cont(prompt(), refresh(ctx));
            for (int k = 0; k < 3; ++k)
                if (isOption(in.text, kContinuity[k]) && in.text.size() == 2) return m_o.continuity = k, cont(prompt(), refresh(ctx));
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_params.size() < 2) return cancelled();
            const std::string why = refresh(ctx);
            if (!m_result.brep) return cont(prompt(), why);
            s_refit = m_o;
            ctx.doc.replace(m_object, *m_result.brep);
            ctx.doc.setSelection({m_object});
            return done("Section rebuilt (" + std::to_string(m_result.cvU) + " x " + std::to_string(m_result.cvV) +
                        " control points), within " + lengthText(ctx.doc, m_result.deviation, 4) + " of the old one; " +
                        kContinuity[m_o.continuity] + " with the sides.");
        }
        if (m_params.size() >= 2) return cont(prompt(), "Press Enter to rebuild the section, or change the options.");
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        double u = 0, v = 0;
        if (!nurbsParamsAt(*b, *p, u, v)) return cont(prompt());
        const double t = m_o.dir == 0 ? u : v;
        if (!m_params.empty()) {
            ON_NurbsSurface n;
            b->m_F[0].SurfaceOf()->GetNurbForm(n);
            if (std::abs(t - m_params[0]) <= 1e-6 * n.Domain(m_o.dir).Length())
                return cont(prompt(), "That is the isocurve where the section starts (a snap may have moved the click): click another place.");
        }
        m_params.push_back(t);
        if (m_params.size() == 2) return cont(prompt(), refresh(ctx));
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        const ON_Brep* b = m_object ? oneFace(ctx, m_object) : nullptr;
        if (!b) return pv;
        PreviewMarks iso;
        iso.color = ON_Color(30, 110, 230);
        for (double t : m_params)
            if (auto c = isoOf(*b, m_o.dir, t)) iso.curves.push_back(c);
        double u = 0, v = 0;
        if (m_params.size() < 2 && cursor.IsValid() && nurbsParamsAt(*b, cursor, u, v))
            if (auto c = isoOf(*b, m_o.dir, m_o.dir == 0 ? u : v)) iso.curves.push_back(c);
        pv.marks.push_back(iso);
        if (m_result.brep) {
            pv.highlight = true;
            addWire(pv, m_result.brep.get());
        }
        return pv;
    }

private:
    std::string surfaceText() const override { return "Select a surface to rebuild a section of"; }
    Step takeSurface(CommandContext& ctx, ObjectId id, const ON_3dPoint&) override
    {
        const ON_Brep* b = oneFace(ctx, id);
        if (!b || !b->FaceIsSurface(0)) return cont(prompt(), "That surface is trimmed: SplitRefitSurface takes an untrimmed surface.");
        ctx.doc.clearSelection();
        m_object = id;
        return cont(prompt());
    }
    Prompt prompt() const
    {
        if (!m_object) return surfacePrompt();
        Prompt p;
        if (m_asking >= 0) {
            p.text = m_asking == 0 ? "Points across the section <" + std::to_string(m_o.pointCount) + ">"
                                   : "Degree of the section <" + std::to_string(m_o.degree) + ">";
            return p;
        }
        if (m_params.size() < 2) {
            p.text = m_params.empty() ? "Click where the section starts" : "Click where the section ends";
            p.hoverFace = std::make_pair(std::uint64_t(m_object), 0);
            if (m_params.empty()) p.options = {{"Direction", m_o.dir ? "V" : "U"}};
            return p;
        }
        p.text = "Press Enter to rebuild the section";
        p.options = {{"PointCount", std::to_string(m_o.pointCount)},
                     {"Degree", std::to_string(m_o.degree)},
                     {"Continuity", kContinuity[m_o.continuity]}};
        return p;
    }
    std::string refresh(const CommandContext& ctx)
    {
        m_result = {};
        if (m_params.size() < 2) return {};
        const ON_Brep* b = oneFace(ctx, m_object);
        if (!b) return {};
        m_result = splitRefitSurface(*b, m_params[0], m_params[1], m_o, ctx.doc.absoluteTolerance());
        if (!m_result.brep) return m_result.why;
        return "The rebuilt section is within " + lengthText(ctx.doc, m_result.deviation, 4) + " of the old one.";
    }
    SplitRefitOptions m_o = s_refit;
    int m_asking = -1;
    std::vector<double> m_params;
    SplitRefitResult m_result;
};

// --- SetSurfaceTangent -----------------------------------------------------------------------------------------------

class SetSurfaceTangentCommand : public Command {
public:
    const char* name() const override { return "SetSurfaceTangent"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_object) {
            if (in.kind != Input::Kind::Edge) return cont(prompt());
            const ON_Brep* b = oneFace(ctx, in.object);
            SurfaceSide side;
            if (!b || !edgeSide(*b, in.part, side))
                return cont(prompt(), "Pick an untrimmed edge of a single surface.");
            m_object = in.object, m_side = side;
            return cont(prompt());
        }
        const ON_Brep* b = oneFace(ctx, m_object);
        if (!b) return cancelled();
        if (!m_base) {
            if (const auto a = numberIn(in, -179.999, 179.999, false)) return apply(ctx, *b, tangentTurned(*b, m_side, *a * ON_PI / 180));
            const auto p = pointOf(ctx, in);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            m_base = *p;
            ctx.lastPoint = p;
            return cont(prompt());
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (p->DistanceTo(*m_base) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick a point away from the base.");
        return apply(ctx, *b, *p - *m_base);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        const ON_Brep* b = m_object ? oneFace(ctx, m_object) : nullptr;
        if (!b) return pv;
        const ON_BrepEdge* e = nullptr;
        for (int i = 0; i < b->m_E.Count(); ++i) {
            SurfaceSide s;
            if (edgeSide(*b, i, s) && s.dir == m_side.dir && s.end == m_side.end) e = &b->m_E[i];
        }
        const ON_3dVector now = outwardTangent(*b, m_side);
        if (e)
            for (int k = 0; k <= 4; ++k) pv.arrows.push_back({e->PointAt(e->Domain().ParameterAt(k / 4.0)), now, 1});
        if (m_base && cursor.IsValid() && cursor.DistanceTo(*m_base) > 0) {
            pv.markers = {*m_base};
            pv.guides = {{*m_base, cursor}};
            auto r = setSurfaceTangent(*b, m_side, cursor - *m_base, ctx.doc.absoluteTolerance());
            if (r.brep) {
                pv.highlight = true;
                addWire(pv, r.brep.get());
            }
            ON_3dVector d = cursor - *m_base;
            d.Unitize();
            if (e)
                for (int k = 0; k <= 4; ++k) pv.arrows.push_back({e->PointAt(e->Domain().ParameterAt(k / 4.0)), d, 1.3f});
            pv.readout = num(std::round(std::acos(std::clamp(d * now, -1.0, 1.0)) * 180 / ON_PI * 100) / 100) + "°";
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_object) {
            p.text = "Select an untrimmed edge of a surface";
            p.pickEdges = true;
        } else if (!m_base) {
            p.text = "Base of the new tangent direction (or type an angle to turn the tangent by, towards the normal)";
        } else {
            p.text = "Direction the surface leaves the edge";
            p.orthoFrom = *m_base;
        }
        return p;
    }
    Step apply(CommandContext& ctx, const ON_Brep& b, const ON_3dVector& d)
    {
        const ON_3dVector before = outwardTangent(b, m_side);
        TangentResult r = setSurfaceTangent(b, m_side, d, ctx.doc.absoluteTolerance());
        if (!r.brep) return cont(prompt(), r.why);
        ctx.doc.replace(m_object, *r.brep);
        ctx.doc.setSelection({m_object});
        const ON_3dVector after = outwardTangent(*r.brep, m_side);
        const double turned = std::acos(std::clamp(before * after, -1.0, 1.0)) * 180 / ON_PI;
        return done("Tangent along the edge set (turned " + num(std::round(turned * 100) / 100) + "°)" +
                    (r.raised ? "; the surface's degree across the edge was raised to 3 so its far side stays." : "."));
    }
    ObjectId m_object = 0;
    SurfaceSide m_side;
    std::optional<ON_3dPoint> m_base;
};

// --- UnrollSrfUV -----------------------------------------------------------------------------------------------------

bool s_unrollLabels = false;

class UnrollSrfUVCommand : public OneSurfaceCommand {
public:
    const char* name() const override { return "UnrollSrfUV"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (auto s = takeSelected(ctx)) return *s;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            ctx.doc.clearSelection();
            return cancelled();
        }
        if (in.kind == Input::Kind::Text && isOption(in.text, "Labels")) return m_labels = !m_labels, cont(prompt());
        if (!m_object) {
            if (auto s = pickInput(ctx, in)) return *s;
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        const Object* o = ctx.doc.find(m_object);
        const ON_Brep* b = oneFace(ctx, m_object);
        if (!b || !o) return cancelled();
        const double tol = ctx.doc.absoluteTolerance();
        double lu = 0, lv = 0;
        averageIsoLengths(*b->m_F[0].SurfaceOf(), lu, lv);
        const ON_BoundingBox box = b->BoundingBox();
        const double gap = 0.1 * std::max(lu, lv);
        const ON_3dPoint corner(box.m_max.x + gap, box.m_min.y, 0);
        UnrollUVResult r = unrollSurfaceUV(*b, corner, tol);
        if (!r.brep) {
            ctx.doc.clearSelection();
            return cancelled(r.why);
        }
        s_unrollLabels = m_labels;
        std::vector<ObjectId> made{ctx.doc.add(*r.brep, o->layer)};
        int carried = 0, skipped = 0;
        const ON_Surface& s = *b->m_F[0].SurfaceOf();
        for (ObjectId id : ctx.doc.selected()) {
            if (id == m_object) continue;
            const Object* c = ctx.doc.find(id);
            if (!c) continue;
            const ON_Geometry* g = c->geometry.get();
            double u = r.du.Mid(), v = r.dv.Mid();
            if (const auto* crv = ON_Curve::Cast(g)) {
                if (auto flat = unrolledCurve(r, s, *crv, tol)) {
                    made.push_back(ctx.doc.add(*flat, c->layer));
                    ++carried;
                } else {
                    ++skipped;
                }
            } else if (const auto* pt = ON_Point::Cast(g)) {
                nearestOnSurface(s, pt->point, u, v);
                made.push_back(ctx.doc.add(ON_Point(unrolledPoint(r, u, v)), c->layer));
                ++carried;
            } else if (const auto* dot = ON_TextDot::Cast(g)) {
                nearestOnSurface(s, dot->CenterPoint(), u, v);
                ON_TextDot d(*dot);
                d.SetCenterPoint(unrolledPoint(r, u, v));
                made.push_back(ctx.doc.add(d, c->layer));
                ++carried;
            }
        }
        if (m_labels) {
            // Which way u and v run on the flat surface.
            ON_TextDot du;
            du.SetPrimaryText(L"U");
            du.SetCenterPoint(corner + ON_3dVector(0.5 * r.lengthU, 0, 0));
            ON_TextDot dv;
            dv.SetPrimaryText(L"V");
            dv.SetCenterPoint(corner + ON_3dVector(0, 0.5 * r.lengthV, 0));
            made.push_back(ctx.doc.add(du, o->layer));
            made.push_back(ctx.doc.add(dv, o->layer));
        }
        ctx.doc.setSelection(made);
        std::string msg = "Unrolled by u and v: " + lengthText(ctx.doc, r.lengthU, 4) + " x " + lengthText(ctx.doc, r.lengthV, 4) +
                          " (the isocurves' average lengths).";
        if (carried) msg += " " + std::to_string(carried) + " object" + (carried == 1 ? "" : "s") + " carried along.";
        if (skipped) msg += " " + std::to_string(skipped) + " curve" + (skipped == 1 ? " is" : "s are") + " not on the surface and were left.";
        return done(msg);
    }

private:
    std::string surfaceText() const override { return "Select a surface to unroll by u and v"; }
    Step takeSurface(CommandContext& ctx, ObjectId id, const ON_3dPoint&) override
    {
        ctx.doc.clearSelection();
        m_object = id;
        return cont(prompt());
    }
    Prompt prompt() const
    {
        if (!m_object) {
            Prompt p = surfacePrompt();
            p.options = {{"Labels", yesNo(m_labels)}};
            return p;
        }
        Prompt p;
        p.text = "Select curves, points and dots on the surface to unroll with it. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectCurves | SelectPoints | SelectAnnotations;
        p.options = {{"Labels", yesNo(m_labels)}};
        return p;
    }
    bool m_labels = s_unrollLabels;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Paraboloid", dn::ParaboloidCommand())
DN_COMMAND("PlanarBoolean", dn::PlanarBooleanCommand())
DN_COMMAND("SrfSeam", dn::SrfSeamCommand())
DN_COMMAND("SplitRefitSurface", dn::SplitRefitSurfaceCommand())
DN_COMMAND("SetSurfaceTangent", dn::SetSurfaceTangentCommand())
DN_COMMAND("UnrollSrfUV", dn::UnrollSrfUVCommand())

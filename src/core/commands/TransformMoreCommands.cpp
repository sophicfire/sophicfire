// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TransformMoreCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>

#include "core/Command.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/SurfaceTools.h"
#include "core/OrientOnSrf.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/TransformMore.h"
#include "core/commands/AxisNudgeCommands.h"
#include "core/commands/DeformCommand.h"
#include "core/commands/TransformCommand.h"

namespace dn {

UVNLive& uvnLive()
{
    static UVNLive s;
    return s;
}

std::function<void(bool)>& onMoveUVNWindow()
{
    static std::function<void(bool)> f;
    return f;
}

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// Up to three numbers separated by commas or spaces ("0,0,2", "2 1 0.5"); empty if anything else is there.
std::vector<double> numbers(const std::string& text)
{
    std::string t = text;
    std::replace(t.begin(), t.end(), ',', ' ');
    std::istringstream in(t);
    std::vector<double> out;
    std::string word;
    while (in >> word) {
        auto n = parseNumber(word);
        if (!n) return {};
        out.push_back(*n);
    }
    return out;
}

// One undo step closed and the next one opened (a command that makes several changes, each undone on its own).
void nextStep(CommandContext& ctx, const char* name)
{
    if (ctx.doc.recording()) {
        ctx.doc.endUndo();
        ctx.doc.beginUndo(name);
    }
}

std::string pointsText(int n) { return std::to_string(n) + (n == 1 ? " control point" : " control points"); }

// The objects' wireframes after `xf`, for a preview.
void addMoved(const Document& doc, const std::vector<ObjectId>& ids, const ON_Xform& xf, Preview& pv)
{
    for (ObjectId id : ids)
        if (auto g = transformedTarget(doc, id, xf))
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
}

void addDeformed(const Document& doc, const std::vector<ObjectId>& ids, const Morph& m, Preview& pv)
{
    for (ObjectId id : ids) {
        Deformed d = deformTarget(doc, id, m, 0);
        if (d.geometry)
            for (auto& piece : wireframe(*d.geometry)) pv.shapes.push_back(std::move(piece));
    }
}

// ---------------------------------------------------------------- MoveUVN

class MoveUVNCommand : public Command {
public:
    ~MoveUVNCommand() override
    {
        if (m_windowOpen && onMoveUVNWindow()) onMoveUVNWindow()(false);
        uvnLive().u = uvnLive().v = uvnLive().n = 0;
    }
    const char* name() const override { return "MoveUVN"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        uvnLive().u = uvnLive().v = uvnLive().n = 0;
        const std::string a = lower(args);
        if (a == "off") return done("MoveUVN window closed.");
        const auto values = numbers(args);
        if (!args.empty() && values.size() == 3) {
            if (!ctx.doc.hasSelectedPoints()) return done("Select control points first.");
            return done(move(ctx, values[0], values[1], values[2]));
        }
        if (!ctx.doc.hasSelectedPoints()) {
            m_stage = Stage::Select;
            return cont(prompt());
        }
        return begin();
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_stage == Stage::Select) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            if (!ctx.doc.hasSelectedPoints()) return cancelled();
            return begin();
        }
        if (m_stage == Stage::Value) {
            m_stage = Stage::Move;
            if (in.kind == Input::Kind::Text)
                if (auto v = parseNumber(in.text)) return moveAlong(ctx, m_axis, *v);
            return cont(prompt());
        }
        // Stage::Move
        if (in.kind == Input::Kind::Enter) return done(m_moves ? "MoveUVN: " + std::to_string(m_moves) + " moves." : std::string());
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string t = lower(in.text);
        // The window: "apply u,v,n" once a slider is let go.
        if (t.rfind("apply", 0) == 0) {
            const auto v = numbers(in.text.substr(5));
            if (v.size() != 3) return cont(prompt());
            return applied(ctx, v[0], v[1], v[2]);
        }
        // "N=2", or "N" and then the number.
        if (!t.empty() && (t[0] == 'u' || t[0] == 'v' || t[0] == 'n') && (t.size() == 1 || t[1] == '=')) {
            const int axis = t[0] == 'u' ? 0 : t[0] == 'v' ? 1 : 2;
            if (t.size() == 1) {
                m_axis = axis;
                m_stage = Stage::Value;
                return cont(prompt());
            }
            if (auto v = parseNumber(t.substr(2))) return moveAlong(ctx, axis, *v);
            return cont(prompt(), "Type U=, V= or N= and a distance.");
        }
        if (t == "step") {
            m_axis = 3;
            m_stage = Stage::Value;
            return cont(prompt());
        }
        const auto v = numbers(in.text);
        if (v.size() == 3) return applied(ctx, v[0], v[1], v[2]);
        return cont(prompt(), "Type U=, V= or N= and a distance, or three numbers.");
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage == Stage::Select) return pv;
        const UVNLive live = uvnLive();
        const double len = live.step > 0 ? live.step : 1;
        PreviewMarks mu, mv, mn;
        mu.color = ON_Color(220, 50, 50);
        mv.color = ON_Color(40, 170, 60);
        mn.color = ON_Color(30, 110, 230);
        mu.width = mv.width = mn.width = 2.4f;
        for (const auto& [id, indices] : ctx.doc.selectedPoints()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            for (int i : indices) {
                UVNFrame f;
                if (!uvnFrame(*o->geometry, i, ctx.cplane, f)) continue;
                const ON_3dPoint p = controlPoints(*o->geometry)[size_t(i)];
                mu.curves.push_back(std::make_shared<ON_LineCurve>(p, p + len * f.u));
                mv.curves.push_back(std::make_shared<ON_LineCurve>(p, p + len * f.v));
                mn.curves.push_back(std::make_shared<ON_LineCurve>(p, p + len * f.n));
            }
            if (live.u != 0 || live.v != 0 || live.n != 0)
                if (auto g = movedUVN(*o->geometry, indices, live.u, live.v, live.n, ctx.cplane))
                    for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        }
        pv.marks = {mu, mv, mn};
        pv.highlight = true;
        if (live.u != 0 || live.v != 0 || live.n != 0)
            pv.readout = "U " + number(live.u) + "  V " + number(live.v) + "  N " + number(live.n);
        return pv;
    }

private:
    enum class Stage { Select, Move, Value };
    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Select control points to move along U, V, N. Press Enter when done";
            p.selectObjects = true;
            p.pickPoints = true;
            p.selectKinds = SelectControlPoints;
            return p;
        }
        if (m_stage == Stage::Value) {
            const char* names[] = {"U", "V", "N", "Step"};
            p.text = m_axis == 3 ? "Slider step <" + number(uvnLive().step) + ">"
                                 : std::string("Distance along ") + names[m_axis];
            return p;
        }
        p.text = "Move along U, V, N (the MoveUVN window's sliders, or type a distance). Press Enter when done";
        p.options = {{"U", "0"}, {"V", "0"}, {"N", "0"}, {"Step", number(uvnLive().step)}};
        return p;
    }

    Step begin()
    {
        m_stage = Stage::Move;
        if (!m_windowOpen && onMoveUVNWindow()) {
            m_windowOpen = true;
            onMoveUVNWindow()(true);
        }
        return cont(prompt());
    }

    std::string move(CommandContext& ctx, double du, double dv, double dn)
    {
        int moved = 0;
        const std::string problem = applyUVN(ctx.doc, du, dv, dn, ctx.cplane, moved);
        if (!moved) return problem.empty() ? std::string("Nothing moved.") : problem;
        ++m_moves;
        std::string msg = "Moved " + pointsText(moved) + " U " + number(du) + ", V " + number(dv) + ", N " + number(dn) + ".";
        if (!problem.empty()) msg += " " + problem;
        return msg;
    }

    // One move while the command runs: its own undo step.
    Step applied(CommandContext& ctx, double du, double dv, double dn)
    {
        uvnLive().u = uvnLive().v = uvnLive().n = 0;
        if (du == 0 && dv == 0 && dn == 0) return cont(prompt());
        const std::string msg = move(ctx, du, dv, dn);
        nextStep(ctx, name());
        return cont(prompt(), msg);
    }

    Step moveAlong(CommandContext& ctx, int axis, double d)
    {
        if (axis == 3) {
            if (d > 0) uvnLive().step = d;
            return cont(prompt());
        }
        return applied(ctx, axis == 0 ? d : 0, axis == 1 ? d : 0, axis == 2 ? d : 0);
    }

    Stage m_stage = Stage::Move;
    int m_axis = 2;
    int m_moves = 0;
    bool m_windowOpen = false;
};

// ---------------------------------------------------------------- NudgeUVN

class NudgeUVNCommand : public Command {
public:
    const char* name() const override { return "NudgeUVN"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.doc.hasSelectedPoints()) return done("Select control points first.");
        if (!args.empty()) return nudge(ctx, args);
        Prompt p;
        p.text = "Nudge the control points (step " + number(nudgeSteps().distance) + ")";
        p.options = {{"U+", ""}, {"U-", ""}, {"V+", ""}, {"V-", ""}, {"N+", ""}, {"N-", ""}};
        m_prompt = p;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) return nudge(ctx, in.text);
        return cont(m_prompt);
    }

private:
    Step nudge(CommandContext& ctx, const std::string& dir)
    {
        const std::string d = lower(dir);
        if (d.size() != 2 || (d[0] != 'u' && d[0] != 'v' && d[0] != 'n') || (d[1] != '+' && d[1] != '-'))
            return m_prompt.text.empty() ? done("NudgeUVN takes U+, U-, V+, V-, N+ or N-.") : cont(m_prompt, "Choose U+, U-, V+, V-, N+ or N-.");
        const double s = d[1] == '+' ? nudgeSteps().distance : -nudgeSteps().distance;
        int moved = 0;
        const std::string problem =
            applyUVN(ctx.doc, d[0] == 'u' ? s : 0, d[0] == 'v' ? s : 0, d[0] == 'n' ? s : 0, ctx.cplane, moved);
        if (!moved) return done(problem.empty() ? "Nothing moved." : problem);
        std::string msg = "Nudged " + pointsText(moved) + " " + lengthText(ctx.doc, std::abs(s)) + " along " +
                          char(std::toupper(static_cast<unsigned char>(d[0]))) + d[1] + ".";
        if (!problem.empty()) msg += " " + problem;
        return done(msg);
    }
    Prompt m_prompt;
};

// ---------------------------------------------------------------- OrientCrvToEdge

class OrientCrvToEdgeCommand : public Command {
public:
    const char* name() const override { return "OrientCrvToEdge"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (takeSelection(ctx)) return cont(prompt());
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Enter) {
                if (!takeSelection(ctx)) return cancelled();
                return cont(prompt());
            }
            return cont(prompt());
        case Stage::Edge: {
            if (in.kind != Input::Kind::Edge || !setEdge(ctx, in.object, in.part))
                return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt(), "Click a surface edge (or a curve).");
            m_stage = Stage::Place;
            return cont(prompt());
        }
        case Stage::Place: {
            if (in.kind == Input::Kind::Enter) {
                if (m_placed.empty()) return cancelled();
                ctx.doc.setSelection(m_placed);
                return done(std::to_string(m_placed.size()) + (m_placed.size() == 1 ? " placement." : " placements."));
            }
            if (in.kind == Input::Kind::Text) {
                if (lower(in.text) == "copy") return m_copy = !m_copy, cont(prompt());
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return place(ctx, *p);
                return cont(prompt());
            }
            if (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) return place(ctx, in.point);
            return cont(prompt());
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Place || !cursor.IsValid() || !m_edge) return pv;
        const auto xf = placing(ctx, cursor);
        if (!xf) return pv;
        addMoved(ctx.doc, m_objects, *xf, pv);
        pv.highlight = true;
        pv.quiet = m_copy ? std::vector<ObjectId>{} : m_objects;
        const double t = closestParameter(*m_edge, cursor);
        pv.markers.push_back(m_edge->PointAt(t));
        return pv;
    }

private:
    enum class Stage { Select, Edge, Place };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select curves to orient to an edge. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            break;
        case Stage::Edge:
            p.text = "Surface edge to set the curves across";
            p.curveUnderCursor = true;
            p.notUnderCursor = m_objects;
            break;
        case Stage::Place:
            p.text = m_placed.empty() ? "Point on the edge" : "Point on the edge. Press Enter when done";
            p.curveUnderCursor = true;
            p.notUnderCursor = m_objects;
            p.options = {{"Copy", m_copy ? "Yes" : "No"}};
            break;
        }
        return p;
    }
    bool takeSelection(CommandContext& ctx)
    {
        m_objects.clear();
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_objects.push_back(id);
        if (m_objects.empty()) return false;
        // The curves' own plane: the first one's, at the middle of them all.
        const auto* first = ON_Curve::Cast(ctx.doc.find(m_objects[0])->geometry.get());
        m_from = curveOwnPlane(*first, ctx.cplane);
        ON_BoundingBox box;
        for (ObjectId id : m_objects) box.Union(ctx.doc.find(id)->geometry->BoundingBox());
        m_from.SetOrigin(m_from.ClosestPointTo(box.Center()));
        m_stage = Stage::Edge;
        return true;
    }
    bool setEdge(CommandContext& ctx, ObjectId object, int part)
    {
        if (std::find(m_objects.begin(), m_objects.end(), object) != m_objects.end()) return false;
        const Object* o = ctx.doc.find(object);
        if (!o) return false;
        m_brep.reset();
        m_edgeIndex = -1;
        if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && part >= 0 && part < b->m_E.Count()) {
            m_brep = std::make_shared<ON_Brep>(*b);
            m_edgeIndex = part;
            m_edge.reset(b->m_E[part].DuplicateCurve());
        } else if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
            m_edge.reset(c->DuplicateCurve());
        }
        return bool(m_edge);
    }
    // The surface's normal next to the edge at p (a curve: the construction plane's normal).
    ON_3dVector upAt(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        if (m_brep && m_edgeIndex >= 0) {
            const ON_BrepEdge& e = m_brep->m_E[m_edgeIndex];
            if (e.m_ti.Count() > 0) {
                const ON_BrepFace* f = m_brep->m_T[e.m_ti[0]].Face();
                double u = 0, v = 0;
                ON_3dPoint q;
                ON_3dVector n;
                if (f && f->SurfaceOf()) {
                    nearestOnSurface(*f->SurfaceOf(), p, u, v);
                    if (f->EvNormal(u, v, q, n)) return f->m_bRev ? -n : n;
                }
            }
        }
        return ctx.cplane.zaxis;
    }
    std::optional<ON_Xform> placing(const CommandContext& ctx, const ON_3dPoint& near) const
    {
        const double t = closestParameter(*m_edge, near);
        const ON_3dPoint p = m_edge->PointAt(t);
        const ON_Plane to = acrossEdgePlane(*m_edge, p, upAt(ctx, p));
        ON_Xform xf;
        xf.Rotation(m_from, to);
        if (!xf.IsValid()) return std::nullopt;
        return xf;
    }
    Step place(CommandContext& ctx, const ON_3dPoint& near)
    {
        const auto xf = placing(ctx, near);
        if (!xf) return cont(prompt(), "Click a point on the edge.");
        std::vector<ObjectId> made;
        const std::string problem = applyTransform(ctx.doc, m_objects, *xf, m_copy, made);
        if (!m_copy) {
            ctx.doc.setSelection(m_objects);
            return done(problem.empty() ? std::string("Curves set across the edge.") : problem);
        }
        m_placed.insert(m_placed.end(), made.begin(), made.end());
        nextStep(ctx, name());
        return cont(prompt(), problem);
    }

    Stage m_stage = Stage::Select;
    bool m_copy = false;
    std::vector<ObjectId> m_objects, m_placed;
    ON_Plane m_from;
    std::shared_ptr<ON_Curve> m_edge;
    std::shared_ptr<ON_Brep> m_brep;
    int m_edgeIndex = -1;
};

// ---------------------------------------------------------------- FixedLengthCrvEdit

class FixedLengthCrvEditCommand : public Command {
public:
    const char* name() const override { return "FixedLengthCrvEdit"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto sel = ctx.doc.selected();
        if (sel.size() == 1 && take(ctx, sel[0])) return cont(prompt());
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return finish(ctx, cancelled());
        switch (m_stage) {
        case Stage::Curve:
            if (in.kind == Input::Kind::Curve && take(ctx, in.object)) return cont(prompt());
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt(), "Pick a curve.");
        case Stage::Point: {
            if (in.kind == Input::Kind::Enter)
                return finish(ctx, done(m_edits ? "Length kept at " + lengthText(ctx.doc, m_length) + "." : std::string()));
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt());
            // The control point nearest the click.
            const auto pts = controlPoints(*curve(ctx));
            double best = ON_DBL_MAX;
            for (int i = 0; i < int(pts.size()); ++i)
                if (const double d = pts[size_t(i)].DistanceTo(*p); d < best) best = d, m_index = i;
            if (m_index < 0) return cont(prompt());
            m_from = pts[size_t(m_index)];
            ctx.lastPoint = m_from;
            m_stage = Stage::Target;
            return cont(prompt());
        }
        case Stage::Target: {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Point;
                return cont(prompt());
            }
            if (!p) return cont(prompt());
            auto c = fixedLengthEdit(*curve(ctx), m_index, *p, m_length);
            m_stage = Stage::Point;
            if (!c) return cont(prompt(), "The curve has no length there; the point stays where it was.");
            ctx.doc.replace(m_id, *c);
            ++m_edits;
            nextStep(ctx, name());
            double now = 0;
            now = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            return cont(prompt(), "Length " + lengthText(ctx.doc, now) + ".");
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Target || !cursor.IsValid()) return pv;
        const ON_Curve* c = curve(ctx);
        if (!c) return pv;
        auto moved = fixedLengthEdit(*c, m_index, cursor, m_length);
        if (!moved) return pv;
        double now = 0;
        now = arcLength(*moved, moved->Domain().Min(), moved->Domain().Max());
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(moved.release()));
        pv.highlight = true;
        pv.quiet = {m_id};
        pv.guides.push_back({m_from, cursor});
        pv.readout = "Length " + lengthText(ctx.doc, now);
        return pv;
    }

private:
    enum class Stage { Curve, Point, Target };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Curve:
            p.text = "Curve to edit at a fixed length";
            p.pickCurve = true;
            break;
        case Stage::Point: p.text = "Control point to move. Press Enter when done"; break;
        case Stage::Target:
            p.text = "New place for the point";
            p.dragThrough = m_from;
            break;
        }
        return p;
    }
    const ON_Curve* curve(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_id);
        return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    }
    bool take(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        const double len = c ? arcLength(*c, c->Domain().Min(), c->Domain().Max()) : 0;
        if (!(len > 0)) return false;
        m_id = id;
        m_length = len;
        m_turnedOn = !ctx.doc.pointsOn(id);
        if (m_turnedOn) ctx.doc.setPointsOn(id, true);
        m_stage = Stage::Point;
        return true;
    }
    Step finish(CommandContext& ctx, Step s)
    {
        if (m_turnedOn && ctx.doc.find(m_id)) ctx.doc.setPointsOn(m_id, false);
        return s;
    }

    Stage m_stage = Stage::Curve;
    ObjectId m_id = 0;
    double m_length = 0;
    int m_index = -1, m_edits = 0;
    bool m_turnedOn = false;
    ON_3dPoint m_from = ON_3dPoint::UnsetPoint;
};

// ---------------------------------------------------------------- ScaleNU

class ScaleNUCommand : public Command {
public:
    const char* name() const override { return "ScaleNU"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_plane = ctx.cplane;
        m_objects = transformTargets(ctx.doc);
        m_stage = m_objects.empty() ? Stage::Select : Stage::Base;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && lower(in.text) == "copy") return m_copy = !m_copy, cont(prompt());
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_objects = transformTargets(ctx.doc);
            if (m_objects.empty()) return cancelled();
            m_stage = Stage::Base;
            return cont(prompt());
        case Stage::Base: {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt());
            m_plane.SetOrigin(*p);
            ctx.lastPoint = p;
            m_stage = Stage::X;
            return cont(prompt());
        }
        default: {
            double v = m_scale[int(m_stage) - int(Stage::X)];
            if (in.kind == Input::Kind::Text) {
                const auto all = numbers(in.text);
                if (m_stage == Stage::X && all.size() == 3) {  // "2,1,0.5" at once
                    for (int i = 0; i < 3; ++i) m_scale[i] = all[size_t(i)];
                    return apply(ctx);
                }
                if (all.size() != 1) return cont(prompt(), "Type a scale factor.");
                v = all[0];
            } else if (in.kind != Input::Kind::Enter) {
                return cont(prompt());
            }
            if (!(std::abs(v) > 1e-12)) return cont(prompt(), "A scale factor cannot be zero.");
            m_scale[int(m_stage) - int(Stage::X)] = v;
            if (m_stage == Stage::Z) return apply(ctx);
            m_stage = Stage(int(m_stage) + 1);
            return cont(prompt());
        }
        }
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (int(m_stage) < int(Stage::X)) return pv;
        addMoved(ctx.doc, m_objects, xform(), pv);
        pv.markers.push_back(m_plane.origin);
        return pv;
    }

private:
    enum class Stage { Select, Base, X, Y, Z };
    Prompt prompt() const
    {
        Prompt p;
        p.options = {{"Copy", m_copy ? "Yes" : "No"}};
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select objects to scale. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Base: p.text = "Origin point"; break;
        case Stage::X: p.text = "Scale factor along X <" + number(m_scale[0]) + ">"; break;
        case Stage::Y: p.text = "Scale factor along Y <" + number(m_scale[1]) + ">"; break;
        case Stage::Z: p.text = "Scale factor along Z <" + number(m_scale[2]) + ">"; break;
        }
        return p;
    }
    ON_Xform xform() const { return ON_Xform::ScaleTransformation(m_plane, m_scale[0], m_scale[1], m_scale[2]); }
    Step apply(CommandContext& ctx)
    {
        std::vector<ObjectId> copies;
        const std::string problem = applyTransform(ctx.doc, m_objects, xform(), m_copy, copies);
        if (m_copy && !copies.empty()) ctx.doc.setSelection(copies);
        return done(problem.empty() ? "Scaled ×" + number(m_scale[0]) + ", ×" + number(m_scale[1]) + ", ×" + number(m_scale[2]) + "."
                                    : problem);
    }
    Stage m_stage = Stage::Select;
    bool m_copy = false;
    double m_scale[3] = {1, 1, 1};
    std::vector<ObjectId> m_objects;
    ON_Plane m_plane;
};

// ---------------------------------------------------------------- Maelstrom

class MaelstromCommand : public Command {
public:
    const char* name() const override { return "Maelstrom"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_plane = ctx.cplane;
        m_objects = transformTargets(ctx.doc);
        m_stage = m_objects.empty() ? Stage::Select : Stage::Center;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && lower(in.text) == "copy") return m_copy = !m_copy, cont(prompt());
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text && !parseNumber(in.text)) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        const std::optional<double> n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_objects = transformTargets(ctx.doc);
            if (m_objects.empty()) return cancelled();
            m_stage = Stage::Center;
            return cont(prompt());
        case Stage::Center:
            if (!p) return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt());
            m_plane.SetOrigin(*p);
            ctx.lastPoint = p;
            m_stage = Stage::Radius;
            return cont(prompt());
        case Stage::Radius: {
            double r = n ? *n : p ? radiusOf(*p) : 0;
            if (!(r > 0)) return cont(prompt(), "The radius must be above zero.");
            m_radius = r;
            if (p) m_radiusDir = *p - m_plane.origin;
            m_stage = Stage::Angle;
            return cont(prompt());
        }
        case Stage::Angle: {
            double a = 0;
            if (n) a = *n * ON_PI / 180;
            else if (p) a = angleTo(*p);
            else if (in.kind == Input::Kind::Enter) a = m_lastAngle;
            else return cont(prompt());
            if (a == 0) return cont(prompt(), "The angle must not be zero.");
            m_lastAngle = a;
            std::vector<ObjectId> copies;
            int added = 0;
            const std::string problem = applyMorph(ctx.doc, m_objects, maelstromMorph(m_plane, m_radius, a), m_copy, copies, added);
            if (m_copy && !copies.empty()) ctx.doc.setSelection(copies);
            return done(problem.empty() ? "Maelstrom " + number(a * 180 / ON_PI) + "° within " + lengthText(ctx.doc, m_radius) + "." : problem);
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == Stage::Radius && cursor.IsValid()) {
            const double r = radiusOf(cursor);
            if (r > 0) pv.guides.push_back(circleGuide(m_plane.origin, m_plane.zaxis, m_plane.xaxis, r));
            pv.readout = lengthText(ctx.doc, r);
        } else if (m_stage == Stage::Angle && cursor.IsValid()) {
            pv.guides.push_back(circleGuide(m_plane.origin, m_plane.zaxis, m_plane.xaxis, m_radius));
            const double a = angleTo(cursor);
            if (a != 0) addDeformed(ctx.doc, m_objects, maelstromMorph(m_plane, m_radius, a), pv);
            pv.readout = number(std::round(a * 180 / ON_PI * 100) / 100) + "°";
        }
        if (m_stage != Stage::Select && m_stage != Stage::Center) pv.markers.push_back(m_plane.origin);
        return pv;
    }

private:
    enum class Stage { Select, Center, Radius, Angle };
    Prompt prompt() const
    {
        Prompt p;
        p.options = {{"Copy", m_copy ? "Yes" : "No"}};
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select objects for the maelstrom. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Center: p.text = "Center of the maelstrom"; break;
        case Stage::Radius: p.text = "Radius (nothing further out moves)"; break;
        case Stage::Angle:
            p.text = "Angle at the center, in degrees" + (m_lastAngle != 0 ? " <" + number(m_lastAngle * 180 / ON_PI) + ">" : std::string());
            p.orthoFrom = m_plane.origin;
            break;
        }
        return p;
    }
    double radiusOf(const ON_3dPoint& p) const
    {
        const ON_3dVector d = p - m_plane.origin;
        return std::hypot(d * m_plane.xaxis, d * m_plane.yaxis);
    }
    // The angle from the radius point (or the plane's x) round to p, about the plane's normal.
    double angleTo(const ON_3dPoint& p) const
    {
        ON_3dVector from = m_radiusDir.IsValid() && m_radiusDir.Length() > 0 ? m_radiusDir : m_plane.xaxis;
        const ON_3dVector to = p - m_plane.origin;
        const double a0 = std::atan2(from * m_plane.yaxis, from * m_plane.xaxis);
        const double a1 = std::atan2(to * m_plane.yaxis, to * m_plane.xaxis);
        double a = a1 - a0;
        while (a > ON_PI) a -= 2 * ON_PI;
        while (a <= -ON_PI) a += 2 * ON_PI;
        return a;
    }
    Stage m_stage = Stage::Select;
    bool m_copy = false;
    double m_radius = 0, m_lastAngle = 0;
    ON_3dVector m_radiusDir = ON_3dVector::ZeroVector;
    std::vector<ObjectId> m_objects;
    ON_Plane m_plane;
};

// ---------------------------------------------------------------- Splop

class SplopCommand : public Command {
public:
    const char* name() const override { return "Splop"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_from = ctx.cplane;
        m_objects = transformTargets(ctx.doc);
        m_stage = m_objects.empty() ? Stage::Select : Stage::Reference;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_objects = transformTargets(ctx.doc);
            if (m_objects.empty()) return cancelled();
            m_stage = Stage::Reference;
            return cont(prompt());
        case Stage::Reference: {
            // A sphere clicked: its centre and radius.
            if (in.kind == Input::Kind::Face)
                if (const Object* o = ctx.doc.find(in.object))
                    if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && in.part >= 0 && in.part < b->m_F.Count()) {
                        ON_Sphere s;
                        if (b->m_F[in.part].IsSphere(&s, ctx.doc.absoluteTolerance())) {
                            m_from.SetOrigin(s.Center());
                            m_radius = s.Radius();
                            m_stage = Stage::Target;
                            return cont(prompt());
                        }
                    }
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt());
            m_from.SetOrigin(*p);
            ctx.lastPoint = p;
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        case Stage::Radius: {
            double r = 0;
            if (in.kind == Input::Kind::Text) {
                if (auto n = parseNumber(in.text)) r = *n;
                else if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) r = p->DistanceTo(m_from.origin);
            } else if (in.kind == Input::Kind::Point) {
                r = in.point.DistanceTo(m_from.origin);
            }
            if (!(r > 0)) return cont(prompt(), "The radius must be above zero.");
            m_radius = r;
            m_stage = Stage::Target;
            return cont(prompt());
        }
        case Stage::Target: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Face || !face(ctx, in.object, in.part)) return cont(prompt(), "Click a surface.");
            m_target = {in.object, in.part};
            m_stage = Stage::Place;
            return cont(prompt());
        }
        case Stage::Value: {
            if (in.kind == Input::Kind::Text)
                if (auto n = parseNumber(in.text)) {
                    if (m_asking == 0 && *n > 0) m_scale = *n;
                    if (m_asking == 1) m_rotate = *n;
                }
            m_stage = Stage::Place;
            return cont(prompt());
        }
        case Stage::Place: {
            if (in.kind == Input::Kind::Enter) {
                if (m_placed.empty()) return cancelled();
                ctx.doc.setSelection(m_placed);
                return done(std::to_string(m_placed.size()) + (m_placed.size() == 1 ? " object splopped." : " objects splopped."));
            }
            if (in.kind == Input::Kind::Text) {
                const std::string w = lower(in.text);
                if (w == "copy") return m_copy = !m_copy, cont(prompt());
                if (w == "rigid") return m_rigid = !m_rigid, cont(prompt());
                if (w == "scale" || w == "rotate") {
                    m_asking = w == "scale" ? 0 : 1;
                    m_stage = Stage::Value;
                    return cont(prompt());
                }
                return cont(prompt(), "Click a point on the surface.");
            }
            if (in.kind != Input::Kind::Point && in.kind != Input::Kind::Face) return cont(prompt());
            return place(ctx, in.point);
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == Stage::Radius && cursor.IsValid()) {
            const double r = cursor.DistanceTo(m_from.origin);
            if (r > 0) pv.guides.push_back(circleGuide(m_from.origin, m_from.zaxis, m_from.xaxis, r));
            return pv;
        }
        if (m_stage != Stage::Place || !cursor.IsValid()) return pv;
        const ON_BrepFace* f = face(ctx, m_target.first, m_target.second);
        if (!f) return pv;
        ON_3dPoint p = cursor;
        double u = 0, v = 0;
        if (f->SurfaceOf()) nearestOnSurface(*f->SurfaceOf(), cursor, u, v), p = f->PointAt(u, v);
        if (m_rigid) {
            const ON_Xform xf = splopXform(m_from, *f, p, m_scale, m_rotate);
            if (!xf.IsValid()) return pv;
            addMoved(ctx.doc, m_objects, xf, pv);
        } else if (Morph m = splopMorph(m_from, *f, p, m_scale, m_rotate)) {
            addDeformed(ctx.doc, m_objects, m, pv);
        }
        ON_Plane at;
        if (faceFrameAt(*f, p, false, m_rotate, at)) pv.guides.push_back(circleGuide(p, at.zaxis, at.xaxis, m_radius * m_scale));
        pv.highlight = true;
        pv.quiet = m_copy ? std::vector<ObjectId>{} : m_objects;
        pv.markers.push_back(p);
        return pv;
    }

private:
    enum class Stage { Select, Reference, Radius, Target, Place, Value };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select objects to splop. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Reference:
            p.text = "Center of the reference sphere (the point that lands on the surface), or click a sphere";
            p.faceUnderCursor = true;
            p.pointOffFace = true;
            break;
        case Stage::Radius: p.text = "Radius of the reference sphere"; break;
        case Stage::Target:
            p.text = "Surface to splop onto";
            p.pickFaces = true;
            break;
        case Stage::Place:
            p.text = m_placed.empty() ? "Point on the surface" : "Point on the surface. Press Enter when done";
            p.hoverFace = std::make_pair(std::uint64_t(m_target.first), m_target.second);
            p.options = {{"Copy", m_copy ? "Yes" : "No"},
                         {"Rigid", m_rigid ? "Yes" : "No"},
                         {"Scale", number(m_scale)},
                         {"Rotate", number(m_rotate)}};
            break;
        case Stage::Value:
            p.text = m_asking == 0 ? "Scale factor <" + number(m_scale) + ">" : "Angle about the surface's normal, in degrees <" + number(m_rotate) + ">";
            break;
        }
        return p;
    }
    const ON_BrepFace* face(const CommandContext& ctx, ObjectId object, int part) const
    {
        if (std::find(m_objects.begin(), m_objects.end(), object) != m_objects.end()) return nullptr;
        const Object* o = ctx.doc.find(object);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b && part >= 0 && part < b->m_F.Count() ? &b->m_F[part] : nullptr;
    }
    Step place(CommandContext& ctx, const ON_3dPoint& at)
    {
        const ON_BrepFace* f = face(ctx, m_target.first, m_target.second);
        if (!f) return cont(prompt());
        double u = 0, v = 0;
        ON_3dPoint p = at;
        if (f->SurfaceOf()) nearestOnSurface(*f->SurfaceOf(), at, u, v), p = f->PointAt(u, v);
        std::vector<ObjectId> made;
        std::string problem;
        if (m_rigid) {
            const ON_Xform xf = splopXform(m_from, *f, p, m_scale, m_rotate);
            if (!xf.IsValid()) return cont(prompt(), "The surface has no normal there.");
            problem = applyTransform(ctx.doc, m_objects, xf, m_copy, made);
        } else {
            Morph m = splopMorph(m_from, *f, p, m_scale, m_rotate);
            if (!m) return cont(prompt(), "The surface has no normal there.");
            int added = 0;
            problem = applyMorph(ctx.doc, m_objects, m, m_copy, made, added);
        }
        if (!m_copy) {
            ctx.doc.setSelection(m_objects);
            return done(problem.empty() ? std::string("Objects splopped.") : problem);
        }
        m_placed.insert(m_placed.end(), made.begin(), made.end());
        nextStep(ctx, name());
        return cont(prompt(), problem);
    }

    Stage m_stage = Stage::Select;
    bool m_copy = true, m_rigid = true;
    double m_scale = 1, m_rotate = 0, m_radius = 1;
    int m_asking = 0;
    std::vector<ObjectId> m_objects, m_placed;
    std::pair<ObjectId, int> m_target{0, -1};
    ON_Plane m_from;
};

}  // namespace

}  // namespace dn

DN_COMMAND("MoveUVN", dn::MoveUVNCommand())
DN_COMMAND("NudgeUVN", dn::NudgeUVNCommand())
DN_COMMAND("OrientCrvToEdge", dn::OrientCrvToEdgeCommand())
DN_COMMAND("FixedLengthCrvEdit", dn::FixedLengthCrvEditCommand())
DN_COMMAND("ScaleNU", dn::ScaleNUCommand())
DN_COMMAND("Maelstrom", dn::MaelstromCommand())
DN_COMMAND("Splop", dn::SplopCommand())

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// VariableFilletSrf, VariableChamferSrf, VariableBlendSrf, VariableOffsetSrf, FilletSrfToRail, FilletSrfCrv, ConnectSrf
// (docs/commands/variable_surfaces.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"
#include "core/VariableSrf.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name, size_t least = 1)
{
    const std::string t = lower(typed), n = lower(name);
    return t.size() >= least && n.rfind(t, 0) == 0;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* surfaceOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && b->m_F.Count() == 1 ? b : nullptr;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

const ON_Color kBad(220, 30, 30), kRail(31, 111, 235);

// Kept while the program runs, each command its own.
double& remembered(const char* what, double start)
{
    static std::map<std::string, double> values;
    auto it = values.find(what);
    if (it == values.end()) it = values.emplace(what, start).first;
    return it->second;
}

// The red runs of a rail (bad sections), as marks.
PreviewMarks badMarks(const VariableSrf& v, const std::vector<std::pair<double, double>>& runs)
{
    PreviewMarks m;
    m.color = kBad;
    m.width = 4.5f;
    auto rail = v.railCurve();
    for (const auto& [a, b] : runs) {
        if (!rail) break;
        const ON_Interval d = rail->Domain();
        std::unique_ptr<ON_Curve> part(rail->DuplicateCurve());
        const double s0 = d.ParameterAt(std::clamp(a, 0.0, 1.0)), s1 = d.ParameterAt(std::clamp(b, 0.0, 1.0));
        if (s1 - s0 > 1e-9 * d.Length() && part->Trim(ON_Interval(s0, s1))) m.curves.push_back(std::shared_ptr<const ON_Curve>(part.release()));
        else m.dots.push_back(v.railAt(0.5 * (a + b)));
    }
    return m;
}

// ---------------------------------------------------------------------------------------------------------------------
// VariableFilletSrf / VariableChamferSrf / VariableBlendSrf

class VariableSrfCommand : public Command {
public:
    explicit VariableSrfCommand(VariableKind kind) : m_kind(kind) {}
    const char* name() const override
    {
        return m_kind == VariableKind::Fillet ? "VariableFilletSrf" : m_kind == VariableKind::Chamfer ? "VariableChamferSrf" : "VariableBlendSrf";
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override
    {
        std::vector<PreviewPolyline> out;
        if (m_var)
            for (const SrfHandle& h : m_handles) out.push_back({m_var->railAt(h.t)});
        return out;
    }
    std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const override
    {
        if (m_var && m_var->railCurve()) return {m_var->railCurve()};
        return {};
    }

private:
    enum class Stage { First, Second, Edit, Value, Add, Remove, Width };
    const char* valueName() const
    {
        if (m_kind == VariableKind::Blend) return "bulge";
        if (m_kind == VariableKind::Chamfer || m_railType == RailType::DistFromEdge) return "distance";
        return "radius";
    }
    double& startValue() const { return remembered(name(), 1.0); }
    double& width() const { return remembered("VariableBlendSrf.width", 1.0); }
    Prompt prompt() const
    {
        Prompt p;
        const std::string what = m_kind == VariableKind::Fillet ? "fillet" : m_kind == VariableKind::Chamfer ? "chamfer" : "blend";
        switch (m_stage) {
        case Stage::First:
        case Stage::Second:
            p.text = std::string(m_stage == Stage::First ? "Select the first surface to " : "Select the second surface to ") + what +
                     " (on the part to keep)";
            p.pickFaces = true;
            break;
        case Stage::Edit:
            p.text = "Click a handle to change its " + std::string(valueName()) + ". Press Enter to make the " + what;
            break;
        case Stage::Value:
            p.text = "New " + std::string(valueName()) + " for the handle <" + number(m_handles[size_t(m_active)].value) +
                     "> (type it, or move and click)";
            break;
        case Stage::Add: p.text = "Click on the rail where the new handle goes"; break;
        case Stage::Remove: p.text = "Click the handle to remove"; break;
        case Stage::Width: p.text = "Blend distance from the edge <" + number(width()) + ">"; return p;
        }
        if (m_stage == Stage::Value) return p;
        p.options.push_back({"Trim", m_trim ? "Yes" : "No"});
        if (m_kind == VariableKind::Fillet) p.options.push_back({"RailType", m_railType == RailType::RollingBall ? "RollingBall" : "DistFromEdge"});
        if (m_kind == VariableKind::Blend) p.options.push_back({"Distance", number(width())});
        if (m_stage == Stage::Edit) {
            p.options.push_back({"AddHandle", ""});
            p.options.push_back({"RemoveHandle", ""});
        }
        return p;
    }
    int handleNear(const ON_3dPoint& p) const
    {
        if (!m_var) return -1;
        const auto rail = m_var->railCurve();
        double len = 1;
        if (rail) len = rail->BoundingBox().Diagonal().Length();
        int best = -1;
        double bd = 0.06 * std::max(len, 1e-9);
        for (size_t i = 0; i < m_handles.size(); ++i) {
            const double d = m_var->railAt(m_handles[i].t).DistanceTo(p);
            if (d < bd) bd = d, best = int(i);
        }
        return best;
    }
    // The value a cursor gives the active handle: its distance from the rail there (a blend's bulge: that over the
    // blend's distance).
    double valueFromCursor(const ON_3dPoint& cursor) const
    {
        const double d = m_var->railAt(m_handles[size_t(m_active)].t).DistanceTo(cursor);
        return m_kind == VariableKind::Blend ? std::clamp(d / std::max(width(), 1e-9), 0.05, 3.0) : d;
    }
    Step make(CommandContext& ctx);

    VariableKind m_kind;
    Stage m_stage = Stage::First, m_back = Stage::Edit;
    ObjectId m_first = 0, m_second = 0;
    ON_3dPoint m_firstAt;
    std::unique_ptr<VariableSrf> m_var;
    std::vector<SrfHandle> m_handles;
    int m_active = -1;
    bool m_trim = true;
    RailType m_railType = RailType::RollingBall;
};

Step VariableSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Value || m_stage == Stage::Add || m_stage == Stage::Remove || m_stage == Stage::Width) {
            m_stage = m_back;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Width) {
        if (in.kind == Input::Kind::Enter) return m_stage = m_back, cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > ctx.doc.absoluteTolerance())) return cont(prompt(), "The distance must be a positive number.");
        width() = *v;
        m_stage = m_back;
        return cont(prompt());
    }
    if (m_stage == Stage::Value) {
        if (in.kind == Input::Kind::Enter) return m_stage = Stage::Edit, cont(prompt());
        double v = 0;
        if (in.kind == Input::Kind::Text) {
            const auto x = parseNumber(in.text);
            if (!x) return cont(prompt(), "Type a number.");
            v = *x;
        } else if (in.kind == Input::Kind::Point) {
            v = valueFromCursor(in.point);
        } else {
            return cont(prompt());
        }
        if (!(v > ctx.doc.absoluteTolerance())) return cont(prompt(), "The value must be positive.");
        m_handles[size_t(m_active)].value = v;
        if (m_kind != VariableKind::Blend) startValue() = v;
        m_stage = Stage::Edit;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "Trim", 1)) m_trim = !m_trim;
        else if (m_kind == VariableKind::Fillet && isOption(in.text, "RailType", 2))
            m_railType = m_railType == RailType::RollingBall ? RailType::DistFromEdge : RailType::RollingBall;
        else if (m_kind == VariableKind::Blend && isOption(in.text, "Distance", 1)) {
            m_back = m_stage;
            m_stage = Stage::Width;
        } else if (m_stage == Stage::Edit && isOption(in.text, "AddHandle", 1)) m_stage = Stage::Add;
        else if (m_stage == Stage::Edit && isOption(in.text, "RemoveHandle", 2)) {
            if (m_handles.size() <= 1) return cont(prompt(), "There must be at least one handle.");
            m_stage = Stage::Remove;
        } else if (auto v = parseNumber(in.text); v && *v > ctx.doc.absoluteTolerance() && m_stage != Stage::Edit) {
            startValue() = *v;  // before the surfaces are picked: the starting value
        } else if (auto v2 = parseNumber(in.text); v2 && *v2 > ctx.doc.absoluteTolerance() && m_stage == Stage::Edit) {
            for (SrfHandle& h : m_handles) h.value = *v2;  // all handles at once
        } else
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    switch (m_stage) {
    case Stage::First:
    case Stage::Second: {
        if (in.kind != Input::Kind::Face || !in.object) return cont(prompt(), "Click a surface.");
        if (!surfaceOf(ctx, in.object)) return cont(prompt(), "Click a single surface (take a face out with ExtractSrf).");
        if (m_stage == Stage::First) {
            m_first = in.object;
            m_firstAt = in.point;
            m_stage = Stage::Second;
            return cont(prompt());
        }
        if (ObjectId(in.object) == m_first) return cont(prompt(), "Pick a different surface.");
        std::string why;
        m_var = VariableSrf::between(*surfaceOf(ctx, m_first), m_firstAt, *surfaceOf(ctx, in.object), in.point, ctx.doc.absoluteTolerance(), why);
        if (!m_var) return {Step::State::Cancelled, {}, why};
        m_second = in.object;
        const double v = m_kind == VariableKind::Blend ? 1.0 : startValue();
        m_handles = {{0, v}, {1, v}};
        m_stage = Stage::Edit;
        return cont(prompt());
    }
    case Stage::Edit:
        if (in.kind == Input::Kind::Enter) return make(ctx);
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) {
            const int h = handleNear(in.point);
            if (h < 0) return cont(prompt(), "Click on a handle (a dot on the rail).");
            m_active = h;
            m_stage = Stage::Value;
        }
        return cont(prompt());
    case Stage::Add: {
        if (in.kind != Input::Kind::Point && in.kind != Input::Kind::Curve && in.kind != Input::Kind::Face) return cont(prompt());
        const double t = m_var->railParamNear(in.point);
        m_handles.push_back({t, handleValueAt(m_handles, t)});
        m_active = int(m_handles.size()) - 1;
        m_stage = Stage::Value;
        return cont(prompt());
    }
    case Stage::Remove: {
        if (in.kind != Input::Kind::Point && in.kind != Input::Kind::Curve && in.kind != Input::Kind::Face) return cont(prompt());
        const int h = handleNear(in.point);
        if (h < 0) return cont(prompt(), "Click on a handle.");
        m_handles.erase(m_handles.begin() + h);
        m_stage = Stage::Edit;
        return cont(prompt());
    }
    default: break;
    }
    return cont(prompt());
}

Step VariableSrfCommand::make(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    VariableSrfResult r = m_var->make(m_handles, m_kind, m_railType, width(), m_trim, tol);
    if (!r.surface) {
        // Not made: back to the handles, the bad runs shown red.
        return cont(prompt(), r.why + " Nothing made; change the handles (the red part) or press Esc.");
    }
    const Object* fo = ctx.doc.find(m_first);
    const int layer = fo ? fo->layer : 0;
    std::vector<ObjectId> made;
    if (m_trim && r.first && r.second) {
        if (!ctx.doc.replace(m_first, *r.first) || !ctx.doc.replace(m_second, *r.second))
            return {Step::State::Cancelled, {}, "The trimmed surfaces are not valid."};
        made = {m_first, m_second};
    }
    if (ObjectId id = ctx.doc.add(*r.surface, layer)) made.push_back(id);
    ctx.doc.setSelection(made);
    const std::string what = m_kind == VariableKind::Fillet ? "Variable fillet made" : m_kind == VariableKind::Chamfer ? "Variable chamfer made" : "Variable blend made";
    if (!r.why.empty()) return {Step::State::Done, {}, what + ". " + r.why};
    return {Step::State::Done, {}, m_trim ? what + "; both surfaces trimmed." : what + "."};
}

Preview VariableSrfCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Second) pv.markers = {m_firstAt};
    if (!m_var) return pv;
    std::vector<SrfHandle> handles = m_handles;
    if (m_stage == Stage::Value && m_active >= 0 && cursor.IsValid()) handles[size_t(m_active)].value = valueFromCursor(cursor);
    // The sections at 24 places (dragging a handle: live), the bad ones red.
    const auto st = m_var->stations(handles, m_kind, m_railType, width(), 24);
    PreviewMarks bad;
    bad.color = kBad;
    std::vector<std::pair<double, double>> runs;
    for (size_t i = 0; i < st.size(); ++i) {
        const SrfStation& s = st[i];
        if (!s.ok) {
            if (runs.empty() || runs.back().second < s.t - 0.5 / 24) runs.push_back({s.t, s.t});
            else runs.back().second = s.t;
            continue;
        }
        const double bulge = handleValueAt(handles, s.t);
        pv.shapes.push_back(m_var->sectionPoints(s, m_kind, bulge, 12));
    }
    // The feet as two lines along the surfaces.
    PreviewPolyline f1, f2;
    for (const SrfStation& s : st)
        if (s.ok) f1.push_back(s.foot1), f2.push_back(s.foot2);
    if (f1.size() > 1) pv.shapes.push_back(f1), pv.shapes.push_back(f2);
    for (auto& r : runs) r.first -= 0.5 / 24, r.second += 0.5 / 24;
    if (!runs.empty()) pv.marks.push_back(badMarks(*m_var, runs));
    PreviewMarks rail;
    rail.color = kRail;
    rail.width = 2.0f;
    if (m_var->railCurve()) rail.curves.push_back(m_var->railCurve());
    for (size_t i = 0; i < handles.size(); ++i) {
        const ON_3dPoint at = m_var->railAt(handles[i].t);
        rail.dots.push_back(at);
        pv.labels.push_back({at, number(handles[i].value)});
    }
    pv.marks.insert(pv.marks.begin(), rail);
    if (m_stage == Stage::Value && m_active >= 0) {
        pv.guides.push_back({m_var->railAt(handles[size_t(m_active)].t), cursor});
        pv.readout = std::string(valueName()) + " " + number(handles[size_t(m_active)].value);
    }
    return pv;
}

// ---------------------------------------------------------------------------------------------------------------------
// VariableOffsetSrf

class VariableOffsetSrfCommand : public Command {
public:
    const char* name() const override { return "VariableOffsetSrf"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override
    {
        std::vector<PreviewPolyline> out;
        for (const OffsetHandle& h : m_handles) out.push_back({pointAt(h)});
        return out;
    }

private:
    enum class Stage { Pick, Edit, Value, Add, Remove, Tolerance };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Pick:
            p.text = "Select a surface to offset";
            p.pickFaces = true;
            break;
        case Stage::Edit: p.text = "Click a handle to change its distance. Press Enter to offset"; break;
        case Stage::Value:
            p.text = "New distance for the handle <" + number(m_handles[size_t(m_active)].value) + "> (type it, or move and click)";
            return p;
        case Stage::Add:
            p.text = "Click on the surface where the new handle goes";
            p.pickFaces = true;
            return p;
        case Stage::Remove: p.text = "Click the handle to remove"; return p;
        case Stage::Tolerance: p.text = "Fitting tolerance <" + number(m_tol) + ">"; return p;
        }
        p.options = {{"Tolerance", number(m_tol)}};
        if (m_stage == Stage::Edit) p.options.push_back({"AddHandle", ""}), p.options.push_back({"RemoveHandle", ""});
        return p;
    }
    const ON_Surface* surface() const { return m_brep ? m_brep->m_F[0].SurfaceOf() : nullptr; }
    ON_3dPoint pointAt(const OffsetHandle& h) const
    {
        const ON_Surface* s = surface();
        return s ? s->PointAt(s->Domain(0).ParameterAt(h.u), s->Domain(1).ParameterAt(h.v)) : ON_3dPoint::UnsetPoint;
    }
    ON_3dVector normalAt(double nu, double nv) const
    {
        const ON_Surface* s = surface();
        ON_3dVector n = s->NormalAt(s->Domain(0).ParameterAt(nu), s->Domain(1).ParameterAt(nv));
        if (m_brep->m_F[0].m_bRev) n = -n;
        n.Unitize();
        return n;
    }
    int handleNear(const ON_3dPoint& p) const
    {
        if (!m_brep) return -1;
        const double size = m_brep->BoundingBox().Diagonal().Length();
        int best = -1;
        double bd = 0.06 * std::max(size, 1e-9);
        for (size_t i = 0; i < m_handles.size(); ++i) {
            const double d = pointAt(m_handles[i]).DistanceTo(p);
            if (d < bd) bd = d, best = int(i);
        }
        return best;
    }
    double valueFromCursor(const ON_3dPoint& c) const
    {
        const OffsetHandle& h = m_handles[size_t(m_active)];
        const ON_3dVector d = c - pointAt(h);
        const double along = d * normalAt(h.u, h.v);
        return std::abs(along) > 1e-9 ? along : d.Length();
    }

    Stage m_stage = Stage::Pick;
    ObjectId m_object = 0;
    std::unique_ptr<ON_Brep> m_brep;
    std::vector<OffsetHandle> m_handles;
    int m_active = -1;
    double m_tol = 0;
};

Step VariableOffsetSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_tol <= 0) m_tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Escape) {
        if (m_stage != Stage::Pick && m_stage != Stage::Edit) {
            m_stage = m_brep ? Stage::Edit : Stage::Pick;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    double& start = remembered("VariableOffsetSrf", 1.0);
    if (m_stage == Stage::Tolerance) {
        if (in.kind == Input::Kind::Enter) return m_stage = m_brep ? Stage::Edit : Stage::Pick, cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > 0)) return cont(prompt(), "The tolerance must be a positive number.");
        m_tol = *v;
        m_stage = m_brep ? Stage::Edit : Stage::Pick;
        return cont(prompt());
    }
    if (m_stage == Stage::Value) {
        if (in.kind == Input::Kind::Enter) return m_stage = Stage::Edit, cont(prompt());
        double v = 0;
        if (in.kind == Input::Kind::Text) {
            const auto x = parseNumber(in.text);
            if (!x) return cont(prompt(), "Type a number.");
            v = *x;
        } else if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) {
            v = valueFromCursor(in.point);
        } else {
            return cont(prompt());
        }
        m_handles[size_t(m_active)].value = v;
        start = v;
        m_stage = Stage::Edit;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "Tolerance", 1)) m_stage = Stage::Tolerance;
        else if (m_stage == Stage::Edit && isOption(in.text, "AddHandle", 1)) m_stage = Stage::Add;
        else if (m_stage == Stage::Edit && isOption(in.text, "RemoveHandle", 2)) {
            if (m_handles.size() <= 1) return cont(prompt(), "There must be at least one handle.");
            m_stage = Stage::Remove;
        } else if (auto v = parseNumber(in.text)) {
            if (m_stage == Stage::Edit)
                for (OffsetHandle& h : m_handles) h.value = *v;
            else start = *v;
        } else
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    switch (m_stage) {
    case Stage::Pick: {
        if (in.kind != Input::Kind::Face || !in.object) return cont(prompt(), "Click a surface.");
        const ON_Brep* b = surfaceOf(ctx, in.object);
        if (!b) return cont(prompt(), "Click a single surface.");
        m_object = in.object;
        m_brep = std::make_unique<ON_Brep>(*b);
        m_handles = {{0, 0, start}, {1, 0, start}, {0, 1, start}, {1, 1, start}};
        m_stage = Stage::Edit;
        return cont(prompt());
    }
    case Stage::Edit: {
        if (in.kind == Input::Kind::Enter) {
            std::string why;
            auto r = variableOffset(*m_brep, m_handles, m_tol, why);
            if (!r) return cont(prompt(), why + " Nothing made; change the handles or press Esc.");
            const Object* o = ctx.doc.find(m_object);
            const ObjectId id = ctx.doc.add(*r, o ? o->layer : 0);
            if (!id) return {Step::State::Cancelled, {}, "The offset surface is not valid."};
            ctx.doc.setSelection({id});
            return {Step::State::Done, {}, "Variable offset surface made."};
        }
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face || in.kind == Input::Kind::Curve) {
            const int h = handleNear(in.point);
            if (h < 0) return cont(prompt(), "Click on a handle.");
            m_active = h;
            m_stage = Stage::Value;
        }
        return cont(prompt());
    }
    case Stage::Add: {
        if (in.kind != Input::Kind::Face && in.kind != Input::Kind::Point) return cont(prompt());
        double u, v;
        const ON_Surface* s = surface();
        nearestOnSurface(*s, in.point, u, v);
        OffsetHandle h{s->Domain(0).NormalizedParameterAt(u), s->Domain(1).NormalizedParameterAt(v), 0};
        h.value = offsetHandleValueAt(m_handles, h.u, h.v);
        m_handles.push_back(h);
        m_active = int(m_handles.size()) - 1;
        m_stage = Stage::Value;
        return cont(prompt());
    }
    case Stage::Remove: {
        const int h = handleNear(in.point);
        if (h < 0) return cont(prompt(), "Click on a handle.");
        m_handles.erase(m_handles.begin() + h);
        m_stage = Stage::Edit;
        return cont(prompt());
    }
    default: break;
    }
    return cont(prompt());
}

Preview VariableOffsetSrfCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_brep) return pv;
    std::vector<OffsetHandle> handles = m_handles;
    if (m_stage == Stage::Value && m_active >= 0 && cursor.IsValid()) {
        handles[size_t(m_active)].value = valueFromCursor(cursor);
    }
    // The offset as a net of 7 x 7 lines (live while a handle is dragged).
    const int n = 6, k = 24;
    for (int dir = 0; dir < 2; ++dir)
        for (int i = 0; i <= n; ++i) {
            PreviewPolyline line;
            for (int j = 0; j <= k; ++j) {
                const double a = double(i) / n, b = double(j) / k;
                const double nu = dir == 0 ? a : b, nv = dir == 0 ? b : a;
                const OffsetHandle at{nu, nv, 0};
                line.push_back(pointAt(at) + offsetHandleValueAt(handles, nu, nv) * normalAt(nu, nv));
            }
            pv.shapes.push_back(std::move(line));
        }
    PreviewMarks dots;
    dots.color = kRail;
    for (const OffsetHandle& h : handles) {
        dots.dots.push_back(pointAt(h));
        pv.labels.push_back({pointAt(h), number(h.value)});
    }
    pv.marks.push_back(dots);
    return pv;
}

// ---------------------------------------------------------------------------------------------------------------------
// FilletSrfToRail, FilletSrfCrv

class RailFilletCommand : public Command {
public:
    explicit RailFilletCommand(bool toRail) : m_toRail(toRail) {}
    const char* name() const override { return m_toRail ? "FilletSrfToRail" : "FilletSrfCrv"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        ctx.doc.clearSelection();
        m_stage = m_toRail ? Stage::Rail : Stage::Surface;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_curve) {
            PreviewMarks m;
            m.color = kRail;
            m.width = 2.f;
            m.curves.push_back(m_curve);
            pv.marks.push_back(m);
        }
        if (m_stage == Stage::Curve) pv.markers = {m_surfaceAt};
        return pv;
    }

private:
    enum class Stage { Rail, RailSurface, Surface, Curve, Radius };
    double& radius() const { return remembered("FilletSrfCrv", 1.0); }
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Rail:
            p.text = "Select the rail: a curve on a surface";
            p.pickCurve = true;
            break;
        case Stage::RailSurface:
            p.text = "Select the surface the rail lies on";
            p.pickFaces = true;
            break;
        case Stage::Surface:
            p.text = m_toRail ? "Select the surface to fillet to (on the part to keep)" : "Select the surface to fillet (on the part to keep)";
            p.pickFaces = true;
            break;
        case Stage::Curve:
            p.text = "Select the curve to fillet to";
            p.pickCurve = true;
            break;
        case Stage::Radius: p.text = "Fillet radius <" + number(radius()) + ">"; return p;
        }
        p.options.push_back({"Trim", m_trim ? "Yes" : "No"});
        if (!m_toRail) p.options.push_back({"Radius", number(radius())});
        return p;
    }
    Step make(CommandContext& ctx, ObjectId surfaceId, const ON_3dPoint& at);
    // The single surfaces the curve lies on.
    std::vector<ObjectId> surfacesUnder(const CommandContext& ctx, const ON_Curve& c) const
    {
        std::vector<ObjectId> out;
        const double tol = ctx.doc.absoluteTolerance();
        for (const Object& o : ctx.doc.objects()) {
            const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
            if (!b || b->m_F.Count() != 1 || !ctx.doc.isVisible(o)) continue;
            bool on = true;
            for (int i = 0; i <= 6 && on; ++i) {
                double u, v;
                on = nearestOnSurface(*b->m_F[0].SurfaceOf(), c.PointAt(c.Domain().ParameterAt(i / 6.0)), u, v) <= 10 * tol;
            }
            if (on) out.push_back(o.id);
        }
        return out;
    }

    bool m_toRail;
    Stage m_stage = Stage::Rail, m_back = Stage::Surface;
    ObjectId m_curveId = 0, m_railSurface = 0, m_surface = 0;
    ON_3dPoint m_surfaceAt;
    std::shared_ptr<const ON_Curve> m_curve;
    bool m_trim = true;
};

Step RailFilletCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Radius) return m_stage = m_back, cont(prompt());
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Radius) {
        if (in.kind == Input::Kind::Enter) return m_stage = m_back, cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > ctx.doc.absoluteTolerance())) return cont(prompt(), "The radius must be a positive number.");
        radius() = *v;
        m_stage = m_back;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "Trim")) m_trim = !m_trim;
        else if (!m_toRail && isOption(in.text, "Radius")) m_back = m_stage, m_stage = Stage::Radius;
        else if (auto v = parseNumber(in.text); !m_toRail && v && *v > ctx.doc.absoluteTolerance()) radius() = *v;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    switch (m_stage) {
    case Stage::Rail: {
        if (in.kind != Input::Kind::Curve || !curveOf(ctx, in.object)) return cont(prompt(), "Click a curve.");
        m_curveId = in.object;
        m_curve.reset(curveOf(ctx, in.object)->DuplicateCurve());
        const auto under = surfacesUnder(ctx, *m_curve);
        if (under.empty()) return cont(prompt(), "That curve does not lie on a surface (use a curve on a surface: Project, Pull, InterpCrvOnSrf).");
        if (under.size() == 1) m_railSurface = under.front(), m_stage = Stage::Surface;
        else m_stage = Stage::RailSurface;
        return cont(prompt());
    }
    case Stage::RailSurface:
        if (in.kind != Input::Kind::Face || !surfaceOf(ctx, in.object)) return cont(prompt(), "Click a single surface.");
        m_railSurface = in.object;
        m_stage = Stage::Surface;
        return cont(prompt());
    case Stage::Surface:
        if (in.kind != Input::Kind::Face || !surfaceOf(ctx, in.object)) return cont(prompt(), "Click a single surface.");
        if (m_toRail) {
            if (ObjectId(in.object) == m_railSurface) return cont(prompt(), "Pick the other surface (not the one the rail lies on).");
            return make(ctx, in.object, in.point);
        }
        m_surface = in.object;
        m_surfaceAt = in.point;
        m_stage = Stage::Curve;
        return cont(prompt());
    case Stage::Curve: {
        if (in.kind != Input::Kind::Curve || !curveOf(ctx, in.object)) return cont(prompt(), "Click a curve.");
        m_curveId = in.object;
        m_curve.reset(curveOf(ctx, in.object)->DuplicateCurve());
        return make(ctx, m_surface, m_surfaceAt);
    }
    default: break;
    }
    return cont(prompt());
}

Step RailFilletCommand::make(CommandContext& ctx, ObjectId surfaceId, const ON_3dPoint& at)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    std::unique_ptr<VariableSrf> v = m_toRail ? VariableSrf::toRail(*surfaceOf(ctx, m_railSurface), *m_curve, *surfaceOf(ctx, surfaceId), at, tol, why)
                                              : VariableSrf::fromCurve(*m_curve, *surfaceOf(ctx, surfaceId), at, tol, why);
    if (!v) return {Step::State::Cancelled, {}, why};
    const std::vector<SrfHandle> handles{{0, radius()}};
    VariableSrfResult r = v->make(handles, VariableKind::Fillet, RailType::RollingBall, 0, m_trim, tol);
    if (!r.surface) return {Step::State::Cancelled, {}, r.why + " Nothing made."};
    const Object* so = ctx.doc.find(surfaceId);
    std::vector<ObjectId> made;
    if (m_trim) {
        if (r.first && m_toRail && ctx.doc.replace(m_railSurface, *r.first)) made.push_back(m_railSurface);
        if (r.second && ctx.doc.replace(surfaceId, *r.second)) made.push_back(surfaceId);
    }
    if (ObjectId id = ctx.doc.add(*r.surface, so ? so->layer : 0)) made.push_back(id);
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, std::string("Fillet made") + (r.why.empty() ? (m_trim ? "; surfaces trimmed." : ".") : ". " + r.why)};
}

// ---------------------------------------------------------------------------------------------------------------------
// ConnectSrf

class ConnectSrfCommand : public Command {
public:
    const char* name() const override { return "ConnectSrf"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_asking) return m_asking = false, cont(prompt());
            return {Step::State::Cancelled, {}, {}};
        }
        if (m_asking) {
            if (in.kind == Input::Kind::Enter) return m_asking = false, cont(prompt());
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || *v < 0) return cont(prompt(), "The radius must be 0 (a sharp corner) or more.");
            radius() = *v;
            m_asking = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Radius")) return m_asking = true, cont(prompt());
            if (auto v = parseNumber(in.text); v && *v >= 0) return radius() = *v, cont(prompt());
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind != Input::Kind::Face || !surfaceOf(ctx, in.object)) return cont(prompt(), "Click a single surface near the edge to extend.");
        if (!m_first) {
            m_first = in.object;
            m_firstAt = in.point;
            return cont(prompt());
        }
        if (ObjectId(in.object) == m_first) return cont(prompt(), "Pick a different surface.");
        const double tol = ctx.doc.absoluteTolerance();
        ConnectSurfacesResult r = connectSurfaces(*surfaceOf(ctx, m_first), m_firstAt, *surfaceOf(ctx, in.object), in.point, radius(), tol);
        if (!r.first || !r.second) return {Step::State::Cancelled, {}, r.why + " Nothing made."};
        if (!ctx.doc.replace(m_first, *r.first) || !ctx.doc.replace(in.object, *r.second))
            return {Step::State::Cancelled, {}, "The connected surfaces are not valid."};
        std::vector<ObjectId> made{m_first, ObjectId(in.object)};
        if (r.fillet)
            if (ObjectId id = ctx.doc.add(*r.fillet, ctx.doc.find(m_first)->layer)) made.push_back(id);
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, r.fillet ? "Surfaces extended, trimmed and filleted." : "Surfaces extended and trimmed to meet."};
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_first) pv.markers = {m_firstAt};
        return pv;
    }

private:
    double& radius() const { return remembered("ConnectSrf", 0.0); }
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking) {
            p.text = "Fillet radius (0: a sharp corner) <" + number(radius()) + ">";
            return p;
        }
        p.text = m_first ? "Select the second surface near the edge to extend" : "Select the first surface near the edge to extend";
        p.pickFaces = true;
        p.options = {{"Radius", number(radius())}};
        return p;
    }
    ObjectId m_first = 0;
    ON_3dPoint m_firstAt;
    bool m_asking = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("VariableFilletSrf", dn::VariableSrfCommand(dn::VariableKind::Fillet))
DN_COMMAND("VariableChamferSrf", dn::VariableSrfCommand(dn::VariableKind::Chamfer))
DN_COMMAND("VariableBlendSrf", dn::VariableSrfCommand(dn::VariableKind::Blend))
DN_COMMAND("VariableOffsetSrf", dn::VariableOffsetSrfCommand())
DN_COMMAND("FilletSrfToRail", dn::RailFilletCommand(true))
DN_COMMAND("FilletSrfCrv", dn::RailFilletCommand(false))
DN_COMMAND("ConnectSrf", dn::ConnectSrfCommand())

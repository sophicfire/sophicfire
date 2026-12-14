// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Sweep1Command.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveFit.h"
#include "core/History.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Rebuild.h"
#include "core/SoftEdit.h"
#include "core/Sweep.h"
#include "core/commands/LeftSelection.h"

namespace dn {

namespace {
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool startsWith(const std::string& typed, const char* name) { return !typed.empty() && std::string(name).rfind(typed, 0) == 0; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// The profiles simplified (batch 19): 1 rebuilt with `points` cubic control points, 2 refitted within `tolerance`.
std::vector<const ON_Curve*> simplifiedProfiles(const std::vector<const ON_Curve*>& cs, int mode, int points, double tolerance,
                                                double docTol, std::vector<std::unique_ptr<ON_Curve>>& kept)
{
    if (mode == 0) return cs;
    std::vector<const ON_Curve*> out;
    for (const ON_Curve* c : cs) {
        std::unique_ptr<ON_Curve> made;
        if (mode == 1) {
            double dev = 0;
            std::string why;
            made = rebuildCurve(*c, points, 3, false, dev, why);
        } else {
            made = std::move(refitToTolerance(*c, tolerance, 3, docTol).curve);
        }
        if (made) kept.push_back(std::move(made)), out.push_back(kept.back().get());
        else out.push_back(c);
    }
    return out;
}

SweepFrame frameFrom(double v) { return v == 1 ? SweepFrame::Roadlike : v == 2 ? SweepFrame::AlignWithSurface : SweepFrame::Freeform; }

// History (docs/commands/history.md): the sweep again; the parents are the rail, then the profiles.
std::vector<std::unique_ptr<ON_Geometry>> sweep1Again(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                      double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    std::vector<const ON_Curve*> cs;
    SweepExtras ex;
    ex.localBlend = r.value("local") != 0;
    for (size_t i = 0; i < parents.size(); ++i) {
        if (const auto* c = ON_Curve::Cast(parents[i])) cs.push_back(c);
        else if (const auto* pt = ON_Point::Cast(parents[i]); pt && !ex.startPoint.IsValid() && r.value("startPoint") != 0 && i == 1)
            ex.startPoint = pt->point;
        else if (pt && i + 1 == parents.size() && r.value("endPoint") != 0) ex.endPoint = pt->point;
    }
    const size_t pts = (ex.startPoint.IsValid() ? 1 : 0) + (ex.endPoint.IsValid() ? 1 : 0);
    if (cs.size() < 2 || cs.size() + pts != parents.size()) {
        why = "the rail and profiles must be curves";
        return out;
    }
    std::vector<std::unique_ptr<ON_Curve>> kept;
    const std::vector<const ON_Curve*> profiles = simplifiedProfiles(std::vector<const ON_Curve*>(cs.begin() + 1, cs.end()),
                                                                    int(r.value("simplify")), int(r.value("rebuildPoints", 10)),
                                                                    r.value("refitTolerance", 0.01), tol, kept);
    SweepResult s = sweep1(*cs[0], profiles, frameFrom(r.value("frame")), r.value("closed") != 0, r.point("up") - ON_3dPoint::Origin,
                           tol, 0.01, &ex);
    if (!s.brep) {
        why = s.error;
        return out;
    }
    out.push_back(std::move(s.brep));
    return out;
}
}  // namespace

bool Sweep1Command::railClosed(const CommandContext& ctx) const
{
    const Object* o = ctx.doc.find(m_rail);
    const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    return c && c->IsClosed();
}

Prompt Sweep1Command::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Rail:
        p.text = "Select the rail";
        p.pickCurve = true;
        return p;
    case Stage::Profiles:
        p.text = "Select cross-section curves (and a point to start or end at). Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Surface:
        p.text = "Select the surface to align with";
        p.pickFaces = true;
        return p;
    case Stage::Options: {
        if (m_asking == 1) {
            p.text = "Control points for each cross-section (Rebuild)";
            return p;
        }
        if (m_asking == 2) {
            p.text = "Refit tolerance";
            return p;
        }
        p.text = "Press Enter to make the surface";
        p.options = {{"Frame", m_frame == SweepFrame::Freeform ? "Freeform" : m_frame == SweepFrame::Roadlike ? "Roadlike" : "AlignWithSurface"}};
        if (m_frame == SweepFrame::Roadlike) p.options.push_back({"RoadlikeAxis", m_roadAxis == 0 ? "Top" : m_roadAxis == 1 ? "Front" : "Right"});
        p.options.push_back({"ShapeBlending", m_localBlend ? "Local" : "Global"});
        p.options.push_back({"Simplify", m_simplify == 0 ? "None" : m_simplify == 1 ? "Rebuild" : "Refit"});
        if (m_simplify == 1) p.options.push_back({"RebuildPoints", std::to_string(m_rebuildPoints)});
        if (m_simplify == 2) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", m_refitTolerance);
            p.options.push_back({"RefitTolerance", buf});
        }
        return p;
    }
    }
    return p;
}

Step Sweep1Command::start(CommandContext& ctx, const std::string&)
{
    // One curve chosen beforehand is the rail.
    const auto sel = ctx.doc.selected();
    if (sel.size() == 1)
        if (const Object* o = ctx.doc.find(sel[0]); o && ON_Curve::Cast(o->geometry.get())) {
            // Card 37B (a_fluid_07): a curve the last command made or changed and left selected (an arc just drawn and
            // turned square to the path) is not taken for the rail unasked: it is more often the cross-section. The rail
            // is asked for; the curve stays selected and is taken as the cross-section at the next prompt's Enter.
            // Card 59E-1: the same rule for SubDSweep1 and SubDSweep2's paths (LeftSelection.h).
            if (leftSelectedByLastCommand(ctx.doc, sel[0])) {
                m_kept = sel[0];
                return cont(prompt(), "Curve " + std::to_string(sel[0]) +
                                          " is still selected from the last command: it is not taken for the rail. Pick the rail; "
                                          "curve " + std::to_string(sel[0]) + " stays selected as a cross-section.");
            }
            m_rail = sel[0];
            ctx.doc.clearSelection();
            m_stage = Stage::Profiles;
            return cont(prompt(), "Rail: curve " + std::to_string(sel[0]) + " (selected before Sweep1).");
        }
    if (m_stage == Stage::Rail) ctx.doc.clearSelection();
    return cont(prompt());
}

ON_3dVector Sweep1Command::up(const CommandContext& ctx) const
{
    return m_roadAxis == 1 ? ctx.cplane.yaxis : m_roadAxis == 2 ? ctx.cplane.xaxis : ctx.cplane.zaxis;
}

Step Sweep1Command::takeProfiles(CommandContext& ctx)
{
    m_profiles.clear();
    std::vector<ObjectId> points;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); id != m_rail && o && ON_Curve::Cast(o->geometry.get())) m_profiles.push_back(id);
        else if (o && ON_Point::Cast(o->geometry.get())) points.push_back(id);
    if (m_profiles.empty()) return cont(prompt(), "Select at least one cross-section curve.");
    if (points.size() > 2) return cont(prompt(), "A sweep can start and end at a point: select at most two points.");
    // Points (batch 19): each to the end of the rail it is nearer.
    m_startPoint = m_endPoint = 0;
    const auto* rail = ON_Curve::Cast(ctx.doc.find(m_rail)->geometry.get());
    for (ObjectId id : points) {
        const ON_3dPoint q = ON_Point::Cast(ctx.doc.find(id)->geometry.get())->point;
        const bool atStart = q.DistanceTo(rail->PointAtStart()) <= q.DistanceTo(rail->PointAtEnd());
        ObjectId& slot = atStart ? m_startPoint : m_endPoint;
        if (slot) return cont(prompt(), "Put the points at different ends of the rail.");
        slot = id;
    }
    // A closed rail with one section closes up by default.
    m_closed = railClosed(ctx) && m_profiles.size() == 1 && points.empty();
    m_stage = Stage::Options;
    return options(ctx);
}

Step Sweep1Command::options(CommandContext& ctx, std::string msg)
{
    std::vector<const ON_Curve*> profiles;
    for (ObjectId id : m_profiles) profiles.push_back(ON_Curve::Cast(ctx.doc.find(id)->geometry.get()));
    std::vector<std::unique_ptr<ON_Curve>> kept;
    profiles = simplifiedProfiles(profiles, m_simplify, m_rebuildPoints, m_refitTolerance, ctx.doc.absoluteTolerance(), kept);
    const auto* rail = ON_Curve::Cast(ctx.doc.find(m_rail)->geometry.get());
    SweepExtras ex;
    ex.localBlend = m_localBlend;
    if (const Object* o = m_startPoint ? ctx.doc.find(m_startPoint) : nullptr) ex.startPoint = ON_Point::Cast(o->geometry.get())->point;
    if (const Object* o = m_endPoint ? ctx.doc.find(m_endPoint) : nullptr) ex.endPoint = ON_Point::Cast(o->geometry.get())->point;
    std::shared_ptr<const ON_Brep> surface;
    if (const Object* o = m_frame == SweepFrame::AlignWithSurface && m_surface ? ctx.doc.find(m_surface) : nullptr)
        if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
            surface = std::make_shared<ON_Brep>(*b);
            ex.surfaceNormal = [surface](const ON_3dPoint& p) { return surfaceNormalNear(*surface, p); };
        }
    SweepResult r = sweep1(*rail, profiles, m_frame, m_closed, up(ctx), ctx.doc.absoluteTolerance(), 0.01, &ex);
    m_result = std::shared_ptr<const ON_Brep>(r.brep.release());
    if (!m_result && msg.empty()) msg = r.error;
    Prompt p = prompt();
    if (railClosed(ctx)) p.options.push_back({"Closed", m_closed ? "Yes" : "No"});
    return cont(p, msg);
}

Step Sweep1Command::make(CommandContext& ctx)
{
    if (!m_result) return options(ctx, "The sweep could not be made with these curves and options.");
    const Object* rail = ctx.doc.find(m_rail);
    const ON_Plane frame = ctx.doc.find(m_profiles[0])->frame;  // the first section's direction
    const ObjectId id = ctx.doc.add(*m_result, rail->layer, &frame);
    ctx.doc.clearSelection();
    HistoryRecord h;  // docs/commands/history.md
    h.command = "Sweep1";
    h.values = {{"frame", m_frame == SweepFrame::Roadlike ? 1 : 0}, {"closed", m_closed ? 1 : 0}, {"local", m_localBlend ? 1 : 0},
                {"simplify", m_simplify}, {"rebuildPoints", m_rebuildPoints}, {"refitTolerance", m_refitTolerance},
                {"startPoint", m_startPoint ? 1 : 0}, {"endPoint", m_endPoint ? 1 : 0}};
    h.points["up"] = ON_3dPoint::Origin + up(ctx);
    std::vector<ObjectId> parents = {m_rail};
    if (m_startPoint) parents.push_back(m_startPoint);
    parents.insert(parents.end(), m_profiles.begin(), m_profiles.end());
    if (m_endPoint) parents.push_back(m_endPoint);
    // AlignWithSurface follows a surface that is not among the parents: no history then.
    const bool canRecord = m_frame != SweepFrame::AlignWithSurface;
    const std::string recorded = canRecord && recordHistory(ctx.doc, {id}, parents, h) ? " History recorded." : "";
    return {Step::State::Done, {}, (m_result->m_F.Count() == 1 ? "1 surface made." : "1 polysurface made.") + recorded};
}

Step Sweep1Command::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Rail:
        if (in.kind == Input::Kind::Curve && in.object) {
            const Object* o = ctx.doc.find(in.object);
            if (!o || !ON_Curve::Cast(o->geometry.get())) return cont(prompt(), "The rail must be a curve.");
            m_rail = in.object;
            m_stage = Stage::Profiles;
            if (m_kept && ctx.doc.isSelected(m_kept) && m_kept != m_rail)  // card 37B
                return cont(prompt(), "Rail: curve " + std::to_string(m_rail) + ". Curve " + std::to_string(m_kept) +
                                          " is selected as a cross-section: press Enter to use it, or select others.");
            if (m_kept == m_rail) ctx.doc.select(m_rail, false);
            return cont(prompt());
        }
        return cont(prompt(), "Pick a curve for the rail.");
    case Stage::Profiles:
        if (in.kind == Input::Kind::Enter) return takeProfiles(ctx);
        return cont(prompt(), "Select cross-section curves, then press Enter.");
    case Stage::Surface:
        if (in.kind == Input::Kind::Face && in.object) {
            const Object* o = ctx.doc.find(in.object);
            if (!o || !ON_Brep::Cast(o->geometry.get())) return cont(prompt(), "Pick a surface or polysurface.");
            m_surface = in.object;
            m_frame = SweepFrame::AlignWithSurface;
            m_stage = Stage::Options;
            return options(ctx);
        }
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Options;
            return options(ctx);
        }
        return cont(prompt(), "Pick the surface the rail lies on.");
    case Stage::Options:
        if (m_asking) {
            if (in.kind == Input::Kind::Enter) {
                m_asking = 0;
                return options(ctx);
            }
            const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!n) return cont(prompt(), "Type a number.");
            if (m_asking == 1) {
                if (*n < 4 || *n > 1000) return cont(prompt(), "The point count must be from 4 to 1000.");
                m_rebuildPoints = int(std::lround(*n));
            } else {
                if (*n <= 0) return cont(prompt(), "The tolerance must be more than zero.");
                m_refitTolerance = *n;
            }
            m_asking = 0;
            return options(ctx);
        }
        if (in.kind == Input::Kind::Enter) return make(ctx);
        if (in.kind == Input::Kind::Text) {
            const std::string t = lower(in.text);
            if (startsWith(t, "frame")) {
                // Freeform -> Roadlike -> AlignWithSurface (asks for the surface) -> Freeform
                if (m_frame == SweepFrame::Freeform) m_frame = SweepFrame::Roadlike;
                else if (m_frame == SweepFrame::Roadlike) {
                    m_stage = Stage::Surface;
                    return cont(prompt());
                } else m_frame = SweepFrame::Freeform;
                return options(ctx);
            }
            if (startsWith(t, "alignwithsurface")) {
                m_stage = Stage::Surface;
                return cont(prompt());
            }
            if (startsWith(t, "roadlikeaxis") && m_frame == SweepFrame::Roadlike && t.size() > 8) {
                m_roadAxis = (m_roadAxis + 1) % 3;
                return options(ctx);
            }
            if (startsWith(t, "top") || startsWith(t, "front") || startsWith(t, "right")) {
                m_frame = SweepFrame::Roadlike;
                m_roadAxis = startsWith(t, "top") ? 0 : startsWith(t, "front") ? 1 : 2;
                return options(ctx);
            }
            if (startsWith(t, "shapeblending")) {
                m_localBlend = !m_localBlend;
                return options(ctx);
            }
            if (startsWith(t, "local") || startsWith(t, "global")) {
                m_localBlend = startsWith(t, "local");
                return options(ctx);
            }
            if (startsWith(t, "simplify")) {
                m_simplify = (m_simplify + 1) % 3;
                return options(ctx);
            }
            if (startsWith(t, "none")) {
                m_simplify = 0;
                return options(ctx);
            }
            if (t.size() > 7 && startsWith(t, "rebuildpoints") && m_simplify == 1) {
                m_asking = 1;
                return cont(prompt());
            }
            if (t.size() > 5 && startsWith(t, "refittolerance") && m_simplify == 2) {
                m_asking = 2;
                return cont(prompt());
            }
            if (startsWith(t, "rebuild") || startsWith(t, "refit")) {
                m_simplify = startsWith(t, "rebuild") ? 1 : 2;
                return options(ctx);
            }
            if (startsWith(t, "freeform")) {
                m_frame = SweepFrame::Freeform;
                return options(ctx);
            }
            if (startsWith(t, "roadlike")) {
                m_frame = SweepFrame::Roadlike;
                return options(ctx);
            }
            if (startsWith(t, "closed") && railClosed(ctx)) {
                if (!m_closed && (m_startPoint || m_endPoint)) return options(ctx, "A sweep to a point cannot be closed.");
                m_closed = !m_closed;
                return options(ctx);
            }
        }
        return options(ctx, "Press Enter, or choose Frame or Closed.");
    }
    return cont(prompt());
}

Preview Sweep1Command::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage == Stage::Profiles) {
        // The picked rail stays highlighted while the cross-sections are chosen.
        if (const Object* o = ctx.doc.find(m_rail))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
                pv.highlight = true;
            }
        return pv;
    }
    if (m_stage != Stage::Options || !m_result) return pv;
    pv.shapes = wireframe(*m_result);
    return pv;
}

}  // namespace dn

DN_HISTORY("Sweep1", dn::sweep1Again)

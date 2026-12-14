// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LoftCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

#include "core/DivideCreases.h"
#include "core/History.h"
#include "core/Measure.h"
#include "core/CurveFit.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Rebuild.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool startsWith(const std::string& typed, const char* name) { return !typed.empty() && std::string(name).rfind(typed, 0) == 0; }

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// What Loft adds: the surface divided along its creases (a polyline's corners) into faces of a polysurface, as Rhino
// does, so it explodes into its sides (the user, 2026-11-15: a loft of rectangles would not explode into four surfaces).
std::unique_ptr<ON_Brep> divided(const ON_Brep& b, double tol)
{
    CreaseResult split = divideAlongCreases(b, false, ON_PI / 180.0, tol);
    return split.brep ? std::move(split.brep) : std::make_unique<ON_Brep>(b);
}

// The sections simplified as Simplify asks (batch 19): rebuilt with `points` control points (cubic), or refitted within
// `tolerance`; a section that cannot be is used as it is. `kept` owns the new curves.
std::vector<const ON_Curve*> simplified(const std::vector<const ON_Curve*>& cs, int mode, int points, double tolerance, double docTol,
                                        std::vector<std::unique_ptr<ON_Curve>>& kept)
{
    if (mode == 0 || mode == 3) return cs;  // 3, Auto: autoStructured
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
        if (made) {
            kept.push_back(std::move(made));
            out.push_back(kept.back().get());
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// Card 59E-1: Simplify=Auto, the sections brought to one structure (core/Loft.h, oneStructure), owned by `kept`; the
// seams to loft them with then natural (they are lined up already). Unchanged when they are kept as drawn.
std::vector<const ON_Curve*> autoStructured(const std::vector<const ON_Curve*>& cs, double tol, const SeamControl& seams, SeamControl& use,
                                            std::vector<std::unique_ptr<ON_Curve>>& kept, OneStructure* info = nullptr)
{
    use = seams;
    OneStructure os = oneStructure(cs, oneStructureDeviation(cs, tol), &seams);
    std::vector<const ON_Curve*> out = cs;
    if (!os.curves.empty()) {
        out.clear();
        for (auto& c : os.curves) {
            out.push_back(c.get());
            kept.push_back(std::move(c));
        }
        use = SeamControl{};
        use.natural = true;
    }
    if (info) *info = std::move(os);
    return out;
}

LoftStyle styleFrom(double v)
{
    // History keeps the style as a number: 0 Normal, 1 Straight, then the batch 19 styles in their enum order.
    switch (int(v)) {
    case 1: return LoftStyle::Straight;
    case 2: return LoftStyle::Loose;
    case 3: return LoftStyle::Tight;
    case 4: return LoftStyle::Uniform;
    case 5: return LoftStyle::Developable;
    default: return LoftStyle::Normal;
    }
}

// History (docs/commands/history.md): the loft again from its sections as they are now.
std::vector<std::unique_ptr<ON_Geometry>> loftAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                    double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    std::vector<const ON_Curve*> cs;
    LoftEnds ends;
    for (size_t i = 0; i < parents.size(); ++i) {
        if (const auto* c = ON_Curve::Cast(parents[i])) cs.push_back(c);
        else if (const auto* pt = ON_Point::Cast(parents[i]); pt && i == 0 && r.value("startPoint") != 0) ends.start = pt->point;
        else if (pt && i + 1 == parents.size() && r.value("endPoint") != 0) ends.end = pt->point;
    }
    if (cs.size() + (ends.start.IsValid() ? 1 : 0) + (ends.end.IsValid() ? 1 : 0) != parents.size()) {
        why = "a section is no longer a curve";
        return out;
    }
    std::vector<std::unique_ptr<ON_Curve>> kept;
    cs = simplified(cs, int(r.value("simplify")), int(r.value("rebuildPoints", 10)), r.value("refitTolerance", 0.01), tol, kept);
    SeamControl seams;
    seams.natural = r.value("natural") != 0;
    for (size_t k = 0; k < cs.size(); ++k) {
        seams.seams.push_back(r.point("seam" + std::to_string(k)));
        seams.flip.push_back(r.value("flip" + std::to_string(k)) != 0);
    }
    // Card 34E (docs/commands/ai_freeform.md, 33E gap 13): each section's scale and twist (degrees) in the history, about
    // its centre in its own plane, so set_history_value can change the loft's shape by numbers (the section curves
    // themselves stay as they are; 1 and 0: as drawn).
    for (size_t k = 0; k < cs.size(); ++k) {
        const double sc = r.value("scale" + std::to_string(k), 1), tw = r.value("twist" + std::to_string(k), 0);
        if (sc == 1 && tw == 0) continue;
        if (!(sc > 0)) {
            why = "section " + std::to_string(k) + "'s scale must be more than 0";
            return out;
        }
        ON_3dPoint centre = cs[k]->BoundingBox().Center();
        ON_3dVector normal = ON_3dVector::ZAxis;
        ON_Plane pl;
        if (cs[k]->IsPlanar(&pl, tol)) {
            normal = pl.Normal();
            MassProperties mp;
            if (cs[k]->IsClosed() && curveAreaProperties(*cs[k], tol, mp) && mp.size > 0) centre = mp.centroid();
        }
        const ON_Xform scale = ON_Xform::ScaleTransformation(centre, sc);
        ON_Xform turn;
        turn.Rotation(tw * ON_PI / 180.0, normal, centre);
        const ON_Xform xf = turn * scale;
        std::unique_ptr<ON_Curve> c(cs[k]->DuplicateCurve());
        if (!c || !c->Transform(xf)) {
            why = "section " + std::to_string(k) + " could not be scaled or turned";
            return out;
        }
        if (seams.seams[k].IsValid()) seams.seams[k].Transform(xf);
        cs[k] = c.get();
        kept.push_back(std::move(c));
    }
    SeamControl use = seams;
    if (int(r.value("simplify")) == 3 && styleFrom(r.value("style")) != LoftStyle::Developable) cs = autoStructured(cs, tol, seams, use, kept);
    LoftResult l = loftCurves(cs, styleFrom(r.value("style")), r.value("closed") != 0, tol, &use, &ends);
    if (!l.brep) {
        why = l.error;
        return out;
    }
    out.push_back(divided(*l.brep, tol));
    return out;
}

}  // namespace

Prompt LoftCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select curves to loft, in order. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    if (m_asking == Asking::RebuildPoints) {
        p.text = "Control points for each section (Rebuild)";
        return p;
    }
    if (m_asking == Asking::RefitTolerance) {
        p.text = "Refit tolerance";
        return p;
    }
    p.text = m_flipping ? "Click a curve to turn it round"
                        : "Press Enter to make the surface, or click a curve: a closed one's seam moves there, an open one turns round";
    p.pickCurve = true;
    p.options = {{"Style", loftStyleName(m_style)},
                 {"Closed", m_closed ? "Yes" : "No"},
                 {"Seam", m_seams.natural ? "Natural" : "Auto"},
                 {"FlipDirection", ""},
                 {"ResetSeams", ""},
                 {"Simplify", m_simplify == Simplify::Auto ? "Auto" : m_simplify == Simplify::None ? "None" : m_simplify == Simplify::Rebuild ? "Rebuild" : "Refit"}};
    if (m_simplify == Simplify::Rebuild) p.options.push_back({"RebuildPoints", std::to_string(m_rebuildPoints)});
    if (m_simplify == Simplify::Refit) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", m_refitTolerance);
        p.options.push_back({"RefitTolerance", buf});
    }
    return p;
}

Step LoftCommand::start(CommandContext& ctx, const std::string&)
{
    if (ctx.doc.selected().size() >= 2) return takeCurves(ctx, true);
    return cont(prompt());
}

Step LoftCommand::takeCurves(CommandContext& ctx, bool chosenBefore)
{
    // The order: as picked one by one; when chosen before the command or several at once (a box),
    // along the row in space.
    std::vector<ObjectId> ids, points;
    std::map<long, int> perBatch;
    for (const auto& [id, batch] : ctx.doc.selectionOrder())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) {
            ids.push_back(id);
            ++perBatch[batch];
        } else if (o && ON_Point::Cast(o->geometry.get())) {
            points.push_back(id);  // batch 19: a loft can start and / or end at a point
        }
    if (points.size() > 2) {
        m_stage = Stage::Select;
        return cont(prompt(), "A loft can start and end at a point: select at most two points.");
    }
    if (ids.size() + points.size() < 2 || ids.empty()) {
        m_stage = Stage::Select;
        return cont(prompt(), "Select at least two curves (or a curve and a point).");
    }
    bool oneByOne = !chosenBefore;
    for (const auto& [batch, n] : perBatch) oneByOne = oneByOne && n == 1 && batch >= 0;
    if (!oneByOne) {
        std::vector<const ON_Curve*> cs;
        for (ObjectId id : ids) cs.push_back(ON_Curve::Cast(ctx.doc.find(id)->geometry.get()));
        std::vector<ObjectId> sorted;
        for (size_t i : spatialOrder(cs)) sorted.push_back(ids[i]);
        ids = sorted;
    }
    m_curves = ids;
    // Points go to the ends: each to the end of the row nearer it (two points: the first picked to the first section's
    // end unless the other is nearer there).
    m_startPoint = m_endPoint = 0;
    auto at = [&](ObjectId id) { return ON_Point::Cast(ctx.doc.find(id)->geometry.get())->point; };
    auto centre = [&](ObjectId id) { return ON_Curve::Cast(ctx.doc.find(id)->geometry.get())->BoundingBox().Center(); };
    const ON_3dPoint first = centre(ids.front()), last = centre(ids.back());
    if (points.size() == 1) {
        const bool toStart = ids.size() == 1 || at(points[0]).DistanceTo(first) <= at(points[0]).DistanceTo(last);
        (toStart ? m_startPoint : m_endPoint) = points[0];
    } else if (points.size() == 2) {
        const bool keep = at(points[0]).DistanceTo(first) + at(points[1]).DistanceTo(last) <=
                          at(points[1]).DistanceTo(first) + at(points[0]).DistanceTo(last);
        m_startPoint = keep ? points[0] : points[1];
        m_endPoint = keep ? points[1] : points[0];
    }
    if ((m_startPoint || m_endPoint) && m_closed) m_closed = false;
    m_seams = SeamControl{};
    m_seams.seams.assign(ids.size(), ON_3dPoint::UnsetPoint);
    m_seams.flip.assign(ids.size(), 0);
    m_stage = Stage::Options;
    return options(ctx);
}

LoftEnds LoftCommand::ends(const CommandContext& ctx) const
{
    LoftEnds e;
    if (const Object* o = m_startPoint ? ctx.doc.find(m_startPoint) : nullptr)
        if (const auto* p = ON_Point::Cast(o->geometry.get())) e.start = p->point;
    if (const Object* o = m_endPoint ? ctx.doc.find(m_endPoint) : nullptr)
        if (const auto* p = ON_Point::Cast(o->geometry.get())) e.end = p->point;
    return e;
}

Step LoftCommand::options(CommandContext& ctx, std::string msg)
{
    std::vector<const ON_Curve*> cs;
    for (ObjectId id : m_curves) cs.push_back(ON_Curve::Cast(ctx.doc.find(id)->geometry.get()));
    std::vector<std::unique_ptr<ON_Curve>> kept;
    cs = simplified(cs, int(m_simplify), m_rebuildPoints, m_refitTolerance, ctx.doc.absoluteTolerance(), kept);
    SeamControl use = m_seams;
    m_autoPoints = 0;
    m_autoDeviation = m_autoLimit = 0;
    m_autoJoined = false;
    if (m_simplify == Simplify::Auto && m_style != LoftStyle::Developable) {
        OneStructure info;
        m_autoLimit = oneStructureDeviation(cs, ctx.doc.absoluteTolerance());
        cs = autoStructured(cs, ctx.doc.absoluteTolerance(), m_seams, use, kept, &info);
        if (info.points > 0) {
            m_autoPoints = info.points;
            m_autoDeviation = info.deviation;
            m_autoJoined = info.joinToJoin;
        }
    }
    const LoftEnds e = ends(ctx);
    LoftResult r = loftCurves(cs, m_style, m_closed, ctx.doc.absoluteTolerance(), &use, &e);
    m_result = std::shared_ptr<const ON_Brep>(r.brep.release());
    m_refitDeviation = r.refitDeviation;  // batch 34B
    // Each section's start (a closed one's seam) and which way it runs, as matched.
    m_seamMarks.clear();
    std::vector<ON_NurbsCurve> matched;
    std::string why;
    if (matchSections(cs, matched, why, &use))
        for (const auto& c : matched) m_seamMarks.push_back({c.PointAtStart(), c.TangentAt(c.Domain().Min())});
    if (!m_result && msg.empty()) msg = r.error;
    return cont(prompt(), msg);
}

Step LoftCommand::make(CommandContext& ctx)
{
    if (!m_result) return options(ctx, "The surface could not be made with these curves and options.");
    const Object* first = ctx.doc.find(m_curves[0]);
    const ON_Plane frame = first->frame;  // the surface takes the first section's direction
    const std::unique_ptr<ON_Brep> made = divided(*m_result, ctx.doc.absoluteTolerance());
    const ObjectId id = ctx.doc.add(*made, first->layer, &frame);
    ctx.doc.clearSelection();
    // History: the sections and options, so the surface follows the sections (docs/commands/history.md).
    HistoryRecord h;
    h.command = "Loft";
    const int styleCode = m_style == LoftStyle::Straight ? 1 : m_style == LoftStyle::Loose ? 2 : m_style == LoftStyle::Tight ? 3
                        : m_style == LoftStyle::Uniform ? 4 : m_style == LoftStyle::Developable ? 5 : 0;
    h.values = {{"style", styleCode}, {"closed", m_closed ? 1 : 0}, {"natural", m_seams.natural ? 1 : 0},
                {"simplify", int(m_simplify)}, {"rebuildPoints", m_rebuildPoints}, {"refitTolerance", m_refitTolerance},
                {"startPoint", m_startPoint ? 1 : 0}, {"endPoint", m_endPoint ? 1 : 0}};
    for (size_t k = 0; k < m_curves.size(); ++k) {
        if (k < m_seams.seams.size()) h.points["seam" + std::to_string(k)] = m_seams.seams[k];
        if (k < m_seams.flip.size()) h.values["flip" + std::to_string(k)] = m_seams.flip[k] ? 1 : 0;
        // Card 34E: values to change through set_history_value: each section's scale and twist (degrees) about its centre.
        h.values["scale" + std::to_string(k)] = 1;
        h.values["twist" + std::to_string(k)] = 0;
    }
    std::vector<ObjectId> parents;
    if (m_startPoint) parents.push_back(m_startPoint);
    parents.insert(parents.end(), m_curves.begin(), m_curves.end());
    if (m_endPoint) parents.push_back(m_endPoint);
    const std::string recorded = recordHistory(ctx.doc, {id}, parents, h) ? " History recorded." : "";
    if (made->m_F.Count() > 1) {
        // N-G2: say why truly: corners in the sections, or (smooth sections) where the surface still bends sharply.
        std::vector<const ON_Curve*> cs;
        for (ObjectId cid : m_curves)
            if (const Object* o = ctx.doc.find(cid)) cs.push_back(ON_Curve::Cast(o->geometry.get()));
        const std::string where = sectionsHaveCorners(cs) ? "divided at the sections' corners" : "divided where the surface bends sharply";
        return {Step::State::Done, {}, "1 polysurface made (" + std::to_string(made->m_F.Count()) + " faces, " + where + ")." + recorded};
    }
    // Batch 34B (gap 4): chained sections refitted so the surface does not fold at their joins: said, with how far.
    std::string refit;
    if (m_autoPoints > 0 && m_autoJoined)
        refit = " The sections were brought to one structure first: matched piece to piece (each closed one's seam at a join, their "
                "pieces spread alike; exact, " + std::to_string(m_autoPoints) + " control points each): Simplify=None lofts them as drawn.";
    else if (m_autoPoints > 0)
        refit = " The sections were brought to one structure first (cubic, " + std::to_string(m_autoPoints) + " control points each, within " +
                lengthText(ctx.doc, m_autoDeviation, 4) + " of yours; the limit " + lengthText(ctx.doc, m_autoLimit, 4) +
                ", a hundred-thousandth of the longest): Simplify=None lofts them as drawn.";
    else if (m_refitDeviation > 0)
        refit = " The sections are chains of pieces whose joins do not line up: refitted as smooth curves within " +
                lengthText(ctx.doc, m_refitDeviation, 4) + " so the surface is one smooth face (Simplify=Rebuild sets the points yourself).";
    // Card 59E-1: what Style=Loose gives, said with the number (a_fluid_10: it was not clear).
    std::string loose;
    if (m_style == LoftStyle::Loose && m_curves.size() > 2) {
        std::vector<const ON_Curve*> cs;
        for (ObjectId cid : m_curves)
            if (const Object* o = ctx.doc.find(cid)) cs.push_back(ON_Curve::Cast(o->geometry.get()));
        loose = " Loose: the surface passes through the first and last sections only; the inner ones pull it like control points "
                "(it lies up to " + lengthText(ctx.doc, innerSectionsMiss(*made, cs), 4) + " off them; Style=Normal passes through every one).";
    }
    return {Step::State::Done, {}, "1 surface made." + refit + loose + recorded};
}

Step LoftCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
            return takeCurves(ctx, false);
        }
        return cont(prompt(), "Select curves in a viewport, then press Enter.");
    }
    if (m_asking != Asking::None) {
        if (in.kind == Input::Kind::Enter) {
            m_asking = Asking::None;
            return cont(prompt());
        }
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n) return cont(prompt(), "Type a number.");
        if (m_asking == Asking::RebuildPoints) {
            if (*n < 4 || *n > 1000) return cont(prompt(), "The point count must be from 4 to 1000.");
            m_rebuildPoints = int(std::lround(*n));
        } else {
            if (*n <= 0) return cont(prompt(), "The tolerance must be more than zero.");
            m_refitTolerance = *n;
        }
        m_asking = Asking::None;
        return options(ctx);
    }
    if (in.kind == Input::Kind::Enter) return make(ctx);
    // A click on one of the sections: its seam to the clicked point (closed), or turned round (open, or FlipDirection).
    if (in.kind == Input::Kind::Curve || in.kind == Input::Kind::Point) {
        const auto it = std::find(m_curves.begin(), m_curves.end(), in.object);
        if (in.kind != Input::Kind::Curve || it == m_curves.end()) return cont(prompt(), "Click one of the curves being lofted.");
        const size_t k = size_t(it - m_curves.begin());
        const auto* c = ON_Curve::Cast(ctx.doc.find(in.object)->geometry.get());
        if (m_flipping || !c->IsClosed()) {
            m_seams.flip[k] = !m_seams.flip[k];
            m_flipping = false;
            return options(ctx, "Curve " + std::to_string(k + 1) + " turned round.");
        }
        m_seams.seams[k] = in.point;  // on the curve already (the nearest point of it is taken when matching)
        return options(ctx, "Seam of curve " + std::to_string(k + 1) + " moved.");
    }
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (startsWith(t, "seam")) {
            m_seams.natural = !m_seams.natural;
            return options(ctx);
        }
        if (startsWith(t, "auto")) {
            m_seams.natural = false;
            return options(ctx);
        }
        if (startsWith(t, "natural")) {
            m_seams.natural = true;
            return options(ctx);
        }
        if (startsWith(t, "flipdirection") || startsWith(t, "flip")) {
            m_flipping = true;
            return cont(prompt());
        }
        if (startsWith(t, "resetseams")) {
            std::fill(m_seams.seams.begin(), m_seams.seams.end(), ON_3dPoint::UnsetPoint);
            std::fill(m_seams.flip.begin(), m_seams.flip.end(), 0);
            m_seams.natural = false;
            return options(ctx, "Seams worked out again.");
        }
        if (startsWith(t, "style")) {
            m_style = nextLoftStyle(m_style);
            return options(ctx);
        }
        for (LoftStyle st : {LoftStyle::Normal, LoftStyle::Straight, LoftStyle::Loose, LoftStyle::Tight, LoftStyle::Uniform,
                             LoftStyle::Developable})
            if (startsWith(t, lower(loftStyleName(st)).c_str())) {
                m_style = st;
                return options(ctx);
            }
        if (startsWith(t, "simplify")) {
            // Auto (the default), Rebuild, Refit, None, Auto: one press still gives Rebuild, as when None was the default.
            m_simplify = m_simplify == Simplify::Auto ? Simplify::Rebuild : m_simplify == Simplify::Rebuild ? Simplify::Refit
                       : m_simplify == Simplify::Refit ? Simplify::None : Simplify::Auto;
            return options(ctx);
        }
        if (startsWith(t, "none")) {
            m_simplify = Simplify::None;
            return options(ctx);
        }
        if (t.size() > 7 && startsWith(t, "rebuildpoints") && m_simplify == Simplify::Rebuild) {
            m_asking = Asking::RebuildPoints;
            return cont(prompt());
        }
        if (t.size() > 5 && startsWith(t, "refittolerance") && m_simplify == Simplify::Refit) {
            m_asking = Asking::RefitTolerance;
            return cont(prompt());
        }
        if (startsWith(t, "rebuild")) {
            m_simplify = Simplify::Rebuild;
            return options(ctx);
        }
        if (startsWith(t, "refit")) {
            m_simplify = Simplify::Refit;
            return options(ctx);
        }
        if (startsWith(t, "closed")) {
            if (!m_closed && (m_startPoint || m_endPoint)) return cont(prompt(), "A loft to a point cannot be closed.");
            if (!m_closed && m_curves.size() < 3) return cont(prompt(), "Closed needs at least three curves.");
            m_closed = !m_closed;
            return options(ctx);
        }
    }
    return cont(prompt(), "Press Enter, click a curve, or choose an option.");
}

Preview LoftCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Options || !m_result) return pv;
    pv.shapes = wireframe(*m_result);
    // The seams as dots, each with an arrow the way its section runs.
    for (const auto& [at, dir] : m_seamMarks) {
        pv.dots.push_back(at);
        pv.arrows.push_back({at, dir});
    }
    return pv;
}

}  // namespace dn

DN_HISTORY("Loft", dn::loftAgain)

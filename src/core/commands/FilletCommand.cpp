// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FilletCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Fillet.h"
#include "core/PointInput.h"

namespace dn {

namespace {

double s_radius = 1.0;
double s_distance[2] = {1.0, 1.0};  // Chamfer's, kept apart from the radius (docs/commands/chamfer_curves.md)

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && std::string(name).rfind(t, 0) == 0;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const ON_PolylineCurve* polylineOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_PolylineCurve::Cast(o->geometry.get()) : nullptr;
}

ON_Line segmentOf(const ON_Polyline& pl, int i) { return ON_Line(pl[i], pl[i + 1]); }

// A closed curve (not a polyline or polycurve) in a fillet: the piece taking part, most of the loop centred on the click,
// so that the fillet's own extending of it never wraps round onto itself (a circle: an arc of 300 degrees, whose
// extension is kept short). `n` is its NURBS form (its seam moved).
std::unique_ptr<ON_Curve> loopPiece(const ON_Curve& c, ON_NurbsCurve& n, const ON_3dPoint& at)
{
    if (const auto* ac = ON_ArcCurve::Cast(&c); ac && ac->IsCircle()) {
        const ON_Circle& circle = ac->m_arc;
        double u = 0, v = 0;
        circle.Plane().ClosestPointTo(at, &u, &v);
        const double a = std::atan2(v, u), half = 150.0 * ON_PI / 180.0;
        ON_Arc arc;
        if (!arc.Create(circle, ON_Interval(a - half, a + half))) return nullptr;
        return std::make_unique<ON_ArcCurve>(arc);
    }
    const ON_Interval d = n.Domain();
    double t = closestParameter(n, at) + 0.5 * d.Length();
    if (t > d.Max()) t -= d.Length();
    n.ChangeClosedCurveSeam(t);
    const ON_Interval d2 = n.Domain();
    auto open = std::make_unique<ON_NurbsCurve>(n);
    const double e = 0.15 * d2.Length();
    if (!open->Trim(ON_Interval(d2.Min() + e, d2.Max() - e))) return nullptr;
    return open;
}

}  // namespace

Preview FilletCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_first || !ctx.curveUnderCursor || ctx.curveUnderCursor->second != -1 || !cursor.IsValid()) return pv;
    const ObjectId second = ObjectId(ctx.curveUnderCursor->first);
    if (second == m_first->id) return pv;
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    const auto pick = resolve(ctx, Input::pickedCurve(second, cursor), why);
    if (!pick) return pv;
    // Each as the piece taking part (an open curve whole, or its first or last segment) and the point on its kept side.
    auto part = [&](const Pick& p, std::unique_ptr<ON_Curve>& seg, ON_3dPoint& keep) {
        const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(p.id)->geometry.get());
        if (!c) return false;
        if (c->IsClosed() && !ON_PolyCurve::Cast(c) && !ON_PolylineCurve::Cast(c)) {
            ON_NurbsCurve n;
            if (!c->GetNurbForm(n) || !(seg = loopPiece(*c, n, p.at))) return false;
            keep = p.at;
            return true;
        }
        if (c->IsClosed()) return false;
        auto segs = explodeCurve(*c, tol);
        if (segs.empty()) return false;
        const int last = int(segs.size()) - 1;
        if (last == 0) {
            seg = std::move(segs[0]);
            keep = p.at;
            return true;
        }
        if (p.segment != 0 && p.segment != last) return false;
        keep = p.segment == 0 ? segs[0]->PointAtEnd() : segs[size_t(last)]->PointAtStart();
        seg = std::move(segs[size_t(p.segment)]);
        return true;
    };
    std::unique_ptr<ON_Curve> a, b;
    ON_3dPoint ka, kb;
    if (!part(*m_first, a, ka) || !part(*pick, b, kb)) return pv;
    const ON_3dPoint near = 0.5 * (m_first->at + cursor);
    CurveCorner r = m_chamfer ? chamferCurves(*a, ka, *b, kb, near, s_distance[0], s_distance[1], tol)
                              : filletCurves(*a, ka, *b, kb, near, s_radius, tol);
    if (!r.ok()) return pv;
    if (r.link) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.link.release()));
    if (m_trim) {
        if (r.a) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.a.release()));
        if (r.b) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.b.release()));
    }
    pv.highlight = true;
    return pv;
}

double FilletCommand::lastRadius() { return s_radius; }
void FilletCommand::setLastRadius(double r) { s_radius = r; }

Prompt FilletCommand::prompt() const
{
    Prompt p;
    if (m_askRadius) {
        p.text = "Fillet radius";
        return p;
    }
    if (m_askDistance) {
        p.text = m_askDistance == 1 ? "First chamfer distance" : "Second chamfer distance";
        return p;
    }
    const std::string v = m_chamfer ? "chamfer" : "fillet";
    p.text = m_first ? "Select second curve to " + v : "Select first curve to " + v;
    p.pickCurve = true;
    p.curveUnderCursor = bool(m_first);  // the preview shows the corner the curve under the cursor would give
    if (m_chamfer)
        p.options = {{"Distance1", number(s_distance[0])}, {"Distance2", number(s_distance[1])}, {"Join", m_join ? "Yes" : "No"},
                     {"Trim", m_trim ? "Yes" : "No"}};
    else
        p.options = {{"Radius", number(s_radius)}, {"Join", m_join ? "Yes" : "No"}, {"Trim", m_trim ? "Yes" : "No"}};
    p.options.push_back({"Repeat", m_repeat ? "Yes" : "No"});
    return p;
}

LineFilletResult FilletCommand::corner(const ON_Line& a, const ON_3dPoint& keepA, const ON_Line& b, const ON_3dPoint& keepB,
                                   bool firstIsA, double tol) const
{
    if (!m_chamfer) return filletLines({a, keepA}, {b, keepB}, s_radius, tol);
    const double da = s_distance[firstIsA ? 0 : 1], db = s_distance[firstIsA ? 1 : 0];
    return chamferLines({a, keepA}, {b, keepB}, da, db, tol);
}

std::string FilletCommand::tooLarge(const CommandContext& ctx, const LineFilletResult& r, bool firstIsA) const
{
    if (!m_chamfer) return "The radius is too large; at most " + lengthText(ctx.doc, r.maxRadius) + ".";
    const double first = r.maxDistance[firstIsA ? 0 : 1], second = r.maxDistance[firstIsA ? 1 : 0];
    return "The distance is too large; at most " + lengthText(ctx.doc, first) + " on the first curve and " +
           lengthText(ctx.doc, second) + " on the second.";
}

Step FilletCommand::start(CommandContext& ctx, const std::string& args)
{
    m_repeat = lower(args).find("repeat") != std::string::npos;  // the button's right click, "Repeat"
    ctx.doc.clearSelection();  // the first picked curve is highlighted by selecting it
    return cont(prompt());
}

Step FilletCommand::done(CommandContext& ctx, std::string msg)
{
    ctx.doc.clearSelection();
    if (!m_repeat) return {Step::State::Done, {}, std::move(msg)};
    // Repeat: this corner is its own undo step; wait for the next pair.
    if (recordsUndo() && ctx.doc.recording()) {
        ctx.doc.endUndo();
        ctx.doc.beginUndo(name());
    }
    ++m_made;
    m_first.reset();
    return cont(prompt(), std::move(msg));
}

std::optional<FilletCommand::Pick> FilletCommand::resolve(const CommandContext& ctx, const Input& in,
                                                          std::string& why) const
{
    const Object* o = in.object ? ctx.doc.find(in.object) : nullptr;
    if (!o) {
        why = "No curve there; click on a line or polyline.";
        return std::nullopt;
    }
    Pick p{o->id, in.point, 0};
    if (ON_LineCurve::Cast(o->geometry.get())) return p;
    if (const auto* pl = ON_PolylineCurve::Cast(o->geometry.get())) {
        // The segment nearest the click.
        double best = ON_DBL_MAX;
        for (int i = 0; i + 1 < pl->m_pline.Count(); ++i) {
            const ON_Line l = segmentOf(pl->m_pline, i);
            double t = 0;
            l.ClosestPointTo(in.point, &t);
            const double d = l.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(in.point);
            if (d < best) {
                best = d;
                p.segment = i;
            }
        }
        return p;
    }
    const auto* curve = ON_Curve::Cast(o->geometry.get());
    if (!curve) {
        why = "That is not a curve.";
        return std::nullopt;
    }
    if (ON_PolyCurve::Cast(curve)) {
        // The segment nearest the click.
        const auto segs = explodeCurve(*curve, ctx.doc.absoluteTolerance());
        double best = ON_DBL_MAX;
        for (size_t i = 0; i < segs.size(); ++i)
            for (int k = 0; k <= 64; ++k) {
                const double d = segs[i]->PointAt(segs[i]->Domain().ParameterAt(k / 64.0)).DistanceTo(in.point);
                if (d < best) best = d, p.segment = int(i);
            }
    }
    return p;
}

Step FilletCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
        ctx.doc.clearSelection();
        // With Repeat the corners made stay (each was closed as its own undo step); only a half-picked pair is dropped.
        if (m_repeat && m_made > 0 && !m_askRadius && !m_askDistance)
            return {Step::State::Done, {}, std::to_string(m_made) + (m_made == 1 ? " corner made." : " corners made.")};
        return {Step::State::Cancelled, {}, {}};
    }
    const double tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Text && m_chamfer) {
        if (!m_askDistance && isOption(in.text, "distance1")) {
            m_askDistance = 1;
            return cont(prompt());
        }
        if (!m_askDistance && isOption(in.text, "distance2")) {
            m_askDistance = 2;
            return cont(prompt());
        }
        if (auto n = parseNumber(in.text)) {
            // At a distance's prompt it sets that one; at a curve prompt it sets both (an even chamfer).
            if (*n < 0) return cont(prompt(), "The distance must not be negative.");
            if (m_askDistance) s_distance[m_askDistance - 1] = *n;
            else s_distance[0] = s_distance[1] = *n;
            m_askDistance = 0;
            return cont(prompt());
        }
        if (m_askDistance) return cont(prompt(), "Type the distance.");
    }
    if (m_askDistance) return cont(prompt(), "Type the distance.");
    if (in.kind == Input::Kind::Text) {
        if (!m_chamfer && isOption(in.text, "radius") && !m_askRadius) {
            m_askRadius = true;
            return cont(prompt());
        }
        if (isOption(in.text, "join")) {
            m_join = !m_join;
            return cont(prompt());
        }
        if (isOption(in.text, "trim")) {
            m_trim = !m_trim;
            return cont(prompt());
        }
        if (isOption(in.text, "repeat") && !m_askRadius) {
            m_repeat = !m_repeat;
            return cont(prompt());
        }
        if (auto n = !m_chamfer ? parseNumber(in.text) : std::nullopt) {  // a number sets the radius at any prompt
            if (*n < 0) return cont(prompt(), "The radius must not be negative.");
            s_radius = *n;
            m_askRadius = false;
            return cont(prompt());
        }
        return cont(prompt(), m_askRadius ? "Type the radius." : "Click on a curve in a viewport.");
    }
    if (m_askRadius) return cont(prompt(), "Type the radius.");
    // With the curve under the cursor asked for, a click comes as a curve object's "edge" -1.
    Input picked = in;
    if (in.kind == Input::Kind::Edge) {
        if (in.part != -1) return cont(prompt(), "Click on a curve, not a surface's edge.");
        picked = Input::pickedCurve(in.object, in.point);
    }
    if (picked.kind != Input::Kind::Curve) return cont(prompt(), "Click on a curve in a viewport.");

    std::string why;
    auto pick = resolve(ctx, picked, why);
    if (!pick) return cont(prompt(), why);
    if (!m_first) {
        m_first = pick;
        ctx.doc.setSelection({pick->id});
        return cont(prompt());
    }
    auto straight = [&](ObjectId id) {
        const Object* o = ctx.doc.find(id);
        return ON_LineCurve::Cast(o->geometry.get()) || ON_PolylineCurve::Cast(o->geometry.get());
    };
    if (pick->id == m_first->id) {
        if (polylineOf(ctx.doc, pick->id)) return corner(ctx, *m_first, *pick);
        if (ON_PolyCurve::Cast(ctx.doc.find(pick->id)->geometry.get())) return generalCorner(ctx, *m_first, *pick);
        return cont(prompt(), "Pick a different curve.");
    }
    (void)tol;
    if (straight(m_first->id) && straight(pick->id)) return fillet(ctx, *m_first, *pick);
    return general(ctx, *m_first, *pick);
}

Step FilletCommand::corner(CommandContext& ctx, const Pick& first, const Pick& second)
{
    const double tol = ctx.doc.absoluteTolerance();
    const Object* o = ctx.doc.find(first.id);
    const ON_PolylineCurve* plc = ON_PolylineCurve::Cast(o->geometry.get());
    const ON_Polyline& pl = plc->m_pline;
    const int n = pl.Count() - 1;  // segments
    const bool closed = plc->IsClosed();
    int i = std::min(first.segment, second.segment), j = std::max(first.segment, second.segment);
    int a, b;  // a ends at the corner, b starts there
    if (j == i + 1) {
        a = i;
        b = j;
    } else if (closed && i == 0 && j == n - 1) {
        a = j;
        b = i;
    } else {
        return cont(prompt(), "Pick two neighbouring segments of the polyline.");
    }
    const ON_Line la = segmentOf(pl, a), lb = segmentOf(pl, b);
    const bool firstIsA = first.segment == a;
    const LineFilletResult r = corner(la, la.from, lb, lb.to, firstIsA, tol);
    if (!r.ok()) {
        if (r.error == "The radius is too large." || r.error == "The distance is too large.")
            return cont(prompt(), tooLarge(ctx, r, firstIsA));
        return cont(prompt(), r.error);
    }
    if (m_chamfer) {
        if (!r.chamfer) return done(ctx, "The corner is already sharp.");
        if (!m_trim) {
            const ON_Plane frame = o->frame;
            ctx.doc.add(ON_LineCurve(*r.chamfer), o->layer, &frame);
            return done(ctx, "Chamfer line added.");
        }
        // Still a polyline: the corner's vertex becomes the chamfer's two ends.
        ON_Polyline out;
        if (b == a + 1) {
            for (int k = 0; k <= n; ++k) {
                if (k == b) {
                    out.Append(r.a.to);
                    out.Append(r.b.from);
                } else out.Append(pl[k]);
            }
        } else {  // closed, the corner at the start (and end) vertex
            out.Append(r.b.from);
            for (int k = 1; k < n; ++k) out.Append(pl[k]);
            out.Append(r.a.to);
            out.Append(r.b.from);
        }
        if (!ctx.doc.replace(first.id, ON_PolylineCurve(out))) return cont(prompt(), "The chamfer could not be made.");
        return done(ctx, "Corner chamfered.");
    }
    if (!r.arc) return done(ctx, "The corner is already sharp.");
    if (!m_trim) {
        const ON_Plane frame = o->frame;  // the new arc takes the curve's direction
        ctx.doc.add(ON_ArcCurve(*r.arc), o->layer, &frame);
        return done(ctx, "Fillet arc added.");
    }
    std::vector<std::unique_ptr<ON_Curve>> segs;
    for (int k = 0; k < n; ++k) {
        if (k == a) segs.push_back(std::make_unique<ON_LineCurve>(r.a));
        else if (k == b) segs.push_back(std::make_unique<ON_LineCurve>(r.b));
        else segs.push_back(std::make_unique<ON_LineCurve>(segmentOf(pl, k)));
        if (k == a) segs.push_back(std::make_unique<ON_ArcCurve>(*r.arc));  // the arc follows segment a
    }
    // Drop segments the fillet used up entirely (none: filletLines leaves every kept part some length).
    auto curve = curveFromSegments(std::move(segs), closed);
    if (!curve || !ctx.doc.replace(first.id, *curve)) return cont(prompt(), "The fillet could not be made.");
    return done(ctx, "Corner filleted.");
}

Step FilletCommand::fillet(CommandContext& ctx, const Pick& first, const Pick& second)
{
    const double tol = ctx.doc.absoluteTolerance();
    // Each pick as a segment and the point on its kept side. A polyline takes part only through
    // its first or last segment, and always keeps the rest of itself.
    struct Part {
        ON_Line line;
        ON_3dPoint keep;
        const ON_PolylineCurve* pl = nullptr;
        int segment = 0;
    };
    auto partOf = [&](const Pick& p, std::string& why) -> std::optional<Part> {
        const Object* o = ctx.doc.find(p.id);
        if (const auto* l = ON_LineCurve::Cast(o->geometry.get())) return Part{l->m_line, p.at, nullptr, 0};
        const auto* plc = ON_PolylineCurve::Cast(o->geometry.get());
        const ON_Polyline& pl = plc->m_pline;
        const int last = pl.Count() - 2;
        if (plc->IsClosed() || (p.segment != 0 && p.segment != last)) {
            why = "Pick the first or last segment of an open polyline (or two neighbouring segments of one polyline).";
            return std::nullopt;
        }
        const ON_Line seg = segmentOf(pl, p.segment);
        if (last == 0) return Part{seg, p.at, plc, 0};               // a single segment: like a line
        return Part{seg, p.segment == 0 ? seg.to : seg.from, plc, p.segment};  // keep the inner vertex
    };
    std::string why;
    const auto pa = partOf(first, why);
    if (!pa) {
        m_first.reset();
        ctx.doc.clearSelection();
        return cont(prompt(), why);
    }
    const auto pb = partOf(second, why);
    if (!pb) return cont(prompt(), why);

    const LineFilletResult r = corner(pa->line, pa->keep, pb->line, pb->keep, true, tol);
    if (!r.ok()) {
        if (r.error == "The radius is too large." || r.error == "The distance is too large.")
            return cont(prompt(), tooLarge(ctx, r, true));
        return cont(prompt(), r.error);
    }
    const int layer = ctx.doc.find(first.id)->layer;
    const ON_Plane frame = ctx.doc.find(first.id)->frame;  // new pieces take the first curve's direction
    if (!m_trim) {
        if (m_chamfer) {
            if (!r.chamfer) return done(ctx, "Distances 0 with Trim=No change nothing.");
            ctx.doc.add(ON_LineCurve(*r.chamfer), layer, &frame);
            return done(ctx, "Chamfer line added.");
        }
        if (!r.arc) return done(ctx, "Radius 0 with Trim=No changes nothing.");
        ctx.doc.add(ON_ArcCurve(*r.arc), layer, &frame);
        return done(ctx, "Fillet arc added.");
    }
    // The curves after trimming or extending.
    auto rebuilt = [&](const Part& p, const ON_Line& l) -> std::unique_ptr<ON_Curve> {
        if (!p.pl) return std::make_unique<ON_LineCurve>(l);
        ON_Polyline pl = p.pl->m_pline;
        pl[p.segment] = l.from;
        pl[p.segment + 1] = l.to;
        return std::make_unique<ON_PolylineCurve>(pl);
    };
    auto ca = rebuilt(*pa, r.a), cb = rebuilt(*pb, r.b);
    if (!m_join) {
        ctx.doc.replace(first.id, *ca);
        ctx.doc.replace(second.id, *cb);
        if (r.arc) ctx.doc.add(ON_ArcCurve(*r.arc), layer, &frame);
        if (r.chamfer) ctx.doc.add(ON_LineCurve(*r.chamfer), layer, &frame);
        if (m_chamfer) return done(ctx, r.chamfer ? "Chamfered." : "Trimmed to a corner.");
        return done(ctx, r.arc ? "Filleted." : "Trimmed to a corner.");
    }
    ON_ArcCurve arc;
    ON_LineCurve cut;
    std::vector<const ON_Curve*> parts = {ca.get(), cb.get()};
    if (r.arc) {
        arc = ON_ArcCurve(*r.arc);
        parts.insert(parts.begin() + 1, &arc);
    }
    if (r.chamfer) {
        cut = ON_LineCurve(*r.chamfer);
        parts.insert(parts.begin() + 1, &cut);
    }
    JoinResult j = joinCurves(parts, tol);
    if (j.curves.size() != 1) return cont(prompt(), "The pieces could not be joined.");
    ctx.doc.remove(first.id);
    ctx.doc.remove(second.id);
    // A chamfer of straight pieces stays a polyline.
    ON_SimpleArray<ON_3dPoint> pts;
    if (m_chamfer && j.curves[0]->IsPolyline(&pts) >= 2) {
        ON_Polyline pl;
        for (int k = 0; k < pts.Count(); ++k) pl.Append(pts[k]);
        ctx.doc.add(ON_PolylineCurve(pl), layer, &frame);
    } else
        ctx.doc.add(*j.curves[0], layer, &frame);
    return done(ctx, m_chamfer ? "Chamfered and joined." : "Filleted and joined.");
}

Step FilletCommand::general(CommandContext& ctx, const Pick& first, const Pick& second)
{
    const double tol = ctx.doc.absoluteTolerance();
    // Each pick as its segments; the one taking part (the whole curve, or a first or last segment) and the
    // point on its kept side.
    struct Part {
        std::vector<std::unique_ptr<ON_Curve>> segs;
        int k = 0;
        ON_3dPoint keep;
        // A closed curve that is not a polyline or polycurve (docs/commands/draw_partials_finish.md): taken as open, cut
        // across from the click (segs[0]); `loop` is the whole of it.
        std::shared_ptr<ON_NurbsCurve> loop;
    };
    auto partOf = [&](const Pick& p, std::string& why) -> std::optional<Part> {
        const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(p.id)->geometry.get());
        Part part;
        if (c->IsClosed() && !ON_PolyCurve::Cast(c) && !ON_PolylineCurve::Cast(c)) {
            auto n = std::make_shared<ON_NurbsCurve>();
            if (!c->GetNurbForm(*n)) {
                why = "That curve cannot be filleted.";
                return std::nullopt;
            }
            auto piece = loopPiece(*c, *n, p.at);
            if (!piece) {
                why = "That curve cannot be filleted.";
                return std::nullopt;
            }
            part.segs.push_back(std::move(piece));
            part.loop = n;
            part.keep = p.at;
            return part;
        }
        if (c->IsClosed()) {
            why = "Pick an open curve (or two neighbouring segments of one curve).";
            return std::nullopt;
        }
        if (ON_PolyCurve::Cast(c) || ON_PolylineCurve::Cast(c)) part.segs = explodeCurve(*c, tol);
        else part.segs.push_back(std::unique_ptr<ON_Curve>(c->DuplicateCurve()));
        const int last = int(part.segs.size()) - 1;
        if (last == 0) {
            part.keep = p.at;
            return part;
        }
        if (p.segment != 0 && p.segment != last) {
            why = "Pick the first or last segment of a curve (or two neighbouring segments of one curve).";
            return std::nullopt;
        }
        part.k = p.segment;
        part.keep = p.segment == 0 ? part.segs[0]->PointAtEnd() : part.segs[size_t(last)]->PointAtStart();  // keep the rest
        return part;
    };
    std::string why;
    auto pa = partOf(first, why);
    if (!pa) {
        m_first.reset();
        ctx.doc.clearSelection();
        return cont(prompt(), why);
    }
    auto pb = partOf(second, why);
    if (!pb) return cont(prompt(), why);
    const ON_Curve &ca = *pa->segs[size_t(pa->k)], &cb = *pb->segs[size_t(pb->k)];
    const ON_3dPoint near = 0.5 * (first.at + second.at);
    CurveCorner r = m_chamfer ? chamferCurves(ca, pa->keep, cb, pb->keep, near, s_distance[0], s_distance[1], tol)
                              : filletCurves(ca, pa->keep, cb, pb->keep, near, s_radius, tol);
    // A closed curve keeps all of itself but the piece between the corner and the fillet: cut open where it meets the
    // other curve (nearest the picks), it runs from the fillet's end round to there.
    auto openLoop = [&](const Part& p, const ON_Curve& other, std::unique_ptr<ON_Curve>& piece, std::string& err) {
        if (!p.loop || !piece || !r.link) return;
        // The fillet's end that lies on this curve.
        auto off = [&](const ON_3dPoint& q) { return p.loop->PointAt(closestParameter(*p.loop, q)).DistanceTo(q); };
        const ON_3dPoint T = off(r.link->PointAtStart()) <= off(r.link->PointAtEnd()) ? r.link->PointAtStart() : r.link->PointAtEnd();
        std::optional<CurveHit> x;
        for (const CurveHit& h : intersectCurves(*p.loop, other, tol))
            if (!x || h.point.DistanceTo(near) < x->point.DistanceTo(near)) x = h;
        if (!x) {
            err = "A closed curve is filleted where it crosses the other curve; these do not cross.";
            return;
        }
        ON_NurbsCurve n(*p.loop);
        n.ChangeClosedCurveSeam(x->ta);
        const ON_Interval d = n.Domain();
        const double tT = closestParameter(n, T);
        const ON_Interval keep = (tT - d.Min()) < (d.Max() - tT) ? ON_Interval(tT, d.Max()) : ON_Interval(d.Min(), tT);
        if (!n.Trim(keep)) {
            err = "The closed curve could not be cut open.";
            return;
        }
        piece = std::make_unique<ON_NurbsCurve>(n);
    };
    if (r.ok() && m_trim) {
        std::string err;
        openLoop(*pa, cb, r.a, err);
        openLoop(*pb, ca, r.b, err);
        if (!err.empty()) return cont(prompt(), err);
    }
    if (!r.ok()) {
        if (r.error == "The distance is too large.")
            return cont(prompt(), "The distance is too large; at most " + lengthText(ctx.doc, r.maxDistance[0]) +
                                      " on the first curve and " + lengthText(ctx.doc, r.maxDistance[1]) + " on the second.");
        return cont(prompt(), r.error);
    }
    const int layer = ctx.doc.find(first.id)->layer;
    const ON_Plane frame = ctx.doc.find(first.id)->frame;
    const std::string made = m_chamfer ? "Chamfer line added." : "Fillet arc added.";
    if (!m_trim) {
        if (!r.link) return done(ctx, "Nothing to add with Trim=No.");
        ctx.doc.add(*r.link, layer, &frame);
        return done(ctx, made);
    }
    auto rebuilt = [&](Part& p, const ON_Curve& piece) {
        p.segs[size_t(p.k)].reset(piece.DuplicateCurve());
        return curveFromSegments(std::move(p.segs), false);
    };
    auto na = rebuilt(*pa, *r.a), nb = rebuilt(*pb, *r.b);
    if (!na || !nb) return cont(prompt(), "The curves could not be rebuilt.");
    if (!m_join) {
        ctx.doc.replace(first.id, *na);
        ctx.doc.replace(second.id, *nb);
        if (r.link) ctx.doc.add(*r.link, layer, &frame);
        if (!r.link) return done(ctx, "Trimmed to a corner.");
        return done(ctx, m_chamfer ? "Chamfered." : "Filleted.");
    }
    std::vector<const ON_Curve*> parts = {na.get(), nb.get()};
    if (r.link) parts.insert(parts.begin() + 1, r.link.get());
    JoinResult j = joinCurves(parts, tol);
    if (j.curves.size() != 1) return cont(prompt(), "The pieces could not be joined.");
    ctx.doc.remove(first.id);
    ctx.doc.remove(second.id);
    ctx.doc.add(*j.curves[0], layer, &frame);
    return done(ctx, m_chamfer ? "Chamfered and joined." : "Filleted and joined.");
}

Step FilletCommand::generalCorner(CommandContext& ctx, const Pick& first, const Pick& second)
{
    const double tol = ctx.doc.absoluteTolerance();
    const Object* o = ctx.doc.find(first.id);
    const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
    auto segs = explodeCurve(*c, tol);
    const int n = int(segs.size());
    const bool closed = c->IsClosed();
    const int i = std::min(first.segment, second.segment), j = std::max(first.segment, second.segment);
    int a, b;  // a ends at the corner, b starts there
    if (j == i + 1) a = i, b = j;
    else if (closed && i == 0 && j == n - 1) a = j, b = i;
    else return cont(prompt(), "Pick two neighbouring segments of the curve.");
    const bool firstIsA = first.segment == a;
    const ON_Curve &sa = *segs[size_t(a)], &sb = *segs[size_t(b)];
    const ON_3dPoint corner = sa.PointAtEnd();
    const CurveCorner r =
        m_chamfer ? chamferCurves(sa, sa.PointAtStart(), sb, sb.PointAtEnd(), corner, s_distance[firstIsA ? 0 : 1],
                                  s_distance[firstIsA ? 1 : 0], tol)
                  : filletCurves(sa, sa.PointAtStart(), sb, sb.PointAtEnd(), corner, s_radius, tol);
    if (!r.ok()) {
        if (r.error == "The distance is too large.")
            return cont(prompt(), "The distance is too large; at most " + lengthText(ctx.doc, r.maxDistance[firstIsA ? 0 : 1]) +
                                      " on the first segment and " + lengthText(ctx.doc, r.maxDistance[firstIsA ? 1 : 0]) +
                                      " on the second.");
        return cont(prompt(), r.error);
    }
    if (!r.link) return done(ctx, "The corner is already sharp.");
    if (!m_trim) {
        const ON_Plane frame = o->frame;
        ctx.doc.add(*r.link, o->layer, &frame);
        return done(ctx, m_chamfer ? "Chamfer line added." : "Fillet arc added.");
    }
    segs[size_t(a)].reset(r.a->DuplicateCurve());
    segs[size_t(b)].reset(r.b->DuplicateCurve());
    segs.insert(segs.begin() + a + 1, std::unique_ptr<ON_Curve>(r.link->DuplicateCurve()));
    auto curve = curveFromSegments(std::move(segs), closed);
    if (!curve || !ctx.doc.replace(first.id, *curve)) return cont(prompt(), "The corner could not be made.");
    return done(ctx, m_chamfer ? "Corner chamfered." : "Corner filleted.");
}

}  // namespace dn

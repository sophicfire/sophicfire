// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PolylineCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/ArcMath.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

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

PreviewPolyline arcPoints(const ON_Arc& a)
{
    return arcGuide(a.Center(), a.Normal(), a.StartPoint() - a.Center(), a.Radius(), a.AngleRadians());
}

ON_3dVector arcEndTangent(const ON_Arc& a)
{
    const ON_ArcCurve c(a);
    return c.TangentAt(c.Domain()[1]);
}

// Helpers and PersistentClose as last set, kept while the program runs (docs/commands/draw_partials_finish.md).
bool s_helpers = false;
bool s_persistentClose = false;

}  // namespace

bool PolylineCommand::needsDirection() const
{
    return m_arcMode && m_arcKind == ArcKind::Tangent && !m_points.empty() && !m_direction &&
           (m_directionNext || m_points.size() == 1);
}

bool PolylineCommand::setKind(const std::string& typed)
{
    const std::string t = lower(typed);
    if (t == "byline") {
        m_arcMode = false;
    } else if (t == "byarc") {
        m_arcMode = true;
        m_arcKind = ArcKind::Tangent;
    } else if (t == "byarctopoint") {
        m_arcMode = true;
        m_arcKind = ArcKind::ToPoint;
    } else if (t == "byarcwithcenter") {
        m_arcMode = true;
        m_arcKind = ArcKind::WithCenter;
    } else {
        return false;
    }
    m_length.reset();
    m_directionNext = false;
    m_direction.reset();
    m_through.reset();
    m_center.reset();
    m_arcRadius.reset();
    return true;
}

std::vector<ON_Line> PolylineCommand::helperLines() const
{
    // Along the last segment's direction at its end, and square to it in its plane (or the construction plane's).
    const auto t = tangentAtEnd();
    if (!s_helpers || !t) return {};
    double reach = 0;
    for (size_t i = 1; i < m_points.size(); ++i) reach = std::max(reach, m_points[i].DistanceTo(m_points[i - 1]));
    reach = std::max(reach * 20, 100.0);
    const ON_3dPoint& e = m_points.back();
    ON_3dVector n = ON_CrossProduct(ON_3dVector::ZAxis, *t);
    if (m_points.size() >= 3) {
        const ON_3dVector a = m_points[m_points.size() - 2] - m_points[m_points.size() - 3];
        const ON_3dVector up = ON_CrossProduct(a, *t);
        if (up.Length() > 1e-9) n = ON_CrossProduct(up, *t);
    }
    if (!n.Unitize()) n = ON_CrossProduct(ON_3dVector::XAxis, *t), n.Unitize();
    return {ON_Line(e - reach * *t, e + reach * *t), ON_Line(e - reach * n, e + reach * n)};
}

Prompt PolylineCommand::prompt() const
{
    Prompt p;
    if (m_points.empty()) {
        p.text = m_lines ? tr("Start of line segment") : tr("Start of polyline");
        return p;
    }
    const bool done = m_points.size() >= 2;
    if (needsDirection()) p.text = tr("Direction at start of arc");
    else if (m_arcMode && m_arcKind == ArcKind::ToPoint && !m_through) p.text = tr("Point on arc");
    else if (m_arcMode && m_arcKind == ArcKind::WithCenter && !m_center) p.text = tr("Center of arc");
    else if (m_arcMode && m_arcKind == ArcKind::WithCenter)
        p.text = done ? tr("End of arc or angle. Press Enter when done") : tr("End of arc or angle");
    else if (m_arcMode && m_arcRadius) p.text = done ? tr("Side and end of arc. Press Enter when done") : tr("Side and end of arc");
    else if (m_arcMode) p.text = done ? tr("End of arc. Press Enter when done") : tr("End of arc");
    else if (m_length) p.text = tr("Direction of next segment");
    else if (m_lines) p.text = done ? tr("Next point of line segment. Press Enter when done") : tr("Next point of line segment");
    else p.text = done ? tr("Next point of polyline. Press Enter when done") : tr("Next point of polyline");
    p.options.push_back({"Mode", m_arcMode ? "Arc" : "Line"});
    if (m_arcMode && m_arcKind == ArcKind::Tangent && m_points.size() >= 2 && !needsDirection())
        p.options.push_back({"Direction", ""});
    p.options.push_back({"Helpers", s_helpers ? "Yes" : "No"});
    if (!m_lines) p.options.push_back({"PersistentClose", s_persistentClose ? "Yes" : "No"});
    if (m_points.size() >= 3) p.options.push_back({"Close", ""});
    p.options.push_back({"Undo", ""});
    return p;
}

std::optional<ON_3dPoint> PolylineCommand::nextVertex(const CommandContext& ctx, const ON_3dPoint& p) const
{
    if (m_points.empty()) return p;
    const ON_3dPoint& last = m_points.back();
    ON_3dVector d = p - last;
    if (m_length) {
        if (!d.Unitize()) return std::nullopt;
        d *= *m_length;
    }
    if (d.Length() <= ctx.doc.absoluteTolerance()) return std::nullopt;
    return last + d;
}

std::optional<ON_3dVector> PolylineCommand::tangentAtEnd() const
{
    if (m_points.size() < 2) return std::nullopt;
    if (const auto& a = m_arcs.back()) return arcEndTangent(*a);
    ON_3dVector d = m_points.back() - m_points[m_points.size() - 2];
    if (!d.Unitize()) return std::nullopt;
    return d;
}

std::optional<ON_Arc> PolylineCommand::nextArc(const CommandContext& ctx, const ON_3dPoint& p) const
{
    if (m_points.empty() || needsDirection()) return std::nullopt;
    const double tol = ctx.doc.absoluteTolerance();
    const ON_3dPoint& last = m_points.back();
    if (m_arcKind == ArcKind::ToPoint) {
        if (!m_through) return std::nullopt;
        return arcStartPointEnd(last, *m_through, p, tol);
    }
    if (m_arcKind == ArcKind::WithCenter) {
        if (!m_center) return std::nullopt;
        // The sweep that leaves the last vertex the way the chain was going (none yet: the shorter one).
        const ON_3dVector n = ctx.cplane.zaxis;
        ON_3dVector x = last - *m_center, v = p - *m_center;
        x -= (x * n) * n;
        v -= (v * n) * n;
        if (x.Length() <= tol || v.Length() <= tol) return std::nullopt;
        double a = std::atan2(ON_CrossProduct(x, v) * n, x * v);
        if (const auto t = tangentAtEnd()) {
            const double leaves = ON_CrossProduct(n, x) * *t;  // > 0: anticlockwise leaves along the chain
            if (leaves > 0 && a < 0) a += 2 * ON_PI;
            if (leaves < 0 && a > 0) a -= 2 * ON_PI;
        }
        return arcCenterStartAngle(*m_center, last, a, n, tol);
    }
    const auto dir = m_direction ? m_direction : tangentAtEnd();
    if (!dir) return std::nullopt;
    if (m_arcRadius) {
        // A tangent arc of that radius, on the cursor's side, ending where the ray from its centre to the cursor meets it.
        ON_3dVector side = ON_CrossProduct(ctx.cplane.zaxis, *dir);
        if (!side.Unitize()) return std::nullopt;
        if ((p - last) * side < 0) side = -side;
        const ON_3dPoint c = last + *m_arcRadius * side;
        ON_3dVector v = p - c;
        v -= (v * ctx.cplane.zaxis) * ctx.cplane.zaxis;
        if (!v.Unitize()) return std::nullopt;
        return arcStartDirEnd(last, *dir, c + *m_arcRadius * v, tol);
    }
    return arcStartDirEnd(last, *dir, p, tol);
}

std::vector<std::unique_ptr<ON_Curve>> PolylineCommand::segmentCurves() const
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (size_t i = 1; i < m_points.size(); ++i) {
        if (const auto& a = m_arcs[i - 1]) out.push_back(std::make_unique<ON_ArcCurve>(*a));
        else out.push_back(std::make_unique<ON_LineCurve>(m_points[i - 1], m_points[i]));
    }
    return out;
}

std::vector<PreviewPolyline> PolylineCommand::snapTargets() const
{
    // Straight chains (and a lone start point) go as point chains; with arcs, see snapCurves(). Helpers=Yes: the helper
    // lines too, so Near, Perp and Int find them.
    std::vector<PreviewPolyline> out;
    if (!std::any_of(m_arcs.begin(), m_arcs.end(), [](const auto& a) { return a.has_value(); })) out.push_back(m_points);
    for (const ON_Line& l : helperLines()) out.push_back({l.from, l.to});
    return out;
}

std::vector<std::shared_ptr<const ON_Curve>> PolylineCommand::snapCurves() const
{
    if (!std::any_of(m_arcs.begin(), m_arcs.end(), [](const auto& a) { return a.has_value(); })) return {};
    std::vector<std::shared_ptr<const ON_Curve>> out;
    for (auto& c : segmentCurves()) out.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    return out;
}

Step PolylineCommand::finish(CommandContext& ctx, bool closed, const std::optional<ON_Arc>& closingArc)
{
    if (closed) {
        m_points.push_back(m_points.front());
        m_arcs.push_back(closingArc);
    }
    auto segs = segmentCurves();
    const bool anyArc = std::any_of(m_arcs.begin(), m_arcs.end(), [](const auto& a) { return a.has_value(); });
    std::vector<ObjectId> made;  // card CMDFIX2 (6): left selected, like Box, Circle and Rectangle (batch 27B)
    if (m_lines) {
        for (auto& s : segs) made.push_back(ctx.doc.add(*s));
    } else if (segs.size() == 1) {
        made.push_back(ctx.doc.add(*segs[0]));  // a single segment is just a line or an arc
    } else if (!anyArc) {
        ON_Polyline pl;
        for (const ON_3dPoint& p : m_points) pl.Append(p);
        made.push_back(ctx.doc.add(ON_PolylineCurve(pl)));
    } else {
        ON_PolyCurve pc;
        for (auto& s : segs) pc.Append(s.release());  // the polycurve owns its segments
        made.push_back(ctx.doc.add(pc));
    }
    made.erase(std::remove(made.begin(), made.end(), ObjectId{}), made.end());
    if (!made.empty()) ctx.doc.setSelection(made);
    return {Step::State::Done, {}, {}};
}

void PolylineCommand::pop()
{
    m_points.pop_back();
    if (!m_arcs.empty() && m_arcs.size() >= m_points.size()) m_arcs.pop_back();
    m_length.reset();
    m_directionNext = false;
    m_direction.reset();
    m_through.reset();
    m_center.reset();
    m_arcRadius.reset();
}

Step PolylineCommand::start(CommandContext&, const std::string&)
{
    return cont(prompt());
}

Step PolylineCommand::input(CommandContext& ctx, const Input& in)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        // PersistentClose=Yes: Enter closes the polyline (with a straight segment) once it has three points.
        if (!m_lines && s_persistentClose && m_points.size() >= 3) return finish(ctx, true);
        if (m_points.size() >= 2) return finish(ctx, false);
        return {Step::State::Cancelled, {}, {}};
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (setKind(in.text)) return cont(prompt());  // ByLine, ByArc, ... (also their buttons while Polyline runs)
        if (isOption(in.text, "helpers") && lower(in.text).size() >= 2) {
            s_helpers = !s_helpers;
            return cont(prompt());
        }
        if (!m_lines && isOption(in.text, "persistentclose")) {
            s_persistentClose = !s_persistentClose;
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "undo")) {
            if (m_through || m_center || m_arcRadius) {  // the half-given arc first
                m_through.reset();
                m_center.reset();
                m_arcRadius.reset();
                return cont(prompt());
            }
            if (m_direction || m_directionNext) {  // undo the direction step first
                m_direction.reset();
                m_directionNext = false;
                if (m_points.size() == 1 && m_arcMode) return cont(prompt());
            } else {
                pop();
            }
            if (!m_points.empty()) ctx.lastPoint = m_points.back();
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "mode")) {
            m_arcMode = !m_arcMode;
            m_length.reset();
            m_directionNext = false;
            m_direction.reset();
            return cont(prompt());
        }
        if (m_arcMode && m_points.size() >= 2 && isOption(in.text, "direction")) {
            m_directionNext = true;
            m_direction.reset();
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "close")) {
            if (m_points.size() < 3) return cont(prompt(), tr("Close needs at least three points."));
            if (!m_arcMode) return finish(ctx, true);
            if (needsDirection()) return cont(prompt(), tr("Give the direction first."));
            if (auto a = nextArc(ctx, m_points.front())) return finish(ctx, true, a);
            return cont(prompt(), tr("No arc closes the curve from here; switch Mode to Line or pick a point."));
        }
        if (!m_points.empty()) {
            if (auto n = parseNumber(in.text)) {
                if (m_arcMode && m_arcKind == ArcKind::WithCenter && m_center) {
                    // The angle, in degrees (anticlockwise positive).
                    if (auto a = arcCenterStartAngle(*m_center, m_points.back(), *n * ON_PI / 180.0, ctx.cplane.zaxis, tol)) {
                        m_points.push_back(a->EndPoint());
                        m_arcs.push_back(a);
                        m_center.reset();
                        ctx.lastPoint = m_points.back();
                        return cont(prompt());
                    }
                    return cont(prompt(), tr("The angle must not be zero or a whole turn."));
                }
                if (m_arcMode && m_arcKind == ArcKind::Tangent && !needsDirection()) {
                    if (*n <= tol) return cont(prompt(), tr("The radius must be greater than zero."));
                    m_arcRadius = *n;
                    return cont(prompt());
                }
                if (m_arcMode) return cont(prompt(), tr("Give a point."));
                if (std::abs(*n) <= tol) return cont(prompt(), tr("Segment length must be greater than zero."));
                m_length = std::abs(*n);
                return cont(prompt());
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
    }

    if (needsDirection()) {
        ON_3dVector d = *point - m_points.back();
        if (!d.Unitize() || point->DistanceTo(m_points.back()) <= tol)
            return cont(prompt(), tr("The direction needs a point away from the last one."));
        m_direction = d;
        m_directionNext = false;
        return cont(prompt());
    }

    if (m_arcMode && !m_points.empty() && m_arcKind == ArcKind::ToPoint && !m_through) {
        if (point->DistanceTo(m_points.back()) <= tol) return cont(prompt(), tr("That point repeats the previous one; pick another."));
        m_through = *point;
        return cont(prompt());
    }
    if (m_arcMode && !m_points.empty() && m_arcKind == ArcKind::WithCenter && !m_center) {
        if (point->DistanceTo(m_points.back()) <= tol) return cont(prompt(), tr("The centre must lie away from the last point."));
        m_center = *point;
        return cont(prompt());
    }
    if (m_arcMode && !m_points.empty()) {
        const bool closing = m_points.size() >= 3 && point->DistanceTo(m_points.front()) <= tol;
        if (point->DistanceTo(m_points.back()) <= tol)
            return cont(prompt(), tr("That point repeats the previous one; pick another."));
        if (m_arcKind == ArcKind::WithCenter && closing) return cont(prompt(), tr("Pick the end of the arc."));
        auto a = nextArc(ctx, closing ? m_points.front() : *point);
        if (!a) return cont(prompt(), tr("That point lies on the start direction, so no arc fits; pick another."));
        if (closing) return finish(ctx, true, a);
        m_points.push_back(a->EndPoint());  // the arc's own end (a radius or centre moves it onto the circle)
        m_arcs.push_back(a);
        m_direction.reset();
        m_through.reset();
        m_center.reset();
        m_arcRadius.reset();
        ctx.lastPoint = *point;
        return cont(prompt());
    }

    // Back at the start point with at least three points: close the polyline and finish.
    if (m_points.size() >= 3 && !m_length && point->DistanceTo(m_points.front()) <= tol) return finish(ctx, true);
    auto v = nextVertex(ctx, *point);
    if (!v) return cont(prompt(), tr("That point repeats the previous one; pick another."));
    if (!m_points.empty()) m_arcs.push_back(std::nullopt);
    m_points.push_back(*v);
    m_length.reset();
    ctx.lastPoint = *v;  // relative input continues from the newest vertex
    return cont(prompt());
}

Preview PolylineCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_points.empty()) return pv;
    pv.markers = m_points;
    // The segments drawn so far: straight runs as one chain, arcs on their own.
    PreviewPolyline chain = {m_points.front()};
    for (size_t i = 1; i < m_points.size(); ++i) {
        if (const auto& a = m_arcs[i - 1]) {
            if (chain.size() >= 2) pv.shapes.push_back(chain);
            pv.shapes.push_back(arcPoints(*a));
            chain = {m_points[i]};
        } else {
            chain.push_back(m_points[i]);
        }
    }
    auto flush = [&] {
        if (chain.size() >= 2) pv.shapes.push_back(chain);
    };
    if (!cursor.IsValid() || needsDirection() || m_arcMode) flush();
    if (!cursor.IsValid()) return pv;
    for (const ON_Line& l : helperLines()) pv.guides.push_back({l.from, l.to});
    if (needsDirection()) {
        pv.guides.push_back({m_points.back(), cursor});
        return pv;
    }
    if (m_arcMode && ((m_arcKind == ArcKind::ToPoint && !m_through) || (m_arcKind == ArcKind::WithCenter && !m_center))) {
        pv.guides.push_back({m_points.back(), cursor});
        return pv;
    }
    if (m_arcMode && m_arcKind != ArcKind::Tangent) {
        if (m_through) pv.markers.push_back(*m_through);
        if (m_center) {
            pv.markers.push_back(*m_center);
            pv.guides.push_back({*m_center, m_points.back()});
            pv.guides.push_back({*m_center, cursor});
        }
        if (auto a = nextArc(ctx, cursor)) {
            pv.shapes.push_back(arcPoints(*a));
            pv.readout = "R " + lengthText(ctx.doc, a->Radius());
        }
        return pv;
    }
    if (m_arcMode) {
        // The start direction as a dashed guide, and the arc to the cursor.
        if (const auto dir = m_direction ? m_direction : tangentAtEnd()) {
            const double len = std::max(cursor.DistanceTo(m_points.back()), 1.0);
            pv.guides.push_back({m_points.back(), m_points.back() + *dir * len});
        }
        if (auto a = nextArc(ctx, cursor)) {
            pv.shapes.push_back(arcPoints(*a));
            pv.readout = "R " + lengthText(ctx.doc, a->Radius());
        }
        return pv;
    }
    if (auto v = nextVertex(ctx, cursor)) {
        chain.push_back(*v);
        pv.readout = lengthText(ctx.doc, v->DistanceTo(m_points.back()));
        // PersistentClose=Yes: the closing segment shows too.
        if (!m_lines && s_persistentClose && m_points.size() >= 2) pv.guides.push_back({*v, m_points.front()});
    }
    flush();
    return pv;
}

}  // namespace dn

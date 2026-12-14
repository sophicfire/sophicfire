// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/CurveTools.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

int s_degree = 3;         // the degree used last, kept while the program runs
int s_throughDegree = 3;  // InterpCrv's, kept apart (1 or 3)
// docs/commands/draw_partials_finish.md: Sharp (a closed curve keeps a corner where it closes) and PersistentClose
// (Enter closes it), as last set.
bool s_sharp = false;
bool s_persistentClose = false;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

}  // namespace

CurveCommand::CurveCommand(bool throughPoints) : m_through(throughPoints), m_degree(throughPoints ? s_throughDegree : s_degree) {}

std::unique_ptr<ON_NurbsCurve> CurveCommand::make(const std::vector<ON_3dPoint>& pts, bool closed) const
{
    if (closed && s_sharp) {  // closed with a corner: the open curve back to its first point
        std::vector<ON_3dPoint> loop = pts;
        loop.push_back(pts.front());
        return m_through ? curveThroughPoints(loop, m_degree, false) : curveFromControlPoints(loop, m_degree, false);
    }
    return m_through ? curveThroughPoints(pts, m_degree, closed) : curveFromControlPoints(pts, m_degree, closed);
}

Prompt CurveCommand::prompt() const
{
    Prompt p;
    if (m_askDegree) {
        p.text = m_through ? tr("Curve degree (1 or 3)") : tr("Curve degree (1 to 11)");
        return p;
    }
    const size_t n = m_points.size();
    if (n == 0) p.text = tr("Start of curve");
    else p.text = n >= 2 ? tr("Next point. Press Enter when done") : tr("Next point");
    p.options.push_back({"Degree", std::to_string(m_degree)});
    if (n >= 1) {
        p.options.push_back({"Sharp", s_sharp ? "Yes" : "No"});
        p.options.push_back({"PersistentClose", s_persistentClose ? "Yes" : "No"});
    }
    if (n >= 3) p.options.push_back({"Close", {}});
    if (n >= 1) p.options.push_back({"Undo", {}});
    return p;
}

Step CurveCommand::start(CommandContext&, const std::string&)
{
    return cont(prompt());
}

std::vector<PreviewPolyline> CurveCommand::snapTargets() const
{
    // Each control point can be snapped to (as an end), not the control polygon's segments.
    std::vector<PreviewPolyline> out;
    for (const ON_3dPoint& p : m_points) out.push_back({p});
    return out;
}

Step CurveCommand::finish(CommandContext& ctx, bool closed)
{
    auto c = make(m_points, closed);
    if (!c) return cont(prompt(), tr("These points do not make a curve."));
    ctx.doc.setSelection({ctx.doc.add(*c)});  // card CMDFIX2 (6): left selected, like Box
    (m_through ? s_throughDegree : s_degree) = m_degree;
    std::string msg;
    if (!m_through && c->Degree() < m_degree)
        msg = tr("Made a degree %1 curve: degree %2 needs at least %3 points.", c->Degree(), m_degree, m_degree + (closed ? 0 : 1));
    return {Step::State::Done, {}, msg};
}

Step CurveCommand::input(CommandContext& ctx, const Input& in)
{
    const double tol = ctx.doc.absoluteTolerance();
    int& remembered = m_through ? s_throughDegree : s_degree;
    if (in.kind == Input::Kind::Escape) {
        remembered = m_degree;
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_askDegree) {
        if (in.kind == Input::Kind::Text)
            if (auto d = parseNumber(in.text)) {
                const int deg = int(std::lround(*d));
                if (m_through && (std::abs(*d - deg) > 1e-9 || (deg != 1 && deg != 3)))
                    return cont(prompt(), tr("The degree is 1 or 3."));
                if (deg < 1 || deg > 11 || std::abs(*d - deg) > 1e-9) return cont(prompt(), tr("The degree is a whole number from 1 to 11."));
                m_degree = deg;
                m_askDegree = false;
                return cont(prompt());
            }
        if (in.kind == Input::Kind::Enter) {
            m_askDegree = false;
            return cont(prompt());
        }
        return cont(prompt(), m_through ? tr("Type the degree, 1 or 3.") : tr("Type the degree, 1 to 11."));
    }
    if (in.kind == Input::Kind::Enter) {
        if (s_persistentClose && m_points.size() >= 3) return finish(ctx, true);
        if (m_points.size() >= 2) return finish(ctx, false);
        remembered = m_degree;
        return {Step::State::Cancelled, {}, {}};
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "degree")) {
            m_askDegree = true;
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "sharp")) {
            s_sharp = !s_sharp;
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "persistentclose")) {
            s_persistentClose = !s_persistentClose;
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "undo")) {
            m_points.pop_back();
            if (!m_points.empty()) ctx.lastPoint = m_points.back();
            return cont(prompt());
        }
        if (!m_points.empty() && isOption(in.text, "close")) {
            if (m_points.size() < 3) return cont(prompt(), tr("Close needs at least three points."));
            return finish(ctx, true);
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
    } else {
        return cont(prompt());
    }

    // Back at the start with at least three points: close and finish.
    if (m_points.size() >= 3 && point->DistanceTo(m_points.front()) <= tol) return finish(ctx, true);
    if (!m_points.empty() && point->DistanceTo(m_points.back()) <= tol)
        return cont(prompt(), tr("That point repeats the previous one; pick another."));
    m_points.push_back(*point);
    ctx.lastPoint = *point;
    return cont(prompt());
}

Preview CurveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_points.empty()) return pv;
    pv.markers = m_points;
    // On the start point (with three or more points, e.g. snapped there): a click would close the curve,
    // so show the closed curve already.
    if (m_points.size() >= 3 && !m_askDegree && cursor.IsValid() &&
        cursor.DistanceTo(m_points.front()) <= ctx.doc.absoluteTolerance()) {
        std::vector<ON_3dPoint> loop = m_points;
        loop.push_back(m_points.front());
        if (!m_through) pv.guides.push_back(loop);
        if (auto c = make(m_points, true)) pv.curves.push_back(std::move(c));
        return pv;
    }
    std::vector<ON_3dPoint> pts = m_points;
    if (cursor.IsValid() && !m_askDegree && cursor.DistanceTo(m_points.back()) > 1e-9) pts.push_back(cursor);
    if (pts.size() >= 2) {
        const bool closed = s_persistentClose && pts.size() >= 3;  // PersistentClose: shown closed as it is drawn
        if (!m_through) {
            std::vector<ON_3dPoint> poly = pts;
            if (closed) poly.push_back(pts.front());
            pv.guides.push_back(poly);  // the control polygon, dashed
        }
        if (auto c = make(pts, closed)) pv.curves.push_back(std::move(c));
    }
    return pv;
}

}  // namespace dn

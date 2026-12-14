// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SphereCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// The points of the selected point objects and point clouds.
std::vector<ON_3dPoint> selectedPoints(const CommandContext& ctx)
{
    std::vector<ON_3dPoint> pts;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id)) {
            if (const auto* p = ON_Point::Cast(o->geometry.get())) pts.push_back(p->point);
            else if (const auto* pc = ON_PointCloud::Cast(o->geometry.get()))
                for (int i = 0; i < pc->m_P.Count(); ++i) pts.push_back(pc->m_P[i]);
        }
    return pts;
}

}  // namespace

SphereCommand::SphereCommand() { m_circle.setForSphere(); }

std::unique_ptr<ON_Brep> SphereCommand::sphereOn(const ON_Circle& equator, double tol)
{
    const ON_3dPoint c = equator.Center();
    const double r = equator.Radius();
    ON_3dVector up = equator.Normal(), x = equator.Plane().xaxis;
    if (!up.Unitize() || !x.Unitize() || r <= tol) return nullptr;
    // Half a circle from pole to pole through the equator's start, turned a full circle round the poles.
    const ON_ArcCurve half(ON_Arc(c - r * up, c + r * x, c + r * up));
    std::string why;
    auto b = revolveCurve(half, ON_Line(c, c + up), 2 * ON_PI, tol, why);
    if (!b || !b->IsSolid()) return nullptr;
    return b;
}

std::optional<SphereCommand::Fit> SphereCommand::fitSphere(const std::vector<ON_3dPoint>& points)
{
    if (points.size() < 4) return std::nullopt;
    // x² + y² + z² + D x + E y + F z + G = 0 in the least-squares sense, about the points' middle (for a well
    // conditioned sum): the normal equations, 4 x 4, solved with partial pivoting.
    ON_3dVector mid(0, 0, 0);
    for (const ON_3dPoint& p : points) mid += ON_3dVector(p);
    mid /= double(points.size());
    double size = 0;
    for (const ON_3dPoint& p : points) size = std::max(size, (p - ON_3dPoint(mid)).Length());
    if (!(size > 0)) return std::nullopt;
    double a[4][5] = {};
    for (const ON_3dPoint& p : points) {
        const ON_3dVector q = (p - ON_3dPoint(mid)) / size;
        const double row[4] = {q.x, q.y, q.z, 1}, rhs = -(q * q);
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) a[i][j] += row[i] * row[j];
            a[i][4] += row[i] * rhs;
        }
    }
    for (int k = 0; k < 4; ++k) {
        int best = k;
        for (int i = k + 1; i < 4; ++i)
            if (std::abs(a[i][k]) > std::abs(a[best][k])) best = i;
        if (std::abs(a[best][k]) < 1e-12 * double(points.size())) return std::nullopt;  // all in one plane (or on a line)
        if (best != k)
            for (int j = 0; j < 5; ++j) std::swap(a[k][j], a[best][j]);
        for (int i = 0; i < 4; ++i) {
            if (i == k) continue;
            const double f = a[i][k] / a[k][k];
            for (int j = k; j < 5; ++j) a[i][j] -= f * a[k][j];
        }
    }
    const double D = a[0][4] / a[0][0], E = a[1][4] / a[1][1], F = a[2][4] / a[2][2], G = a[3][4] / a[3][3];
    const ON_3dVector c(-D / 2, -E / 2, -F / 2);
    const double r2 = c * c - G;
    if (!(r2 > 0) || !std::isfinite(r2)) return std::nullopt;
    Fit fit;
    fit.center = ON_3dPoint(mid + c * size);
    fit.radius = std::sqrt(r2) * size;
    for (const ON_3dPoint& p : points) fit.off = std::max(fit.off, std::abs(p.DistanceTo(fit.center) - fit.radius));
    // Points nearly in one plane give a huge sphere through them: not a sphere they describe.
    if (fit.radius > 1e4 * std::max(size, 1e-9)) return std::nullopt;
    return fit;
}

ON_Circle SphereCommand::upright(const CommandContext& ctx, ON_Circle c) const
{
    // Poles to the construction plane's side (a circle through three points may face either way).
    if (c.Normal() * ctx.cplane.zaxis < -1e-12) c.plane.Flip();
    return c;
}

Prompt SphereCommand::modePrompt() const
{
    Prompt p;
    if (m_mode == Mode::FitPoints) {
        p.text = "Select points to fit a sphere to. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectPoints;
        return p;
    }
    static const char* const which[] = {"First point on sphere", "Second point on sphere", "Third point on sphere",
                                        "Fourth point on sphere"};
    p.text = which[std::min<size_t>(m_points.size(), 3)];
    return p;
}

Step SphereCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a;
    for (char ch : args)
        if (std::isalnum(static_cast<unsigned char>(ch))) a += char(std::tolower(static_cast<unsigned char>(ch)));
    if (a == "4point" || a == "4points" || a == "fourpoint") {
        m_mode = Mode::FourPoint;
        return cont(modePrompt());
    }
    if (a == "fitpoints" || a == "fitpoint") {
        m_mode = Mode::FitPoints;
        if (selectedPoints(ctx).size() >= 4) return fitSelected(ctx);
        ctx.doc.clearSelection();
        return cont(modePrompt());
    }
    return after(ctx, m_circle.start(ctx, args));
}

Step SphereCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_mode == Mode::FourPoint) return fourPointInput(ctx, in);
    if (m_mode == Mode::FitPoints) {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
            return fitSelected(ctx);
        }
        return cont(modePrompt(), "Select points, then press Enter.");
    }
    return after(ctx, m_circle.input(ctx, in));
}

Step SphereCommand::fourPointInput(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p || !p->IsValid()) return cont(modePrompt(), "Pick a point or type x,y,z.");
    ctx.lastPoint = p;
    for (const ON_3dPoint& q : m_points)
        if (q.DistanceTo(*p) <= ctx.doc.absoluteTolerance()) return cont(modePrompt(), "That point repeats one given before; pick another.");
    m_points.push_back(*p);
    if (m_points.size() < 4) return cont(modePrompt());
    const auto fit = fitSphere(m_points);
    if (!fit) {
        m_points.pop_back();
        return cont(modePrompt(), "The four points lie in one plane: no sphere goes through them. Pick another fourth point.");
    }
    return makeOn(ctx, ON_Circle(ON_Plane(fit->center, ctx.cplane.xaxis, ctx.cplane.yaxis), fit->radius));
}

Step SphereCommand::fitSelected(CommandContext& ctx)
{
    const auto pts = selectedPoints(ctx);
    if (pts.size() < 4) return cont(modePrompt(), "Select at least four points.");
    const auto fit = fitSphere(pts);
    if (!fit) return cont(modePrompt(), "The points lie in one plane: no sphere fits them.");
    ctx.doc.clearSelection();
    char buf[128];
    std::snprintf(buf, sizeof buf, "Sphere fitted to %zu points: radius %s; the farthest is %s off it.", pts.size(),
                  lengthText(ctx.doc, fit->radius).c_str(), lengthText(ctx.doc, fit->off, 4).c_str());
    return makeOn(ctx, ON_Circle(ON_Plane(fit->center, ctx.cplane.xaxis, ctx.cplane.yaxis), fit->radius), buf);
}

Step SphereCommand::makeOn(CommandContext& ctx, const ON_Circle& equator, std::string msg)
{
    if (m_sink) {
        PrimitiveShape shape;
        shape.kind = PrimitiveShape::Kind::Sphere;
        shape.circle = equator;
        return sendShape(ctx, m_sink, shape);
    }
    auto b = sphereOn(equator, ctx.doc.absoluteTolerance());
    if (!b) return {Step::State::Cancelled, {}, "The sphere could not be made."};
    if (const ObjectId id = ctx.doc.add(*b)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, std::move(msg)};
}

Step SphereCommand::after(CommandContext& ctx, Step s)
{
    if (s.state != Step::State::Done) return s;
    if (!m_circle.base()) return {Step::State::Cancelled, {}, s.message};
    return makeOn(ctx, upright(ctx, *m_circle.base()));
}

Preview SphereCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_mode == Mode::FitPoints) return {};
    if (m_mode == Mode::FourPoint) {
        Preview pv;
        pv.markers = m_points;
        if (m_points.size() != 3 || !cursor.IsValid()) return pv;
        std::vector<ON_3dPoint> four = m_points;
        four.push_back(cursor);
        if (const auto fit = fitSphere(four)) {
            const ON_3dPoint c = fit->center;
            const double r = fit->radius;
            const ON_3dVector x = ctx.cplane.xaxis, y = ctx.cplane.yaxis, z = ctx.cplane.zaxis;
            pv.shapes = {circleGuide(c, z, x, r), circleGuide(c, y, x, r), circleGuide(c, x, y, r)};
            pv.readout = "R " + lengthText(ctx.doc, r);
        }
        return pv;
    }
    Preview pv = m_circle.preview(ctx, cursor);
    if (!cursor.IsValid()) return pv;
    // The equator and two meridians of the sphere the cursor would give.
    if (auto c = m_circle.circleAt(ctx, cursor)) {
        const ON_Circle e = upright(ctx, *c);
        const ON_3dVector up = e.Normal(), x = e.Plane().xaxis, y = e.Plane().yaxis;
        pv.shapes = {circleGuide(e.Center(), up, x, e.Radius()), circleGuide(e.Center(), y, x, e.Radius()),
                     circleGuide(e.Center(), x, y, e.Radius())};
    }
    return pv;
}

}  // namespace dn

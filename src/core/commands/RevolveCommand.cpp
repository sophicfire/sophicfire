// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RevolveCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/History.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SolidOrientation.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

std::vector<std::unique_ptr<ON_Brep>> revolutions(const std::vector<const ON_Curve*>& curves, double tol, const ON_Line& axis,
                                                  double angle, std::vector<std::string>* why, const RevolveOptions* opt = nullptr)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    RevolveOptions o = opt ? *opt : RevolveOptions();
    o.splitAtKinks = true;  // card 35L-B: the command makes a face per smooth piece, so edges can be found later
    for (const ON_Curve* c : curves) {
        if (!c) continue;
        std::string reason;
        out.push_back(revolveCurve(*c, axis, angle, tol, reason, &o));
        if (why && !reason.empty() && std::find(why->begin(), why->end(), reason) == why->end()) why->push_back(reason);
    }
    return out;
}

std::vector<std::unique_ptr<ON_Brep>> revolutions(const Document& doc, const std::vector<ObjectId>& ids,
                                                  const ON_Line& axis, double angle, std::vector<std::string>* why,
                                                  const RevolveOptions* opt = nullptr)
{
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr) curves.push_back(c);
    }
    return revolutions(curves, doc.absoluteTolerance(), axis, angle, why, opt);
}

RevolveOptions optionsOf(const HistoryRecord& r)
{
    RevolveOptions o;
    o.startAngle = r.value("startAngle");
    o.splitAtTangents = r.values.count("split") == 0 || r.value("split") != 0;
    o.deformable = r.value("deformable") != 0;
    if (r.values.count("pointCount")) o.pointCount = int(r.value("pointCount"));
    return o;
}

// History (docs/commands/history.md): each profile turned again round the same axis, one result per profile.
std::vector<std::unique_ptr<ON_Geometry>> revolveAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                       double tol, std::string& why)
{
    std::vector<const ON_Curve*> curves;
    for (const ON_Geometry* g : parents) curves.push_back(ON_Curve::Cast(g));
    std::vector<std::string> reasons;
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const ON_Line axis(r.point("axisFrom"), r.point("axisTo"));
    const RevolveOptions opt = optionsOf(r);
    for (const ON_Curve* c : curves) {
        if (!c) {
            out.push_back(nullptr);
            continue;
        }
        auto b = revolutions(std::vector<const ON_Curve*>{c}, tol, axis, r.value("angle"), &reasons, &opt);
        out.push_back(b.empty() ? nullptr : std::move(b[0]));
    }
    if (!reasons.empty()) why = reasons[0];
    return out;
}

}  // namespace

Prompt RevolveCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select profile curves to revolve. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::AxisStart:
        p.text = "Start of revolve axis";
        p.options = {{"XAxis", {}}, {"YAxis", {}}, {"ZAxis", {}}};
        break;
    case Stage::AxisEnd: p.text = "End of revolve axis"; break;
    case Stage::Angle: {
        if (m_asking == Asking::StartAngle) {
            p.text = "Start angle (degrees)";
            return p;
        }
        if (m_asking == Asking::PointCount) {
            p.text = "Point count round the axis (4 or more)";
            return p;
        }
        p.text = "Revolution angle (Enter for a full circle)";
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", m_opt.startAngle * 180.0 / ON_PI);
        p.options = {{"FullCircle", {}},
                     {"StartAngle", buf},
                     {"SplitAtTangents", m_opt.splitAtTangents ? "Yes" : "No"},
                     {"Deformable", m_opt.deformable ? "Yes" : "No"}};
        if (m_opt.deformable) p.options.push_back({"PointCount", std::to_string(m_opt.pointCount)});
        p.options.push_back({"DeleteInput", m_deleteInput ? "Yes" : "No"});
        break;
    }
    }
    return p;
}

Step RevolveCommand::takeCurves(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_curves.clear();
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
    if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
    m_stage = Stage::AxisStart;
    return cont(prompt());
}

Step RevolveCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return takeCurves(ctx, ctx.doc.selected());
    return cont(prompt());
}

std::optional<double> RevolveCommand::angleTo(const ON_3dPoint& p) const
{
    ON_3dVector ax = m_axis.Direction();
    if (!ax.Unitize()) return std::nullopt;
    auto across = [&](const ON_3dPoint& q) {
        ON_3dVector v = q - m_axis.from;
        return v - (v * ax) * ax;
    };
    const ON_3dVector a = across(m_reference), b = across(p);
    if (a.Length() < 1e-12 || b.Length() < 1e-12) return std::nullopt;
    double t = std::atan2(ON_CrossProduct(a, b) * ax, a * b);
    if (t <= 0) t += 2 * ON_PI;  // measured the positive way round, 0 to a full turn
    return t;
}

Step RevolveCommand::make(CommandContext& ctx, double angle)
{
    if (std::abs(angle) <= 1e-9) return cont(prompt(), "The angle must not be zero.");
    if (std::abs(angle) > 2 * ON_PI + 1e-9) return cont(prompt(), "The angle can be at most a full circle (360).");
    std::vector<std::string> why;
    auto breps = revolutions(ctx.doc, m_curves, m_axis, angle, &why, &m_opt);
    size_t made = 0;
    std::vector<ObjectId> ids(breps.size(), 0);
    std::vector<SolidOrientation> oriented;  // card 35L-B: the volume's sign said (revolveCurve turns solids outward)
    for (size_t i = 0; i < breps.size(); ++i)
        if (breps[i]) {
            oriented.push_back(orientSolidOutward(*breps[i]));
            const Object* src = ctx.doc.find(m_curves[i]);  // the surface takes its curve's direction
            const ON_Plane frame = src->frame;
            ids[i] = ctx.doc.add(*breps[i], src->layer, &frame);
            if (ids[i]) ++made;
        }
    // N-G2: what was made, as it is (a joined profile of a line and a curve makes a polysurface of two faces).
    std::vector<const ON_Brep*> madeBreps;
    for (size_t i = 0; i < breps.size(); ++i)
        if (breps[i] && ids[i]) madeBreps.push_back(breps[i].get());
    std::string msg = brepsMadeText(madeBreps) + orientationNote(oriented);
    HistoryRecord h;  // docs/commands/history.md
    h.command = "Revolve";
    h.values = {{"angle", angle},
                {"startAngle", m_opt.startAngle},
                {"split", m_opt.splitAtTangents ? 1 : 0},
                {"deformable", m_opt.deformable ? 1 : 0},
                {"pointCount", m_opt.pointCount}};
    h.points = {{"axisFrom", m_axis.from}, {"axisTo", m_axis.to}};
    if (!m_deleteInput && made && ids.size() == m_curves.size() && recordHistory(ctx.doc, ids, m_curves, h)) msg += " History recorded.";
    for (const std::string& w : why) msg += " " + w;
    if (!made) return {Step::State::Cancelled, {}, "No surface could be made." + (why.empty() ? std::string() : " " + why[0])};
    if (m_deleteInput)  // DeleteInput: the profiles that made a surface go
        for (size_t i = 0; i < breps.size(); ++i)
            if (ids[i]) ctx.doc.remove(m_curves[i]);
    return {Step::State::Done, {}, msg};
}

Step RevolveCommand::axisFromCPlane(CommandContext& ctx, int which)
{
    // XAxis / YAxis / ZAxis: the construction plane's axis through its origin, as if its two points were picked.
    const ON_Plane& pl = ctx.cplane;
    const ON_3dVector d = which == 0 ? pl.xaxis : which == 1 ? pl.yaxis : pl.zaxis;
    m_axisStart = pl.origin;
    m_stage = Stage::AxisEnd;
    return input(ctx, Input::picked(pl.origin + d));
}

Step RevolveCommand::input(CommandContext& ctx, const Input& in)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) return takeCurves(ctx, ctx.doc.selected());
        return cont(prompt(), "Select curves in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) {
        if (m_stage == Stage::Angle && m_asking != Asking::None) {  // Enter keeps the value as it was
            m_asking = Asking::None;
            return cont(prompt());
        }
        if (m_stage == Stage::Angle) return make(ctx, 2 * ON_PI);  // a full circle
        return {Step::State::Cancelled, {}, {}};
    }
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else if (in.kind == Input::Kind::Text) {
        if (m_stage == Stage::AxisStart) {
            if (isOption(in.text, "xaxis")) return axisFromCPlane(ctx, 0);
            if (isOption(in.text, "yaxis")) return axisFromCPlane(ctx, 1);
            if (isOption(in.text, "zaxis")) return axisFromCPlane(ctx, 2);
        }
        if (m_stage == Stage::Angle && m_asking != Asking::None) {
            const auto n = parseNumber(in.text);
            if (!n) return cont(prompt(), "Type a number.");
            if (m_asking == Asking::PointCount) {
                if (*n < 4 || *n > 200) return cont(prompt(), "The point count must be from 4 to 200.");
                m_opt.pointCount = int(std::lround(*n));
            } else {
                if (std::abs(*n) >= 360) return cont(prompt(), "The start angle must be less than 360.");
                m_opt.startAngle = *n * ON_PI / 180.0;
            }
            m_asking = Asking::None;
            return cont(prompt());
        }
        if (m_stage == Stage::Angle) {
            if (isOption(in.text, "fullcircle")) return make(ctx, 2 * ON_PI);
            if (isOption(in.text, "startangle")) {
                m_asking = Asking::StartAngle;
                return cont(prompt());
            }
            if (isOption(in.text, "pointcount") && m_opt.deformable) {
                m_asking = Asking::PointCount;
                return cont(prompt());
            }
            if (isOption(in.text, "splitattangents")) {
                m_opt.splitAtTangents = !m_opt.splitAtTangents;
                return cont(prompt());
            }
            if (isOption(in.text, "deformable")) {
                m_opt.deformable = !m_opt.deformable;
                return cont(prompt());
            }
            if (isOption(in.text, "deleteinput")) {
                m_deleteInput = !m_deleteInput;
                return cont(prompt());
            }
            if (auto n = parseNumber(in.text)) return make(ctx, *n * ON_PI / 180.0);
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    } else {
        return cont(prompt());
    }
    switch (m_stage) {
    case Stage::Select: break;
    case Stage::AxisStart:
        m_axisStart = *point;
        m_stage = Stage::AxisEnd;
        return cont(prompt());
    case Stage::AxisEnd: {
        if (point->DistanceTo(m_axisStart) <= tol) return cont(prompt(), "The axis needs two different points.");
        m_axis = ON_Line(m_axisStart, *point);
        // Angles are measured from the first profile point that is off the axis.
        const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(m_curves[0])->geometry.get());
        m_reference = c->PointAtStart();
        for (int i = 0; i <= 64; ++i) {
            const ON_3dPoint q = c->PointAt(c->Domain().ParameterAt(i / 64.0));
            double t = 0;
            m_axis.ClosestPointTo(q, &t);
            if (q.DistanceTo(m_axis.PointAt(t)) > tol) {
                m_reference = q;
                break;
            }
        }
        m_stage = Stage::Angle;
        return cont(prompt());
    }
    case Stage::Angle: {
        auto a = angleTo(*point);
        if (!a) return cont(prompt(), "Pick a point away from the axis.");
        return make(ctx, *a);
    }
    }
    return cont(prompt());
}

Preview RevolveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid()) return pv;
    if (m_stage == Stage::AxisEnd) {
        pv.markers = {m_axisStart};
        pv.guides = {{m_axisStart, cursor}};
        return pv;
    }
    if (m_stage != Stage::Angle) return pv;
    pv.guides = {{m_axis.from, m_axis.to}};
    auto a = angleTo(cursor);
    if (!a) return pv;
    for (const auto& b : revolutions(ctx.doc, m_curves, m_axis, *a, nullptr, &m_opt))
        if (b)
            for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f\u00B0", *a * 180.0 / ON_PI);
    pv.readout = buf;
    return pv;
}

}  // namespace dn

DN_HISTORY("Revolve", dn::revolveAgain)

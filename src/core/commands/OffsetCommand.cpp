// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OffsetCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/History.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// The distance is kept while the program runs (like Extend's Type); the corner starts Sharp each time.
double s_distance = 1.0;

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// History (docs/commands/history.md): the offsets again from the curve as it is now, in its plane (worked out again,
// the recorded one standing in for the construction plane), by each signed distance, in the order made.
std::vector<std::unique_ptr<ON_Geometry>> offsetAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                      double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto* c = parents.size() == 1 ? ON_Curve::Cast(parents[0]) : nullptr;
    if (!c) {
        why = "the parent is not a curve";
        return out;
    }
    ON_Plane given(r.point("origin"), r.point("normal") - ON_3dPoint::Origin);
    given.xaxis = r.point("xaxis") - ON_3dPoint::Origin;
    given.yaxis = ON_CrossProduct(given.zaxis, given.xaxis);
    ON_Plane plane;
    if (!offsetPlane(*c, given, tol, plane)) {
        why = "the curve no longer lies in a plane";
        return out;
    }
    // Keep the side: the plane worked out may face the other way.
    const double flip = plane.zaxis * given.zaxis < 0 ? -1 : 1;
    for (double d : r.numbers) {
        OffsetResult o = offsetCurve(*c, plane, flip * d, OffsetCorner(int(r.value("corner"))), tol);
        if (!o.why.empty()) why = o.why;
        for (auto& cv : o.curves) out.push_back(std::move(cv));
    }
    return out;
}

}  // namespace

Prompt OffsetCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select curve to offset";
        p.selectObjects = true;
        return p;
    case Stage::Distance:
        p.text = "Offset distance";
        return p;
    case Stage::Side:
        p.text = m_through ? "Through point" : "Side to offset";
        p.options = {{"Distance", number(s_distance)},
                     {"Corner", m_corner == OffsetCorner::Sharp ? "Sharp" : "Round"},
                     {"ThroughPoint", m_through ? "Yes" : "No"},
                     {"BothSides", m_bothSides ? "Yes" : "No"}};
        return p;
    }
    return p;
}

Step OffsetCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return take(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step OffsetCommand::take(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> curves;
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) curves.push_back(id);
    if (curves.empty()) return {Step::State::Cancelled, {}, "No curve selected."};
    // Card 58F: every flat curve selected is offset (it was the first only); one not in a plane is left out, said.
    m_curves.clear();
    m_planes.clear();
    int bent = 0;
    for (ObjectId id : curves) {
        const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
        ON_Plane plane;
        if (!offsetPlane(*c, ctx.cplane, ctx.doc.absoluteTolerance(), plane)) {
            ++bent;
            continue;
        }
        m_curves.push_back(id);
        m_planes.push_back(plane);
    }
    if (m_curves.empty())
        return {Step::State::Cancelled, {}, curves.size() == 1 ? "The curve does not lie in a plane; only flat curves can be offset."
                                                               : "None of the curves lies in a plane; only flat curves can be offset."};
    m_curve = m_curves.front();
    m_plane = m_planes.front();
    ctx.doc.setSelection(m_curves);
    m_stage = Stage::Side;
    return cont(prompt(), bent == 0 ? std::string()
                                    : std::to_string(bent) + (bent == 1 ? " curve does" : " curves do") + " not lie in a plane and is left out.");
}

std::vector<double> OffsetCommand::signsFor(const CommandContext& ctx, size_t i, const ON_3dPoint& p) const
{
    if (m_bothSides) return {1, -1};
    const Object* first = ctx.doc.find(m_curve);
    const ON_Curve* c0 = first ? ON_Curve::Cast(first->geometry.get()) : nullptr;
    if (!c0) return {};
    const double side0 = offsetSideOf(*c0, m_plane, p).side;
    if (i == 0) return {side0};
    const Object* o = ctx.doc.find(m_curves[i]);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return {};
    if (c->IsClosed() && c0->IsClosed()) {
        // Left of a curve running anticlockwise (seen from its plane's normal) is its inside.
        const bool inside = side0 * ON_ClosedCurveOrientation(*c0, m_plane) > 0;
        const int turn = ON_ClosedCurveOrientation(*c, m_planes[i]);
        return {double(inside ? turn : -turn)};
    }
    return {offsetSideOf(*c, m_planes[i], p).side};
}

std::vector<std::unique_ptr<ON_Curve>> OffsetCommand::offsetsFor(const CommandContext& ctx, const ON_3dPoint& p, std::string& why) const
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    const Object* o = ctx.doc.find(m_curve);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c || !p.IsValid()) return out;
    const double tol = ctx.doc.absoluteTolerance();
    const OffsetSide side = offsetSideOf(*c, m_plane, p);
    const double d = m_through ? side.distance : s_distance;
    if (d <= tol) {
        why = "The offset distance must be greater than zero.";
        return out;
    }
    m_distances.assign(m_curves.size(), {});
    for (size_t i = 0; i < m_curves.size(); ++i) {
        const Object* oi = ctx.doc.find(m_curves[i]);
        const ON_Curve* ci = oi ? ON_Curve::Cast(oi->geometry.get()) : nullptr;
        if (!ci) continue;
        for (double sign : signsFor(ctx, i, p)) {
            OffsetResult r = offsetCurve(*ci, m_planes[i], sign * d, m_corner, tol);
            if (!r.why.empty()) why = r.why;
            for (auto& cv : r.curves) out.push_back(std::move(cv));
            m_distances[i].push_back(sign * d);
        }
    }
    return out;
}

Step OffsetCommand::make(CommandContext& ctx, const ON_3dPoint& p)
{
    std::string why;
    if (offsetsFor(ctx, p, why).empty()) return cont(prompt(), why.empty() ? "No offset could be made there." : why);
    // Card 58F: each curve's offsets made from it (its layer, its history), the distances worked out above.
    const std::vector<std::vector<double>> distances = m_distances;
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<ObjectId> made;
    bool recorded = false;
    for (size_t i = 0; i < m_curves.size() && i < distances.size(); ++i) {
        const Object* o = ctx.doc.find(m_curves[i]);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c || distances[i].empty()) continue;
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (double dist : distances[i]) {
            OffsetResult r = offsetCurve(*c, m_planes[i], dist, m_corner, tol);
            for (auto& cv : r.curves) curves.push_back(std::move(cv));
        }
        std::vector<ObjectId> slots;
        for (const auto& cv : curves) {
            slots.push_back(ctx.doc.add(*cv, layer, &frame));
            if (slots.back()) made.push_back(slots.back());
        }
        HistoryRecord h;  // docs/commands/history.md
        h.command = "Offset";
        h.values = {{"corner", double(int(m_corner))}};
        const ON_Plane& pl = m_planes[i];
        h.points = {{"origin", pl.origin}, {"normal", ON_3dPoint::Origin + pl.zaxis}, {"xaxis", ON_3dPoint::Origin + pl.xaxis}};
        h.numbers = distances[i];
        if (recordHistory(ctx.doc, slots, {m_curves[i]}, h)) recorded = true;
    }
    if (made.empty()) return cont(prompt(), why.empty() ? "No offset could be made there." : why);
    ctx.doc.clearSelection();
    ctx.doc.setSelection(made);
    if (recorded) why += std::string(why.empty() ? "" : " ") + "History recorded.";
    return {Step::State::Done, {}, why.empty() ? std::string() : why};
}

Step OffsetCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    switch (m_stage) {
    case Stage::Select:
        if (in.kind == Input::Kind::Enter) return take(ctx, ctx.doc.selected());
        return cont(prompt(), "Select a curve in a viewport, then press Enter.");
    case Stage::Distance:
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Side;
            return cont(prompt());
        }
        if (auto n = parseNumber(in.text); n && std::abs(*n) > tol) {
            s_distance = std::abs(*n);
            m_through = false;
            m_stage = Stage::Side;
            return cont(prompt());
        }
        return cont(prompt(), "Type a distance greater than zero.");
    case Stage::Side:
        break;
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Point) return make(ctx, in.point);
    if (in.kind != Input::Kind::Text) return cont(prompt());
    if (isOption(in.text, "distance")) {
        m_stage = Stage::Distance;
        return cont(prompt());
    }
    if (isOption(in.text, "corner")) {
        m_corner = m_corner == OffsetCorner::Sharp ? OffsetCorner::Round : OffsetCorner::Sharp;
        return cont(prompt());
    }
    if (isOption(in.text, "throughpoint")) {
        m_through = !m_through;
        return cont(prompt());
    }
    if (isOption(in.text, "bothsides")) {
        m_bothSides = !m_bothSides;
        return cont(prompt());
    }
    if (auto n = parseNumber(in.text)) {  // a number: the distance; then click the side
        if (std::abs(*n) <= tol) return cont(prompt(), "The offset distance must be greater than zero.");
        s_distance = std::abs(*n);
        m_through = false;
        return cont(prompt());
    }
    if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return make(ctx, *p);
    return cont(prompt(), "Unknown input: \"" + in.text + "\"");
}

Preview OffsetCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Side || !cursor.IsValid()) return pv;
    std::string why;
    for (auto& c : offsetsFor(ctx, cursor, why)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    if (m_through) {
        const Object* o = ctx.doc.find(m_curve);
        if (const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr)
            pv.readout = lengthText(ctx.doc, offsetSideOf(*c, m_plane, cursor).distance);
    } else {
        pv.readout = lengthText(ctx.doc, s_distance);
    }
    return pv;
}

}  // namespace dn

DN_HISTORY("Offset", dn::offsetAgain)

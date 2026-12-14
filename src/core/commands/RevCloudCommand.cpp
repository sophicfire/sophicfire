// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RevCloudCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/PointInput.h"
#include "core/RevCloud.h"

namespace dn {

namespace {

std::optional<double> s_arcLength;  // remembered after a finished run; unset: from the view's width
bool s_deleteInput = false;
bool s_calligraphy = false;  // batch 19: Style remembered too

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && std::string(name).rfind(t, 0) == 0;
}

std::string number(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

RevCloudCommand::RevCloudCommand() : m_deleteInput(s_deleteInput), m_calligraphy(s_calligraphy) {}

void RevCloudCommand::addCloud(CommandContext& ctx, const ON_PolyCurve& cloud, int layer, std::vector<ObjectId>& made, int& arcs) const
{
    made.push_back(layer >= 0 ? ctx.doc.add(cloud, layer) : ctx.doc.add(cloud));
    arcs += cloud.Count();
    if (!m_calligraphy) return;
    // The pen's width: a tenth of the arcs' mean length.
    double chord = 0;
    for (int i = 0; i < cloud.Count(); ++i) chord += cloud.SegmentCurve(i)->PointAtStart().DistanceTo(cloud.SegmentCurve(i)->PointAtEnd());
    chord /= std::max(1, cloud.Count());
    if (auto inner = calligraphyInner(cloud, 0.1 * chord)) made.push_back(layer >= 0 ? ctx.doc.add(*inner, layer) : ctx.doc.add(*inner));
}

Prompt RevCloudCommand::prompt() const
{
    Prompt p;
    if (m_askingLength) {
        p.text = "Arc length <" + number(m_arcLength) + ">";
        return p;
    }
    switch (m_mode) {
    case Mode::Object:
        p.text = "Select closed curves to turn into clouds. Press Enter when done";
        p.selectObjects = true;
        break;
    case Mode::Rectangle:
        p.text = m_points.empty() ? "First corner of the rectangle" : "Other corner of the rectangle";
        if (!m_points.empty()) {
            p.orthoFrom = m_points[0];
            p.orthoSquare = true;
        }
        break;
    case Mode::Polygon:
        p.text = m_points.empty() ? "First point of the polygon"
                 : m_points.size() < 3 ? "Next point of the polygon"
                                       : "Next point of the polygon. Press Enter when done";
        break;
    case Mode::Freehand:
        p.text = m_dragging ? "Drag round the area; let go to close the cloud" : "Press and drag round the area to cloud";
        p.brushDrag = true;
        p.noSnap = true;
        break;
    }
    p.options.push_back({"ArcLength", number(m_arcLength)});
    if (m_points.empty()) {
        if (m_mode != Mode::Object) p.options.push_back({"Object", {}});
        if (m_mode != Mode::Rectangle) p.options.push_back({"Rectangle", {}});
        if (m_mode != Mode::Polygon) p.options.push_back({"Polygon", {}});
        if (m_mode != Mode::Freehand) p.options.push_back({"Freehand", {}});
    }
    p.options.push_back({"Style", m_calligraphy ? "Calligraphy" : "Normal"});
    if (m_mode == Mode::Object) p.options.push_back({"DeleteInput", m_deleteInput ? "Yes" : "No"});
    return p;
}

bool RevCloudCommand::option(const std::string& typed)
{
    if (isOption(typed, "arclength")) {
        m_askingLength = true;
        return true;
    }
    if (m_mode == Mode::Object && isOption(typed, "deleteinput")) {
        m_deleteInput = !m_deleteInput;
        return true;
    }
    if (isOption(typed, "style")) {
        m_calligraphy = !m_calligraphy;
        return true;
    }
    if (isOption(typed, "calligraphy") || (isOption(typed, "normal") && lower(typed).size() > 1)) {
        m_calligraphy = isOption(typed, "calligraphy");
        return true;
    }
    if (!m_points.empty() || m_dragging) return false;
    if (isOption(typed, "freehand")) m_mode = Mode::Freehand;
    else if (isOption(typed, "object")) m_mode = Mode::Object;
    else if (isOption(typed, "rectangle")) m_mode = Mode::Rectangle;
    else if (isOption(typed, "polygon")) m_mode = Mode::Polygon;
    else return false;
    return true;
}

Step RevCloudCommand::start(CommandContext& ctx, const std::string& args)
{
    if (s_arcLength) {
        m_arcLength = *s_arcLength;
    } else {
        // A fortieth of the active view's width.
        const auto v = ctx.viewNamed ? ctx.viewNamed("") : std::nullopt;
        m_arcLength = defaultCloudArcLength(v && v->halfWidth > 0 ? 2 * v->halfWidth : 40);
    }
    const std::string a = lower(args);
    if (a.find("rectangle") != std::string::npos) m_mode = Mode::Rectangle;
    else if (a.find("polygon") != std::string::npos) m_mode = Mode::Polygon;
    else if (a.find("freehand") != std::string::npos) m_mode = Mode::Freehand;
    // Curves selected before the command: made into clouds at once.
    if (m_mode == Mode::Object) {
        std::vector<ObjectId> curves;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) curves.push_back(id);
        if (!curves.empty()) return fromCurves(ctx, curves);
        ctx.doc.clearSelection();
    }
    return cont(prompt());
}

std::vector<ON_3dPoint> RevCloudCommand::outlineWith(const CommandContext& ctx, const std::optional<ON_3dPoint>& cursor) const
{
    std::vector<ON_3dPoint> pts = m_points;
    if (cursor) pts.push_back(*cursor);
    if (m_mode == Mode::Rectangle) {
        if (pts.size() < 2) return {};
        // In the construction plane through the first corner.
        const ON_Plane pl(pts[0], m_plane.xaxis, m_plane.yaxis);
        const ON_3dVector d = pts[1] - pts[0];
        const ON_3dVector X = (d * pl.xaxis) * pl.xaxis, Y = (d * pl.yaxis) * pl.yaxis;
        const double tol = ctx.doc.absoluteTolerance();
        if (X.Length() <= tol || Y.Length() <= tol) return {};
        return {pts[0], pts[0] + X, pts[0] + X + Y, pts[0] + Y};
    }
    if (pts.size() < 3) return {};
    return pts;
}

Preview RevCloudCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview p;
    if (m_mode == Mode::Freehand) {
        // The stroke so far, and the cloud it would close into.
        if (m_stroke.size() < 2) return p;
        p.guides.push_back(m_stroke);
        const std::vector<ON_3dPoint> corners = freehandCorners(m_stroke, m_arcLength);
        if (corners.size() >= 3) {
            RevCloudResult r = revCloudPolygon(corners, m_arcLength, ctx.doc.absoluteTolerance());
            if (r.curve) p.curves.push_back(std::shared_ptr<const ON_Curve>(r.curve.release()));
        }
        return p;
    }
    if (m_askingLength || m_mode == Mode::Object || m_points.empty()) return p;
    p.markers = m_points;
    const std::vector<ON_3dPoint> outline = outlineWith(ctx, cursor);
    if (outline.empty()) {
        p.guides.push_back({m_points.back(), cursor});
        return p;
    }
    PreviewPolyline guide = outline;
    guide.push_back(outline.front());
    p.guides.push_back(guide);
    RevCloudResult r = revCloudPolygon(outline, m_arcLength, ctx.doc.absoluteTolerance());
    if (r.curve) p.curves.push_back(std::shared_ptr<const ON_Curve>(r.curve.release()));
    return p;
}

Step RevCloudCommand::finish(CommandContext& ctx, std::vector<ObjectId> made, int arcs, const std::vector<ObjectId>& used)
{
    if (m_mode == Mode::Object && m_deleteInput)
        for (ObjectId id : used) ctx.doc.remove(id);
    ctx.doc.setSelection(made);
    s_arcLength = m_arcLength;
    s_deleteInput = m_deleteInput;
    s_calligraphy = m_calligraphy;
    std::string msg = made.size() == 1 ? "1 revision cloud" : std::to_string(made.size()) + " revision clouds";
    msg += " made (" + std::to_string(arcs) + " arcs).";
    return {Step::State::Done, {}, msg};
}

Step RevCloudCommand::fromCurves(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<ObjectId> made, used;
    int arcs = 0;
    std::string why;
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        RevCloudResult r = revCloud(*c, m_arcLength, tol);
        if (!r.curve) {
            why = r.why;
            continue;
        }
        addCloud(ctx, *r.curve, o->layer, made, arcs);
        used.push_back(id);
    }
    if (made.empty()) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, why.empty() ? "No closed curves selected." : why};
    }
    return finish(ctx, made, arcs, used);
}

Step RevCloudCommand::fromCorners(CommandContext& ctx, const std::vector<ON_3dPoint>& corners)
{
    RevCloudResult r = revCloudPolygon(corners, m_arcLength, ctx.doc.absoluteTolerance());
    if (!r.curve) return {Step::State::Cancelled, {}, r.why};
    std::vector<ObjectId> made;
    int arcs = 0;
    addCloud(ctx, *r.curve, -1, made, arcs);
    return finish(ctx, made, arcs, {});
}

Step RevCloudCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askingLength) {
        if (in.kind == Input::Kind::Enter) {
            m_askingLength = false;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > ctx.doc.absoluteTolerance())) return cont(prompt(), "Type an arc length more than 0.");
        m_arcLength = *v;
        m_askingLength = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text && option(in.text)) {
        if (m_mode != Mode::Object) ctx.doc.clearSelection();
        return cont(prompt());
    }
    if (m_mode == Mode::Object) {
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
            return fromCurves(ctx, ctx.doc.selected());
        }
        if (in.kind == Input::Kind::Text) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), "Select closed curves, then press Enter.");
    }
    if (m_mode == Mode::Freehand) {
        if (in.kind == Input::Kind::Drag) {
            if (!in.point.IsValid()) return cont(prompt());
            if (in.part == 0) {
                m_stroke.clear();
                m_dragging = true;
                m_plane = ctx.cplane;
            }
            if (!m_dragging) return cont(prompt());
            m_stroke.push_back(in.point);
            if (in.part != 2) return cont(prompt());
            m_dragging = false;
            const std::vector<ON_3dPoint> corners = freehandCorners(m_stroke, m_arcLength);
            m_stroke.clear();
            if (corners.size() < 3) return cont(prompt(), "Drag further round: the cloud needs at least three arcs.");
            return fromCorners(ctx, corners);
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        return cont(prompt(), "Press and drag in a viewport to draw the cloud.");
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    else if (in.kind == Input::Kind::Enter) {
        if (m_mode == Mode::Polygon && m_points.size() >= 3) return fromCorners(ctx, m_points);
        if (m_points.empty()) return {Step::State::Cancelled, {}, {}};
        return cont(prompt(), m_mode == Mode::Polygon ? "A polygon needs at least three points." : "Pick the other corner.");
    }
    if (!p) return cont(prompt(), in.kind == Input::Kind::Text ? "Unknown input: \"" + in.text + "\"" : std::string());
    ctx.lastPoint = p;
    if (m_points.empty()) m_plane = ctx.cplane;
    if (m_mode == Mode::Rectangle && m_points.size() == 1) {
        const std::vector<ON_3dPoint> corners = outlineWith(ctx, p);
        if (corners.empty()) return cont(prompt(), "The rectangle has no size.");
        return fromCorners(ctx, corners);
    }
    m_points.push_back(*p);
    return cont(prompt());
}

}  // namespace dn

DN_COMMAND("RevCloud", dn::RevCloudCommand())

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SlotCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "core/Hole.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// The last values used, while the program runs (0: not set yet, taken from the model's units).
double& slotLength()
{
    static double v = 0;
    return v;
}
double& slotWidth()
{
    static double v = 0;
    return v;
}
double& slotDepth()
{
    static double v = 0;  // 0: right through
    return v;
}
double& slotAngle()
{
    static double v = 0;  // degrees
    return v;
}

// 30 x 8 mm at first, in the model's unit (1 x 0.25 in inches).
double mm(const Document& doc, double millimetres, double inches)
{
    switch (doc.units()) {
    case ON::LengthUnitSystem::Inches: return inches;
    case ON::LengthUnitSystem::Feet: return inches / 12;
    default: return millimetres * ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    }
}
double lengthFor(const Document& doc) { return slotLength() > 0 ? slotLength() : mm(doc, 30, 1); }
double widthFor(const Document& doc) { return slotWidth() > 0 ? slotWidth() : mm(doc, 8, 0.25); }

std::string depthText(double d) { return d > 0 ? number(d) : "Through"; }

std::optional<double> numberOf(const std::string& text)
{
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != 0 || !std::isfinite(v)) return std::nullopt;
    return v;
}

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

PreviewPolyline outlinePoints(const ON_Curve& c)
{
    PreviewPolyline pl;
    const int n = 96;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= n; ++i) pl.push_back(c.PointAt(d.ParameterAt(double(i) / n)));
    return pl;
}

}  // namespace

std::unique_ptr<ON_Curve> slotOutline(const ON_Plane& frame, double length, double width, double angleRadians)
{
    if (!(width > 0) || !(length >= width) || !std::isfinite(length)) return nullptr;
    ON_Plane f = frame;
    f.Rotate(angleRadians, f.zaxis);
    const double r = 0.5 * width, half = 0.5 * length - r;
    if (half <= ON_ZERO_TOLERANCE * std::max(1.0, length)) return std::make_unique<ON_ArcCurve>(ON_Circle(f, r));
    // Counterclockwise about the frame's z: the bottom side, the right end, the top side, the left end.
    const ON_3dPoint a = f.PointAt(-half, -r), b = f.PointAt(half, -r), c = f.PointAt(half, r), d = f.PointAt(-half, r);
    auto pc = std::make_unique<ON_PolyCurve>();
    pc->Append(new ON_LineCurve(a, b));
    pc->Append(new ON_ArcCurve(ON_Arc(b, f.PointAt(half + r, 0), c)));
    pc->Append(new ON_LineCurve(c, d));
    pc->Append(new ON_ArcCurve(ON_Arc(d, f.PointAt(-half - r, 0), a)));
    return pc;
}

Prompt SlotCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    switch (m_ask) {
    case Ask::Length: p.text = "Slot length, end to end <" + number(lengthFor(ctx.doc)) + ">"; return p;
    case Ask::Width: p.text = "Slot width <" + number(widthFor(ctx.doc)) + ">"; return p;
    case Ask::Depth: p.text = "Slot depth (Through, or a number) <" + depthText(slotDepth()) + ">"; return p;
    case Ask::Angle: p.text = "Slot angle in degrees from the construction plane's X <" + number(slotAngle()) + ">"; return p;
    case Ask::None: break;
    }
    p.text = (m_slots || m_curves) ? "Centre of the next slot. Press Enter when done"
                                   : "Centre of the slot, on a face of a solid (off the solids: its outline on the construction plane)";
    p.faceUnderCursor = true;
    p.pointOffFace = true;  // a click off the solids: the outline on the construction plane
    p.options = {{"Length", number(lengthFor(ctx.doc))},
                 {"Width", number(widthFor(ctx.doc))},
                 {"Depth", depthText(slotDepth())},
                 {"Angle", number(slotAngle())}};
    return p;
}

Step SlotCommand::start(CommandContext& ctx, const std::string&) { return cont(prompt(ctx)); }

Step SlotCommand::done() const
{
    if (!m_slots && !m_curves) return {Step::State::Cancelled, {}, {}};
    std::string msg;
    if (m_slots) msg = std::to_string(m_slots) + (m_slots == 1 ? " slot made." : " slots made.");
    if (m_curves) msg += std::string(msg.empty() ? "" : " ") + std::to_string(m_curves) + (m_curves == 1 ? " slot outline drawn." : " slot outlines drawn.");
    return {Step::State::Done, {}, msg};
}

Step SlotCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::None) {
        const Ask ask = m_ask;
        m_ask = Ask::None;
        if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
        if (ask == Ask::Depth) {
            const std::string t = lower(in.text);
            if (t == "through" || t == "t") {
                slotDepth() = 0;
                return cont(prompt(ctx));
            }
            const auto v = numberOf(in.text);
            if (!v || *v < 0) return cont(prompt(ctx), "Type Through, or a depth more than 0.");
            slotDepth() = *v;
            return cont(prompt(ctx));
        }
        const auto v = numberOf(in.text);
        if (ask == Ask::Angle) {
            if (!v) return cont(prompt(ctx), "Type an angle in degrees.");
            slotAngle() = std::fmod(*v, 360.0);
            return cont(prompt(ctx));
        }
        if (!v || !(*v > 0)) return cont(prompt(ctx), "Type a number more than 0.");
        if (ask == Ask::Length) {
            if (*v < widthFor(ctx.doc)) return cont(prompt(ctx), "The length (end to end) must be at least the width (" + number(widthFor(ctx.doc)) + ").");
            slotLength() = *v;
        } else {
            if (*v > lengthFor(ctx.doc)) return cont(prompt(ctx), "The width must be at most the length (" + number(lengthFor(ctx.doc)) + ").");
            slotWidth() = *v;
        }
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done();
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (t == "length") m_ask = Ask::Length;
        else if (t == "width") m_ask = Ask::Width;
        else if (t == "depth") m_ask = Ask::Depth;
        else if (t == "angle") m_ask = Ask::Angle;
        else if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return outlineAt(ctx, *p);
        else return cont(prompt(ctx), "Click a face of a solid where the slot goes, or a point for its outline.");
        return cont(prompt(ctx));
    }
    const double angle = slotAngle() * ON_PI / 180.0;
    const double tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Face) {
        const ON_Brep* b = brepOf(ctx, in.object);
        if (!b || in.part < 0) return cont(prompt(ctx), "Click a face of a solid where the slot goes.");
        if (!b->IsSolid()) return cont(prompt(ctx), "Slots are cut in closed solids.");
        const ON_Plane frame = holeFrame(*b, in.part, in.point, ctx.cplane);
        auto outline = slotOutline(frame, lengthFor(ctx.doc), widthFor(ctx.doc), angle);
        if (!outline) return cont(prompt(ctx), "The slot's length must be at least its width.");
        HoleResult r = cutHole(*b, *outline, -frame.zaxis, slotDepth(), tol);
        if (!r.brep) return cont(prompt(ctx), r.why);
        ctx.doc.replace(in.object, *r.brep);
        if (recordsUndo()) {  // each slot its own undo step
            ctx.doc.endUndo();
            ctx.doc.beginUndo(name());
        }
        ++m_slots;
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Point && in.point.IsValid()) return outlineAt(ctx, in.point);
    return cont(prompt(ctx), "Click a face of a solid where the slot goes, or a point for its outline.");
}

// A point off the solids (clicked or typed): the slot's outline as a closed curve on the construction plane there.
Step SlotCommand::outlineAt(CommandContext& ctx, const ON_3dPoint& at)
{
    ON_Plane frame = ctx.cplane;
    frame.origin = frame.ClosestPointTo(at);
    frame.UpdateEquation();
    auto outline = slotOutline(frame, lengthFor(ctx.doc), widthFor(ctx.doc), slotAngle() * ON_PI / 180.0);
    if (!outline) return cont(prompt(ctx), "The slot's length must be at least its width.");
    if (ObjectId id = ctx.doc.add(*outline)) ctx.doc.setSelection({id});
    if (recordsUndo()) {
        ctx.doc.endUndo();
        ctx.doc.beginUndo(name());
    }
    ++m_curves;
    return cont(prompt(ctx));
}

Preview SlotCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_ask != Ask::None || !cursor.IsValid()) return pv;
    ON_Plane frame = ctx.cplane;
    frame.origin = cursor;
    frame.UpdateEquation();
    if (ctx.faceUnderCursor)
        if (const ON_Brep* b = brepOf(ctx, ctx.faceUnderCursor->first)) frame = holeFrame(*b, ctx.faceUnderCursor->second, cursor, ctx.cplane);
    auto outline = slotOutline(frame, lengthFor(ctx.doc), widthFor(ctx.doc), slotAngle() * ON_PI / 180.0);
    if (!outline) return pv;
    pv.shapes.push_back(outlinePoints(*outline));
    pv.highlight = true;
    if (ctx.faceUnderCursor) pv.arrows.push_back({cursor, -frame.zaxis, 1});
    pv.readout = lengthText(ctx.doc, lengthFor(ctx.doc)) + " x " + lengthText(ctx.doc, widthFor(ctx.doc));
    return pv;
}

}  // namespace dn

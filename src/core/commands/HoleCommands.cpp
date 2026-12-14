// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "HoleCommands.h"
#include "core/commands/PickedParts.h"  // card 37E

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

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// The last values used, while the program runs. Diameter unset: 10 mm in the model's unit (half an inch in inches).
double& holeDiameter()
{
    static double d = 0;
    return d;
}
double& roundHoleDepth()
{
    static double d = 0;  // 0: right through
    return d;
}
double& makeHoleDepth()
{
    static double d = 0;
    return d;
}
double& placeRotation()
{
    static double a = 0;  // degrees
    return a;
}
bool& roundHoleCPlaneZ()
{
    static bool z = false;
    return z;
}
// Batch 33A (docs/commands/ai_native_intents.md): the hole's head, kept for the next run as the others are. The head's
// sizes unset (0): from the hole's diameter (a counterbore 1.8 times as wide and 0.6 times as deep as the hole is wide,
// a countersink twice as wide, 90 degrees).
HoleHead& roundHoleHead()
{
    static HoleHead h;
    return h;
}
const char* headName(HoleHead::Kind k)
{
    return k == HoleHead::Kind::Counterbore ? "Counterbore" : k == HoleHead::Kind::Countersink ? "Countersink" : "None";
}
HoleHead headFor(double diameter, int kind)
{
    HoleHead h = roundHoleHead();
    h.kind = HoleHead::Kind(kind);
    if (!(h.diameter > 0)) h.diameter = (h.kind == HoleHead::Kind::Countersink ? 2.0 : 1.8) * diameter;
    if (!(h.depth > 0)) h.depth = 0.6 * diameter;
    if (!(h.angle > 0)) h.angle = 90;
    return h;
}

double diameterFor(const Document& doc)
{
    if (holeDiameter() > 0) return holeDiameter();
    switch (doc.units()) {
    case ON::LengthUnitSystem::Inches: return 0.5;
    case ON::LengthUnitSystem::Feet: return 0.05;
    default: return 10.0 * ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    }
}

std::string depthText(double d) { return d > 0 ? number(d) : "Through"; }

// "Through" (or 0) or a number more than 0; nothing for anything else.
std::optional<double> parseDepth(const std::string& text)
{
    if (lower(text) == "through" || lower(text) == "t") return 0.0;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != 0 || !std::isfinite(v) || v < 0) return std::nullopt;
    return v;
}

}  // namespace

// ---------------------------------------------------------------- RoundHole

Prompt RoundHoleCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    if (m_ask == Ask::Diameter) {
        p.text = "Hole diameter <" + number(diameterFor(ctx.doc)) + ">";
        return p;
    }
    if (m_ask == Ask::Depth) {
        p.text = "Hole depth (Through, or a number) <" + depthText(roundHoleDepth()) + ">";
        return p;
    }
    const HoleHead head = headFor(diameterFor(ctx.doc), m_headKind);
    if (m_ask == Ask::HeadDiameter) {
        p.text = std::string(headName(head.kind)) + " diameter <" + number(head.diameter) + ">";
        return p;
    }
    if (m_ask == Ask::HeadDepth) {
        p.text = "Counterbore depth <" + number(head.depth) + ">";
        return p;
    }
    if (m_ask == Ask::HeadAngle) {
        p.text = "Countersink angle (degrees) <" + number(head.angle) + ">";
        return p;
    }
    p.text = m_holes ? "Centre of the next hole. Press Enter when done" : "Centre of the hole, on a face of a solid";
    p.faceUnderCursor = true;
    p.options = {{"Diameter", number(diameterFor(ctx.doc))},
                 {"Depth", depthText(roundHoleDepth())},
                 {"Direction", m_cplaneZ ? "CPlaneZ" : "Normal"},
                 {"Head", headName(head.kind)}};
    if (head.kind != HoleHead::Kind::None) p.options.push_back({"HeadDiameter", number(head.diameter)});
    if (head.kind == HoleHead::Kind::Counterbore) p.options.push_back({"HeadDepth", number(head.depth)});
    if (head.kind == HoleHead::Kind::Countersink) p.options.push_back({"HeadAngle", number(head.angle)});
    return p;
}

Step RoundHoleCommand::start(CommandContext& ctx, const std::string&)
{
    m_cplaneZ = roundHoleCPlaneZ();
    m_headKind = int(roundHoleHead().kind);
    // Card 37E: faces picked before it (select_parts, Ctrl+Shift click): Enter makes a hole in the middle of each (the
    // options are set first), or click where on a face as usual.
    m_picked = pickedPartInputs(ctx, false);
    return cont(prompt(ctx), m_picked.empty() ? std::string()
                                              : std::to_string(m_picked.size()) + " picked face(s): Enter makes a hole in the middle of each (set Diameter, "
                                                                                  "Depth ... first), or click where the hole goes.");
}

Step RoundHoleCommand::done() const
{
    roundHoleCPlaneZ() = m_cplaneZ;
    roundHoleHead().kind = HoleHead::Kind(m_headKind);
    if (!m_holes) return {Step::State::Cancelled, {}, {}};
    return {Step::State::Done, {}, std::to_string(m_holes) + (m_holes == 1 ? " hole made." : " holes made.")};
}

ON_3dVector RoundHoleCommand::direction(const CommandContext& ctx, const ON_Brep& b, int face, const ON_3dPoint& at) const
{
    const ON_3dVector in = inwardAt(b, face, at);
    if (!m_cplaneZ || !in.IsValid()) return in;
    ON_3dVector z = ctx.cplane.zaxis;
    return z * in < 0 ? -z : z;
}

Step RoundHoleCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::None) {
        const Ask ask = m_ask;
        m_ask = Ask::None;
        if (in.kind == Input::Kind::Escape) return cont(prompt(ctx));
        if (in.kind == Input::Kind::Text) {
            if (ask == Ask::Diameter || ask == Ask::HeadDiameter || ask == Ask::HeadDepth || ask == Ask::HeadAngle) {
                char* end = nullptr;
                const double v = std::strtod(in.text.c_str(), &end);
                if (end == in.text.c_str() || !(v > 0) || !std::isfinite(v) || (ask == Ask::HeadAngle && v >= 180))
                    return cont(prompt(ctx), ask == Ask::HeadAngle ? "Type an angle more than 0 and less than 180."
                                             : ask == Ask::Diameter ? "Type a diameter more than 0." : "Type a number more than 0.");
                if (ask == Ask::Diameter) holeDiameter() = v;
                else if (ask == Ask::HeadDiameter) roundHoleHead().diameter = v;
                else if (ask == Ask::HeadDepth) roundHoleHead().depth = v;
                else roundHoleHead().angle = v;
            } else {
                auto d = parseDepth(in.text);
                if (!d) return cont(prompt(ctx), "Type Through, or a depth more than 0.");
                roundHoleDepth() = *d;
            }
        }
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Enter && !m_picked.empty()) {
        // Card 37E: a hole in the middle of each face picked before the command.
        const std::vector<Input> faces = std::move(m_picked);
        m_picked.clear();
        Step last = cont(prompt(ctx));
        for (const Input& f : faces) {
            last = input(ctx, f);
            if (last.state != Step::State::Continue) return last;
            if (!last.message.empty()) return last;  // refused (not a solid ...): said, and it waits
        }
        return done();
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done();
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (t == "diameter") m_ask = Ask::Diameter;
        else if (t == "depth") m_ask = Ask::Depth;
        else if (t == "direction") m_cplaneZ = !m_cplaneZ;
        else if (t == "head") {  // batch 33A: None, Counterbore, Countersink in turn
            m_headKind = (m_headKind + 1) % 3;  // None, Counterbore, Countersink
        } else if (t == "headdiameter" && m_headKind != int(HoleHead::Kind::None)) m_ask = Ask::HeadDiameter;
        else if (t == "headdepth" && m_headKind == int(HoleHead::Kind::Counterbore)) m_ask = Ask::HeadDepth;
        else if (t == "headangle" && m_headKind == int(HoleHead::Kind::Countersink)) m_ask = Ask::HeadAngle;
        else return cont(prompt(ctx), "Click a face of a solid where the hole goes.");
        return cont(prompt(ctx));
    }
    const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0) return cont(prompt(ctx), "Click a face of a solid where the hole goes.");
    if (!b->IsSolid()) return cont(prompt(ctx), "Holes are made in closed solids.");
    HoleResult r = roundHole(*b, in.point, direction(ctx, *b, in.part, in.point), diameterFor(ctx.doc), roundHoleDepth(),
                             ctx.doc.absoluteTolerance(), headFor(diameterFor(ctx.doc), m_headKind));
    if (!r.brep) return cont(prompt(ctx), r.why);
    ctx.doc.replace(in.object, *r.brep);
    // Each hole its own undo step when a person clicks them; card 39M2c: one step for the whole run when an AI client or
    // a script drives it (one call, one undo).
    if (recordsUndo() && ctx.windows()) {
        ctx.doc.endUndo();
        ctx.doc.beginUndo(name());
    }
    ++m_holes;
    return cont(prompt(ctx));
}

Preview RoundHoleCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_ask != Ask::None || !cursor.IsValid() || !ctx.faceUnderCursor) return pv;
    const ON_Brep* b = brepOf(ctx, ctx.faceUnderCursor->first);
    if (!b) return pv;
    ON_3dVector dir = direction(ctx, *b, ctx.faceUnderCursor->second, cursor);
    if (!dir.Unitize()) return pv;
    ON_Plane pl(cursor, dir);
    pv.shapes.push_back(circleGuide(cursor, dir, pl.xaxis, 0.5 * diameterFor(ctx.doc)));
    if (const HoleHead head = headFor(diameterFor(ctx.doc), m_headKind); head.kind != HoleHead::Kind::None)
        pv.shapes.push_back(circleGuide(cursor, dir, pl.xaxis, 0.5 * head.diameter));
    pv.highlight = true;
    pv.arrows.push_back({cursor, dir, 1});
    pv.readout = "⌀ " + lengthText(ctx.doc, diameterFor(ctx.doc));
    return pv;
}

// ---------------------------------------------------------------- MakeHole

Prompt MakeHoleCommand::prompt(const CommandContext&) const
{
    Prompt p;
    if (m_askDepth) {
        p.text = "Hole depth (Through, or a number) <" + depthText(makeHoleDepth()) + ">";
        return p;
    }
    if (m_curves.empty()) {
        p.text = "Closed planar curves for the holes' shapes. Press Enter when done";
        p.selectObjects = true;
    } else {
        p.text = "Solid to make the holes in (click a face of it)";
        p.pickFaces = true;
    }
    p.options = {{"Depth", depthText(makeHoleDepth())}};
    return p;
}

Step MakeHoleCommand::start(CommandContext& ctx, const std::string&) { return cont(prompt(ctx)); }

Step MakeHoleCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askDepth) {
        m_askDepth = false;
        if (in.kind == Input::Kind::Text) {
            auto d = parseDepth(in.text);
            if (!d) return cont(prompt(ctx), "Type Through, or a depth more than 0.");
            makeHoleDepth() = *d;
        }
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Text && lower(in.text) == "depth") {
        m_askDepth = true;
        return cont(prompt(ctx));
    }
    if (m_curves.empty()) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select curves in a viewport, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx, id)) m_curves.push_back(id);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, "Select closed planar curves first."};
        ctx.doc.clearSelection();
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0) return cont(prompt(ctx), "Click a face of a solid.");
    if (!b->IsSolid()) return cont(prompt(ctx), "Holes are made in closed solids.");
    const double tol = ctx.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> solid(new ON_Brep(*b));
    int made = 0;
    std::string why;
    for (ObjectId id : m_curves) {
        const ON_Curve* c = curveOf(ctx, id);
        if (!c) continue;
        HoleResult r = cutHole(*solid, *c, holeDirection(*solid, *c, tol), makeHoleDepth(), tol);
        if (!r.brep) {
            if (why.empty()) why = r.why;
            continue;
        }
        solid = std::move(r.brep);
        ++made;
    }
    if (!made) return {Step::State::Cancelled, {}, why.empty() ? "No hole was made." : why};
    ctx.doc.replace(in.object, *solid);
    std::string msg = std::to_string(made) + (made == 1 ? " hole made." : " holes made.");
    if (made < int(m_curves.size())) msg += " " + std::to_string(int(m_curves.size()) - made) + " skipped: " + why;
    return {Step::State::Done, {}, msg};
}

// ---------------------------------------------------------------- PlaceHole, RevolvedHole

Prompt PlaceHoleCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Curve:
        p.text = m_revolved ? "Section of the hole (an open planar curve, half the hole)" : "Closed planar curve for the hole's outline";
        p.pickCurve = true;
        break;
    case Stage::Base: p.text = "Base point on the outline (Enter: its middle)"; break;
    case Stage::AxisFrom: p.text = "Centre line: point at the hole's mouth"; break;
    case Stage::AxisTo: p.text = "Centre line: point further into the hole"; p.orthoFrom = m_axisFrom; break;
    case Stage::Place:
        p.text = m_holes ? "Where the next hole goes. Press Enter when done" : "Where the hole goes, on a face of a solid";
        p.faceUnderCursor = true;
        if (!m_revolved) p.options = {{"Depth", depthText(makeHoleDepth())}, {"Rotation", number(placeRotation())}};
        break;
    case Stage::Depth: p.text = "Hole depth (Through, or a number) <" + depthText(makeHoleDepth()) + ">"; break;
    case Stage::Rotation: p.text = "Turn the outline by (degrees) <" + number(placeRotation()) + ">"; break;
    }
    return p;
}

Step PlaceHoleCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step PlaceHoleCommand::done(CommandContext& ctx)
{
    if (m_curve) ctx.doc.select(m_curve, false);  // the curve was lit up while it was in use
    if (!m_holes) return {Step::State::Cancelled, {}, {}};
    return {Step::State::Done, {}, std::to_string(m_holes) + (m_holes == 1 ? " hole made." : " holes made.")};
}

Step PlaceHoleCommand::input(CommandContext& ctx, const Input& in)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_stage == Stage::Depth || m_stage == Stage::Rotation) {
        const Stage was = m_stage;
        m_stage = Stage::Place;
        if (in.kind == Input::Kind::Text) {
            if (was == Stage::Depth) {
                auto d = parseDepth(in.text);
                if (!d) return cont(prompt(), "Type Through, or a depth more than 0.");
                makeHoleDepth() = *d;
            } else {
                auto a = parseNumber(in.text);
                if (!a) return cont(prompt(), "Type an angle in degrees.");
                placeRotation() = *a;
            }
        }
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Place) return done(ctx);
        if (m_curve) ctx.doc.select(m_curve, false);
        return {Step::State::Cancelled, {}, {}};
    }
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) point = in.point;
    else if (in.kind == Input::Kind::Text && m_stage != Stage::Place) point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (point) ctx.lastPoint = point;
    switch (m_stage) {
    case Stage::Curve: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const ON_Curve* c = in.kind == Input::Kind::Curve ? curveOf(ctx, in.object) : nullptr;
        if (!c) return cont(prompt(), "Pick a curve.");
        ON_Plane pl;
        if (!c->IsPlanar(&pl, tol) && !c->IsLinear(tol)) return cont(prompt(), "The curve must be planar.");
        if (!m_revolved && !c->IsClosed()) return cont(prompt(), "The outline must be a closed curve.");
        if (m_revolved && c->IsClosed()) return cont(prompt(), "The section must be an open curve (half the hole).");
        m_curve = in.object;
        // Lit up (selected) while the command uses it, so it is clear which curve was taken.
        ctx.doc.clearSelection();
        ctx.doc.select(m_curve);
        m_stage = m_revolved ? Stage::AxisFrom : Stage::Base;
        return cont(prompt());
    }
    case Stage::Base:
        if (in.kind == Input::Kind::Enter) {
            const ON_Curve* c = curveOf(ctx, m_curve);
            if (!c) return {Step::State::Cancelled, {}, {}};
            m_base = c->BoundingBox().Center();
        } else if (point) {
            m_base = *point;
        } else {
            return cont(prompt(), "Pick a point, or press Enter for the middle.");
        }
        m_stage = Stage::Place;
        return cont(prompt());
    case Stage::AxisFrom:
        if (!point) return cont(prompt(), "Pick a point.");
        m_axisFrom = *point;
        m_stage = Stage::AxisTo;
        return cont(prompt());
    case Stage::AxisTo:
        if (!point || point->DistanceTo(m_axisFrom) <= tol) return cont(prompt(), "Pick a second point, away from the first.");
        m_axis = ON_Line(m_axisFrom, *point);
        m_stage = Stage::Place;
        return cont(prompt());
    case Stage::Place: {
        if (in.kind == Input::Kind::Enter) return done(ctx);
        if (in.kind == Input::Kind::Text) {
            const std::string t = lower(in.text);
            if (!m_revolved && t == "depth") m_stage = Stage::Depth;
            else if (!m_revolved && t == "rotation") m_stage = Stage::Rotation;
            else return cont(prompt(), "Click a face of a solid where the hole goes.");
            return cont(prompt());
        }
        const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!b || in.part < 0 || !c) return cont(prompt(), "Click a face of a solid where the hole goes.");
        if (!b->IsSolid()) return cont(prompt(), "Holes are made in closed solids.");
        const ON_Plane frame = holeFrame(*b, in.part, in.point, ctx.cplane);
        HoleResult r = m_revolved ? revolvedHole(*b, *c, m_axis, frame, tol)
                                  : placeHole(*b, *c, m_base, frame, placeRotation() * ON_PI / 180, makeHoleDepth(), ctx.cplane, tol);
        if (!r.brep) return cont(prompt(), r.why);
        ctx.doc.replace(in.object, *r.brep);
        if (recordsUndo() && ctx.windows()) {  // card 39M2c: as RoundHole
            ctx.doc.endUndo();
            ctx.doc.beginUndo(name());
        }
        ++m_holes;
        return cont(prompt());
    }
    default: break;
    }
    return cont(prompt());
}

Preview PlaceHoleCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::AxisTo && cursor.IsValid()) {
        pv.guides = {{m_axisFrom, cursor}};
        pv.markers = {m_axisFrom};
        return pv;
    }
    if (m_stage != Stage::Place || !cursor.IsValid() || !ctx.faceUnderCursor) return pv;
    const ON_Brep* b = brepOf(ctx, ctx.faceUnderCursor->first);
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!b || !c) return pv;
    const ON_Plane frame = holeFrame(*b, ctx.faceUnderCursor->second, cursor, ctx.cplane);
    pv.highlight = true;
    if (m_revolved) {
        // The section and its mirror across the centre line: the hole seen cut in half.
        const ON_Xform x = sectionPlacement(m_axis, frame);
        for (int k = 0; k < 2; ++k) {
            std::shared_ptr<ON_Curve> s(c->DuplicateCurve());
            if (k) {
                ON_Xform half;
                half.Rotation(ON_PI, m_axis.Direction(), m_axis.from);
                s->Transform(half);
            }
            s->Transform(x);
            pv.curves.push_back(s);
        }
    } else if (auto placed = placedOutline(*c, m_base, frame, placeRotation() * ON_PI / 180, ctx.cplane, ctx.doc.absoluteTolerance())) {
        pv.curves.push_back(std::shared_ptr<ON_Curve>(placed.release()));
    }
    pv.arrows.push_back({cursor, -frame.zaxis, 1});
    return pv;
}

}  // namespace dn

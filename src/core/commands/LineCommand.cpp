// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LineCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/Document.h"
#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/SurfaceTools.h"
#include "core/LineTangents.h"
#include "core/CurveMath.h"
#include "core/commands/DrawPartialsCommands.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

// The curve clicked (a curve object, or a surface's edge), as the piece of it there, and the parameter on that piece.
std::shared_ptr<ON_Curve> pickedCurve(const CommandContext& ctx, const Input& in, double& t)
{
    if (in.kind != Input::Kind::Edge && in.kind != Input::Kind::Curve) return nullptr;
    const Object* o = ctx.doc.find(in.object);
    if (!o) return nullptr;
    const ON_Curve* c = nullptr;
    if (in.kind == Input::Kind::Curve || in.part < 0) c = ON_Curve::Cast(o->geometry.get());
    else if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && in.part < b->m_E.Count()) c = &b->m_E[in.part];
    if (!c) return nullptr;
    t = closestParameter(*c, in.point);
    return std::shared_ptr<ON_Curve>(pieceAt(*c, t).release());
}

bool picksCurve(int mode, int stage)
{
    return stage == 6 || stage == 7 || (stage == 3 && (mode == 5 || mode == 8));  // Curve1, Curve2; Start of the From ways
}

}  // namespace

LineCommand::Stage LineCommand::firstStage() const
{
    switch (m_mode) {
    case Mode::Angled:
    case Mode::FourPoint: return Stage::RefStart;
    case Mode::Perp2:
    case Mode::Tan2:
    case Mode::TanPerp: return Stage::Curve1;
    default: return Stage::Start;
    }
}

void LineCommand::setMode(Mode m)
{
    m_mode = m_mode == m ? Mode::Plain : m;  // chosen again: back to a plain line
    if (m_mode != Mode::Plain) m_vertical = false;
    m_stage = firstStage();
    m_lock.reset();
    m_length.reset();
}

Prompt LineCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::RefStart: p.text = m_mode == Mode::Angled ? tr("Start of reference line") : tr("Start of direction"); break;
    case Stage::RefEnd: p.text = m_mode == Mode::Angled ? tr("End of reference line") : tr("End of direction"); break;
    case Stage::Angle: p.text = tr("Angle from the reference line, in degrees"); return p;
    case Stage::Curve1:
        p.text = m_mode == Mode::Perp2 ? tr("First curve, near where the line meets it") : tr("Curve to be tangent to, near where it touches");
        break;
    case Stage::Curve2:
        if (m_mode == Mode::PerpTo) p.text = tr("Curve to end on, at right angles");
        else if (m_mode == Mode::Tan2) p.text = tr("Second curve to be tangent to, near where it touches");
        else p.text = tr("Curve to end on at right angles, near where it meets it");
        break;
    case Stage::Start:
        if (m_mode == Mode::Bisector) p.text = tr("Corner of the angle");
        else if (m_mode == Mode::Normal) p.text = tr("Point on a surface");
        else if (m_mode == Mode::PerpFrom || m_mode == Mode::TanFrom) p.text = tr("Point on a curve");
        else p.text = m_bothSides ? tr("Middle of line") : tr("Start of line");
        break;
    case Stage::Side1: p.text = tr("Point on the first side of the angle"); break;
    case Stage::Side2: p.text = tr("Point on the second side of the angle"); break;
    case Stage::End:
        if (m_lock) p.text = tr("End of line (or length)");
        else p.text = m_length ? tr("Direction of line") : (m_vertical ? tr("End of line (or length)") : tr("End of line"));
        break;
    }
    p.faceUnderCursor = m_mode == Mode::Normal && m_stage == Stage::Start;
    p.curveUnderCursor = picksCurve(int(m_mode), int(m_stage));
    // The end of a line whose direction is set lies on that line: in any view (Perspective too) the cursor gives the
    // point of it nearest the mouse, so the length follows the mouse along the line.
    if (m_stage == Stage::End && !m_length) {
        if (m_lock) p.constrainTo = ON_Line(m_start, m_start + *m_lock);
        else if (m_vertical) p.constrainTo = ON_Line(m_start, m_start + m_up);
    }
    p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}};
    if (m_mode == Mode::Plain) p.options.push_back({"Vertical", m_vertical ? "Yes" : "No"});
    if (m_stage == firstStage() || (m_mode == Mode::Plain && m_stage == Stage::Start)) {
        p.options.push_back({"Angled", ""});
        p.options.push_back({"Bisector", ""});
        p.options.push_back({"FourPoint", ""});
        p.options.push_back({"Normal", ""});
        p.options.push_back({"Perpendicular", ""});
        p.options.push_back({"Tangent", ""});
        if (m_mode == Mode::Plain) p.options.push_back({"Extension", ""});
    }
    if (m_mode == Mode::Normal) p.options.push_back({"Flip", m_flip ? "Yes" : "No"});
    return p;
}

bool LineCommand::toggleOption(const std::string& typed)
{
    // An option is chosen by typing its name or a unique beginning of it ("b" for BothSides).
    const std::string t = lower(typed);
    if (t.empty()) return false;
    auto is = [&](const char* name) { return std::string(name).rfind(t, 0) == 0; };
    if (is("bothsides")) {
        m_bothSides = !m_bothSides;
        return true;
    }
    if (m_mode == Mode::Plain && is("vertical")) {
        m_vertical = !m_vertical;
        return true;
    }
    if (m_mode == Mode::Normal && is("flip")) {
        m_flip = !m_flip;
        if (m_lock) m_lock = -*m_lock;
        return true;
    }
    const bool choosing = m_stage == firstStage() || (m_mode == Mode::Plain && m_stage == Stage::Start);
    if (choosing && t.size() > 1) {
        // The two-curve ways and Perpendicular To by their whole names; Perpendicular and Tangent alone: from a curve.
        if (t == "perpendicularto") return setMode(Mode::PerpTo), true;
        if (t == "perpendicular2curves") return setMode(Mode::Perp2), true;
        if (t == "tangent2curves") return setMode(Mode::Tan2), true;
        if (t == "tangentperpendicular") return setMode(Mode::TanPerp), true;
        if (t == "perpendicularfrom" || (is("perpendicular") && t.size() >= 2)) return setMode(Mode::PerpFrom), true;
        if (t == "tangentfrom" || is("tangent")) return setMode(Mode::TanFrom), true;
        if (is("angled")) return setMode(Mode::Angled), true;
        if (is("bisector")) return setMode(Mode::Bisector), true;
        if (is("fourpoint")) return setMode(Mode::FourPoint), true;
        if (is("normal")) return setMode(Mode::Normal), true;
    }
    return false;
}

Step LineCommand::start(CommandContext& ctx, const std::string& args)
{
    // Menu entries such as "Curve > Line > Vertical to CPlane" or "Line, Angled" start Line with an option set.
    const std::string a = lower(args);
    if (a.find("extension") != std::string::npos) {  // docs/commands/draw_partials_finish.md
        m_sub = makeExtension(false);
        return m_sub->start(ctx, args);
    }
    if (a.find("vertical") != std::string::npos) m_vertical = true;
    if (a.find("bothsides") != std::string::npos || a.find("both sides") != std::string::npos) m_bothSides = true;
    const bool two = a.find("2 curves") != std::string::npos || a.find("2curves") != std::string::npos;
    if (a.find("tangent, perpendicular") != std::string::npos) m_mode = Mode::TanPerp;
    else if (a.find("perpendicular") != std::string::npos && two) m_mode = Mode::Perp2;
    else if (a.find("tangent") != std::string::npos && two) m_mode = Mode::Tan2;
    else if (a.find("perpendicular to") != std::string::npos) m_mode = Mode::PerpTo;
    else if (a.find("perpendicular") != std::string::npos) m_mode = Mode::PerpFrom;
    else if (a.find("tangent") != std::string::npos) m_mode = Mode::TanFrom;
    else if (a.find("angled") != std::string::npos) m_mode = Mode::Angled;
    else if (a.find("bisector") != std::string::npos) m_mode = Mode::Bisector;
    else if (a.find("fourpoint") != std::string::npos || a.find("4 points") != std::string::npos) m_mode = Mode::FourPoint;
    else if (a.find("normal") != std::string::npos) m_mode = Mode::Normal;
    m_stage = firstStage();
    return cont(prompt());
}

std::optional<ON_Line> LineCommand::lineTo(const CommandContext& ctx, const ON_3dPoint& end) const
{
    ON_3dVector dir = end - m_start;
    if (m_lock) {
        // The direction is set: the end (or the length typed) only says how far, and which way.
        const double len = m_length ? *m_length : dir * *m_lock;
        dir = len * *m_lock;
    } else if (m_vertical) {
        // Vertical: along the construction plane normal; the picked distance sets the length.
        const double len = m_length ? *m_length : dir.Length();
        dir = (len >= 0 ? 1.0 : -1.0) * m_up * std::abs(len);
    } else if (m_length) {
        if (!dir.Unitize()) return std::nullopt;
        dir *= *m_length;
    }
    if (dir.Length() <= ctx.doc.absoluteTolerance()) return std::nullopt;
    if (m_bothSides) return ON_Line(m_start - dir, m_start + dir);
    return ON_Line(m_start, m_start + dir);
}

Step LineCommand::finish(CommandContext& ctx, const ON_3dPoint& end)
{
    auto line = lineTo(ctx, end);
    if (!line) return cont(prompt(), tr("Line length is zero; pick another end point."));
    ctx.doc.setSelection({ctx.doc.add(ON_LineCurve(*line))});  // card CMDFIX2 (6): left selected, like Box
    return {Step::State::Done, {}, {}};
}

Step LineCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_sub) return m_sub->input(ctx, in);
    if (in.kind == Input::Kind::Text && m_mode == Mode::Plain && m_stage == Stage::Start && !m_start.IsValid()) {
        const std::string t = lower(in.text);
        if (t.size() >= 2 && std::string("extension").rfind(t, 0) == 0) {
            m_sub = makeExtension(false);
            return m_sub->start(ctx, {});
        }
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};  // card section 9, item 1

    if (m_stage == Stage::Angle) {
        const auto a = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!a) return cont(prompt(), tr("Type an angle in degrees."));
        // The reference turned by the angle round the construction plane's normal (anticlockwise seen from above);
        // a reference along that normal turns round the plane's x axis.
        ON_3dVector ref = m_ref1 - m_ref0;
        ref.Unitize();
        ON_3dVector axis = ctx.cplane.zaxis;
        if (ON_CrossProduct(ref, axis).Length() < 1e-9) axis = ctx.cplane.xaxis;
        ref.Rotate(*a * ON_PI / 180.0, axis);
        m_lock = ref;
        m_stage = Stage::Start;
        return cont(prompt());
    }

    // Curves picked: the From ways' start, the two-curve ways, Perpendicular To's curve.
    if (picksCurve(int(m_mode), int(m_stage))) {
        if (in.kind == Input::Kind::Text && toggleOption(in.text)) return cont(prompt());
        double t = 0;
        auto c = pickedCurve(ctx, in, t);
        if (!c) return cont(prompt(), tr("Click a curve or an edge."));
        const double tol = ctx.doc.absoluteTolerance();
        if (m_stage == Stage::Start) {  // PerpFrom, TanFrom: the direction there
            m_start = c->PointAt(t);
            ON_3dVector tangent = c->TangentAt(t);
            m_lock = m_mode == Mode::TanFrom ? tangent : acrossCurve(*c, t, ctx.cplane.zaxis);
            m_up = ctx.cplane.zaxis;
            ctx.lastPoint = m_start;
            m_stage = Stage::End;
            return cont(prompt());
        }
        if (m_stage == Stage::Curve1) {
            m_curve = c;
            m_curveT = t;
            m_stage = Stage::Curve2;
            return cont(prompt());
        }
        // Curve2: the line found.
        std::optional<ON_Line> line;
        if (m_mode == Mode::PerpTo) {
            const auto foot = perpendicularFoot(*c, m_start, t);
            if (foot) line = ON_Line(m_start, c->PointAt(*foot));
            if (line && line->Length() <= tol) line.reset();
        } else {
            const TwoCurveLine kind = m_mode == Mode::Perp2 ? TwoCurveLine::Perpendicular : m_mode == Mode::Tan2 ? TwoCurveLine::Tangent
                                                                                                                  : TwoCurveLine::TangentPerpendicular;
            line = lineBetween(*m_curve, m_curveT, *c, t, kind, ctx.cplane.zaxis, tol);
        }
        if (!line) {
            const std::string what = m_mode == Mode::PerpTo ? tr("No line from the start meets that curve at right angles near there.")
                               : m_mode == Mode::Perp2 ? tr("No line is perpendicular to both near where you picked: pick closer.")
                               : m_mode == Mode::Tan2 ? tr("No line is tangent to both near where you picked: pick closer.")
                                                      : tr("No line is tangent to the first and perpendicular to the second near there: pick closer.");
            return cont(prompt(), what);
        }
        ctx.doc.setSelection({ctx.doc.add(ON_LineCurve(*line))});  // card CMDFIX2 (6): left selected, like Box
        return {Step::State::Done, {}, {}};
    }

    // Normal: the point is on a face, the line along the face's normal there.
    if (m_mode == Mode::Normal && m_stage == Stage::Start) {
        if (toggleOption(in.kind == Input::Kind::Text ? in.text : std::string())) return cont(prompt());
        if (in.kind != Input::Kind::Face) return cont(prompt(), tr("Click a point on a surface."));
        const Object* o = ctx.doc.find(in.object);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), tr("Click a point on a surface."));
        const ON_BrepFace& f = b->m_F[in.part];
        double u = 0, v = 0;
        nearestOnSurface(*f.SurfaceOf(), in.point, u, v);
        ON_3dVector n = f.NormalAt(u, v);  // the face's own side (its m_bRev applied)
        if (!n.Unitize()) return cont(prompt(), tr("The surface has no normal there."));
        m_start = f.PointAt(u, v);
        m_lock = m_flip ? -n : n;
        ctx.lastPoint = m_start;
        m_stage = Stage::End;
        return cont(prompt());
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) {
        point = in.point;
    } else {  // typed text: an option, a number (length) or a point
        if (toggleOption(in.text)) return cont(prompt());
        if (m_stage == Stage::End) {
            if (auto n = parseNumber(in.text)) {
                if (std::abs(*n) <= ctx.doc.absoluteTolerance()) return cont(prompt(), tr("Line length must be greater than zero."));
                if (m_vertical || m_lock) {
                    // A set direction (or Vertical) with a typed length finishes at once; negative goes the other way.
                    m_length = *n;
                    auto line = lineTo(ctx, m_start);
                    if (!line) {
                        m_length.reset();
                        return cont(prompt(), tr("Line length must be greater than zero."));
                    }
                    ctx.doc.setSelection({ctx.doc.add(ON_LineCurve(*line))});  // card CMDFIX2 (6): left selected, like Box
                    return {Step::State::Done, {}, {}};
                }
                m_length = std::abs(*n);
                return cont(prompt());
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        ctx.lastPoint = point;
    }

    switch (m_stage) {
    case Stage::RefStart:
        m_ref0 = *point;
        m_stage = Stage::RefEnd;
        return cont(prompt());
    case Stage::RefEnd: {
        if (point->DistanceTo(m_ref0) <= ctx.doc.absoluteTolerance()) return cont(prompt(), tr("Pick a point away from the first."));
        m_ref1 = *point;
        if (m_mode == Mode::Angled) {
            m_stage = Stage::Angle;
        } else {  // FourPoint: this is the direction
            ON_3dVector d = m_ref1 - m_ref0;
            d.Unitize();
            m_lock = d;
            m_stage = Stage::Start;
        }
        return cont(prompt());
    }
    case Stage::Start:
        m_start = *point;
        m_up = ctx.cplane.zaxis;
        m_stage = m_mode == Mode::Bisector ? Stage::Side1 : m_mode == Mode::PerpTo ? Stage::Curve2 : Stage::End;
        return cont(prompt());
    case Stage::Side1:
        if (point->DistanceTo(m_start) <= ctx.doc.absoluteTolerance()) return cont(prompt(), tr("Pick a point away from the corner."));
        m_ref0 = *point;
        m_stage = Stage::Side2;
        return cont(prompt());
    case Stage::Side2: {
        if (point->DistanceTo(m_start) <= ctx.doc.absoluteTolerance()) return cont(prompt(), tr("Pick a point away from the corner."));
        ON_3dVector d1 = m_ref0 - m_start, d2 = *point - m_start;
        d1.Unitize();
        d2.Unitize();
        if ((d1 - d2).Length() < 1e-9) return cont(prompt(), tr("The angle is 0: pick a point on another side."));
        ON_3dVector bis = d1 + d2;
        if (bis.Length() < 1e-9) bis = ON_CrossProduct(ctx.cplane.zaxis, d1);  // a straight angle: across it
        if (!bis.Unitize()) return cont(prompt(), tr("The sides lie along the construction plane's normal: pick other points."));
        m_lock = bis;
        m_stage = Stage::End;
        return cont(prompt());
    }
    case Stage::End: return finish(ctx, *point);
    case Stage::Angle:
    case Stage::Curve1:
    case Stage::Curve2: break;
    }
    return cont(prompt());
}

Preview LineCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_sub) return m_sub->preview(ctx, cursor);
    Preview pv;
    if (!cursor.IsValid()) return pv;
    // The reference or the sides given so far, as guides.
    if (m_stage == Stage::RefEnd) pv.guides.push_back({m_ref0, cursor});
    if (m_ref1.IsValid() && (m_mode == Mode::Angled || m_mode == Mode::FourPoint)) pv.guides.push_back({m_ref0, m_ref1});
    if (m_mode == Mode::Bisector && (m_stage == Stage::Side1 || m_stage == Stage::Side2 || m_stage == Stage::End)) {
        if (m_stage == Stage::Side1) pv.guides.push_back({m_start, cursor});
        else pv.guides.push_back({m_start, m_ref0});
        if (m_stage == Stage::Side2) pv.guides.push_back({m_start, cursor});
    }
    if (m_stage != Stage::End) return pv;
    pv.markers = {m_start};
    if (auto line = lineTo(ctx, cursor)) {
        pv.shapes = {{line->from, line->to}};
        pv.readout = lengthText(ctx.doc, line->Length());
    }
    return pv;
}

}  // namespace dn

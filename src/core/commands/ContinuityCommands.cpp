// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ContinuityCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

constexpr double kDegrees = 180.0 / ON_PI;
const ON_Color kGood(20, 160, 60), kBad(220, 30, 30);

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string fixed(double v, int decimals)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

ContinuityLimits limitsOf(const Document& doc)
{
    ContinuityLimits l;
    l.distance = doc.absoluteTolerance();
    return l;
}

std::string limitsText(const Document& doc, const ContinuityLimits& l)
{
    return "(tolerances: " + lengthText(doc, l.distance, 4) + ", " + fixed(l.angle * kDegrees, 1) + "°, " +
           fixed(l.curvature * 100, 0) + " %)";
}

std::string levelText(int level, const char* what)
{
    const std::string w = what;
    switch (level) {
    case 2: return w + " are G2.";
    case 1: return w + " are G1, not G2.";
    case 0: return w + " are G0, not G1.";
    default: return w + " are not touching.";
    }
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::shared_ptr<const ON_Curve> line(const ON_3dPoint& a, const ON_3dPoint& b)
{
    return std::make_shared<ON_LineCurve>(a, b);
}

// Remembered while the program runs (docs/commands/continuity_check.md, item 4).
struct EdgeOptions {
    EdgeContinuityCommand::Show show = EdgeContinuityCommand::Show::Tangency;
    double scale = 1;
    int density = 40;
};
EdgeOptions& options()
{
    static EdgeOptions o;
    return o;
}
const char* const kShow[3] = {"Position", "Tangency", "Curvature"};

}  // namespace

// ---------------------------------------------------------------- GCon

Prompt GConCommand::prompt() const
{
    Prompt p;
    if (m_result) {
        p.text = "Press Enter when done";
        return p;
    }
    p.text = m_a ? "Second curve, near the end to check" : "First curve, near the end to check";
    p.pickCurve = true;
    return p;
}

Step GConCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step GConCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_result) return in.kind == Input::Kind::Enter ? Step{Step::State::Done, {}, {}} : cont(prompt());
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Curve* c = in.kind == Input::Kind::Curve ? curveOf(ctx, in.object) : nullptr;
    if (!c) return cont(prompt(), "Click a curve.");
    const bool end = nearerIsEnd(*c, closestParameter(*c, in.point));
    if (!m_a) {
        m_a = in.object;
        m_aEnd = end;
        return cont(prompt());
    }
    const ON_Curve* a = curveOf(ctx, m_a);
    if (!a) return {Step::State::Cancelled, {}, {}};
    if (in.object == m_a && end == m_aEnd && !a->IsClosed()) return cont(prompt(), "Pick the other curve, or the other end of this one.");
    const ContinuityLimits lim = limitsOf(ctx.doc);
    const CurveEndComparison r = compareCurveEnds(*a, m_aEnd, *c, end, lim);
    m_result = r;
    std::string radius;
    if (r.a.straight && r.b.straight) radius = "both straight";
    else if (r.a.straight || r.b.straight) radius = "one straight, one of radius " + lengthText(ctx.doc, std::max(r.radiusA, r.radiusB), 3);
    else
        radius = lengthText(ctx.doc, std::fabs(r.radiusA - r.radiusB), 3) + " (" + fixed(r.curvature * 100, 1) + " %)";
    std::string msg = "Curve end difference = " + lengthText(ctx.doc, r.distance, 4) + "  Radius difference = " + radius +
                      "  Tangent difference = " + fixed(r.angle * kDegrees, 2) + "°\n";
    if (r.level < 0) msg += "Curves are not touching (" + lengthText(ctx.doc, r.distance, 4) + " apart). ";
    else msg += levelText(r.level, "Curves") + " ";
    msg += limitsText(ctx.doc, lim);
    return cont(prompt(), msg);
}

Preview GConCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_result) {
        if (const ON_Curve* a = curveOf(ctx, m_a)) {
            pv.highlight = true;
            pv.curves.emplace_back(a->DuplicateCurve());
            pv.markers.push_back(m_aEnd ? a->PointAtEnd() : a->PointAtStart());
        }
        return pv;
    }
    const CurveEndComparison& r = *m_result;
    // Sizes from the curves' own: tangents a fifth of the shorter curve.
    const ON_Curve* a = curveOf(ctx, m_a);
    double size = 1;
    if (a) size = 0.2 * arcLength(*a, a->Domain()[0], a->Domain()[1]);
    if (!(size > 0)) size = 1;
    PreviewMarks m{{}, {r.a.point, r.b.point}, r.level >= 1 ? kGood : kBad};
    // Each curve's tangent through its end, continuing past the meeting point.
    m.curves.push_back(line(r.a.point + r.a.out * size, r.a.point - r.a.out * size));
    m.curves.push_back(line(r.b.point - r.b.out * size, r.b.point + r.b.out * size));
    pv.marks.push_back(m);
    for (const ContinuityEnd* e : {&r.a, &r.b}) {
        if (e->straight) continue;
        const double radius = 1 / e->curvature.Length();
        ON_3dVector toCentre = e->curvature;
        toCentre.Unitize();
        const ON_3dPoint centre = e->point + toCentre * radius;
        ON_3dVector axis = ON_CrossProduct(e->out, toCentre);
        if (!axis.Unitize()) continue;
        pv.guides.push_back(circleGuide(centre, axis, -toCentre, radius));
    }
    return pv;
}

// ---------------------------------------------------------------- EdgeContinuity

Prompt EdgeContinuityCommand::prompt() const
{
    Prompt p;
    const EdgeOptions& o = options();
    switch (m_stage) {
    case Stage::First:
        p.text = "First edge to check";
        p.pickEdges = true;
        return p;
    case Stage::Second:
        p.text = "Edge it meets";
        p.pickEdges = true;
        return p;
    case Stage::Scale: p.text = "Scale of the hairs"; return p;
    case Stage::Density: p.text = "Number of points along the edge, 2 to 1000"; return p;
    case Stage::Shown: break;
    }
    char scale[32];
    std::snprintf(scale, sizeof scale, "%g", o.scale);
    p.text = "Press Enter when done";
    p.options = {{"Show", kShow[int(o.show)]}, {"Scale", scale}, {"Density", std::to_string(o.density)}};
    return p;
}

Step EdgeContinuityCommand::start(CommandContext& ctx, const std::string&)
{
    m_limits = limitsOf(ctx.doc);
    return cont(prompt());
}

std::string EdgeContinuityCommand::summary(const CommandContext& ctx) const
{
    const EdgeComparison& r = *m_result;
    std::string msg = "Position: max " + lengthText(ctx.doc, r.maxDistance, 4) + "  Tangency: max " + fixed(r.maxAngle * kDegrees, 2) +
                      "°  Curvature: max " + fixed(r.maxCurvature * 100, 1) + " %  (" + std::to_string(r.samples.size()) + " samples)\n";
    if (r.level < 0) msg += "Edges are not touching (up to " + lengthText(ctx.doc, r.maxDistance, 4) + " apart). ";
    else msg += levelText(r.level, "Edges") + " ";
    msg += limitsText(ctx.doc, m_limits);
    if (r.overlap < 0.995) msg += "\nCompared over " + fixed(r.overlap * 100, 0) + " % of the shorter edge.";
    if (r.skipped) msg += "\n" + std::to_string(r.skipped) + (r.skipped == 1 ? " point" : " points") + " skipped at a pole.";
    return msg;
}

Step EdgeContinuityCommand::measure(CommandContext& ctx)
{
    const ON_Brep* a = brepOf(ctx, m_a);
    const ON_Brep* b = brepOf(ctx, m_b);
    if (!a || !b) return {Step::State::Cancelled, {}, {}};
    EdgeComparison r = compareEdges(*a, m_ta, *b, m_tb, options().density, m_limits);
    if (!r.ok) {
        m_stage = Stage::First;
        m_result.reset();
        return cont(prompt(), "The edges do not lie alongside each other: nothing to compare.");
    }
    m_result = std::move(r);
    m_stage = Stage::Shown;
    return cont(prompt(), summary(ctx));
}

Step EdgeContinuityCommand::input(CommandContext& ctx, const Input& in)
{
    EdgeOptions& o = options();
    if (m_stage == Stage::Scale || m_stage == Stage::Density) {
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        const Stage was = m_stage;
        m_stage = Stage::Shown;
        if (in.kind == Input::Kind::Enter || in.kind == Input::Kind::Escape) return cont(prompt());
        if (was == Stage::Scale) {
            if (!v || !(*v > 0) || !std::isfinite(*v)) return cont(prompt(), "The scale must be a number above 0.");
            o.scale = *v;
            return cont(prompt());
        }
        if (!v || *v < 2 || *v > 1000) return cont(prompt(), "The number of points must be from 2 to 1000.");
        o.density = int(std::lround(*v));
        return measure(ctx);
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Shown) {
        if (in.kind == Input::Kind::Enter) return {Step::State::Done, {}, {}};
        if (in.kind != Input::Kind::Text) return cont(prompt());
        if (isOption(in.text, "show")) {
            o.show = Show((int(o.show) + 1) % 3);
            return cont(prompt());
        }
        for (int k = 0; k < 3; ++k)
            if (isOption(in.text, kShow[k])) {
                o.show = Show(k);
                return cont(prompt());
            }
        if (isOption(in.text, "scale")) m_stage = Stage::Scale;
        else if (isOption(in.text, "density")) m_stage = Stage::Density;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Brep* b = in.kind == Input::Kind::Edge ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(prompt(), "Click an edge.");
    const ON_BrepEdge& e = b->m_E[in.part];
    if (e.m_ti.Count() < 1) return cont(prompt(), "Click an edge of a face.");
    if (m_stage == Stage::First) {
        m_a = in.object;
        m_ta = e.m_ti[0];
        if (e.m_ti.Count() >= 2) {  // a joined edge: its two faces (item 3)
            m_b = in.object;
            m_tb = e.m_ti[1];
            return measure(ctx);
        }
        m_stage = Stage::Second;
        return cont(prompt());
    }
    const ON_Brep* a = brepOf(ctx, m_a);
    if (!a) return {Step::State::Cancelled, {}, {}};
    if (in.object == m_a && a->m_T[m_ta].m_ei == in.part) return cont(prompt(), "Pick the edge of the other face.");
    m_b = in.object;
    m_tb = e.m_ti[0];
    // An edge already joined: the side that is not the first edge's face.
    if (e.m_ti.Count() >= 2 && in.object == m_a && b->m_T[m_tb].m_li >= 0 && b->m_T[m_tb].FaceIndexOf() == a->m_T[m_ta].FaceIndexOf())
        m_tb = e.m_ti[1];
    return measure(ctx);
}

Preview EdgeContinuityCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_result) {
        if (const ON_Brep* a = brepOf(ctx, m_a); a && m_ta >= 0 && m_stage == Stage::Second) {
            pv.highlight = true;
            pv.curves.emplace_back(a->m_T[m_ta].Edge()->DuplicateCurve());
        }
        return pv;
    }
    const EdgeComparison& r = *m_result;
    const EdgeOptions& o = options();
    PreviewMarks good{{}, {}, kGood, 1.4f}, bad{{}, {}, kBad, 1.4f};
    PreviewMarks tips{{}, {}, ON_Color(90, 90, 90), 1.0f};
    const double unit = o.scale * r.length;
    std::vector<ON_3dPoint> tipPoints;
    for (const EdgeSample& s : r.samples) {
        double v = 0, limit = 1;
        switch (o.show) {
        case Show::Position: v = s.distance, limit = m_limits.distance; break;
        case Show::Tangency: v = s.angle, limit = m_limits.angle; break;
        case Show::Curvature: v = s.curvature, limit = m_limits.curvature; break;
        }
        // A short stub where all is well; longer with the difference, up to five times the limit.
        const double len = unit * (0.01 + 0.05 * std::min(v / std::max(limit, 1e-300), 5.0));
        ON_3dVector dir = s.normal;
        if (o.show == Show::Position && s.distance > 0) dir = s.b - s.a;
        if (!dir.Unitize()) continue;
        const ON_3dPoint tip = s.a + dir * len;
        (v <= limit ? good : bad).curves.push_back(line(s.a, tip));
        tipPoints.push_back(tip);
    }
    // The hairs' tips joined, as a curvature graph's: the shape of the difference along the edge.
    if (tipPoints.size() >= 2) {
        ON_3dPointArray pts;
        for (const ON_3dPoint& p : tipPoints) pts.Append(p);
        tips.curves.push_back(std::make_shared<ON_PolylineCurve>(pts));
        pv.marks.push_back(tips);
    }
    if (!good.curves.empty()) pv.marks.push_back(good);
    if (!bad.curves.empty()) pv.marks.push_back(bad);
    return pv;
}

// ---------------------------------------------------------------- CrvDeviation

namespace {
bool& rememberedHairs()  // remembered while the program runs (docs/commands/crv_deviation.md, item 3)
{
    static bool on = false;
    return on;
}
}  // namespace

Prompt CrvDeviationCommand::prompt() const
{
    Prompt p;
    if (!m_result) {
        p.text = "Select two curves. Press Enter when done";
        p.selectObjects = true;
    } else {
        p.text = "Press Enter when done";
    }
    p.options = {{"Hair", m_hair ? "Yes" : "No"}};
    return p;
}

Step CrvDeviationCommand::start(CommandContext& ctx, const std::string&)
{
    m_hair = rememberedHairs();
    if (ctx.doc.selected().size() == 2) return measure(ctx);
    return cont(prompt());
}

Step CrvDeviationCommand::measure(CommandContext& ctx)
{
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Curve* c = curveOf(ctx, id)) curves.push_back(c);
    if (curves.size() != 2 || ctx.doc.selected().size() != 2) return cont(prompt(), "Select exactly two curves.");
    const CurveDeviation r = curveDeviation(*curves[0], *curves[1], ctx.doc.absoluteTolerance());
    if (!r.ok) return cont(prompt(), "The curves could not be compared.");
    m_result = r;
    std::string msg = "Maximum deviation = " + lengthText(ctx.doc, r.largest.distance, 4) + " at the blue mark  Minimum deviation = " +
                      lengthText(ctx.doc, r.smallest.distance, 4) + " at the red mark\n";
    if (!r.overlapping) msg += "The curves do not overlap: compared over the whole of the shorter one.";
    else if (r.overlap > 0.995) msg += "Overlap: the whole of the shorter curve.";
    else msg += "Overlap: " + fixed(r.overlap * 100, 0) + " % of the shorter curve.";
    return cont(prompt(), msg);
}

Step CrvDeviationCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "hair")) {
            m_hair = !m_hair;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt());
    if (m_result) {
        rememberedHairs() = m_hair;
        return {Step::State::Done, {}, {}};
    }
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    return measure(ctx);
}

Preview CrvDeviationCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_result) return pv;
    const CurveDeviation& r = *m_result;
    if (m_hair) {
        PreviewMarks h{{}, {}, ON_Color(110, 110, 110), 1.0f};
        for (const DeviationMark& m : r.hairs)
            if (m.distance > 0) h.curves.push_back(line(m.a, m.b));
        pv.marks.push_back(h);
    }
    PreviewMarks big{{}, {r.largest.a, r.largest.b}, ON_Color(31, 111, 235), 2.2f};
    if (r.largest.distance > 0) big.curves.push_back(line(r.largest.a, r.largest.b));
    pv.marks.push_back(big);
    PreviewMarks small{{}, {r.smallest.a}, kBad, 2.2f};
    if (r.smallest.distance > 0) {
        small.curves.push_back(line(r.smallest.a, r.smallest.b));
        small.dots.push_back(r.smallest.b);
    }
    pv.marks.push_back(small);
    return pv;
}

}  // namespace dn

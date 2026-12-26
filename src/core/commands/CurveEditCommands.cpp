// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveEditCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>

#include "core/CurveEdit.h"
#include "core/CurveMath.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// The choices, kept while the program runs.
struct ConnectChoice {
    bool join = false;
    ConnectExtension ext = ConnectExtension::Line;
};
ConnectChoice& connectChoice()
{
    static ConnectChoice c;
    return c;
}
double& closeGap()
{
    static double g = 0;  // 0: ten times the model's tolerance
    return g;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

// ---------------------------------------------------------------- Connect

Prompt ConnectCommand::prompt() const
{
    Prompt p;
    p.text = m_first ? "Second curve (near the end to connect)" : "First curve (near the end to connect)";
    p.pickCurve = true;
    p.options = {{"Join", m_join ? "Yes" : "No"}, {"ExtensionType", m_natural ? "Natural" : "Line"}};
    return p;
}

Step ConnectCommand::start(CommandContext&, const std::string& args)
{
    m_repeat = lower(args).find("repeat") != std::string::npos;
    // The choices of the last Connect that connected.
    m_join = connectChoice().join;
    m_natural = connectChoice().ext == ConnectExtension::Natural;
    return cont(prompt());
}

Step ConnectCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
        return m_done ? Step{Step::State::Done, {}, {}} : Step{Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (t == "join") m_join = !m_join;
        else if (t == "extensiontype") m_natural = !m_natural;
        else if (t == "line" || t == "natural" || t == "arc")  // Arc goes round an arc's circle, as Natural does
            m_natural = t != "line";
        else return cont(prompt(), "Pick a curve near its end.");
        return cont(prompt());
    }
    const ON_Curve* c = in.kind == Input::Kind::Curve ? curveOf(ctx, in.object) : nullptr;
    if (!c) return cont(prompt(), "Pick a curve near its end.");
    if (c->IsClosed()) return cont(prompt(), "Closed curves cannot be connected.");
    if (!m_first) {
        m_first = in.object;
        m_firstAt = in.point;
        return cont(prompt());
    }
    if (in.object == m_first) return cont(prompt(), "Pick another curve.");
    const ON_Curve* a = curveOf(ctx, m_first);
    if (!a) return {Step::State::Cancelled, {}, {}};
    connectChoice() = {m_join, m_natural ? ConnectExtension::Natural : ConnectExtension::Line};  // kept for next time
    ConnectCurvesResult r = connectCurves(*a, m_firstAt, *c, in.point, connectChoice().ext, m_join, ctx.doc.absoluteTolerance());
    if (!r.a) {
        m_first = 0;
        return cont(prompt(), r.why);
    }
    ctx.doc.replace(m_first, *r.a);
    if (r.b) ctx.doc.replace(in.object, *r.b);
    else ctx.doc.remove(in.object);
    const std::string said = r.b ? "Curves connected." : "Curves connected and joined.";
    if (m_repeat) {  // the next pair (Enter ends)
        ++m_done;
        m_first = 0;
        return cont(prompt(), said + " Next pair, or Enter to finish.");
    }
    return {Step::State::Done, {}, said};
}

// ---------------------------------------------------------------- CloseCrv

Prompt CloseCrvCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    const double gap = closeGap() > 0 ? closeGap() : 10 * ctx.doc.absoluteTolerance();
    if (m_askGap) {
        p.text = "Ends this close are put together <" + number(gap) + ">";
        return p;
    }
    p.text = "Select open curves to close. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Tolerance", number(gap)}};
    return p;
}

Step CloseCrvCommand::start(CommandContext& ctx, const std::string&) { return cont(prompt(ctx)); }

Step CloseCrvCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    const double gap = closeGap() > 0 ? closeGap() : 10 * tol;
    int closed = 0, already = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const ON_Curve* c = curveOf(ctx, id);
        if (!c) continue;
        if (c->IsClosed()) {
            ++already;
            continue;
        }
        if (auto out = closeCurve(*c, gap, tol)) {
            ctx.doc.replace(id, *out);
            ++closed;
        }
    }
    std::string msg = std::to_string(closed) + (closed == 1 ? " curve closed." : " curves closed.");
    if (already) msg += " " + std::to_string(already) + (already == 1 ? " was" : " were") + " closed already.";
    return {Step::State::Done, {}, msg};
}

Step CloseCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askGap) {
        m_askGap = false;
        if (in.kind == Input::Kind::Text) {
            char* end = nullptr;
            const double v = std::strtod(in.text.c_str(), &end);
            if (end != in.text.c_str() && v > 0 && std::isfinite(v)) closeGap() = v;
        }
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Text && lower(in.text) == "tolerance") {
        m_askGap = true;
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }
    return cont(prompt(ctx), "Select curves in a viewport, then press Enter.");
}

// ---------------------------------------------------------------- SubCrv, ExtractSubCrv, DeleteSubCrv

Prompt SubCrvCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    if (!m_curve) {
        p.text = m_kind == Kind::Keep ? "Curve to shorten" : m_kind == Kind::Extract ? "Curve to copy a piece of" : "Curve to take a piece out of";
        p.pickCurve = true;
        return p;
    }
    p.text = m_from ? "End of the piece" : "Start of the piece";
    if (const ON_Curve* c = curveOf(ctx, m_curve); c && c->IsClosed())
        p.options = {{"Direction", m_otherWay ? "Reversed" : "Along"}};
    return p;
}

Step SubCrvCommand::start(CommandContext& ctx, const std::string& args)
{
    if (m_kind == Kind::Keep && lower(args).find("copy") != std::string::npos) m_kind = Kind::Extract;
    return cont(prompt(ctx));
}

Step SubCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (!m_curve) {
        if (in.kind != Input::Kind::Curve || !curveOf(ctx, in.object)) return cont(prompt(ctx), "Pick a curve.");
        m_curve = in.object;
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Text && lower(in.text) == "direction") {
        m_otherWay = !m_otherWay;
        return cont(prompt(ctx));
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(ctx), "Pick a point on the curve.");
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c) return {Step::State::Cancelled, {}, {}};
    // Onto the curve.
    const ON_3dPoint on = c->PointAt(closestParameter(*c, *p));
    ctx.lastPoint = on;
    if (!m_from) {
        m_from = on;
        return cont(prompt(ctx));
    }
    const double tol = ctx.doc.absoluteTolerance();
    if (on.DistanceTo(*m_from) <= tol) return cont(prompt(ctx), "The two points must differ.");
    if (m_kind == Kind::Delete) {
        auto rest = withoutSubCurve(*c, *m_from, on, m_otherWay, tol);
        if (rest.empty()) return {Step::State::Cancelled, {}, "Nothing would be left."};
        const int layer = ctx.doc.find(m_curve)->layer;
        ctx.doc.replace(m_curve, *rest[0]);
        for (size_t i = 1; i < rest.size(); ++i) ctx.doc.add(*rest[i], layer);
        return {Step::State::Done, {}, rest.size() == 1 ? "Piece taken out." : "Piece taken out: the curve is now two."};
    }
    auto piece = subCurve(*c, *m_from, on, m_otherWay, tol);
    if (!piece) return cont(prompt(ctx), "No piece between those points.");
    if (m_kind == Kind::Keep) {
        ctx.doc.replace(m_curve, *piece);
        return {Step::State::Done, {}, "Curve shortened."};
    }
    const int layer = ctx.doc.find(m_curve)->layer;
    if (ObjectId id = ctx.doc.add(*piece, layer)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, "Piece copied."};
}

Preview SubCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c || !m_from || !cursor.IsValid()) {
        if (m_from) pv.markers.push_back(*m_from);
        return pv;
    }
    const ON_3dPoint on = c->PointAt(closestParameter(*c, cursor));
    pv.markers = {*m_from, on};
    const double tol = ctx.doc.absoluteTolerance();
    if (m_kind == Kind::Delete) {
        for (auto& r : withoutSubCurve(*c, *m_from, on, m_otherWay, tol)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.release()));
    } else if (auto piece = subCurve(*c, *m_from, on, m_otherWay, tol)) {
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(piece.release()));
    }
    pv.highlight = true;
    return pv;
}

}  // namespace dn

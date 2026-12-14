// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "WireCutCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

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

bool& lastKeepAll()
{
    static bool k = false;
    return k;
}

std::string solids(size_t n) { return std::to_string(n) + (n == 1 ? " solid" : " solids"); }

PreviewPolyline sampled(const ON_Curve& c)
{
    PreviewPolyline pts;
    const int n = 200;
    for (int i = 0; i <= n; ++i) pts.push_back(c.PointAt(c.Domain().ParameterAt(double(i) / n)));
    return pts;
}

}  // namespace

Prompt WireCutCommand::prompt(const CommandContext&) const
{
    Prompt p;
    const std::vector<OptionState> opts{{"Direction", ""}, {"BothSides", m_bothSides ? "Yes" : "No"}, {"KeepAll", m_keepAll ? "Yes" : "No"}};
    const ON_Line axis = m_setup ? ON_Line(m_dirStart, m_dirStart + m_setup->dir) : ON_Line();
    switch (m_stage) {
    case Stage::Curve:
        p.text = "Cutting curve";
        p.pickCurve = true;
        break;
    case Stage::Solids:
        p.text = "Solids to cut. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Depth1:
        p.text = "First cut depth <through all>";
        p.options = opts;
        p.constrainTo = axis;
        break;
    case Stage::Dir1:
        p.text = "Start of the cut direction";
        break;
    case Stage::Dir2:
        p.text = "End of the cut direction";
        p.orthoFrom = m_dirStart;
        break;
    case Stage::Depth2:
        p.text = "Second cut depth <through all>";
        p.options = {{"KeepAll", m_keepAll ? "Yes" : "No"}};
        p.constrainTo = axis;
        break;
    case Stage::Side:
        p.text = m_keepAll ? "Side to cut off" : "Side to cut away";
        p.options = {{"KeepAll", m_keepAll ? "Yes" : "No"}};
        p.noSnap = true;
        break;
    }
    return p;
}

void WireCutCommand::unselect(CommandContext& ctx)
{
    if (m_curve) ctx.doc.select(m_curve, false);
}

Step WireCutCommand::takeCurve(CommandContext& ctx, ObjectId id)
{
    const ON_Curve* c = curveOf(ctx, id);
    if (!c) return cont(prompt(ctx), "Pick a curve.");
    m_curve = id;
    m_dirStart = c->PointAtStart();
    ctx.doc.clearSelection();
    ctx.doc.select(id);
    m_stage = Stage::Solids;
    return cont(prompt(ctx));
}

bool WireCutCommand::setUp(CommandContext& ctx, std::string& why)
{
    const ON_Curve* c = curveOf(ctx, m_curve);
    std::vector<const ON_Brep*> bs;
    for (ObjectId id : m_solids)
        if (const ON_Brep* b = brepOf(ctx, id)) bs.push_back(b);
    if (!c || bs.empty()) {
        why = "Nothing to cut.";
        return false;
    }
    auto s = std::make_shared<WireCutSetup>(wireCutSetup(*c, m_dir, bs, ctx.cplane, ctx.doc.absoluteTolerance()));
    if (!s->why.empty()) {
        why = s->why;
        return false;
    }
    m_setup = std::move(s);
    return true;
}

Step WireCutCommand::start(CommandContext& ctx, const std::string&)
{
    m_keepAll = lastKeepAll();
    for (ObjectId id : ctx.doc.selected())
        if (curveOf(ctx, id)) return takeCurve(ctx, id);
    return cont(prompt(ctx));
}

std::optional<double> WireCutCommand::depthOf(const CommandContext& ctx, const Input& in) const
{
    if (in.kind == Input::Kind::Text) {
        if (auto n = parseNumber(in.text)) return *n;
        if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return wireCutDepth(*m_setup, *p);
    }
    if (in.kind == Input::Kind::Point) return wireCutDepth(*m_setup, in.point);
    return std::nullopt;
}

Step WireCutCommand::depthsGiven(CommandContext& ctx, double from, double to)
{
    m_from = from;
    m_to = to;
    const bool through = from <= m_setup->nearEnd + 1e-9 && to >= m_setup->farEnd - 1e-9;
    if (m_setup->sides.size() == 1) return finish(ctx, *m_setup->sides[0]);
    if (m_keepAll && through) return finish(ctx, *m_setup->sides[0]);  // both parts kept: either side divides it the same
    m_stage = Stage::Side;
    return cont(prompt(ctx));
}

Step WireCutCommand::finish(CommandContext& ctx, const ON_Curve& region)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    auto cutter = wireCutter(*m_setup, region, m_from, m_to, tol, why);
    if (!cutter) return cont(prompt(ctx), why);
    size_t cut = 0, missed = 0, failed = 0;
    std::vector<ObjectId> made;
    for (ObjectId id : m_solids) {
        const ON_Brep* b = brepOf(ctx, id);
        if (!b) continue;
        WireCutResult r = wireCut(*b, *cutter, m_keepAll, tol);
        if (!r.cut) {
            ++(r.why.empty() ? missed : failed);
            if (!r.why.empty() && why.empty()) why = r.why;
            continue;
        }
        const Object* o = ctx.doc.find(id);
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        for (auto& p : r.breps)
            if (ObjectId nid = ctx.doc.add(*p, layer, &frame)) made.push_back(nid);
        ctx.doc.remove(id);
        ++cut;
    }
    lastKeepAll() = m_keepAll;
    unselect(ctx);
    if (!cut) {
        std::string msg = failed ? why : "The cut does not reach the solids.";
        return {Step::State::Done, {}, msg + " Nothing was changed."};
    }
    ctx.doc.setSelection(made);
    std::string msg = solids(cut) + " cut.";
    if (missed) msg += " " + solids(missed) + " not reached.";
    if (failed) msg += " " + solids(failed) + " could not be cut: " + why;
    return {Step::State::Done, {}, msg};
}

Step WireCutCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        unselect(ctx);
        return {Step::State::Cancelled, {}, {}};
    }
    const std::string word = in.kind == Input::Kind::Text ? lower(in.text) : std::string();
    if (word == "keepall" && m_stage >= Stage::Depth1) {
        m_keepAll = !m_keepAll;
        return cont(prompt(ctx));
    }
    switch (m_stage) {
    case Stage::Curve:
        if (in.kind != Input::Kind::Curve) return in.kind == Input::Kind::Enter ? Step{Step::State::Cancelled, {}, {}} : cont(prompt(ctx), "Pick a curve.");
        return takeCurve(ctx, in.object);
    case Stage::Solids: {
        if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select solids in a viewport, then press Enter.");
        m_solids.clear();
        for (ObjectId id : ctx.doc.selected())
            if (id != m_curve && brepOf(ctx, id)) m_solids.push_back(id);
        if (m_solids.empty()) {
            unselect(ctx);
            return {Step::State::Cancelled, {}, {}};
        }
        ctx.doc.clearSelection();
        ctx.doc.select(m_curve);
        std::string why;
        if (!setUp(ctx, why)) {
            unselect(ctx);
            return {Step::State::Done, {}, why + " Nothing was changed."};
        }
        m_stage = Stage::Depth1;
        return cont(prompt(ctx));
    }
    case Stage::Depth1: {
        if (word == "bothsides") {
            m_bothSides = !m_bothSides;
            return cont(prompt(ctx));
        }
        if (word == "direction") {
            m_stage = Stage::Dir1;
            return cont(prompt(ctx));
        }
        if (in.kind == Input::Kind::Enter) return depthsGiven(ctx, m_setup->nearEnd, m_setup->farEnd);
        auto d = depthOf(ctx, in);
        if (!d) return cont(prompt(ctx), "Pick a depth, or press Enter to cut through.");
        if (m_bothSides) {
            if (std::abs(*d) <= ctx.doc.absoluteTolerance()) return cont(prompt(ctx), "The cut must have some depth.");
            return depthsGiven(ctx, -std::abs(*d), std::abs(*d));
        }
        m_from = *d;
        m_stage = Stage::Depth2;
        return cont(prompt(ctx));
    }
    case Stage::Dir1:
    case Stage::Dir2: {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (in.kind == Input::Kind::Enter) {  // back to square to the plane
            m_dir = ON_3dVector::ZeroVector;
        } else if (!p) {
            return cont(prompt(ctx), "Pick a point.");
        } else if (m_stage == Stage::Dir1) {
            m_dirStart = *p;
            m_stage = Stage::Dir2;
            return cont(prompt(ctx));
        } else {
            if (p->DistanceTo(m_dirStart) <= ctx.doc.absoluteTolerance()) return cont(prompt(ctx), "Pick a point away from the first.");
            m_dir = *p - m_dirStart;
        }
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (c) m_dirStart = c->PointAtStart();
        std::string why;
        const ON_3dVector before = m_dir;
        if (!setUp(ctx, why)) {
            m_dir = ON_3dVector::ZeroVector;
            setUp(ctx, why);
            m_stage = Stage::Depth1;
            return cont(prompt(ctx), before.IsZero() ? why : "That direction runs along the curve's plane.");
        }
        m_stage = Stage::Depth1;
        return cont(prompt(ctx));
    }
    case Stage::Depth2: {
        if (in.kind == Input::Kind::Enter) {  // on through, the farther way
            const bool down = std::abs(m_from - m_setup->nearEnd) > std::abs(m_setup->farEnd - m_from);
            return down ? depthsGiven(ctx, m_setup->nearEnd, m_from) : depthsGiven(ctx, m_from, m_setup->farEnd);
        }
        auto d = depthOf(ctx, in);
        if (!d) return cont(prompt(ctx), "Pick a depth, or press Enter to cut through.");
        if (std::abs(*d - m_from) <= ctx.doc.absoluteTolerance()) return cont(prompt(ctx), "The cut must have some depth.");
        return depthsGiven(ctx, std::min(m_from, *d), std::max(m_from, *d));
    }
    case Stage::Side: {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(ctx), "Click on the side to cut away.");
        const ON_Curve* region = wireCutRegion(*m_setup, *p);
        if (!region) return cont(prompt(ctx), "Click on one side of the curve.");
        return finish(ctx, *region);
    }
    }
    return cont(prompt(ctx));
}

Preview WireCutCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c || !m_setup || !cursor.IsValid()) return pv;
    const double tol = ctx.doc.absoluteTolerance();
    pv.highlight = true;
    auto sweep = [&](double from, double to) {  // the curve swept between two depths, as lines
        std::string why;
        ON_NurbsCurve moved;
        c->GetNurbForm(moved);
        moved.Translate(from * m_setup->dir);
        if (auto b = extrudeCurve(moved, (to - from) * m_setup->dir, false, tol, why))
            for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    };
    switch (m_stage) {
    case Stage::Depth1: {
        const double d = wireCutDepth(*m_setup, cursor);
        if (m_bothSides) sweep(-std::abs(d), std::abs(d));
        else {
            ON_NurbsCurve moved;
            c->GetNurbForm(moved);
            moved.Translate(d * m_setup->dir);
            pv.curves.push_back(std::make_shared<ON_NurbsCurve>(moved));
        }
        pv.readout = lengthText(ctx.doc, d);
        break;
    }
    case Stage::Depth2: {
        const double d = wireCutDepth(*m_setup, cursor);
        sweep(m_from, d);
        pv.readout = lengthText(ctx.doc, std::abs(d - m_from));
        break;
    }
    case Stage::Side:
        if (const ON_Curve* region = wireCutRegion(*m_setup, cursor)) {
            std::string why;
            if (auto b = wireCutter(*m_setup, *region, m_from, m_to, tol, why))
                for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
            pv.fills.push_back({sampled(*region)});
        }
        break;
    case Stage::Dir2:
        pv.guides.push_back({m_dirStart, cursor});
        break;
    default:
        break;
    }
    return pv;
}

}  // namespace dn

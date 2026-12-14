// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveSeamCommands.h"

#include <algorithm>
#include <cctype>

#include "core/CurveSeam.h"
#include "core/Direction.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

std::vector<ObjectId> selectedCurves(const CommandContext& ctx)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ctx.doc.selected())
        if (curveOf(ctx, id)) out.push_back(id);
    return out;
}

void addMarks(Preview& pv, const ON_Curve& c)
{
    for (const DirMark& m : directionMarks(c)) {
        if (m.start) pv.dots.push_back(m.at);
        else pv.arrows.push_back({m.at, m.dir, m.size});
    }
}

}  // namespace

// ---- MatchCrvDir

Prompt MatchCrvDirCommand::prompt() const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select curves to match the direction of. Press Enter when done";
        p.selectObjects = true;
    } else if (!m_ref) {
        p.text = "Select the curve to match";
        p.pickCurve = true;
    } else {
        p.text = "Press Enter when done";
    }
    return p;
}

Step MatchCrvDirCommand::start(CommandContext& ctx, const std::string&)
{
    m_curves = selectedCurves(ctx);
    if (!m_curves.empty()) m_selecting = false;
    return cont(prompt());
}

Step MatchCrvDirCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ref) {
        // The result is shown (every curve's arrows, as they now run); Enter or Esc closes it, the turns stay.
        if (in.kind == Input::Kind::Enter || in.kind == Input::Kind::Escape)
            return {m_reversed ? Step::State::Done : Step::State::Cancelled, {}, {}};
        return cont(prompt(), "Press Enter when done.");
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_selecting) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves, then press Enter.");
        m_curves = selectedCurves(ctx);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        m_selecting = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Curve* ref = in.kind == Input::Kind::Curve ? curveOf(ctx, in.object) : nullptr;
    if (!ref) return cont(prompt(), "Click the curve whose direction the others should take.");
    int checked = 0;
    std::string why;
    for (ObjectId id : m_curves) {
        if (id == in.object) continue;
        const ON_Curve* c = curveOf(ctx, id);
        if (!c) continue;
        ++checked;
        if (!runsAgainst(*c, *ref, ctx.cplane.zaxis)) continue;
        if (auto g = flipped(*c, why); g && ctx.doc.replace(id, *g)) ++m_reversed;
    }
    m_ref = in.object;
    if (std::find(m_curves.begin(), m_curves.end(), m_ref) == m_curves.end()) m_curves.push_back(m_ref);
    ctx.doc.clearSelection();
    return cont(prompt(), std::to_string(m_reversed) + " of " + std::to_string(checked) + (checked == 1 ? " curve" : " curves") +
                              " reversed to match.");
}

Preview MatchCrvDirCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_selecting) return pv;
    for (ObjectId id : m_curves)
        if (const ON_Curve* c = curveOf(ctx, id)) addMarks(pv, *c);
    return pv;
}

// ---- CrvSeam

Prompt CrvSeamCommand::prompt() const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select closed curves to adjust the seam of. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = m_flipNext ? "Click a curve to turn it round" : "Click a curve where it should start. Press Enter when done";
    p.pickCurve = true;
    p.options = {{"Automatic", ""}, {"FlipDirection", ""}};
    return p;
}

Step CrvSeamCommand::take(CommandContext& ctx)
{
    size_t open = 0;
    for (ObjectId id : selectedCurves(ctx)) {
        const ON_Curve* c = curveOf(ctx, id);
        if (!c->IsClosed()) {
            ++open;
            continue;
        }
        m_curves.push_back(id);
        m_work[id] = std::shared_ptr<ON_Curve>(c->DuplicateCurve());
    }
    std::string msg;
    if (open) msg = std::to_string(open) + (open == 1 ? " open curve left out: it has no seam." : " open curves left out: they have no seam.");
    if (m_curves.empty()) return {Step::State::Cancelled, {}, msg.empty() ? "No closed curves selected." : msg};
    m_selecting = false;
    ctx.doc.clearSelection();
    return cont(prompt(), msg);
}

Step CrvSeamCommand::start(CommandContext& ctx, const std::string&)
{
    if (!selectedCurves(ctx).empty()) return take(ctx);
    return cont(prompt());
}

Step CrvSeamCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_selecting) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select closed curves, then press Enter.");
        if (selectedCurves(ctx).empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        return take(ctx);
    }
    const double tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "automatic")) {
            std::vector<const ON_Curve*> cs;
            for (ObjectId id : m_curves) cs.push_back(m_work[id].get());
            auto lined = seamsLinedUp(cs, ctx.cplane.zaxis, tol);
            for (size_t i = 0; i < m_curves.size(); ++i) m_work[m_curves[i]] = std::shared_ptr<ON_Curve>(lined[i].release());
            return cont(prompt(), "Seams lined up with the first curve.");
        }
        if (isOption(in.text, "flipdirection")) {
            m_flipNext = true;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind == Input::Kind::Enter) {
        int changed = 0;
        for (ObjectId id : m_curves) {
            const ON_Curve* now = curveOf(ctx, id);
            const ON_Curve& w = *m_work[id];
            if (!now) continue;
            const bool same = now->PointAtStart().DistanceTo(w.PointAtStart()) <= tol &&
                              now->TangentAt(now->Domain().Min()) * w.TangentAt(w.Domain().Min()) > 0.999999 &&
                              now->ClassId() == w.ClassId();
            if (same) continue;
            ctx.doc.replace(id, w);
            ++changed;
        }
        if (!changed) return {Step::State::Cancelled, {}, "No seams changed."};
        return {Step::State::Done, {}, std::to_string(changed) + (changed == 1 ? " seam adjusted." : " seams adjusted.")};
    }
    if (in.kind != Input::Kind::Curve || !m_work.count(in.object)) return cont(prompt(), "Click one of the chosen closed curves.");
    auto& w = m_work[in.object];
    if (m_flipNext) {
        m_flipNext = false;
        std::shared_ptr<ON_Curve> f(w->DuplicateCurve());
        f->Reverse();
        w = f;
        return cont(prompt());
    }
    std::string why;
    auto moved = withSeamAt(*w, in.point, tol, why);
    if (!moved) return cont(prompt(), why);
    w = std::shared_ptr<ON_Curve>(moved.release());
    return cont(prompt());
}

Preview CrvSeamCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_selecting) return pv;
    for (ObjectId id : m_curves) {
        const auto& w = m_work.at(id);
        pv.curves.push_back(w);
        addMarks(pv, *w);
    }
    pv.highlight = true;
    pv.quiet = m_curves;
    return pv;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TrimCommand.h"

#include <algorithm>
#include <cctype>

#include "core/CurveTools.h"
#include "core/Cutting.h"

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

}  // namespace

Prompt TrimCommand::prompt() const
{
    Prompt p;
    if (!m_picking) {
        p.text = "Select cutting objects. Press Enter when done (Enter alone: all objects)";
        p.selectObjects = true;
        return p;
    }
    p.text = "Select part to trim away. Press Enter when done";
    p.pickCurve = true;
    p.pickFaces = true;  // a click on a surface gives the face (and point) under it
    if (!m_done.empty()) p.options = {{"Undo", {}}};
    return p;
}

Step TrimCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return useCutters(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step TrimCommand::useCutters(CommandContext& ctx, std::vector<ObjectId> ids)
{
    if (ids.empty())  // Enter alone: every visible curve, surface and point cuts
        for (const Object& o : ctx.doc.objects())
            if (ctx.doc.isSelectable(o)) ids.push_back(o.id);
    m_cutters.clear();
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && (ON_Curve::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()) ||
                                                     ON_Point::Cast(o->geometry.get())))
            m_cutters.push_back(id);  // points cut curves they lie on (not surfaces)
    if (m_cutters.empty()) return {Step::State::Cancelled, {}, "There are no curves, surfaces or points to cut with."};
    ctx.doc.setSelection(m_cutters);  // the cutters stay highlighted while you pick
    m_picking = true;
    return cont(prompt());
}

Step TrimCommand::finish(CommandContext& ctx)
{
    ctx.doc.clearSelection();
    size_t n = 0;
    for (const auto& step : m_done) n += step.size();
    return {Step::State::Done, {}, n ? std::to_string(n) + (n == 1 ? " trim." : " trims.") : std::string()};
}

std::vector<const ON_Geometry*> TrimCommand::cutterGeometry(CommandContext& ctx, ObjectId id) const
{
    std::vector<const ON_Geometry*> out;
    for (ObjectId k : m_cutters)
        if (k != id)  // nothing is cut by itself
            if (const Object* co = ctx.doc.find(k)) out.push_back(co->geometry.get());
    return out;
}

Step TrimCommand::trimFace(CommandContext& ctx, ObjectId id, int face, const ON_3dPoint& at)
{
    const Object* o = id ? ctx.doc.find(id) : nullptr;
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return cont(prompt(), "Click on the part of a curve or surface to trim away.");
    const double tol = ctx.doc.absoluteTolerance();
    const BrepPieces bp = cutBrep(*b, cutterGeometry(ctx, id), ctx.cplane.zaxis, tol);
    if (!bp.whole) return cont(prompt(), bp.warning);
    if (bp.regions < 2)
        return cont(prompt(), bp.cut ? "The cut must run from edge to edge, or close on itself."
                                     : "That surface does not meet the cutting objects.");
    const int region = regionAt(bp, face, at);
    if (region < 0) return cont(prompt(), "Click on the part of a surface to trim away.");
    auto rest = withoutRegion(bp, region);
    if (rest.empty()) return cont(prompt(), "Nothing would be left of that surface.");
    Done done{id, o->geometry, {}};
    const int layer = o->layer;
    const ON_Plane frame = o->frame;
    const bool cutter = std::find(m_cutters.begin(), m_cutters.end(), id) != m_cutters.end();
    if (!ctx.doc.replace(id, *rest[0])) return cont(prompt(), "The trimmed surface is not valid.");
    for (size_t k = 1; k < rest.size(); ++k)
        if (ObjectId a = ctx.doc.add(*rest[k], layer, &frame)) {
            done.added.push_back(a);
            if (cutter) m_cutters.push_back(a);
        }
    m_done.push_back({done});
    ctx.doc.setSelection(m_cutters);
    return cont(prompt());
}

std::string TrimCommand::cutsFor(CommandContext& ctx, ObjectId id, Cuts& out) const
{
    const double tol = ctx.doc.absoluteTolerance();
    const Object* o = id ? ctx.doc.find(id) : nullptr;
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return "No curve there; click on the part to trim away.";
    out.at = curveCutPositions(*c, cutterGeometry(ctx, id), tol);
    out.n = segmentCount(*c, tol);
    out.closed = c->IsClosed();
    // Cuts at the ends of an open curve cut nothing off.
    if (!out.closed)
        out.at.erase(std::remove_if(out.at.begin(), out.at.end(), [&](double t) { return t <= 1e-9 || t >= out.n - 1e-9; }),
                     out.at.end());
    if (out.at.empty()) return "That curve does not cross the cutting objects.";
    if (out.closed && out.at.size() < 2) return "A closed curve needs two intersections to trim.";
    return {};
}

// Pieces: open curve, piece i runs from cut i-1 (or the start) to cut i (or the end); closed curve,
// piece i runs from cut i to cut i+1, the last one round across the seam to cut 0.
int TrimCommand::pieceAt(const Cuts& cuts, double t)
{
    const int j = int(std::upper_bound(cuts.at.begin(), cuts.at.end(), t) - cuts.at.begin());
    if (!cuts.closed) return j;
    return j == 0 ? int(cuts.at.size()) - 1 : j - 1;
}

std::string TrimCommand::remove(CommandContext& ctx, ObjectId id, const Cuts& cuts, const std::vector<bool>& away, Done& done)
{
    const double tol = ctx.doc.absoluteTolerance();
    const Object* o = ctx.doc.find(id);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return "No curve there; click on the part to trim away.";
    const int pieces = int(away.size());
    // What is left: each run of neighbouring pieces kept, as one curve.
    std::vector<std::unique_ptr<ON_Curve>> kept;
    auto from = [&](int i) { return cuts.closed ? cuts.at[size_t(i)] : (i == 0 ? 0.0 : cuts.at[size_t(i - 1)]); };
    auto to = [&](int i) { return cuts.closed ? cuts.at[size_t((i + 1) % pieces)] : (i == pieces - 1 ? cuts.n : cuts.at[size_t(i)]); };
    if (cuts.closed) {
        int first = -1;  // a piece taken away: runs are walked from just after it, so none is split by the seam
        for (int i = 0; i < pieces && first < 0; ++i)
            if (away[size_t(i)]) first = i;
        if (first < 0) return "Nothing to trim there.";
        for (int k = 1; k <= pieces;) {
            const int i = (first + k) % pieces;
            if (away[size_t(i)]) {
                ++k;
                continue;
            }
            int last = i, steps = 0;
            while (k + steps + 1 <= pieces && !away[size_t((first + k + steps + 1) % pieces)]) ++steps, last = (first + k + steps) % pieces;
            kept.push_back(curvePiece(*c, from(i), to(last), tol));
            k += steps + 1;
        }
    } else {
        for (int i = 0; i < pieces;) {
            if (away[size_t(i)]) {
                ++i;
                continue;
            }
            int last = i;
            while (last + 1 < pieces && !away[size_t(last + 1)]) ++last;
            kept.push_back(curvePiece(*c, from(i), to(last), tol));
            i = last + 1;
        }
    }
    kept.erase(std::remove(kept.begin(), kept.end(), nullptr), kept.end());
    if (kept.empty()) return "Nothing would be left of that curve.";

    done = Done{id, o->geometry, {}};
    const int layer = o->layer;
    const ON_Plane frame = o->frame;  // further pieces keep the curve's direction
    const bool cutter = std::find(m_cutters.begin(), m_cutters.end(), id) != m_cutters.end();
    if (!ctx.doc.replace(id, *kept[0])) return "The trimmed curve is not valid.";
    for (size_t k = 1; k < kept.size(); ++k)
        if (ObjectId a = ctx.doc.add(*kept[k], layer, &frame)) {
            done.added.push_back(a);
            if (cutter) m_cutters.push_back(a);  // the pieces cut like the rest of their curve did
        }
    return {};
}

Step TrimCommand::trim(CommandContext& ctx, ObjectId id, const ON_3dPoint& at)
{
    Cuts cuts;
    if (std::string why = cutsFor(ctx, id, cuts); !why.empty()) return cont(prompt(), why);
    const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
    const int pieces = int(cuts.at.size()) + (cuts.closed ? 0 : 1);
    std::vector<bool> away(size_t(pieces), false);
    away[size_t(pieceAt(cuts, positionNear(*c, at, ctx.doc.absoluteTolerance())))] = true;
    Done d;
    if (std::string why = remove(ctx, id, cuts, away, d); !why.empty()) return cont(prompt(), why);
    m_done.push_back({d});
    ctx.doc.setSelection(m_cutters);
    return cont(prompt());
}

Step TrimCommand::trimBox(CommandContext& ctx, const Input& in)
{
    // Per curve: a crossing box takes away every piece it reaches; a window, the pieces wholly inside.
    std::vector<ObjectId> ids;
    for (const BoxSample& s : in.samples)
        if (std::find(ids.begin(), ids.end(), ObjectId(s.object)) == ids.end()) ids.push_back(ObjectId(s.object));
    std::vector<Done> step;
    std::string why;
    for (ObjectId id : ids) {
        Cuts cuts;
        if (!cutsFor(ctx, id, cuts).empty()) continue;  // not cut: nothing to take away
        const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
        const int pieces = int(cuts.at.size()) + (cuts.closed ? 0 : 1);
        std::vector<int> in_(size_t(pieces), 0), out_(size_t(pieces), 0);
        for (const BoxSample& s : in.samples) {
            if (ObjectId(s.object) != id) continue;
            const int i = pieceAt(cuts, positionNear(*c, s.point, ctx.doc.absoluteTolerance()));
            (s.inside ? in_ : out_)[size_t(i)]++;
        }
        std::vector<bool> away(size_t(pieces), false);
        bool any = false;
        for (int i = 0; i < pieces; ++i) {
            away[size_t(i)] = in.crossing ? in_[size_t(i)] > 0 : (in_[size_t(i)] > 0 && out_[size_t(i)] == 0);
            any = any || away[size_t(i)];
        }
        if (!any) continue;
        Done d;
        if (std::string w = remove(ctx, id, cuts, away, d); !w.empty()) {
            why = w;
            continue;
        }
        step.push_back(d);
    }
    if (step.empty()) return cont(prompt(), why.empty() ? "The box takes nothing away; it must reach a part between cuts." : why);
    m_done.push_back(std::move(step));
    ctx.doc.setSelection(m_cutters);
    return cont(prompt());
}

Step TrimCommand::input(CommandContext& ctx, const Input& in)
{
    if (!m_picking) {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return useCutters(ctx, ctx.doc.selected());
        return cont(prompt(), "Select cutting curves in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return finish(ctx);
    if (in.kind == Input::Kind::Text && isOption(in.text, "undo")) {
        if (m_done.empty()) return cont(prompt(), "Nothing to undo.");
        const std::vector<Done> step = m_done.back();
        m_done.pop_back();
        for (auto d = step.rbegin(); d != step.rend(); ++d) {
            for (ObjectId a : d->added) {
                ctx.doc.remove(a);
                m_cutters.erase(std::remove(m_cutters.begin(), m_cutters.end(), a), m_cutters.end());
            }
            ctx.doc.replace(d->id, *d->before);
        }
        ctx.doc.setSelection(m_cutters);
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Box) return trimBox(ctx, in);
    if (in.kind == Input::Kind::Face) return trimFace(ctx, ObjectId(in.object), in.part, in.point);
    if (in.kind != Input::Kind::Curve) return cont(prompt(), "Click on the part of a curve or surface to trim away.");
    return trim(ctx, ObjectId(in.object), in.point);
}

}  // namespace dn

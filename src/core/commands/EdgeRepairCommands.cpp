// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EdgeRepairCommands.h"

#include <cstdio>
#include <memory>

#include "core/Check.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

constexpr double kAngleTol = ON_PI / 180.0;  // edges meeting within a degree count as continuing smoothly

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3g", v);
    return buf;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

Prompt edgePrompt(const char* text)
{
    Prompt p;
    p.text = text;
    p.pickEdges = true;
    return p;
}

std::shared_ptr<const ON_Curve> edgeCurve(const CommandContext& ctx, ObjectId id, int edge)
{
    const ON_Brep* b = brepOf(ctx, id);
    if (!b || edge < 0 || edge >= b->m_E.Count()) return nullptr;
    return std::shared_ptr<const ON_Curve>(b->m_E[edge].DuplicateCurve());
}

}  // namespace

// ---------------------------------------------------------------- RebuildEdges, ExtractBadSrf, MergeAllEdges

const char* EdgeObjectsCommand::name() const
{
    switch (m_kind) {
    case Kind::RebuildEdges: return "RebuildEdges";
    case Kind::ExtractBadSrf: return "ExtractBadSrf";
    case Kind::MergeAllEdges: return "MergeAllEdges";
    }
    return "";
}

Step EdgeObjectsCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    Prompt p;
    p.text = "Select surfaces or polysurfaces. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step EdgeObjectsCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : run(ctx);
    Prompt p;
    p.text = "Select surfaces or polysurfaces. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step EdgeObjectsCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    const std::vector<ObjectId> ids = ctx.doc.selected();
    size_t objects = 0, edges = 0, mended = 0, stillBad = 0, unchanged = 0;
    size_t badFaces = 0, singles = 0;
    int from = 0, into = 0;
    std::vector<ObjectId> extracted;
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        switch (m_kind) {
        case Kind::RebuildEdges: {
            const bool wasBad = o->broken || !checkGeometry(*b, tol).valid;
            RebuildEdgesResult r = rebuildEdges(*b, tol);
            if (!r.brep) continue;
            const bool nowGood = r.brep->IsValid() && checkGeometry(*r.brep, tol).valid;
            if (!ctx.doc.replace(id, *r.brep)) {
                ++unchanged;
                continue;
            }
            ++objects;
            edges += size_t(r.edges);
            if (wasBad && nowGood) ++mended;
            if (!nowGood) ++stillBad;
            break;
        }
        case Kind::ExtractBadSrf: {
            ExtractBadResult r = extractBadFaces(*b, tol);
            if (r.bad.empty()) {
                if (b->m_F.Count() == 1 && !checkGeometry(*b, tol).valid) ++singles;
                continue;
            }
            ++objects;
            badFaces += r.bad.size();
            if (r.rest) {
                if (!ctx.doc.replace(id, *r.rest)) {  // the rest of an object not marked broken, itself not valid
                    ctx.doc.remove(id);
                    ctx.doc.add(*r.rest, layer, &frame, true);
                }
            } else {
                ctx.doc.remove(id);
            }
            for (const auto& f : r.bad)
                if (ObjectId nid = ctx.doc.add(*f, layer, &frame, true)) extracted.push_back(nid);
            break;
        }
        case Kind::MergeAllEdges: {
            ON_Brep c(*b);
            const auto [f, t] = mergeAllEdges(c, kAngleTol);
            if (!f || !ctx.doc.replace(id, c)) continue;
            ++objects;
            from += f, into += t;
            break;
        }
        }
    }
    switch (m_kind) {
    case Kind::RebuildEdges: {
        if (!objects) return done(unchanged ? "The edges could not be rebuilt: the objects are left as they were." : "No edges to rebuild.");
        std::string msg = "Rebuilt " + count(edges, "edge", "edges") + " on " + count(objects, "object", "objects") + ".";
        if (mended) msg += " " + count(mended, "object was", "objects were") + " not valid, now valid.";
        if (stillBad)
            msg += " " + count(stillBad, "object is", "objects are") + " still not valid: ExtractBadSrf can take the bad faces out.";
        return done(msg);
    }
    case Kind::ExtractBadSrf:
        if (!objects)
            return done(singles ? count(singles, "object is a single bad surface", "objects are single bad surfaces") +
                                      ": nothing to take out of it; RebuildEdges may repair it."
                                : "No bad faces found.");
        ctx.doc.setSelection(extracted);
        return done(count(badFaces, "bad face", "bad faces") + " extracted from " + count(objects, "object", "objects") + ".");
    case Kind::MergeAllEdges:
        if (!objects) return done("No edges to merge.");
        return done(count(size_t(from), "edge", "edges") + " merged into " + std::to_string(into) + " on " +
                    count(objects, "object", "objects") + ".");
    }
    return done({});
}

// ---------------------------------------------------------------- SplitEdge

Prompt SplitEdgeCommand::prompt() const
{
    if (m_edge < 0) return edgePrompt("Edge to split");
    Prompt p;
    p.text = "Point on the edge to split at";
    return p;
}

Step SplitEdgeCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step SplitEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (m_edge < 0) {
        if (in.kind != Input::Kind::Edge || !brepOf(ctx, in.object)) return cont(prompt(), "Click an edge.");
        m_object = in.object;
        m_edge = in.part;
        return cont(prompt());
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p || !p->IsValid()) return cont(prompt(), "Pick a point on the edge.");
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    std::string why;
    std::unique_ptr<ON_Brep> r = splitEdgeAt(*b, m_edge, *p, ctx.doc.absoluteTolerance(), why);
    if (!r) return cont(prompt(), why);
    if (!ctx.doc.replace(m_object, *r)) return cont(prompt(), "The edge could not be split there.");
    return done("The edge is split in two.");
}

Preview SplitEdgeCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    auto c = edgeCurve(ctx, m_object, m_edge);
    if (!c) return pv;
    pv.highlight = true;
    pv.curves.push_back(c);
    if (cursor.IsValid()) pv.markers.push_back(c->PointAt(closestParameter(*c, cursor)));
    return pv;
}

// ---------------------------------------------------------------- MergeEdge

Step MergeEdgeCommand::start(CommandContext&, const std::string&) { return cont(edgePrompt("Edge to merge")); }

Step MergeEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Brep* b = in.kind == Input::Kind::Edge ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(edgePrompt("Edge to merge"), "Click an edge.");
    ON_Brep c(*b);
    int edge = in.part;
    const int n = mergeEdge(c, edge, kAngleTol);
    if (!n)
        return cont(edgePrompt("Edge to merge"),
                    "Nothing to merge: no edge continues this one smoothly along the same faces.");
    if (!c.IsValid() || !ctx.doc.replace(in.object, c)) return cont(edgePrompt("Edge to merge"), "The edges could not be merged.");
    return done(std::to_string(n) + " edges merged into 1.");
}

// ---------------------------------------------------------------- JoinEdge

Prompt JoinEdgeCommand::prompt() const
{
    switch (m_stage) {
    case Stage::First: return edgePrompt("First naked edge to join");
    case Stage::Second: return edgePrompt("Second naked edge to join");
    case Stage::Confirm: {
        Prompt p;
        p.text = "The edges are " + num(m_gap) + " apart. Join anyway?";
        p.options = {{"Yes", ""}, {"No", ""}};
        return p;
    }
    }
    return {};
}

Step JoinEdgeCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step JoinEdgeCommand::join(CommandContext& ctx)
{
    const ON_Brep* a = brepOf(ctx, m_a);
    const ON_Brep* b = m_b == m_a ? nullptr : brepOf(ctx, m_b);
    if (!a || (m_b != m_a && !b)) return {Step::State::Cancelled, {}, {}};
    std::string why;
    std::unique_ptr<ON_Brep> r = joinEdges(*a, m_ea, b, m_eb, why);
    if (!r) {
        m_stage = Stage::Second;
        m_b = 0, m_eb = -1;
        return cont(prompt(), why.empty() ? "The edges could not be joined." : why);
    }
    if (!ctx.doc.replace(m_a, *r)) return cont(prompt(), "The edges could not be joined.");
    if (b) ctx.doc.remove(m_b);
    std::string msg = m_gap <= ctx.doc.absoluteTolerance() ? "The edges are joined." : "The edges are joined (they were " + num(m_gap) + " apart).";
    if (b) msg += " The two objects are one now.";
    return done(msg);
}

Step JoinEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Confirm) {
        const std::string t = in.kind == Input::Kind::Text ? in.text : std::string();
        if (t == "Yes" || t == "yes" || t == "Y" || t == "y") return join(ctx);
        if (in.kind == Input::Kind::Enter || t == "No" || t == "no" || t == "N" || t == "n") return done("The edges are not joined.");
        return cont(prompt(), "Yes or No.");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Brep* b = in.kind == Input::Kind::Edge ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(prompt(), "Click a naked edge.");
    if (b->m_E[in.part].m_ti.Count() != 1) return cont(prompt(), "That edge is not naked: it already joins two faces.");
    if (m_stage == Stage::First) {
        m_a = in.object, m_ea = in.part;
        m_stage = Stage::Second;
        return cont(prompt());
    }
    if (in.object == m_a && in.part == m_ea) return cont(prompt(), "Pick another edge.");
    const ON_Brep* a = brepOf(ctx, m_a);
    if (!a) return {Step::State::Cancelled, {}, {}};
    const EdgeGap g = measureEdges(a->m_E[m_ea], b->m_E[in.part]);
    if (g.kind == EdgeGap::Kind::NotEndToEnd) return cont(prompt(), "The edges do not run end to end: SplitEdge one of them first.");
    if (g.kind == EdgeGap::Kind::TooFar)
        return cont(prompt(), "The edges are " + num(g.gap) + " apart: too far to join (more than a tenth of the shorter one).");
    m_b = in.object, m_eb = in.part, m_gap = g.gap;
    if (g.gap <= ctx.doc.absoluteTolerance()) return join(ctx);
    m_stage = Stage::Confirm;
    return cont(prompt());
}

Preview JoinEdgeCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    pv.highlight = true;
    if (auto c = edgeCurve(ctx, m_a, m_ea)) pv.curves.push_back(c);
    if (m_stage == Stage::Confirm)
        if (auto c = edgeCurve(ctx, m_b, m_eb)) pv.curves.push_back(c);
    return pv;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BooleanCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/HardSurface.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {
std::string solids(size_t n) { return std::to_string(n) + (n == 1 ? " solid" : " solids"); }
}  // namespace

const char* BooleanCommand::name() const
{
    switch (m_op) {
    case BooleanOp::Union: return "BooleanUnion";
    case BooleanOp::Difference: return "BooleanDifference";
    case BooleanOp::Intersection: return "BooleanIntersection";
    }
    return "Boolean";
}

Prompt BooleanCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    if (m_op == BooleanOp::Union) p.text = "Select solids to union. Press Enter when done";
    else if (m_op == BooleanOp::Difference)
        p.text = m_second ? "Select solids to subtract with. Press Enter when done" : "Select solids to subtract from. Press Enter when done";
    else
        p.text = m_second ? "Select the second set of solids. Press Enter when done" : "Select the first set of solids. Press Enter when done";
    // Batch 34B (docs/commands/ai_freeform.md, gap 5): DeleteInput=No keeps the solids used (floor slabs cut from a
    // mass that stays). Not remembered: each run starts with Yes.
    p.options = {{"DeleteInput", m_deleteInput ? "Yes" : "No"}};
    if (m_op != BooleanOp::Intersection) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", m_fillet);
        p.options.push_back({"Fillet", b});
        p.options.push_back({"FilletType", edgeFinishName(EdgeFinish(m_filletType))});
    }
    return p;
}

Step BooleanCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.selected().size();
    if (m_op == BooleanOp::Union && n >= 2) {
        if (!ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();  // options typed with the name: given first, then Enter runs it
        p.enterAfterOptions = true;
        return {Step::State::Continue, p, {}};
    }
    if (m_op != BooleanOp::Union && n >= 1) {
        m_first = ctx.doc.selected();
        m_second = true;
        ctx.doc.clearSelection();
    }
    return {Step::State::Continue, prompt(), {}};
}

Step BooleanCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        std::string t = in.text, v;
        if (const size_t eq = t.find('='); eq != std::string::npos) v = t.substr(eq + 1), t = t.substr(0, eq);
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (t.size() >= 2 && std::string("deleteinput").rfind(t, 0) == 0) {
            m_deleteInput = v.empty() ? !m_deleteInput : (v == "yes" || v == "true");
            return {Step::State::Continue, prompt(), {}};
        }
        if (m_op != BooleanOp::Intersection && t == "fillettype") {
            EdgeFinish f = EdgeFinish(m_filletType);
            if (v.empty()) f = EdgeFinish(m_filletType % 3 + 1);
            else if (!parseEdgeFinish(v, f) || f == EdgeFinish::None) return {Step::State::Continue, prompt(), "FilletType is Fillet, Chamfer or Blend."};
            m_filletType = int(f);
            return {Step::State::Continue, prompt(), {}};
        }
        if (m_op != BooleanOp::Intersection && t.size() >= 2 && std::string("fillet").rfind(t, 0) == 0) {
            const auto r = parseNumber(v);
            if (!r || *r < 0) return {Step::State::Continue, prompt(), "Fillet= is the radius for the seams (0: none)."};
            m_fillet = *r;
            return {Step::State::Continue, prompt(), {}};
        }
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select solids in a viewport, then press Enter."};
    // The first set's objects are not part of the second.
    std::vector<ObjectId> sel;
    for (ObjectId id : ctx.doc.selected())
        if (std::find(m_first.begin(), m_first.end(), id) == m_first.end()) sel.push_back(id);
    if (sel.empty()) return {Step::State::Cancelled, {}, {}};
    if (m_op == BooleanOp::Union) {
        if (sel.size() < 2) return {Step::State::Continue, prompt(), "Select at least two solids."};
        return run(ctx);
    }
    if (!m_second) {
        m_first = sel;
        m_second = true;
        ctx.doc.clearSelection();
        return {Step::State::Continue, prompt(), {}};
    }
    ctx.doc.setSelection(sel);
    return run(ctx);
}

Step BooleanCommand::run(CommandContext& ctx)
{
    // Union: everything selected; the others: the first set, and the selection as the second.
    std::vector<ObjectId> first = m_op == BooleanOp::Union ? ctx.doc.selected() : m_first, second;
    if (m_op != BooleanOp::Union) second = ctx.doc.selected();
    std::vector<const ON_Brep*> a, b;
    std::vector<ObjectId> used;
    size_t notSolid = 0;
    auto gather = [&](const std::vector<ObjectId>& ids, std::vector<const ON_Brep*>& out) {
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            const ON_Brep* br = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!br || !br->IsSolid()) {
                ++notSolid;
                continue;
            }
            out.push_back(br);
            used.push_back(id);
        }
    };
    gather(first, a);
    gather(second, b);
    auto fail = [&](const std::string& why) {
        ctx.doc.clearSelection();
        // Batch 27C (docs/commands/mcp_ai_modeling.md): a Boolean that changed nothing ends cancelled, with its reason,
        // so the outcome itself says it failed (MCP's run_command answers "error: ...").
        return Step{Step::State::Cancelled, {}, why};
    };
    if (notSolid) return fail("Only closed solids can be used; " + std::to_string(notSolid) + (notSolid == 1 ? " object is" : " objects are") + " not. Nothing was changed.");
    if (m_op == BooleanOp::Union ? a.size() < 2 : (a.empty() || b.empty())) return fail("Not enough solids selected. Nothing was changed.");
    const BooleanResult r = booleanSets(a, b, m_op, ctx.doc.absoluteTolerance());
    if (!r.error.empty()) return fail(r.error + " Nothing was changed.");
    if (!r.meet) {
        if (m_op == BooleanOp::Intersection) return fail("The solids do not overlap. Nothing was changed.");
        if (m_op == BooleanOp::Union) return fail("The solids do not intersect. Nothing was changed.");
        // Difference with nothing touched: only solids the cutters swallow whole would change.
        bool same = r.breps.size() == a.size();
        for (int u : r.unchanged) same = same && u >= 0;
        if (same) return fail("The solids do not intersect. Nothing was changed.");
    }
    // Card 34D: Fillet= rounds the seams where the solids met (edges lying on both sets) in each new solid; if that
    // fails nothing is changed (the Boolean alone is one run without Fillet=).
    std::vector<std::unique_ptr<ON_Brep>> rounded(r.breps.size());
    std::string roundMsg;
    if (m_fillet > 0 && m_op != BooleanOp::Intersection) {
        const double tol = ctx.doc.absoluteTolerance();
        const EdgeFinish finish = EdgeFinish(m_filletType);
        int seams = 0;
        RoundingReport all;
        char sz[32];
        std::snprintf(sz, sizeof sz, "%g", m_fillet);
        std::string kernel;
        for (size_t i = 0; i < r.breps.size(); ++i) {
            if (r.unchanged[i] >= 0) continue;
            const std::vector<int> edges = m_op == BooleanOp::Union ? edgesWhereMet(*r.breps[i], a, tol) : edgesOnBoth(*r.breps[i], a, b, tol);
            if (edges.empty()) continue;
            EdgeRoundResult f = finishEdges(*r.breps[i], edges, finish, m_fillet, tol);
            if (!f.brep || !f.failed.empty())
                return fail("The Boolean worked but its " + std::to_string(edges.size()) + " seam edges could not be " +
                            (finish == EdgeFinish::Chamfer ? "chamfered" : finish == EdgeFinish::Blend ? "blended" : "filleted") + " with " +
                            sz + ": " + (f.why.empty() ? "the kernel made nothing" : f.why[0]) +
                            " Nothing was changed (run it without Fillet= for the Boolean alone, or try a smaller size).");
            const RoundingReport rep = roundingReport(*r.breps[i], *f.brep, tol);
            seams += int(edges.size());
            all.faces += rep.faces, all.flat += rep.flat, all.seams += rep.seams, all.g2 += rep.g2, all.g1 += rep.g1, all.g0 += rep.g0, all.gaps += rep.gaps;
            all.worstAngle = std::max(all.worstAngle, rep.worstAngle);
            if (rep.faces > rep.flat) {
                if (all.radiusMax == 0 && all.radiusMin == 0) all.radiusMin = rep.radiusMin, all.radiusMax = rep.radiusMax;
                else all.radiusMin = std::min(all.radiusMin, rep.radiusMin), all.radiusMax = std::max(all.radiusMax, rep.radiusMax);
            }
            if (kernel.find(f.kernel) == std::string::npos) kernel += (kernel.empty() ? "" : "+") + f.kernel;
            rounded[i] = std::move(f.brep);
        }
        if (!seams) roundMsg = " No seam edges were found to round.";
        else
            roundMsg = " Seams: " + std::to_string(seams) + " edges " +
                       (finish == EdgeFinish::Chamfer ? "chamfered " : finish == EdgeFinish::Blend ? "blended " : "filleted ") + sz +
                       " (" + kernel + "); " + all.text() + ".";
    }
    // Results go on the layer of the first solid; unchanged solids stay as they are.
    const Object* firstObj = ctx.doc.find(used.front());
    const int layer = firstObj->layer;
    const ON_Plane frame = firstObj->frame;
    std::vector<bool> keep(used.size(), false);
    for (int u : r.unchanged)
        if (u >= 0) keep[size_t(u)] = true;
    std::vector<ObjectId> made;
    for (size_t i = 0; i < r.breps.size(); ++i)
        if (r.unchanged[i] < 0)
            if (ObjectId id = ctx.doc.add(rounded[i] ? *rounded[i] : *r.breps[i], layer, &frame)) made.push_back(id);
    // A result the document would not take: nothing is removed for it (two solids were, and "Nothing is left" was said).
    const size_t fresh = size_t(std::count_if(r.unchanged.begin(), r.unchanged.end(), [](int u) { return u < 0; }));
    if (made.size() < fresh) {
        for (ObjectId id : made) ctx.doc.remove(id);
        return fail("The Boolean's result is not a valid solid. Nothing was changed.");
    }
    size_t removed = 0;
    for (size_t i = 0; i < used.size() && m_deleteInput; ++i)
        if (!keep[i]) {
            ctx.doc.remove(used[i]);
            ++removed;
        }
    ctx.doc.clearSelection();
    if (!made.empty()) ctx.doc.setSelection(made);
    std::string how = r.note.empty() ? "" : " " + r.note;  // card 42D: faces in one plane, and how it was made
    // Card HARD (12_void_inside): a solid with a hollow is one object; said, since nothing of a hollow shows from outside.
    int hollows = 0;
    for (size_t i = 0; i < r.breps.size(); ++i) {
        if (r.unchanged[i] >= 0) continue;
        ON_SimpleArray<ON_Brep*> parts;
        const int n = (rounded[i] ? *rounded[i] : *r.breps[i]).GetConnectedComponents(parts, true);
        for (int k = 0; k < parts.Count(); ++k) delete parts[k];
        hollows += std::max(0, n - 1);
    }
    if (hollows > 0 && !made.empty())
        how += " " + std::to_string(hollows) + (hollows == 1 ? " hollow" : " hollows") +
               " inside (closed, not seen from outside; part of the solid: its volume is the solid's less the hollow).";
    if (!m_deleteInput) {
        if (made.empty()) return {Step::State::Done, {}, "Nothing is left of the overlap; the " + solids(used.size()) + " are kept." + how};
        return {Step::State::Done, {}, solids(made.size()) + " made; the " + solids(used.size()) + " used are kept (DeleteInput=No)." + roundMsg + how};
    }
    if (made.empty()) return {Step::State::Done, {}, "Nothing is left: " + solids(removed) + " removed." + how};
    return {Step::State::Done, {}, solids(removed) + " replaced by " + solids(made.size()) + "." + roundMsg + how};
}

// ---------------------------------------------------------------- BooleanSplit

Prompt BooleanSplitCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    p.text = m_second ? "Select cutting objects (solids, surfaces or polysurfaces). Press Enter when done"
                      : "Select solids to split. Press Enter when done";
    return p;
}

Step BooleanSplitCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) {
        m_first = ctx.doc.selected();
        m_second = true;
        ctx.doc.clearSelection();
    }
    return {Step::State::Continue, prompt(), {}};
}

Step BooleanSplitCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
    std::vector<ObjectId> sel;
    for (ObjectId id : ctx.doc.selected())
        if (std::find(m_first.begin(), m_first.end(), id) == m_first.end()) sel.push_back(id);
    if (sel.empty()) return {Step::State::Cancelled, {}, {}};
    if (!m_second) {
        m_first = sel;
        m_second = true;
        ctx.doc.clearSelection();
        return {Step::State::Continue, prompt(), {}};
    }
    return run(ctx, sel);
}

Step BooleanSplitCommand::run(CommandContext& ctx, const std::vector<ObjectId>& cutterIds)
{
    const double tol = ctx.doc.absoluteTolerance();
    auto brepOf = [&](ObjectId id) {
        const Object* o = ctx.doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    };
    std::vector<const ON_Brep*> cutters;
    for (ObjectId id : cutterIds)
        if (const ON_Brep* b = brepOf(id)) cutters.push_back(b);
    ctx.doc.clearSelection();
    if (cutters.empty()) return {Step::State::Cancelled, {}, "Only solids, surfaces and polysurfaces can cut. Nothing was changed."};
    size_t open = 0, other = 0, split = 0;
    std::string why, how;
    std::vector<ObjectId> made;
    for (ObjectId id : m_first) {
        const ON_Brep* b = brepOf(id);
        if (!b) {
            ++other;
            continue;
        }
        if (!b->IsSolid()) {
            ++open;
            continue;
        }
        // Each cutter in turn divides every piece so far; a piece it does not divide stays as it is.
        std::vector<std::unique_ptr<ON_Brep>> pieces;
        pieces.push_back(std::make_unique<ON_Brep>(*b));
        bool divided = false;
        for (const ON_Brep* c : cutters) {
            std::vector<std::unique_ptr<ON_Brep>> next;
            for (auto& p : pieces) {
                BooleanResult r = booleanSplit(*p, *c, tol);
                if (!r.error.empty() || r.breps.size() < 2) {
                    if (r.meet && why.empty()) why = r.error;
                    next.push_back(std::move(p));
                    continue;
                }
                divided = true;
                if (!r.note.empty() && how.find(r.note) == std::string::npos) how += " " + r.note;  // card 42D
                for (auto& q : r.breps) next.push_back(std::move(q));
            }
            pieces = std::move(next);
        }
        if (!divided) continue;
        const Object* o = ctx.doc.find(id);
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        for (auto& p : pieces)
            if (ObjectId nid = ctx.doc.add(*p, layer, &frame)) made.push_back(nid);
        ctx.doc.remove(id);
        ++split;
    }
    std::string note;
    if (open) note += " " + std::to_string(open) + (open == 1 ? " object is" : " objects are") + " not a closed solid (use Split for surfaces).";
    if (other) note += " " + std::to_string(other) + (other == 1 ? " object is" : " objects are") + " not a solid.";
    if (!split) {
        std::string msg = why.empty() ? "The cutters do not meet the solids." : why;
        return {Step::State::Cancelled, {}, msg + note + " Nothing was changed."};  // batch 27C: changed nothing
    }
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, solids(split) + " split into " + std::to_string(made.size()) + " pieces." + note + how};
}

// ---------------------------------------------------------------- Boolean2Objects

namespace {

const char* const kResultNames[] = {"Union", "AMinusB", "BMinusA", "Intersection", "Split"};

Boolean2Result& lastResult()
{
    static Boolean2Result r = Boolean2Result::Union;
    return r;
}
bool& lastDeleteInput2()
{
    static bool d = true;
    return d;
}

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

Prompt Boolean2ObjectsCommand::prompt() const
{
    Prompt p;
    if (!m_choosing) {
        p.selectObjects = true;
        p.text = "Select two solids (the first, then the second). Press Enter when done";
        return p;
    }
    p.text = std::string("Click for the next result, Enter to use this one (") + kResultNames[int(m_kind)] + ")";
    p.options = {{"Result", kResultNames[int(m_kind)]}, {"Next", ""}, {"DeleteInput", m_deleteInput ? "Yes" : "No"}};
    p.noSnap = true;
    return p;
}

Step Boolean2ObjectsCommand::start(CommandContext& ctx, const std::string&)
{
    m_deleteInput = lastDeleteInput2();
    std::vector<ObjectId> solidsSelected;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr; b && b->IsSolid()) solidsSelected.push_back(id);
    }
    if (solidsSelected.size() == 2) return take(ctx, solidsSelected);
    return {Step::State::Continue, prompt(), {}};
}

Step Boolean2ObjectsCommand::take(CommandContext& ctx, const std::vector<ObjectId>& two)
{
    auto brepOf = [&](ObjectId id) {
        const Object* o = ctx.doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    };
    const ON_Brep* a = brepOf(two[0]);
    const ON_Brep* b = brepOf(two[1]);
    if (!a || !b || !a->IsSolid() || !b->IsSolid()) return {Step::State::Continue, prompt(), "Select two closed solids."};
    m_a = two[0];
    m_b = two[1];
    const double tol = ctx.doc.absoluteTolerance();
    m_results.clear();
    bool meet = false, any = false;
    for (int k = 0; k < 5; ++k) {
        auto r = std::make_shared<BooleanResult>(boolean2(*a, *b, Boolean2Result(k), tol));
        meet = meet || r->meet;
        any = any || (r->error.empty() && !r->breps.empty());
        m_results.push_back(std::move(r));
    }
    ctx.doc.clearSelection();
    if (!meet) return {Step::State::Cancelled, {}, "The solids do not meet. Nothing was changed."};  // batch 27C
    if (!any) return {Step::State::Cancelled, {}, (m_results[0]->error.empty() ? "No result could be made." : m_results[0]->error) + " Nothing was changed."};
    m_choosing = true;
    m_kind = lastResult();
    const auto& cur = *m_results[size_t(m_kind)];
    if (!cur.error.empty() || cur.breps.empty()) next();
    return {Step::State::Continue, prompt(), {}};
}

void Boolean2ObjectsCommand::next()
{
    for (int step = 1; step <= 5; ++step) {
        const int k = (int(m_kind) + step) % 5;
        const auto& r = *m_results[size_t(k)];
        if (r.error.empty() && !r.breps.empty()) {
            m_kind = Boolean2Result(k);
            return;
        }
    }
}

Step Boolean2ObjectsCommand::finish(CommandContext& ctx)
{
    const auto& r = *m_results[size_t(m_kind)];
    const Object* o = ctx.doc.find(m_a);
    const int layer = o ? o->layer : ctx.doc.currentLayer();
    const ON_Plane frame = o ? o->frame : ON_xy_plane;
    std::vector<ObjectId> made;
    for (const auto& p : r.breps)
        if (ObjectId id = ctx.doc.add(*p, layer, &frame)) made.push_back(id);
    if (m_deleteInput) {
        ctx.doc.remove(m_a);
        ctx.doc.remove(m_b);
    }
    ctx.doc.setSelection(made);
    lastResult() = m_kind;
    lastDeleteInput2() = m_deleteInput;
    return {Step::State::Done, {}, std::string(kResultNames[int(m_kind)]) + ": " + solids(made.size()) + " made."};
}

Step Boolean2ObjectsCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_choosing) {
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select two solids in a viewport, then press Enter."};
        const std::vector<ObjectId> sel = ctx.doc.selected();
        if (sel.empty()) return {Step::State::Cancelled, {}, {}};
        if (sel.size() != 2) return {Step::State::Continue, prompt(), "Select exactly two solids."};
        return take(ctx, sel);
    }
    if (in.kind == Input::Kind::Enter) return finish(ctx);
    if (in.kind == Input::Kind::Point) {
        next();
        return {Step::State::Continue, prompt(), {}};
    }
    if (in.kind == Input::Kind::Text) {
        const std::string w = lowered(in.text);
        if (w == "next" || w == "result") {
            next();
            return {Step::State::Continue, prompt(), {}};
        }
        if (w == "deleteinput") {
            m_deleteInput = !m_deleteInput;
            return {Step::State::Continue, prompt(), {}};
        }
        for (int k = 0; k < 5; ++k)
            if (w == lowered(kResultNames[k])) {
                const auto& r = *m_results[size_t(k)];
                if (!r.error.empty() || r.breps.empty())
                    return {Step::State::Continue, prompt(), std::string(kResultNames[k]) + " could not be made" + (r.error.empty() ? "." : ": " + r.error)};
                m_kind = Boolean2Result(k);
                return {Step::State::Continue, prompt(), {}};
            }
    }
    return {Step::State::Continue, prompt(), "Click for the next result, or press Enter."};
}

Preview Boolean2ObjectsCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_choosing) return pv;
    pv.highlight = true;
    pv.quiet = {m_a, m_b};
    for (const auto& b : m_results[size_t(m_kind)]->breps)
        for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    return pv;
}

}  // namespace dn

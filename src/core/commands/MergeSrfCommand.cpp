// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MergeSrfCommand.h"

#include <algorithm>
#include <cctype>

#include "core/MergeSrf.h"

namespace dn {

namespace {
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
}  // namespace

Prompt MergeSrfCommand::prompt() const
{
    Prompt p;
    p.text = m_first ? "Select the edge of the second surface" : "Select the edge of the first surface to merge";
    p.pickEdges = true;
    p.options = {{"Smooth", m_smooth ? "Yes" : "No"}};
    return p;
}

Step MergeSrfCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step MergeSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        std::string t = in.text;
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (!t.empty() && std::string("smooth").rfind(t, 0) == 0) {
            m_smooth = !m_smooth;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Edge) return cont(prompt(), "Click an edge of a surface.");
    ObjectId object = in.object;
    int part = in.part;
    if (m_first && object == m_first) {
        // The two edges lie on each other, so the click may well find the first surface again: take the other surface's
        // edge lying there (the closest fit, if there are several).
        const ON_Brep* a = brepOf(ctx, m_first);
        double best = ctx.doc.absoluteTolerance();
        ObjectId found = 0;
        int foundEdge = -1;
        for (const Object& o : ctx.doc.objects()) {
            const auto* other = o.id != m_first && ctx.doc.isVisible(o) ? ON_Brep::Cast(o.geometry.get()) : nullptr;
            if (!other || !a) continue;
            for (int e = 0; e < other->m_E.Count(); ++e) {
                if (!mergeEdgeRefusal(*other, e).empty()) continue;
                const double gap = edgeGap(a->m_E[m_edge], other->m_E[e]);
                if (gap <= best) {
                    best = gap;
                    found = o.id;
                    foundEdge = e;
                }
            }
        }
        if (!found) return cont(prompt(), "Pick an edge of a different surface: no other surface has an edge lying on this one.");
        object = found;
        part = foundEdge;
    }
    const ON_Brep* b = brepOf(ctx, object);
    if (!b) return cont(prompt());
    const std::string why = mergeEdgeRefusal(*b, part);
    if (!why.empty()) return cont(prompt(), why);
    if (!m_first) {
        m_first = object;
        m_edge = part;
        return cont(prompt());
    }
    const ON_Brep* a = brepOf(ctx, m_first);
    if (!a) return {Step::State::Cancelled, {}, {}};
    const MergeResult r = mergeSurfaces(*a, m_edge, *b, part, m_smooth, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    const int layer = ctx.doc.find(m_first)->layer;
    const ObjectId second = object;
    const ObjectId made = ctx.doc.add(*r.brep, layer);
    ctx.doc.remove(m_first);
    ctx.doc.remove(second);
    ctx.doc.setSelection({made});
    ON_NurbsSurface n;
    std::string msg = "Merged into one surface";
    if (const auto* s = r.brep->m_F[0].SurfaceOf(); s && s->GetNurbForm(n))
        msg += ": " + std::to_string(n.CVCount(0)) + " x " + std::to_string(n.CVCount(1)) + " control points";
    msg += ". Maximum deviation " + lengthText(ctx.doc, r.deviation, 4) + ".";
    if (!r.note.empty()) msg += " " + r.note;
    return {Step::State::Done, {}, msg};
}

Preview MergeSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    const ON_Brep* a = m_first ? brepOf(ctx, m_first) : nullptr;
    if (!a || m_edge < 0 || m_edge >= a->m_E.Count()) return pv;
    pv.highlight = true;
    if (ON_Curve* c = a->m_E[m_edge].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    return pv;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "UnrollCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <vector>

#include "core/SurfacePanels.h"  // batch 34B: smallestRectangle (cut sizes)
#include "core/Unroll.h"

namespace dn {

namespace {

bool s_explode = false;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

}  // namespace

Prompt UnrollSrfCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    p.text = m_stage == Stage::Surfaces ? "Select surfaces and polysurfaces to unroll. Press Enter when done"
                                        : "Select curves on them to lay out too. Press Enter when done (none: Enter)";
    p.options = {{"Explode", m_explode ? "Yes" : "No"}};
    return p;
}

Step UnrollSrfCommand::start(CommandContext& ctx, const std::string&)
{
    m_explode = s_explode;
    // Chosen beforehand: the surfaces, and any curves among them to lay out with them.
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id)) {
            if (ON_Brep::Cast(o->geometry.get())) m_surfaces.push_back(id);
            else if (ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
        }
    if (!m_surfaces.empty()) return run(ctx);
    m_curves.clear();
    return cont(prompt());
}

Step UnrollSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        std::string t = in.text;
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (!t.empty() && std::string("explode").rfind(t, 0) == 0) {
            m_explode = !m_explode;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
    if (m_stage == Stage::Surfaces) {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Brep::Cast(o->geometry.get())) m_surfaces.push_back(id);
        if (m_surfaces.empty()) return {Step::State::Cancelled, {}, "No surfaces selected."};
        m_stage = Stage::Curves;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
    return run(ctx);
}

Step UnrollSrfCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Plane& cp = ctx.cplane;
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : m_curves)
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) curves.push_back(c);
    // Everything chosen, measured in the construction plane: the pieces go to its right, in a row.
    ON_BoundingBox all;
    for (ObjectId id : m_surfaces)
        if (const Object* o = ctx.doc.find(id)) {
            ON_3dPoint c[8];
            o->geometry->BoundingBox().GetCorners(c);
            for (const auto& p : c) {
                double x = 0, y = 0;
                cp.ClosestPointTo(p, &x, &y);
                all.Set(ON_3dPoint(x, y, 0), true);
            }
        }
    if (!all.IsValid()) return {Step::State::Cancelled, {}, "No surfaces selected."};
    const double gap = 0.1 * std::max(all.m_max.x - all.m_min.x, all.m_max.y - all.m_min.y);
    double x = all.m_max.x + gap;
    int faces = 0, pieces = 0, refused = 0, laidCurves = 0, skipped = 0;
    std::vector<std::pair<double, double>> cuts;  // batch 34B
    double before = 0, after = 0, stretch = 0;
    std::string why;
    std::vector<ObjectId> made;
    ON_Xform toPlane;
    toPlane.ChangeBasis(cp, ON_xy_plane);
    for (ObjectId id : m_surfaces) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        UnrollAllResult r = unrollBrep(*b, curves, m_explode, tol);
        refused += r.refused, faces += r.faces, before += r.areaBefore, after += r.areaAfter, stretch = std::max(stretch, r.stretch);
        if (!r.why.empty()) why = r.why;
        if (r.pieces.empty()) continue;
        // Batch 34B (docs/commands/ai_freeform.md): each flat piece's cut size, the smallest rectangle round its edges.
        for (const auto& p : r.pieces) {
            std::vector<ON_3dPoint> pts;
            for (int e = 0; e < p->m_E.Count(); ++e)
                if (const ON_Curve* c = p->m_E[e].EdgeCurveOf()) {
                    const ON_Interval d = c->Domain();
                    for (int k = 0; k <= 24; ++k) pts.push_back(c->PointAt(d.ParameterAt(k / 24.0)));
                }
            double w = 0, h = 0;
            smallestRectangle(pts, ON_Plane(pts.empty() ? ON_3dPoint::Origin : pts.front(), ON_3dVector::ZAxis), w, h);
            cuts.emplace_back(w, h);
        }
        // This object's pieces (and its curves) moved as one to the next place in the row.
        ON_BoundingBox bb;
        for (const auto& p : r.pieces) bb.Union(p->BoundingBox());
        const ON_Xform move = toPlane * ON_Xform::TranslationTransformation(x - bb.m_min.x, all.m_min.y - bb.m_min.y, 0);
        for (auto& p : r.pieces) {
            p->Transform(move);
            made.push_back(ctx.doc.add(*p, o->layer));
            ++pieces;
        }
        for (auto& c : r.curves) {
            c->Transform(move);
            made.push_back(ctx.doc.add(*c, o->layer));
            ++laidCurves;
        }
        if (curves.size()) skipped = r.curvesSkipped;  // the same curves are tried on every object: the last says
        x += (bb.m_max.x - bb.m_min.x) + gap;
    }
    if (!faces) return {Step::State::Cancelled, {}, why.empty() ? "Nothing could be unrolled." : why};
    s_explode = m_explode;
    ctx.doc.setSelection(made);
    char buf[320];
    const double change = before > 0 ? 100 * (after - before) / before : 0;
    std::snprintf(buf, sizeof buf, "%d %s unrolled in %d %s", faces, faces == 1 ? "face" : "faces", pieces, pieces == 1 ? "piece" : "pieces");
    std::string said = buf;
    if (!curves.empty()) said += "; " + std::to_string(laidCurves) + (laidCurves == 1 ? " curve" : " curves") + " laid flat";
    std::snprintf(buf, sizeof buf, ". Area %.6g -> %.6g (%.2f %%), edges stretched at most %.2g %%.", before, after, change, 100 * stretch);
    said += buf;
    if (!cuts.empty()) {
        // Batch 34B: the cut sizes, each piece's when there are few, else their range and how many differ.
        auto size = [&](double w, double h) { return lengthText(ctx.doc, w, 1) + " x " + lengthText(ctx.doc, h, 1); };
        said += " Cut sizes (the smallest rectangle round each piece): ";
        if (cuts.size() <= 12) {
            for (size_t i = 0; i < cuts.size(); ++i) said += (i ? ", " : "") + size(cuts[i].first, cuts[i].second);
        } else {
            auto least = cuts.front(), most = cuts.front();
            std::vector<std::pair<long long, long long>> kinds;
            const double q = std::max(10 * tol, 1e-9);
            for (const auto& c : cuts) {
                if (c.first * c.second < least.first * least.second) least = c;
                if (c.first * c.second > most.first * most.second) most = c;
                kinds.emplace_back(std::llround(c.first / q), std::llround(c.second / q));
            }
            std::sort(kinds.begin(), kinds.end());
            kinds.erase(std::unique(kinds.begin(), kinds.end()), kinds.end());
            said += "from " + size(least.first, least.second) + " to " + size(most.first, most.second) + ", " + std::to_string(kinds.size()) + " different";
        }
        said += ".";
    }
    if (refused) said += " " + std::to_string(refused) + (refused == 1 ? " face" : " faces") + " left out: " + why;
    if (skipped) said += " " + std::to_string(skipped) + (skipped == 1 ? " curve is" : " curves are") + " not on the surfaces: left out.";
    if (stretch > 0.01 || std::abs(change) > 1) said += " This is not a developable surface: unrolling it stretches it.";
    return {Step::State::Done, {}, said};
}

}  // namespace dn

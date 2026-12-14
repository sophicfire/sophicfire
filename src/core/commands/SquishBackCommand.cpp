// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SquishBackCommand.h"

#include <string>

#include "core/SquishBack.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool flatKind(const ON_Object* g) { return ON_Brep::Cast(g) || ON_Mesh::Cast(g); }
bool drawn(const ON_Object* g) { return ON_Curve::Cast(g) || ON_Point::Cast(g); }

const char* kNotSquished = "That is not a squished surface or mesh.";
const char* kChanged = "This surface was changed after it was squished: it can no longer be squished back.";

}  // namespace

Prompt SquishBackCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    p.text = m_stage == Stage::Flats ? "Select squished surfaces or meshes. Press Enter when done"
                                     : "Select curves and points on them to squish back. Press Enter when done";
    return p;
}

Step SquishBackCommand::start(CommandContext& ctx, const std::string&)
{
    // Chosen beforehand: the flat ones (those that carry their original) and the curves and points on them.
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id)) {
            const ON_Geometry* g = o->geometry.get();
            if (flatKind(g) && squishedState(*g) == SquishedState::Ok) m_flats.push_back(id);
            else if (drawn(g)) m_objects.push_back(id);
        }
    if (!m_flats.empty() && !m_objects.empty()) return run(ctx);
    if (!m_flats.empty()) {
        m_stage = Stage::Objects;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    m_objects.clear();
    return cont(prompt());
}

Step SquishBackCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
    if (m_stage == Stage::Flats) {
        bool none = false, changed = false;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && flatKind(o->geometry.get())) {
                switch (squishedState(*o->geometry)) {
                case SquishedState::Ok: m_flats.push_back(id); break;
                case SquishedState::Changed: changed = true; break;
                case SquishedState::None: none = true; break;
                }
            }
        if (m_flats.empty()) {
            if (changed) return {Step::State::Cancelled, {}, kChanged};
            return {Step::State::Cancelled, {}, none ? kNotSquished : "No squished surfaces selected."};
        }
        m_stage = Stage::Objects;
        ctx.doc.clearSelection();
        std::string said;
        if (changed) said = "Some of them were changed after they were squished: left out.";
        else if (none) said = "Some of them are not squished surfaces or meshes: left out.";
        return cont(prompt(), said);
    }
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && drawn(o->geometry.get())) m_objects.push_back(id);
    if (m_objects.empty()) return {Step::State::Cancelled, {}, "No curves or points selected."};
    return run(ctx);
}

Step SquishBackCommand::run(CommandContext& ctx)
{
    std::vector<const ON_Geometry*> flats;
    for (ObjectId id : m_flats)
        if (const Object* o = ctx.doc.find(id)) flats.push_back(o->geometry.get());
    std::vector<const ON_Curve*> curves;
    std::vector<ON_3dPoint> points;
    std::vector<int> curveLayer, pointLayer;
    for (ObjectId id : m_objects)
        if (const Object* o = ctx.doc.find(id)) {
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) curves.push_back(c), curveLayer.push_back(o->layer);
            else if (const auto* p = ON_Point::Cast(o->geometry.get())) points.push_back(p->point), pointLayer.push_back(o->layer);
        }
    SquishBackResult r = squishBack(flats, curves, points, ctx.doc.absoluteTolerance());
    std::vector<ObjectId> made;
    for (size_t k = 0; k < r.curves.size(); ++k) made.push_back(ctx.doc.add(*r.curves[k], curveLayer[r.curveFrom[k]]));
    for (size_t k = 0; k < r.points.size(); ++k) made.push_back(ctx.doc.add(ON_Point(r.points[k]), pointLayer[r.pointFrom[k]]));
    if (made.empty()) return {Step::State::Cancelled, {}, "None of them lie on the squished surfaces."};
    ctx.doc.setSelection(made);
    const int nc = int(r.curves.size()), np = int(r.points.size());
    std::string said = "Squished back ";
    if (nc) said += std::to_string(nc) + (nc == 1 ? " curve" : " curves");
    if (nc && np) said += " and ";
    if (np) said += std::to_string(np) + (np == 1 ? " point" : " points");
    said += ".";
    if (r.curvesCut)
        said += " " + std::to_string(r.curvesCut) + (r.curvesCut == 1 ? " curve was" : " curves were") +
                " cut where it leaves the flat surface or crosses a seam pressed into it.";
    const int skipped = r.curvesSkipped + r.pointsSkipped;
    if (skipped) said += " " + std::to_string(skipped) + (skipped == 1 ? " is" : " are") + " not on the squished surfaces: left out.";
    return {Step::State::Done, {}, said};
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DivideCreasesCommand.h"

#include <algorithm>
#include <cctype>
#include <string>

#include "core/DivideCreases.h"

namespace dn {

namespace {

bool s_atTangents = false;
constexpr double kAngleTol = ON_PI / 180.0;  // a fold of more than a degree

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

}  // namespace

Prompt DivideCreasesCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    p.text = "Select surfaces and polysurfaces to divide along creases. Press Enter when done";
    p.options = {{"SplitAtTangents", m_atTangents ? "Yes" : "No"}};
    return p;
}

Step DivideCreasesCommand::start(CommandContext& ctx, const std::string& args)
{
    m_atTangents = s_atTangents;
    if (lower(args).find("split at tangents") != std::string::npos) m_atTangents = m_once = true;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Brep::Cast(o->geometry.get())) return run(ctx);
    return cont(prompt());
}

Step DivideCreasesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (!t.empty() && std::string("splitattangents").rfind(t, 0) == 0) {
            m_atTangents = !m_atTangents;
            m_once = false;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
    return run(ctx);
}

Step DivideCreasesCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<ObjectId> objects;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Brep::Cast(o->geometry.get())) objects.push_back(id);
    int curves = 0;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) ++curves;
    const std::string notCurves = curves ? " Curves are left as they are: DivideAlongCreases divides surfaces." : "";
    if (objects.empty()) return {Step::State::Cancelled, {}, "No surfaces selected." + notCurves};
    int divided = 0, faces = 0, creases = 0, smooth = 0;
    std::string why;
    std::vector<ObjectId> changed;
    for (ObjectId id : objects) {
        const ON_Brep* b = ON_Brep::Cast(ctx.doc.find(id)->geometry.get());
        CreaseResult r = divideAlongCreases(*b, m_atTangents, kAngleTol, tol);
        smooth += r.smooth;
        if (!r.why.empty()) why = r.why;
        if (!r.brep) continue;
        faces += r.brep->m_F.Count(), creases += r.creases, ++divided;
        ctx.doc.replace(id, *r.brep);
        changed.push_back(id);
    }
    if (!m_once) s_atTangents = m_atTangents;
    const std::string left =
        smooth ? " " + std::to_string(smooth) + (smooth == 1 ? " smooth seam" : " smooth seams") +
                     " where the bending changes " + (smooth == 1 ? "was" : "were") + " left as " + (smooth == 1 ? "it is" : "they are") +
                     " (SplitAtTangents=Yes divides there too)."
               : std::string();
    if (!divided)
        return {Step::State::Cancelled, {},
                (why.empty() ? std::string("No creases found: no face folds inside itself (folds that are already edges between "
                                           "faces, as on a box or an extruded polyline, need no dividing; a Loft through "
                                           "polylines, or an imported surface, often has creases inside).")
                             : why) +
                    left + notCurves};
    ctx.doc.setSelection(changed);
    std::string said = "Divided " + std::to_string(divided) + (divided == 1 ? " object" : " objects") + " into " +
                       std::to_string(faces) + " faces along " + std::to_string(creases) + (creases == 1 ? " crease." : " creases.");
    return {Step::State::Done, {}, said + left + notCurves};
}

}  // namespace dn

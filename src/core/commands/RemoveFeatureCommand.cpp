// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RemoveFeatureCommand.h"

#include <algorithm>
#include <cctype>

#include "core/Document.h"
#include "core/OcctOnly.h"
#include "core/Picking.h"
#include "core/RemoveFeature.h"
#include "core/Tr.h"

namespace dn {

namespace {

bool s_chain = true;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

bool RemoveFeatureCommand::chain() { return s_chain; }
void RemoveFeatureCommand::setChain(bool on) { s_chain = on; }

Prompt RemoveFeatureCommand::prompt() const
{
    Prompt p;
    p.text = m_parts.empty() ? tr("Faces to remove (a fillet, a hole, a boss or a pocket; click, or drag a box)")
                             : tr("More faces of the same solid (a face again takes it out). Press Enter to remove them");
    p.pickFaces = true;
    p.options = {{"Chain", s_chain ? "Yes" : "No"}};
    return p;
}

Step RemoveFeatureCommand::start(CommandContext& ctx, const std::string& args)
{
    if (const std::string why = occtMissing(name()); !why.empty()) return {Step::State::Cancelled, {}, why};
    if (!featureRemovalAvailable())
        return {Step::State::Cancelled, {}, tr("%1 needs OCCT (Open CASCADE), which this build of Sophicfire does not have.", name())};
    const std::string a = lower(args);
    if (a.find("chain=no") != std::string::npos) s_chain = false;
    else if (a.find("chain=yes") != std::string::npos) s_chain = true;
    // Card 37B: faces picked before the command (select_parts, Ctrl+Shift click) are its first faces, each as if
    // clicked (with its fillet chain when Chain=Yes).
    const auto picked = ctx.doc.faceParts();
    if (!picked.empty()) {
        ctx.doc.clearSelection();
        Step last = cont(prompt());
        for (const auto& [id, f] : picked)
            if (std::find(m_parts.begin(), m_parts.end(), f) == m_parts.end() || ObjectId(id) != m_object) last = pickFace(ctx, id, f);
        return last;
    }
    return cont(prompt());
}

Step RemoveFeatureCommand::pickFace(CommandContext& ctx, ObjectId id, int face)
{
    const ON_Brep* b = brepOf(ctx, id);
    if (!b || face < 0 || face >= b->m_F.Count()) return cont(prompt(), tr("Click a face of a solid."));
    if (m_object && id != m_object && !m_parts.empty()) return cont(prompt(), tr("Pick from the same solid."));
    if (!b->IsSolid()) return cont(prompt(), tr("RemoveFeature works on closed solids only."));
    if (id != m_object) m_failed.clear();
    m_object = id;
    const std::vector<int> group = s_chain ? filletChain(*b, face, ctx.doc.absoluteTolerance()) : std::vector<int>{face};
    // A face again: it (and its chain) taken out.
    if (std::find(m_parts.begin(), m_parts.end(), face) != m_parts.end()) {
        for (int g : group) m_parts.erase(std::remove(m_parts.begin(), m_parts.end(), g), m_parts.end());
        if (m_parts.empty()) m_object = 0;
        return cont(prompt());
    }
    m_failed.clear();
    int added = 0;
    for (int g : group)
        if (std::find(m_parts.begin(), m_parts.end(), g) == m_parts.end()) m_parts.push_back(g), ++added;
    std::string msg;
    if (group.size() > 1) msg = tr("Tangent fillet chain: %1 faces (Chain=No picks one face).", int(group.size()));
    return cont(prompt(), msg);
}

Step RemoveFeatureCommand::apply(CommandContext& ctx)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    RemoveFeatureResult r = removeFeatures(*b, m_parts, ctx.doc.absoluteTolerance());
    if (!r.brep) {
        // The solid is left as it is; the faces that could not go are shown in red, and picking starts again.
        m_failed = r.failed;
        m_parts.clear();
        std::string msg = tr("Not removed: %1", tr(r.why.c_str()));
        if (!m_failed.empty()) msg += " " + tr("The faces that could not be removed are shown in red (%1).", int(m_failed.size()));
        return cont(prompt(), msg);
    }
    const size_t n = m_parts.size();
    const int before = b->m_F.Count();
    const int after = r.brep->m_F.Count();
    ctx.doc.replace(m_object, *r.brep);
    return {Step::State::Done, {},
            n == 1 ? tr("1 face removed; the solid is closed again (%1 faces before, %2 now).", before, after)
                   : tr("%1 faces removed; the solid is closed again (%2 faces before, %3 now).", int(n), before, after)};
}

Step RemoveFeatureCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (m_parts.empty()) return {Step::State::Cancelled, {}, {}};
        return apply(ctx);
    }
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (t == "chain" || t == "c") {
            s_chain = !s_chain;
            return cont(prompt());
        }
        if (t == "chain=yes" || t == "chain=y") {
            s_chain = true;
            return cont(prompt());
        }
        if (t == "chain=no" || t == "chain=n") {
            s_chain = false;
            return cont(prompt());
        }
        return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
    }
    if (in.kind == Input::Kind::Faces) {
        int added = 0;
        bool others = false, open = false;
        for (const auto& [id, part] : in.parts) {
            const ON_Brep* b = brepOf(ctx, id);
            if (!b) continue;
            if (!b->IsSolid()) {
                open = true;
                continue;
            }
            if (m_object && ObjectId(id) != m_object) {
                others = true;
                continue;
            }
            m_object = id;
            if (std::find(m_parts.begin(), m_parts.end(), part) == m_parts.end()) m_parts.push_back(part), ++added;
        }
        if (added) m_failed.clear();
        std::string msg;
        if (!added) msg = tr("The box took in no faces of a solid.");
        if (others) msg += std::string(msg.empty() ? "" : " ") + tr("Only faces of one solid are taken; the others were left.");
        if (open && !added) msg += " " + tr("RemoveFeature works on closed solids only.");
        return cont(prompt(), msg);
    }
    if (in.kind == Input::Kind::Face) return pickFace(ctx, in.object, in.part);
    return cont(prompt(), tr("Click a face of a solid."));
}

Preview RemoveFeatureCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    for (int f : m_parts)
        if (f >= 0 && f < b->m_F.Count())
            if (std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false)); one)
                for (auto& piece : wireframe(*one)) pv.shapes.push_back(std::move(piece));
    if (!m_failed.empty()) {
        PreviewMarks red;
        red.color = ON_Color(214, 69, 69);
        for (int f : m_failed) {
            if (f < 0 || f >= b->m_F.Count()) continue;
            const ON_BrepFace& face = b->m_F[f];
            for (int li = 0; li < face.LoopCount(); ++li) {
                const ON_BrepLoop* loop = face.Loop(li);
                for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                    const ON_BrepTrim* t = loop->Trim(ti);
                    if (t && t->Edge()) red.curves.push_back(std::shared_ptr<const ON_Curve>(t->Edge()->DuplicateCurve()));
                }
            }
        }
        pv.marks.push_back(std::move(red));
    }
    return pv;
}

}  // namespace dn

DN_COMMAND("RemoveFeature", dn::RemoveFeatureCommand())

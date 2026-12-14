// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OffsetSrfCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/OffsetSrf.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SolidOrientation.h"

namespace dn {

namespace {

double s_distance = 1;  // kept while the program runs
bool s_solid = false;   // docs/commands/offset_srf.md, item 4

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

Prompt OffsetSrfCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select surfaces to offset. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    char buf[96];
    std::snprintf(buf, sizeof buf, "Offset distance <%g>", s_distance);
    p.text = buf;
    p.options = {{"FlipAll", {}},
                 {"Solid", s_solid ? "Yes" : "No"},
                 {"BothSides", m_bothSides ? "Yes" : "No"},
                 {"DeleteInput", m_deleteInput ? "Yes" : "No"}};
    return p;
}

Step OffsetSrfCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return take(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step OffsetSrfCommand::take(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_surfaces.clear();
    // Card 58H: polysurfaces too (offset face by face, creases that open filled with strips).
    for (ObjectId id : ids)
        if (const ON_Brep* b = brepOf(ctx.doc, id); b && b->m_F.Count() >= 1) m_surfaces.push_back(id);
    if (m_surfaces.empty()) return {Step::State::Cancelled, {}, "No surfaces selected."};
    m_stage = Stage::Distance;
    return cont(prompt());
}

std::vector<std::unique_ptr<ON_Brep>> OffsetSrfCommand::results(const ON_Brep& b, double distance, double tol, std::string& why) const
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double d = m_flip ? -distance : distance;
    if (s_solid) {
        const double d1 = m_bothSides ? -std::abs(d) : std::min(0.0, d), d2 = m_bothSides ? std::abs(d) : std::max(0.0, d);
        if (auto r = offsetSolid(b, d1, d2, tol, why)) out.push_back(std::move(r));
        return out;
    }
    for (double k : m_bothSides ? std::vector<double>{d, -d} : std::vector<double>{d})
        if (auto r = offsetFace(b, k, tol, why)) out.push_back(std::move(r));
        else return {};
    return out;
}

Step OffsetSrfCommand::make(CommandContext& ctx, double distance)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (std::abs(distance) <= tol) return cont(prompt(), "The distance must not be zero.");
    s_distance = distance;
    std::vector<ObjectId> made;
    std::string why;
    std::vector<ObjectId> done;
    std::string fitNote, gapNote;
    std::vector<SolidOrientation> oriented;  // card 35L-B
    for (ObjectId id : m_surfaces) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = brepOf(ctx.doc, id);
        if (!b) continue;
        std::string w;
        auto rs = results(*b, distance, tol, w);
        if (rs.empty()) {
            if (why.empty()) why = w;
            continue;
        }
        if (const std::string note = lastOffsetFitNote(); !note.empty() && fitNote.empty()) fitNote = note;
        if (!w.empty() && gapNote.empty()) gapNote = w;  // a polysurface's offset made, with gaps left (card 58H)
        const int layer = o->layer;
        const ON_Plane frame = o->frame;
        for (auto& r : rs) {
            oriented.push_back(orientSolidOutward(*r));
            if (ObjectId nid = ctx.doc.add(*r, layer, &frame)) made.push_back(nid);
        }
        done.push_back(id);
    }
    // Card 34D (docs/commands/ai_freeform.md, gap 6): nothing made ends the command (it used to wait for another
    // distance, holding the command line), saying why.
    if (made.empty()) return {Step::State::Cancelled, {}, "Nothing could be offset. " + why + " Nothing was changed."};
    if (m_deleteInput)
        for (ObjectId id : done) ctx.doc.remove(id);
    ctx.doc.setSelection(made);
    std::string msg = std::to_string(made.size()) + (s_solid ? (made.size() == 1 ? " solid made." : " solids made.")
                                                             : (made.size() == 1 ? " surface made." : " surfaces made."));
    msg += orientationNote(oriented);
    if (done.size() < m_surfaces.size() && !why.empty()) msg += " " + why;
    if (!fitNote.empty()) msg += " Note: " + fitNote + ".";
    if (!gapNote.empty()) msg += " " + gapNote;
    return {Step::State::Done, {}, msg};
}

Step OffsetSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) return take(ctx, ctx.doc.selected());
        return cont(prompt(), "Select surfaces in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) return make(ctx, s_distance);
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "flipall")) m_flip = !m_flip;
        else if (isOption(in.text, "solid")) s_solid = !s_solid;
        else if (isOption(in.text, "bothsides")) m_bothSides = !m_bothSides;
        else if (isOption(in.text, "deleteinput")) m_deleteInput = !m_deleteInput;
        else if (auto n = parseNumber(in.text)) return make(ctx, *n);
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    return cont(prompt(), "Type the distance, or press Enter for the one shown.");
}

Preview OffsetSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Distance) return pv;
    // Which way each surface goes: an arrow on it; and the result at the distance shown.
    const double tol = ctx.doc.absoluteTolerance();
    std::string key = std::to_string(s_distance) + (m_flip ? "F" : "") + (s_solid ? "S" : "") + (m_bothSides ? "B" : "");
    for (ObjectId id : m_surfaces) key += "," + std::to_string(id);
    if (key != m_previewKey) {
        m_previewKey = key;
        m_previewShapes.clear();
        for (ObjectId id : m_surfaces)
            if (const ON_Brep* b = brepOf(ctx.doc, id)) {
                std::string why;
                for (const auto& r : results(*b, s_distance, tol, why))
                    for (auto& piece : wireframe(*r)) m_previewShapes.push_back(std::move(piece));
            }
    }
    pv.shapes = m_previewShapes;
    for (ObjectId id : m_surfaces)
        if (const ON_Brep* b = brepOf(ctx.doc, id)) {
            const ON_BrepFace& f = b->m_F[0];
            const double u = f.Domain(0).Mid(), v = f.Domain(1).Mid();
            ON_3dVector n = f.NormalAt(u, v);
            if (f.m_bRev) n = -n;
            if (m_flip) n = -n;
            pv.arrows.push_back({f.PointAt(u, v), n, 1});
        }
    return pv;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "UntrimCommands.h"

#include <algorithm>
#include <cctype>

#include "core/Untrim.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool& keepTrims()
{
    static bool k = false;  // kept while the program runs
    return k;
}

// The result put into the document: the object replaced, faces that came out added beside it, kept trims added.
void apply(CommandContext& ctx, ObjectId id, UntrimResult& r, bool keep)
{
    const Object* o = ctx.doc.find(id);
    const int layer = o ? o->layer : ctx.doc.currentLayer();
    ctx.doc.replace(id, *r.brep);
    for (const auto& s : r.separated) ctx.doc.add(*s, layer);
    if (keep)
        for (const auto& c : r.trims) ctx.doc.add(*c, layer);
}

}  // namespace

UntrimCommand::UntrimCommand(Kind kind) : m_kind(kind) {}

const char* UntrimCommand::name() const
{
    switch (m_kind) {
    case Kind::Untrim: return "Untrim";
    case Kind::Holes: return "UntrimHoles";
    case Kind::AllHoles: return "UntrimAllHoles";
    case Kind::Border: return "UntrimBorder";
    case Kind::All: return "UntrimAll";
    }
    return "";
}

Prompt UntrimCommand::prompt() const
{
    Prompt p;
    switch (m_kind) {
    case Kind::Untrim:
        p.text = m_done ? "Next trim edge. Press Enter when done" : "Trim edge to take off";
        p.pickEdges = true;
        p.options = {{"KeepTrimObjects", m_keep ? "Yes" : "No"}};
        break;
    case Kind::Holes:
        p.text = m_done ? "Next hole's edge. Press Enter when done" : "Edge of the hole to fill";
        p.pickEdges = true;
        p.options = {{"KeepTrimObjects", m_keep ? "Yes" : "No"}};
        break;
    case Kind::AllHoles:
        p.text = "Select surfaces or polysurfaces to fill all holes of. Press Enter when done";
        p.selectObjects = true;
        break;
    case Kind::Border:
    case Kind::All:
        p.text = m_done ? "Next surface. Press Enter when done" : "Surface to untrim";
        p.pickFaces = true;
        // Batch 19 (docs/commands/solid_split_transform.md): Detach Border and Detach All keep the trim curves.
        p.options = {{"KeepTrimObjects", m_keep ? "Yes" : "No"}};
        break;
    }
    return p;
}

Step UntrimCommand::start(CommandContext& ctx, const std::string& args)
{
    // Detach Trim / Border / Holes / All (batch 19) come with KeepTrimObjects; that is not remembered for a plain Untrim.
    m_detach = lower(args).find("keeptrimobjects") != std::string::npos;
    m_keep = keepTrims() || m_detach;
    if (m_kind == Kind::AllHoles && !ctx.doc.selected().empty()) return allHoles(ctx);
    return cont(prompt());
}

Step UntrimCommand::allHoles(CommandContext& ctx)
{
    int filled = 0, objects = 0;
    std::string why;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        UntrimResult r = untrimAllHoles(*b, ctx.doc.absoluteTolerance());
        if (!r.brep) {
            if (why.empty()) why = r.why;
            continue;
        }
        filled += r.filled;
        ++objects;
        apply(ctx, id, r, false);
    }
    if (!filled) return {Step::State::Cancelled, {}, why.empty() ? "No holes found." : why};
    std::string msg = std::to_string(filled) + (filled == 1 ? " hole filled." : " holes filled.");
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Step UntrimCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_kind == Kind::AllHoles) {
        if (in.kind == Input::Kind::Enter) return allHoles(ctx);
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) {
        if (!m_done) return {Step::State::Cancelled, {}, {}};
        if (!m_detach) keepTrims() = m_keep;
        return {Step::State::Done, {}, std::to_string(m_done) + (m_done == 1 ? " trim taken off." : " trims taken off.")};
    }
    if (in.kind == Input::Kind::Text) {
        if (lower(in.text) == "keeptrimobjects") {  // every kind but AllHoles (returned above)
            m_keep = !m_keep;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    const double tol = ctx.doc.absoluteTolerance();
    const Object* o = ctx.doc.find(in.object);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    UntrimResult r;
    if ((m_kind == Kind::Untrim || m_kind == Kind::Holes) && in.kind == Input::Kind::Edge && b) {
        r = untrimAtEdge(*b, in.part, m_kind == Kind::Holes, tol);
    } else if ((m_kind == Kind::Border || m_kind == Kind::All) && in.kind == Input::Kind::Face && b) {
        r = untrimFace(*b, in.part, m_kind == Kind::Border, tol);
    } else {
        return cont(prompt(), m_kind == Kind::Border || m_kind == Kind::All ? "Click a surface." : "Click an edge of a surface.");
    }
    if (!r.brep) return cont(prompt(), r.why);
    apply(ctx, in.object, r, m_keep);
    ++m_done;
    return cont(prompt(), r.separated.empty() ? std::string() : r.why);
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EdgeTrimRepairCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

const ON_Color kNaked(230, 0, 140);

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// The typed word starts the option's name ("n" for Next).
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

Prompt edgePrompt(const char* text)
{
    Prompt p;
    p.text = text;
    p.pickEdges = true;
    return p;
}

// ---- ZoomNaked's list, kept between runs (the toolbar's Next / Previous go on from it).
struct NakedList {
    std::vector<std::shared_ptr<const ON_Curve>> edges;
    int current = -1;
};
NakedList& naked()
{
    static NakedList l;
    return l;
}

// A box round it with room to see it in: half its size again each way (at least a little, for a tiny edge).
ON_BoundingBox roomy(ON_BoundingBox box)
{
    const double pad = std::max(0.5 * box.Diagonal().Length(), 1e-3);
    box.m_min -= ON_3dVector(pad, pad, pad);
    box.m_max += ON_3dVector(pad, pad, pad);
    return box;
}

// RemoveAllNakedMicroEdges' and RefitTrim's tolerances, kept while the program runs (0: from the document).
double& rememberedLength()
{
    static double v = 0;
    return v;
}
double& rememberedRefitTol()
{
    static double v = 0;
    return v;
}
bool& rememberedDelete()
{
    static bool v = true;
    return v;
}

}  // namespace

// ---------------------------------------------------------------- ZoomNaked

Prompt ZoomNakedCommand::prompt() const
{
    Prompt p;
    if (!m_marked) {
        p.text = "Select surfaces or polysurfaces to find naked edges on. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSurfaces | SelectPolysurfaces;
        return p;
    }
    p.text = "Press Enter for the next naked edge, Esc to stop";
    p.options = {{"Next", ""}, {"Previous", ""}, {"All", ""}, {"Current", ""}};
    return p;
}

Step ZoomNakedCommand::mark(CommandContext& ctx)
{
    NakedList& l = naked();
    l = {};
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Brep* b = brepOf(ctx, id))
            for (int ei = 0; ei < b->m_E.Count(); ++ei)
                if (b->m_E[ei].m_ti.Count() == 1)
                    if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) l.edges.emplace_back(c);
    if (l.edges.empty()) return done("No naked edges: the objects are closed.");
    m_marked = true;
    Step s = go(ctx, "next");
    // Card 39M2d: an AI client or a script cannot step through the edges at the prompt (only Esc would end it): it
    // ends at the first edge, and ZoomNaked Next / Previous / All / Current steps through the list kept.
    if (!ctx.windows() && s.state == Step::State::Continue) {
        s.state = Step::State::Done;
        s.message += " ZoomNaked Next, Previous, Current or All shows the others.";
    }
    return s;
}

Step ZoomNakedCommand::go(CommandContext& ctx, const std::string& what)
{
    NakedList& l = naked();
    const int n = int(l.edges.size());
    if (!n) return done("No naked edges marked: run ZoomNaked on objects first.");
    if (what == "all") {
        ON_BoundingBox all;
        for (const auto& c : l.edges) all.Union(c->BoundingBox());
        if (ctx.zoomTo) ctx.zoomTo(roomy(all));
        return cont(prompt(), "All " + count(size_t(n), "naked edge.", "naked edges."));
    }
    if (what == "next") l.current = l.current < 0 ? 0 : (l.current + 1) % n;
    else if (what == "previous") l.current = l.current < 0 ? n - 1 : (l.current - 1 + n) % n;
    else l.current = std::clamp(l.current, 0, n - 1);
    const ON_Curve& c = *l.edges[size_t(l.current)];
    if (ctx.zoomTo) ctx.zoomTo(roomy(c.BoundingBox()));
    return cont(prompt(), "Naked edge " + std::to_string(l.current + 1) + " of " + std::to_string(n) + ", " +
                              lengthText(ctx.doc, arcLength(c, c.Domain().Min(), c.Domain().Max())) + " long.");
}

Step ZoomNakedCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    // The toolbar's buttons: one step along the list kept from last time, then done.
    for (const char* w : {"next", "previous", "current", "all"})
        if (a == w) {
            if (naked().edges.empty()) break;
            m_marked = true;
            Step s = go(ctx, w);
            s.state = Step::State::Done;
            return s;
        }
    for (ObjectId id : ctx.doc.selected())
        if (brepOf(ctx, id)) return mark(ctx);
    return cont(prompt());
}

Step ZoomNakedCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return m_marked ? done({}) : cancelled();
    if (!m_marked) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
        if (ctx.doc.selected().empty()) return cancelled();
        return mark(ctx);
    }
    if (in.kind == Input::Kind::Enter) return go(ctx, "next");
    if (in.kind == Input::Kind::Text)
        for (const char* w : {"Next", "Previous", "All", "Current"})
            if (isOption(in.text, w)) return go(ctx, lower(w));
    return cont(prompt(), "Enter or N for the next naked edge, P for the one before.");
}

Preview ZoomNakedCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    const NakedList& l = naked();
    if (!m_marked || l.edges.empty()) return pv;
    PreviewMarks rest{{}, {}, ON_Color(240, 150, 200), 2.0f};
    PreviewMarks now{{}, {}, kNaked, 4.5f};
    for (int i = 0; i < int(l.edges.size()); ++i) {
        if (i == l.current) {
            now.curves.push_back(l.edges[size_t(i)]);
            now.dots = {l.edges[size_t(i)]->PointAtStart(), l.edges[size_t(i)]->PointAtEnd()};
        } else rest.curves.push_back(l.edges[size_t(i)]);
    }
    pv.marks.push_back(std::move(rest));
    pv.marks.push_back(std::move(now));
    return pv;
}

// ---------------------------------------------------------------- ShowEdgesOff

Step ShowEdgesOffCommand::start(CommandContext& ctx, const std::string&)
{
    const std::vector<ObjectId> on = ctx.doc.objectsWithShowEdges();
    for (ObjectId id : on) ctx.doc.setShowEdges(id, -1);
    return done(on.empty() ? "No edges were shown." : "Edges no longer shown on " + count(on.size(), "object.", "objects."));
}

// ---------------------------------------------------------------- RemoveAllNakedMicroEdges

Prompt RemoveMicroEdgesCommand::prompt() const
{
    Prompt p;
    if (m_asking) {
        p.text = "Remove naked edges shorter than <" + number(m_length) + ">";
        return p;
    }
    p.text = "Select surfaces or polysurfaces. Press Enter when done";
    p.selectObjects = true;
    p.selectKinds = SelectSurfaces | SelectPolysurfaces;
    p.options = {{"Tolerance", number(m_length)}};
    return p;
}

Step RemoveMicroEdgesCommand::start(CommandContext& ctx, const std::string&)
{
    m_length = rememberedLength() > 0 ? rememberedLength() : 10 * ctx.doc.absoluteTolerance();
    for (ObjectId id : ctx.doc.selected())
        if (brepOf(ctx, id)) return run(ctx);
    return cont(prompt());
}

Step RemoveMicroEdgesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_asking) {
            m_asking = false;
            return cont(prompt());
        }
        return cancelled();
    }
    if (m_asking) {
        if (in.kind == Input::Kind::Enter) {
            m_asking = false;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > 0)) return cont(prompt(), "The length is a number greater than 0.");
        m_length = *v;
        rememberedLength() = std::abs(m_length - 10 * ctx.doc.absoluteTolerance()) < 1e-12 ? 0 : m_length;
        m_asking = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "Tolerance")) {
            m_asking = true;
            return cont(prompt());
        }
        if (const auto v = parseNumber(in.text); v && *v > 0) {
            m_length = *v;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
    if (ctx.doc.selected().empty()) return cancelled();
    return run(ctx);
}

Step RemoveMicroEdgesCommand::run(CommandContext& ctx)
{
    std::vector<ObjectId> ids;
    std::vector<const ON_Brep*> breps;
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Brep* b = brepOf(ctx, id)) ids.push_back(id), breps.push_back(b);
    if (ids.empty()) return cont(prompt(), "Select surfaces or polysurfaces.");
    MicroEdgesResult r = removeNakedMicroEdges(breps, m_length, ctx.doc.absoluteTolerance());
    const std::string shorter = " shorter than " + number(m_length);
    if (!r.removed && !r.kept) return done("No naked edges" + shorter + ".");
    size_t changed = 0;
    std::vector<ObjectId> keep;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (r.absorbedInto[i] >= 0) continue;
        if (r.out[i] && ctx.doc.replace(ids[i], *r.out[i])) ++changed;
        keep.push_back(ids[i]);
    }
    for (size_t i = 0; i < ids.size(); ++i)
        if (r.absorbedInto[i] >= 0) ctx.doc.remove(ids[i]);
    ctx.doc.setSelection(keep);
    std::string msg;
    if (r.removed) msg = "Removed " + count(size_t(r.removed), "naked micro edge", "naked micro edges") + shorter + ".";
    if (r.joined) msg += " " + count(size_t(r.joined), "edge", "edges") + " joined after it.";
    if (r.kept)
        msg += (msg.empty() ? "" : " ") + count(size_t(r.kept), "short naked edge", "short naked edges") +
               " left: no naked edge meets " + (r.kept == 1 ? "it." : "them.");
    if (!changed) return {Step::State::Cancelled, {}, msg};
    return done(msg);
}

// ---------------------------------------------------------------- RefitTrim

Prompt RefitTrimCommand::prompt() const
{
    if (m_asking) {
        Prompt p;
        p.text = "Tolerance <" + number(m_tol) + ">";
        return p;
    }
    Prompt p = edgePrompt("Edge of a trimmed face to refit");
    p.options = {{"Tolerance", number(m_tol)}, {"DeleteInput", m_delete ? "Yes" : "No"}};
    return p;
}

Step RefitTrimCommand::start(CommandContext& ctx, const std::string&)
{
    m_tol = rememberedRefitTol() > 0 ? rememberedRefitTol() : ctx.doc.absoluteTolerance();
    m_delete = rememberedDelete();
    return cont(prompt());
}

Step RefitTrimCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_asking) {
            m_asking = false;
            return cont(prompt());
        }
        return cancelled();
    }
    if (m_asking) {
        if (in.kind == Input::Kind::Enter) {
            m_asking = false;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > 0)) return cont(prompt(), "The tolerance is a number greater than 0.");
        m_tol = *v;
        rememberedRefitTol() = std::abs(m_tol - ctx.doc.absoluteTolerance()) < 1e-15 ? 0 : m_tol;
        m_asking = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return cancelled();
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "Tolerance")) {
            m_asking = true;
            return cont(prompt());
        }
        if (isOption(in.text, "DeleteInput")) {
            m_delete = !m_delete;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    const ON_Brep* b = in.kind == Input::Kind::Edge ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(prompt(), "Click an edge.");
    std::string why;
    EdgeRefit r = refitTrim(*b, in.part, m_tol, why);
    if (!r.brep) return cont(prompt(), why.empty() ? "The trim could not be refitted." : why);
    const Object* o = ctx.doc.find(in.object);
    char buf[96];
    auto shown = [](double v) { return v < 1e-9 ? 0.0 : v; };
    std::snprintf(buf, sizeof buf, "Trim refitted: the edge was %.3g from its face, now %.3g.", shown(r.before), shown(r.after));
    rememberedDelete() = m_delete;
    if (m_delete) {
        if (!ctx.doc.replace(in.object, *r.brep)) return cont(prompt(), "The trim could not be refitted.");
        return done(buf);
    }
    const int layer = o ? o->layer : -1;
    const ON_Plane frame = o ? o->frame : ON_xy_plane;
    const ObjectId nid = ctx.doc.add(*r.brep, layer, &frame);
    if (!nid) return cont(prompt(), "The trim could not be refitted.");
    ctx.doc.setSelection({nid});
    return done(std::string(buf) + " The original is kept.");
}

// ---------------------------------------------------------------- ReplaceEdge

Prompt ReplaceEdgeCommand::prompt() const
{
    if (m_edge < 0) return edgePrompt("Edge to replace");
    Prompt p;
    p.text = "Curve to replace the edge with";
    p.pickCurve = true;
    return p;
}

Step ReplaceEdgeCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step ReplaceEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    if (m_edge < 0) {
        const ON_Brep* b = in.kind == Input::Kind::Edge ? brepOf(ctx, in.object) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(prompt(), "Click an edge.");
        m_object = in.object;
        m_edge = in.part;
        return cont(prompt());
    }
    const Object* co = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
    const ON_Curve* c = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
    if (!c) return cont(prompt(), "Click a curve.");
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return cancelled();
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    EdgeRefit r = replaceEdge(*b, m_edge, *c, tol, 10 * tol, why);
    if (!r.brep) return cont(prompt(), why.empty() ? "The edge could not be replaced." : why);
    if (!ctx.doc.replace(m_object, *r.brep)) return cont(prompt(), "The edge could not be replaced.");
    return done("The edge is replaced.");
}

Preview ReplaceEdgeCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b || m_edge < 0 || m_edge >= b->m_E.Count()) return pv;
    pv.highlight = true;
    pv.curves.emplace_back(b->m_E[m_edge].DuplicateCurve());
    return pv;
}

// ---------------------------------------------------------------- EdgeTools

Step EdgeToolsCommand::start(CommandContext& ctx, const std::string&)
{
    if (ctx.viewAction && ctx.viewAction("flyout:tb.edge_tools", 0)) return done({});
    return done("Edge tools: ShowEdges, ShowEdgesOff, SplitEdge, MergeEdge, JoinEdge, RebuildEdges, RefitTrim, ReplaceEdge, "
                "ZoomNaked, RemoveAllNakedMicroEdges.");
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ShowEdgesCommand.h"

#include <sstream>

#include <algorithm>
#include <cctype>
#include <map>

#include "core/Document.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Kept while the program runs (docs/commands/show_edges.md, item 2); saved when the command finishes.
int& rememberedKind()
{
    static int k = 0;
    return k;
}
// Keep=Yes: the edges stay shown after Enter, until ShowEdgesOff (docs/commands/edge_trim_repair.md).
bool& rememberedKeep()
{
    static bool k = false;
    return k;
}

const ON_Color kNaked(230, 0, 140), kNonManifold(240, 130, 0), kOther(31, 111, 235);

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

Prompt ShowEdgesCommand::prompt() const
{
    Prompt p;
    static const char* const names[] = {"Naked", "NonManifold", "All"};
    if (!m_report) {
        p.text = "Select surfaces, polysurfaces or meshes. Press Enter when done";
        p.selectObjects = true;
        p.options = {{"EdgeType", names[int(m_kind)]}, {"Keep", m_keep ? "Yes" : "No"}};
        return p;
    }
    p.text = "Press Enter when done";
    p.options = {{"EdgeType", names[int(m_kind)]}, {"Zoom", ""}, {"Keep", m_keep ? "Yes" : "No"}};
    return p;
}

bool ShowEdgesCommand::option(const std::string& word)
{
    const std::string w = lower(word);
    const auto eq = w.find('=');
    if (eq == std::string::npos) return false;
    const std::string name = w.substr(0, eq), value = w.substr(eq + 1);
    if (name == "keep") {
        if (value == "yes" || value == "y") m_keep = true;
        else if (value == "no" || value == "n") m_keep = false;
        else return false;
        return true;
    }
    if (name == "edgetype") {
        static const char* const names[] = {"naked", "nonmanifold", "all"};
        for (int k = 0; k < 3; ++k)
            if (std::string(names[k]).rfind(value, 0) == 0 && !value.empty()) {
                m_kind = Kind(k);
                return true;
            }
    }
    return false;
}

Step ShowEdgesCommand::start(CommandContext& ctx, const std::string& args)
{
    m_kind = Kind(rememberedKind());
    m_keep = rememberedKeep();
    // Options typed with it ("ShowEdges Keep=Yes EdgeType=All"; found while testing, 2026-11-16: they were ignored).
    std::istringstream words(args);
    for (std::string w; words >> w;) {
        if (!option(w)) return {Step::State::Cancelled, {}, "Unknown option: \"" + w + "\""};
    }
    if (!ctx.doc.selected().empty()) return show(ctx);
    return {Step::State::Continue, prompt(), {}};
}

std::string ShowEdgesCommand::summary(const Document& doc) const
{
    const EdgeReport& r = *m_report;
    const std::string on = " on " + count(size_t(m_objects), "object", "objects") + ".";
    switch (m_kind) {
    case Kind::Naked:
        if (r.naked.empty()) return "No naked edges: the objects are closed.";
        return count(r.naked.size(), "naked edge", "naked edges") + " (total length " + lengthText(doc, r.nakedLength) + ") in " +
               count(r.nakedGroups.size(), "opening", "openings") + on;
    case Kind::NonManifold:
        if (r.nonManifold.empty()) return "No non-manifold edges.";
        return count(r.nonManifold.size(), "non-manifold edge", "non-manifold edges") + on;
    case Kind::All: {
        const size_t all = r.naked.size() + r.nonManifold.size() + r.other.size();
        return count(all, "edge", "edges") + ", " + std::to_string(r.naked.size()) + " naked, " + std::to_string(r.nonManifold.size()) +
               " non-manifold" + on;
    }
    }
    return {};
}

Step ShowEdgesCommand::show(CommandContext& ctx)
{
    std::vector<const ON_Geometry*> geo;
    m_ids.clear();
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id))
            if (ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get())) geo.push_back(o->geometry.get()), m_ids.push_back(id);
    if (geo.empty()) return {Step::State::Continue, prompt(), "Select surfaces, polysurfaces or meshes."};
    m_objects = int(geo.size());
    m_report = findEdges(geo, ctx.doc.absoluteTolerance());
    m_zoom = -1;
    return {Step::State::Continue, prompt(), summary(ctx.doc)};
}

Step ShowEdgesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (!m_report) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : show(ctx);
        rememberedKind() = int(m_kind);
        rememberedKeep() = m_keep;
        if (!m_keep) return {Step::State::Done, {}, {}};
        for (ObjectId id : m_ids) ctx.doc.setShowEdges(id, int(m_kind));
        return {Step::State::Done, {}, "The edges stay shown (ShowEdgesOff turns them off)."};
    }
    if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
    const std::string w = lower(in.text);
    if (w.rfind("keep=", 0) == 0 || w.rfind("edgetype=", 0) == 0) {
        if (!option(w)) return {Step::State::Continue, prompt(), "Keep=Yes|No, EdgeType=Naked|NonManifold|All."};
        m_zoom = -1;
        return {Step::State::Continue, prompt(), m_report ? summary(ctx.doc) : std::string()};
    }
    if (w == "keep") {
        m_keep = !m_keep;
        return {Step::State::Continue, prompt(), m_report ? summary(ctx.doc) : std::string()};
    }
    if (w == "edgetype") {
        m_kind = Kind((int(m_kind) + 1) % 3);
        m_zoom = -1;
        return {Step::State::Continue, prompt(), m_report ? summary(ctx.doc) : std::string()};
    }
    for (int k = 0; k < 3; ++k) {
        static const char* const names[] = {"naked", "nonmanifold", "all"};
        if (w == names[k]) {
            m_kind = Kind(k);
            m_zoom = -1;
            return {Step::State::Continue, prompt(), m_report ? summary(ctx.doc) : std::string()};
        }
    }
    if (w == "zoom" && m_report) {
        const auto& groups = m_kind == Kind::NonManifold ? m_report->nonManifoldGroups : m_report->nakedGroups;
        if (groups.empty()) return {Step::State::Continue, prompt(), "Nothing to zoom to."};
        m_zoom = (m_zoom + 1) % int(groups.size());
        const EdgeGroup& g = groups[size_t(m_zoom)];
        // Some room round it: at least a tenth of the whole, so a tiny gap is seen where it lies.
        ON_BoundingBox box = g.box;
        const double pad = std::max(0.5 * box.Diagonal().Length(), 1e-3);
        box.m_min -= ON_3dVector(pad, pad, pad);
        box.m_max += ON_3dVector(pad, pad, pad);
        if (ctx.zoomTo) ctx.zoomTo(box);
        return {Step::State::Continue, prompt(),
                "Opening " + std::to_string(m_zoom + 1) + " of " + std::to_string(groups.size()) + ": " +
                    count(g.curves.size(), "edge", "edges") + ", " + lengthText(ctx.doc, g.length) + " long."};
    }
    return {Step::State::Continue, prompt(), m_report ? std::string("Press Enter when done.") : "Select objects, then press Enter."};
}

Preview ShowEdgesCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_report) return pv;
    const EdgeReport& r = *m_report;
    if (m_kind == Kind::All) pv.marks.push_back({r.other, {}, kOther});
    if (m_kind != Kind::NonManifold) pv.marks.push_back({r.naked, r.nakedEnds, kNaked});
    if (m_kind != Kind::Naked) pv.marks.push_back({r.nonManifold, {}, kNonManifold});
    return pv;
}

std::vector<PreviewMarks> keptEdgeMarks(const Document& doc)
{
    struct Cached {
        std::shared_ptr<const ON_Geometry> geometry;  // held, so its address is never another's
        int kind = -1;
        EdgeReport report;
    };
    static std::map<ObjectId, Cached> cache;
    std::vector<PreviewMarks> out;
    const std::vector<ObjectId> ids = doc.objectsWithShowEdges();
    if (ids.empty()) {
        cache.clear();
        return out;
    }
    PreviewMarks naked{{}, {}, kNaked}, nonManifold{{}, {}, kNonManifold}, other{{}, {}, kOther, 1.6f};
    std::map<ObjectId, Cached> now;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !doc.isVisible(*o)) continue;
        const int kind = doc.showEdgesKind(id);
        auto it = cache.find(id);
        Cached c;
        if (it != cache.end() && it->second.geometry == o->geometry && it->second.kind == kind) c = std::move(it->second);
        else c = {o->geometry, kind, findEdges({o->geometry.get()}, doc.absoluteTolerance())};
        if (kind == 2) other.curves.insert(other.curves.end(), c.report.other.begin(), c.report.other.end());
        if (kind != 1) {
            naked.curves.insert(naked.curves.end(), c.report.naked.begin(), c.report.naked.end());
            naked.dots.insert(naked.dots.end(), c.report.nakedEnds.begin(), c.report.nakedEnds.end());
        }
        if (kind != 0) nonManifold.curves.insert(nonManifold.curves.end(), c.report.nonManifold.begin(), c.report.nonManifold.end());
        now[id] = std::move(c);
    }
    cache = std::move(now);
    for (PreviewMarks* m : {&other, &naked, &nonManifold})
        if (!m->curves.empty()) out.push_back(std::move(*m));
    return out;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SelectByCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Check.h"
#include "core/CurveMath.h"
#include "core/PointInput.h"
#include "core/SameGeometry.h"

namespace dn {

namespace {

std::string countText(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

// The selectable objects passing `keep` added to the selection; what to say.
template <class F>
Step addWhere(CommandContext& ctx, F keep, const char* what)
{
    Document& d = ctx.doc;
    std::vector<ObjectId> ids = d.selected();
    size_t added = 0;
    for (const Object& o : d.objects())
        if (d.isSelectable(o) && !d.isSelected(o.id) && keep(o)) ids.push_back(o.id), ++added;
    if (!added) return {Step::State::Done, {}, std::string("No ") + what + " found."};
    d.setSelection(ids);
    // Card CMDFIX2 (8): the Sel commands add to the selection, as Rhino's do (its SelLast / SelPrev have an option to
    // deselect the others first; the rest keep them). Said plainly when others stay selected, so an AI client that
    // wanted only these runs SelNone first.
    if (ids.size() > added)
        return {Step::State::Done, {}, countText(added) + " added to the selection (" + std::to_string(ids.size()) +
                                           " selected in all; SelNone first selects only these)."};
    return {Step::State::Done, {}, countText(added) + " added to the selection."};
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

const char* SelectByKindCommand::name() const
{
    switch (m_kind) {
    case Kind::Point: return "SelPt";
    case Kind::Curve: return "SelCrv";
    case Kind::Surface: return "SelSrf";
    case Kind::Polysurface: return "SelPolysrf";
    case Kind::Mesh: return "SelMesh";
    case Kind::Text: return "SelText";
    case Kind::Dimension: return "SelDim";
    case Kind::Hatch: return "SelHatch";
    case Kind::Dot: return "SelDot";
    case Kind::PointCloud: return "SelPtCloud";
    }
    return "";
}

Step SelectByKindCommand::start(CommandContext& ctx, const std::string&)
{
    auto is = [this](const Object& o) {
        const ON_Geometry* g = o.geometry.get();
        switch (m_kind) {
        case Kind::Point: return ON_Point::Cast(g) != nullptr;
        case Kind::Curve: return ON_Curve::Cast(g) != nullptr;
        case Kind::Surface: {
            const auto* b = ON_Brep::Cast(g);
            return (b && b->m_F.Count() == 1) || (ON_Surface::Cast(g) != nullptr);
        }
        case Kind::Polysurface: {
            const auto* b = ON_Brep::Cast(g);
            return b && b->m_F.Count() > 1;
        }
        case Kind::Mesh: return ON_Mesh::Cast(g) != nullptr;
        case Kind::Text: return ON_Text::Cast(g) != nullptr;
        case Kind::Dimension: return ON_Dimension::Cast(g) != nullptr || ON_Leader::Cast(g) != nullptr;
        case Kind::Hatch: return ON_Hatch::Cast(g) != nullptr;
        case Kind::Dot: return ON_TextDot::Cast(g) != nullptr;
        case Kind::PointCloud: return ON_PointCloud::Cast(g) != nullptr;
        }
        return false;
    };
    static const char* const what[] = {"points", "curves", "surfaces", "polysurfaces", "meshes", "texts", "dimensions", "hatches", "dots", "point clouds"};
    return addWhere(ctx, is, what[int(m_kind)]);
}

const char* SelectByStateCommand::name() const
{
    switch (m_state) {
    case State::ClosedCrv: return "SelClosedCrv";
    case State::OpenCrv: return "SelOpenCrv";
    case State::PlanarCrv: return "SelPlanarCrv";
    case State::ShortCrv: return "SelShortCrv";
    case State::ClosedSrf: return "SelClosedSrf";
    case State::OpenSrf: return "SelOpenSrf";
    case State::PlanarSrf: return "SelPlanarSrf";
    case State::TrimmedSrf: return "SelTrimmedSrf";
    case State::UntrimmedSrf: return "SelUntrimmedSrf";
    case State::ClosedPolysrf: return "SelClosedPolysrf";
    case State::OpenPolysrf: return "SelOpenPolysrf";
    case State::ClosedMesh: return "SelClosedMesh";
    case State::OpenMesh: return "SelOpenMesh";
    case State::Bad: return "SelBadObjects";
    case State::Solid: return "SelSolid";
    }
    return "";
}

namespace {
double& shortLength()
{
    static double length = 1.0;  // SelShortCrv's length, remembered between runs
    return length;
}
}  // namespace

Prompt SelectByStateCommand::prompt() const
{
    Prompt p;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%g", shortLength());
    p.text = m_first ? std::string("Second point of the length") : std::string("Length (or two points measuring it) <") + buf + ">";
    return p;
}

Step SelectByStateCommand::selectShorter(CommandContext& ctx, double length)
{
    if (!(length > 0)) return {Step::State::Continue, prompt(), "The length must be more than 0."};
    shortLength() = length;
    return addWhere(
        ctx,
        [length](const Object& o) {
            const auto* c = ON_Curve::Cast(o.geometry.get());
            return c && arcLength(*c, c->Domain().Min(), c->Domain().Max()) < length;
        },
        "curves that short");
}

Step SelectByStateCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return m_first ? Step{Step::State::Cancelled, {}, {}} : selectShorter(ctx, shortLength());
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) {
        if (!m_first)
            if (auto n = parseNumber(in.text)) return selectShorter(ctx, *n);
        p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    }
    if (!p) return {Step::State::Continue, prompt(), "Type a length, or pick two points."};
    ctx.lastPoint = p;
    if (!m_first) {
        m_first = p;
        return {Step::State::Continue, prompt(), {}};
    }
    return selectShorter(ctx, m_first->DistanceTo(*p));
}

Step SelectByStateCommand::start(CommandContext& ctx, const std::string& args)
{
    if (m_state == State::ShortCrv) {
        if (auto n = parseNumber(args)) return selectShorter(ctx, *n);
        return {Step::State::Continue, prompt(), {}};
    }
    const double tol = ctx.doc.absoluteTolerance();
    auto single = [](const ON_Geometry* g) -> const ON_Brep* {
        const auto* b = ON_Brep::Cast(g);
        return b && b->m_F.Count() == 1 ? b : nullptr;
    };
    auto poly = [](const ON_Geometry* g) -> const ON_Brep* {
        const auto* b = ON_Brep::Cast(g);
        return b && b->m_F.Count() > 1 ? b : nullptr;
    };
    const State st = m_state;
    auto is = [&](const Object& o) {
        const ON_Geometry* g = o.geometry.get();
        const auto* c = ON_Curve::Cast(g);
        const auto* m = ON_Mesh::Cast(g);
        const ON_Brep* one = single(g);
        const ON_Brep* many = poly(g);
        switch (st) {
        case State::ClosedCrv: return c && c->IsClosed();
        case State::OpenCrv: return c && !c->IsClosed();
        case State::PlanarCrv: return c && c->IsPlanar(nullptr, tol);
        case State::ShortCrv: return false;
        case State::ClosedSrf: return one && one->IsSolid();
        case State::OpenSrf: return one && !one->IsSolid();
        case State::PlanarSrf: return one && one->m_F[0].SurfaceOf() && one->m_F[0].SurfaceOf()->IsPlanar(nullptr, tol);
        case State::TrimmedSrf: return one && !one->FaceIsSurface(0);
        case State::UntrimmedSrf: return one && one->FaceIsSurface(0);
        case State::ClosedPolysrf: return many && many->IsSolid();
        case State::OpenPolysrf: return many && !many->IsSolid();
        case State::ClosedMesh: return m && m->IsClosed();
        case State::OpenMesh: return m && !m->IsClosed();
        case State::Bad: return !checkGeometry(*g, tol).valid;
        case State::Solid: {
            const auto* b = ON_Brep::Cast(g);
            return b && b->IsSolid();
        }
        }
        return false;
    };
    static const char* const what[] = {"closed curves", "open curves", "planar curves", "short curves",
                                       "closed surfaces", "open surfaces", "planar surfaces", "trimmed surfaces",
                                       "untrimmed surfaces", "closed polysurfaces", "open polysurfaces",
                                       "closed meshes", "open meshes", "bad objects", "solids"};
    return addWhere(ctx, is, what[int(m_state)]);
}

Step SelDupCommand::start(CommandContext& ctx, const std::string&)
{
    Document& d = ctx.doc;
    const double tol = d.absoluteTolerance();
    std::vector<const Object*> cands;
    for (const Object& o : d.objects())
        if (d.isSelectable(o)) cands.push_back(&o);
    // Sets of objects lying on each other, in document order.
    std::vector<int> set(cands.size(), -1);
    int sets = 0;
    for (size_t i = 0; i < cands.size(); ++i) {
        if (set[i] >= 0) continue;
        for (size_t j = i + 1; j < cands.size(); ++j)
            if (set[j] < 0 && sameGeometry(*cands[i]->geometry, *cands[j]->geometry, tol)) {
                if (set[i] < 0) set[i] = sets++;
                set[j] = set[i];
            }
    }
    std::vector<bool> firstSeen(size_t(sets), false);
    std::vector<ObjectId> ids = d.selected();
    size_t added = 0;
    for (size_t i = 0; i < cands.size(); ++i) {
        if (set[i] < 0) continue;
        const bool first = !firstSeen[size_t(set[i])];
        firstSeen[size_t(set[i])] = true;
        if (first && !m_all) continue;
        if (!d.isSelected(cands[i]->id)) ids.push_back(cands[i]->id), ++added;
    }
    if (!added) return {Step::State::Done, {}, "No duplicates found."};
    d.setSelection(ids);
    // Card CMDFIX2 (8): the Sel commands add to the selection, as Rhino's do (its SelLast / SelPrev have an option to
    // deselect the others first; the rest keep them). Said plainly when others stay selected, so an AI client that
    // wanted only these runs SelNone first.
    if (ids.size() > added)
        return {Step::State::Done, {}, countText(added) + " added to the selection (" + std::to_string(ids.size()) +
                                           " selected in all; SelNone first selects only these)."};
    return {Step::State::Done, {}, countText(added) + " added to the selection."};
}

Prompt SelectSameCommand::prompt() const
{
    Prompt p;
    p.text = m_layer ? "Object on the layer to select (or type the layer's name). Press Enter when done"
                     : "Object with the colour to select. Press Enter when done";
    p.selectObjects = true;
    return p;
}

Step SelectSameCommand::selectLike(CommandContext& ctx, ObjectId reference)
{
    const Object* r = ctx.doc.find(reference);
    if (!r) return {Step::State::Cancelled, {}, {}};
    if (m_layer) return selectLayer(ctx, r->layer);
    const ON_Color c = ctx.doc.displayColor(*r);
    return addWhere(ctx, [&](const Object& o) { return ctx.doc.displayColor(o) == c; }, "objects of that colour");
}

Step SelectSameCommand::selectLayer(CommandContext& ctx, int layer)
{
    return addWhere(ctx, [&](const Object& o) { return o.layer == layer; }, "objects on that layer");
}

Step SelectSameCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return selectLike(ctx, ctx.doc.selected().front());
    return {Step::State::Continue, prompt(), {}};
}

Step SelectSameCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_layer && in.kind == Input::Kind::Text) {
        const auto& layers = ctx.doc.layers();
        for (size_t i = 0; i < layers.size(); ++i)
            if (lower(layers[i].name) == lower(in.text)) return selectLayer(ctx, int(i));
        return {Step::State::Continue, prompt(), "No layer is called \"" + in.text + "\"."};
    }
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return selectLike(ctx, ctx.doc.selected().front());
    }
    return {Step::State::Continue, prompt(), "Select an object, then press Enter."};
}

bool nameMatches(const std::string& pattern, const std::string& name)
{
    const std::string p = lower(pattern), n = lower(name);
    // Glob matching with backtracking over the last '*'.
    size_t i = 0, j = 0, star = std::string::npos, mark = 0;
    while (j < n.size()) {
        if (i < p.size() && (p[i] == '?' || p[i] == n[j])) {
            ++i, ++j;
        } else if (i < p.size() && p[i] == '*') {
            star = i++;
            mark = j;
        } else if (star != std::string::npos) {
            i = star + 1;
            j = ++mark;
        } else {
            return false;
        }
    }
    while (i < p.size() && p[i] == '*') ++i;
    return i == p.size();
}

Step SelectRecallCommand::selectOnly(CommandContext& ctx, const std::vector<ObjectId>& ids, const char* none)
{
    std::vector<ObjectId> keep;
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && ctx.doc.isSelectable(*o)) keep.push_back(id);
    if (keep.empty()) return {Step::State::Done, {}, none};
    ctx.doc.setSelection(keep);
    return {Step::State::Done, {}, countText(keep.size()) + " selected."};
}

Step SelectRecallCommand::start(CommandContext& ctx, const std::string& args)
{
    switch (m_kind) {
    case Kind::Last: return selectOnly(ctx, ctx.doc.lastResult(), "Nothing made or changed by the last command.");
    case Kind::Previous: {
        const std::vector<ObjectId> prev = ctx.doc.previousSelection();  // a copy: selecting replaces it
        return selectOnly(ctx, prev, "No previous selection.");
    }
    case Kind::Name:
        if (!args.empty()) return input(ctx, Input::typed(args));
        break;
    }
    Prompt p;
    p.text = "Name of the objects to select (* and ? as wildcards)";
    return {Step::State::Continue, p, {}};
}

Step SelectRecallCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
    std::vector<ObjectId> ids;
    for (const Object& o : ctx.doc.objects())
        if (!o.name.empty() && nameMatches(in.text, o.name)) ids.push_back(o.id);
    return selectOnly(ctx, ids, "No objects with that name.");
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ArraySrfCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// Kept while the program runs (docs/commands/array_srf.md, section 2).
int s_nu = 4, s_nv = 3, s_count = 5;
constexpr int kMaxCount = 10000;
constexpr int kMaxPreviewCopies = 400;

std::optional<int> wholeNumber(const std::string& text, int least)
{
    const auto n = parseNumber(text);
    if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < least || *n > kMaxCount) return std::nullopt;
    return int(std::lround(*n));
}

}  // namespace

Prompt ArraySrfCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to array. Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Base: p.text = "Base point (where the objects meet the surface)"; return p;
    case Stage::Up:
        p.text = "Reference normal: point the objects' up direction. Press Enter for the construction plane's normal";
        p.orthoFrom = m_base;
        return p;
    case Stage::Path:
        p.text = "Select a curve on the surface: click near the end to start from";
        p.pickCurve = true;
        return p;
    case Stage::Surface:
        p.text = "Select the surface";
        p.pickFaces = true;
        return p;
    case Stage::CountU: p.text = "Number in U direction <" + std::to_string(m_nu) + ">"; return p;
    case Stage::CountV: p.text = "Number in V direction <" + std::to_string(m_nv) + ">"; return p;
    case Stage::Value: p.text = "New value for " + m_pending; return p;
    case Stage::Confirm: break;
    }
    if (m_kind == Kind::Grid) {
        p.text = "Press Enter to accept";
        p.options = {{"UNumber", std::to_string(m_nu)}, {"VNumber", std::to_string(m_nv)}};
    } else {
        p.text = m_distance > 0 ? "Distance between items <" + num(m_distance) + ">. Press Enter to accept"
                                : "Number of items <" + std::to_string(m_count) + ">. Press Enter to accept";
        if (m_distance > 0) p.options = {{"Distance", num(m_distance)}, {"Items", ""}};
        else p.options = {{"Items", std::to_string(m_count)}, {"Distance", ""}};
    }
    return p;
}

Step ArraySrfCommand::start(CommandContext& ctx, const std::string&)
{
    m_nu = s_nu;
    m_nv = s_nv;
    m_count = s_count;
    m_plane = ctx.cplane;
    m_up = ctx.cplane.zaxis;
    m_objects = transformTargets(ctx.doc);
    m_stage = m_objects.empty() ? Stage::Select : Stage::Base;
    return cont();
}

const ON_BrepFace* ArraySrfCommand::face(const CommandContext& ctx) const
{
    const Object* o = ctx.doc.find(m_surface);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && m_face >= 0 && m_face < b->m_F.Count() ? &b->m_F[m_face] : nullptr;
}

std::vector<SurfaceSpot> ArraySrfCommand::spots(const CommandContext& ctx, std::string* why) const
{
    const ON_BrepFace* f = face(ctx);
    if (!f) return {};
    const double tol = ctx.doc.absoluteTolerance();
    if (m_kind == Kind::Grid) return surfaceGrid(*f, m_nu, m_nv, tol);
    if (!m_path) return {};
    const double length = arcLength(*m_path, m_path->Domain().Min(), m_path->Domain().Max());
    const std::vector<double> at = arrayStations(length, m_path->IsClosed(), m_count, m_distance);
    if (at.size() < 2) {
        if (why) *why = "The curve is too short for two items at this distance.";
        return {};
    }
    bool off = false;
    auto s = spotsAlongCurve(*f, *m_path, m_fromEnd, at, tol, off);
    if (off && why) *why = "The curve does not lie on that surface.";
    return s;
}

Step ArraySrfCommand::make(CommandContext& ctx)
{
    std::string why;
    const std::vector<SurfaceSpot> where = spots(ctx, &why);
    if (where.empty()) return cont(why.empty() ? "No place on the surface for a copy." : why);
    const ON_3dVector forward = forwardFor(m_up, m_plane);
    std::vector<ObjectId> made;
    std::map<std::size_t, std::vector<std::pair<ObjectId, ObjectId>>> instances;  // copy k of a group is a group
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const int layer = o->layer;
        const ON_Plane frame0 = o->frame;
        for (std::size_t k = 0; k < where.size(); ++k) {
            const ON_Xform xf = standOn(m_base, m_up, forward, where[k]);
            auto g = transformedTarget(ctx.doc, id, xf);
            if (!g) continue;
            const ON_Plane frame = transformedFrame(frame0, xf);
            if (ObjectId c = ctx.doc.add(*g, layer, &frame)) {
                made.push_back(c);
                instances[k].push_back({id, c});
            }
        }
    }
    for (const auto& [k, pairs] : instances) ctx.doc.copyGroups(pairs);
    ctx.doc.setSelection(made);  // the copies only (docs/commands/array_srf.md, item 6)
    return {Step::State::Done, {}, std::to_string(made.size()) + (made.size() == 1 ? " copy" : " copies") + " made."};
}

Step ArraySrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    auto pointOf = [&]() -> std::optional<ON_3dPoint> {
        if (in.kind == Input::Kind::Point) return in.point;
        if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        return std::nullopt;
    };
    switch (m_stage) {
    case Stage::Select:
        if (in.kind != Input::Kind::Enter) return cont("Select objects in a viewport, then press Enter.");
        m_objects = ctx.doc.selected();
        if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
        m_plane = ctx.cplane;
        m_up = ctx.cplane.zaxis;
        m_stage = Stage::Base;
        return cont();
    case Stage::Base: {
        const auto p = pointOf();
        if (!p) return in.kind == Input::Kind::Enter ? Step{Step::State::Cancelled, {}, {}} : cont("Pick the base point.");
        m_base = *p;
        m_stage = Stage::Up;
        return cont();
    }
    case Stage::Up: {
        if (in.kind != Input::Kind::Enter) {
            const auto p = pointOf();
            if (!p) return cont("Pick a point, or press Enter.");
            const ON_3dVector up = *p - m_base;
            if (up.Length() <= tol) return cont("The point must differ from the base point.");
            m_up = up;
            m_up.Unitize();
        }
        m_stage = m_kind == Kind::Grid ? Stage::Surface : Stage::Path;
        return cont();
    }
    case Stage::Path: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const Object* o = ctx.doc.find(in.object);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont("Pick a curve.");
        if (!(arcLength(*c, c->Domain().Min(), c->Domain().Max()) > tol)) return cont("This curve has no length.");
        m_path.reset(c->DuplicateCurve());
        m_fromEnd = !c->IsClosed() && in.point.IsValid() && in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
        m_stage = Stage::Surface;
        return cont();
    }
    case Stage::Surface: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Face) return cont("Click a surface.");
        const Object* o = ctx.doc.find(in.object);
        if (!o || !ON_Brep::Cast(o->geometry.get())) return cont("Click a surface.");
        m_surface = in.object;
        m_face = std::max(0, in.part);
        if (m_kind == Kind::Curve) {
            std::string why;
            if (spots(ctx, &why).empty() && !why.empty()) {
                m_surface = 0;
                return cont(why);
            }
        }
        m_stage = m_kind == Kind::Grid ? Stage::CountU : Stage::Confirm;
        return cont();
    }
    case Stage::CountU:
    case Stage::CountV: {
        const bool u = m_stage == Stage::CountU;
        if (in.kind != Input::Kind::Enter) {
            const auto n = in.kind == Input::Kind::Text ? wholeNumber(in.text, 1) : std::nullopt;
            if (!n) return cont("Type a whole number from 1 to " + std::to_string(kMaxCount) + ".");
            (u ? m_nu : m_nv) = *n;
            (u ? s_nu : s_nv) = *n;
        }
        m_stage = u ? Stage::CountV : Stage::Confirm;
        return cont();
    }
    case Stage::Value: {
        m_stage = Stage::Confirm;
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n) return in.kind == Input::Kind::Text ? input(ctx, in) : cont("Type a number.");
        if (m_pending == "Distance") {
            if (!(*n > tol)) return cont("The distance must be more than 0.");
            m_distance = *n;
            return cont();
        }
        const int least = m_pending == "Items" ? 2 : 1;
        const auto w = wholeNumber(in.text, least);
        if (!w) return cont("Type a whole number from " + std::to_string(least) + " to " + std::to_string(kMaxCount) + ".");
        if (m_pending == "Items") {
            m_count = s_count = *w;
            m_distance = 0;
        } else if (m_pending == "UNumber") {
            m_nu = s_nu = *w;
        } else {
            m_nv = s_nv = *w;
        }
        return cont();
    }
    case Stage::Confirm: break;
    }
    if (in.kind == Input::Kind::Enter) return make(ctx);
    if (in.kind != Input::Kind::Text) return cont("Press Enter to accept, or choose an option.");
    const std::vector<const char*> names = m_kind == Kind::Grid ? std::vector<const char*>{"UNumber", "VNumber"}
                                                                : std::vector<const char*>{"Items", "Distance"};
    for (const char* n : names)
        if (isOption(in.text, n)) {
            m_pending = n;
            m_stage = Stage::Value;
            return cont();
        }
    if (m_kind == Kind::Curve && parseNumber(in.text)) {  // a number at the prompt: the count, or the distance
        m_pending = m_distance > 0 ? "Distance" : "Items";
        m_stage = Stage::Value;
        return input(ctx, in);
    }
    return cont("Unknown option.");
}

Preview ArraySrfCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Select || m_stage == Stage::Base) return pv;
    pv.markers.push_back(m_base);
    if (m_stage == Stage::Up && cursor.IsValid()) pv.guides.push_back({m_base, cursor});
    if (m_stage != Stage::Confirm && m_stage != Stage::Value && m_stage != Stage::CountU && m_stage != Stage::CountV) return pv;
    const ON_3dVector forward = forwardFor(m_up, m_plane);
    int drawn = 0;
    for (const SurfaceSpot& s : spots(ctx)) {
        const ON_Xform xf = standOn(m_base, m_up, forward, s);
        for (ObjectId id : m_objects) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (++drawn > kMaxPreviewCopies) return pv;
            std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            if (!g || !g->Transform(xf)) continue;
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        }
    }
    return pv;
}

}  // namespace dn

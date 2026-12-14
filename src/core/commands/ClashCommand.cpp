// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ClashCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

#include "core/Document.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

double& rememberedDistance()
{
    static double d = 0;
    return d;
}

bool solidish(const ON_Geometry* g) { return ON_Brep::Cast(g) || ON_Mesh::Cast(g); }

// The surfaces, polysurfaces and meshes among the selection; how many others were passed over.
std::vector<ObjectId> takeSelection(const Document& doc, size_t& skipped)
{
    std::vector<ObjectId> out;
    skipped = 0;
    for (ObjectId id : doc.selected()) {
        const Object* o = doc.find(id);
        if (o && solidish(o->geometry.get())) out.push_back(id);
        else ++skipped;
    }
    return out;
}

const ON_Color kCross(220, 30, 30), kNear(240, 140, 0);

}  // namespace

Prompt ClashCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Distance: p.text = "Gaps narrower than this count too (0: only passing into or touching)"; return p;
    case Stage::First: p.text = "Select objects to check. Press Enter when done"; break;
    case Stage::Second: p.text = "Select objects to check them against. Press Enter to check the first ones among themselves"; break;
    case Stage::Shown: p.text = "Press Enter when done"; break;
    }
    p.selectObjects = m_stage != Stage::Shown;
    p.options = {{"Distance", num(m_distance)}};
    if (m_stage == Stage::Shown) {
        p.options.push_back({"Select", ""});
        p.options.push_back({"Zoom", ""});
    }
    return p;
}

Step ClashCommand::start(CommandContext& ctx, const std::string&)
{
    m_distance = rememberedDistance();
    size_t skipped = 0;
    m_first = takeSelection(ctx.doc, skipped);
    if (!m_first.empty()) {
        ctx.doc.clearSelection();
        m_stage = Stage::Second;
    }
    return cont(prompt());
}

Step ClashCommand::check(CommandContext& ctx)
{
    // The objects measured: the first group, then the second's not already in it.
    m_ids = m_first;
    std::vector<size_t> first(m_first.size()), second;
    for (size_t i = 0; i < first.size(); ++i) first[i] = i;
    for (ObjectId id : m_second) {
        auto it = std::find(m_ids.begin(), m_ids.end(), id);
        if (it == m_ids.end()) {
            m_ids.push_back(id);
            second.push_back(m_ids.size() - 1);
        } else {
            second.push_back(size_t(it - m_ids.begin()));
        }
    }
    std::vector<ClashObject> objects;
    for (ObjectId id : m_ids) {
        const Object* o = ctx.doc.find(id);
        ClashObject c;
        c.mesh = o ? cachedMesh(o->geometry) : nullptr;
        if (o) {
            if (const auto* b = ON_Brep::Cast(o->geometry.get())) c.closed = b->IsSolid();
            if (const auto* m = ON_Mesh::Cast(o->geometry.get())) c.closed = m->IsClosed();
        }
        objects.push_back(c);
    }
    const double tol = std::max(ctx.doc.absoluteTolerance(), 1e-9);
    size_t checked = 0;
    m_found = findClashes(objects, first, second, m_distance, tol, &checked);
    m_stage = Stage::Shown;
    m_zoom = -1;
    ctx.doc.clearSelection();
    std::string msg = std::to_string(m_found.size()) + (m_found.size() == 1 ? " pair clashes" : " pairs clash") + " (of " + std::to_string(checked) +
                      " checked)" + (m_found.empty() ? "." : ":");
    for (size_t i = 0; i < m_found.size() && i < 50; ++i) {
        const ClashResult& r = m_found[i];
        std::string what;
        switch (r.kind) {
        case ClashResult::Kind::Intersect: what = "intersect"; break;
        case ClashResult::Kind::Inside: what = "intersect (one inside the other)"; break;
        case ClashResult::Kind::Touch: what = "touch"; break;
        case ClashResult::Kind::Overlap: what = "overlap (faces lying on each other)"; break;
        case ClashResult::Kind::Near: what = lengthText(ctx.doc, r.distance, 3) + " apart (less than " + num(m_distance) + ")"; break;
        }
        msg += "\n  " + std::to_string(i + 1) + "  " + objectLabel(ctx.doc, m_ids[r.a]) + " - " + objectLabel(ctx.doc, m_ids[r.b]) + ": " + what;
    }
    if (m_found.size() > 50) msg += "\n  ... and " + std::to_string(m_found.size() - 50) + " more";
    return cont(prompt(), msg);
}

Step ClashCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_stage == Stage::Distance) {
        m_stage = m_before;
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || *v < 0) return cont(prompt(), "Type a distance, 0 or more.");
        m_distance = *v;
        if (m_stage == Stage::Shown) return check(ctx);  // again with the new distance
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "distance")) {
            m_before = m_stage;
            m_stage = Stage::Distance;
            return cont(prompt());
        }
        if (m_stage == Stage::Shown && isOption(in.text, "select")) {
            std::set<ObjectId> bad;
            for (const ClashResult& r : m_found) bad.insert(m_ids[r.a]), bad.insert(m_ids[r.b]);
            ctx.doc.setSelection(std::vector<ObjectId>(bad.begin(), bad.end()));
            return cont(prompt(), std::to_string(bad.size()) + (bad.size() == 1 ? " object selected." : " objects selected."));
        }
        if (m_stage == Stage::Shown && isOption(in.text, "zoom")) {
            if (m_found.empty()) return cont(prompt(), "Nothing to zoom to.");
            m_zoom = (m_zoom + 1) % int(m_found.size());
            const ClashResult& r = m_found[size_t(m_zoom)];
            ON_BoundingBox box = ctx.doc.find(m_ids[r.a])->geometry->BoundingBox();
            box.Union(ctx.doc.find(m_ids[r.b])->geometry->BoundingBox());
            if (ctx.zoomTo) ctx.zoomTo(box);
            return cont(prompt(), "Pair " + std::to_string(m_zoom + 1) + " of " + std::to_string(m_found.size()) + ".");
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt());
    size_t skipped = 0;
    switch (m_stage) {
    case Stage::First:
        m_first = takeSelection(ctx.doc, skipped);
        if (m_first.empty()) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : cont(prompt(), "Select surfaces, polysurfaces or meshes.");
        ctx.doc.clearSelection();
        m_stage = Stage::Second;
        return cont(prompt(), skipped ? std::to_string(skipped) + " curves, points and other objects passed over." : std::string());
    case Stage::Second:
        m_second = takeSelection(ctx.doc, skipped);
        if (m_second.empty() && m_first.size() < 2) return cont(prompt(), "Select at least two objects, or a second group.");
        return check(ctx);
    case Stage::Shown:
        rememberedDistance() = m_distance;
        return {Step::State::Done, {}, {}};
    case Stage::Distance: break;
    }
    return cont(prompt());
}

Preview ClashCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Shown && !(m_stage == Stage::Distance && m_before == Stage::Shown)) return pv;
    PreviewMarks cross{{}, {}, kCross, 2.6f}, near{{}, {}, kNear, 2.0f};
    for (const ClashResult& r : m_found) {
        PreviewMarks& m = r.kind == ClashResult::Kind::Near ? near : cross;
        for (const ON_Line& l : r.lines) m.curves.push_back(std::make_shared<ON_LineCurve>(l));
        for (const ON_3dPoint& d : r.dots) m.dots.push_back(d);
        if (r.kind == ClashResult::Kind::Near && !r.lines.empty()) m.dots.push_back(r.lines.front().from), m.dots.push_back(r.lines.front().to);
        if (r.kind == ClashResult::Kind::Inside)  // the one inside: a dot at its middle
            for (size_t k : {r.a, r.b})
                if (const Object* o = ctx.doc.find(m_ids[k])) {
                    const ON_BoundingBox b = o->geometry->BoundingBox();
                    const Object* other = ctx.doc.find(m_ids[k == r.a ? r.b : r.a]);
                    if (other && other->geometry->BoundingBox().Includes(b)) m.dots.push_back(b.Center());
                }
    }
    if (!cross.curves.empty() || !cross.dots.empty()) pv.marks.push_back(cross);
    if (!near.curves.empty()) pv.marks.push_back(near);
    return pv;
}

}  // namespace dn

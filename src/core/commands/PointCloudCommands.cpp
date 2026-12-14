// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointCloudCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/PointCloudTools.h"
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
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

struct Kept {
    bool explode = false;
    bool deleteInput = true;  // PointCloud Add
    double keep = 50, spacing = 0;
};
Kept& kept()
{
    static Kept k;
    return k;
}

}  // namespace

// ---------------------------------------------------------------- PointCloud

Prompt PointCloudCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    if (m_mode == Mode::Add || m_mode == Mode::Remove) {
        if (!m_cloud) {
            p.text = m_mode == Mode::Add ? "Select the point cloud to add points to. Press Enter when done"
                                         : "Select the point cloud to remove points from. Press Enter when done";
            return p;
        }
        if (m_mode == Mode::Add) {
            p.text = "Select points and point clouds to add. Press Enter when done";
            p.options = {{"DeleteInput", m_deleteInput ? "Yes" : "No"}};
        } else {
            p.text = "Select the points to remove. Press Enter when done";
            p.pickPoints = true;
        }
        return p;
    }
    p.text = m_explode ? "Select point clouds to break into points. Press Enter when done"
                       : "Select points and point clouds to make one cloud of. Press Enter when done";
    p.options = {{"Explode", m_explode ? "Yes" : "No"}, {"Add", {}}, {"Remove", {}}};
    return p;
}

Step PointCloudCommand::start(CommandContext& ctx, const std::string& args)
{
    m_explode = kept().explode;
    m_deleteInput = kept().deleteInput;
    // The buttons' arguments: "Add" / "Add Points", "Remove" / "Remove Points".
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (a.rfind("add", 0) == 0) return switchTo(ctx, Mode::Add);
    if (a.rfind("remove", 0) == 0) return switchTo(ctx, Mode::Remove);
    if (!ctx.doc.selected().empty()) return run(ctx);
    return cont(prompt());
}

Step PointCloudCommand::switchTo(CommandContext& ctx, Mode m)
{
    m_mode = m;
    // One cloud already selected (and nothing else) is the one to change.
    const auto sel = ctx.doc.selected();
    if (sel.size() == 1)
        if (const Object* o = ctx.doc.find(sel[0]); o && ON_PointCloud::Cast(o->geometry.get())) return takeCloud(ctx);
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step PointCloudCommand::takeCloud(CommandContext& ctx)
{
    ObjectId cloud = 0;
    int clouds = 0;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_PointCloud::Cast(o->geometry.get())) cloud = id, ++clouds;
    if (clouds != 1) {
        ctx.doc.clearSelection();
        return cont(prompt(), clouds ? "Select only one point cloud." : "Select a point cloud.");
    }
    m_cloud = cloud;
    ctx.doc.clearSelection();
    if (m_mode == Mode::Remove) {
        // Its points shown as control points (as PointsOn does), to pick the ones to take out.
        m_turnedOn = !ctx.doc.pointsOn(cloud);
        ctx.doc.setPointsOn(cloud, true);
        ctx.doc.clearPointSelection();
    }
    return cont(prompt());
}

void PointCloudCommand::pointsBack(CommandContext& ctx)
{
    ctx.doc.clearPointSelection();
    if (m_turnedOn && m_cloud) ctx.doc.setPointsOn(m_cloud, false);
    m_turnedOn = false;
}

Step PointCloudCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        pointsBack(ctx);
        return cancelled();
    }
    if (in.kind == Input::Kind::Text) {
        if (m_mode == Mode::Make && isOption(in.text, "explode")) {
            m_explode = !m_explode;
            return cont(prompt());
        }
        if (m_mode == Mode::Make && isOption(in.text, "add")) return switchTo(ctx, Mode::Add);
        if (m_mode == Mode::Make && isOption(in.text, "remove")) return switchTo(ctx, Mode::Remove);
        if (m_mode == Mode::Add && m_cloud && isOption(in.text, "deleteinput")) {
            m_deleteInput = !m_deleteInput;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt());
    if (m_mode == Mode::Make) {
        if (ctx.doc.selected().empty()) return cancelled();
        return run(ctx);
    }
    if (!m_cloud) {
        if (ctx.doc.selected().empty()) return cancelled();
        return takeCloud(ctx);
    }
    if (!ctx.doc.find(m_cloud)) {
        pointsBack(ctx);
        return cancelled();
    }
    return m_mode == Mode::Add ? add(ctx) : remove(ctx);
}

Step PointCloudCommand::add(CommandContext& ctx)
{
    const Object* target = ctx.doc.find(m_cloud);
    std::vector<ObjectId> ids;
    std::vector<std::pair<const ON_Geometry*, ON_Color>> pieces;
    size_t points = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o || id == m_cloud) continue;
        const auto* cloud = ON_PointCloud::Cast(o->geometry.get());
        if (!cloud && !ON_Point::Cast(o->geometry.get())) continue;
        ids.push_back(id);
        pieces.push_back({o->geometry.get(), ctx.doc.displayColor(*o)});
        points += cloud ? size_t(cloud->m_P.Count()) : 1;
    }
    if (ids.empty()) {
        if (ctx.doc.selected().empty()) return cancelled();
        return cont(prompt(), "Select points or point clouds to add.");
    }
    const ON_PointCloud out = addPoints(*ON_PointCloud::Cast(target->geometry.get()), pieces);
    if (!ctx.doc.replace(m_cloud, out)) return cont(prompt(), "The points could not be added.");
    if (m_deleteInput)
        for (ObjectId id : ids) ctx.doc.remove(id);
    kept().deleteInput = m_deleteInput;
    ctx.doc.setSelection({m_cloud});
    return {Step::State::Done, {}, std::to_string(points) + (points == 1 ? " point" : " points") + " added; the point cloud has " +
                                       std::to_string(out.m_P.Count()) + "."};
}

Step PointCloudCommand::remove(CommandContext& ctx)
{
    const auto chosen = ctx.doc.selectedPoints();
    const auto it = chosen.find(m_cloud);
    if (it == chosen.end() || it->second.empty()) {
        pointsBack(ctx);
        return cancelled();
    }
    const auto* cloud = ON_PointCloud::Cast(ctx.doc.find(m_cloud)->geometry.get());
    const ON_PointCloud out = withoutPoints(*cloud, it->second);
    const size_t removed = size_t(cloud->m_P.Count() - out.m_P.Count());
    pointsBack(ctx);
    if (out.m_P.Count() == 0) {
        ctx.doc.remove(m_cloud);  // nothing left of it
        return {Step::State::Done, {}, "All points removed; the point cloud is deleted."};
    }
    if (!ctx.doc.replace(m_cloud, out)) return cont(prompt(), "The points could not be removed.");
    return {Step::State::Done, {}, std::to_string(removed) + (removed == 1 ? " point" : " points") + " removed; " +
                                       std::to_string(out.m_P.Count()) + " left."};
}

Step PointCloudCommand::run(CommandContext& ctx)
{
    kept().explode = m_explode;
    std::vector<ObjectId> ids;
    std::vector<const ON_Geometry*> pieces;
    int layer = -1;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const bool cloud = ON_PointCloud::Cast(o->geometry.get()) != nullptr;
        if (m_explode ? !cloud : !(cloud || ON_Point::Cast(o->geometry.get()))) continue;
        ids.push_back(id);
        pieces.push_back(o->geometry.get());
        if (layer < 0) layer = o->layer;
    }
    if (ids.empty()) return cont(prompt(), m_explode ? "Select point clouds." : "Select points or point clouds.");
    if (m_explode) {
        std::vector<ObjectId> made;
        for (size_t k = 0; k < ids.size(); ++k) {
            const auto* c = ON_PointCloud::Cast(pieces[k]);
            const int l = ctx.doc.find(ids[k])->layer;
            for (int i = 0; i < c->m_P.Count(); ++i) made.push_back(ctx.doc.add(ON_Point(c->m_P[i]), l));
        }
        for (ObjectId id : ids) ctx.doc.remove(id);
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, std::to_string(ids.size()) + (ids.size() == 1 ? " point cloud" : " point clouds") + " broken into " +
                                           std::to_string(made.size()) + " points."};
    }
    size_t points = 0;
    for (const ON_Geometry* g : pieces) points += ON_Point::Cast(g) ? 1 : size_t(ON_PointCloud::Cast(g)->m_P.Count());
    const ON_PointCloud merged = mergePoints(pieces);
    const ObjectId made = ctx.doc.add(merged, layer);
    if (!made) return cont(prompt(), "The point cloud could not be made.");
    for (ObjectId id : ids) ctx.doc.remove(id);
    ctx.doc.setSelection({made});
    return {Step::State::Done, {}, "Point cloud of " + std::to_string(merged.m_P.Count()) + " points made from " + std::to_string(ids.size()) +
                                       (ids.size() == 1 ? " object." : " objects.")};
}

// ---------------------------------------------------------------- ReducePointCloud

Prompt ReducePointCloudCommand::prompt() const
{
    Prompt p;
    if (m_ask == Ask::Keep) {
        p.text = "Percent of the points to keep";
        return p;
    }
    if (m_ask == Ask::Spacing) {
        p.text = "Least distance between the points kept (0: by percent instead)";
        return p;
    }
    p.text = "Select point clouds to reduce. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Keep", m_spacing > 0 ? std::string("-") : num(m_keep)}, {"Spacing", m_spacing > 0 ? num(m_spacing) : std::string("None")}};
    return p;
}

Step ReducePointCloudCommand::start(CommandContext& ctx, const std::string&)
{
    m_keep = kept().keep;
    m_spacing = kept().spacing;
    if (!ctx.doc.selected().empty()) return run(ctx);
    return cont(prompt());
}

Step ReducePointCloudCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::None) {
        const Ask was = m_ask;
        m_ask = Ask::None;
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (was == Ask::Keep) {
            if (!v || !(*v > 0) || *v >= 100) return cont(prompt(), "Type a percent above 0 and below 100.");
            m_keep = *v;
            m_spacing = 0;
        } else {
            if (!v || *v < 0) return cont(prompt(), "Type a distance, 0 or more.");
            m_spacing = *v;
        }
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Escape) return cancelled();
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "keep")) m_ask = Ask::Keep;
        else if (isOption(in.text, "spacing")) m_ask = Ask::Spacing;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt());
    if (ctx.doc.selected().empty()) return cancelled();
    return run(ctx);
}

Step ReducePointCloudCommand::run(CommandContext& ctx)
{
    kept().keep = m_keep;
    kept().spacing = m_spacing;
    size_t before = 0, after = 0, clouds = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_PointCloud::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        const ON_PointCloud r = m_spacing > 0 ? reduceToSpacing(*c, m_spacing) : reduceToFraction(*c, m_keep / 100);
        before += size_t(c->m_P.Count());
        after += size_t(r.m_P.Count());
        ++clouds;
        ctx.doc.replace(id, r);
    }
    if (!clouds) return cont(prompt(), "Select point clouds.");
    return {Step::State::Done, {}, std::to_string(before) + " points reduced to " + std::to_string(after) +
                                       (clouds > 1 ? " in " + std::to_string(clouds) + " point clouds." : std::string("."))};
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ContourCommands.h"

#include <cstdio>

#include "core/Contour.h"
#include "core/PointInput.h"

namespace dn {

namespace {

double s_spacing = 1;  // kept while the program runs (docs/commands/contour.md, item 4)

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::vector<const ON_Geometry*> geometries(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<const ON_Geometry*> out;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) out.push_back(o->geometry.get());
    return out;
}
std::vector<ObjectId> cuttable(const Document& doc)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && (ON_Brep::Cast(o->geometry.get()) || ON_Curve::Cast(o->geometry.get()) ||
                                         ON_Mesh::Cast(o->geometry.get())))  // card 58E: meshes, terrains among them
            out.push_back(id);
    return out;
}
std::optional<ON_3dPoint> pointFrom(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point) return in.point;
    if (in.kind == Input::Kind::Text) {
        auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (p) ctx.lastPoint = p;
        return p;
    }
    return std::nullopt;
}

}  // namespace

std::vector<ObjectId> addPlaneCut(Document& doc, const std::vector<ObjectId>& objects, const ON_Plane& plane)
{
    PlaneCut cut = cutWithPlane(geometries(doc, objects), plane, doc.absoluteTolerance());
    std::vector<ObjectId> ids;
    for (const auto& c : cut.curves)
        if (ObjectId id = doc.add(*c, doc.currentLayer())) ids.push_back(id);
    for (const ON_3dPoint& p : cut.points)
        if (ObjectId id = doc.add(ON_Point(p), doc.currentLayer())) ids.push_back(id);
    if (ids.size() >= 2) {  // one plane's results go together
        const GroupRef g{doc.newGroupId(), doc.newGroupName()};
        for (ObjectId id : ids) doc.setGroups(id, {g});
    }
    return ids;
}

// ---- Contour

Prompt ContourCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to contour. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Start: p.text = "Base point for contours"; break;
    case Stage::End: p.text = "End of direction perpendicular to the contour planes"; break;
    case Stage::Spacing: {
        char buf[64];
        std::snprintf(buf, sizeof buf, "Distance between contours <%g>", s_spacing);
        p.text = buf;
        break;
    }
    }
    return p;
}

Step ContourCommand::start(CommandContext& ctx, const std::string&)
{
    m_objects = cuttable(ctx.doc);
    if (!m_objects.empty()) m_stage = Stage::Start;
    return cont(prompt());
}

Step ContourCommand::make(CommandContext& ctx, double spacing)
{
    ON_3dVector dir = m_end - m_start;
    dir.Unitize();
    std::string why;
    const auto offsets = contourOffsets(geometries(ctx.doc, m_objects), m_start, dir, spacing, ctx.doc.absoluteTolerance(), why);
    if (offsets.empty()) return cont(prompt(), why.empty() ? "No contours: the objects are not along that direction." : why);
    s_spacing = spacing;
    std::vector<ObjectId> all;
    for (double d : offsets) {
        const ON_Plane plane(m_start + d * dir, dir);
        for (ObjectId id : addPlaneCut(ctx.doc, m_objects, plane)) all.push_back(id);
    }
    ctx.doc.setSelection(all);
    return {Step::State::Done, {}, count(all.size(), "contour", "contours") + " made."};
}

Step ContourCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Select:
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        m_objects = cuttable(ctx.doc);
        if (m_objects.empty()) return {Step::State::Cancelled, {}, "Nothing to contour."};
        m_stage = Stage::Start;
        return cont(prompt());
    case Stage::Start:
    case Stage::End: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (m_stage == Stage::Start) {
            m_start = *p;
            m_stage = Stage::End;
        } else {
            if (p->DistanceTo(m_start) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick a point away from the base point.");
            m_end = *p;
            m_stage = Stage::Spacing;
        }
        return cont(prompt());
    }
    case Stage::Spacing:
        if (in.kind == Input::Kind::Enter) return make(ctx, s_spacing);
        if (auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt) return make(ctx, *n);
        return cont(prompt(), "Type the distance between contours.");
    }
    return cont(prompt());
}

Preview ContourCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::End && cursor.IsValid()) {
        pv.markers = {m_start};
        pv.guides = {{m_start, cursor}};
    }
    return pv;
}

// ---- Section

Prompt SectionCommand::prompt() const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select objects to section. Press Enter when done";
        p.selectObjects = true;
    } else {
        p.text = m_start.IsValid() ? "End of section line" : "Start of section line. Press Enter when done";
    }
    return p;
}

Step SectionCommand::start(CommandContext& ctx, const std::string&)
{
    m_objects = cuttable(ctx.doc);
    if (!m_objects.empty()) m_selecting = false;
    return cont(prompt());
}

Step SectionCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && !m_selecting)) {
        if (m_made.empty()) return {Step::State::Cancelled, {}, {}};
        ctx.doc.setSelection(m_made);
        return {Step::State::Done, {}, count(m_made.size(), "section curve", "section curves") + " made."};
    }
    if (m_selecting) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        m_objects = cuttable(ctx.doc);
        if (m_objects.empty()) return {Step::State::Cancelled, {}, "Nothing to section."};
        m_selecting = false;
        return cont(prompt());
    }
    auto p = pointFrom(ctx, in);
    if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    if (!m_start.IsValid()) {
        m_start = *p;
        return cont(prompt());
    }
    // The plane through the line, upright to the view (it holds the construction plane's normal).
    ON_3dVector along = *p - m_start;
    along -= (along * ctx.cplane.zaxis) * ctx.cplane.zaxis;
    if (along.Length() <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The section line has no length across the view.");
    ON_3dVector normal = ON_CrossProduct(along, ctx.cplane.zaxis);
    normal.Unitize();
    for (ObjectId id : addPlaneCut(ctx.doc, m_objects, ON_Plane(m_start, normal))) m_made.push_back(id);
    m_start = ON_3dPoint::UnsetPoint;
    return cont(prompt());
}

Preview SectionCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_start.IsValid() && cursor.IsValid()) {
        pv.markers = {m_start};
        pv.guides = {{m_start, cursor}};
    }
    return pv;
}

}  // namespace dn

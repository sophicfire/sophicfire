// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtrudeSrfCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

#include "core/ExtrudeSrf.h"
#include "core/ExtrudeVariants.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool s_solid = true;  // kept while the program runs (docs/commands/extrude_srf.md, item 3)

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

const ON_Brep* brepOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

// What gets extruded: each whole object, or each clicked face on its own, with the object it came from.
struct Source {
    std::unique_ptr<ON_Brep> brep;
    ObjectId from;
};

std::vector<Source> sources(const Document& doc, const std::vector<ObjectId>& objects,
                            const std::vector<std::pair<ObjectId, int>>& faces)
{
    std::vector<Source> out;
    for (ObjectId id : objects)
        if (const ON_Brep* b = brepOf(doc, id)) out.push_back({std::make_unique<ON_Brep>(*b), id});
    for (const auto& [id, fi] : faces)
        if (const ON_Brep* b = brepOf(doc, id); b && fi >= 0 && fi < b->m_F.Count())
            if (ON_Brep* one = b->DuplicateFace(fi, false)) out.push_back({std::unique_ptr<ON_Brep>(one), id});
    return out;
}

// The extrusions at this distance (both sides: centred on the input), each with its source object.
std::vector<std::pair<std::unique_ptr<ON_Brep>, ObjectId>> extrusions(const Document& doc, const std::vector<ObjectId>& objects,
                                                                     const std::vector<std::pair<ObjectId, int>>& faces,
                                                                     const ON_3dVector& dir, double distance, bool bothSides,
                                                                     bool solid, std::string* why)
{
    std::vector<std::pair<std::unique_ptr<ON_Brep>, ObjectId>> out;
    const double tol = doc.absoluteTolerance();
    ON_3dVector v = distance * dir;
    const ON_3dVector shift = bothSides ? -v : ON_3dVector::ZeroVector;
    if (bothSides) v *= 2;
    for (auto& s : sources(doc, objects, faces)) {
        if (bothSides) s.brep->Translate(shift);
        std::string reason;
        if (auto b = extrudeSurface(*s.brep, v, solid, tol, reason)) out.push_back({std::move(b), s.from});
        else if (why && why->empty()) *why = reason;
    }
    return out;
}

}  // namespace

Prompt ExtrudeSrfCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        if (m_faceMode) {
            p.text = "Select faces to extrude. Press Enter when done";
            p.pickFaces = true;
        } else {
            p.text = "Select surfaces to extrude. Press Enter when done";
            p.selectObjects = true;
        }
        return p;
    case Stage::Boundary:
        p.text = "Boundary to extrude to (a surface, polysurface or solid). Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Path:
        p.text = "Path curve (click near the end it starts from)";
        p.pickCurve = true;
        p.options = {{"Solid", s_solid ? "Yes" : "No"}};
        return p;
    case Stage::Distance:
        p.text = "Extrusion distance";
        p.constrainTo = ON_Line(m_base, m_base + m_dir);
        p.options = {{"Direction", {}}, {"BothSides", m_bothSides ? "Yes" : "No"}, {"Solid", s_solid ? "Yes" : "No"}};
        if (!m_faceMode) p.options.push_back({"DeleteInput", m_deleteInput ? "Yes" : "No"});
        return p;
    case Stage::DirFrom:
        p.text = "Base point of the direction";
        return p;
    case Stage::DirTo:
        p.text = "End point of the direction";
        return p;
    }
    return p;
}

Step ExtrudeSrfCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    m_faceMode = a.find("face") != std::string::npos;
    m_toBoundary = m_faceMode && a.find("toboundary") != std::string::npos;
    m_alongCurve = m_faceMode && a.find("alongcurve") != std::string::npos;
    if (m_faceMode) {
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    if (!ctx.doc.selected().empty()) return takeObjects(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step ExtrudeSrfCommand::takeObjects(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_objects.clear();
    size_t closed = 0;
    for (ObjectId id : ids)
        if (const ON_Brep* b = brepOf(ctx.doc, id)) {
            if (b->IsSolid()) ++closed;
            else m_objects.push_back(id);
        }
    if (m_objects.empty())
        return {Step::State::Cancelled, {}, closed ? "Closed solids cannot be extruded; select open surfaces." : "No surfaces selected."};
    return toDistance(ctx);
}

Step ExtrudeSrfCommand::toDistance(CommandContext& ctx)
{
    // Direction: a flat input's own normal, otherwise the construction plane's; distances are measured
    // from the middle of the first input.
    std::vector<ObjectId> firstObject;
    std::vector<std::pair<ObjectId, int>> firstFace;
    if (m_faceMode) firstFace.push_back(m_faces.front());
    else firstObject.push_back(m_objects.front());
    auto src = sources(ctx.doc, firstObject, firstFace);
    m_dir = ctx.cplane.zaxis;
    if (!src.empty()) {
        if (auto n = planarNormal(*src[0].brep, ctx.doc.absoluteTolerance())) m_dir = *n;
        m_base = src[0].brep->BoundingBox().Center();
    }
    m_stage = Stage::Distance;
    return cont(prompt());
}

Step ExtrudeSrfCommand::make(CommandContext& ctx, double distance)
{
    if (std::abs(distance) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The distance must not be zero.");
    std::string why;
    auto breps = extrusions(ctx.doc, m_objects, m_faces, m_dir, distance, m_bothSides, s_solid, &why);
    if (breps.empty()) return cont(prompt(), "Nothing could be extruded." + (why.empty() ? std::string() : " " + why));
    std::vector<ObjectId> made;
    std::vector<const ON_Brep*> kinds;  // what was made, for the closing line (batch 28B)
    for (const auto& [b, from] : breps) {
        const Object* src = ctx.doc.find(from);
        const ON_Plane frame = src->frame;
        if (ObjectId id = ctx.doc.add(*b, src->layer, &frame)) {
            made.push_back(id);
            kinds.push_back(b.get());
        }
    }
    if (m_deleteInput && !m_faceMode)
        for (ObjectId id : m_objects) ctx.doc.remove(id);
    ctx.doc.setSelection(made);
    std::string msg = brepsMadeText(kinds);
    if (made.size() < m_objects.size() + m_faces.size() && !why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Step ExtrudeSrfCommand::makeToBoundary(CommandContext& ctx, ObjectId boundary)
{
    const ON_Brep* edge = brepOf(ctx.doc, boundary);
    if (!edge) return {Step::State::Cancelled, {}, {}};
    const ON_Brep stop(*edge);  // a copy: adding solids may move the document's objects
    std::string why;
    std::vector<ObjectId> made;
    std::vector<const ON_Brep*> kinds;
    std::vector<std::unique_ptr<ON_Brep>> keep;  // what `kinds` points at
    for (auto& s : sources(ctx.doc, {}, m_faces)) {
        std::string w;
        auto b = extrudeToBoundary(*s.brep, stop, ctx.doc.absoluteTolerance(), w);
        if (!b) {
            if (why.empty()) why = w;
            continue;
        }
        const Object* src = ctx.doc.find(s.from);
        const ON_Plane frame = src->frame;
        if (ObjectId id = ctx.doc.add(*b, src->layer, &frame)) {
            made.push_back(id);
            kinds.push_back(b.get());
            keep.push_back(std::move(b));
        }
    }
    ctx.doc.clearSelection();
    if (made.empty()) return {Step::State::Done, {}, why + " Nothing was made."};
    ctx.doc.setSelection(made);
    std::string msg = brepsMadeText(kinds);
    if (made.size() < m_faces.size()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Step ExtrudeSrfCommand::makeAlong(CommandContext& ctx, ObjectId pathId, const ON_3dPoint& clicked)
{
    const Object* po = ctx.doc.find(pathId);
    const ON_Curve* pc = po ? ON_Curve::Cast(po->geometry.get()) : nullptr;
    if (!pc) return cont(prompt(), "Pick a curve.");
    const std::unique_ptr<ON_Curve> path(pc->DuplicateCurve());  // a copy: adding solids may move the document's objects
    // Clicked nearer its end: the path runs from there (as ExtrudeSrfAlongCrv).
    if (clicked.IsValid() && !path->IsClosed() && clicked.DistanceTo(path->PointAtEnd()) < clicked.DistanceTo(path->PointAtStart())) path->Reverse();
    std::string why;
    std::vector<ObjectId> made;
    std::vector<const ON_Brep*> kinds;
    std::vector<std::unique_ptr<ON_Brep>> keep;  // what `kinds` points at
    for (auto& s : sources(ctx.doc, {}, m_faces)) {
        std::string w;
        auto b = extrudeSurfaceAlong(*s.brep, *path, s_solid, ctx.doc.absoluteTolerance(), w);
        if (!b) {
            if (why.empty()) why = w;
            continue;
        }
        const Object* src = ctx.doc.find(s.from);
        const ON_Plane frame = src->frame;
        if (ObjectId id = ctx.doc.add(*b, src->layer, &frame)) {
            made.push_back(id);
            kinds.push_back(b.get());
            keep.push_back(std::move(b));
        }
    }
    if (made.empty()) return {Step::State::Done, {}, why + " Nothing was made."};
    ctx.doc.setSelection(made);
    std::string msg = brepsMadeText(kinds);
    if (made.size() < m_faces.size()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Step ExtrudeSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (m_faceMode) {
            if (in.kind == Input::Kind::Face) {
                if (!in.object || !brepOf(ctx.doc, in.object)) return cont(prompt());
                const auto key = std::make_pair(ObjectId(in.object), in.part);
                auto it = std::find(m_faces.begin(), m_faces.end(), key);
                if (it == m_faces.end()) m_faces.push_back(key);
                else m_faces.erase(it);
                return cont(prompt());
            }
            if (in.kind == Input::Kind::Enter) {
                if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
                if (m_toBoundary) {
                    ctx.doc.clearSelection();
                    m_stage = Stage::Boundary;
                    return cont(prompt());
                }
                if (m_alongCurve) {
                    m_stage = Stage::Path;
                    return cont(prompt());
                }
                return toDistance(ctx);
            }
            return cont(prompt(), "Click faces, then press Enter.");
        }
        if (in.kind == Input::Kind::Enter) return takeObjects(ctx, ctx.doc.selected());
        return cont(prompt(), "Select surfaces in a viewport, then press Enter.");
    }
    if (m_stage == Stage::Path) {
        if (in.kind == Input::Kind::Text && isOption(in.text, "solid")) {
            s_solid = !s_solid;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Curve && in.object) return makeAlong(ctx, in.object, in.point);
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        return cont(prompt(), "Pick the path curve.");
    }
    if (m_stage == Stage::Boundary) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select the boundary in a viewport, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (brepOf(ctx.doc, id)) return makeToBoundary(ctx, id);
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else if (in.kind == Input::Kind::Text) {
        if (m_stage == Stage::Distance) {
            if (isOption(in.text, "direction")) {
                m_stage = Stage::DirFrom;
                return cont(prompt());
            }
            if (isOption(in.text, "bothsides")) {
                m_bothSides = !m_bothSides;
                return cont(prompt());
            }
            if (isOption(in.text, "solid")) {
                s_solid = !s_solid;
                return cont(prompt());
            }
            if (!m_faceMode && isOption(in.text, "deleteinput")) {
                m_deleteInput = !m_deleteInput;
                return cont(prompt());
            }
            if (auto n = parseNumber(in.text)) return make(ctx, *n);
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    } else {
        return cont(prompt());
    }

    switch (m_stage) {
    case Stage::Select:
    case Stage::Boundary:
    case Stage::Path: break;
    case Stage::Distance: return make(ctx, distanceTo(*point));
    case Stage::DirFrom:
        m_dirFrom = *point;
        m_stage = Stage::DirTo;
        return cont(prompt());
    case Stage::DirTo: {
        ON_3dVector d = *point - m_dirFrom;
        if (point->DistanceTo(m_dirFrom) <= ctx.doc.absoluteTolerance() || !d.Unitize())
            return cont(prompt(), "The direction needs two different points.");
        m_dir = d;
        m_stage = Stage::Distance;
        return cont(prompt());
    }
    }
    return cont(prompt());
}

Preview ExtrudeSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if ((m_stage == Stage::Select || m_stage == Stage::Boundary || m_stage == Stage::Path) && m_faceMode) {
        // The chosen faces' outlines, highlighted.
        for (const auto& [id, fi] : m_faces)
            if (const ON_Brep* b = brepOf(ctx.doc, id); b && fi >= 0 && fi < b->m_F.Count()) {
                std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
                if (!one) continue;
                for (int i = 0; i < one->m_E.Count(); ++i)
                    if (ON_Curve* c = one->m_E[i].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
            }
        pv.highlight = true;
        return pv;
    }
    if (!cursor.IsValid()) return pv;
    if (m_stage == Stage::DirTo) {
        pv.markers = {m_dirFrom};
        pv.guides = {{m_dirFrom, cursor}};
        return pv;
    }
    if (m_stage != Stage::Distance) return pv;
    const double d = distanceTo(cursor);
    if (std::abs(d) <= ctx.doc.absoluteTolerance()) return pv;
    for (const auto& [b, from] : extrusions(ctx.doc, m_objects, m_faces, m_dir, d, m_bothSides, s_solid, nullptr))
        for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    pv.guides = {{m_base, m_base + d * m_dir}};
    pv.readout = lengthText(ctx.doc, std::abs(d));
    return pv;
}

}  // namespace dn

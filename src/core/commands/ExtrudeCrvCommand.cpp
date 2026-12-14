// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtrudeCrvCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Cutting.h"
#include "core/History.h"
#include "core/SolidOrientation.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

std::string num(double v)
{
    if (std::abs(v) < 1e-9) v = 0;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

// The normal's largest part positive: 1,0,0 rather than -1,0,0.
ON_3dVector largestPositive(ON_3dVector n)
{
    const double big = std::abs(n.x) >= std::abs(n.y) && std::abs(n.x) >= std::abs(n.z) ? n.x : std::abs(n.y) >= std::abs(n.z) ? n.y : n.z;
    return big < 0 ? -n : n;
}

// What to do instead when a curve's plane runs along the direction: extrude along the plane's normal.
std::string flatMessage(ON_3dVector n, double distance, bool solid, bool bothSides)
{
    n = largestPositive(n);
    const std::string to = num(n.x) + "," + num(n.y) + "," + num(n.z);
    return "The extrusion direction lies in the curve's plane, so it would only sweep flat; nothing was made from that curve. "
           "Give a direction off its plane with the Direction option (two points), for example along the plane's normal: "
           "ExtrudeCrv " + std::string(solid ? "Solid=Yes " : "") + (bothSides ? "BothSides=Yes " : "") + "Direction 0,0,0 " + to + " " +
           num(std::abs(distance) > 0 ? std::abs(distance) : 10) + ".";
}

// The breps for these curves at this distance (both sides: centred on the curve), each with the index of
// the curve it comes from. With `solid`, closed planar curves are first made into flat faces as PlanarSrf
// would (curves inside one another in a plane become holes), and each face is extruded into a solid.
std::vector<std::pair<std::unique_ptr<ON_Brep>, size_t>> extrusions(const std::vector<const ON_Curve*>& curvesIn, double tol,
                                                                   const ON_3dVector& dir, double distance, bool bothSides,
                                                                   bool solid, std::vector<std::string>* why, bool split = true)
{
    std::vector<std::pair<std::unique_ptr<ON_Brep>, size_t>> out;
    // SplitAtTangents=No (batch 19): segments meeting smoothly make one face.
    std::vector<std::unique_ptr<ON_Curve>> merged;
    std::vector<const ON_Curve*> curves = curvesIn;
    if (!split)
        for (auto& c : curves)
            if (c) {
                merged.push_back(mergeTangentSegments(*c, tol));
                c = merged.back().get();
            }
    ON_3dVector v = distance * dir;
    const ON_3dVector shift = bothSides ? -v : ON_3dVector::ZeroVector;
    if (bothSides) v *= 2;
    auto note = [&](const std::string& reason) {
        if (why && !reason.empty() && std::find(why->begin(), why->end(), reason) == why->end()) why->push_back(reason);
    };
    std::vector<const ON_Curve*> faceCurves;  // closed, planar, not edge-on to the direction
    std::vector<size_t> faceIndex;
    for (size_t i = 0; i < curves.size(); ++i) {
        const ON_Curve* c = curves[i];
        if (!c) continue;
        // Batch 28B: a flat curve whose plane runs along the direction would only sweep flat over its own plane;
        // nothing is made from it, and the message gives a direction that works (its plane's normal).
        if (ON_3dVector n; extrudesFlat(*c, dir, tol, &n)) {
            note(flatMessage(n, distance, solid, bothSides));
            continue;
        }
        ON_Plane plane;
        if (solid && c->IsClosed() && c->IsPlanar(&plane, tol) && std::abs(plane.zaxis * dir) > 1e-9) {
            faceCurves.push_back(c);
            faceIndex.push_back(i);
            continue;
        }
        std::unique_ptr<ON_Curve> start(c->DuplicateCurve());
        start->Translate(shift);
        std::string reason;
        auto b = extrudeCurve(*start, v, solid, tol, reason);
        note(reason);
        if (b) out.push_back({std::move(b), i});
    }
    if (!faceCurves.empty()) {
        PlanarSurfaces faces = planarSurfaces(faceCurves, dir, tol);
        for (size_t k = 0; k < faces.breps.size(); ++k) {
            ON_Brep& f = *faces.breps[k];
            f.Translate(shift);
            if (auto b = extrudeBrep(f, v, tol)) out.push_back({std::move(b), faceIndex[faces.outer[k]]});
        }
    }
    return out;
}

std::vector<std::pair<std::unique_ptr<ON_Brep>, size_t>> extrusions(const Document& doc, const std::vector<ObjectId>& ids,
                                                                   const ON_3dVector& dir, double distance, bool bothSides,
                                                                   bool solid, std::vector<std::string>* why, bool split = true)
{
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        curves.push_back(o ? ON_Curve::Cast(o->geometry.get()) : nullptr);
    }
    return extrusions(curves, doc.absoluteTolerance(), dir, distance, bothSides, solid, why, split);
}

}  // namespace

// ToBoundary (batch 19): each curve extruded along `dir` (towards the boundary, whichever side it is on) and cut off
// where it meets the boundary surfaces; the piece at the curve is kept. Empty, with `why`, when it does not reach them.
std::vector<std::pair<std::unique_ptr<ON_Brep>, size_t>> extrusionsToBoundary(const std::vector<const ON_Curve*>& curvesIn,
                                                                             const std::vector<const ON_Brep*>& boundary,
                                                                             const ON_3dVector& dir, bool split, double tol,
                                                                             std::string& why)
{
    std::vector<std::pair<std::unique_ptr<ON_Brep>, size_t>> out;
    ON_BoundingBox box;
    for (const ON_Brep* b : boundary) box.Union(b->BoundingBox());
    for (const ON_Curve* c : curvesIn)
        if (c) box.Union(c->BoundingBox());
    if (!box.IsValid() || boundary.empty()) {
        why = "Select surfaces to extrude to.";
        return out;
    }
    const double far = 2 * box.Diagonal().Length() + 1;
    std::vector<const ON_Geometry*> cutters(boundary.begin(), boundary.end());
    for (size_t i = 0; i < curvesIn.size(); ++i) {
        const ON_Curve* c0 = curvesIn[i];
        if (!c0) continue;
        std::unique_ptr<ON_Curve> m = split ? std::unique_ptr<ON_Curve>(c0->DuplicateCurve()) : mergeTangentSegments(*c0, tol);
        bool done = false;
        // Towards the boundary first: the side its middle lies on.
        const double side = (box.Center() - c0->PointAt(c0->Domain().Mid())) * dir >= 0 ? 1.0 : -1.0;
        for (double sense : {side, -side}) {
            std::string w;
            auto ext = extrudeCurve(*m, sense * far * dir, false, tol, w);
            if (!ext) continue;
            BrepPieces p = cutBrep(*ext, cutters, dir, tol);
            if (!p.cut || p.regions < 2) continue;
            const ON_3dPoint near = m->PointAt(m->Domain().Mid()) + sense * std::max(10 * tol, 1e-4 * far) * dir;
            const int r = regionAt(p, -1, near);
            if (r < 0) continue;
            if (auto piece = regionBrep(p, r)) {
                out.push_back({std::move(piece), i});
                done = true;
                break;
            }
        }
        if (!done && why.empty()) why = "A curve's extrusion does not reach the boundary.";
    }
    return out;
}

namespace {

// History (docs/commands/history.md): the extrusions again from the curves as they are now, in the order made.
std::vector<std::unique_ptr<ON_Geometry>> extrudeAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                       double tol, std::string& why)
{
    std::vector<const ON_Curve*> curves;
    for (const ON_Geometry* g : parents) curves.push_back(ON_Curve::Cast(g));
    std::vector<std::string> reasons;
    ON_3dVector dir = r.point("dir") - ON_3dPoint::Origin;
    std::vector<std::unique_ptr<ON_Geometry>> out;
    for (auto& [b, i] : extrusions(curves, tol, dir, r.value("distance"), r.value("bothSides") != 0, r.value("solid") != 0, &reasons,
                                   r.value("split", 1) != 0)) {
        if (b) orientSolidOutward(*b);  // card 35L-B: solids made again face out too
        out.push_back(std::move(b));
    }
    if (out.empty() && !reasons.empty()) why = reasons[0];
    return out;
}

}  // namespace

ExtrudeCrvCommand::ExtrudeCrvCommand() = default;

Prompt ExtrudeCrvCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select curves to extrude. Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Distance:
        p.text = "Extrusion distance";
        p.constrainTo = ON_Line(m_base, m_base + m_dir);
        p.options = {{"Direction", {}},
                     {"BothSides", m_bothSides ? "Yes" : "No"},
                     {"Solid", m_solid ? "Yes" : "No"},
                     {"DeleteInput", m_deleteInput ? "Yes" : "No"},
                     {"ToBoundary", {}},
                     {"SplitAtTangents", m_splitAtTangents ? "Yes" : "No"},
                     {"SetBasePoint", {}}};
        return p;
    case Stage::Boundary:
        p.text = "Select boundary surfaces or polysurfaces. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSurfaces | SelectPolysurfaces;
        return p;
    case Stage::BasePoint:
        p.text = "Base point";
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

Step ExtrudeCrvCommand::takeCurves(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_curves.clear();
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
    if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
    m_dir = ctx.cplane.zaxis;
    m_base = ON_Curve::Cast(ctx.doc.find(m_curves[0])->geometry.get())->PointAtStart();
    m_stage = Stage::Distance;
    // Card 39B2 (docs/commands/batch39_plan.md): curves standing on the construction plane (a gable's section drawn in
    // the YZ plane, seen from Top) would only sweep flat along its normal, and a typed distance made nothing and asked
    // again. When they all lie in one plane that the construction plane's normal runs along, the extrusion goes along
    // that plane's normal instead, and the prompt says so (Direction still gives another).
    ON_3dVector common = ON_3dVector::ZeroVector;
    bool allFlat = true;
    for (ObjectId id : m_curves) {
        ON_3dVector n;
        if (!extrudesFlat(*ON_Curve::Cast(ctx.doc.find(id)->geometry.get()), m_dir, ctx.doc.absoluteTolerance(), &n) ||
            (!common.IsZero() && std::abs(common * n) < 1 - 1e-9)) {
            allFlat = false;
            break;
        }
        if (common.IsZero()) common = n;
    }
    if (allFlat && common.Unitize()) {
        m_dir = largestPositive(common);
        return cont(prompt(), "The curve stands on the construction plane (its plane runs along the plane's normal), so it is "
                              "extruded along its own plane's normal " + num(m_dir.x) + "," + num(m_dir.y) + "," + num(m_dir.z) +
                              " (a negative distance goes the other way; the Direction option gives another direction).");
    }
    return cont(prompt());
}

Step ExtrudeCrvCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return takeCurves(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step ExtrudeCrvCommand::make(CommandContext& ctx, double distance)
{
    if (std::abs(distance) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The distance must not be zero.");
    std::vector<std::string> why;
    auto breps = extrusions(ctx.doc, m_curves, m_dir, distance, m_bothSides, m_solid, &why, m_splitAtTangents);
    size_t made = 0;
    std::vector<ObjectId> ids;
    std::vector<SolidOrientation> oriented;  // card 35L-B: solids turned outward when they came out inward
    for (const auto& [b, i] : breps) {
        oriented.push_back(orientSolidOutward(*b));
        const Object* src = ctx.doc.find(m_curves[i]);  // the surface takes its (outer) curve's direction
        const ON_Plane frame = src->frame;
        ids.push_back(ctx.doc.add(*b, src->layer, &frame));
        if (ids.back()) ++made;
    }
    std::vector<const ON_Brep*> all;
    for (const auto& [b, i] : breps) all.push_back(b.get());
    std::string msg = brepsMadeText(all) + orientationNote(oriented);
    HistoryRecord h;  // docs/commands/history.md
    h.command = "ExtrudeCrv";
    h.values = {{"distance", distance}, {"bothSides", m_bothSides ? 1 : 0}, {"solid", m_solid ? 1 : 0},
                {"split", m_splitAtTangents ? 1 : 0}};
    h.points["dir"] = ON_3dPoint::Origin + m_dir;
    if (!m_deleteInput && made && recordHistory(ctx.doc, ids, m_curves, h)) msg += " History recorded.";
    for (const std::string& w : why) msg += " " + w;
    if (!made) {
        // Every curve lay flat along the direction (batch 28B): nothing made, still asking, so Direction can be given.
        if (!why.empty() && why[0].rfind("The extrusion direction lies in the curve's plane", 0) == 0) return cont(prompt(), why[0]);
        return {Step::State::Cancelled, {}, "No surface could be made." + (why.empty() ? std::string() : " " + why[0])};
    }
    if (m_deleteInput)
        for (ObjectId id : m_curves) ctx.doc.remove(id);
    return {Step::State::Done, {}, msg};
}

Step ExtrudeCrvCommand::toBoundary(CommandContext& ctx)
{
    std::vector<const ON_Brep*> boundary;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end())
            if (const auto* b = ON_Brep::Cast(o->geometry.get())) boundary.push_back(b);
    if (boundary.empty()) return cont(prompt(), "Select surfaces or polysurfaces to extrude to.");
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : m_curves) curves.push_back(ON_Curve::Cast(ctx.doc.find(id)->geometry.get()));
    std::string why;
    auto breps = extrusionsToBoundary(curves, boundary, m_dir, m_splitAtTangents, ctx.doc.absoluteTolerance(), why);
    if (breps.empty()) {
        m_stage = Stage::Distance;
        ctx.doc.clearSelection();
        return cont(prompt(), why.empty() ? "The extrusion does not reach the boundary." : why);
    }
    std::vector<const ON_Brep*> made;
    for (const auto& [b, i] : breps) {
        const Object* src = ctx.doc.find(m_curves[i]);
        const ON_Plane frame = src->frame;
        if (ctx.doc.add(*b, src->layer, &frame)) made.push_back(b.get());
    }
    ctx.doc.clearSelection();
    if (m_deleteInput)
        for (const auto& [b, i] : breps) ctx.doc.remove(m_curves[i]);
    std::string msg = brepsMadeText(made);
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Step ExtrudeCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) return takeCurves(ctx, ctx.doc.selected());
        return cont(prompt(), "Select curves in a viewport, then press Enter.");
    }
    if (m_stage == Stage::Boundary) {
        if (in.kind == Input::Kind::Enter) return toBoundary(ctx);
        return cont(prompt(), "Select the boundary in a viewport, then press Enter.");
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
                m_solid = !m_solid;
                return cont(prompt());
            }
            if (isOption(in.text, "deleteinput")) {
                m_deleteInput = !m_deleteInput;
                return cont(prompt());
            }
            if (isOption(in.text, "splitattangents")) {
                m_splitAtTangents = !m_splitAtTangents;
                return cont(prompt());
            }
            if (isOption(in.text, "toboundary")) {
                ctx.doc.clearSelection();
                m_stage = Stage::Boundary;
                return cont(prompt());
            }
            if (isOption(in.text, "setbasepoint")) {
                m_stage = Stage::BasePoint;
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
    case Stage::Select: break;
    case Stage::Distance: return make(ctx, distanceTo(*point));
    case Stage::DirFrom:
        m_dirFrom = *point;
        m_stage = Stage::DirTo;
        return cont(prompt());
    case Stage::Boundary: break;
    case Stage::BasePoint:
        m_base = *point;  // distances are measured from here, along the direction
        m_stage = Stage::Distance;
        return cont(prompt());
    case Stage::DirTo: {
        ON_3dVector d = *point - m_dirFrom;
        if (!d.Unitize() || point->DistanceTo(m_dirFrom) <= ctx.doc.absoluteTolerance())
            return cont(prompt(), "The direction needs two different points.");
        m_dir = d;
        m_stage = Stage::Distance;
        return cont(prompt());
    }
    }
    return cont(prompt());
}

Preview ExtrudeCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid()) return pv;
    if (m_stage == Stage::DirTo) {
        pv.markers = {m_dirFrom};
        pv.guides = {{m_dirFrom, cursor}};
        return pv;
    }
    if (m_stage != Stage::Distance) return pv;
    const double d = distanceTo(cursor);
    if (std::abs(d) <= ctx.doc.absoluteTolerance()) return pv;
    for (const auto& [b, i] : extrusions(ctx.doc, m_curves, m_dir, d, m_bothSides, m_solid, nullptr, m_splitAtTangents))
        for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    pv.guides = {{m_base, m_base + d * m_dir}};
    pv.readout = lengthText(ctx.doc, std::abs(d));
    return pv;
}

}  // namespace dn

DN_HISTORY("ExtrudeCrv", dn::extrudeAgain)

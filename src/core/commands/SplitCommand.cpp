// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SplitCommand.h"

#include <algorithm>
#include <cctype>
#include <memory>

#include "core/CurveTools.h"
#include "core/Cutting.h"
#include "core/PointInput.h"
#include "core/SplitIso.h"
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

int s_isoDir = 0;  // Isocurve Direction: 0 U, 1 V, 2 Both; kept while the program runs
const char* isoDirName() { return s_isoDir == 0 ? "U" : s_isoDir == 1 ? "V" : "Both"; }

std::string objects(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

bool splittable(const ON_Geometry* g) { return ON_Curve::Cast(g) || ON_Brep::Cast(g); }
bool cutting(const ON_Geometry* g) { return ON_Curve::Cast(g) || ON_Brep::Cast(g) || ON_Point::Cast(g); }

}  // namespace

Prompt SplitCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Curves:
        p.text = "Select curves, surfaces or polysurfaces to split. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Cutters:
        p.text = "Select cutting objects. Press Enter when done (Enter alone: all other objects)";
        p.selectObjects = true;
        p.options = {{"Point", {}}, {"Isocurve", {}}};
        break;
    case Stage::IsoFace:
        p.text = "Select a surface, or a face of a polysurface, to split at isocurves";
        p.pickFaces = true;
        break;
    case Stage::IsoPoints:
        p.text = m_iso.empty() ? "Point on the surface to split at" : "Point on the surface to split at. Press Enter when done";
        // A plain point prompt (so object snaps work); the window gives the cursor's point on the face.
        p.hoverFace = std::make_pair(std::uint64_t(m_isoObject), m_isoFace);
        p.options = {{"Direction", isoDirName()}, {"Toggle", {}}};
        if (!m_iso.empty()) p.options.push_back({"Undo", {}});
        break;
    case Stage::Points:
        p.text = m_points.empty() ? "Point on curve to split at" : "Point on curve to split at. Press Enter when done";
        break;
    }
    return p;
}

Step SplitCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (a.find("isocurve") != std::string::npos) {
        ctx.doc.clearSelection();
        m_stage = Stage::IsoFace;
        return cont(prompt());
    }
    if (!ctx.doc.selected().empty()) return takeCurves(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step SplitCommand::takeCurves(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_targets.clear();
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && splittable(o->geometry.get())) m_targets.push_back(id);
    if (m_targets.empty()) return {Step::State::Cancelled, {}, "No curves or surfaces selected."};
    ctx.doc.clearSelection();  // the next selection is the cutters
    m_stage = Stage::Cutters;
    return cont(prompt());
}

Step SplitCommand::split(CommandContext& ctx, const std::vector<ObjectId>& cutterIds)
{
    const double tol = ctx.doc.absoluteTolerance();
    // Work out every cut first, from the objects as they are now: splitting one must not change what
    // cuts the next (its later pieces would otherwise no longer count as cutters).
    std::vector<std::shared_ptr<const ON_Geometry>> cutterGeometry;  // kept alive while cutting
    std::vector<ObjectId> cutterOf;
    for (ObjectId k : cutterIds)
        if (const Object* co = ctx.doc.find(k); co && cutting(co->geometry.get())) {
            cutterGeometry.push_back(co->geometry);
            cutterOf.push_back(k);
        }
    struct Plan {
        ObjectId id;
        int layer;
        std::vector<std::unique_ptr<ON_Geometry>> pieces;
        ON_Plane frame;  // the object's direction, kept by every piece
    };
    std::vector<Plan> plans;
    std::string why;
    for (ObjectId id : m_targets) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        std::vector<const ON_Geometry*> cutters;
        for (size_t i = 0; i < cutterOf.size(); ++i)
            if (cutterOf[i] != id) cutters.push_back(cutterGeometry[i].get());  // not by itself
        Plan plan{id, o->layer, {}, o->frame};
        if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
            std::vector<double> cuts;
            if (m_stage == Stage::Points)
                for (const ON_3dPoint& p : m_points) cuts.push_back(positionNear(*c, p, tol));
            else
                cuts = curveCutPositions(*c, cutters, tol);
            for (auto& piece : splitCurve(*c, cuts, tol)) plan.pieces.push_back(std::move(piece));
        } else if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get())) {
            BrepPieces bp = cutBrep(*b, cutters, ctx.cplane.zaxis, tol);
            if (!bp.whole) {
                if (why.empty()) why = bp.warning;
                continue;
            }
            if (bp.regions < 2) {
                if (bp.cut && why.empty()) why = "The cut must run from edge to edge, or close on itself.";
                continue;
            }
            for (int r = 0; r < bp.regions; ++r)
                if (auto piece = regionBrep(bp, r)) plan.pieces.push_back(std::move(piece));
        }
        if (plan.pieces.size() >= 2 || (plan.pieces.size() == 1 && ON_Curve::Cast(o->geometry.get()))) plans.push_back(std::move(plan));
    }
    // Then apply them.
    std::vector<ObjectId> made;
    size_t splitCount = 0;
    for (Plan& p : plans) {
        if (!ctx.doc.replace(p.id, *p.pieces[0])) continue;
        made.push_back(p.id);
        for (size_t i = 1; i < p.pieces.size(); ++i)
            if (ObjectId nid = ctx.doc.add(*p.pieces[i], p.layer, &p.frame)) made.push_back(nid);
        ++splitCount;
    }
    ctx.doc.setSelection(made);
    if (!splitCount) return {Step::State::Done, {}, "Nothing was split: " + (why.empty() ? std::string("no intersections.") : why)};
    std::string msg = objects(splitCount) + " split into " + std::to_string(made.size()) + " pieces.";
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

std::vector<IsoLine> SplitCommand::linesAt(const CommandContext& ctx, const ON_3dPoint& p) const
{
    std::vector<IsoLine> out;
    const Object* o = ctx.doc.find(m_isoObject);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || m_isoFace < 0 || m_isoFace >= b->m_F.Count() || !p.IsValid()) return out;
    double u = 0, v = 0;
    nearestOnSurface(*b->m_F[m_isoFace].SurfaceOf(), p, u, v);
    if (s_isoDir != 1) out.push_back({0, u});
    if (s_isoDir != 0) out.push_back({1, v});
    return out;
}

Step SplitCommand::splitIso(CommandContext& ctx)
{
    const Object* o = ctx.doc.find(m_isoObject);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b) return {Step::State::Cancelled, {}, {}};
    std::vector<IsoLine> lines;
    for (const auto& click : m_iso) lines.insert(lines.end(), click.begin(), click.end());
    IsoSplit r = splitAtIsoLines(*b, m_isoFace, lines, ctx.doc.absoluteTolerance());
    if (r.whole) {
        const int before = b->m_F.Count(), after = r.whole->m_F.Count();
        if (!ctx.doc.replace(m_isoObject, *r.whole)) return {Step::State::Done, {}, "The divided polysurface is not valid."};
        ctx.doc.setSelection({m_isoObject});
        return {Step::State::Done, {}, "Face divided: " + std::to_string(before) + " faces became " + std::to_string(after) + "."};
    }
    if (r.pieces.empty()) return {Step::State::Done, {}, "Nothing was split: " + r.why};
    const int layer = o->layer;
    const ON_Plane frame = o->frame;
    std::vector<ObjectId> made;
    if (!ctx.doc.replace(m_isoObject, *r.pieces[0])) return {Step::State::Done, {}, "The pieces are not valid."};
    made.push_back(m_isoObject);
    for (size_t i = 1; i < r.pieces.size(); ++i)
        if (ObjectId id = ctx.doc.add(*r.pieces[i], layer, &frame)) made.push_back(id);
    ctx.doc.setSelection(made);
    if (made.size() == 1) return {Step::State::Done, {}, "The surface's seam was moved to the cut (one cut through a closed surface)."};
    return {Step::State::Done, {}, "Surface split into " + std::to_string(made.size()) + " pieces."};
}

Step SplitCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Curves:
        if (in.kind == Input::Kind::Enter) return takeCurves(ctx, ctx.doc.selected());
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    case Stage::Cutters: {
        if (in.kind == Input::Kind::Text && isOption(in.text, "point")) {
            if (m_targets.size() != 1 || !ON_Curve::Cast(ctx.doc.find(m_targets[0])->geometry.get()))
                return cont(prompt(), "Point works on one curve; select only one curve to split.");
            ctx.doc.clearSelection();
            m_stage = Stage::Points;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && isOption(in.text, "isocurve")) {
            ctx.doc.clearSelection();
            m_stage = Stage::IsoFace;
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select cutting objects in a viewport, then press Enter.");
        std::vector<ObjectId> cutters = ctx.doc.selected();
        if (cutters.empty())  // Enter alone: every other visible curve cuts
            for (const Object& o : ctx.doc.objects())
                if (ctx.doc.isSelectable(o)) cutters.push_back(o.id);
        return split(ctx, cutters);
    }
    case Stage::IsoFace: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const Object* o = in.kind == Input::Kind::Face && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
        if (!o || !ON_Brep::Cast(o->geometry.get())) return cont(prompt(), "Click a surface or a face of a polysurface.");
        m_isoObject = ObjectId(in.object);
        m_isoFace = in.part;
        m_stage = Stage::IsoPoints;
        return cont(prompt());
    }
    case Stage::IsoPoints: {
        if (in.kind == Input::Kind::Enter) {
            if (m_iso.empty()) return {Step::State::Cancelled, {}, {}};
            return splitIso(ctx);
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "direction")) {
                s_isoDir = (s_isoDir + 1) % 3;
                return cont(prompt());
            }
            if (isOption(in.text, "toggle")) {
                if (s_isoDir != 2) s_isoDir = 1 - s_isoDir;
                return cont(prompt());
            }
            if (isOption(in.text, "undo")) {
                if (!m_iso.empty()) m_iso.pop_back();
                return cont(prompt());
            }
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        } else if (in.kind == Input::Kind::Face) {
            if (ObjectId(in.object) != m_isoObject || in.part != m_isoFace) return cont(prompt(), "Click on the chosen surface.");
            p = in.point;
        } else if (in.kind == Input::Kind::Point) {
            p = in.point;
        }
        if (!p) return cont(prompt(), "Click on the surface where to split.");
        auto lines = linesAt(ctx, *p);
        if (lines.empty()) return cont(prompt());
        m_iso.push_back(std::move(lines));
        return cont(prompt());
    }
    case Stage::Points: {
        if (in.kind == Input::Kind::Enter) {
            if (m_points.empty()) return {Step::State::Cancelled, {}, {}};
            return split(ctx, {});
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick a point on the curve.");
        m_points.push_back(*p);
        return cont(prompt());
    }
    }
    return cont(prompt());
}

Preview SplitCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    pv.markers = m_points;
    if (m_stage != Stage::IsoPoints) return pv;
    // The lines chosen so far and the one(s) under the cursor.
    const Object* o = ctx.doc.find(m_isoObject);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || m_isoFace < 0 || m_isoFace >= b->m_F.Count()) return pv;
    std::vector<IsoLine> lines;
    for (const auto& click : m_iso) lines.insert(lines.end(), click.begin(), click.end());
    for (const IsoLine& l : linesAt(ctx, cursor)) lines.push_back(l);
    for (const IsoLine& l : lines)
        for (auto& c : isoCurves(b->m_F[m_isoFace], l)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    pv.highlight = true;
    return pv;
}

}  // namespace dn

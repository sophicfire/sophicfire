// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtrudeVariantCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CurveEdit.h"
#include "core/CurveMath.h"
#include "core/ExtrudeVariants.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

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

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// Kept while the program runs: the draft angle, and Solid for curves and for surfaces (one per kind).
double& draftAngle()
{
    static double a = 5;
    return a;
}
bool& solidFor(ExtrudeVariantCommand::Kind k, bool surfaces)
{
    static bool s[2][3] = {{false, false, false}, {true, true, true}};
    return s[surfaces ? 1 : 0][int(k)];
}

const char* nameOf(ExtrudeVariantCommand::Kind k, bool surfaces)
{
    switch (k) {
    case ExtrudeVariantCommand::Kind::ToPoint: return surfaces ? "ExtrudeSrfToPoint" : "ExtrudeCrvToPoint";
    case ExtrudeVariantCommand::Kind::Tapered: return surfaces ? "ExtrudeSrfTapered" : "ExtrudeCrvTapered";
    case ExtrudeVariantCommand::Kind::AlongCrv: return surfaces ? "ExtrudeSrfAlongCrv" : "ExtrudeCrvAlongCrv";
    }
    return "";
}

}  // namespace

ExtrudeVariantCommand::ExtrudeVariantCommand(Kind kind, bool surfaces) : m_kind(kind), m_surfaces(surfaces), m_name(nameOf(kind, surfaces)) {}

Prompt ExtrudeVariantCommand::prompt() const
{
    Prompt p;
    const OptionState solid{"Solid", m_solid ? "Yes" : "No"};
    switch (m_stage) {
    case Stage::Select:
        p.text = m_surfaces ? "Select surfaces to extrude. Press Enter when done" : "Select curves to extrude. Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Point:
        p.text = "Point to extrude to";
        p.options = {solid};
        return p;
    case Stage::Distance:
        p.text = "Extrusion distance";
        p.constrainTo = ON_Line(m_base, m_base + m_dir);
        p.options = {{"DraftAngle", number(m_angle)}, {"Corners", "Sharp"}, {"Direction", {}},
                     {"BothSides", m_bothSides ? "Yes" : "No"}, solid};
        return p;
    case Stage::Angle:
        p.text = "Draft angle in degrees (positive: drawn in) <" + number(m_angle) + ">";
        return p;
    case Stage::DirFrom: p.text = "Base point of the direction"; return p;
    case Stage::DirTo: p.text = "End point of the direction"; return p;
    case Stage::Path:
        p.text = m_subCurve ? "Path curve" : "Path curve (click near the end it starts from)";
        p.pickCurve = true;
        p.options = {solid, {"SubCurve", m_subCurve ? "Yes" : "No"}};
        return p;
    case Stage::SubStart: p.text = "Start of the part of the path to extrude along"; return p;
    case Stage::SubEnd: p.text = "End of the part of the path to extrude along"; return p;
    }
    return p;
}

Step ExtrudeVariantCommand::take(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_sources.clear();
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (m_surfaces ? ON_Brep::Cast(o->geometry.get()) != nullptr : ON_Curve::Cast(o->geometry.get()) != nullptr)
            m_sources.push_back(id);
    }
    if (m_sources.empty()) return {Step::State::Cancelled, {}, m_surfaces ? "No surfaces selected." : "No curves selected."};
    const ON_Geometry* g = ctx.doc.find(m_sources[0])->geometry.get();
    m_dir = ctx.cplane.zaxis;
    if (const ON_Curve* c = ON_Curve::Cast(g)) m_base = c->PointAtStart();
    else m_base = g->BoundingBox().Center();
    m_stage = m_kind == Kind::ToPoint ? Stage::Point : m_kind == Kind::Tapered ? Stage::Distance : Stage::Path;
    return cont(prompt());
}

Step ExtrudeVariantCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    m_subCurve = m_kind == Kind::AlongCrv && a.find("subcurve") != std::string::npos;  // the buttons' right click
    m_solid = solidFor(m_kind, m_surfaces);
    m_angle = draftAngle();
    if (!ctx.doc.selected().empty()) return take(ctx, ctx.doc.selected());
    return cont(prompt());
}

std::vector<std::pair<std::unique_ptr<ON_Brep>, ObjectId>> ExtrudeVariantCommand::results(const CommandContext& ctx,
                                                                                          const ON_3dPoint& apex, double distance,
                                                                                          const ON_Curve* path, std::string* why) const
{
    std::vector<std::pair<std::unique_ptr<ON_Brep>, ObjectId>> out;
    const double tol = ctx.doc.absoluteTolerance();
    const ON_3dVector v = distance * m_dir;
    const double angle = m_angle * ON_PI / 180;
    for (ObjectId id : m_sources) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        std::string reason;
        std::unique_ptr<ON_Brep> b;
        if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get()); c && !m_surfaces) {
            switch (m_kind) {
            case Kind::ToPoint: b = extrudeCurveToPoint(*c, apex, m_solid, tol, reason); break;
            case Kind::Tapered: b = extrudeCurveTapered(*c, v, angle, m_bothSides, m_solid, tol, reason); break;
            case Kind::AlongCrv: b = path ? extrudeCurveAlong(*c, *path, m_solid, tol, reason) : nullptr; break;
            }
        } else if (const ON_Brep* s = ON_Brep::Cast(o->geometry.get()); s && m_surfaces) {
            switch (m_kind) {
            case Kind::ToPoint: b = extrudeSurfaceToPoint(*s, apex, m_solid, tol, reason); break;
            case Kind::Tapered: b = extrudeSurfaceTapered(*s, v, angle, m_bothSides, m_solid, tol, reason); break;
            case Kind::AlongCrv: b = path ? extrudeSurfaceAlong(*s, *path, m_solid, tol, reason) : nullptr; break;
            }
        }
        if (why && !reason.empty() && why->empty()) *why = reason;
        if (b) out.push_back({std::move(b), id});
    }
    return out;
}

std::unique_ptr<ON_Curve> ExtrudeVariantCommand::subPath(const CommandContext& ctx, const ON_3dPoint& to) const
{
    const Object* o = ctx.doc.find(m_path);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return nullptr;
    const double tol = ctx.doc.absoluteTolerance();
    const ON_3dPoint end = c->PointAt(closestParameter(*c, to));
    if (end.DistanceTo(m_subFrom) <= tol) return nullptr;
    auto piece = subCurve(*c, m_subFrom, end, false, tol);
    if (c->IsClosed()) {
        // The shorter way round.
        auto other = subCurve(*c, m_subFrom, end, true, tol);
        auto length = [](const ON_Curve& k) { return arcLength(k, k.Domain()[0], k.Domain()[1]); };
        if (other && (!piece || length(*other) < length(*piece))) piece = std::move(other);
    }
    if (!piece) return nullptr;
    // Running from the first point picked to the second.
    if (piece->PointAtStart().DistanceTo(m_subFrom) > piece->PointAtStart().DistanceTo(end)) piece->Reverse();
    return piece;
}

Step ExtrudeVariantCommand::make(CommandContext& ctx, const ON_3dPoint& apex, double distance, const ON_Curve* path)
{
    if (m_kind == Kind::Tapered && std::abs(distance) <= ctx.doc.absoluteTolerance())
        return cont(prompt(), "The distance must not be zero.");
    std::string why;
    auto made = results(ctx, apex, distance, path, &why);
    if (made.empty()) return cont(prompt(), why.empty() ? "Nothing could be made." : why);
    std::vector<const ON_Brep*> added;  // what was made, for the closing line (batch 28B)
    for (const auto& [b, id] : made) {
        const Object* src = ctx.doc.find(id);
        if (ctx.doc.add(*b, src ? src->layer : ctx.doc.currentLayer())) added.push_back(b.get());
    }
    solidFor(m_kind, m_surfaces) = m_solid;
    draftAngle() = m_angle;
    std::string msg = brepsMadeText(added);
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Step ExtrudeVariantCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) return take(ctx, ctx.doc.selected());
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    if (m_stage == Stage::Angle) {
        m_stage = Stage::Distance;
        if (in.kind == Input::Kind::Text) {
            auto a = parseNumber(in.text);
            if (!a || !(std::abs(*a) < 89)) return cont(prompt(), "Type an angle between -89 and 89 degrees.");
            m_angle = *a;
        }
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "solid") && m_stage != Stage::DirFrom && m_stage != Stage::DirTo) {
            m_solid = !m_solid;
            return cont(prompt());
        }
        if (m_stage == Stage::Distance) {
            if (isOption(in.text, "draftangle")) {
                m_stage = Stage::Angle;
                return cont(prompt());
            }
            if (isOption(in.text, "corners")) return cont(prompt(), "Only sharp corners this time.");
            if (isOption(in.text, "direction")) {
                m_stage = Stage::DirFrom;
                return cont(prompt());
            }
            if (isOption(in.text, "bothsides")) {
                m_bothSides = !m_bothSides;
                return cont(prompt());
            }
            if (auto n = parseNumber(in.text)) return make(ctx, ON_3dPoint::UnsetPoint, *n, nullptr);
        }
    }
    if (m_stage == Stage::Path && in.kind == Input::Kind::Text && isOption(in.text, "subcurve")) {
        m_subCurve = !m_subCurve;
        return cont(prompt());
    }
    if (m_stage == Stage::Path) {
        const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "Pick the path curve.");
        if (m_subCurve) {
            m_path = in.object;
            m_stage = Stage::SubStart;
            return cont(prompt());
        }
        // Clicked nearer its end: the path runs from there.
        std::unique_ptr<ON_Curve> path(c->DuplicateCurve());
        if (!path->IsClosed() && in.point.DistanceTo(path->PointAtEnd()) < in.point.DistanceTo(path->PointAtStart())) path->Reverse();
        return make(ctx, ON_3dPoint::UnsetPoint, 0, path.get());
    }
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) point = in.point;
    else if (in.kind == Input::Kind::Text) point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!point) return cont(prompt(), in.kind == Input::Kind::Text ? "Unknown input: \"" + in.text + "\"" : std::string());
    ctx.lastPoint = point;
    if (m_stage == Stage::SubStart || m_stage == Stage::SubEnd) {
        const Object* o = ctx.doc.find(m_path);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return {Step::State::Cancelled, {}, "The path is gone."};
        if (m_stage == Stage::SubStart) {
            m_subFrom = c->PointAt(closestParameter(*c, *point));  // onto the path
            ctx.lastPoint = m_subFrom;
            m_stage = Stage::SubEnd;
            return cont(prompt());
        }
        auto piece = subPath(ctx, *point);
        if (!piece) return cont(prompt(), "Pick a point on the path away from the start of the part.");
        return make(ctx, ON_3dPoint::UnsetPoint, 0, piece.get());
    }
    switch (m_stage) {
    case Stage::Point: return make(ctx, *point, 0, nullptr);
    case Stage::Distance: return make(ctx, ON_3dPoint::UnsetPoint, distanceTo(*point), nullptr);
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
    default: break;
    }
    return cont(prompt());
}

Preview ExtrudeVariantCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid()) return pv;
    if (m_stage == Stage::DirTo) {
        pv.markers = {m_dirFrom};
        pv.guides = {{m_dirFrom, cursor}};
        return pv;
    }
    std::string why;
    std::vector<std::pair<std::unique_ptr<ON_Brep>, ObjectId>> made;
    if (m_stage == Stage::Point) {
        made = results(ctx, cursor, 0, nullptr, &why);
    } else if (m_stage == Stage::Distance) {
        const double d = distanceTo(cursor);
        if (std::abs(d) <= ctx.doc.absoluteTolerance()) return pv;
        made = results(ctx, ON_3dPoint::UnsetPoint, d, nullptr, &why);
        pv.guides = {{m_base, m_base + d * m_dir}};
        pv.readout = lengthText(ctx.doc, std::abs(d));
    } else if (m_stage == Stage::SubStart || m_stage == Stage::SubEnd) {
        // The point on the path, and the part chosen so far with what it makes.
        const Object* o = ctx.doc.find(m_path);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return pv;
        const ON_3dPoint on = c->PointAt(closestParameter(*c, cursor));
        if (m_stage == Stage::SubStart) {
            pv.markers = {on};
            return pv;
        }
        pv.markers = {m_subFrom, on};
        auto piece = subPath(ctx, cursor);
        if (!piece) return pv;
        made = results(ctx, ON_3dPoint::UnsetPoint, 0, piece.get(), &why);
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(piece.release()));
    } else {
        return pv;
    }
    for (const auto& [b, id] : made)
        for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    if (made.empty() && !why.empty()) pv.readout = why;
    return pv;
}

}  // namespace dn

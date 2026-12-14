// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Cage.h"
#include "DeformCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/ControlPoints.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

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

}  // namespace

// What a target becomes: its selected control points moved, or the whole object deformed.
Deformed deformTarget(const Document& doc, ObjectId id, const Morph& m, double tol, const Creases& creases)
{
    Deformed out;
    const Object* o = doc.find(id);
    if (!o) return out;
    if (movesPointsOnly(doc, id)) {
        std::vector<ON_3dPoint> pts = controlPoints(*o->geometry);
        const auto selected = doc.selectedPoints();  // kept: looping over a temporary's member would dangle
        for (int i : selected.at(id))
            if (i >= 0 && i < int(pts.size())) pts[size_t(i)] = m(pts[size_t(i)]);
        out.geometry = withControlPoints(*o->geometry, pts, doc.absoluteTolerance());
        if (!out.geometry) out.why = pointsNotMovedWhy();
        return out;
    }
    return deform(*o->geometry, m, tol, creases);
}

std::string applyMorph(Document& doc, const std::vector<ObjectId>& objects, const Morph& m, bool copy, std::vector<ObjectId>& copies, int& added,
                       const Creases& creases)
{
    const double tol = doc.absoluteTolerance();
    std::string problem;
    // Deformed in place, a cage's captives deformed with it are left to it (docs/commands/cage_edit.md).
    for (ObjectId id : copy ? objects : withoutCaptivesOfMoved(doc, objects)) {
        const Object* o = doc.find(id);
        if (!o) continue;
        Deformed d = deformTarget(doc, id, m, tol, creases);
        if (!d.geometry) {
            problem = d.why;
            continue;
        }
        added += d.added;
        if (d.capped) problem = "Part of the result is not within the tolerance: the deformation is too strong for the points allowed.";
        if (copy && !movesPointsOnly(doc, id)) {
            if (ObjectId c = doc.add(*d.geometry, o->layer)) copies.push_back(c);
        } else {
            doc.replace(id, *d.geometry);
        }
    }
    return problem;
}

const char* DeformCommand::name() const
{
    switch (m_kind) {
    case Kind::Bend: return "Bend";
    case Kind::Twist: return "Twist";
    case Kind::Taper: return "Taper";
    case Kind::Stretch: return "Stretch";
    }
    return "";
}

Prompt DeformCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = std::string("Select objects to ") + (m_kind == Kind::Bend ? "bend" : m_kind == Kind::Twist ? "twist" : m_kind == Kind::Stretch ? "stretch" : "taper") +
                 ". Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Start: p.text = m_kind == Kind::Bend ? "Start of spine" : "Start of axis"; break;
    case Stage::End: p.text = m_kind == Kind::Bend ? "End of spine" : "End of axis"; break;
    case Stage::Through: p.text = "Point to bend through"; break;
    case Stage::Angle: p.text = "Angle or first reference point"; break;
    case Stage::Reference: p.text = "Second reference point"; break;
    case Stage::StartSize: p.text = "Size at the start (a distance, or a point)"; break;
    case Stage::EndSize: p.text = "Size at the end (a distance, or a point)"; break;
    case Stage::NewEnd: p.text = "New end point, or the new length"; break;
    }
    p.options = {{"Copy", m_copy ? "Yes" : "No"}};
    if (m_kind == Kind::Bend) {
        p.options.push_back({"Straight", m_straight ? "Yes" : "No"});
        p.options.push_back({"Symmetric", m_symmetric ? "Yes" : "No"});
    } else if (m_kind != Kind::Stretch) {
        if (m_kind == Kind::Taper) p.options.push_back({"Flat", m_flat ? "Yes" : "No"});
        p.options.push_back({"Infinite", m_infinite ? "Yes" : "No"});
    }
    if (m_stage != Stage::Start) p.orthoFrom = m_start;
    return p;
}

Step DeformCommand::start(CommandContext& ctx, const std::string& args)
{
    m_plane = ctx.cplane;
    if (lower(args).find("copy") != std::string::npos) m_copy = true;
    m_objects = transformTargets(ctx.doc);
    m_stage = m_objects.empty() ? Stage::Select : Stage::Start;
    return cont(prompt());
}

double DeformCommand::distanceFromAxis(const ON_3dPoint& p) const
{
    return ON_Line(m_start, m_end).DistanceTo(p);
}

std::optional<Morph> DeformCommand::morphForNumber(double v) const
{
    if (m_kind == Kind::Twist) return twistMorph(m_start, m_end, v * ON_PI / 180.0, m_infinite);
    if (m_kind == Kind::Stretch) {
        if (!(v > 1e-9)) return std::nullopt;
        m_newLength = v;
        return stretchMorph(m_start, m_end, v);
    }
    if (m_kind == Kind::Taper && m_stage == Stage::EndSize) {
        if (!(v > 0) || !(m_startSize > 0)) return std::nullopt;
        ON_3dVector across = ON_CrossProduct(m_end - m_start, m_plane.zaxis);
        if (across.Length() < 1e-12) across = m_plane.xaxis;
        return taperMorph(m_start, m_end, m_startSize, v, m_flat, across, m_infinite);
    }
    return std::nullopt;
}

std::optional<Morph> DeformCommand::morphFor(const ON_3dPoint& p) const
{
    switch (m_stage) {
    case Stage::Through: {
        ON_3dVector a = m_end - m_start, d = p - m_start;
        if (!a.Unitize() || (d - (d * a) * a).Length() < 1e-9) return std::nullopt;
        return bendMorph(m_start, m_end, p, m_straight, m_symmetric);
    }
    case Stage::Reference: {
        // The angle between the two reference points, seen along the axis.
        ON_3dVector a = m_end - m_start;
        a.Unitize();
        ON_3dVector v1 = m_ref - m_start, v2 = p - m_start;
        v1 -= (v1 * a) * a;
        v2 -= (v2 * a) * a;
        if (v1.Length() < 1e-9 || v2.Length() < 1e-9) return std::nullopt;
        const double angle = std::atan2(ON_CrossProduct(v1, v2) * a, v1 * v2);
        return twistMorph(m_start, m_end, angle, m_infinite);
    }
    case Stage::EndSize: return morphForNumber(distanceFromAxis(p));
    case Stage::NewEnd: {
        // The new end's place along the axis.
        ON_3dVector a = m_end - m_start;
        a.Unitize();
        return morphForNumber((p - m_start) * a);
    }
    default: return std::nullopt;
    }
}

Creases DeformCommand::creases() const
{
    if (m_kind != Kind::Stretch) return {};
    return stretchCreases(m_start, m_end, m_newLength);
}

Step DeformCommand::apply(CommandContext& ctx, const Morph& m)
{
    int added = 0;
    std::vector<ObjectId> copies;
    const std::string problem = applyMorph(ctx.doc, m_objects, m, m_copy, copies, added, creases());
    if (m_copy) ctx.doc.setSelection(copies);
    std::string msg = added > 0 ? std::to_string(added) + " control points added to follow the shape." : "";
    if (!problem.empty()) msg += (msg.empty() ? "" : " ") + problem;
    return {Step::State::Done, {}, msg};
}

Step DeformCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
            m_plane = ctx.cplane;
            m_stage = Stage::Start;
            return cont(prompt());
        }
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        bool* toggle = nullptr;
        if (isOption(in.text, "copy")) toggle = &m_copy;
        else if (m_kind == Kind::Bend && isOption(in.text, "straight")) toggle = &m_straight;
        else if (m_kind == Kind::Bend && isOption(in.text, "symmetric")) toggle = &m_symmetric;
        else if (m_kind != Kind::Bend && m_kind != Kind::Stretch && isOption(in.text, "infinite")) toggle = &m_infinite;
        else if (m_kind == Kind::Taper && isOption(in.text, "flat")) toggle = &m_flat;
        if (toggle) {
            *toggle = !*toggle;
            return cont(prompt());
        }
        if (m_stage == Stage::Angle || m_stage == Stage::StartSize || m_stage == Stage::EndSize || m_stage == Stage::NewEnd) {
            if (auto n = parseNumber(in.text)) {
                if (m_stage == Stage::StartSize) {
                    if (!(*n > 0)) return cont(prompt(), "The size must be above zero.");
                    m_startSize = *n;
                    m_stage = Stage::EndSize;
                    return cont(prompt());
                }
                auto m = morphForNumber(*n);
                if (!m && m_kind == Kind::Stretch) return cont(prompt(), "The new length must be above zero.");
                if (!m) return cont(prompt(), "The size must be above zero.");
                return apply(ctx, *m);
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    }
    const double tol = ctx.doc.absoluteTolerance();
    switch (m_stage) {
    case Stage::Select: break;
    case Stage::Start:
        m_start = *point;
        m_plane = ctx.cplane;
        m_stage = Stage::End;
        return cont(prompt());
    case Stage::End:
        if (point->DistanceTo(m_start) <= tol) return cont(prompt(), "The two points must be different.");
        m_end = *point;
        m_stage = m_kind == Kind::Bend      ? Stage::Through
                  : m_kind == Kind::Twist   ? Stage::Angle
                  : m_kind == Kind::Stretch ? Stage::NewEnd
                                            : Stage::StartSize;
        return cont(prompt());
    case Stage::Angle:
        if (distanceFromAxis(*point) <= tol) return cont(prompt(), "The reference point must be off the axis.");
        m_ref = *point;
        m_stage = Stage::Reference;
        return cont(prompt());
    case Stage::StartSize: {
        const double d = distanceFromAxis(*point);
        if (d <= tol) return cont(prompt(), "The size must be above zero.");
        m_startSize = d;
        m_stage = Stage::EndSize;
        return cont(prompt());
    }
    case Stage::Through:
    case Stage::Reference:
    case Stage::EndSize:
    case Stage::NewEnd: {
        auto m = morphFor(*point);
        if (!m && m_kind == Kind::Stretch) return cont(prompt(), "The new end must be past the start, along the axis.");
        if (!m) return cont(prompt(), "That point gives no deformation; pick another.");
        return apply(ctx, *m);
    }
    }
    return cont(prompt());
}

Preview DeformCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid() || m_stage == Stage::Select || m_stage == Stage::Start) return pv;
    pv.markers.push_back(m_start);
    if (m_stage == Stage::End) {
        pv.guides.push_back({m_start, cursor});
        return pv;
    }
    pv.markers.push_back(m_end);
    pv.guides.push_back({m_start, m_end});
    if (m_stage == Stage::Reference) pv.guides.push_back({m_start, m_ref});
    if (m_stage == Stage::Angle || m_stage == Stage::StartSize) {
        pv.guides.push_back({m_start, cursor});
        return pv;
    }
    if (const auto m = morphFor(cursor)) {
        // Followed closely enough to see the shape (a straight line has to show its bend), but coarser than the result.
        ON_BoundingBox box;
        for (ObjectId id : m_objects)
            if (const Object* o = ctx.doc.find(id)) box.Union(o->geometry->BoundingBox());
        const double rough = std::max(ctx.doc.absoluteTolerance(), box.IsValid() ? 0.003 * box.Diagonal().Length() : 0.0);
        for (ObjectId id : m_objects) {
            Deformed d = deformTarget(ctx.doc, id, *m, rough, creases());
            if (d.geometry)
                for (auto& piece : wireframe(*d.geometry)) pv.shapes.push_back(std::move(piece));
        }
        pv.highlight = true;
        pv.quiet = m_objects;
        if (m_kind == Kind::Stretch) {
            // The new end on the axis.
            pv.markers.push_back((*m)(m_end));
            pv.guides.push_back({m_end, (*m)(m_end)});
        }
        if (m_kind == Kind::Bend) {
            // Where the spine goes: the arc it bends into, so the direction and amount can be seen.
            PreviewPolyline spine;
            for (int i = 0; i <= 64; ++i) spine.push_back((*m)(m_start + (m_end - m_start) * (i / 64.0)));
            pv.guides.push_back(spine);
            pv.markers.push_back(cursor);
        }
    }
    return pv;
}

}  // namespace dn

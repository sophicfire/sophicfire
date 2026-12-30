// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TransformCommand.h"
#include "core/Cage.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>

#include "core/ControlPoints.h"
#include "core/ObjectInfo.h"
#include "core/SubDNet.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

// Reflection in the plane through `p` with unit normal `n`: x' = x - 2((x - p).n) n.
ON_Xform reflection(const ON_3dPoint& p, const ON_3dVector& n)
{
    ON_Xform m = ON_Xform::IdentityTransformation;
    const double nv[3] = {n.x, n.y, n.z};
    const double d = ON_3dVector(p) * n;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m.m_xform[i][j] -= 2.0 * nv[i] * nv[j];
        m.m_xform[i][3] = 2.0 * d * nv[i];
    }
    return m;
}

// Scaling by `factor` along the unit direction `u` only, about the point `p`.
ON_Xform scaleAlong(const ON_3dPoint& p, const ON_3dVector& u, double factor)
{
    ON_Xform m = ON_Xform::IdentityTransformation;
    const double uv[3] = {u.x, u.y, u.z};
    const double d = ON_3dVector(p) * u;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m.m_xform[i][j] += (factor - 1.0) * uv[i] * uv[j];
        m.m_xform[i][3] = -(factor - 1.0) * d * uv[i];
    }
    return m;
}

// Shear: points move along unit `u` by tan(angle) times how far they are from the line through `p` along u, measured
// along unit `w` (square to u).
ON_Xform shearAlong(const ON_3dPoint& p, const ON_3dVector& u, const ON_3dVector& w, double angle)
{
    const double k = std::tan(angle);
    ON_Xform m = ON_Xform::IdentityTransformation;
    const double uv[3] = {u.x, u.y, u.z}, wv[3] = {w.x, w.y, w.z};
    const double d = ON_3dVector(p) * w;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m.m_xform[i][j] += k * uv[i] * wv[j];
        m.m_xform[i][3] = -k * d * uv[i];
    }
    return m;
}

ON_Xform rotation(double radians, const ON_3dVector& axis, const ON_3dPoint& center)
{
    ON_Xform r;
    r.Rotation(radians, axis, center);
    return r;
}

}  // namespace

TransformCommand::TransformCommand(Kind k) : m_kind(k), m_copy(k == Kind::Mirror) {}

const char* TransformCommand::name() const
{
    switch (m_kind) {
    case Kind::Rotate: return "Rotate";
    case Kind::Rotate3D: return "Rotate3D";
    case Kind::Scale: return "Scale";
    case Kind::Scale2D: return "Scale2D";
    case Kind::Scale1D: return "Scale1D";
    case Kind::Mirror: return "Mirror";
    case Kind::Shear: return "Shear";
    }
    return "";
}

TransformCommand::Stage TransformCommand::afterBase() const
{
    return (m_kind == Kind::Rotate3D || m_kind == Kind::Mirror || m_kind == Kind::Shear) ? Stage::Axis : Stage::Value;
}

Prompt TransformCommand::prompt() const
{
    Prompt p;
    const bool rotate = m_kind == Kind::Rotate || m_kind == Kind::Rotate3D;
    switch (m_stage) {
    case Stage::Select:
        p.text = rotate                    ? tr("Select objects to rotate. Press Enter when done")
                 : m_kind == Kind::Mirror ? tr("Select objects to mirror. Press Enter when done")
                 : m_kind == Kind::Shear  ? tr("Select objects to shear. Press Enter when done")
                                          : tr("Select objects to scale. Press Enter when done");
        p.selectObjects = true;
        return p;
    case Stage::Base:
        p.text = m_kind == Kind::Rotate     ? tr("Center of rotation")
                 : m_kind == Kind::Rotate3D ? tr("Start of rotation axis")
                 : m_kind == Kind::Mirror   ? (m_threePoint ? tr("First point of mirror plane") : tr("Start of mirror plane"))
                 : m_kind == Kind::Shear    ? tr("Base point")
                                            : tr("Origin point");
        break;
    case Stage::Axis:
        p.text = m_kind == Kind::Mirror ? (m_threePoint ? tr("Second point of mirror plane") : tr("End of mirror plane")) : m_kind == Kind::Shear ? tr("Reference point (the line through it stays)") : tr("End of rotation axis");
        break;
    case Stage::Value:
        p.text = m_kind == Kind::Shear ? tr("Shear angle, or a point") : rotate ? tr("Angle or first reference point") : tr("Scale factor or first reference point");
        break;
    case Stage::Ref:
        p.text = m_kind == Kind::Mirror ? tr("Third point of mirror plane") : tr("Second reference point");
        break;
    case Stage::Direction:
        p.text = tr("Direction to scale along");
        break;
    }
    if (!m_copies.empty()) p.text = tr("%1. Press Enter when done", p.text);
    p.options = {{"Copy", m_copy ? "Yes" : "No"}};
    if (scales()) p.options.push_back({"Individual", m_individual ? "Yes" : "No"});  // card 39J2
    // Mirror's other ways of giving the plane (batch 19): three points, or the construction plane's x or y axis.
    if (m_kind == Kind::Mirror && m_stage == Stage::Base)
        p.options.insert(p.options.end(), {{"3Point", m_threePoint ? "Yes" : "No"}, {"XAxis", {}}, {"YAxis", {}}});
    // Angles and scale references are measured about the centre / origin, so Ortho works from there
    // (from the last point it would only allow 0 or 180 degrees).
    if ((m_stage == Stage::Value || m_stage == Stage::Ref || m_stage == Stage::Direction) && m_kind != Kind::Mirror) p.orthoFrom = m_base;
    return p;
}

ON_3dVector TransformCommand::axis(const CommandContext&) const
{
    if (m_kind == Kind::Rotate3D) {
        ON_3dVector a = m_axisEnd - m_base;
        a.Unitize();
        return a;
    }
    return m_plane.zaxis;
}

std::optional<ON_Xform> TransformCommand::transformForNumber(const CommandContext& ctx, double value) const
{
    switch (m_kind) {
    case Kind::Rotate:
    case Kind::Rotate3D:
        return rotation(value * ON_PI / 180.0, axis(ctx), m_base);
    case Kind::Scale:
        if (std::abs(value) <= ON_ZERO_TOLERANCE) return std::nullopt;
        return ON_Xform::ScaleTransformation(m_base, value);
    case Kind::Scale2D: {
        if (std::abs(value) <= ON_ZERO_TOLERANCE) return std::nullopt;
        ON_Plane pl = m_plane;
        pl.SetOrigin(m_base);
        return ON_Xform::ScaleTransformation(pl, value, value, 1.0);
    }
    case Kind::Shear: {
        if (!(std::abs(value) <= 89)) return std::nullopt;
        ON_3dVector u = m_axisEnd - m_base;
        u -= (u * m_plane.zaxis) * m_plane.zaxis;
        if (!u.Unitize()) return std::nullopt;
        return shearAlong(m_base, u, ON_CrossProduct(m_plane.zaxis, u), value * ON_PI / 180.0);
    }
    case Kind::Scale1D:  // needs a direction first
    case Kind::Mirror: return std::nullopt;
    }
    return std::nullopt;
}

std::optional<ON_Xform> TransformCommand::transformForPoint(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_kind == Kind::Mirror && m_threePoint) return mirrorThrough(p);
    if (m_kind == Kind::Mirror) {
        // The mirror plane contains the picked line and the construction plane's normal.
        ON_3dVector n = ON_CrossProduct(p - m_base, m_plane.zaxis);
        if (p.DistanceTo(m_base) <= tol || !n.Unitize()) return std::nullopt;
        return reflection(m_base, n);
    }
    if (m_kind == Kind::Rotate || m_kind == Kind::Rotate3D) {
        // Angle from (ref1 - base) to (p - base), both projected onto the plane across the axis.
        const ON_3dVector ax = axis(ctx);
        ON_3dVector v1 = m_ref1 - m_base, v2 = p - m_base;
        v1 -= (v1 * ax) * ax;
        v2 -= (v2 * ax) * ax;
        if (v1.Length() <= tol || v2.Length() <= tol) return std::nullopt;
        const double angle = std::atan2(ON_CrossProduct(v1, v2) * ax, v1 * v2);
        return rotation(angle, ax, m_base);
    }
    if (m_kind == Kind::Shear) {
        // The angle from the reference direction to the point's, in the construction plane.
        ON_3dVector u = m_axisEnd - m_base, v = p - m_base;
        u -= (u * m_plane.zaxis) * m_plane.zaxis;
        v -= (v * m_plane.zaxis) * m_plane.zaxis;
        if (u.Length() <= tol || v.Length() <= tol) return std::nullopt;
        return transformForNumber(ctx, std::atan2(ON_CrossProduct(u, v) * m_plane.zaxis, u * v) * 180.0 / ON_PI);
    }
    if (m_kind == Kind::Scale1D) {
        // Measured along the direction, so a point past the origin gives a negative factor (a mirror image).
        ON_3dVector u = m_ref1 - m_base;
        const double reach = u.Length();
        if (reach <= tol || !u.Unitize()) return std::nullopt;
        const double factor = ((p - m_base) * u) / reach;
        if (std::abs(factor) <= ON_ZERO_TOLERANCE) return std::nullopt;
        return scaleAlong(m_base, u, factor);
    }
    // Scale: ratio of distances from the origin; Scale2D measures them within the plane.
    auto dist = [&](const ON_3dPoint& q) {
        ON_3dVector v = q - m_base;
        if (m_kind == Kind::Scale2D) v -= (v * m_plane.zaxis) * m_plane.zaxis;
        return v.Length();
    };
    const double d1 = dist(m_ref1), d2 = dist(p);
    if (d1 <= tol || d2 <= tol) return std::nullopt;
    return transformForNumber(ctx, d2 / d1);
}

std::optional<ON_Xform> TransformCommand::mirrorThrough(const ON_3dPoint& c) const
{
    // The plane through the base point, the second point and `c`; none when the three are in a line.
    if (!m_axisEnd.IsValid() || !c.IsValid()) return std::nullopt;
    ON_3dVector n = ON_CrossProduct(m_axisEnd - m_base, c - m_base);
    const double scale = std::max(1.0, (m_axisEnd - m_base).Length() * (c - m_base).Length());
    if (n.Length() <= 1e-10 * scale || !n.Unitize()) return std::nullopt;
    return reflection(m_base, n);
}

std::unique_ptr<ON_Geometry> TransformCommand::target(const Document& doc, ObjectId id, const ON_Xform& xf) const
{
    if (m_individual && scales()) return individuallyTransformed(doc, id, individualParts(doc, m_objects), xf, m_base);
    return transformedTarget(doc, id, xf);
}

std::vector<TransformPart> individualParts(const Document& doc, const std::vector<ObjectId>& objects)
{
    std::vector<TransformPart> out;
    for (ObjectId id : objects) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        if (!movesPointsOnly(doc, id)) {
            const ON_BoundingBox box = objectBox(doc, *o);
            if (box.IsValid()) out.push_back({id, {}, box.Center()});
            continue;
        }
        const auto selected = doc.selectedPoints();  // made on each call: kept while it is read
        const auto it = selected.find(id);
        if (it == selected.end() || it->second.empty()) continue;
        const std::vector<int> picked = it->second;
        const std::vector<ON_3dPoint> pts = controlPoints(*o->geometry);
        // Groups: picked points joined by an edge of a SubD's net or a mesh's faces.
        std::map<int, int> up;
        for (int i : picked) up[i] = i;
        std::function<int(int)> root = [&](int i) { return up[i] == i ? i : up[i] = root(up[i]); };
        auto join = [&](int a, int b) {
            if (up.count(a) && up.count(b)) up[root(a)] = root(b);
        };
        if (const auto* s = ON_SubD::Cast(o->geometry.get())) {
            const SubDNet net = subdNet(*s);
            for (const auto& F : net.faces)
                for (size_t k = 0; k < F.size(); ++k) join(F[k], F[(k + 1) % F.size()]);
        } else if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
            for (int f = 0; f < m->FaceCount(); ++f) {
                const ON_MeshFace& F = m->m_F[f];
                const int n = F.IsQuad() ? 4 : 3;
                for (int k = 0; k < n; ++k) join(F.vi[k], F.vi[(k + 1) % n]);
            }
        } else {
            for (int i : picked) join(i, picked.front());
        }
        std::map<int, std::vector<int>> groups;
        for (int i : picked) groups[root(i)].push_back(i);
        std::vector<TransformPart> mine;
        for (auto& [r, list] : groups) {
            ON_BoundingBox box;
            for (int i : list)
                if (i >= 0 && size_t(i) < pts.size()) box.Set(pts[size_t(i)], box.IsValid());
            if (box.IsValid()) mine.push_back({id, list, box.Center()});
        }
        std::sort(mine.begin(), mine.end(), [](const TransformPart& a, const TransformPart& b) { return a.points.front() < b.points.front(); });
        out.insert(out.end(), mine.begin(), mine.end());
    }
    return out;
}

ON_Xform aboutCentre(const ON_Xform& xf, const ON_3dPoint& base, const ON_3dPoint& centre)
{
    if (!base.IsValid()) return xf;
    return ON_Xform::TranslationTransformation(centre - base) * xf * ON_Xform::TranslationTransformation(base - centre);
}

std::unique_ptr<ON_Geometry> individuallyTransformed(const Document& doc, ObjectId id, const std::vector<TransformPart>& parts,
                                                     const ON_Xform& xf, const ON_3dPoint& base)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return nullptr;
    std::unique_ptr<ON_Geometry> g;
    bool any = false;
    for (const TransformPart& p : parts) {
        if (p.id != id) continue;
        any = true;
        const ON_Xform x = aboutCentre(xf, base, p.centre);
        if (p.points.empty()) return transformedTarget(doc, id, x);  // the whole object
        auto next = withPointsTransformed(g ? *g : *o->geometry, p.points, x, doc.absoluteTolerance());
        if (!next) return nullptr;
        g = std::move(next);
    }
    if (!any) return transformedTarget(doc, id, xf);
    return g;
}

std::string applyTransform(Document& doc, const std::vector<ObjectId>& objects, const ON_Xform& xf, bool copy, std::vector<ObjectId>& copies)
{
    std::string problem;
    std::vector<std::pair<ObjectId, ObjectId>> made;  // (original, copy): copies form groups of their own
    // Moved in place, a cage's captives that move with it are left to it (docs/commands/cage_edit.md).
    for (ObjectId id : copy ? objects : withoutCaptivesOfMoved(doc, objects)) {
        const Object* o = doc.find(id);
        if (!o) continue;
        auto g = transformedTarget(doc, id, xf);
        if (!g) {
            problem = movesPointsOnly(doc, id) ? pointsNotMovedWhy() : std::string(tr("Some objects cannot take this transform (a trimmed face on a circle-based surface): Rebuild them first."));
            continue;
        }
        const bool pointsOnly = movesPointsOnly(doc, id);
        if (copy && !pointsOnly) {  // control points are moved, never copied
            const ON_Plane frame = transformedFrame(o->frame, xf);  // the copy turns with the transform
            const int linetype = o->linetype;                      // (o may move when the copy is added)
            const std::string name = o->name;
            const ON_Color color = o->color;
            const auto look = o->fileLook;
            if (ObjectId c = doc.add(*g, o->layer, &frame, o->broken)) {  // a broken one's copy is broken too: kept
                doc.setObjectFileLook(c, look, &xf);
                doc.copyAttributes(c, linetype, name, color);
                copies.push_back(c);
                made.push_back({id, c});
            }
        } else {
            // The object's frame follows it. Refused (the result is not valid): said, where it was dropped without a word.
            if (!doc.replace(id, *g, pointsOnly ? nullptr : &xf)) problem = tr("Some objects were left as they are: transformed so, they would not be valid.");
        }
    }
    doc.copyGroups(made);
    return problem;
}

Step TransformCommand::apply(CommandContext& ctx, const ON_Xform& xf)
{
    if (m_individual && scales()) {
        // Card 39J2: each part about its own centre (one undo step: the command's).
        const auto parts = individualParts(ctx.doc, m_objects);
        std::vector<ObjectId> copies;
        std::string problem;
        for (ObjectId id : m_objects) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            auto g = individuallyTransformed(ctx.doc, id, parts, xf, m_base);
            if (!g) {
                problem = tr("Some objects cannot take this transform (a trimmed face on a circle-based surface): Rebuild them first.");
                continue;
            }
            const bool pointsOnly = movesPointsOnly(ctx.doc, id);
            if (m_copy && !pointsOnly) {
                const int layer = o->layer;
                if (ObjectId c = ctx.doc.add(*g, layer)) copies.push_back(c);
            } else {
                ctx.doc.replace(id, *g);
            }
        }
        if (m_copy && !copies.empty()) ctx.doc.setSelection(copies);
        std::string said = parts.size() == 1 ? tr("1 part scaled about its own centre.") : tr("%1 parts each scaled about its own centre.", parts.size());
        std::string where;
        for (size_t i = 0; i < parts.size() && i < 6; ++i) {
            char b[96];
            std::snprintf(b, sizeof b, "%s%.6g,%.6g,%.6g", i ? "; " : "", parts[i].centre.x, parts[i].centre.y, parts[i].centre.z);
            where += b;
        }
        if (parts.size() > 6) where += "; ...";
        if (!where.empty()) said += " " + tr("Centres: %1.", where);
        if (!problem.empty()) said += " " + problem;
        return {Step::State::Done, {}, said};
    }
    std::vector<ObjectId> copies;
    const std::string problem = applyTransform(ctx.doc, m_objects, xf, m_copy, copies);
    if (repeats()) {
        // Every copy is made from the original objects; the same final input is asked again.
        m_copies.insert(m_copies.end(), copies.begin(), copies.end());
        return cont(prompt());
    }
    if (m_copy) ctx.doc.setSelection(copies);  // as with Copy: the new objects are what you work on next
    return {Step::State::Done, {}, problem};
}

Step TransformCommand::finish(CommandContext& ctx)
{
    ctx.doc.setSelection(m_copies);
    const std::size_t n = m_copies.size();
    std::string said = n == 1 ? tr("1 copy made.") : tr("%1 copies made.", n);
    // Card 36B: a second Rotate Copy=Yes then turned the copies (by the sum of the angles) where the originals were
    // meant: said, so an AI client (or anyone) selects the originals again when it wants them.
    if (n) said += " " + tr("The copies are selected now: a next Move or Rotate works on them (select the originals again to go on from those).");
    return {Step::State::Done, {}, said};
}

Step TransformCommand::start(CommandContext& ctx, const std::string& args)
{
    m_plane = ctx.cplane;
    if (lower(args).find("copy") != std::string::npos) m_copy = true;
    if (m_kind == Kind::Mirror && lower(args).find("3point") != std::string::npos) m_threePoint = true;
    m_objects = transformTargets(ctx.doc);
    m_stage = m_objects.empty() ? Stage::Select : Stage::Base;
    return cont(prompt());
}

Step TransformCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        // Copies already made are kept, as with Enter.
        if (!m_copies.empty()) return finish(ctx);
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
            m_plane = ctx.cplane;
            m_stage = Stage::Base;
            return cont(prompt());
        }
        return cont(prompt(), tr("Select objects in a viewport, then press Enter."));
    }
    if (in.kind == Input::Kind::Enter) {
        if (!m_copies.empty()) return finish(ctx);
        // Card 39J2: with Individual=Yes the origin is each part's own centre: Enter takes the middle of them all (only
        // reference points are measured from it).
        if (m_individual && scales() && m_stage == Stage::Base) {
            ON_BoundingBox box;
            for (const auto& part : individualParts(ctx.doc, m_objects)) box.Set(part.centre, box.IsValid());
            if (box.IsValid()) {
                m_base = box.Center();
                m_plane = ctx.cplane;
                m_stage = afterBase();
                return cont(prompt());
            }
        }
        return {Step::State::Cancelled, {}, {}};
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        const std::string t = lower(in.text);
        if (!t.empty() && std::string("copy").rfind(t, 0) == 0) {
            m_copy = !m_copy;
            return cont(prompt());
        }
        // Card 39J2: Individual (Scale, Scale2D, Scale1D): each part about its own centre.
        if (scales() && t.size() >= 3 && std::string("individual").rfind(t.substr(0, t.find('=')), 0) == 0) {
            const size_t eq = t.find('=');
            if (eq == std::string::npos) {
                m_individual = !m_individual;
            } else {
                const std::string v = t.substr(eq + 1);
                if (v == "yes" || v == "y" || v == "true" || v == "1") m_individual = true;
                else if (v == "no" || v == "n" || v == "false" || v == "0") m_individual = false;
                else return cont(prompt(), tr("Individual is Yes or No."));
            }
            return cont(prompt());
        }
        if (m_kind == Kind::Mirror && m_stage == Stage::Base && !t.empty()) {
            if (std::string("3point").rfind(t, 0) == 0) {
                m_threePoint = !m_threePoint;
                return cont(prompt());
            }
            // XAxis / YAxis: mirrored at once across the construction plane's x (or y) axis, through its origin.
            const bool x = std::string("xaxis").rfind(t, 0) == 0, y = std::string("yaxis").rfind(t, 0) == 0;
            if (x || y) return apply(ctx, reflection(m_plane.origin, x ? m_plane.yaxis : m_plane.xaxis));
        }
        if (m_stage == Stage::Value && m_kind != Kind::Mirror) {
            if (auto n = parseNumber(in.text)) {
                if (m_kind == Kind::Scale1D) {
                    if (std::abs(*n) <= ON_ZERO_TOLERANCE) return cont(prompt(), tr("The scale factor must not be zero."));
                    m_factor = *n;
                    m_stage = Stage::Direction;
                    return cont(prompt());
                }
                auto xf = transformForNumber(ctx, *n);
                if (!xf && m_kind == Kind::Shear) return cont(prompt(), tr("The angle must be between -89 and 89 degrees."));
                if (!xf) return cont(prompt(), tr("The scale factor must not be zero."));
                return apply(ctx, *xf);
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        ctx.lastPoint = point;
    }

    const double tol = ctx.doc.absoluteTolerance();
    switch (m_stage) {
    case Stage::Select: break;
    case Stage::Base:
        m_base = *point;
        m_plane = ctx.cplane;
        m_stage = afterBase();
        return cont(prompt());
    case Stage::Axis:
        if (m_kind == Kind::Mirror && m_threePoint) {
            if (point->DistanceTo(m_base) <= tol) return cont(prompt(), tr("The mirror plane needs two different points."));
            m_axisEnd = *point;
            m_stage = Stage::Ref;
            return cont(prompt());
        }
        if (m_kind == Kind::Mirror) {
            auto xf = transformForPoint(ctx, *point);
            if (!xf) return cont(prompt(), tr("The mirror plane needs two different points."));
            return apply(ctx, *xf);
        }
        if (m_kind == Kind::Shear) {
            ON_3dVector u = *point - m_base;
            u -= (u * m_plane.zaxis) * m_plane.zaxis;
            if (u.Length() <= tol) return cont(prompt(), tr("The reference point must differ from the base point."));
        }
        if (point->DistanceTo(m_base) <= tol) return cont(prompt(), tr("The rotation axis needs two different points."));
        m_axisEnd = *point;
        m_stage = Stage::Value;
        return cont(prompt());
    case Stage::Value: {
        if (m_kind == Kind::Shear) {
            auto xf = transformForPoint(ctx, *point);
            if (!xf) return cont(prompt(), tr("The angle must be between -89 and 89 degrees."));
            return apply(ctx, *xf);
        }
        ON_3dVector v = *point - m_base;
        if (m_kind == Kind::Rotate || m_kind == Kind::Rotate3D) v -= (v * axis(ctx)) * axis(ctx);
        if (v.Length() <= tol) return cont(prompt(), tr("The reference point must differ from the base point."));
        m_ref1 = *point;
        m_stage = Stage::Ref;
        return cont(prompt());
    }
    case Stage::Ref: {
        auto xf = transformForPoint(ctx, *point);
        if (!xf && m_kind == Kind::Mirror) return cont(prompt(), tr("The three points must not lie in a line."));
        if (!xf) return cont(prompt(), tr("That point gives no rotation or scale; pick another."));
        return apply(ctx, *xf);
    }
    case Stage::Direction: {
        ON_3dVector u = *point - m_base;
        if (u.Length() <= tol || !u.Unitize()) return cont(prompt(), tr("The direction point must differ from the base point."));
        return apply(ctx, scaleAlong(m_base, u, m_factor));
    }
    }
    return cont(prompt());
}

Preview TransformCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid() || m_stage == Stage::Select || m_stage == Stage::Base) return pv;
    const bool rotate = m_kind == Kind::Rotate || m_kind == Kind::Rotate3D;
    const double tol = ctx.doc.absoluteTolerance();
    char buf[64];

    pv.markers.push_back(m_base);
    if (m_stage == Stage::Direction) {
        pv.guides.push_back({m_base, cursor});
        ON_3dVector u = cursor - m_base;
        if (u.Length() > tol && u.Unitize()) {
            const ON_Xform xf = scaleAlong(m_base, u, m_factor);
            for (ObjectId id : m_objects)
                if (auto g = target(ctx.doc, id, xf))
                    for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
            pv.highlight = true;
            pv.quiet = m_objects;
        }
        return pv;
    }
    if (m_kind == Kind::Shear && m_stage == Stage::Value) {
        // The line that stays, the direction to the cursor, and the sheared objects.
        pv.markers.push_back(m_axisEnd);
        pv.guides.push_back({m_base, m_axisEnd});
        pv.guides.push_back({m_base, cursor});
        if (const auto xf = transformForPoint(ctx, cursor)) {
            for (ObjectId id : m_objects)
                if (auto g = target(ctx.doc, id, *xf))
                    for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
            pv.highlight = true;
            pv.quiet = m_objects;
            ON_3dVector u = m_axisEnd - m_base, v = cursor - m_base;
            u -= (u * m_plane.zaxis) * m_plane.zaxis;
            v -= (v * m_plane.zaxis) * m_plane.zaxis;
            std::snprintf(buf, sizeof buf, "%.2f\u00B0", std::atan2(ON_CrossProduct(u, v) * m_plane.zaxis, u * v) * 180.0 / ON_PI);
            pv.readout = buf;
        }
        return pv;
    }
    if (m_stage == Stage::Axis) {
        // Second point of a rotation axis or mirror plane: a guide from the first point.
        pv.guides.push_back({m_base, cursor});
        if (m_kind != Kind::Mirror) return pv;
    }
    if (m_kind == Kind::Rotate3D && m_stage != Stage::Axis) {
        pv.markers.push_back(m_axisEnd);
        pv.guides.push_back({m_base, m_axisEnd});
    }
    // Directions measured across the rotation axis (rotate) or as they are (scale).
    const ON_3dVector ax = rotate ? axis(ctx) : m_plane.zaxis;
    auto across = [&](const ON_3dPoint& p) {
        ON_3dVector v = p - m_base;
        if (rotate) v -= (v * ax) * ax;
        return v;
    };
    if (m_stage == Stage::Value) {
        // Before the first reference: a circle through the cursor around the centre (rotate),
        // or a line from the origin to the cursor (scale).
        const ON_3dVector v = across(cursor);
        if (v.Length() <= tol) return pv;
        if (rotate) pv.guides.push_back(circleGuide(m_base, ax, v, v.Length()));
        pv.guides.push_back({m_base, m_base + v});
        return pv;
    }

    auto xf = transformForPoint(ctx, cursor);
    if (xf) {
        for (ObjectId id : m_objects)
            if (auto g = target(ctx.doc, id, *xf))
                for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        pv.highlight = true;   // where the objects are going stands out
        pv.quiet = m_objects;  // and the originals are drawn plainly meanwhile
    }
    if (m_kind == Kind::Mirror) {
        if (m_threePoint && m_stage == Stage::Ref) {  // the triangle of the three points
            pv.markers.push_back(m_axisEnd);
            pv.guides.push_back({m_base, m_axisEnd});
            pv.guides.push_back({m_axisEnd, cursor});
            pv.guides.push_back({cursor, m_base});
        }
        return pv;  // the axis guide was added above
    }

    pv.markers.push_back(m_ref1);
    const ON_3dVector v1 = across(m_ref1), v2 = across(cursor);
    if (rotate) {
        // The two reference directions and the arc of the angle between them.
        const double r = v1.Length();
        ON_3dVector u2 = v2;
        if (r > tol && u2.Unitize()) {
            const double angle = std::atan2(ON_CrossProduct(v1, v2) * ax, v1 * v2);
            pv.guides.push_back({m_base, m_base + v1});
            pv.guides.push_back({m_base, m_base + u2 * std::max(r, v2.Length())});
            pv.guides.push_back(arcGuide(m_base, ax, v1, r, angle));
            std::snprintf(buf, sizeof buf, "%.2f\u00B0", angle * 180.0 / ON_PI);
            pv.readout = buf;
        }
    } else {
        pv.guides.push_back({m_base, m_ref1});
        pv.guides.push_back({m_base, cursor});
        if (xf && v1.Length() > tol) {
            ON_3dVector a = v1, b = v2;
            if (m_kind == Kind::Scale2D) {
                a -= (a * m_plane.zaxis) * m_plane.zaxis;
                b -= (b * m_plane.zaxis) * m_plane.zaxis;
            }
            const double ratio = m_kind == Kind::Scale1D ? (a * b) / (a * a) : b.Length() / a.Length();
            std::snprintf(buf, sizeof buf, "\u00D7%.4f", ratio);
            pv.readout = buf;
        }
    }
    return pv;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Gumball.h"
#include "core/UndoEditMore.h"
#include "core/Cage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/ControlPoints.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/SubDPicking.h"
#include "core/SurfaceTools.h"

namespace dn {

int gumballAxis(GumballPart p)
{
    switch (p) {
    case GumballPart::MoveX: case GumballPart::RotateX: case GumballPart::ScaleX: case GumballPart::PlaneYZ:
    case GumballPart::ExtrudeX: return 0;
    case GumballPart::MoveY: case GumballPart::RotateY: case GumballPart::ScaleY: case GumballPart::PlaneZX:
    case GumballPart::ExtrudeY: return 1;
    case GumballPart::MoveZ: case GumballPart::RotateZ: case GumballPart::ScaleZ: case GumballPart::PlaneXY:
    case GumballPart::ExtrudeZ: return 2;
    default: return -1;
    }
}
bool isMovePart(GumballPart p) { return p == GumballPart::MoveX || p == GumballPart::MoveY || p == GumballPart::MoveZ; }
bool isRotatePart(GumballPart p) { return p == GumballPart::RotateX || p == GumballPart::RotateY || p == GumballPart::RotateZ; }
bool isScalePart(GumballPart p) { return p == GumballPart::ScaleX || p == GumballPart::ScaleY || p == GumballPart::ScaleZ; }
bool isExtrudePart(GumballPart p) { return p == GumballPart::ExtrudeX || p == GumballPart::ExtrudeY || p == GumballPart::ExtrudeZ; }
bool isPlanePart(GumballPart p) { return p == GumballPart::PlaneYZ || p == GumballPart::PlaneZX || p == GumballPart::PlaneXY; }

namespace {

constexpr double kArcRadius = 0.8;                 // arcs, as a fraction of the arrow length
constexpr double kPatchFrom = 0.22, kPatchTo = 0.52;  // patches

GumballPart part(int kind, int a)
{
    static const GumballPart table[5][3] = {
        {GumballPart::MoveX, GumballPart::MoveY, GumballPart::MoveZ},
        {GumballPart::RotateX, GumballPart::RotateY, GumballPart::RotateZ},
        {GumballPart::ScaleX, GumballPart::ScaleY, GumballPart::ScaleZ},
        {GumballPart::PlaneYZ, GumballPart::PlaneZX, GumballPart::PlaneXY},
        {GumballPart::ExtrudeX, GumballPart::ExtrudeY, GumballPart::ExtrudeZ},
    };
    return table[kind][a];
}

ON_Xform rotation(double angle, const ON_3dVector& axis, const ON_3dPoint& center)
{
    ON_Xform xf;
    xf.Rotation(angle, axis, center);
    return xf;
}

double distanceToSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector d = b - a;
    const double len2 = d * d;
    const double t = len2 > 0 ? std::clamp(((p - a) * d) / len2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * d);
}

bool inQuad(const ON_2dPoint& p, const std::array<ON_2dPoint, 4>& q)
{
    int sign = 0;
    for (int i = 0; i < 4; ++i) {
        const ON_2dPoint &a = q[size_t(i)], &b = q[size_t((i + 1) % 4)];
        const double c = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        const int s = c > 0 ? 1 : (c < 0 ? -1 : 0);
        if (s == 0) continue;
        if (sign == 0) sign = s;
        else if (s != sign) return false;
    }
    return true;
}

// The point of the axis line (through the frame's origin, unit direction) nearest the view ray, as a
// distance from the origin.
std::optional<double> alongAxis(const ON_3dPoint& o, const ON_3dVector& axis, const ON_Line& ray)
{
    double a = 0, b = 0;
    if (!ON_Intersect(ray, ON_Line(o, o + axis), &a, &b)) return std::nullopt;  // parallel
    return b;
}

std::optional<ON_3dPoint> onPlane(const ON_Plane& plane, const ON_Line& ray)
{
    double t = 0;
    if (!ON_Intersect(ray, plane, &t)) return std::nullopt;
    return ray.PointAt(t);
}

}  // namespace

std::vector<ON_3dPoint> GumballShape::arc(int a) const
{
    const ON_3dVector u = axis((a + 1) % 3), v = axis((a + 2) % 3);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 24; ++i) {
        const double t = 0.5 * ON_PI * i / 24;
        pts.push_back(frame.origin + kArcRadius * size * (std::cos(t) * u + std::sin(t) * v));
    }
    return pts;
}

std::array<ON_3dPoint, 4> GumballShape::patch(int a) const
{
    const ON_3dVector u = axis((a + 1) % 3) * size, v = axis((a + 2) % 3) * size;
    const ON_3dPoint o = frame.origin;
    return {o + kPatchFrom * u + kPatchFrom * v, o + kPatchTo * u + kPatchFrom * v, o + kPatchTo * u + kPatchTo * v,
            o + kPatchFrom * u + kPatchTo * v};
}

GumballShape gumballShape(const ON_Plane& frame, double size, double pixels, const Projector& project)
{
    GumballShape g;
    g.frame = frame;
    g.size = size;
    const ON_2dPoint o = project(frame.origin);
    ON_2dVector s[3];
    for (int a = 0; a < 3; ++a) s[a] = project(g.tip(a)) - o;
    for (int a = 0; a < 3; ++a) {
        g.axisShown[size_t(a)] = s[a].Length() > 0.25 * pixels;
        // The plane of the other two axes on screen: its area against a square of the arrow's length.
        const ON_2dVector& u = s[(a + 1) % 3];
        const ON_2dVector& v = s[(a + 2) % 3];
        g.planeShown[size_t(a)] = std::abs(u.x * v.y - u.y * v.x) > 0.12 * pixels * pixels;
    }
    return g;
}

unsigned gumballHandleOf(GumballPart p)
{
    if (p == GumballPart::None) return 0;
    if (isRotatePart(p)) return GumballRotateHandles;
    if (isScalePart(p)) return GumballScaleHandles;
    return GumballMoveHandles;
}

GumballPart gumballPick(const GumballShape& g, const Projector& project, const ON_2dPoint& cursor)
{
    // Only the handles shown (G / R / S): the others are left out of the search, so what lies under them is found.
    const bool move = g.handles & GumballMoveHandles, rot = g.handles & GumballRotateHandles, scale = g.handles & GumballScaleHandles;
    const ON_2dPoint o = project(g.frame.origin);
    if (move && cursor.DistanceTo(o) <= 8) return GumballPart::Center;
    for (int a = 0; a < 3; ++a)
        if (scale && g.axisShown[size_t(a)] && cursor.DistanceTo(project(g.scaleBox(a))) <= 7) return part(2, a);
    for (int a = 0; a < 3; ++a)
        if (move && g.extrudable && g.axisShown[size_t(a)] && cursor.DistanceTo(project(g.extrudeDot(a))) <= 6) return part(4, a);
    for (int a = 0; a < 3; ++a)
        if (move && g.axisShown[size_t(a)] && distanceToSegment(cursor, o, project(g.tip(a))) <= 6) return part(0, a);
    for (int a = 0; a < 3; ++a) {
        if (!move || !g.planeShown[size_t(a)]) continue;
        const auto q3 = g.patch(a);
        const std::array<ON_2dPoint, 4> q{project(q3[0]), project(q3[1]), project(q3[2]), project(q3[3])};
        if (inQuad(cursor, q)) return part(3, a);
    }
    for (int a = 0; a < 3; ++a) {
        if (!rot || !g.planeShown[size_t(a)]) continue;
        const auto pts = g.arc(a);
        for (size_t i = 1; i < pts.size(); ++i)
            if (distanceToSegment(cursor, project(pts[i - 1]), project(pts[i])) <= 6) return part(1, a);
    }
    return GumballPart::None;
}

ON_Plane gumballAxes(const Document& doc, GumballAlign align, const ON_Plane& cplane)
{
    if (align == GumballAlign::World) return ON_Plane::World_xy;
    if (const ON_Plane f = subdPartFrame(doc); f.IsValid()) return f;  // one SubD face or edge picked
    if (align == GumballAlign::CPlane) return cplane;
    const Object* first = nullptr;
    for (ObjectId id : transformTargets(doc)) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (!first) {
            first = o;
            continue;
        }
        const bool same = o->frame.xaxis * first->frame.xaxis > 1 - 1e-9 && o->frame.zaxis * first->frame.zaxis > 1 - 1e-9;
        if (!same) return cplane;
    }
    return first ? first->frame : cplane;
}

ON_3dPoint gumballCenter(const Document& doc)
{
    ON_BoundingBox box;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id)) box.Union(o->geometry->BoundingBox());
    for (const auto& [id, idx] : doc.selectedPoints())
        if (const Object* o = doc.find(id)) {
            const auto pts = shownPoints(doc, id);  // edit points under EditPtOn (card undo_edit_more)
            for (int i : idx)
                if (i >= 0 && size_t(i) < pts.size()) box.Set(pts[size_t(i)], true);
        }
    return box.IsValid() ? box.Center() : ON_3dPoint::UnsetPoint;
}

GumballPin pinGumball(const Document& doc, const ON_3dPoint& at)
{
    return {doc.selected(), doc.selectedPoints(), gumballCenter(doc), at};
}

ON_3dPoint gumballCenter(const Document& doc, const std::optional<GumballPin>& pin)
{
    const ON_3dPoint box = gumballCenter(doc);
    if (pin && box.IsValid() && pin->at.IsValid() && pin->selected == doc.selected() && pin->points == doc.selectedPoints() &&
        box.DistanceTo(pin->boxCenter) <= 1e-9 * std::max(1.0, box.DistanceTo(ON_3dPoint::Origin)))
        return pin->at;
    return box;
}

GumballDrag gumballDrag(const GumballShape& g, GumballPart p, const ON_Line& from, const ON_Line& to,
                        const ON_Plane& cplane, const std::optional<ON_3dPoint>& snap, bool ortho, double rotateStep)
{
    GumballDrag out;
    const ON_3dPoint o = g.frame.origin;
    const int a = gumballAxis(p);
    if (isMovePart(p) || isScalePart(p) || isExtrudePart(p)) {
        const ON_3dVector axis = g.axis(a);
        const auto t0 = alongAxis(o, axis, from);
        std::optional<double> t1 = snap ? std::optional<double>((*snap - o) * axis) : alongAxis(o, axis, to);
        if (!t0 || !t1) return out;
        if (isMovePart(p) || isExtrudePart(p)) {
            // Snapped: the centre goes exactly to the snap (along the axis); otherwise the move follows
            // the cursor from where the drag began.
            const double d = snap ? *t1 : *t1 - *t0;
            out.move = d * axis;
            out.xf = ON_Xform::TranslationTransformation(out.move);
            out.value = d;
        } else {
            if (std::abs(*t0) < 1e-9 * g.size) return out;
            const double f = *t1 / *t0;
            double s[3] = {1, 1, 1};
            s[a] = f;
            out.xf = ON_Xform::ScaleTransformation(g.frame, s[0], s[1], s[2]);
            out.value = f;
        }
        out.ok = true;
        return out;
    }
    if (isPlanePart(p) || p == GumballPart::Center) {
        const ON_Plane plane = p == GumballPart::Center ? ON_Plane(o, cplane.xaxis, cplane.yaxis) : ON_Plane(o, g.axis(a));
        const auto p0 = onPlane(plane, from);
        auto p1 = snap ? std::optional<ON_3dPoint>(plane.ClosestPointTo(*snap)) : onPlane(plane, to);
        if (!p0 || !p1) return out;
        if (ortho && !snap) {
            // Ortho keeps the move along one of the gumball's own axes (they follow a turned object): the
            // two in the plane being dragged in.
            ON_Plane along = plane;
            if (p == GumballPart::Center) {
                // The centre moves in the construction plane; use the gumball's axes when they lie in it.
                if (std::abs(g.frame.zaxis * cplane.zaxis) > 1 - 1e-9) along = ON_Plane(o, g.frame.xaxis, g.frame.yaxis);
            } else {
                along = ON_Plane(o, g.axis((a + 1) % 3), g.axis((a + 2) % 3));
            }
            p1 = orthoPoint(*p0, *p1, along);
        }
        // Snapped: the centre itself lands on the snap (in the plane), not the point where the drag began.
        out.move = snap ? *p1 - o : *p1 - *p0;
        out.xf = ON_Xform::TranslationTransformation(out.move);
        out.value = out.move.Length();
        out.ok = true;
        return out;
    }
    if (isRotatePart(p)) {
        const ON_3dVector axis = g.axis(a);
        const ON_Plane plane(o, axis);
        const auto p0 = onPlane(plane, from), p1 = onPlane(plane, to);
        if (!p0 || !p1) return out;
        const ON_3dVector v0 = *p0 - o, v1 = *p1 - o;
        if (v0.Length() < 1e-9 * g.size || v1.Length() < 1e-9 * g.size) return out;
        double angle = std::atan2(ON_CrossProduct(v0, v1) * axis, v0 * v1);
        if (ortho) angle = std::round(angle / (ON_PI / 2)) * (ON_PI / 2);  // Ortho: quarter turns only
        else if (rotateStep > 1e-9) {  // rotation snap (docs/commands/subd_keys_modes.md)
            const double step = rotateStep * ON_PI / 180.0;
            angle = std::round(angle / step) * step;
        }
        out.xf = rotation(angle, axis, o);
        out.value = angle * 180.0 / ON_PI;
        out.ok = true;
        return out;
    }
    return out;
}

std::optional<ON_Xform> gumballTyped(const ON_Plane& frame, GumballPart p, double value)
{
    const int a = gumballAxis(p);
    if (a < 0) return std::nullopt;
    const ON_3dVector axis = a == 0 ? frame.xaxis : (a == 1 ? frame.yaxis : frame.zaxis);
    if (isMovePart(p) || isExtrudePart(p)) return ON_Xform::TranslationTransformation(value * axis);
    if (isRotatePart(p)) return rotation(value * ON_PI / 180.0, axis, frame.origin);
    if (isScalePart(p)) {
        if (std::abs(value) < 1e-12) return std::nullopt;
        double s[3] = {1, 1, 1};
        s[a] = value;
        return ON_Xform::ScaleTransformation(frame, s[0], s[1], s[2]);
    }
    return std::nullopt;
}

std::string gumballReadout(const Document& doc, GumballPart p, double value)
{
    char buf[64];
    if (isRotatePart(p)) std::snprintf(buf, sizeof buf, "%.2f°", value);
    else if (isScalePart(p)) std::snprintf(buf, sizeof buf, "×%.4f", value);
    else return lengthText(doc, value);
    return buf;
}

std::vector<Extrusion> gumballExtrusions(const Document& doc, const ON_3dVector& v)
{
    std::vector<Extrusion> out;
    const double tol = doc.absoluteTolerance();
    for (ObjectId id : doc.selected()) {
        const Object* o = doc.find(id);
        if (!o) continue;
        std::unique_ptr<ON_Brep> b;
        if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
            std::string why;
            b = extrudeCurve(*c, v, false, tol, why);
        } else if (const auto* s = ON_Brep::Cast(o->geometry.get())) {
            b = extrudeBrep(*s, v, tol);
        }
        if (b) out.push_back({std::move(b), o->layer, o->frame});
    }
    return out;
}

bool canGumballExtrude(const Document& doc)
{
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id)) {
            if (ON_Curve::Cast(o->geometry.get())) return true;
            if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && !b->IsSolid()) return true;
        }
    return false;
}

Preview gumballExtrudePreview(const Document& doc, const ON_3dVector& v)
{
    Preview pv;
    for (const Extrusion& e : gumballExtrusions(doc, v))
        for (PreviewPolyline pl : wireframe(*e.brep)) pv.shapes.push_back(std::move(pl));
    pv.highlight = true;
    return pv;
}

size_t applyGumballExtrude(Document& doc, const ON_3dVector& v)
{
    auto made = gumballExtrusions(doc, v);
    if (made.empty()) return 0;
    doc.beginUndo("Gumball extrude");
    std::vector<ObjectId> ids;
    for (const Extrusion& e : made)
        if (ObjectId id = doc.add(*e.brep, e.layer, &e.frame)) ids.push_back(id);
    doc.setSelection(ids);
    doc.endUndo();
    return ids.size();
}

std::vector<ObjectId> gumballLiveObjects(const Document& doc, bool copy)
{
    if (copy) return doc.selected();
    std::vector<ObjectId> out;
    for (ObjectId id : transformTargets(doc))
        if (!movesPointsOnly(doc, id)) out.push_back(id);
    return out;
}

Preview gumballPreview(const Document& doc, const ON_Xform& xf, bool copy, bool liveOnly)
{
    Preview pv;
    const std::vector<ObjectId> targets = copy ? doc.selected() : transformTargets(doc);
    std::vector<ObjectId> quiet;
    for (ObjectId id : targets) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (!copy && movesPointsOnly(doc, id)) {
            if (auto g = transformedTarget(doc, id, xf)) {
                for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
                for (auto& line : controlPolygons(*g)) pv.guides.push_back(std::move(line));
            }
            quiet.push_back(id);
            continue;
        }
        if (liveOnly) continue;
        quiet.push_back(id);
        for (PreviewPolyline pl : wireframe(*o->geometry)) {
            for (ON_3dPoint& p : pl) p.Transform(xf);
            pv.shapes.push_back(std::move(pl));
        }
    }
    pv.highlight = true;
    if (!copy) pv.quiet = quiet;
    return pv;
}

size_t applyGumball(Document& doc, const ON_Xform& xf, bool copy)
{
    size_t n = 0;
    doc.beginUndo(copy ? "Gumball copy" : "Gumball");
    if (copy) {
        std::vector<ObjectId> copies;
        std::vector<std::pair<ObjectId, ObjectId>> made;
        for (ObjectId id : doc.selected()) {
            const Object* o = doc.find(id);
            if (!o) continue;
            std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            if (!g || !g->Transform(xf)) continue;
            subdAfterTransform(*g, xf);
            const ON_Plane frame = transformedFrame(o->frame, xf);
            const int linetype = o->linetype;
            const std::string name = o->name;
            const ON_Color color = o->color;
            const auto look = o->fileLook;
            if (ObjectId c = doc.add(*g, o->layer, &frame)) {
                doc.setObjectFileLook(c, look, &xf);
                doc.copyAttributes(c, linetype, name, color);
                copies.push_back(c);
                made.push_back({id, c});
            }
        }
        doc.copyGroups(made);  // copies form groups of their own
        n = copies.size();
        if (n) doc.setSelection(copies);
    } else {
        // A cage's captives moved with it are left to it (docs/commands/cage_edit.md).
        for (ObjectId id : withoutCaptivesOfMoved(doc, transformTargets(doc)))
            if (auto g = transformedTarget(doc, id, xf))
                if (doc.replace(id, *g, movesPointsOnly(doc, id) ? nullptr : &xf)) ++n;
    }
    doc.endUndo();
    return n;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ClippingDrawing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "core/ClippingPlane.h"
#include "core/ClippingSection.h"
#include "core/Hatch.h"
#include "core/LayerNames.h"
#include "core/Make2D.h"
#include "core/Meshing.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

std::string uuidText(const ON_UUID& id)
{
    char buf[40];
    ON_UuidToString(id, buf);
    return buf;
}

ON_UUID uuidFrom(const std::string& s) { return ON_UuidFromString(s.c_str()); }

std::string userString(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

// World to the plane's own coordinates (x, y along its axes, z along its normal, its origin at 0).
ON_Xform toPlaneCoords(const ON_Plane& p)
{
    ON_Xform x = ON_Xform::Zero4x4;
    const ON_3dVector o(p.origin.x, p.origin.y, p.origin.z);
    const ON_3dVector ax[3] = {p.xaxis, p.yaxis, p.zaxis};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) x[r][c] = ax[r][c];
        x[r][3] = -(ax[r] * o);
    }
    x[3][3] = 1;
    return x;
}

ON_Plane planeOf(const ON_ClippingPlaneSurface& c)
{
    ON_Plane p = c.m_clipping_plane.m_plane;
    p.UpdateEquation();
    return p;
}

bool hasFaces(const ON_Geometry* g)
{
    return ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_Extrusion::Cast(g) || ON_SubD::Cast(g);
}

// The range of the plane's value over the box's corners.
void valueRange(const ON_BoundingBox& box, const ON_PlaneEquation& e, double& lo, double& hi)
{
    lo = 1e300, hi = -1e300;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    for (const ON_3dPoint& c : corners) {
        const double v = e.ValueAt(c);
        lo = std::min(lo, v), hi = std::max(hi, v);
    }
}

std::vector<ON_3dPoint> sampled(const ON_Curve& c, int perSpan = 24)
{
    std::vector<ON_3dPoint> out;
    if (const auto* l = ON_LineCurve::Cast(&c)) return {l->m_line.from, l->m_line.to};
    ON_SimpleArray<ON_3dPoint> pl;
    ON_SimpleArray<double> tl;
    if (const auto* p = ON_PolylineCurve::Cast(&c)) {
        for (int i = 0; i < p->PointCount(); ++i) out.push_back(p->m_pline[i]);
        return out;
    }
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans + 1));
    c.GetSpanVector(knots.data());
    // A degree-1 curve (a polyline as NURBS) needs only its knots.
    const int per = c.Degree() == 1 ? 1 : perSpan;
    for (int s = 0; s < spans; ++s)
        for (int k = 0; k < per; ++k) out.push_back(c.PointAt(knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * k / per));
    out.push_back(c.PointAtEnd());
    return out;
}

bool straight(const ON_Curve& c)
{
    if (ON_LineCurve::Cast(&c)) return true;
    return c.IsLinear(1e-9) && !c.IsClosed();
}

std::string lowerExt(const std::string& path)
{
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return {};
    std::string e = path.substr(dot + 1);
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    return e;
}

// Where a polygon contains a point (even-odd).
bool inside(const std::vector<ON_2dPoint>& l, const ON_2dPoint& s)
{
    bool in = false;
    for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++)
        if ((l[i].y > s.y) != (l[j].y > s.y) && s.x < (l[j].x - l[i].x) * (s.y - l[i].y) / (l[j].y - l[i].y) + l[i].x) in = !in;
    return in;
}

// The length of a curve: Gauss quadrature of |c'| along each span (exact for lines, to rounding for arcs).
double curveLength(const ON_Curve& c)
{
    static const double gx[5] = {0.1488743389816312, 0.4333953941292472, 0.6794095682990244, 0.8650633666889845, 0.9739065285171717};
    static const double gw[5] = {0.2955242247147529, 0.2692667193099963, 0.2190863625159820, 0.1494513491505806, 0.0666713443086881};
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans + 1));
    c.GetSpanVector(knots.data());
    double len = 0;
    for (int s = 0; s < spans; ++s)
        for (int piece = 0; piece < 8; ++piece) {
            const double t0 = knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * piece / 8;
            const double t1 = knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * (piece + 1) / 8;
            const double m = (t0 + t1) / 2, r = (t1 - t0) / 2;
            for (int i = 0; i < 5; ++i)
                for (int sign = -1; sign <= 1; sign += 2) {
                    ON_3dPoint p;
                    ON_3dVector d;
                    c.Ev1Der(m + sign * r * gx[i], p, d);
                    len += gw[i] * r * d.Length();
                }
        }
    return len;
}

// Where the curve crosses the plane (its value changes sign), found on fine samples and narrowed by halving.
std::vector<double> planeCrossings(const ON_Curve& c, const ON_PlaneEquation& e, double tol)
{
    std::vector<double> out;
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans + 1));
    c.GetSpanVector(knots.data());
    const int per = c.Degree() == 1 ? 1 : 48;
    std::vector<double> ts;
    for (int s = 0; s < spans; ++s)
        for (int k = 0; k < per; ++k) ts.push_back(knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * k / per);
    ts.push_back(c.Domain()[1]);
    auto f = [&](double t) { return e.ValueAt(c.PointAt(t)); };
    double prev = f(ts[0]);
    for (size_t i = 1; i < ts.size(); ++i) {
        const double cur = f(ts[i]);
        if ((prev < -tol * 1e-3 && cur > tol * 1e-3) || (prev > tol * 1e-3 && cur < -tol * 1e-3)) {
            double a = ts[i - 1], b = ts[i], fa = prev;
            for (int it = 0; it < 80 && b - a > 1e-14 * std::max(1.0, std::abs(b)); ++it) {
                const double m = 0.5 * (a + b), fm = f(m);
                if ((fa < 0) == (fm < 0)) a = m, fa = fm;
                else b = m;
            }
            out.push_back(0.5 * (a + b));
        }
        prev = cur;
    }
    return out;
}

// One cut of the curves by one plane (see clipSectionCurves).
std::vector<std::unique_ptr<ON_Curve>> clipByPlane(std::vector<std::unique_ptr<ON_Curve>> curves, const ON_Plane& plane,
                                                   const ON_PlaneEquation& e, double tol, bool closeCuts = true)
{
    const ON_Xform W = toPlaneCoords(plane);
    // The closed loops as they were, in the plane's coordinates (for what is inside).
    std::vector<std::vector<ON_2dPoint>> loops;
    for (const auto& c : curves)
        if (c && c->IsClosed()) {
            std::vector<ON_2dPoint> l;
            for (ON_3dPoint p : sampled(*c, 48)) p.Transform(W), l.emplace_back(p.x, p.y);
            loops.push_back(std::move(l));
        }
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    std::vector<ON_3dPoint> cuts;  // where closed loops cross the plane
    bool closedCut = false;
    for (auto& c : curves) {
        if (!c) continue;
        const ON_Interval dom = c->Domain();
        std::vector<double> ts = planeCrossings(*c, e, tol);
        if (ts.empty()) {
            if (e.ValueAt(c->PointAt(dom.Mid())) <= tol) pieces.push_back(std::move(c));
            continue;
        }
        if (c->IsClosed()) {
            closedCut = true;
            for (double t : ts) cuts.push_back(c->PointAt(t));
        }
        std::vector<double> at{dom[0]};
        at.insert(at.end(), ts.begin(), ts.end());
        at.push_back(dom[1]);
        for (size_t i = 0; i + 1 < at.size(); ++i) {
            if (at[i + 1] - at[i] <= 1e-12 * std::max(1.0, dom.Length())) continue;
            if (e.ValueAt(c->PointAt(0.5 * (at[i] + at[i + 1]))) > 0) continue;
            std::unique_ptr<ON_Curve> part(c->DuplicateCurve());
            if (part->Trim(ON_Interval(at[i], at[i + 1]))) pieces.push_back(std::move(part));
        }
    }
    if (!closedCut || !closeCuts) return pieces;
    // The cut closed: along the line where the two planes meet, between neighbouring crossings with the inside between.
    ON_3dVector along = ON_CrossProduct(plane.zaxis, ON_3dVector(e.x, e.y, e.z));
    if (along.Unitize()) {
        std::sort(cuts.begin(), cuts.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) { return (a - plane.origin) * along < (b - plane.origin) * along; });
        for (size_t i = 0; i + 1 < cuts.size(); ++i) {
            if (cuts[i].DistanceTo(cuts[i + 1]) <= tol) continue;
            ON_3dPoint m = 0.5 * (cuts[i] + cuts[i + 1]);
            m.Transform(W);
            int in = 0;
            for (const auto& l : loops) in += inside(l, ON_2dPoint(m.x, m.y)) ? 1 : 0;
            if (in % 2 == 1) pieces.push_back(std::make_unique<ON_LineCurve>(cuts[i], cuts[i + 1]));
        }
    }
    // Pieces joined back into loops.
    ON_SimpleArray<const ON_Curve*> in;
    for (const auto& p : pieces) in.Append(p.get());
    ON_SimpleArray<ON_Curve*> joined;
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (ON_JoinCurves(in, joined, 2 * tol, false) <= 0) return pieces;
    for (int i = 0; i < joined.Count(); ++i) out.emplace_back(joined[i]);
    return out;
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> clipSectionCurves(std::vector<std::unique_ptr<ON_Curve>> curves, const ON_Plane& plane,
                                                         const std::vector<ON_PlaneEquation>& keep, double tol)
{
    for (const ON_PlaneEquation& e : keep) curves = clipByPlane(std::move(curves), plane, e, tol);
    return curves;
}

// ---------------------------------------------------------------- options

std::string clippingDrawingOptionsText(const ClippingDrawingOptions& o)
{
    std::string t = std::string("Projected=") + (o.projected ? "Yes" : "No") + ";Depth=" + num(o.depth) + ";Fill=" + (o.fill ? "Yes" : "No") +
                    ";Place=" + (o.place == DrawingPlace::Flat ? "Flat" : "InPlace") + ";SectionWeight=" + num(o.sectionWeight) +
                    ";ProjectedWeight=" + num(o.projectedWeight);
    if (!o.nested.empty()) {
        t += ";Nested=";
        for (size_t i = 0; i < o.nested.size(); ++i) t += (i ? "," : "") + uuidText(o.nested[i]);
    }
    return t;
}

ClippingDrawingOptions clippingDrawingOptionsFromText(const std::string& text)
{
    ClippingDrawingOptions o;
    std::stringstream ss(text);
    std::string item;
    while (std::getline(ss, item, ';')) {
        const auto eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = item.substr(0, eq), v = item.substr(eq + 1);
        const double d = std::atof(v.c_str());
        if (k == "Projected") o.projected = v == "Yes";
        else if (k == "Depth") o.depth = std::max(0.0, d);
        else if (k == "Fill") o.fill = v == "Yes";
        else if (k == "Place") o.place = v == "InPlace" ? DrawingPlace::InPlace : DrawingPlace::Flat;
        else if (k == "SectionWeight" && d > 0) o.sectionWeight = d;
        else if (k == "ProjectedWeight" && d > 0) o.projectedWeight = d;
        else if (k == "Nested") {
            std::stringstream ids(v);
            std::string one;
            while (std::getline(ids, one, ','))
                if (const ON_UUID id = uuidFrom(one); ON_UuidIsNotNil(id)) o.nested.push_back(id);
        }
    }
    return o;
}

// ---------------------------------------------------------------- making a drawing

bool isClippingDrawingMember(const Object& o) { return !userString(o, kDrawingKey).empty(); }

std::vector<ObjectId> drawnObjects(const Document& doc)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o) || isClippingPlane(*o.geometry) || ON_UuidIsNotNil(o.space)) continue;
        if (!hasFaces(o.geometry.get()) || !userString(o, kDrawingKey).empty()) continue;
        out.push_back(o.id);
    }
    return out;
}

ClippingDrawingParts makeClippingDrawingParts(const Document& doc, const ON_ClippingPlaneSurface& clip,
                                              const ClippingDrawingOptions& options, const std::function<bool(double)>& progress)
{
    ClippingDrawingParts parts;
    const ON_Plane plane = planeOf(clip);
    const ON_Xform W = toPlaneCoords(plane);
    const double tol = doc.absoluteTolerance();
    SectionStyle style = sectionStyle(clip);
    if (!style.on) style = SectionStyle{};
    const auto objects = drawnObjects(doc);
    // NestedClippingDrawing: the other planes that clip the model too (those still there).
    std::vector<ON_PlaneEquation> nested;
    for (const ON_UUID& id : options.nested) {
        const Object* n = doc.findUuid(id);
        const ON_ClippingPlaneSurface* c = n && n->geometry ? asClippingPlane(*n->geometry) : nullptr;
        if (c && c != &clip) nested.push_back(planeOf(*c).plane_equation);
    }
    auto cutAway = [&](const ON_BoundingBox& box) {
        for (const ON_PlaneEquation& e : nested) {
            double lo = 0, hi = 0;
            valueRange(box, e, lo, hi);
            if (lo > tol) return true;
        }
        return false;
    };

    // The sections, their fills, and the regions they cover (for the lines behind them).
    std::vector<std::vector<std::vector<ON_3dPoint>>> covers;
    for (size_t k = 0; k < objects.size(); ++k) {
        if (progress && !progress(0.2 * double(k) / double(objects.size()))) {
            parts.stopped = true;
            return parts;
        }
        const Object* o = doc.find(objects[k]);
        const ON_Geometry& g = *o->geometry;
        double lo = 0, hi = 0;
        valueRange(g.BoundingBox(), plane.plane_equation, lo, hi);
        if (lo > tol || hi < -tol || cutAway(g.BoundingBox())) continue;
        auto cut = exactSectionCurves(g, plane, tol);
        if (!nested.empty()) cut = clipSectionCurves(std::move(cut), plane, nested, tol);
        std::vector<std::unique_ptr<ON_Curve>> closed;
        std::vector<std::vector<ON_3dPoint>> loops;
        for (auto& c : cut) {
            if (!c) continue;
            if (c->IsClosed()) loops.push_back(sampled(*c));
            std::unique_ptr<ON_Curve> flat(c->DuplicateCurve());
            if (!flat->Transform(W)) continue;
            if (flat->IsClosed()) closed.emplace_back(flat->DuplicateCurve());
            parts.section.push_back(std::move(flat));
        }
        if (!capsWhenCut(g) || closed.empty()) continue;
        covers.push_back(std::move(loops));
        if (!options.fill || style.fill == SectionFill::None) continue;
        std::vector<const ON_Curve*> list;
        for (const auto& c : closed) list.push_back(c.get());
        const int pattern = style.fill == SectionFill::Hatch ? style.pattern : 0;
        const double scale = style.fill == SectionFill::Hatch ? style.patternScale : 1;
        for (auto& h : makeHatches(list, ON_xy_plane, pattern, 0, scale, tol)) {
            ClippingDrawingParts::Fill f;
            f.hatch = std::move(h);
            f.pattern = pattern;
            f.color = style.color != ON_Color::UnsetColor ? style.color : doc.displayColor(*o);
            parts.fills.push_back(std::move(f));
        }
    }

    // The lines seen behind the plane.
    if (options.projected) {
        std::vector<std::shared_ptr<const ON_Geometry>> seen;
        for (ObjectId id : objects) {
            const Object* o = doc.find(id);
            double lo = 0, hi = 0;
            valueRange(o->geometry->BoundingBox(), plane.plane_equation, lo, hi);
            if (lo > tol || cutAway(o->geometry->BoundingBox())) continue;  // all of it cut away
            if (options.depth > 0 && hi < -options.depth - tol) continue;  // all of it further than the depth
            if (const auto* e = ON_Extrusion::Cast(o->geometry.get())) {
                if (std::shared_ptr<ON_Brep> b(e->BrepForm()); b) seen.push_back(b);
            } else if (ON_SubD::Cast(o->geometry.get())) {
                if (auto m = cachedMesh(o->geometry)) {
                    auto mesh = std::make_shared<ON_Mesh>();
                    for (const ON_3dPoint& v : m->vertices) mesh->SetVertex(mesh->VertexCount(), v);
                    for (const auto& f : m->faces) mesh->SetQuad(mesh->FaceCount(), f[0], f[1], f[2], f[3]);
                    seen.push_back(mesh);
                }
            } else {
                seen.push_back(o->geometry);
            }
        }
        Make2DView view;
        view.name = "Clipping";
        view.perspective = false;
        view.eye = plane.origin;
        view.right = plane.xaxis;
        view.up = plane.yaxis;
        view.forward = -plane.zaxis;
        Make2DOptions mo;
        mo.tangents = false;
        mo.keep.push_back(plane.plane_equation);
        if (options.depth > 0) {
            ON_PlaneEquation back = plane.plane_equation;
            back.x = -back.x, back.y = -back.y, back.z = -back.z, back.d = -back.d - options.depth * plane.zaxis.Length();
            mo.keep.push_back(back);
        }
        for (const ON_PlaneEquation& e : nested) mo.keep.push_back(e);
        mo.covers = covers;
        if (progress) mo.progress = [&](double f) { return progress(0.2 + 0.8 * f); };
        Make2DResult r = make2D(seen, view, mo, tol);
        if (r.stopped) {
            parts.stopped = true;
            return parts;
        }
        // A projected line lying along a section line (a face seen edge-on at the cut) is left to the section line.
        ON_BoundingBox box;
        std::vector<std::vector<ON_3dPoint>> sections;
        for (const auto& c : parts.section) c->GetBoundingBox(box, true), sections.push_back(sampled(*c, 32));
        const double near = std::max(10 * tol, box.IsValid() ? 1e-4 * box.Diagonal().Length() : 0.0);
        auto onSection = [&](const ON_3dPoint& p) {
            for (const auto& s : sections)
                for (size_t i = 0; i + 1 < s.size(); ++i) {
                    const ON_Line seg(s[i], s[i + 1]);
                    double t = 0;
                    seg.ClosestPointTo(p, &t);
                    if (seg.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(p) <= near) return true;
                }
            return false;
        };
        // Make2D keeps the nested planes' sides only to its sampling: a plane square to the drawing (seen edge on) cuts
        // the lines exactly, along its line in the drawing.
        for (const ON_PlaneEquation& e : nested) {
            const ON_3dVector n(e.x, e.y, e.z);
            if (std::abs(n * plane.zaxis) > 1e-9 * n.Length()) continue;
            ON_PlaneEquation flat;
            flat.x = n * plane.xaxis, flat.y = n * plane.yaxis, flat.z = 0, flat.d = e.ValueAt(plane.origin);
            r.visible = clipByPlane(std::move(r.visible), ON_xy_plane, flat, tol, false);
        }
        for (auto& c : r.visible) {
            bool along = !sections.empty();
            const ON_Interval dom = c->Domain();
            for (int k = 0; k <= 8 && along; ++k)
                if (!onSection(c->PointAt(dom.ParameterAt(k / 8.0)))) {
                    along = false;
                    break;
                }
            if (!along) parts.projected.push_back(std::move(c));
        }
    }
    if (progress) progress(1);
    for (const auto& c : parts.section) c->GetBoundingBox(parts.box, true);
    for (const auto& c : parts.projected) c->GetBoundingBox(parts.box, true);
    for (const auto& f : parts.fills) f.hatch->GetBoundingBox(parts.box, true);
    return parts;
}

ON_Xform drawingPlacement(const ON_Plane& plane, DrawingPlace place, const ON_2dVector& offset)
{
    if (place == DrawingPlace::Flat) return ON_Xform::TranslationTransformation(offset.x, offset.y, 0);
    ON_Xform x = ON_Xform::Zero4x4;
    const ON_3dVector ax[3] = {plane.xaxis, plane.yaxis, plane.zaxis};
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) x[r][c] = ax[c][r];
    x[0][3] = plane.origin.x, x[1][3] = plane.origin.y, x[2][3] = plane.origin.z;
    x[3][3] = 1;
    return x;
}

// ---------------------------------------------------------------- drawings in the document

ClippingDrawingInfo clippingDrawingOf(const Document& doc, ObjectId member)
{
    ClippingDrawingInfo info;
    const Object* m = doc.find(member);
    if (!m) return info;
    const std::string key = userString(*m, kDrawingKey);
    if (key.empty()) return info;
    info.id = uuidFrom(key);
    info.source = uuidFrom(userString(*m, kDrawingSourceKey));
    info.options = clippingDrawingOptionsFromText(userString(*m, kDrawingOptionsKey));
    double x = 0, y = 0;
    if (std::sscanf(userString(*m, kDrawingOffsetKey).c_str(), "%lf,%lf", &x, &y) == 2) info.offset = ON_2dVector(x, y);
    info.layer = m->layer;
    for (const Object& o : doc.objects())
        if (userString(o, kDrawingKey) == key) info.members.push_back(o.id);
    return info;
}

std::vector<ClippingDrawingInfo> clippingDrawings(const Document& doc)
{
    std::vector<ClippingDrawingInfo> out;
    std::vector<std::string> seen;
    for (const Object& o : doc.objects()) {
        const std::string key = userString(o, kDrawingKey);
        if (key.empty() || std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        out.push_back(clippingDrawingOf(doc, o.id));
    }
    return out;
}

std::string clippingPlaneName(const Document& doc, ObjectId plane)
{
    const Object* p = doc.find(plane);
    if (p && !p->name.empty()) return p->name;
    int n = 0;
    for (const Object& o : doc.objects())
        if (o.geometry && isClippingPlane(*o.geometry)) {
            ++n;
            if (o.id == plane) break;
        }
    char buf[48];
    std::snprintf(buf, sizeof buf, "Clipping plane %02d", n);
    return buf;
}

std::vector<ObjectId> addClippingDrawing(Document& doc, ClippingDrawingParts& parts, ClippingDrawingInfo& info,
                                         const std::string& planeName)
{
    std::vector<ObjectId> made;
    const Object* src = doc.findUuid(info.source);
    const ON_ClippingPlaneSurface* clip = src && src->geometry ? asClippingPlane(*src->geometry) : nullptr;
    if (!clip) return made;
    if (ON_UuidIsNil(info.id)) ON_CreateUuid(info.id);
    // The layer: ClippingDrawings::<plane name>, made when missing.
    int layer = info.layer;
    if (layer < 0 || layer >= int(doc.layers().size())) {
        int parent = -1;
        for (int i = 0; i < int(doc.layers().size()); ++i)
            if (doc.layers()[size_t(i)].parent < 0 && doc.layers()[size_t(i)].name == "ClippingDrawings") parent = i;
        if (parent < 0) {
            Layer l;
            l.name = "ClippingDrawings";
            parent = doc.addLayer(l);
        }
        for (int i = 0; i < int(doc.layers().size()); ++i)
            if (doc.layers()[size_t(i)].parent == parent && doc.layers()[size_t(i)].name == planeName) layer = i;
        if (layer < 0) {
            Layer l;
            l.name = planeName;
            l.parent = parent;
            layer = doc.addLayer(l);
        }
        info.layer = layer;
    }
    const ON_Xform P = drawingPlacement(planeOf(*clip), info.options.place, info.offset);
    std::string groupName = "ClippingDrawing " + planeName;
    for (int n = 2;; ++n) {
        bool taken = false;
        for (const GroupRef& g : doc.groups()) taken = taken || g.name == groupName;
        if (!taken) break;
        groupName = "ClippingDrawing " + planeName + " (" + std::to_string(n) + ")";
    }
    const GroupRef group{doc.newGroupId(), groupName};
    auto strings = [&](const char* role) {
        return std::vector<std::pair<std::string, std::string>>{
            {kDrawingKey, uuidText(info.id)},
            {kDrawingSourceKey, uuidText(info.source)},
            {kDrawingOptionsKey, clippingDrawingOptionsText(info.options)},
            {kDrawingOffsetKey, num(info.offset.x) + "," + num(info.offset.y)},
            {kDrawingRoleKey, role}};
    };
    auto put = [&](ON_Geometry& g, const char* role, double weight) -> ObjectId {
        if (!g.Transform(P)) return 0;
        const ObjectId id = doc.add(g, layer);
        if (!id) return 0;
        doc.setGroups(id, {group});
        doc.setObjectUserStrings(id, strings(role));
        if (weight > 0) doc.setObjectPrintWidth(id, weight);
        made.push_back(id);
        return id;
    };
    // Fills first (drawn under the lines), then the lines behind, the section lines last.
    for (auto& f : parts.fills)
        if (ObjectId id = put(*f.hatch, "Fill", 0)) doc.setObjectColor(id, f.color);
    for (auto& c : parts.projected) put(*c, "Projected", info.options.projectedWeight);
    for (auto& c : parts.section) put(*c, "Section", info.options.sectionWeight);
    info.members = made;
    return made;
}

// ---------------------------------------------------------------- exports

FlatDrawing flatDrawing(const Document& doc, const ClippingDrawingInfo& d, const std::string& name)
{
    FlatDrawing out;
    out.name = name;
    ON_Xform back = ON_Xform::TranslationTransformation(-d.offset.x, -d.offset.y, 0);
    if (d.options.place == DrawingPlace::InPlace) {
        const Object* src = doc.findUuid(d.source);
        const ON_ClippingPlaneSurface* clip = src && src->geometry ? asClippingPlane(*src->geometry) : nullptr;
        // Without its plane, an in-place drawing is laid flat by its own members' plane (the first hatch or closed
        // curve); failing that, as it lies.
        if (clip) back = toPlaneCoords(planeOf(*clip));
        else back = ON_Xform::IdentityTransformation;
    }
    for (ObjectId id : d.members) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g || !g->Transform(back)) continue;
        const ON_Color colour = doc.displayColor(*o);
        if (const auto* c = ON_Curve::Cast(g.get())) {
            FlatDrawing::Line l;
            for (const ON_3dPoint& p : sampled(*c)) l.points.push_back(ON_2dPoint(p.x, p.y));
            l.isLine = straight(*c);
            l.weight = o->printWidth > 0 ? o->printWidth : 0.25;
            l.color = colour;
            l.role = userString(*o, kDrawingRoleKey) == "Projected" ? "Projected" : "Section";
            for (const auto& p : l.points) out.box.Set(ON_3dPoint(p.x, p.y, 0), true);
            out.lines.push_back(std::move(l));
        } else if (const auto* h = ON_Hatch::Cast(g.get())) {
            FlatDrawing::Fill f;
            for (const auto& loop : hatchLoops(*h)) {
                std::vector<ON_2dPoint> pts;
                for (const ON_3dPoint& p : loop) pts.push_back(ON_2dPoint(p.x, p.y));
                f.loops.push_back(std::move(pts));
            }
            const ON_HatchPattern& pat = doc.hatchPattern(h->PatternIndex());
            const ON_String pn(pat.Name());
            f.pattern = pn.IsEmpty() ? "Solid" : std::string(static_cast<const char*>(pn));
            f.solid = fillsSolid(pat);
            f.patternAngle = h->PatternRotation();
            f.patternScale = h->PatternScale();
            if (!f.solid)
                for (const auto& line : hatchLines(*h, pat)) {
                    std::vector<ON_2dPoint> pts;
                    for (const ON_3dPoint& p : line) pts.push_back(ON_2dPoint(p.x, p.y));
                    f.patternLines.push_back(std::move(pts));
                }
            f.color = colour;
            for (const auto& l : f.loops)
                for (const auto& p : l) out.box.Set(ON_3dPoint(p.x, p.y, 0), true);
            out.fills.push_back(std::move(f));
        }
    }
    return out;
}

namespace {

struct Placed {
    const FlatDrawing* d;
    double dx = 0, dy = 0;  // added to the drawing's own coordinates
};

// Side by side, left to right, bottoms lined up, a gap apart.
std::vector<Placed> layOut(const std::vector<FlatDrawing>& drawings, ON_BoundingBox& all)
{
    std::vector<Placed> out;
    double height = 0;
    for (const auto& d : drawings)
        if (d.box.IsValid()) height = std::max(height, d.box.m_max.y - d.box.m_min.y);
    const double gap = std::max(height * 0.2, 1.0);
    double x = 0;
    for (const auto& d : drawings) {
        if (!d.box.IsValid()) continue;
        Placed p{&d, x - d.box.m_min.x, -d.box.m_min.y};
        out.push_back(p);
        all.Set(ON_3dPoint(x, 0, 0), true);
        all.Set(ON_3dPoint(x + d.box.m_max.x - d.box.m_min.x, d.box.m_max.y - d.box.m_min.y, 0), true);
        x += d.box.m_max.x - d.box.m_min.x + gap;
    }
    return out;
}

// DXF's standard line weights (hundredths of a millimetre).
int dxfWeight(double mm)
{
    static const int w[] = {0, 5, 9, 13, 15, 18, 20, 25, 30, 35, 40, 50, 53, 60, 70, 80, 90, 100, 106, 120, 140, 158, 200, 211};
    int best = 25;
    double diff = 1e300;
    for (int v : w)
        if (std::abs(v - mm * 100) < diff) diff = std::abs(v - mm * 100), best = v;
    return best;
}

int dxfUnits(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Inches: return 1;
    case ON::LengthUnitSystem::Feet: return 2;
    case ON::LengthUnitSystem::Millimeters: return 4;
    case ON::LengthUnitSystem::Centimeters: return 5;
    case ON::LengthUnitSystem::Meters: return 6;
    default: return 0;
    }
}

std::string dxf(const std::vector<FlatDrawing>& drawings, ON::LengthUnitSystem units, const std::vector<ON_HatchPattern>* patterns)
{
    (void)patterns;
    ON_BoundingBox all;
    const auto placed = layOut(drawings, all);
    std::ostringstream o;
    auto g = [&](int code, const std::string& v) { o << code << "\n" << v << "\n"; };
    auto gd = [&](int code, double v) { g(code, num(v)); };
    g(0, "SECTION"), g(2, "HEADER");
    g(9, "$ACADVER"), g(1, "AC1015");
    g(9, "$INSUNITS"), g(70, std::to_string(dxfUnits(units)));
    g(0, "ENDSEC");
    g(0, "SECTION"), g(2, "ENTITIES");
    auto colour = [&](const ON_Color& c) { g(420, std::to_string((c.Red() << 16) | (c.Green() << 8) | c.Blue())); };
    for (const Placed& p : placed) {
        for (const auto& f : p.d->fills) {
            g(0, "HATCH"), g(100, "AcDbEntity"), g(8, "Fill"), colour(f.color), g(100, "AcDbHatch");
            gd(10, 0), gd(20, 0), gd(30, 0), gd(210, 0), gd(220, 0), gd(230, 1);
            g(2, f.solid ? "SOLID" : f.pattern), g(70, f.solid ? "1" : "0"), g(71, "0");
            g(91, std::to_string(f.loops.size()));
            for (size_t i = 0; i < f.loops.size(); ++i) {
                auto loop = f.loops[i];
                if (loop.size() > 1 && loop.front().DistanceTo(loop.back()) < 1e-12) loop.pop_back();
                g(92, i == 0 ? "3" : "2");  // polyline + external (the outline); polyline (a hole)
                g(72, "0"), g(73, "1"), g(93, std::to_string(loop.size()));
                for (const auto& q : loop) gd(10, q.x + p.dx), gd(20, q.y + p.dy);
                g(97, "0");
            }
            g(75, "1"), g(76, "1");
            if (!f.solid) gd(52, f.patternAngle * 180 / ON_PI), gd(41, f.patternScale), g(77, "0"), g(78, "0");
            g(98, "0");
        }
        auto lines = [&](const char* layer) {
            for (const auto& l : p.d->lines) {
                if (l.role != layer) continue;
                if (l.isLine && l.points.size() == 2) {
                    g(0, "LINE"), g(100, "AcDbEntity"), g(8, layer), colour(l.color), g(370, std::to_string(dxfWeight(l.weight)));
                    g(100, "AcDbLine");
                    gd(10, l.points[0].x + p.dx), gd(20, l.points[0].y + p.dy), gd(30, 0);
                    gd(11, l.points[1].x + p.dx), gd(21, l.points[1].y + p.dy), gd(31, 0);
                    continue;
                }
                auto pts = l.points;
                const bool closed = pts.size() > 2 && pts.front().DistanceTo(pts.back()) < 1e-12;
                if (closed) pts.pop_back();
                g(0, "LWPOLYLINE"), g(100, "AcDbEntity"), g(8, layer), colour(l.color), g(370, std::to_string(dxfWeight(l.weight)));
                g(100, "AcDbPolyline"), g(90, std::to_string(pts.size())), g(70, closed ? "1" : "0");
                for (const auto& q : pts) gd(10, q.x + p.dx), gd(20, q.y + p.dy);
            }
        };
        lines("Projected");
        lines("Section");
    }
    g(0, "ENDSEC"), g(0, "EOF");
    return o.str();
}

std::string hex(const ON_Color& c)
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return buf;
}

std::string svg(const std::vector<FlatDrawing>& drawings, double toMm, double scale)
{
    ON_BoundingBox all;
    const auto placed = layOut(drawings, all);
    const double margin = 5;  // mm
    const double k = toMm / scale;
    const double w = (all.IsValid() ? (all.m_max.x - all.m_min.x) * k : 0) + 2 * margin;
    const double h = (all.IsValid() ? (all.m_max.y - all.m_min.y) * k : 0) + 2 * margin;
    std::ostringstream o;
    auto X = [&](double x) { return num(margin + x * k); };
    auto Y = [&](double y) { return num(h - margin - y * k); };
    o << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << num(w) << "mm\" height=\"" << num(h) << "mm\" viewBox=\"0 0 "
      << num(w) << " " << num(h) << "\">\n";
    for (const Placed& p : placed) {
        std::string id = p.d->name;
        for (char& ch : id)
            if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-' && ch != '_') ch = '_';
        o << " <g id=\"" << id << "\">\n";
        for (const auto& f : p.d->fills) {
            o << "  <path class=\"fill\" fill-rule=\"evenodd\" stroke=\"none\" fill=\"" << hex(f.color) << "\"" << (f.solid ? "" : " fill-opacity=\"0\"")
              << " d=\"";
            for (const auto& l : f.loops) {
                for (size_t i = 0; i < l.size(); ++i) o << (i ? " L" : "M") << X(l[i].x + p.dx) << "," << Y(l[i].y + p.dy);
                o << " Z ";
            }
            o << "\"/>\n";
            for (const auto& l : f.patternLines) {
                o << "  <path class=\"pattern\" fill=\"none\" stroke=\"" << hex(f.color) << "\" stroke-width=\"0.13\" d=\"";
                for (size_t i = 0; i < l.size(); ++i) o << (i ? " L" : "M") << X(l[i].x + p.dx) << "," << Y(l[i].y + p.dy);
                o << "\"/>\n";
            }
        }
        for (const auto& l : p.d->lines) {
            o << "  <path class=\"line\" fill=\"none\" stroke=\"" << hex(l.color) << "\" stroke-width=\"" << num(l.weight)
              << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\" d=\"";
            for (size_t i = 0; i < l.points.size(); ++i) o << (i ? " L" : "M") << X(l.points[i].x + p.dx) << "," << Y(l.points[i].y + p.dy);
            o << "\"/>\n";
        }
        o << " </g>\n";
    }
    o << "</svg>\n";
    return o.str();
}

std::string pdf(const std::vector<FlatDrawing>& drawings, double toMm, double scale)
{
    ON_BoundingBox all;
    const auto placed = layOut(drawings, all);
    const double pt = 72.0 / 25.4;  // points per mm
    const double margin = 5 * pt;
    const double k = toMm / scale * pt;
    const double w = (all.IsValid() ? (all.m_max.x - all.m_min.x) * k : 0) + 2 * margin;
    const double h = (all.IsValid() ? (all.m_max.y - all.m_min.y) * k : 0) + 2 * margin;
    std::ostringstream c;
    auto P = [&](const ON_2dPoint& q, const Placed& p) { return num(margin + (q.x + p.dx) * k) + " " + num(margin + (q.y + p.dy) * k); };
    auto rgb = [&](const ON_Color& col) { return num(col.Red() / 255.0) + " " + num(col.Green() / 255.0) + " " + num(col.Blue() / 255.0); };
    c << "1 J 1 j\n";
    for (const Placed& p : placed) {
        for (const auto& f : p.d->fills) {
            if (f.solid) {
                c << rgb(f.color) << " rg\n";
                for (const auto& l : f.loops) {
                    for (size_t i = 0; i < l.size(); ++i) c << P(l[i], p) << (i ? " l\n" : " m\n");
                    c << "h\n";
                }
                c << "f*\n";
            } else {
                c << rgb(f.color) << " RG " << num(0.13 * pt) << " w\n";
                for (const auto& l : f.patternLines) {
                    for (size_t i = 0; i < l.size(); ++i) c << P(l[i], p) << (i ? " l\n" : " m\n");
                    c << "S\n";
                }
            }
        }
        for (const auto& l : p.d->lines) {
            c << rgb(l.color) << " RG " << num(l.weight * pt) << " w\n";
            for (size_t i = 0; i < l.points.size(); ++i) c << P(l.points[i], p) << (i ? " l\n" : " m\n");
            c << "S\n";
        }
    }
    const std::string content = c.str();
    std::ostringstream o;
    std::vector<size_t> at;
    o << "%PDF-1.4\n";
    auto obj = [&](const std::string& body) {
        at.push_back(size_t(o.tellp()));
        o << at.size() << " 0 obj\n" << body << "\nendobj\n";
    };
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    obj("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + num(w) + " " + num(h) + "] /Contents 4 0 R /Resources << >> >>");
    obj("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    const size_t xref = size_t(o.tellp());
    o << "xref\n0 " << at.size() + 1 << "\n0000000000 65535 f \n";
    for (size_t a : at) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", a);
        o << buf;
    }
    o << "trailer\n<< /Size " << at.size() + 1 << " /Root 1 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    return o.str();
}

}  // namespace

bool writeFlatDrawings(const std::vector<FlatDrawing>& drawings, const std::string& path, ON::LengthUnitSystem units, double scale,
                       std::string& why)
{
    const std::string ext = lowerExt(path);
    if (!(scale > 0)) return why = tr("The scale must be a positive number."), false;
    const double toMm = ON::UnitScale(units, ON::LengthUnitSystem::Millimeters);
    std::string text;
    if (ext == "dxf") text = dxf(drawings, units, nullptr);
    else if (ext == "svg") text = svg(drawings, toMm > 0 ? toMm : 1, scale);
    else if (ext == "pdf") text = pdf(drawings, toMm > 0 ? toMm : 1, scale);
    else return why = tr("Export to .dxf, .svg or .pdf."), false;
    std::ofstream f(path, std::ios::binary);
    if (!f) return why = tr("Could not write %1.", path), false;
    f << text;
    return bool(f) || (why = tr("Could not write %1.", path), false);
}

// ---------------------------------------------------------------- section info

double enclosedArea(const std::vector<const ON_Curve*>& closed, const ON_Plane& plane)
{
    // 10-point Gauss-Legendre on [-1, 1].
    static const double gx[5] = {0.1488743389816312, 0.4333953941292472, 0.6794095682990244, 0.8650633666889845, 0.9739065285171717};
    static const double gw[5] = {0.2955242247147529, 0.2692667193099963, 0.2190863625159820, 0.1494513491505806, 0.0666713443086881};
    const ON_Xform W = toPlaneCoords(plane);
    std::vector<double> areas;
    std::vector<std::vector<ON_2dPoint>> polys;
    for (const ON_Curve* c : closed) {
        const int spans = std::max(1, c->SpanCount());
        std::vector<double> knots(size_t(spans + 1));
        c->GetSpanVector(knots.data());
        double a = 0;
        auto at = [&](double t, ON_3dPoint& p, ON_3dVector& d) {
            ON_3dPoint q;
            ON_3dVector v;
            c->Ev1Der(t, q, v);
            q.Transform(W);
            v.Transform(W);
            p = q, d = v;
        };
        for (int s = 0; s < spans; ++s)
            for (int piece = 0; piece < 4; ++piece) {
                const double t0 = knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * piece / 4;
                const double t1 = knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * (piece + 1) / 4;
                const double m = (t0 + t1) / 2, r = (t1 - t0) / 2;
                for (int i = 0; i < 5; ++i)
                    for (int sign = -1; sign <= 1; sign += 2) {
                        ON_3dPoint p;
                        ON_3dVector d;
                        at(m + sign * r * gx[i], p, d);
                        a += gw[i] * r * 0.5 * (p.x * d.y - p.y * d.x);
                    }
            }
        areas.push_back(std::abs(a));
        std::vector<ON_2dPoint> poly;
        for (ON_3dPoint p : sampled(*c, 16)) {
            p.Transform(W);
            poly.push_back(ON_2dPoint(p.x, p.y));
        }
        polys.push_back(std::move(poly));
    }
    double total = 0;
    for (size_t i = 0; i < polys.size(); ++i) {
        int depth = 0;
        for (size_t j = 0; j < polys.size(); ++j)
            if (j != i && !polys[i].empty() && polys[j].size() > 2 && inside(polys[j], polys[i].front())) ++depth;
        total += (depth % 2 == 0 ? 1 : -1) * areas[i];
    }
    return total;
}

std::vector<SectionInfoRow> sectionInfo(const Document& doc, const std::vector<ObjectId>& planes)
{
    std::vector<SectionInfoRow> rows;
    const double tol = doc.absoluteTolerance();
    for (ObjectId pid : planes) {
        const Object* po = doc.find(pid);
        const ON_ClippingPlaneSurface* clip = po && po->geometry ? asClippingPlane(*po->geometry) : nullptr;
        if (!clip) continue;
        const ON_Plane plane = planeOf(*clip);
        for (ObjectId id : drawnObjects(doc)) {
            const Object* o = doc.find(id);
            double lo = 0, hi = 0;
            valueRange(o->geometry->BoundingBox(), plane.plane_equation, lo, hi);
            if (lo > tol || hi < -tol) continue;
            const auto cut = exactSectionCurves(*o->geometry, plane, tol);
            if (cut.empty()) continue;
            SectionInfoRow r;
            r.plane = clippingPlaneName(doc, pid);
            r.object = o->name.empty() ? uuidText(o->uuid) : o->name;
            r.layer = layerFullName(doc, o->layer);
            std::vector<const ON_Curve*> closed;
            for (const auto& c : cut) {
                if (!c) continue;
                r.perimeter += curveLength(*c);
                if (c->IsClosed()) closed.push_back(c.get());
            }
            r.closed = capsWhenCut(*o->geometry) && !closed.empty();
            if (r.closed) r.area = enclosedArea(closed, plane);
            rows.push_back(std::move(r));
        }
    }
    return rows;
}

std::string sectionInfoCsv(const std::vector<SectionInfoRow>& rows, ON::LengthUnitSystem units)
{
    auto quoted = [](const std::string& s) {
        if (s.find_first_of(",\"\n") == std::string::npos) return s;
        std::string q = "\"";
        for (char ch : s) q += ch == '"' ? std::string("\"\"") : std::string(1, ch);
        return q + "\"";
    };
    std::string u = "units";
    switch (units) {
    case ON::LengthUnitSystem::Millimeters: u = "mm"; break;
    case ON::LengthUnitSystem::Centimeters: u = "cm"; break;
    case ON::LengthUnitSystem::Meters: u = "m"; break;
    case ON::LengthUnitSystem::Inches: u = "in"; break;
    case ON::LengthUnitSystem::Feet: u = "ft"; break;
    default: break;
    }
    std::string out = "Clipping plane,Object,Layer,Area (" + u + "2),Perimeter (" + u + ")\n";
    for (const auto& r : rows) {
        char a[40], p[40];
        std::snprintf(a, sizeof a, "%.10g", r.area);
        std::snprintf(p, sizeof p, "%.10g", r.perimeter);
        out += quoted(r.plane) + "," + quoted(r.object) + "," + quoted(r.layer) + "," + (r.closed ? std::string(a) : std::string()) + "," +
               p + "\n";
    }
    return out;
}

}  // namespace dn

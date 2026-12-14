// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-C of docs/commands/node_editor_gh.md (补节点): nodes for making things from flat parts. Lay Out Flat puts flat
// pieces on sheets, spaced and numbered; Unroll Surface lays a surface or polysurface flat; Text Along Curve and Segment
// Labels write text along curves and beside a polyline's segments; Overall Bounds gives the box round a set of objects
// (a rectangle when they are flat); Unique Lines drops repeated lines. Our own code; added with addKindSource.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/CurveMath.h"
#include "core/FlatLayout.h"
#include "core/MeshNets.h"
#include "core/Tr.h"
#include "core/Unroll.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsMathsSets.h"
#include "core/nodes/PanelShapes.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

void say(const char* key, const char* text) { addKindDescription(key, text); }

// ---- a flat piece: its plane and points to lay it out by
struct Piece {
    ON_Plane plane = ON_Plane::World_xy;
    std::vector<ON_3dPoint> samples;
    bool ok = false;
};

void sampleCurve(const ON_Curve& c, std::vector<ON_3dPoint>& out, int n = 64)
{
    const ON_Interval d = c.Domain();
    // Each span sampled, so kinks (a polyline's corners) are among the points.
    const int count = c.SpanCount();
    std::vector<double> ts(size_t(std::max(count, 0)) + 1);
    if (count > 0 && c.GetSpanVector(ts.data())) {
        const int per = std::max(2, n / std::max(count, 1));
        for (int s = 0; s < count; ++s)
            for (int i = 0; i < per; ++i) out.push_back(c.PointAt(ts[size_t(s)] + (ts[size_t(s) + 1] - ts[size_t(s)]) * double(i) / per));
        out.push_back(c.PointAtEnd());
        return;
    }
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(d.ParameterAt(double(i) / n)));
}

Piece pieceOf(const Value& v, double tol)
{
    Piece p;
    const ON_Geometry* g = geometryOf(v);
    if (!g) return p;
    ON_3dVector natural = ON_3dVector::ZAxis;  // the side the piece faces, where it says
    bool hasPlane = false;
    if (const ON_Curve* c = ON_Curve::Cast(g)) {
        sampleCurve(*c, p.samples);
        hasPlane = c->IsPlanar(&p.plane, tol);
    } else if (const ON_Mesh* m = ON_Mesh::Cast(g)) {
        for (int i = 0; i < m->m_V.Count(); ++i) p.samples.push_back(ON_3dPoint(m->m_V[i]));
        ON_3dVector sum(0, 0, 0);
        for (int f = 0; f < m->m_F.Count(); ++f) {
            ON_3dVector n;
            if (m->m_F[f].ComputeFaceNormal(m->m_V.Array(), n)) sum += n;
        }
        if (sum.Unitize()) natural = sum;
    } else {
        std::shared_ptr<const ON_Brep> keep;
        const ON_Brep* b = brepOf(Data{v}, keep);
        if (!b) return p;
        for (int e = 0; e < b->m_E.Count(); ++e)
            if (const ON_Curve* c = b->m_E[e].EdgeCurveOf()) sampleCurve(*c, p.samples, 24);
        for (int i = 0; i < b->m_V.Count(); ++i) p.samples.push_back(b->m_V[i].point);
        if (b->m_F.Count() > 0) {
            const ON_BrepFace& f = b->m_F[0];
            ON_Plane fp;
            if (f.IsPlanar(&fp, tol)) {
                if (f.m_bRev) fp.Flip();
                natural = fp.zaxis;
                p.plane = fp;
                hasPlane = b->m_F.Count() == 1;
            } else {
                const ON_Interval du = f.Domain(0), dv = f.Domain(1);
                ON_3dVector n = f.NormalAt(du.Mid(), dv.Mid());
                if (f.m_bRev) n = -n;
                if (n.Unitize()) natural = n;
            }
        }
    }
    if (p.samples.size() < 2) return p;
    if (!hasPlane) p.plane = psl::bestPlane(p.samples);
    if (p.plane.zaxis * natural < 0) p.plane.Flip();
    p.plane.UpdateEquation();
    p.ok = true;
    return p;
}

double warpOf(const Piece& p)
{
    double w = 0;
    for (const ON_3dPoint& q : p.samples) w = std::max(w, std::abs(p.plane.DistanceTo(q)));
    return w;
}

Value dotValue(const ON_3dPoint& at, const std::string& text)
{
    auto d = std::make_unique<ON_TextDot>();
    d->SetCenterPoint(at);
    const ON_wString w(text.c_str());
    d->SetPrimaryText(w);
    return geometry(std::move(d));
}

Value rectangleValue(const ON_Plane& pl, const ON_BoundingBox& b)
{
    ON_3dPointArray pts;
    for (const auto& [x, y] : {std::pair{b.m_min.x, b.m_min.y}, {b.m_max.x, b.m_min.y}, {b.m_max.x, b.m_max.y}, {b.m_min.x, b.m_max.y},
                               {b.m_min.x, b.m_min.y}})
        pts.Append(pl.PointAt(x, y));
    return geometry(new ON_PolylineCurve(pts));
}

// ---- text outlines placed along curves (the window's fonts)
struct Glyph {
    std::vector<std::shared_ptr<const ON_Curve>> loops;
    ON_BoundingBox box;
};

// Outlines grouped into letters: a loop inside another loop's box goes with it (the hole of an O).
std::vector<Glyph> glyphsOf(const std::vector<std::shared_ptr<const ON_Curve>>& outlines)
{
    std::vector<std::pair<double, size_t>> bySize;
    for (size_t i = 0; i < outlines.size(); ++i)
        if (outlines[i]) {
            const ON_BoundingBox b = outlines[i]->BoundingBox();
            bySize.push_back({-(b.Diagonal().x * b.Diagonal().y), i});
        }
    std::sort(bySize.begin(), bySize.end());
    std::vector<Glyph> gs;
    for (const auto& [area, i] : bySize) {
        const ON_BoundingBox b = outlines[i]->BoundingBox();
        bool placed = false;
        for (Glyph& g : gs)
            if (g.box.IsPointIn(b.Center())) {
                g.loops.push_back(outlines[i]);
                placed = true;
                break;
            }
        if (!placed) gs.push_back({{outlines[i]}, b});
    }
    std::sort(gs.begin(), gs.end(), [](const Glyph& a, const Glyph& b) { return a.box.m_min.x < b.box.m_min.x; });
    return gs;
}

// The plane a curve lies in, else the world's XY normal.
ON_3dVector curveNormal(const ON_Curve& c, double tol)
{
    ON_Plane pl;
    if (c.IsPlanar(&pl, tol) && !c.IsLinear(tol)) {
        if (pl.zaxis * ON_3dVector::ZAxis < 0) pl.Flip();
        return pl.zaxis;
    }
    return ON_3dVector::ZAxis;
}

ON_Plane frameOn(const ON_Curve& c, double t, const ON_3dVector& normal)
{
    ON_3dVector T = c.TangentAt(t);
    ON_3dVector N = normal;
    if (std::abs(T * N) > 0.999) N = T.Perpendicular(T);
    ON_3dVector Y = ON_CrossProduct(N, T);
    Y.Unitize();
    T = ON_CrossProduct(Y, N);
    T.Unitize();
    return ON_Plane(c.PointAt(t), T, Y);
}

bool copyPlaced(const ON_Curve& c, const ON_Xform& x, Data& out)
{
    std::unique_ptr<ON_Curve> copy(c.DuplicateCurve());
    if (!copy || !copy->Transform(x)) return false;
    out.push_back(geometry(std::move(copy)));
    return true;
}

// ---------------------------------------------------------------- the kinds

NodeKind layoutKind()
{
    NodeKind k = kind("flat.layout", "Lay Out Flat", "Transform");
    k.inputs = {whole("Pieces", Type::Geometry),         in("Spacing", Type::Number, num(5)),        in("Sheet Width", Type::Number, num(0)),
                in("Sheet Height", Type::Number, num(0)), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Turn", Type::Boolean, boolean(true)),
                in("Start", Type::Integer, integer(1)),    in("Prefix", Type::Text, text(""))};
    k.outputs = {out("Pieces", Type::Geometry), out("Labels", Type::Geometry), out("Label Planes", Type::Plane), out("Numbers", Type::Text),
                 out("Sheets", Type::Geometry), out("Sheet", Type::Integer),   out("Warp", Type::Number),
                 // Card NODEGAP2 (9-8): where each piece went, as a plane pair for Orient, so what belongs to a piece (the
                 // lines drawn on it, laid out with it by Unroll Surface) follows it.
                 out("From", Type::Plane), out("To", Type::Plane)};
    k.run = [](RunArgs& a, std::string& error) {
        const double tol = tolerance(a.ctx);
        LayoutSettings s;
        s.spacing = number(a.in[1]), s.sheetWidth = number(a.in[2]), s.sheetHeight = number(a.in[3]), s.turn = yes(a.in[5]);
        if (!finite(s.spacing, error) || !finite(s.sheetWidth, error) || !finite(s.sheetHeight, error)) return false;
        if (s.spacing < 0 || s.sheetWidth < 0 || s.sheetHeight < 0) return error = tr("Spacing and the sheet's sizes must not be negative."), false;
        std::vector<Piece> pieces;
        std::vector<Value> values;
        int unread = 0;
        for (const Value& v : a.in[0]) {
            if (v.empty()) continue;
            Piece p = pieceOf(v, tol);
            if (!p.ok) {
                ++unread;
                continue;
            }
            pieces.push_back(std::move(p));
            values.push_back(v);
        }
        if (unread) a.warnings.push_back(tr("%1 pieces are not curves, surfaces, polysurfaces or meshes: left out.", unread));
        if (pieces.empty()) return error = tr("Pieces takes flat curves, surfaces, polysurfaces or meshes."), false;
        std::vector<std::vector<ON_2dPoint>> flat(pieces.size());
        std::vector<ON_Xform> toXY(pieces.size());
        int bent = 0;
        double most = 0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            toXY[i].Rotation(pieces[i].plane, ON_Plane::World_xy);
            for (const ON_3dPoint& q : pieces[i].samples) {
                const ON_3dPoint r = toXY[i] * q;
                flat[i].push_back(ON_2dPoint(r.x, r.y));
            }
            const double w = warpOf(pieces[i]);
            if (w > std::max(tol, 1e-9) * 10) ++bent, most = std::max(most, w);
        }
        if (bent) {
            char m[32];
            std::snprintf(m, sizeof m, "%.4g", most);
            a.warnings.push_back(tr("%1 pieces are not flat (the most %2 off their plane): laid on their best plane.", bent, std::string(m)));
        }
        const LayoutResult r = layoutFlat(flat, s);
        ON_Xform toOut;
        const ON_Plane outPlane = planeOf(a.in[4]);
        toOut.Rotation(ON_Plane::World_xy, outPlane);
        const long long start = integerOf(a.in[6]);
        const std::string prefix = words(a.in[7]);
        int tooBig = 0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            const LayoutPlace& p = r.places[i];
            ON_Xform turn;
            turn.Rotation(p.angle, ON_3dVector::ZAxis, ON_3dPoint::Origin);
            const ON_Xform x = toOut * ON_Xform::TranslationTransformation(p.move.x, p.move.y, 0) * turn * toXY[i];
            Value moved;
            std::string why;
            if (!transformValue(values[i], x, moved, why)) return error = why, false;
            a.out[0].push_back(moved);
            const std::string label = prefix + std::to_string(start + (long long)i);
            const ON_3dPoint centre = outPlane.PointAt(p.centre.x, p.centre.y);
            a.out[1].push_back(dotValue(centre, label));
            ON_Plane lp = outPlane;
            lp.origin = centre;
            lp.UpdateEquation();
            a.out[2].push_back(Value::plane(lp));
            a.out[3].push_back(Value::text(label));
            a.out[5].push_back(Value::integer(p.sheet));
            a.out[6].push_back(Value::number(warpOf(pieces[i])));
            ON_Plane from = pieces[i].plane, to = pieces[i].plane;
            to.Transform(x);
            from.UpdateEquation();
            to.UpdateEquation();
            a.out[7].push_back(Value::plane(from));
            a.out[8].push_back(Value::plane(to));
            if (p.tooBig) ++tooBig;
        }
        for (const ON_BoundingBox& b : r.sheets) a.out[4].push_back(rectangleValue(outPlane, b));
        if (tooBig) a.warnings.push_back(tr("%1 pieces are larger than a sheet: each is on a row of its own.", tooBig));
        return true;
    };
    say("flat.layout", QT_TRANSLATE_NOOP("DNURBS", "Flat pieces laid out on sheets for cutting: each turned to lie square, in rows Spacing apart, a new row past Sheet Width and a new sheet past Sheet Height (0: no limit), numbered in the order given. From and To are each piece's plane before and after: Orient with them moves what belongs to a piece along with it"));
    return k;
}

NodeKind unrollKind()
{
    NodeKind k = kind("flat.unroll", "Unroll Surface", "Surface");
    // Card NODEGAP2 (9-8): Curves lying on the shape are laid out with it (lines drawn on folded panels, for cutting or
    // scoring); give each shape its own curves (a branch each).
    Port curvesIn = whole("Curves", Type::Geometry);
    curvesIn.optional = true;
    k.inputs = {in("Shape", Type::Geometry), in("Explode", Type::Boolean, boolean(false)), curvesIn};
    k.outputs = {out("Pieces", Type::Geometry), out("Stretch", Type::Number), out("Curves", Type::Geometry)};
    k.outputs[0].list = true;
    k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_Brep* b = brepOf(a.in[0], keep);
        if (!b || b->m_F.Count() == 0) return error = tr("Shape takes a surface or polysurface."), false;
        std::vector<const ON_Curve*> curves;
        int notCurves = 0;
        for (const Value& v : a.in[2]) {
            if (v.empty()) continue;
            if (const ON_Curve* c = ON_Curve::Cast(geometryOf(v))) curves.push_back(c);
            else ++notCurves;
        }
        if (notCurves) a.warnings.push_back(tr("%1 items of Curves are not curves: left out.", notCurves));
        UnrollAllResult r = unrollBrep(*b, curves, yes(a.in[1]), tolerance(a.ctx), true);
        if (r.pieces.empty()) return error = r.why.empty() ? tr("The shape could not be unrolled.") : r.why, false;
        if (r.refused) a.warnings.push_back(tr("%1 faces could not be unrolled: left out.", r.refused));
        // Card NODEGAP2: what was laid out only approximately, and by how much.
        char pct[32];
        std::snprintf(pct, sizeof pct, "%.2g%%", 100 * r.approxStretch);
        if (r.cutFaces)
            a.warnings.push_back(tr("%1 faces are not developable (twisted): each cut into strips (%2 in all) and laid out with lengths changed by up to %3.",
                                    r.cutFaces, r.strips, std::string(pct)));
        if (r.squished)
            a.warnings.push_back(tr("%1 faces are not developable: pressed flat with the least stretch, lengths changed by up to %2.", r.squished,
                                    std::string(pct)));
        if (r.curvesSkipped) a.warnings.push_back(tr("%1 curves do not lie on the shape: left out.", r.curvesSkipped));
        for (auto& p : r.pieces) a.out[0].push_back(geometry(std::move(p)));
        a.out[1].push_back(Value::number(r.stretch));
        for (auto& c : r.curves) a.out[2].push_back(geometry(std::move(c)));
        return true;
    };
    say("flat.unroll", QT_TRANSLATE_NOOP("DNURBS", "A surface or polysurface laid flat in the world XY plane, keeping its lengths; Stretch is how much any length changed (0 for a developable shape). A face that is not developable (twisted) is cut into strips, or pressed flat, and said with its stretch. Curves lying on the shape are laid out with it. Lay Out Flat spaces the pieces of many shapes"));
    return k;
}

NodeKind textAlongKind()
{
    NodeKind k = kind("label.along_curve", "Text Along Curve", "Text");
    k.mainThread = true;  // the window's fonts
    k.inputs = {in("Text", Type::Text, text("Sophicfire")), in("Curve", Type::Geometry), in("Height", Type::Number, num(5)), in("Font", Type::Text, text("")),
                in("Start", Type::Number, num(0)),     in("Centred", Type::Boolean, boolean(false)), in("Offset", Type::Number, num(0))};
    k.outputs = {out("Curves", Type::Geometry), out("Fits", Type::Boolean)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[1]);
        if (!c) return error = tr("Curve takes a curve."), false;
        const double h = number(a.in[2]);
        if (!(h > 0)) return error = tr("Height must be above 0."), false;
        const TextCurveMaker make = currentTextCurveMaker();
        if (!make) return error = tr("Text Along Curve needs the Sophicfire window (its fonts)."), false;
        const std::vector<Glyph> glyphs = glyphsOf(make(words(a.in[0]), words(a.in[3]), h));
        const double tol = tolerance(a.ctx);
        const ON_3dVector N = curveNormal(*c, tol);
        const double length = arcLength(*c, c->Domain().Min(), c->Domain().Max());
        double width = 0, left = 0;
        if (!glyphs.empty()) {
            left = glyphs.front().box.m_min.x;
            for (const Glyph& g : glyphs) width = std::max(width, g.box.m_max.x - left);
        }
        double s0 = std::clamp(number(a.in[4]), 0.0, 1.0) * length;
        if (yes(a.in[5])) s0 -= width / 2;
        const double offset = number(a.in[6]);
        std::vector<double> at;
        for (const Glyph& g : glyphs) at.push_back(s0 + g.box.Center().x - left);
        bool fits = true;
        std::vector<double> lens;
        for (double s : at) {
            if (s < -1e-9 || s > length + 1e-9) fits = false;
            lens.push_back(std::clamp(s, 0.0, length));
        }
        const std::vector<double> ts = parametersAtLengths(*c, lens);
        for (size_t i = 0; i < glyphs.size() && i < ts.size(); ++i) {
            const ON_Plane f = frameOn(*c, ts[i], N);
            ON_Xform place;
            place.Rotation(ON_Plane::World_xy, f);
            const ON_Xform x = place * ON_Xform::TranslationTransformation(-glyphs[i].box.Center().x, offset, 0);
            for (const auto& loop : glyphs[i].loops) copyPlaced(*loop, x, a.out[0]);
        }
        if (!fits) a.warnings.push_back(tr("The text is longer than the curve: letters past its end sit at the end."));
        if (a.out[0].empty()) a.warnings.push_back(tr("The text gave no outlines."));
        a.out[1].push_back(Value::boolean(fits));
        return true;
    };
    say("label.along_curve", QT_TRANSLATE_NOOP("DNURBS", "Text outlines set along a curve, each letter turned with it: from Start (0..1 of its length; Centred: the text's middle there), Offset to its left side (font empty: the default font)"));
    return k;
}

NodeKind segmentLabelsKind()
{
    NodeKind k = kind("label.segments", "Segment Labels", "Text");
    k.mainThread = true;  // the window's fonts
    k.inputs = {in("Curve", Type::Geometry), in("Height", Type::Number, num(2)), in("Offset", Type::Number, num(1)),
                in("Start", Type::Integer, integer(1)), in("Prefix", Type::Text, text("")), in("Font", Type::Text, text(""))};
    k.outputs = {out("Curves", Type::Geometry), out("Planes", Type::Plane), out("Labels", Type::Text), out("Dots", Type::Geometry)};
    for (Port& p : k.outputs) p.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        if (!c) return error = tr("Curve takes a polyline or curve."), false;
        const double h = number(a.in[1]), off = number(a.in[2]), tol = tolerance(a.ctx);
        if (!(h > 0)) return error = tr("Height must be above 0."), false;
        // The segments: a polyline's, a polycurve's, else the whole curve.
        std::vector<std::pair<ON_3dPoint, ON_3dPoint>> ends;
        std::vector<ON_3dPoint> mids;
        std::vector<ON_3dVector> dirs;
        ON_Polyline pl;
        if (c->IsPolyline(&pl) >= 2) {
            for (int i = 0; i + 1 < pl.Count(); ++i) {
                mids.push_back(0.5 * (pl[i] + pl[i + 1]));
                dirs.push_back(pl[i + 1] - pl[i]);
            }
        } else if (const ON_PolyCurve* pc = ON_PolyCurve::Cast(c)) {
            for (int i = 0; i < pc->Count(); ++i) {
                const ON_Curve* s = pc->SegmentCurve(i);
                const double t = middleParameter(*s);
                mids.push_back(s->PointAt(t));
                dirs.push_back(s->TangentAt(t));
            }
        } else {
            const double t = middleParameter(*c);
            mids.push_back(c->PointAt(t));
            dirs.push_back(c->TangentAt(t));
        }
        const ON_3dVector N = curveNormal(*c, tol);
        const TextCurveMaker make = currentTextCurveMaker();
        if (!make && a.item == 0) a.warnings.push_back(tr("No outlines without the Sophicfire window (its fonts): Planes, Labels and Dots only."));
        const long long start = integerOf(a.in[3]);
        const std::string prefix = words(a.in[4]);
        std::vector<size_t> sizes;
        for (size_t i = 0; i < mids.size(); ++i) {
            ON_3dVector T = dirs[i];
            if (!T.Unitize()) continue;
            ON_3dVector Y = ON_CrossProduct(N, T);
            if (!Y.Unitize()) Y = T.Perpendicular(T), Y.Unitize();
            const ON_3dPoint at = mids[i] + Y * off;
            // Read from below or the right: the text's x runs the way the segment goes, or the other way when that is
            // backwards on the plane.
            ON_3dVector X = T;
            ON_3dVector ref = ON_CrossProduct(ON_3dVector::YAxis, N);
            if (ref.IsZero()) ref = ON_3dVector::XAxis;
            if (X * ref < -1e-9) X = -X;
            ON_3dVector up = ON_CrossProduct(N, X);
            up.Unitize();
            const ON_Plane lp(at, X, up);
            const std::string label = prefix + std::to_string(start + (long long)i);
            a.out[1].push_back(Value::plane(lp));
            a.out[2].push_back(Value::text(label));
            a.out[3].push_back(dotValue(at, label));
            size_t made = 0;
            if (make) {
                const auto outlines = make(label, words(a.in[5]), h);
                ON_BoundingBox box;
                for (const auto& o : outlines)
                    if (o) box.Union(o->BoundingBox());
                ON_Xform place;
                place.Rotation(ON_Plane::World_xy, lp);
                const ON_Xform x = place * ON_Xform::TranslationTransformation(-box.Center().x, -box.Center().y, 0);
                for (const auto& o : outlines)
                    if (o && copyPlaced(*o, x, a.out[0])) ++made;
            }
            sizes.push_back(made);
        }
        if (make) a.group(0, sizes);  // each label's outlines in a branch of their own
        return true;
    };
    say("label.segments", QT_TRANSLATE_NOOP("DNURBS", "A number beside each segment of a polyline (fold lines, edges to glue): its outlines centred Offset to the left of the segment's middle, reading along it, with the planes, the numbers as text and dots"));
    return k;
}

NodeKind boundsKind()
{
    NodeKind k = kind("flat.bounds", "Overall Bounds", "Surface");
    k.inputs = {whole("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Box", Type::Geometry), out("Rectangle", Type::Geometry), out("Flat", Type::Boolean), out("Size", Type::Vector)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Plane pl = planeOf(a.in[1]);
        ON_Xform toPlane;
        toPlane.Rotation(pl, ON_Plane::World_xy);
        ON_BoundingBox box;
        for (const Value& v : a.in[0]) {
            if (const ON_3dPoint* p = v.asPoint()) box.Set(toPlane * *p, box.IsValid());
            else if (const ON_Geometry* g = geometryOf(v)) {
                ON_BoundingBox b;
                if (g->GetTightBoundingBox(b, false, &toPlane)) box.Union(b);
            }
        }
        if (!box.IsValid()) return error = tr("Geometry takes points or geometry."), false;
        const double tol = tolerance(a.ctx);
        const ON_3dVector size = box.Diagonal();
        const bool flat = size.z <= tol;
        ON_Plane bottom = pl;
        bottom.origin = pl.PointAt(0, 0, box.m_min.z);
        bottom.UpdateEquation();
        if (size.x <= tol && size.y <= tol) return error = tr("The geometry has no extent across the plane."), false;
        if (flat) {
            if (size.x > tol && size.y > tol) {
                ON_Plane corner = bottom;
                corner.origin = bottom.PointAt(box.m_min.x, box.m_min.y);
                corner.UpdateEquation();
                ON_PlaneSurface ps(corner);
                ps.SetExtents(0, ON_Interval(0, size.x), true);
                ps.SetExtents(1, ON_Interval(0, size.y), true);
                if (ON_Brep* b = ps.BrepForm()) a.out[0].push_back(geometry(b));
            } else a.warnings.push_back(tr("The geometry lies along a line: no box, only the rectangle's outline."));
        } else if (size.x <= tol || size.y <= tol) {
            a.warnings.push_back(tr("The geometry has no width one way across the plane: no box, only the rectangle's outline."));
        } else {
            ON_3dPointArray c;
            for (int i = 0; i < 8; ++i)
                c.Append(pl.PointAt(i & 1 ? box.m_max.x : box.m_min.x, i & 2 ? box.m_max.y : box.m_min.y, i & 4 ? box.m_max.z : box.m_min.z));
            const ON_3dPoint corners[8] = {c[0], c[1], c[3], c[2], c[4], c[5], c[7], c[6]};
            if (ON_Brep* b = ON_BrepBox(corners)) a.out[0].push_back(geometry(b));
        }
        a.out[1].push_back(rectangleValue(bottom, ON_BoundingBox(ON_3dPoint(box.m_min.x, box.m_min.y, 0), ON_3dPoint(box.m_max.x, box.m_max.y, 0))));
        a.out[2].push_back(Value::boolean(flat));
        a.out[3].push_back(Value::vector(size));
        return true;
    };
    say("flat.bounds", QT_TRANSLATE_NOOP("DNURBS", "One box round all the geometry, square to Plane; when it is all flat in the plane, a flat rectangle (a surface) instead, and its outline either way"));
    return k;
}

NodeKind uniqueLinesKind()
{
    NodeKind k = kind("lines.unique", "Unique Lines", "Curve");
    k.inputs = {whole("Lines", Type::Geometry), in("Tolerance", Type::Number, num(0.001))};
    k.outputs = {out("Lines", Type::Geometry), out("Indices", Type::Integer), out("Removed", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const double tol = number(a.in[1]);
        if (!(tol >= 0)) return error = tr("The tolerance must not be negative."), false;
        std::vector<ON_Line> lines;
        std::vector<size_t> from;
        for (size_t i = 0; i < a.in[0].size(); ++i)
            if (const ON_Curve* c = curveOf(Data{a.in[0][i]})) {
                lines.push_back(ON_Line(c->PointAtStart(), c->PointAtEnd()));
                from.push_back(i);
            }
        if (lines.size() < a.in[0].size()) a.warnings.push_back(tr("%1 items are not curves: left out.", int(a.in[0].size() - lines.size())));
        const std::vector<int> kept = uniqueLines(lines, tol);
        for (int i : kept) {
            a.out[0].push_back(a.in[0][from[size_t(i)]]);
            a.out[1].push_back(Value::integer((long long)from[size_t(i)]));
        }
        a.out[2].push_back(Value::integer((long long)(lines.size() - kept.size())));
        return true;
    };
    say("lines.unique", QT_TRANSLATE_NOOP("DNURBS", "Lines with the repeats taken out: a line whose two ends are within Tolerance of an earlier line's ends, either way round, is dropped (curves are compared by their ends)"));
    return k;
}

std::vector<NodeKind> fabricationKinds()
{
    return {layoutKind(), unrollKind(), textAlongKind(), segmentLabelsKind(), boundsKind(), uniqueLinesKind()};
}

[[maybe_unused]] const bool kAdded = addKindSource(fabricationKinds);

}  // namespace

// The words of these nodes' names and ports (tools/i18n; the editor translates each).
const std::vector<std::string>& fabricationWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Lay Out Flat"),   QT_TRANSLATE_NOOP("DNURBS", "Unroll Surface"), QT_TRANSLATE_NOOP("DNURBS", "Text Along Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Segment Labels"), QT_TRANSLATE_NOOP("DNURBS", "Overall Bounds"), QT_TRANSLATE_NOOP("DNURBS", "Unique Lines"),
        QT_TRANSLATE_NOOP("DNURBS", "Pieces"),         QT_TRANSLATE_NOOP("DNURBS", "Spacing"),        QT_TRANSLATE_NOOP("DNURBS", "Sheet Width"),
        QT_TRANSLATE_NOOP("DNURBS", "Sheet Height"),   QT_TRANSLATE_NOOP("DNURBS", "Turn"),           QT_TRANSLATE_NOOP("DNURBS", "Start"),
        QT_TRANSLATE_NOOP("DNURBS", "Prefix"),         QT_TRANSLATE_NOOP("DNURBS", "Labels"),         QT_TRANSLATE_NOOP("DNURBS", "Label Planes"),
        QT_TRANSLATE_NOOP("DNURBS", "Numbers"),        QT_TRANSLATE_NOOP("DNURBS", "Sheets"),         QT_TRANSLATE_NOOP("DNURBS", "Sheet"),
        QT_TRANSLATE_NOOP("DNURBS", "Warp"),           QT_TRANSLATE_NOOP("DNURBS", "Shape"),          QT_TRANSLATE_NOOP("DNURBS", "Explode"),
        QT_TRANSLATE_NOOP("DNURBS", "Stretch"),        QT_TRANSLATE_NOOP("DNURBS", "Text"),           QT_TRANSLATE_NOOP("DNURBS", "Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Height"),         QT_TRANSLATE_NOOP("DNURBS", "Font"),           QT_TRANSLATE_NOOP("DNURBS", "Centred"),
        QT_TRANSLATE_NOOP("DNURBS", "Offset"),         QT_TRANSLATE_NOOP("DNURBS", "Curves"),         QT_TRANSLATE_NOOP("DNURBS", "Fits"),
        QT_TRANSLATE_NOOP("DNURBS", "Planes"),         QT_TRANSLATE_NOOP("DNURBS", "Dots"),           QT_TRANSLATE_NOOP("DNURBS", "Geometry"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane"),          QT_TRANSLATE_NOOP("DNURBS", "Box"),            QT_TRANSLATE_NOOP("DNURBS", "Rectangle"),
        QT_TRANSLATE_NOOP("DNURBS", "Flat"),           QT_TRANSLATE_NOOP("DNURBS", "Size"),           QT_TRANSLATE_NOOP("DNURBS", "Lines"),
        QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),      QT_TRANSLATE_NOOP("DNURBS", "Indices"),        QT_TRANSLATE_NOOP("DNURBS", "Removed"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib

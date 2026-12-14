// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Display nodes (batch 24 card M, docs/commands/mesh_display_nodes.md): custom previews in a colour, curve thickness,
// point symbols and clouds, point index tags and order arrows, vector arrows, a screen legend, dimensions (line, angle,
// arc, circle, serial, marker, mesh corners), pattern and gradient hatches, and Make2D drawings. Each hands on geometry
// carrying display tags (DisplayTags.h): the viewport preview draws it so, and Bake makes real objects in its colours
// (dimensions as dimensions, hatches as hatches). Category "Display". Added with addKindSource.
#include <algorithm>
#include <cmath>

#include "core/Annotation.h"
#include "core/Dimension.h"
#include "core/Hatch.h"
#include "core/Make2D.h"
#include "core/Tr.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace ds = display;

NodeKind dispKind(const char* key, const char* name) { return kind(key, name, "Display"); }

Data colourData(const ON_Color& c) { return {Value::colour(c)}; }

ON_Color colourIn(const Data& d, const ON_Color& fallback = ON_Color(0, 0, 0))
{
    if (d.empty()) return fallback;
    if (const ON_Color* c = d[0].asColour()) return *c;
    if (auto v = convert(d[0], Type::Colour); v && v->asColour()) return *v->asColour();
    return fallback;
}

Port colourPort(const char* name, const ON_Color& c) { return in(name, Type::Colour, colourData(c)); }

// A tagged copy of the geometry.
template <class T>
Value tagged(std::unique_ptr<T> g, const ON_Color& c)
{
    ds::setColour(*g, c);
    return geometry(std::unique_ptr<ON_Geometry>(std::move(g)));
}

Value taggedLine(const ON_3dPoint& a, const ON_3dPoint& b, const ON_Color& c, double width)
{
    auto l = std::make_unique<ON_LineCurve>(ON_Line(a, b));
    ds::setNumber(*l, ds::kWidth, width);
    return tagged(std::move(l), c);
}

// An arrow from a to b: the shaft and a two-stroke head a fifth of its length (at most `head`).
void arrow(std::vector<Value>& out, const ON_3dPoint& a, const ON_3dPoint& b, const ON_Color& c, double width, double head = 1e300)
{
    ON_3dVector d = b - a;
    const double len = d.Length();
    if (!(len > 0)) return;
    d.Unitize();
    out.push_back(taggedLine(a, b, c, width));
    ON_3dVector side;
    side.PerpendicularTo(d);
    if (std::abs(d.z) < 0.99) side = ON_CrossProduct(d, ON_3dVector::ZAxis);
    side.Unitize();
    const double h = std::min(len / 5, head);
    out.push_back(taggedLine(b, b - h * d + 0.45 * h * side, c, width));
    out.push_back(taggedLine(b, b - h * d - 0.45 * h * side, c, width));
}

// DNURBS's style scaled so the words are `size` high (an override the model keeps).
template <class D>
void sizeAndText(D& d, double size, const std::string& text)
{
    const double base = defaultDimStyle().TextHeight();
    if (size > 0 && base > 0 && std::abs(size - base) > 1e-12) d.SetDimScale(&defaultDimStyle(), size / base);
    if (!text.empty()) d.SetUserText(ON_wString(text.c_str()));
}

bool sizeIn(const Data& d, double& size, std::string& error)
{
    size = number(d);
    if (!(size > 0) || !std::isfinite(size)) {
        error = tr("Sizes must be more than zero.");
        return false;
    }
    return true;
}

template <class D>
Value dimValue(std::unique_ptr<D> d, const ON_Color& c)
{
    return tagged(std::move(d), c);
}

// A plane for a dimension along `dir`: x along it, z the given normal (or, when that runs along dir, world y).
ON_Plane alongPlane(const ON_3dPoint& at, ON_3dVector dir, ON_3dVector up)
{
    dir.Unitize();
    if (!up.Unitize() || ON_CrossProduct(dir, up).Length() < 1e-6) up = std::abs(dir.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::YAxis;
    ON_3dVector y = ON_CrossProduct(up, dir);
    y.Unitize();
    return ON_Plane(at, dir, y);
}

std::vector<NodeKind> displayKinds()
{
    std::vector<NodeKind> ks;
    const ON_Color teal(24, 160, 150), ink(30, 30, 30);

    // ---- previews
    {
        NodeKind k = dispKind("disp.custom_preview", QT_TRANSLATE_NOOP("DNURBS", "Custom Preview"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry), colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(230, 110, 40)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Fill Curves"), Type::Boolean, boolean(true))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g) {
                error = tr("Needs geometry.");
                return false;
            }
            const ON_Color c = colourIn(a.in[1]);
            std::unique_ptr<ON_Geometry> copy(static_cast<ON_Geometry*>(g->Duplicate()));
            a.out[0].push_back(tagged(std::move(copy), c));
            // A closed flat curve is filled too (a solid hatch in the same colour), as a coloured region reads.
            if (const auto* cv = ON_Curve::Cast(g); cv && yes(a.in[2]) && cv->IsClosed() && cv->IsPlanar(nullptr, tolerance(a.ctx))) {
                ON_Plane pl;
                cv->IsPlanar(&pl, tolerance(a.ctx));
                for (auto& h : makeHatches({cv}, pl, 0, 0, 1, tolerance(a.ctx))) a.out[0].push_back(tagged(std::move(h), c));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.curve_preview", QT_TRANSLATE_NOOP("DNURBS", "Custom Curve Preview"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Curve"), Type::Geometry), colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(230, 110, 40)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Thickness"), Type::Number, num(3))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Curve"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!c) {
                error = tr("Needs a curve.");
                return false;
            }
            const double w = number(a.in[2]);
            if (!(w > 0) || w > 50) {
                error = tr("Thickness is more than 0 and at most 50 pixels.");
                return false;
            }
            std::unique_ptr<ON_Curve> copy(c->DuplicateCurve());
            ds::setNumber(*copy, ds::kWidth, w);
            a.out[0].push_back(tagged(std::move(copy), colourIn(a.in[1])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    auto symbolKind = [](const char* key, const char* name, std::vector<Port> ports, int fixedStyle) {
        NodeKind k = dispKind(key, name);
        k.inputs = std::move(ports);
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Symbols"), Type::Geometry)};
        k.run = [fixedStyle](RunArgs& a, std::string& error) {
            // Inputs: Point, [Style], Size, [Rotation], Colour, [Edge, Width].
            const bool full = fixedStyle < 0;
            const ON_3dPoint p = pointOf(a.in[0]);
            const int style = full ? int(integerOf(a.in[1])) : fixedStyle;
            if (style < 0 || style > 8) {
                error = tr("Shape is 0 to 8: dot, square, triangle, diamond, cross, plus, star, ring, blob.");
                return false;
            }
            const double size = number(a.in[full ? 2 : 1]);
            if (!(size > 0) || size > 200) {
                error = tr("Size is more than 0 and at most 200 pixels.");
                return false;
            }
            auto pt = std::make_unique<ON_Point>(p);
            ds::setRole(*pt, "symbol");
            ds::setNumber(*pt, ds::kStyle, style);
            ds::setNumber(*pt, ds::kSize, size);
            if (full) {
                ds::setNumber(*pt, ds::kRotation, number(a.in[3]));
                if (!a.in[5].empty()) ds::setColour2(*pt, colourIn(a.in[5]));
                ds::setNumber(*pt, ds::kWidth, std::max(0.0, number(a.in[6])));
            }
            a.out[0].push_back(tagged(std::move(pt), colourIn(a.in[full ? 4 : 2])));
            return true;
        };
        return k;
    };
    ks.push_back(symbolKind("disp.dot", QT_TRANSLATE_NOOP("DNURBS", "Dot Display"),
                            {in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Size"), Type::Number, num(8)),
                             colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(220, 60, 40))},
                            int(ds::SymbolStyle::Dot)));
    ks.push_back(symbolKind("disp.cloud", QT_TRANSLATE_NOOP("DNURBS", "Cloud Display"),
                            {in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Size"), Type::Number, num(24)),
                             colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(60, 120, 220))},
                            int(ds::SymbolStyle::Blob)));
    ks.push_back(symbolKind("disp.symbol", QT_TRANSLATE_NOOP("DNURBS", "Symbol Display"),
                            {in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Shape"), Type::Integer, integer(1)),
                             in(QT_TRANSLATE_NOOP("DNURBS", "Size"), Type::Number, num(10)), in(QT_TRANSLATE_NOOP("DNURBS", "Rotation"), Type::Number, num(0)),
                             colourPort(QT_TRANSLATE_NOOP("DNURBS", "Fill"), ON_Color(250, 200, 40)),
                             maybe(in(QT_TRANSLATE_NOOP("DNURBS", "Edge"), Type::Colour)), in(QT_TRANSLATE_NOOP("DNURBS", "Width"), Type::Number, num(1))},
                            -1));

    // ---- points and vectors
    {
        NodeKind k = dispKind("disp.point_list", QT_TRANSLATE_NOOP("DNURBS", "Point List"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Points"), Type::Point), in(QT_TRANSLATE_NOOP("DNURBS", "Size"), Type::Number, num(11)),
                    colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(20, 40, 120))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Tags"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_Color c = colourIn(a.in[2]);
            int i = 0;
            for (const Value& v : a.in[0]) {
                const ON_3dPoint* p = v.asPoint();
                if (!p) continue;
                auto dot = makeDot(*p, std::to_string(i++));
                ds::setRole(*dot, "tag");
                ds::setNumber(*dot, ds::kSize, number(a.in[1]));
                a.out[0].push_back(tagged(std::move(dot), c));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.point_order", QT_TRANSLATE_NOOP("DNURBS", "Point Order"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Points"), Type::Point), colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(40, 90, 200))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Arrows"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string&) {
            std::vector<ON_3dPoint> pts;
            for (const Value& v : a.in[0])
                if (const ON_3dPoint* p = v.asPoint()) pts.push_back(*p);
            for (size_t i = 1; i < pts.size(); ++i) arrow(a.out[0], pts[i - 1], pts[i], colourIn(a.in[1]), 1.5);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.vector", QT_TRANSLATE_NOOP("DNURBS", "Vector Display"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Anchor"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Vector"), Type::Vector, vector(0, 0, 1)),
                    colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour"), ON_Color(200, 40, 140)), in(QT_TRANSLATE_NOOP("DNURBS", "Width"), Type::Number, num(2))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Arrows"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_3dPoint p = pointOf(a.in[0]);
            const ON_3dVector v = vectorOf(a.in[1]);
            if (v.Length() > 0) arrow(a.out[0], p, p + v, colourIn(a.in[2]), std::clamp(number(a.in[3]), 0.5, 20.0));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.legend", QT_TRANSLATE_NOOP("DNURBS", "Legend"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Colours"), Type::Colour), whole(QT_TRANSLATE_NOOP("DNURBS", "Tags"), Type::Text)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Legend"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string&) {
            // A row per colour, drawn in a viewport corner (never baked); its point is not used.
            const size_t n = std::min<size_t>(std::max(a.in[0].size(), a.in[1].size()), 64);
            for (size_t i = 0; i < n; ++i) {
                const ON_Color c = a.in[0].empty() ? ON_Color(128, 128, 128) : colourIn({a.in[0][std::min(i, a.in[0].size() - 1)]});
                const std::string t = i < a.in[1].size() ? toText(a.in[1][i]) : std::string();
                auto dot = std::make_unique<ON_TextDot>();
                dot->SetPrimaryText(ON_wString(t.empty() ? " " : t.c_str()));
                ds::setRole(*dot, "legend");
                a.out[0].push_back(tagged(std::move(dot), c));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- dimensions
    const char* textName = QT_TRANSLATE_NOOP("DNURBS", "Text");
    const char* sizeName = QT_TRANSLATE_NOOP("DNURBS", "Size");
    const char* colourName = QT_TRANSLATE_NOOP("DNURBS", "Colour");
    {
        NodeKind k = dispKind("disp.dim_line", QT_TRANSLATE_NOOP("DNURBS", "Line Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Line"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Offset"), Type::Number, num(3)),
                    maybe(in(textName, Type::Text)), in(sizeName, Type::Number, num(1)), in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy)),
                    colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimension"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            double size = 0;
            if (!c) {
                error = tr("Needs a line (or any curve: its two ends are measured).");
                return false;
            }
            if (!sizeIn(a.in[3], size, error)) return false;
            const ON_3dPoint p1 = c->PointAtStart(), p2 = c->PointAtEnd();
            const ON_Plane pl = planeOf(a.in[4]);
            ON_3dVector side = ON_CrossProduct(pl.zaxis, p2 - p1);
            if (!side.Unitize()) side = pl.yaxis;
            auto d = makeLinearDimension(DimKind::Aligned, pl, p1, p2, (p1 + p2) / 2 + number(a.in[1]) * side);
            if (!d) {
                error = tr("The line has no length to measure.");
                return false;
            }
            sizeAndText(*d, size, a.in[2].empty() ? std::string() : words(a.in[2]));
            a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[5])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_aligned", QT_TRANSLATE_NOOP("DNURBS", "Aligned Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Point A"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Point B"), Type::Point, point(10, 0, 0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Line Point"), Type::Point, point(5, 3, 0)), maybe(in(textName, Type::Text)), in(sizeName, Type::Number, num(1)),
                    colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimension"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            double size = 0;
            if (!sizeIn(a.in[4], size, error)) return false;
            const ON_3dPoint p1 = pointOf(a.in[0]), p2 = pointOf(a.in[1]), lp = pointOf(a.in[2]);
            ON_Plane pl(p1, p2, lp);
            if (!pl.IsValid()) pl = alongPlane(p1, p2 - p1, ON_3dVector::ZAxis);
            auto d = makeLinearDimension(DimKind::Aligned, pl, p1, p2, lp);
            if (!d) {
                error = tr("The points are at one place: nothing to measure.");
                return false;
            }
            sizeAndText(*d, size, a.in[3].empty() ? std::string() : words(a.in[3]));
            a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[5])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_serial", QT_TRANSLATE_NOOP("DNURBS", "Serial Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Line"), Type::Geometry), whole(QT_TRANSLATE_NOOP("DNURBS", "Points"), Type::Point),
                    maybe(in(textName, Type::Text)), in(sizeName, Type::Number, num(1)), colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimensions"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            double size = 0;
            if (!c || c->PointAtStart().DistanceTo(c->PointAtEnd()) <= 0) {
                error = tr("Needs a line to lay the dimensions along.");
                return false;
            }
            if (!sizeIn(a.in[3], size, error)) return false;
            const ON_3dPoint s = c->PointAtStart();
            const ON_3dVector dir = c->PointAtEnd() - s;
            const ON_Plane pl = alongPlane(s, dir, ON_3dVector::ZAxis);
            std::vector<std::pair<double, ON_3dPoint>> along;
            for (const Value& v : a.in[1])
                if (const ON_3dPoint* p = v.asPoint()) along.push_back({(*p - s) * pl.xaxis, *p});
            std::sort(along.begin(), along.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            for (size_t i = 1; i < along.size(); ++i) {
                if (along[i].first - along[i - 1].first < 1e-12) continue;
                auto d = makeLinearDimension(DimKind::Horizontal, pl, along[i - 1].second, along[i].second, s);
                if (!d) continue;
                sizeAndText(*d, size, a.in[2].empty() ? std::string() : words(a.in[2]));
                a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[4])));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_angular", QT_TRANSLATE_NOOP("DNURBS", "Angular Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Centre"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Point A"), Type::Point, point(10, 0, 0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Point B"), Type::Point, point(0, 10, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Reflex"), Type::Boolean, boolean(false)),
                    maybe(in(textName, Type::Text)), in(sizeName, Type::Number, num(1)), colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimension"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            double size = 0;
            if (!sizeIn(a.in[5], size, error)) return false;
            const ON_3dPoint c = pointOf(a.in[0]), p = pointOf(a.in[1]), q = pointOf(a.in[2]);
            ON_3dVector u = p - c, v = q - c;
            const double r = 0.6 * std::min(u.Length(), v.Length());
            u.Unitize(), v.Unitize();
            ON_3dVector mid = u + v;
            if (!mid.Unitize()) {
                error = tr("The points lie in a line through the centre.");
                return false;
            }
            auto d = makePointsAngleDimension(c, p, q, c + (yes(a.in[3]) ? -r : r) * mid);
            if (!d) {
                error = tr("The points lie in a line through the centre.");
                return false;
            }
            sizeAndText(*d, size, a.in[4].empty() ? std::string() : words(a.in[4]));
            a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[6])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_arc", QT_TRANSLATE_NOOP("DNURBS", "Arc Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Arc"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Offset"), Type::Number, num(2)),
                    maybe(in(textName, Type::Text)), in(sizeName, Type::Number, num(1)), colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimension"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            ON_Arc arc;
            double size = 0;
            if (!c || !c->IsArc(nullptr, &arc) || arc.IsCircle()) {
                error = tr("Needs an arc (not a whole circle).");
                return false;
            }
            if (!sizeIn(a.in[3], size, error)) return false;
            const ON_3dPoint m = arc.MidPoint();
            ON_3dVector out = m - arc.Center();
            out.Unitize();
            auto d = makeArcAngleDimension(arc, m + number(a.in[1]) * out);
            if (!d) {
                error = tr("The arc could not be measured.");
                return false;
            }
            sizeAndText(*d, size, a.in[2].empty() ? std::string() : words(a.in[2]));
            a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[4])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_circular", QT_TRANSLATE_NOOP("DNURBS", "Circular Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Circle"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Point A"), Type::Point, point(10, 0, 0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Point B"), Type::Point, point(0, 10, 0)), maybe(in(textName, Type::Text)), in(sizeName, Type::Number, num(1)),
                    colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimension"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            ON_Arc arc;
            double size = 0;
            if (!c || !c->IsArc(nullptr, &arc)) {
                error = tr("Needs a circle (or arc).");
                return false;
            }
            if (!sizeIn(a.in[4], size, error)) return false;
            const ON_Circle circle(arc.Plane(), arc.Center(), arc.Radius());
            const ON_3dPoint p = circle.ClosestPointTo(pointOf(a.in[1])), q = circle.ClosestPointTo(pointOf(a.in[2]));
            ON_3dVector u = p - circle.Center(), v = q - circle.Center();
            u.Unitize(), v.Unitize();
            ON_3dVector mid = u + v;
            if (!mid.Unitize()) {
                error = tr("The points lie opposite each other: the angle is not clear.");
                return false;
            }
            auto d = makePointsAngleDimension(circle.Center(), p, q, circle.Center() + circle.Radius() * mid);
            if (!d) {
                error = tr("The points are at one place on the circle.");
                return false;
            }
            sizeAndText(*d, size, a.in[3].empty() ? std::string() : words(a.in[3]));
            a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[5])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_mesh_angles", QT_TRANSLATE_NOOP("DNURBS", "Mesh Corner Angles"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry), in(sizeName, Type::Number, num(0.5)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Length Factor"), Type::Number, num(0.3)), in(QT_TRANSLATE_NOOP("DNURBS", "Minimum Angle"), Type::Number, num(0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Maximum Angle"), Type::Number, num(180)), colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Dimensions"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            double size = 0;
            if (!m) {
                error = tr("Needs a mesh.");
                return false;
            }
            if (!sizeIn(a.in[1], size, error)) return false;
            const double factor = std::clamp(number(a.in[2]), 0.01, 1.0), lo = number(a.in[3]), hi = number(a.in[4]);
            if (m->m_F.Count() * 4 > 20000) {
                error = tr("Too many corners to annotate (at most %1).", 20000);
                return false;
            }
            for (int f = 0; f < m->m_F.Count(); ++f) {
                const ON_MeshFace& mf = m->m_F[f];
                const int n = mf.IsQuad() ? 4 : 3;
                for (int k2 = 0; k2 < n; ++k2) {
                    const ON_3dPoint c = m->Vertex(mf.vi[k2]), p = m->Vertex(mf.vi[(k2 + 1) % n]), q = m->Vertex(mf.vi[(k2 + n - 1) % n]);
                    ON_3dVector u = p - c, v = q - c;
                    const double r = factor * std::min(u.Length(), v.Length());
                    if (!u.Unitize() || !v.Unitize()) continue;
                    const double deg = std::acos(std::clamp(u * v, -1.0, 1.0)) * 180 / ON_PI;
                    if (deg < lo || deg > hi) continue;
                    ON_3dVector mid = u + v;
                    if (!mid.Unitize()) continue;
                    auto d = makePointsAngleDimension(c, p, q, c + r * mid);
                    if (!d) continue;
                    sizeAndText(*d, size, {});
                    a.out[0].push_back(dimValue(std::move(d), colourIn(a.in[5])));
                }
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.dim_marker", QT_TRANSLATE_NOOP("DNURBS", "Marker Dimension"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Line"), Type::Geometry), in(textName, Type::Text, text("Note")), in(sizeName, Type::Number, num(1)),
                    colourPort(colourName, ink)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Leader"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            double size = 0;
            if (!c) {
                error = tr("Needs a line from the marked point to where the text goes.");
                return false;
            }
            if (!sizeIn(a.in[2], size, error)) return false;
            const ON_3dPoint p = c->PointAtStart(), q = c->PointAtEnd();
            const ON_Plane pl = alongPlane(p, ON_3dVector::XAxis, ON_3dVector::ZAxis);
            std::string t = words(a.in[1]);
            if (t.empty()) t = " ";
            auto l = makeLeader({p, q}, ON_Plane(p, ON_3dVector::ZAxis), t);
            (void)pl;
            if (!l) {
                error = tr("The line has no length.");
                return false;
            }
            const double base = defaultDimStyle().TextHeight();
            if (base > 0 && std::abs(size - base) > 1e-12) l->SetDimScale(&defaultDimStyle(), size / base);
            a.out[0].push_back(dimValue(std::move(l), colourIn(a.in[3])));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- hatches
    {
        NodeKind k = dispKind("disp.hatch_pattern", QT_TRANSLATE_NOOP("DNURBS", "Pattern Hatch"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Boundaries"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Pattern"), Type::Integer, integer(1)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Scale"), Type::Number, num(1)), in(QT_TRANSLATE_NOOP("DNURBS", "Angle"), Type::Number, num(0)),
                    colourPort(colourName, ON_Color(60, 60, 60))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Hatches"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> curves;
            for (const Value& v : a.in[0])
                if (const auto* c = ON_Curve::Cast(geometryOf(v))) curves.push_back(c);
            const long long pattern = integerOf(a.in[1]);
            if (pattern < 0 || pattern >= (long long)standardHatchPatterns().size()) {
                error = tr("Pattern is 0 to %1: solid, three line hatches, dash, grid, grid 60, plus, squares.", int(standardHatchPatterns().size()) - 1);
                return false;
            }
            const double scale = number(a.in[2]);
            if (!(scale > 0)) {
                error = tr("The scale must be more than zero.");
                return false;
            }
            int skipped = 0;
            auto hs = makeHatches(curves, ON_Plane::World_xy, int(pattern), number(a.in[3]) * ON_PI / 180, scale, tolerance(a.ctx), &skipped);
            if (hs.empty()) {
                error = tr("Needs closed, flat curves.");
                return false;
            }
            if (skipped) a.warnings.push_back(tr("%1 curves are not closed and flat: skipped.", skipped));
            for (auto& h : hs) a.out[0].push_back(tagged(std::move(h), colourIn(a.in[4])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = dispKind("disp.hatch_gradient", QT_TRANSLATE_NOOP("DNURBS", "Gradient Hatch"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Boundaries"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Axis"), Type::Geometry),
                    colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour 1"), ON_Color(40, 90, 200)), colourPort(QT_TRANSLATE_NOOP("DNURBS", "Colour 2"), ON_Color(250, 210, 60))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Hatches"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> curves;
            for (const Value& v : a.in[0])
                if (const auto* c = ON_Curve::Cast(geometryOf(v))) curves.push_back(c);
            const ON_Curve* axis = curveOf(a.in[1]);
            if (!axis) {
                error = tr("Needs an axis line: the gradient runs from its start to its end.");
                return false;
            }
            auto hs = makeHatches(curves, ON_Plane::World_xy, 0, 0, 1, tolerance(a.ctx));
            if (hs.empty()) {
                error = tr("Needs closed, flat curves.");
                return false;
            }
            const ON_Color c1 = colourIn(a.in[2]), c2 = colourIn(a.in[3]);
            for (auto& h : hs) {
                h->SetGradientType(ON_GradientType::Linear);
                ON_SimpleArray<ON_ColorStop> stops;
                stops.Append(ON_ColorStop(c1, 0));
                stops.Append(ON_ColorStop(c2, 1));
                h->SetGradientColors(stops);
                h->SetGradientEndPoints(axis->PointAtStart(), axis->PointAtEnd());
                ds::setRole(*h, "gradient");
                ds::setColour2(*h, c2);
                a.out[0].push_back(tagged(std::move(h), c1));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- Make2D
    {
        NodeKind k = dispKind("disp.make2d", QT_TRANSLATE_NOOP("DNURBS", "Make2D"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "View"), Type::Plane, plane(ON_Plane::World_xy)),
                    maybe(in(QT_TRANSLATE_NOOP("DNURBS", "Standard View"), Type::Text)), in(QT_TRANSLATE_NOOP("DNURBS", "Perspective"), Type::Boolean, boolean(false)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Hidden Lines"), Type::Boolean, boolean(false)), in(QT_TRANSLATE_NOOP("DNURBS", "Tangent Edges"), Type::Boolean, boolean(true))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Visible"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Hidden"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Geometry>> objects;
            ON_BoundingBox box;
            for (const Value& v : a.in[0])
                if (const auto* g = v.asGeometry(); g && *g) {
                    objects.push_back(*g);
                    box.Union((*g)->BoundingBox());
                }
            if (objects.empty()) {
                error = tr("Needs geometry to draw.");
                return false;
            }
            Make2DView view;
            const std::string named = a.in[2].empty() ? std::string() : words(a.in[2]);
            if (!named.empty()) {
                static const char* names[] = {"Top", "Bottom", "Front", "Back", "Left", "Right"};
                if (std::none_of(std::begin(names), std::end(names), [&](const char* n) { return named == n; })) {
                    error = tr("A standard view is Top, Bottom, Front, Back, Left or Right.");
                    return false;
                }
                view = Make2DView::standard(named);
            } else {
                const ON_Plane p = planeOf(a.in[1]);
                view.name = "Node";
                view.right = p.xaxis, view.up = p.yaxis, view.forward = -p.zaxis;
                view.eye = p.origin;
                if (yes(a.in[3])) {
                    view.perspective = true;
                    const double dist = std::max((box.Center() - p.origin) * view.forward, box.Diagonal().Length() * 0.1);
                    view.focal = dist;
                }
            }
            Make2DOptions o;
            o.hidden = yes(a.in[4]);
            o.tangents = yes(a.in[5]);
            o.progress = [&a](double f) { return !a.ctx.progress || a.ctx.progress("Make2D", f); };
            Make2DResult r = make2D(objects, view, o, tolerance(a.ctx));
            if (r.stopped) {
                error = tr("Stopped.");
                return false;
            }
            for (auto& c : r.visible) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(c.release())));
            for (auto& c : r.hidden) a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(c.release())));
            return true;
        };
        ks.push_back(std::move(k));
    }
    (void)teal;

    const std::vector<std::pair<const char*, const char*>> said = {
        {"disp.custom_preview", QT_TRANSLATE_NOOP("DNURBS", "Shows geometry in a colour of your own (closed flat curves filled); Bake keeps the colour")},
        {"disp.curve_preview", QT_TRANSLATE_NOOP("DNURBS", "Shows a curve in a colour and a line thickness of your own")},
        {"disp.dot", QT_TRANSLATE_NOOP("DNURBS", "A round dot of a colour and size (pixels) at each point")},
        {"disp.cloud", QT_TRANSLATE_NOOP("DNURBS", "A soft blob of colour at each point, as a cloud")},
        {"disp.symbol", QT_TRANSLATE_NOOP("DNURBS", "A marker at each point: shape, size, turn, fill and edge")},
        {"disp.point_list", QT_TRANSLATE_NOOP("DNURBS", "Writes each point's index beside it")},
        {"disp.point_order", QT_TRANSLATE_NOOP("DNURBS", "Arrows from each point to the next, showing their order")},
        {"disp.vector", QT_TRANSLATE_NOOP("DNURBS", "Draws a vector as an arrow from an anchor point")},
        {"disp.legend", QT_TRANSLATE_NOOP("DNURBS", "A key of colours and their words in a corner of the viewport")},
        {"disp.dim_line", QT_TRANSLATE_NOOP("DNURBS", "A dimension of a line's length, set off to one side")},
        {"disp.dim_aligned", QT_TRANSLATE_NOOP("DNURBS", "A dimension between two points, its line through a third")},
        {"disp.dim_serial", QT_TRANSLATE_NOOP("DNURBS", "A row of dimensions between points, measured along a line")},
        {"disp.dim_angular", QT_TRANSLATE_NOOP("DNURBS", "The angle at a centre between two points")},
        {"disp.dim_arc", QT_TRANSLATE_NOOP("DNURBS", "The angle an arc spans")},
        {"disp.dim_circular", QT_TRANSLATE_NOOP("DNURBS", "The angle between two points seen from a circle's centre")},
        {"disp.dim_mesh_angles", QT_TRANSLATE_NOOP("DNURBS", "The angle at each corner of a mesh's faces")},
        {"disp.dim_marker", QT_TRANSLATE_NOOP("DNURBS", "A note with an arrow pointing at a place")},
        {"disp.hatch_pattern", QT_TRANSLATE_NOOP("DNURBS", "Fills closed flat curves with a hatch pattern")},
        {"disp.hatch_gradient", QT_TRANSLATE_NOOP("DNURBS", "Fills closed flat curves with a colour gradient along an axis")},
        {"disp.make2d", QT_TRANSLATE_NOOP("DNURBS", "A flat line drawing of the geometry as seen from a view (Make2D's core)")},
    };
    for (const auto& [key, line] : said) addKindDescription(key, line);
    return ks;
}

[[maybe_unused]] const bool added = addKindSource(displayKinds);

}  // namespace

}  // namespace dn::nodes::kindlib

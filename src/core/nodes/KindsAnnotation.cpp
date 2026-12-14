// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): annotation and drafting nodes. Text, dots, leaders and dimensions
// are made with the same code as DNURBS's own Text, Dot, Leader and Dim commands (Annotation.h, Dimension.h, MoreDims.h);
// styles, linetypes, hatch patterns and drafting scales are definitions that Bake puts into the model (ModelContent.h).
// Hatch pattern files are the plain-text .pat format (one header line per pattern, one line per family of lines), read
// and written by our own code.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Annotation.h"
#include "core/AnnotationStyles.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/Hatch.h"
#include "core/Linetypes.h"
#include "core/MoreDims.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

using namespace dn::nodes::model;

namespace {

[[maybe_unused]] const char* const kAnnotationWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Annotation"), QT_TRANSLATE_NOOP("DNURBS", "Text Entity"), QT_TRANSLATE_NOOP("DNURBS", "Annotation Dot"),
    QT_TRANSLATE_NOOP("DNURBS", "Leader"), QT_TRANSLATE_NOOP("DNURBS", "Linear Dimension"), QT_TRANSLATE_NOOP("DNURBS", "Aligned Dimension"),
    QT_TRANSLATE_NOOP("DNURBS", "Angle Dimension"), QT_TRANSLATE_NOOP("DNURBS", "Arc Angle Dimension"), QT_TRANSLATE_NOOP("DNURBS", "Lines Angle Dimension"),
    QT_TRANSLATE_NOOP("DNURBS", "Radial Dimension"), QT_TRANSLATE_NOOP("DNURBS", "Ordinate Dimension"), QT_TRANSLATE_NOOP("DNURBS", "Centermark"),
    QT_TRANSLATE_NOOP("DNURBS", "Annotation Text"), QT_TRANSLATE_NOOP("DNURBS", "Set Annotation Text"), QT_TRANSLATE_NOOP("DNURBS", "Query Annotation Styles"),
    QT_TRANSLATE_NOOP("DNURBS", "Annotation Style"), QT_TRANSLATE_NOOP("DNURBS", "Annotation Style Overrides"), QT_TRANSLATE_NOOP("DNURBS", "Model Font"),
    QT_TRANSLATE_NOOP("DNURBS", "Query Installed Fonts"), QT_TRANSLATE_NOOP("DNURBS", "Query Linetypes"), QT_TRANSLATE_NOOP("DNURBS", "Model Linetype"),
    QT_TRANSLATE_NOOP("DNURBS", "Query Hatch Patterns"), QT_TRANSLATE_NOOP("DNURBS", "Hatch Line"), QT_TRANSLATE_NOOP("DNURBS", "Model Hatch Pattern"),
    QT_TRANSLATE_NOOP("DNURBS", "Model Hatch"), QT_TRANSLATE_NOOP("DNURBS", "Import Hatch Patterns"), QT_TRANSLATE_NOOP("DNURBS", "Export Hatch Patterns"),
    QT_TRANSLATE_NOOP("DNURBS", "Drafting Scale"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Style"), QT_TRANSLATE_NOOP("DNURBS", "Dot"), QT_TRANSLATE_NOOP("DNURBS", "Points"), QT_TRANSLATE_NOOP("DNURBS", "Point A"),
    QT_TRANSLATE_NOOP("DNURBS", "Point B"), QT_TRANSLATE_NOOP("DNURBS", "Offset"), QT_TRANSLATE_NOOP("DNURBS", "Direction"), QT_TRANSLATE_NOOP("DNURBS", "Dimension"),
    QT_TRANSLATE_NOOP("DNURBS", "Distance"), QT_TRANSLATE_NOOP("DNURBS", "Center"), QT_TRANSLATE_NOOP("DNURBS", "Angle"), QT_TRANSLATE_NOOP("DNURBS", "Arc"),
    QT_TRANSLATE_NOOP("DNURBS", "Line A"), QT_TRANSLATE_NOOP("DNURBS", "Line B"), QT_TRANSLATE_NOOP("DNURBS", "Arc Point"), QT_TRANSLATE_NOOP("DNURBS", "Diameter"),
    QT_TRANSLATE_NOOP("DNURBS", "Radius"), QT_TRANSLATE_NOOP("DNURBS", "Leader Point"), QT_TRANSLATE_NOOP("DNURBS", "Axis"), QT_TRANSLATE_NOOP("DNURBS", "Extend"),
    QT_TRANSLATE_NOOP("DNURBS", "Text Height"), QT_TRANSLATE_NOOP("DNURBS", "Text Heights"), QT_TRANSLATE_NOOP("DNURBS", "Fonts"), QT_TRANSLATE_NOOP("DNURBS", "Arrow Size"),
    QT_TRANSLATE_NOOP("DNURBS", "Decimals"), QT_TRANSLATE_NOOP("DNURBS", "Font"), QT_TRANSLATE_NOOP("DNURBS", "Model Scale"), QT_TRANSLATE_NOOP("DNURBS", "Prefix"),
    QT_TRANSLATE_NOOP("DNURBS", "Suffix"), QT_TRANSLATE_NOOP("DNURBS", "Family"), QT_TRANSLATE_NOOP("DNURBS", "Bold"), QT_TRANSLATE_NOOP("DNURBS", "Italic"),
    QT_TRANSLATE_NOOP("DNURBS", "Segments"), QT_TRANSLATE_NOOP("DNURBS", "Solid"), QT_TRANSLATE_NOOP("DNURBS", "Dashes"), QT_TRANSLATE_NOOP("DNURBS", "Lines"),
    QT_TRANSLATE_NOOP("DNURBS", "Boundary"), QT_TRANSLATE_NOOP("DNURBS", "Rotation"), QT_TRANSLATE_NOOP("DNURBS", "Hatches"), QT_TRANSLATE_NOOP("DNURBS", "Patterns"),
    QT_TRANSLATE_NOOP("DNURBS", "Model Scaling"), QT_TRANSLATE_NOOP("DNURBS", "Layout Scaling"), QT_TRANSLATE_NOOP("DNURBS", "Hatch by View"),
    QT_TRANSLATE_NOOP("DNURBS", "Linetype Scale"), QT_TRANSLATE_NOOP("DNURBS", "Drafting"), QT_TRANSLATE_NOOP("DNURBS", "Line"),
};

bool given(const Data& d) { return !d.empty(); }

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

// The annotation with a style name to take when baked (the model's style of that name; ModelContent.cpp).
Value styled(std::unique_ptr<ON_Geometry> g, const Data& style)
{
    if (!g) return {};
    if (given(style) && !words(style).empty()) {
        Attrs a;
        a.style = words(style);
        putAttrs(*g, a);
    }
    return geometry(std::move(g));
}

std::string fmt(double d)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.12g", d);
    return b;
}

// ---- text, dots, leaders, dimensions

NodeKind textEntity()
{
    NodeKind k = kind("annot.text", "Text Entity", "Annotation");
    k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Text", Type::Text, text("Text")), in("Height", Type::Number, num(0)),
                maybe(in("Style", Type::Text))};
    k.outputs = {out("Text Entity", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        auto t = makeText(words(a.in[1]), planeOf(a.in[0]), std::max(0.0, number(a.in[2])));
        if (!t) return error = tr("The text is empty."), false;
        a.out[0].push_back(styled(std::move(t), a.in[3]));
        return true;
    };
    return k;
}

NodeKind annotationDot()
{
    NodeKind k = kind("annot.dot", "Annotation Dot", "Annotation");
    k.inputs = {in("Location", Type::Point, point(0, 0, 0)), in("Text", Type::Text, text("Dot")), in("Height", Type::Integer, integer(14))};
    k.outputs = {out("Dot", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        auto d = makeDot(pointOf(a.in[0]), words(a.in[1]));
        if (!d) return error = tr("The text is empty."), false;
        const long long h = integerOf(a.in[2]);
        if (h >= 3 && h <= 200) d->SetHeightInPoints(int(h));
        a.out[0].push_back(geometry(std::move(d)));
        return true;
    };
    return k;
}

NodeKind leader()
{
    NodeKind k = kind("annot.leader", "Leader", "Annotation");
    k.inputs = {whole("Points", Type::Point), in("Text", Type::Text, text("Note")), in("Plane", Type::Plane, plane(ON_Plane::World_xy)),
                maybe(in("Style", Type::Text))};
    k.outputs = {out("Leader", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<ON_3dPoint> pts;
        for (const Value& v : a.in[0])
            if (const ON_3dPoint* p = v.asPoint()) pts.push_back(*p);
        auto l = makeLeader(pts, planeOf(a.in[2]), words(a.in[1]));
        if (!l) return error = tr("A leader needs two different points and some text."), false;
        a.out[0].push_back(styled(std::move(l), a.in[3]));
        return true;
    };
    return k;
}

NodeKind linearDimension()
{
    NodeKind k = kind("annot.linear", "Linear Dimension", "Annotation");
    k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Point A", Type::Point, point(0, 0, 0)), in("Point B", Type::Point, point(10, 0, 0)),
                in("Offset", Type::Number, num(5)), in("Direction", Type::Text, text("Horizontal")), maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Distance", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Plane p = planeOf(a.in[0]);
        const ON_3dPoint pa = pointOf(a.in[1]), pb = pointOf(a.in[2]);
        std::string dir = words(a.in[4]);
        for (char& c : dir) c = char(std::tolower(static_cast<unsigned char>(c)));
        const bool vertical = dir.rfind("v", 0) == 0;
        const ON_3dPoint mid = (pa + pb) / 2;
        const ON_3dPoint linePoint = mid + (vertical ? p.xaxis : p.yaxis) * number(a.in[3]);
        auto d = makeLinearDimension(vertical ? DimKind::Vertical : DimKind::Horizontal, p, pa, pb, linePoint);
        if (!d) return error = tr("The points make no length in that direction."), false;
        const double m = d->Measurement();
        a.out[0].push_back(styled(std::move(d), a.in[5]));
        a.out[1].push_back(Value::number(m));
        return true;
    };
    return k;
}

NodeKind alignedDimension()
{
    NodeKind k = kind("annot.aligned", "Aligned Dimension", "Annotation");
    k.inputs = {in("Point A", Type::Point, point(0, 0, 0)), in("Point B", Type::Point, point(10, 5, 0)), in("Offset", Type::Number, num(5)),
                in("Plane", Type::Plane, plane(ON_Plane::World_xy)), maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Distance", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Plane p = planeOf(a.in[3]);
        const ON_3dPoint pa = pointOf(a.in[0]), pb = pointOf(a.in[1]);
        ON_3dVector along = pb - pa;
        ON_3dVector side = ON_CrossProduct(p.zaxis, along);
        if (!side.Unitize()) return error = tr("The points make no length in that direction."), false;
        auto d = makeLinearDimension(DimKind::Aligned, p, pa, pb, (pa + pb) / 2 + side * number(a.in[2]));
        if (!d) return error = tr("The points make no length in that direction."), false;
        const double m = d->Measurement();
        a.out[0].push_back(styled(std::move(d), a.in[4]));
        a.out[1].push_back(Value::number(m));
        return true;
    };
    return k;
}

NodeKind angleDimension()
{
    NodeKind k = kind("annot.angle", "Angle Dimension", "Annotation");
    k.inputs = {in("Center", Type::Point, point(0, 0, 0)), in("Point A", Type::Point, point(10, 0, 0)), in("Point B", Type::Point, point(0, 10, 0)),
                in("Offset", Type::Number, num(6)), maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Angle", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_3dPoint c = pointOf(a.in[0]), pa = pointOf(a.in[1]), pb = pointOf(a.in[2]);
        ON_3dVector u = pa - c, v = pb - c;
        if (!u.Unitize() || !v.Unitize()) return error = tr("The three points lie in a line."), false;
        ON_3dVector bis = u + v;
        if (!bis.Unitize()) return error = tr("The three points lie in a line."), false;
        auto d = makePointsAngleDimension(c, pa, pb, c + bis * std::max(1e-6, number(a.in[3])));
        if (!d) return error = tr("The three points lie in a line."), false;
        const double deg = d->Measurement() * 180.0 / ON_PI;
        a.out[0].push_back(styled(std::move(d), a.in[4]));
        a.out[1].push_back(Value::number(deg));
        return true;
    };
    return k;
}

NodeKind arcAngleDimension()
{
    NodeKind k = kind("annot.angle.arc", "Arc Angle Dimension", "Annotation");
    k.inputs = {in("Arc", Type::Geometry), in("Offset", Type::Number, num(3)), maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Angle", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        ON_Arc arc;
        if (!c || !c->IsArc(nullptr, &arc, 1e-6) || arc.IsCircle()) return error = tr("This takes an arc (not a whole circle)."), false;
        const ON_3dPoint mid = arc.PointAt(arc.Domain().Mid());
        ON_3dVector out = mid - arc.Center();
        out.Unitize();
        auto d = makeArcAngleDimension(arc, mid + out * number(a.in[1]));
        if (!d) return error = tr("This takes an arc (not a whole circle)."), false;
        const double deg = d->Measurement() * 180.0 / ON_PI;
        a.out[0].push_back(styled(std::move(d), a.in[2]));
        a.out[1].push_back(Value::number(deg));
        return true;
    };
    return k;
}

NodeKind linesAngleDimension()
{
    NodeKind k = kind("annot.angle.lines", "Lines Angle Dimension", "Annotation");
    k.inputs = {in("Line A", Type::Geometry), in("Line B", Type::Geometry), in("Arc Point", Type::Point, point(5, 5, 0)), maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Angle", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve *ca = curveOf(a.in[0]), *cb = curveOf(a.in[1]);
        if (!ca || !cb || !ca->IsLinear() || !cb->IsLinear()) return error = tr("This takes two straight lines."), false;
        const ON_Line la(ca->PointAtStart(), ca->PointAtEnd()), lb(cb->PointAtStart(), cb->PointAtEnd());
        auto d = makeAngleDimension(la, la.PointAt(0.5), lb, lb.PointAt(0.5), pointOf(a.in[2]));
        if (!d) return error = tr("The lines are parallel."), false;
        const double deg = d->Measurement() * 180.0 / ON_PI;
        a.out[0].push_back(styled(std::move(d), a.in[3]));
        a.out[1].push_back(Value::number(deg));
        return true;
    };
    return k;
}

NodeKind radialDimension()
{
    NodeKind k = kind("annot.radial", "Radial Dimension", "Annotation");
    k.inputs = {in("Curve", Type::Geometry), in("Point", Type::Point, point(10, 10, 0)), in("Diameter", Type::Boolean, boolean(false)),
                maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Radius", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        ON_Circle circle;
        if (!c || !circleAt(*c, pointOf(a.in[1]), circle)) return error = tr("This takes a curved curve (a circle or arc)."), false;
        auto d = makeRadialDimension(yes(a.in[2]), circle, pointOf(a.in[1]));
        if (!d) return error = tr("This takes a curved curve (a circle or arc)."), false;
        a.out[0].push_back(styled(std::move(d), a.in[3]));
        a.out[1].push_back(Value::number(circle.Radius()));
        return true;
    };
    return k;
}

NodeKind ordinateDimension()
{
    NodeKind k = kind("annot.ordinate", "Ordinate Dimension", "Annotation");
    k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Base", Type::Point, point(0, 0, 0)), in("Point", Type::Point, point(10, 5, 0)),
                in("Leader Point", Type::Point, point(15, 5, 0)), in("Axis", Type::Text, text("Auto")), maybe(in("Style", Type::Text))};
    k.outputs = {out("Dimension", Type::Geometry), out("Value", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        std::string ax = words(a.in[4]);
        for (char& c : ax) c = char(std::tolower(static_cast<unsigned char>(c)));
        const OrdinateAxis axis = ax == "x" ? OrdinateAxis::X : ax == "y" ? OrdinateAxis::Y : OrdinateAxis::Auto;
        auto d = makeOrdinateDimension(planeOf(a.in[0]), pointOf(a.in[1]), pointOf(a.in[2]), pointOf(a.in[3]), axis);
        if (!d) return error = tr("The leader point must differ from the point."), false;
        const double m = d->Measurement();
        a.out[0].push_back(styled(std::move(d), a.in[5]));
        a.out[1].push_back(Value::number(m));
        return true;
    };
    return k;
}

NodeKind centermark()
{
    NodeKind k = kind("annot.centermark", "Centermark", "Annotation");
    k.inputs = {in("Curve", Type::Geometry), in("Extend", Type::Boolean, boolean(false)), maybe(in("Style", Type::Text))};
    k.outputs = {out("Centermark", Type::Geometry), out("Center", Type::Point), out("Radius", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        ON_Arc arc;
        if (!c || !c->IsArc(nullptr, &arc, 1e-6)) return error = tr("This takes a circle or arc."), false;
        const ON_Circle circle(arc.Plane(), arc.Radius());
        auto m = makeCentermark(circle, yes(a.in[1]));
        if (!m) return error = tr("This takes a circle or arc."), false;
        a.out[0].push_back(styled(std::move(m), a.in[2]));
        a.out[1].push_back(Value::point(circle.Center()));
        a.out[2].push_back(Value::number(circle.Radius()));
        return true;
    };
    return k;
}

NodeKind annotationText()
{
    NodeKind k = kind("annot.read", "Annotation Text", "Annotation");
    k.inputs = {in("Annotation", Type::Geometry)};
    k.outputs = {out("Text", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This takes a text, dot, leader or dimension."), false;
        if (isTextAnnotation(*g)) a.out[0].push_back(Value::text(dn::annotationText(*g)));
        else if (const auto* an = ON_Annotation::Cast(g)) a.out[0].push_back(Value::text(utf8(an->PlainText())));
        else return error = tr("This takes a text, dot, leader or dimension."), false;
        return true;
    };
    return k;
}

NodeKind setAnnotationText()
{
    NodeKind k = kind("annot.settext", "Set Annotation Text", "Annotation");
    k.inputs = {in("Annotation", Type::Geometry), in("Text", Type::Text, text("Text")), in("Height", Type::Number, num(0))};
    k.outputs = {out("Annotation", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This takes a text, dot or leader."), false;
        auto c = withText(*g, words(a.in[1]), std::max(0.0, number(a.in[2])));
        if (!c) return error = tr("This takes a text, dot or leader, and some text."), false;
        putAttrs(*c, attrsOf(*g));
        a.out[0].push_back(geometry(std::move(c)));
        return true;
    };
    return k;
}

// ---- styles and fonts

std::shared_ptr<const ON_DimStyle> styleFor(const EvalContext& ctx, const std::string& name)
{
    if (ctx.model && !name.empty())
        if (auto s = annotationStyleNamed(*ctx.model, name)) return s;
    if (ctx.model) return std::make_shared<ON_DimStyle>(ctx.model->dimStyle(ctx.model->currentDimStyleId()));
    return std::make_shared<ON_DimStyle>(defaultDimStyle());
}

NodeKind queryStyles()
{
    NodeKind k = kind("annot.styles", "Query Annotation Styles", "Annotation");
    k.mainThread = k.readsModel = true;
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Text Heights", Type::Number), out("Fonts", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!a.ctx.model) return error = tr("There is no model to read."), false;
        for (const auto& s : annotationStyles(*a.ctx.model)) {
            const std::string n = styleName(*s);
            if (!wildcard(words(a.in[0]), n)) continue;
            a.out[0].push_back(Value::text(n));
            a.out[1].push_back(Value::number(s->TextHeight()));
            a.out[2].push_back(Value::text(utf8(s->Font().FamilyName())));
        }
        return true;
    };
    return k;
}

NodeKind annotationStyle()
{
    NodeKind k = kind("annot.style", "Annotation Style", "Annotation");
    k.mainThread = true;
    k.inputs = {in("Name", Type::Text, text("Style 01")), maybe(in("Text Height", Type::Number)), maybe(in("Arrow Size", Type::Number)),
                maybe(in("Decimals", Type::Integer)), maybe(in("Font", Type::Text)), maybe(in("Model Scale", Type::Number)),
                maybe(in("Prefix", Type::Text)), maybe(in("Suffix", Type::Text))};
    k.outputs = {out("Style", Type::Geometry), out("Name", Type::Text), out("Text Height", Type::Number), out("Arrow Size", Type::Number),
                 out("Decimals", Type::Integer), out("Font", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("An annotation style needs a name."), false;
        auto base = styleFor(a.ctx, name);
        auto s = std::make_shared<ON_DimStyle>(*base);
        bool changed = false;
        if (given(a.in[1])) {
            if (!(number(a.in[1]) > 0)) return error = tr("Text Height must be more than 0."), false;
            s->SetTextHeight(number(a.in[1])), changed = true;
        }
        if (given(a.in[2])) {
            if (!(number(a.in[2]) > 0)) return error = tr("Arrow Size must be more than 0."), false;
            s->SetArrowSize(number(a.in[2])), changed = true;
        }
        if (given(a.in[3])) s->SetLengthResolution(int(std::clamp(integerOf(a.in[3]), 0LL, 8LL))), changed = true;
        if (given(a.in[4]) && !words(a.in[4]).empty()) {
            std::string fam = words(a.in[4]);
            bool bold = false;
            for (const char* suffix : {" Bold Italic", " Italic", " Bold"})
                if (fam.size() > std::strlen(suffix) && fam.compare(fam.size() - std::strlen(suffix), std::string::npos, suffix) == 0) {
                    bold = std::string(suffix).find("Bold") != std::string::npos;
                    fam.resize(fam.size() - std::strlen(suffix));
                    break;
                }
            if (const ON_Font* f = ON_Font::GetManagedFont(ON_wString(fam.c_str()), bold)) s->SetFont(*f), changed = true;
        }
        if (given(a.in[5])) {
            if (!(number(a.in[5]) > 0)) return error = tr("Model Scale must be more than 0."), false;
            s->SetDimScale(number(a.in[5])), changed = true;
        }
        if (given(a.in[6])) s->SetPrefix(ON_wString(words(a.in[6]).c_str())), changed = true;
        if (given(a.in[7])) s->SetSuffix(ON_wString(words(a.in[7]).c_str())), changed = true;
        if (changed || !a.ctx.model || !annotationStyleNamed(*a.ctx.model, name)) {
            auto c = std::make_shared<ContentObject>();
            c->kind = "style";
            c->fields["name"] = name;
            c->payload = s;
            a.out[0].push_back(content(c));
        }
        a.out[1].push_back(Value::text(name));
        a.out[2].push_back(Value::number(s->TextHeight()));
        a.out[3].push_back(Value::number(s->ArrowSize()));
        a.out[4].push_back(Value::integer(s->LengthResolution()));
        a.out[5].push_back(Value::text(utf8(s->Font().FamilyName())));
        return true;
    };
    return k;
}

NodeKind styleOverrides()
{
    NodeKind k = kind("annot.override", "Annotation Style Overrides", "Annotation");
    k.mainThread = true;
    k.inputs = {in("Annotation", Type::Geometry), maybe(in("Style", Type::Text)), maybe(in("Text Height", Type::Number)),
                maybe(in("Arrow Size", Type::Number)), maybe(in("Decimals", Type::Integer))};
    k.outputs = {out("Annotation", Type::Geometry), out("Style", Type::Text), out("Text Height", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        const auto* an = g ? ON_Annotation::Cast(g) : nullptr;
        if (!an) return error = tr("This takes a text, leader or dimension."), false;
        std::unique_ptr<ON_Geometry> holder(static_cast<ON_Geometry*>(an->Duplicate()));
        auto* c = ON_Annotation::Cast(holder.get());
        Attrs at = attrsOf(*c);
        if (given(a.in[1]) && !words(a.in[1]).empty()) at.style = words(a.in[1]);
        auto parent = styleFor(a.ctx, at.style.value_or(""));
        if (given(a.in[2])) c->SetTextHeight(parent.get(), std::max(1e-6, number(a.in[2])));
        if (given(a.in[3])) c->SetArrowSize(parent.get(), std::max(1e-6, number(a.in[3])));
        if (given(a.in[4])) c->SetLengthResolution(parent.get(), int(std::clamp(integerOf(a.in[4]), 0LL, 8LL)));
        putAttrs(*c, at);
        const double h = c->TextHeight(parent.get());
        a.out[0].push_back(geometry(std::move(holder)));
        a.out[1].push_back(Value::text(at.style.value_or(styleName(*parent))));
        a.out[2].push_back(Value::number(h));
        return true;
    };
    return k;
}

NodeKind modelFont()
{
    NodeKind k = kind("annot.font", "Model Font", "Annotation");
    k.inputs = {in("Family", Type::Text, text("Arial")), in("Bold", Type::Boolean, boolean(false)), in("Italic", Type::Boolean, boolean(false))};
    k.outputs = {out("Font", Type::Text), out("Family", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string fam = words(a.in[0]);
        if (fam.empty()) return error = tr("Give a font family."), false;
        const bool b = yes(a.in[1]), i = yes(a.in[2]);
        a.out[0].push_back(Value::text(fam + (b && i ? " Bold Italic" : b ? " Bold" : i ? " Italic" : "")));
        a.out[1].push_back(Value::text(fam));
        return true;
    };
    return k;
}

NodeKind installedFonts()
{
    NodeKind k = kind("annot.fonts", "Query Installed Fonts", "Annotation");
    k.mainThread = true;
    k.inputs = {in("Family", Type::Text, text("*"))};
    k.outputs = {out("Fonts", Type::Text)};
    k.run = [](RunArgs& a, std::string&) {
        std::vector<std::string> all;
        if (modelHooks().fonts) all = modelHooks().fonts();
        else if (a.ctx.model) all = fontsInUse(*a.ctx.model);
        if (all.empty()) a.warnings.push_back(tr("The installed fonts are known only in the editor's window."));
        for (const std::string& f : all)
            if (wildcard(words(a.in[0]), f)) a.out[0].push_back(Value::text(f));
        return true;
    };
    return k;
}

// ---- linetypes

std::string segmentsText(const ON_Linetype& l)
{
    std::string s;
    for (int i = 0; i < l.SegmentCount(); ++i) {
        const ON_LinetypeSegment seg = l.Segment(i);
        if (!s.empty()) s += ",";
        s += fmt(seg.m_seg_type == ON_LinetypeSegment::eSegType::stSpace ? -seg.m_length : seg.m_length);
    }
    return s.empty() ? "continuous" : s;
}

NodeKind queryLinetypes()
{
    NodeKind k = kind("draft.linetypes", "Query Linetypes", "Annotation");
    k.mainThread = k.readsModel = true;
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Segments", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!a.ctx.model) return error = tr("There is no model to read."), false;
        for (const ON_Linetype& l : a.ctx.model->linetypes()) {
            if (!wildcard(words(a.in[0]), utf8(l.Name()))) continue;
            a.out[0].push_back(Value::text(utf8(l.Name())));
            a.out[1].push_back(Value::text(segmentsText(l)));
        }
        return true;
    };
    return k;
}

NodeKind modelLinetype()
{
    NodeKind k = kind("draft.linetype", "Model Linetype", "Annotation");
    k.mainThread = true;
    k.inputs = {in("Name", Type::Text, text("Dashes")), maybe(whole("Segments", Type::Number)), maybe(in("Width", Type::Number))};
    k.outputs = {out("Linetype", Type::Geometry), out("Name", Type::Text), out("Segments", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("A linetype needs a name and segments."), false;
        if (a.in[1].empty()) {
            const ON_Linetype* found = nullptr;
            if (a.ctx.model)
                for (const ON_Linetype& l : a.ctx.model->linetypes())
                    if (ON_wString::EqualOrdinal(l.Name(), ON_wString(name.c_str()), true)) found = &l;
            if (!found)
                for (const ON_Linetype& l : standardLinetypes())
                    if (ON_wString::EqualOrdinal(l.Name(), ON_wString(name.c_str()), true)) found = &l;
            if (!found) return error = tr("There is no linetype %1; give Segments to make one.", name), false;
            a.out[1].push_back(Value::text(name));
            a.out[2].push_back(Value::text(segmentsText(*found)));
            return true;
        }
        auto l = std::make_shared<ON_Linetype>();
        for (const Value& v : withoutEmpty(a, 1, "Segments")) {
            const double d = *v.asNumber();
            ON_LinetypeSegment seg;
            seg.m_length = std::abs(d);
            seg.m_seg_type = d < 0 ? ON_LinetypeSegment::eSegType::stSpace : ON_LinetypeSegment::eSegType::stLine;
            l->AppendSegment(seg);
        }
        if (given(a.in[2]) && number(a.in[2]) > 0) l->SetWidth(number(a.in[2]));
        auto c = std::make_shared<ContentObject>();
        c->kind = "linetype";
        c->fields["name"] = name;
        c->payload = l;
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::text(name));
        a.out[2].push_back(Value::text(segmentsText(*l)));
        return true;
    };
    return k;
}

// ---- hatches

// A hatch line as text: "angle;bx,by;ox,oy;d1,d2,..." (degrees; base and offset in the pattern's units; dashes:
// positive drawn, negative gaps, none: continuous).
std::string hatchLineText(const ON_HatchLine& l)
{
    // Card 77H: in degrees for any angle, brought into 0..360 (-45 gave -0.785398..., the radians, as ON_HatchLine's
    // AngleDegrees does outside that range).
    double deg = std::fmod(l.AngleRadians() * 180.0 / ON_PI, 360.0);
    if (deg < 0) deg += 360.0;
    if (std::abs(deg - 360.0) < 1e-9) deg = 0;
    std::string t = fmt(deg) + ";" + fmt(l.Base().x) + "," + fmt(l.Base().y) + ";" + fmt(l.Offset().x) + "," + fmt(l.Offset().y) + ";";
    for (int i = 0; i < l.DashCount(); ++i) t += (i ? "," : "") + fmt(l.Dash(i));
    return t;
}
bool readHatchLine(const std::string& text, ON_HatchLine& out)
{
    std::vector<std::string> parts;
    std::stringstream ss(text);
    std::string p;
    while (std::getline(ss, p, ';')) parts.push_back(p);
    if (parts.size() < 3) return false;
    double ang = 0, bx = 0, by = 0, ox = 0, oy = 0;
    if (std::sscanf(parts[0].c_str(), "%lf", &ang) != 1 || std::sscanf(parts[1].c_str(), "%lf,%lf", &bx, &by) != 2 ||
        std::sscanf(parts[2].c_str(), "%lf,%lf", &ox, &oy) != 2)
        return false;
    ON_SimpleArray<double> dashes;
    if (parts.size() > 3) {
        std::stringstream ds(parts[3]);
        std::string d;
        while (std::getline(ds, d, ','))
            if (!d.empty()) dashes.Append(std::strtod(d.c_str(), nullptr));
    }
    out = ON_HatchLine(ang * ON_PI / 180.0, ON_2dPoint(bx, by), ON_2dVector(ox, oy), dashes);
    return true;
}

NodeKind queryHatchPatterns()
{
    NodeKind k = kind("draft.hatchpatterns", "Query Hatch Patterns", "Annotation");
    k.mainThread = k.readsModel = true;
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Solid", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!a.ctx.model) return error = tr("There is no model to read."), false;
        std::vector<ON_HatchPattern> all = a.ctx.model->hatchPatterns();
        for (const ON_HatchPattern& s : standardHatchPatterns())
            if (std::none_of(all.begin(), all.end(), [&](const ON_HatchPattern& p) { return ON_wString::EqualOrdinal(p.Name(), s.Name(), true); }))
                all.push_back(s);
        for (const ON_HatchPattern& p : all) {
            if (!wildcard(words(a.in[0]), utf8(p.Name()))) continue;
            a.out[0].push_back(Value::text(utf8(p.Name())));
            a.out[1].push_back(Value::boolean(fillsSolid(p)));
        }
        return true;
    };
    return k;
}

NodeKind hatchLine()
{
    NodeKind k = kind("draft.hatchline", "Hatch Line", "Annotation");
    k.inputs = {in("Angle", Type::Number, num(45)), in("Base", Type::Point, point(0, 0, 0)), in("Offset", Type::Vector, vector(0, 3, 0)),
                maybe(whole("Dashes", Type::Number))};
    k.outputs = {out("Line", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_3dVector o = vectorOf(a.in[2]);
        if (std::abs(o.y) < 1e-9) return error = tr("The offset must move the lines apart (its Y not 0)."), false;
        ON_SimpleArray<double> dashes;
        for (const Value& v : withoutEmpty(a, 3, "Dashes")) dashes.Append(*v.asNumber());
        const ON_3dPoint b = pointOf(a.in[1]);
        const ON_HatchLine l(number(a.in[0]) * ON_PI / 180.0, ON_2dPoint(b.x, b.y), ON_2dVector(o.x, o.y), dashes);
        a.out[0].push_back(Value::text(hatchLineText(l)));
        return true;
    };
    return k;
}

const ON_HatchPattern* findPattern(const EvalContext& ctx, const std::string& name)
{
    if (ctx.model)
        for (const ON_HatchPattern& p : ctx.model->hatchPatterns())
            if (ON_wString::EqualOrdinal(p.Name(), ON_wString(name.c_str()), true)) return &p;
    for (const ON_HatchPattern& p : standardHatchPatterns())
        if (ON_wString::EqualOrdinal(p.Name(), ON_wString(name.c_str()), true)) return &p;
    return nullptr;
}

NodeKind hatchPattern()
{
    NodeKind k = kind("draft.hatchpattern", "Model Hatch Pattern", "Annotation");
    k.mainThread = true;
    k.inputs = {in("Name", Type::Text, text("Pattern 01")), maybe(whole("Lines", Type::Text))};
    k.outputs = {out("Pattern", Type::Geometry), out("Name", Type::Text), out("Lines", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("A hatch pattern needs a name."), false;
        if (a.in[1].empty()) {
            const ON_HatchPattern* p = findPattern(a.ctx, name);
            if (!p) return error = tr("There is no hatch pattern %1; give Lines to make one.", name), false;
            a.out[1].push_back(Value::text(name));
            for (int i = 0; i < p->HatchLineCount(); ++i) a.out[2].push_back(Value::text(hatchLineText(*p->HatchLine(i))));
            return true;
        }
        auto p = std::make_shared<ON_HatchPattern>();
        p->SetFillType(ON_HatchPattern::HatchFillType::Lines);
        for (const Value& v : a.in[1]) {
            ON_HatchLine l;
            if (!readHatchLine(toText(v), l)) return error = tr("Not a hatch line: %1 (make one with Hatch Line).", toText(v)), false;
            p->AddHatchLine(l);
            a.out[2].push_back(v);
        }
        auto c = std::make_shared<ContentObject>();
        c->kind = "hatchpattern";
        c->fields["name"] = name;
        c->payload = p;
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::text(name));
        return true;
    };
    return k;
}

NodeKind modelHatch()
{
    NodeKind k = kind("draft.hatch", "Model Hatch", "Annotation");
    k.inputs = {whole("Boundary", Type::Geometry), in("Pattern", Type::Text, text("Solid")), in("Rotation", Type::Number, num(0)),
                in("Scale", Type::Number, num(1)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Hatches", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<const ON_Curve*> curves;
        for (const Value& v : a.in[0])
            if (const auto* c = ON_Curve::Cast(geometryOf(v))) curves.push_back(c);
        if (curves.empty()) return error = tr("Hatch takes closed planar curves."), false;
        const std::string pattern = words(a.in[1]);
        int index = 0;
        const auto& std = standardHatchPatterns();
        for (size_t i = 0; i < std.size(); ++i)
            if (ON_wString::EqualOrdinal(std[i].Name(), ON_wString(pattern.c_str()), true)) index = int(i);
        if (!(number(a.in[3]) > 0)) return error = tr("Scale must be more than 0."), false;
        int skipped = 0;
        auto hatches = makeHatches(curves, planeOf(a.in[4]), index, number(a.in[2]) * ON_PI / 180.0, number(a.in[3]), tolerance(a.ctx), &skipped);
        if (hatches.empty()) return error = tr("Hatch takes closed planar curves."), false;
        if (skipped) a.warnings.push_back(tr("%1 curves are not closed and planar: left out.", skipped));
        for (auto& h : hatches) {
            Attrs at;
            at.hatchPattern = pattern;
            putAttrs(*h, at);
            a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(h.release())));
        }
        return true;
    };
    return k;
}

// .pat: "*NAME, description" then lines "angle, x, y, dx, dy [, dash ...]"; ';' starts a comment.
std::vector<std::shared_ptr<ON_HatchPattern>> readPat(const std::string& path, std::string& error)
{
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    std::vector<std::shared_ptr<ON_HatchPattern>> out;
    if (!f) return error = tr("Cannot read %1.", path), out;
    std::string line;
    while (std::getline(f, line)) {
        if (const size_t sc = line.find(';'); sc != std::string::npos) line.resize(sc);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        line = line.substr(s);
        if (line.empty()) continue;
        if (line[0] == '*') {
            auto p = std::make_shared<ON_HatchPattern>();
            const size_t comma = line.find(',');
            std::string name = line.substr(1, comma == std::string::npos ? std::string::npos : comma - 1);
            while (!name.empty() && name.back() == ' ') name.pop_back();
            p->SetName(ON_wString(name.c_str()));
            if (comma != std::string::npos) {
                std::string d = line.substr(comma + 1);
                while (!d.empty() && d[0] == ' ') d.erase(0, 1);
                p->SetDescription(ON_wString(d.c_str()));
            }
            p->SetFillType(ON_HatchPattern::HatchFillType::Lines);
            out.push_back(p);
            continue;
        }
        if (out.empty()) continue;
        std::vector<double> v;
        std::stringstream ss(line);
        std::string part;
        while (std::getline(ss, part, ',')) {
            char* end = nullptr;
            const double d = std::strtod(part.c_str(), &end);
            if (end == part.c_str()) break;
            v.push_back(d);
        }
        if (v.size() < 5) continue;
        ON_SimpleArray<double> dashes;
        for (size_t i = 5; i < v.size(); ++i) dashes.Append(v[i]);
        out.back()->AddHatchLine(ON_HatchLine(v[0] * ON_PI / 180.0, ON_2dPoint(v[1], v[2]), ON_2dVector(v[3], v[4]), dashes));
    }
    // A header with no lines is a solid fill.
    for (auto& p : out)
        if (p->HatchLineCount() == 0) p->SetFillType(ON_HatchPattern::HatchFillType::Solid);
    if (out.empty()) error = tr("%1 has no hatch patterns.", path);
    return out;
}

NodeKind importPatterns()
{
    NodeKind k = kind("draft.pattern.import", "Import Hatch Patterns", "Annotation");
    k.inputs = {in("File", Type::Text, text(""))};
    k.outputs = {out("Patterns", Type::Geometry), out("Names", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto pats = readPat(words(a.in[0]), error);
        if (pats.empty()) return false;
        for (const auto& p : pats) {
            auto c = std::make_shared<ContentObject>();
            c->kind = "hatchpattern";
            c->fields["name"] = utf8(p->Name());
            c->payload = p;
            a.out[0].push_back(content(c));
            a.out[1].push_back(Value::text(utf8(p->Name())));
        }
        return true;
    };
    return k;
}

NodeKind exportPatterns()
{
    NodeKind k = kind("draft.pattern.export", "Export Hatch Patterns", "Annotation");
    k.mainThread = true;
    k.inputs = {whole("Patterns", Type::Any), in("File", Type::Text, text("")), in("Write", Type::Boolean, boolean(false))};
    k.outputs = {out("File", Type::Text), out("Exported", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string path = words(a.in[1]);
        a.out[0].push_back(Value::text(path));
        std::vector<ON_HatchPattern> pats;
        for (const Value& v : a.in[0]) {
            if (const ContentObject* c = contentOf(v); c && c->kind == "hatchpattern") {
                if (const auto* p = ON_HatchPattern::Cast(c->payload.get())) {
                    ON_HatchPattern copy(*p);
                    copy.SetName(ON_wString(c->field("name").c_str()));
                    pats.push_back(copy);
                }
            } else if (const ON_HatchPattern* p = findPattern(a.ctx, toText(v))) pats.push_back(*p);
            else return error = tr("There is no hatch pattern %1.", toText(v)), false;
        }
        if (!yes(a.in[2])) {
            a.out[1].push_back(Value::integer(0));
            a.warnings.push_back(tr("Nothing written: switch Write on to write the file."));
            return true;
        }
        if (path.empty() || !std::filesystem::path(path).is_absolute()) return error = tr("Give the whole path of the file to write."), false;
        std::ofstream f(std::filesystem::path(path), std::ios::binary);
        if (!f) return error = tr("Cannot write %1.", path), false;
        f << ";; Hatch patterns written by Sophicfire\n";
        for (const ON_HatchPattern& p : pats) {
            f << "*" << utf8(p.Name());
            if (!p.Description().IsEmpty()) f << ", " << utf8(p.Description());
            f << "\n";
            for (int i = 0; i < p.HatchLineCount(); ++i) {
                const ON_HatchLine* l = p.HatchLine(i);
                f << fmt(l->AngleDegrees()) << ", " << fmt(l->Base().x) << ", " << fmt(l->Base().y) << ", " << fmt(l->Offset().x) << ", "
                  << fmt(l->Offset().y);
                for (int d = 0; d < l->DashCount(); ++d) f << ", " << fmt(l->Dash(d));
                f << "\n";
            }
        }
        a.out[1].push_back(Value::integer((long long)pats.size()));
        return true;
    };
    return k;
}

NodeKind draftingScale()
{
    NodeKind k = kind("draft.scale", "Drafting Scale", "Annotation");
    k.mainThread = true;
    k.inputs = {maybe(in("Model Scaling", Type::Boolean)), maybe(in("Layout Scaling", Type::Boolean)), maybe(in("Hatch by View", Type::Boolean)),
                maybe(in("Linetype Scale", Type::Number))};
    k.outputs = {out("Drafting", Type::Geometry), out("Model Scaling", Type::Boolean), out("Layout Scaling", Type::Boolean),
                 out("Hatch by View", Type::Boolean), out("Linetype Scale", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        DocSettings s = a.ctx.model ? a.ctx.model->settings() : DocSettings{};
        bool byView = a.ctx.model ? a.ctx.model->hatchScaledByView() : false;
        auto c = std::make_shared<ContentObject>();
        c->kind = "drafting";
        if (given(a.in[0])) s.modelSpaceScaling = yes(a.in[0]), c->fields["modelscaling"] = yes(a.in[0]) ? "1" : "0";
        if (given(a.in[1])) s.extras.layoutSpaceScaling = yes(a.in[1]), c->fields["layoutscaling"] = yes(a.in[1]) ? "1" : "0";
        if (given(a.in[2])) byView = yes(a.in[2]), c->fields["hatchbyview"] = yes(a.in[2]) ? "1" : "0";
        if (given(a.in[3])) {
            if (!(number(a.in[3]) > 0)) return error = tr("Linetype Scale must be more than 0."), false;
            s.linetypeScale = number(a.in[3]);
            c->fields["linetypescale"] = toText(a.in[3][0]);
        }
        if (!c->fields.empty()) a.out[0].push_back(content(c));
        a.out[1].push_back(Value::boolean(s.modelSpaceScaling));
        a.out[2].push_back(Value::boolean(s.extras.layoutSpaceScaling));
        a.out[3].push_back(Value::boolean(byView));
        a.out[4].push_back(Value::number(s.linetypeScale));
        return true;
    };
    return k;
}

std::vector<NodeKind> annotationKinds()
{
    return {textEntity(),       annotationDot(),     leader(),           linearDimension(), alignedDimension(), angleDimension(),
            arcAngleDimension(), linesAngleDimension(), radialDimension(), ordinateDimension(), centermark(),     annotationText(),
            setAnnotationText(), queryStyles(),      annotationStyle(),  styleOverrides(),  modelFont(),        installedFonts(),
            queryLinetypes(),   modelLinetype(),     queryHatchPatterns(), hatchLine(),     hatchPattern(),     modelHatch(),
            importPatterns(),   exportPatterns(),    draftingScale()};
}

const bool kDescribed = [] {
    const std::pair<const char*, const char*> d[] = {
        {"annot.text", QT_TRANSLATE_NOOP("DNURBS", "Text on a plane; Height 0 takes the style's")},
        {"annot.dot", QT_TRANSLATE_NOOP("DNURBS", "A dot with a label at a point, always facing the view")},
        {"annot.leader", QT_TRANSLATE_NOOP("DNURBS", "An arrow at the first point, through the others, the text after the last")},
        {"annot.linear", QT_TRANSLATE_NOOP("DNURBS", "A horizontal or vertical dimension between two points, its line Offset away")},
        {"annot.aligned", QT_TRANSLATE_NOOP("DNURBS", "A dimension along the line between two points, its line Offset beside it")},
        {"annot.angle", QT_TRANSLATE_NOOP("DNURBS", "The angle at a centre point from A to B, its arc Offset out")},
        {"annot.angle.arc", QT_TRANSLATE_NOOP("DNURBS", "An arc's angle at its centre, the dimension arc Offset outside")},
        {"annot.angle.lines", QT_TRANSLATE_NOOP("DNURBS", "The angle between two lines, the arc through a point")},
        {"annot.radial", QT_TRANSLATE_NOOP("DNURBS", "A radius or diameter dimension of a circle or arc, pointing out to a point")},
        {"annot.ordinate", QT_TRANSLATE_NOOP("DNURBS", "The X or Y of a point measured from a base point, at the end of a leader")},
        {"annot.centermark", QT_TRANSLATE_NOOP("DNURBS", "A centre mark on a circle or arc")},
        {"annot.read", QT_TRANSLATE_NOOP("DNURBS", "The words of a text, dot, leader or dimension")},
        {"annot.settext", QT_TRANSLATE_NOOP("DNURBS", "A text, dot or leader with other words (and text height)")},
        {"annot.styles", QT_TRANSLATE_NOOP("DNURBS", "The model's annotation styles with their text height and font")},
        {"annot.style", QT_TRANSLATE_NOOP("DNURBS", "Reads an annotation style; the inputs given change it (or make it) when baked")},
        {"annot.override", QT_TRANSLATE_NOOP("DNURBS", "An annotation with another style, or its own text height, arrow size or decimals")},
        {"annot.font", QT_TRANSLATE_NOOP("DNURBS", "A font by family, bold and italic, for Annotation Style")},
        {"annot.fonts", QT_TRANSLATE_NOOP("DNURBS", "The font families installed on this computer, matching a name")},
        {"draft.linetypes", QT_TRANSLATE_NOOP("DNURBS", "The model's linetypes and their dashes and gaps")},
        {"draft.linetype", QT_TRANSLATE_NOOP("DNURBS", "Reads a linetype, or makes one from dashes (positive) and gaps (negative) when baked")},
        {"draft.hatchpatterns", QT_TRANSLATE_NOOP("DNURBS", "The hatch patterns of the model and the standard ones")},
        {"draft.hatchline", QT_TRANSLATE_NOOP("DNURBS", "One family of parallel lines of a hatch pattern: angle, base, offset, dashes")},
        {"draft.hatchpattern", QT_TRANSLATE_NOOP("DNURBS", "Reads a hatch pattern's lines, or makes a pattern from lines when baked")},
        {"draft.hatch", QT_TRANSLATE_NOOP("DNURBS", "Hatches inside closed planar curves (loops inside loops are holes)")},
        {"draft.pattern.import", QT_TRANSLATE_NOOP("DNURBS", "The hatch patterns in a .pat file")},
        {"draft.pattern.export", QT_TRANSLATE_NOOP("DNURBS", "Writes hatch patterns to a .pat file when Write is on")},
        {"draft.scale", QT_TRANSLATE_NOOP("DNURBS", "Reads the annotation, hatch and linetype scales; the inputs given change them when baked")},
    };
    for (const auto& [key, text] : d) addKindDescription(key, text);
    return true;
}();

[[maybe_unused]] const bool kAnnotationAdded = addKindSource([] { return annotationKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib

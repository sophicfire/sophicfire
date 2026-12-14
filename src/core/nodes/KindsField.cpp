// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Field nodes (docs/commands/vector_transform_nodes.md; batch 24 card K): vector fields made of point charges, line
// charges, constant forces and spins, merged and broken apart, evaluated at points, followed as field lines, and shown
// over a square section as coloured points, lines or a coloured mesh. A field travels along links as a value nobody
// draws or bakes (FieldObject). Registered with addKindSource, so no shared file lists them.
#include <algorithm>
#include <cmath>

#include "core/PolyMesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsVT.h"
#include "core/nodes/PanelShapes.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kFieldWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Field"), QT_TRANSLATE_NOOP("DNURBS", "Point Charge"), QT_TRANSLATE_NOOP("DNURBS", "Line Charge"),
    QT_TRANSLATE_NOOP("DNURBS", "Vector Force"), QT_TRANSLATE_NOOP("DNURBS", "Spin Force"), QT_TRANSLATE_NOOP("DNURBS", "Merge Fields"),
    QT_TRANSLATE_NOOP("DNURBS", "Break Field"), QT_TRANSLATE_NOOP("DNURBS", "Evaluate Field"), QT_TRANSLATE_NOOP("DNURBS", "Field Line"),
    QT_TRANSLATE_NOOP("DNURBS", "Scalar Display"), QT_TRANSLATE_NOOP("DNURBS", "Direction Display"), QT_TRANSLATE_NOOP("DNURBS", "Perpendicular Display"),
    QT_TRANSLATE_NOOP("DNURBS", "Tensor Display"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Charge"), QT_TRANSLATE_NOOP("DNURBS", "Decay"), QT_TRANSLATE_NOOP("DNURBS", "Bounds"),
    QT_TRANSLATE_NOOP("DNURBS", "Strength"), QT_TRANSLATE_NOOP("DNURBS", "Fields"), QT_TRANSLATE_NOOP("DNURBS", "Tensor"),
    QT_TRANSLATE_NOOP("DNURBS", "Steps"), QT_TRANSLATE_NOOP("DNURBS", "Step Length"), QT_TRANSLATE_NOOP("DNURBS", "Method"),
    QT_TRANSLATE_NOOP("DNURBS", "Both Ways"), QT_TRANSLATE_NOOP("DNURBS", "Section"), QT_TRANSLATE_NOOP("DNURBS", "Samples"),
    QT_TRANSLATE_NOOP("DNURBS", "Display"), QT_TRANSLATE_NOOP("DNURBS", "Positive Colour"), QT_TRANSLATE_NOOP("DNURBS", "Negative Colour"),
    QT_TRANSLATE_NOOP("DNURBS", "Curve"),
};

Value fieldValue(std::vector<FieldPart> parts) { return geometry(std::make_unique<FieldObject>(std::move(parts))); }

// The bounds input (optional): any geometry's box.
void setBounds(FieldPart& f, const Data& d)
{
    Corners c;
    if (d.empty() || !boxCorners(d[0], c)) return;
    f.bounded = true;
    for (const ON_3dPoint& p : c) f.bounds.Set(p, f.bounds.IsValid());
}

bool fieldIn(const Data& d, const FieldObject*& f, std::string& error)
{
    f = fieldOf(d);
    if (!f) return error = tr("Field takes a field (from Point Charge, Spin Force ...)."), false;
    return true;
}

// Sample points over the section: a square `size` wide on the plane, `n` by `n`.
bool samples(const Data& section, const Data& size, const Data& count, ON_Plane& pl, double& s, long long& n, std::string& error)
{
    pl = planeOf(section);
    s = number(size), n = integerOf(count);
    if (s <= 0) return error = tr("Size must be more than 0."), false;
    if (n < 2 || n > 500) return error = tr("Samples are 2 to 500 along each side."), false;
    return true;
}
ON_3dPoint sampleAt(const ON_Plane& pl, double s, long long n, long long i, long long j)
{
    return pl.PointAt(-s / 2 + s * double(i) / double(n - 1), -s / 2 + s * double(j) / double(n - 1));
}

// Blue for the weakest, through green and yellow, to red for the strongest.
ON_Color heat(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    if (t < 1.0 / 3) return blendColour(ON_Color(40, 60, 220), ON_Color(40, 190, 90), t * 3);
    if (t < 2.0 / 3) return blendColour(ON_Color(40, 190, 90), ON_Color(240, 210, 40), t * 3 - 1);
    return blendColour(ON_Color(240, 210, 40), ON_Color(220, 40, 40), t * 3 - 2);
}

Value colouredPoint(const ON_3dPoint& p, const ON_Color& c)
{
    auto g = std::make_unique<ON_Point>(p);
    psl::setDisplayColour(*g, c);
    return geometry(std::move(g));
}
Value colouredLine(const ON_3dPoint& a, const ON_3dPoint& b, const ON_Color& c)
{
    auto g = std::make_unique<ON_LineCurve>(a, b);
    psl::setDisplayColour(*g, c);
    return geometry(std::move(g));
}

// A coloured mesh over the section, its vertex colours from `colour(i, j)`.
Value colouredMesh(const ON_Plane& pl, double s, long long n, const std::function<ON_Color(long long, long long)>& colour)
{
    auto m = std::make_unique<ON_Mesh>(int((n - 1) * (n - 1)), int(n * n), false, false);
    for (long long i = 0; i < n; ++i)
        for (long long j = 0; j < n; ++j) {
            m->SetVertex(int(i * n + j), sampleAt(pl, s, n, i, j));
            m->m_C.Append(colour(i, j));
        }
    for (long long i = 0; i + 1 < n; ++i)
        for (long long j = 0; j + 1 < n; ++j)
            m->SetQuad(int(i * (n - 1) + j), int(i * n + j), int((i + 1) * n + j), int((i + 1) * n + j + 1), int(i * n + j + 1));
    m->ComputeFaceNormals();
    setAngleWeightedNormals(*m);  // card 39S
    return geometry(std::move(m));
}

}  // namespace

std::vector<NodeKind> fieldKinds()
{
    std::vector<NodeKind> ks;
    const char* F = "Field";
    {
        NodeKind k = kind("field.point", "Point Charge", F);
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), in("Charge", Type::Number, num(1)), in("Decay", Type::Number, num(2)),
                    maybe(in("Bounds", Type::Any))};
        k.outputs = {out("Field", Type::Geometry)};
        k.run = [](RunArgs& a, std::string&) {
            FieldPart f;
            f.kind = FieldPart::PointCharge;
            f.a = pointOf(a.in[0]), f.charge = number(a.in[1]), f.decay = number(a.in[2]);
            setBounds(f, a.in[3]);
            a.out[0].push_back(fieldValue({f}));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.line", "Line Charge", F);
        k.inputs = {in("Line", Type::Geometry), in("Charge", Type::Number, num(1)), in("Decay", Type::Number, num(1)), maybe(in("Bounds", Type::Any))};
        k.outputs = {out("Field", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!c) return error = tr("Line takes a line or curve."), false;
            FieldPart f;
            f.kind = FieldPart::LineCharge;
            f.a = c->PointAtStart(), f.b = c->PointAtEnd(), f.charge = number(a.in[1]), f.decay = number(a.in[2]);
            setBounds(f, a.in[3]);
            a.out[0].push_back(fieldValue({f}));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.force", "Vector Force", F);
        k.inputs = {in("Line", Type::Geometry), maybe(in("Bounds", Type::Any))};
        k.outputs = {out("Field", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!c) return error = tr("Line takes a line or curve."), false;
            FieldPart f;
            f.kind = FieldPart::Force;
            f.a = c->PointAtStart(), f.b = c->PointAtEnd();
            setBounds(f, a.in[1]);
            a.out[0].push_back(fieldValue({f}));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.spin", "Spin Force", F);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Strength", Type::Number, num(1)), in("Radius", Type::Number, num(1)),
                    in("Decay", Type::Number, num(1)), maybe(in("Bounds", Type::Any))};
        k.outputs = {out("Field", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            FieldPart f;
            f.kind = FieldPart::Spin;
            f.plane = planeOf(a.in[0]), f.charge = number(a.in[1]), f.radius = number(a.in[2]), f.decay = number(a.in[3]);
            if (f.radius <= 0) return error = tr("Radius must be more than 0."), false;
            f.a = f.plane.origin, f.b = f.plane.origin + f.plane.zaxis;
            setBounds(f, a.in[4]);
            a.out[0].push_back(fieldValue({f}));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.merge", "Merge Fields", F);
        k.inputs = {whole("Fields", Type::Geometry)};
        k.outputs = {out("Field", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<FieldPart> all;
            for (const Value& v : a.in[0]) {
                const FieldObject* f = fieldOf({v});
                if (!f) return error = tr("Fields takes fields (from Point Charge, Spin Force ...)."), false;
                all.insert(all.end(), f->parts.begin(), f->parts.end());
            }
            if (all.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            a.out[0].push_back(fieldValue(std::move(all)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.break", "Break Field", F);
        k.inputs = {in("Field", Type::Geometry)};
        k.outputs = {out("Fields", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const FieldObject* f;
            if (!fieldIn(a.in[0], f, error)) return false;
            for (const FieldPart& p : f->parts) a.out[0].push_back(fieldValue({p}));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.eval", "Evaluate Field", F);
        k.inputs = {in("Field", Type::Geometry), in("Point", Type::Point, point(1, 0, 0))};
        k.outputs = {out("Tensor", Type::Vector), out("Strength", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const FieldObject* f;
            if (!fieldIn(a.in[0], f, error)) return false;
            const ON_3dVector v = f->at(pointOf(a.in[1]));
            a.out[0].push_back(Value::vector(v));
            a.out[1].push_back(Value::number(v.Length()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("field.streamline", "Field Line", F);
        k.inputs = {in("Field", Type::Geometry), in("Point", Type::Point, point(1, 0, 0)), in("Steps", Type::Integer, integer(200)),
                    in("Step Length", Type::Number, num(0.1)), in("Method", Type::Integer, integer(2)), in("Both Ways", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const FieldObject* f;
            if (!fieldIn(a.in[0], f, error)) return false;
            const long long steps = integerOf(a.in[2]), method = integerOf(a.in[4]);
            const double h = number(a.in[3]);
            if (steps < 1 || steps > 100000) return error = tr("Steps are 1 to 100000."), false;
            if (h <= 0) return error = tr("Step Length must be more than 0."), false;
            if (method < 0 || method > 2) return error = tr("Method: 0 Euler, 1 midpoint, 2 Runge-Kutta (fourth order)."), false;
            // Steps of a fixed length along the field's direction (so a strong field does not leap ahead).
            auto dir = [&](const ON_3dPoint& p, double sign, ON_3dVector& d) {
                d = f->at(p) * sign;
                return d.Unitize();
            };
            auto trace = [&](double sign) {
                std::vector<ON_3dPoint> pts{pointOf(a.in[1])};
                for (long long i = 0; i < steps; ++i) {
                    const ON_3dPoint p = pts.back();
                    ON_3dVector k1, k2, k3, k4, d;
                    if (!dir(p, sign, k1)) break;
                    if (method == 0) d = k1;
                    else if (method == 1) {
                        if (!dir(p + k1 * (h / 2), sign, k2)) break;
                        d = k2;
                    } else {
                        if (!dir(p + k1 * (h / 2), sign, k2) || !dir(p + k2 * (h / 2), sign, k3) || !dir(p + k3 * h, sign, k4)) break;
                        d = k1 + 2 * k2 + 2 * k3 + k4;
                        if (!d.Unitize()) break;
                    }
                    pts.push_back(p + d * h);
                }
                return pts;
            };
            std::vector<ON_3dPoint> pts = trace(1);
            if (yes(a.in[5])) {
                std::vector<ON_3dPoint> back = trace(-1);
                std::reverse(back.begin(), back.end());
                back.pop_back();
                back.insert(back.end(), pts.begin(), pts.end());
                pts = std::move(back);
            }
            if (pts.size() < 2) return error = tr("The field is zero at the point: no line."), false;
            ON_Polyline pl;
            for (const ON_3dPoint& p : pts) pl.Append(p);
            a.out[0].push_back(geometry(std::make_unique<ON_PolylineCurve>(pl)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    auto display = [&](const char* key, const char* name, std::vector<Port> more, std::vector<Port> outs,
                       std::function<bool(RunArgs&, const FieldObject&, const ON_Plane&, double, long long, std::string&)> f) {
        NodeKind k = kind(key, name, F);
        k.inputs = {in("Field", Type::Geometry), in("Section", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Number, num(10)),
                    in("Samples", Type::Integer, integer(21))};
        for (Port& p : more) k.inputs.push_back(std::move(p));
        k.outputs = std::move(outs);
        k.run = [f](RunArgs& a, std::string& error) {
            const FieldObject* fo;
            ON_Plane pl;
            double s;
            long long n;
            if (!fieldIn(a.in[0], fo, error) || !samples(a.in[1], a.in[2], a.in[3], pl, s, n, error)) return false;
            return f(a, *fo, pl, s, n, error);
        };
        ks.push_back(std::move(k));
    };
    display("field.scalar", "Scalar Display", {}, {out("Display", Type::Geometry), out("Points", Type::Geometry)},
            [](RunArgs& a, const FieldObject& f, const ON_Plane& pl, double s, long long n, std::string&) {
                std::vector<double> v(size_t(n * n));
                double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
                for (long long i = 0; i < n; ++i)
                    for (long long j = 0; j < n; ++j) {
                        const double x = f.at(sampleAt(pl, s, n, i, j)).Length();
                        v[size_t(i * n + j)] = x, lo = std::min(lo, x), hi = std::max(hi, x);
                    }
                // Strength on a logarithmic scale, so the strong places near a charge do not wash out the rest.
                auto t = [&](long long i, long long j) {
                    const double x = v[size_t(i * n + j)];
                    return hi > lo ? std::log1p(x - lo) / std::log1p(hi - lo) : 0.0;
                };
                a.out[0].push_back(colouredMesh(pl, s, n, [&](long long i, long long j) { return heat(t(i, j)); }));
                for (long long i = 0; i < n; ++i)
                    for (long long j = 0; j < n; ++j) a.out[1].push_back(colouredPoint(sampleAt(pl, s, n, i, j), heat(t(i, j))));
                return true;
            });
    display("field.direction", "Direction Display", {}, {out("Display", Type::Geometry)},
            [](RunArgs& a, const FieldObject& f, const ON_Plane& pl, double s, long long n, std::string&) {
                const double len = 0.8 * s / double(n - 1);
                std::vector<ON_3dVector> v(size_t(n * n));
                double hi = 0;
                for (long long i = 0; i < n; ++i)
                    for (long long j = 0; j < n; ++j) hi = std::max(hi, (v[size_t(i * n + j)] = f.at(sampleAt(pl, s, n, i, j))).Length());
                for (long long i = 0; i < n; ++i)
                    for (long long j = 0; j < n; ++j) {
                        ON_3dVector d = v[size_t(i * n + j)];
                        const double m = d.Length();
                        if (!d.Unitize()) continue;
                        const ON_3dPoint p = sampleAt(pl, s, n, i, j);
                        a.out[0].push_back(colouredLine(p - d * (len / 2), p + d * (len / 2), heat(hi > 0 ? std::log1p(m) / std::log1p(hi) : 0)));
                    }
                return true;
            });
    display("field.perp", "Perpendicular Display", {in("Positive Colour", Type::Text, text("#e04030")), in("Negative Colour", Type::Text, text("#3050e0"))},
            {out("Display", Type::Geometry), out("Points", Type::Geometry)},
            [](RunArgs& a, const FieldObject& f, const ON_Plane& pl, double s, long long n, std::string& error) {
                ON_Color pos, neg;
                if (!readColour(words(a.in[4]), pos) || !readColour(words(a.in[5]), neg)) return error = tr("Colours are #rrggbb or r,g,b (0 to 255)."), false;
                // How square the field stands to the section: +1 along its normal, -1 against it, 0 lying in it.
                auto share = [&](long long i, long long j) {
                    ON_3dVector d = f.at(sampleAt(pl, s, n, i, j));
                    return d.Unitize() ? d * pl.zaxis : 0.0;
                };
                auto col = [&](long long i, long long j) {
                    const double t = share(i, j);
                    return t >= 0 ? blendColour(ON_Color(255, 255, 255), pos, t) : blendColour(ON_Color(255, 255, 255), neg, -t);
                };
                a.out[0].push_back(colouredMesh(pl, s, n, col));
                for (long long i = 0; i < n; ++i)
                    for (long long j = 0; j < n; ++j) a.out[1].push_back(colouredPoint(sampleAt(pl, s, n, i, j), col(i, j)));
                return true;
            });
    display("field.tensor", "Tensor Display", {in("Scale", Type::Number, num(1))}, {out("Display", Type::Geometry)},
            [](RunArgs& a, const FieldObject& f, const ON_Plane& pl, double s, long long n, std::string&) {
                const double scale = number(a.in[4]), most = s / double(n - 1);
                for (long long i = 0; i < n; ++i)
                    for (long long j = 0; j < n; ++j) {
                        const ON_3dPoint p = sampleAt(pl, s, n, i, j);
                        ON_3dVector d = f.at(p) * scale;
                        // Kept within a cell, so strong places do not cover the rest.
                        if (d.Length() > most) d = d * (most / d.Length());
                        if (d.Length() < 1e-12) continue;
                        a.out[0].push_back(colouredLine(p, p + d, ON_Color(90, 60, 200)));
                    }
                return true;
            });
    return ks;
}

namespace {
[[maybe_unused]] const bool kFieldsAdded = addKindSource([] {
    addKindDescription("field.point", QT_TRANSLATE_NOOP("DNURBS", "A field pushing away from a point (pulling when the charge is below 0), weaker with distance"));
    addKindDescription("field.line", QT_TRANSLATE_NOOP("DNURBS", "A field pushing away from a line segment, weaker with distance"));
    addKindDescription("field.force", QT_TRANSLATE_NOOP("DNURBS", "A field the same everywhere: the line's direction and length"));
    addKindDescription("field.spin", QT_TRANSLATE_NOOP("DNURBS", "A field turning round a plane's normal, strongest at the radius"));
    addKindDescription("field.merge", QT_TRANSLATE_NOOP("DNURBS", "Several fields added together into one"));
    addKindDescription("field.break", QT_TRANSLATE_NOOP("DNURBS", "A field split into the sources it was made of"));
    addKindDescription("field.eval", QT_TRANSLATE_NOOP("DNURBS", "A field's vector and strength at a point"));
    addKindDescription("field.streamline", QT_TRANSLATE_NOOP("DNURBS", "The line through a point that follows a field's direction"));
    addKindDescription("field.scalar", QT_TRANSLATE_NOOP("DNURBS", "A field's strength over a square section, as colours"));
    addKindDescription("field.direction", QT_TRANSLATE_NOOP("DNURBS", "A field's direction over a square section, as short coloured lines"));
    addKindDescription("field.perp", QT_TRANSLATE_NOOP("DNURBS", "How square a field stands to a section, as two colours"));
    addKindDescription("field.tensor", QT_TRANSLATE_NOOP("DNURBS", "A field's vectors over a square section, as lines"));
    return fieldKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib

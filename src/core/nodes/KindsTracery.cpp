// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47F (docs/commands/tracery.md section 17): tracery as nodes, the same work as the Tracery* commands and
// dn.tracery (the same words for the same things: count, size, bar, layers, cusps, hub, levels; mode, frame; method,
// height, steps, section, profile; use, metal). Each construction node gives its curves as exact arcs and lines and its
// construction as step text (Steps), which TraceryGraph and dn.tracery.set read. The bar, cut, map, solid and check nodes
// take centre lines (arcs and lines lying in a plane, from any node) and do what 47C-47E do with a design's.
#include <algorithm>
#include <cmath>
#include <sstream>

#include "core/Deform.h"
#include "core/Document.h"
#include "core/Tr.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDrag.h"
#include "core/TraceryField.h"
#include "core/TraceryMotifs.h"
#include "core/TracerySolid.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace tc = dn::tracery;
constexpr double kPi = 3.14159265358979323846;

std::string fmt(double v)
{
    std::ostringstream o;
    o.precision(12);
    o << v;
    return o.str();
}

ON_Plane planeIn(const Data& d)
{
    ON_Plane p = planeOf(d);
    return p.IsValid() ? p : ON_xy_plane;
}

tc::Graph planeGraph(const ON_Plane& p)
{
    tc::Graph g;
    g.plane = p;
    return g;
}

Value curveValue(const ON_Plane& p, const tc::ProductCurve& c) { return geometry(std::make_unique<ON_NurbsCurve>(tc::toNurbs(planeGraph(p), c))); }

// A graph from step text, worked out on a plane; error when it does not read or a step fails.
std::optional<tc::Graph> graphOf(const std::string& text, const ON_Plane& plane, tc::Evaluation& e, std::string& error)
{
    std::string why;
    auto g = tc::fromText(text, "Node", &why);
    if (!g) {
        error = why;
        return std::nullopt;
    }
    g->plane = plane;
    e = tc::evaluate(*g);
    if (!e.ok()) {
        const tc::ItemResult* r = e.item(e.firstFailure);
        error = "step " + e.firstFailure + " failed" + (r && !r->why.empty() ? ": " + r->why : std::string());
        return std::nullopt;
    }
    return g;
}

// A motif's graph on a plane: its centre lines, its construction products, its bars and its steps.
bool motifOut(RunArgs& a, const tc::MotifSpec& s, const ON_Plane& plane, std::string& error, size_t curves, size_t constr, size_t bars, size_t steps)
{
    std::string why;
    auto g = tc::motifGraph(s, "Node", &why);
    if (!g) return error = why, false;
    g->plane = plane;
    const tc::Evaluation e = tc::evaluate(*g);
    if (!e.ok()) return error = "step " + e.firstFailure + " failed", false;
    for (const tc::ProductCurve& c : tc::skeletonOf(e)) a.out[curves].push_back(curveValue(plane, c));
    if (constr != size_t(-1))
        for (const tc::ProductResult& p : e.products)
            if (tc::isConstruction(p.name))
                for (const tc::ProductCurve& c : p.curves) a.out[constr].push_back(curveValue(plane, c));
    if (bars != size_t(-1)) {
        std::string w;
        if (auto b = tc::makeBars(*g, e, tolerance(a.ctx), w)) a.out[bars].push_back(geometry(std::move(b)));
        else if (!w.empty()) a.warnings.push_back(w);
    }
    a.out[steps].push_back(Value::text(tc::toText(*g)));
    return true;
}

// Centre lines given as curves, in a plane's coordinates (arcs and lines exact; others followed by short lines, said).
std::vector<tc::ProductCurve> piecesOf(RunArgs& a, size_t input, const ON_Plane& plane, std::string& error)
{
    std::vector<tc::ProductCurve> out;
    int approx = 0;
    double off = 0, size = 0;
    for (const Value& v : a.in[input]) {
        const ON_Geometry* g = geometryOf(v);
        const ON_Curve* c = ON_Curve::Cast(g);
        if (!c) continue;
        int k = 0;
        double o = 0;
        for (tc::ProductCurve& p : tc::curvePieces(*c, plane, tolerance(a.ctx), &k, &o)) out.push_back(p);
        approx += k;
        off = std::max(off, o);
        ON_BoundingBox b = c->BoundingBox();
        size = std::max(size, b.Diagonal().Length());
    }
    if (out.empty()) error = tr("Give the centre lines as curves (arcs, circles and lines in the plane).");
    else if (off > std::max(10 * tolerance(a.ctx), 1e-6 * size)) {
        error = tr("The centre lines do not lie in the plane (give the Plane they are drawn in).");
        out.clear();
    } else if (approx > 0)
        a.warnings.push_back(std::to_string(approx) + " pieces were not arcs or lines and are followed by short lines");
    return out;
}

tc::SolidSource sourceOf(const std::vector<tc::ProductCurve>& sk, const ON_Plane& plane, double width, int layers)
{
    tc::SolidSource s;
    s.kind = "design";
    s.name = "node";
    s.plane = plane;
    s.skeleton = sk;
    s.halfWidths.assign(sk.size(), width / 2);
    s.layers = std::max(1, layers);
    return s;
}

std::vector<NodeKind> traceryKinds()
{
    std::vector<NodeKind> ks;
    const char* cat = "Tracery";
    auto listOut = [](const char* name, Type t) {
        Port p = out(name, t);
        p.list = true;
        return p;
    };
    // ---- Circle Divide: a circle divided into n equal parts from a starting angle
    {
        NodeKind k = kind("tracery.circleDivide", "Circle Divide", cat);
        k.inputs = {in("Plane", Type::Plane, plane(ON_xy_plane)), in("Radius", Type::Number, num(100)), in("Count", Type::Integer, integer(6)),
                    in("Angle", Type::Number, num(90))};
        k.outputs = {out("Circle", Type::Geometry), listOut("Points", Type::Point), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[0]);
            const long long n = integerOf(a.in[2]);
            if (n < 2 || n > 360) return error = tr("Count is 2 to 360."), false;
            if (!(number(a.in[1]) > 0)) return error = tr("Radius must be above 0."), false;
            const std::string text = "R = number " + fmt(number(a.in[1])) + "  # the circle's radius\nn = number " + std::to_string(n) +
                                     "  # equal parts\na = number " + fmt(number(a.in[3])) +
                                     "  # the first point's angle\nO = point 0 0\nOuter = circle O R\nP = polar O R a  # the first division\nPs = array P O n  # "
                                     "the rest, every 360/n\nouter: circle Outer\n";
            tc::Evaluation e;
            auto g = graphOf(text, pl, e, error);
            if (!g) return false;
            for (const tc::ProductCurve& c : e.products[0].curves) a.out[0].push_back(curveValue(pl, c));
            for (const tc::Value& v : e.item("Ps")->entries) a.out[1].push_back(Value::point(pl.PointAt(v.p.x, v.p.y)));
            a.out[2].push_back(Value::text(tc::toText(*g)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A circle divided into Count equal parts, the first point at Angle degrees: the circle, the points of division and the construction as step text (TraceryGraph reads it)"));
        ks.push_back(std::move(k));
    }
    // ---- Foil Ring: n foils in a circle, round (touching) or cusped (one opening)
    {
        NodeKind k = kind("tracery.foilRing", "Foil Ring", cat);
        k.inputs = {in("Plane", Type::Plane, plane(ON_xy_plane)), in("Size", Type::Number, num(100)), in("Count", Type::Integer, integer(4)),
                    in("Bar", Type::Number, num(6)), in("Cusps", Type::Boolean, boolean(false)), in("Layers", Type::Integer, integer(1))};
        k.outputs = {listOut("Curves", Type::Geometry), listOut("Construction", Type::Geometry), out("Bars", Type::Geometry), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            tc::MotifSpec s;
            s.motif = "foils";
            s.size = number(a.in[1]), s.count = int(integerOf(a.in[2])), s.bar = number(a.in[3]), s.cusps = yes(a.in[4]), s.layers = int(integerOf(a.in[5]));
            return motifOut(a, s, planeIn(a.in[0]), error, 0, 1, 2, 3);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A ring of Count foils in a circle of radius Size, each touching its neighbours and the circle, r = R·sin(π/n)/(1+sin(π/n)); Cusps: one foiled opening whose lobes meet in sharp cusps. Gives the centre lines, the construction, the trimmed bars and the steps"));
        ks.push_back(std::move(k));
    }
    // ---- Tangent Circle: a circle tangent to three circles, lines or points (or two and a radius), chosen by rules
    {
        NodeKind k = kind("tracery.tangentCircle", "Tangent Circle", cat);
        k.inputs = {in("Plane", Type::Plane, plane(ON_xy_plane)), in("A", Type::Geometry), in("B", Type::Geometry), maybe(in("C", Type::Geometry)),
                    in("Radius", Type::Number, num(0)), in("Rules", Type::Text, text("")), maybe(in("Near", Type::Point))};
        k.outputs = {out("Circle", Type::Geometry), out("Centre", Type::Point), out("Radius", Type::Number), out("Solutions", Type::Integer),
                     out("Choice", Type::Text), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[0]);
            std::ostringstream t;
            std::vector<std::string> names;
            const char* nm[3] = {"A", "B", "C"};
            for (int i = 0; i < 3; ++i) {
                if (a.in[size_t(i + 1)].empty()) continue;
                const ON_Geometry* g = geometryOf(a.in[size_t(i + 1)]);
                if (!g) continue;
                const std::string n = nm[i];
                if (const auto* p = ON_Point::Cast(g)) {
                    double s = 0, u = 0;
                    pl.ClosestPointTo(p->point, &s, &u);
                    t << n << " = point " << fmt(s) << " " << fmt(u) << "\n";
                } else if (const auto* c = ON_Curve::Cast(g)) {
                    const auto pieces = tc::curvePieces(*c, pl, tolerance(a.ctx));
                    if (pieces.size() != 1) return error = n + ": " + tr("give one circle, arc, line or point."), false;
                    const tc::ProductCurve& q = pieces[0];
                    if (q.isArc)
                        t << n << "c = point " << fmt(q.c.x) << " " << fmt(q.c.y) << "\n" << n << " = circle " << n << "c " << fmt(q.r) << "\n";
                    else
                        t << n << "p = point " << fmt(q.p0.x) << " " << fmt(q.p0.y) << "\n"
                          << n << "q = point " << fmt(q.p1.x) << " " << fmt(q.p1.y) << "\n"
                          << n << " = line " << n << "p " << n << "q\n";
                } else
                    return error = n + ": " + tr("give one circle, arc, line or point."), false;
                names.push_back(n);
            }
            const double r = number(a.in[4]);
            if (!(names.size() == 3 || (names.size() == 2 && r > 0)))
                return error = tr("Give A, B and C, or A and B with a Radius above 0."), false;
            std::string rules = words(a.in[5]);
            if (!a.in[6].empty() && a.in[6][0].asPoint()) {
                double s = 0, u = 0;
                pl.ClosestPointTo(*a.in[6][0].asPoint(), &s, &u);
                t << "N = point " << fmt(s) << " " << fmt(u) << "\n";
                rules += " near:N";
            }
            t << "T = tangent " << names[0] << " " << names[1] << " " << (names.size() == 3 ? names[2] : fmt(r)) << " " << rules << "\n";
            t << "t: circle T\n";
            tc::Evaluation e;
            auto g = graphOf(t.str(), pl, e, error);
            if (!g) return false;
            const tc::ItemResult* tr0 = e.item("T");
            if (tr0->ambiguous) a.warnings.push_back("the rules leave more than one circle: give more (in:A, out:B, near:N, small, large ...)");
            a.out[0].push_back(curveValue(pl, e.products[0].curves[0]));
            a.out[1].push_back(Value::point(pl.PointAt(tr0->value.p.x, tr0->value.p.y)));
            a.out[2].push_back(Value::number(tr0->value.r));
            a.out[3].push_back(Value::integer(tr0->solutions));
            a.out[4].push_back(Value::text(tr0->choice));
            a.out[5].push_back(Value::text(tc::toText(*g)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The circle tangent to three circles, lines or points (Apollonius), or to two with a given Radius; Rules choose among the solutions as the step graph does (in:A inside A, out:B outside B, around:C, left:L, near:X, small, large), Near adds near the point; Solutions says how many there were"));
        ks.push_back(std::move(k));
    }
    // ---- Arc Chain: tangent arcs through points, each leaving along the last one's arrival (G1)
    {
        NodeKind k = kind("tracery.arcChain", "Arc Chain", cat);
        k.inputs = {in("Plane", Type::Plane, plane(ON_xy_plane)), in("Start", Type::Point, point(0, 0, 0)), in("Angle", Type::Number, num(90)),
                    whole("Ends", Type::Point)};
        k.outputs = {listOut("Arcs", Type::Geometry), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[0]);
            auto at = [&](const ON_3dPoint& p) {
                double s = 0, u = 0;
                pl.ClosestPointTo(p, &s, &u);
                return tc::Vec2{s, u};
            };
            std::vector<tc::Vec2> ends;
            for (const Value& v : a.in[3])
                if (const ON_3dPoint* p = v.asPoint()) ends.push_back(at(*p));
            if (ends.empty()) return error = tr("Give the points the chain passes through (Ends)."), false;
            tc::Graph g;
            g.name = "Node";
            g.plane = pl;
            std::string why;
            if (!tc::addChain(g, "c", at(pointOf(a.in[1])), number(a.in[2]), ends, &why)) return error = why, false;
            const tc::Evaluation e = tc::evaluate(g);
            if (!e.ok()) return error = "step " + e.firstFailure + " failed", false;
            for (const tc::ProductResult& p : e.products)
                for (const tc::ProductCurve& c : p.curves) a.out[0].push_back(curveValue(pl, c));
            a.out[1].push_back(Value::text(tc::toText(g)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A chain of circular arcs from Start, leaving at Angle degrees, through each of Ends in turn; every arc leaves along the direction the one before arrives in, so the chain stays tangent (G1)"));
        ks.push_back(std::move(k));
    }
    // ---- Mouchette: fish bladders, a counter-rotating pair (2) or a rotating ring round a hub
    {
        NodeKind k = kind("tracery.mouchette", "Mouchette", cat);
        k.inputs = {in("Plane", Type::Plane, plane(ON_xy_plane)), in("Size", Type::Number, num(100)), in("Count", Type::Integer, integer(3)),
                    in("Hub", Type::Number, num(0.25)), in("Bar", Type::Number, num(6))};
        k.outputs = {listOut("Curves", Type::Geometry), listOut("Construction", Type::Geometry), out("Bars", Type::Geometry), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            tc::MotifSpec s;
            s.motif = "mouchettes";
            s.size = number(a.in[1]), s.count = int(integerOf(a.in[2])), s.hub = number(a.in[3]), s.bar = number(a.in[4]);
            return motifOut(a, s, planeIn(a.in[0]), error, 0, 1, 2, 3);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Mouchettes (fish bladders) in a circle of radius Size: Count 2 a counter-rotating pair, 3 or more a ring turning round a hub (Hub its radius as a part of the circle's; 0 none)"));
        ks.push_back(std::move(k));
    }
    // ---- Bar Offset: bars of a width round centre lines, trimmed where they meet (mitres, cusps)
    {
        NodeKind k = kind("tracery.barOffset", "Bar Offset", cat);
        k.inputs = {whole("Curves", Type::Geometry), in("Plane", Type::Plane, plane(ON_xy_plane)), in("Bar", Type::Number, num(6)),
                    in("Layers", Type::Integer, integer(1)), in("Depth", Type::Number, num(0))};
        k.outputs = {out("Bars", Type::Geometry), listOut("Outer", Type::Geometry), listOut("Openings", Type::Geometry), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[1]);
            const auto sk = piecesOf(a, 0, pl, error);
            if (sk.empty()) return false;
            const double w = number(a.in[2]);
            const int layers = int(std::clamp<long long>(integerOf(a.in[3]), 1, 6));
            if (!(w > 0)) return error = tr("Bar must be above 0."), false;
            const tc::BarRegions r = tc::trimBars(sk, w, layers);
            if (!r.ok()) return error = r.why.empty() ? std::string("no bars") : r.why, false;
            const tc::Graph g = planeGraph(pl);
            std::string why;
            if (auto b = tc::barsBrep(g, r, std::max(0.0, number(a.in[4])), tolerance(a.ctx), why)) a.out[0].push_back(geometry(std::move(b)));
            else return error = why, false;
            for (const tc::BarLoop& l : r.outer)
                if (auto c = tc::loopCurve(g, l)) a.out[1].push_back(geometry(std::move(c)));
            if (!r.openings.empty())
                for (const tc::BarLoop& l : r.openings[0])
                    if (auto c = tc::loopCurve(g, l)) a.out[2].push_back(geometry(std::move(c)));
            a.out[3].push_back(Value::integer(r.openings.empty() ? 0 : (long long)r.openings[0].size()));
            if (r.vanished) a.warnings.push_back(std::to_string(r.vanished) + " openings were too small for the bar");
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Bars Bar wide round centre lines (arcs and lines in the plane), trimmed where they meet: the openings' edges moved in by half the bar and joined in mitres, so foils meet in sharp cusps; Layers steps the moulding, Depth extrudes it; the outer edges and openings as curves too"));
        ks.push_back(std::move(k));
    }
    // ---- Cusp: a cusped foil ring put into a circle (the opening's lobes meeting in cusps)
    {
        NodeKind k = kind("tracery.cusp", "Cusp", cat);
        k.inputs = {in("Circle", Type::Geometry), in("Count", Type::Integer, integer(4)), in("Bar", Type::Number, num(6))};
        k.outputs = {listOut("Curves", Type::Geometry), listOut("Points", Type::Point), out("Bars", Type::Geometry), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            ON_Circle circle;
            ON_Arc arc;
            if (!c || !c->IsArc(nullptr, &arc, tolerance(a.ctx)) || !c->IsClosed()) return error = tr("Circle: give a circle (the opening to cusp)."), false;
            circle = ON_Circle(arc.plane, arc.Radius());
            const ON_Plane pl(circle.Center(), circle.plane.xaxis, circle.plane.yaxis);
            tc::MotifSpec s;
            s.motif = "foils";
            s.cusps = true;
            s.size = circle.Radius(), s.count = int(integerOf(a.in[1])), s.bar = number(a.in[2]);
            if (!motifOut(a, s, pl, error, 0, size_t(-1), 2, 3)) return false;
            // the cusps' points: where neighbouring eyes touch
            auto g = tc::motifGraph(s, "Node");
            const tc::Evaluation e = tc::evaluate(*g);
            if (const tc::ItemResult* E = e.item("E"); E && E->value.kind == tc::Value::Kind::Circle) {
                const double t = 2 * kPi / s.count;
                const tc::Vec2 q{E->value.p.x * std::cos(t) - E->value.p.y * std::sin(t), E->value.p.x * std::sin(t) + E->value.p.y * std::cos(t)};
                const tc::Vec2 m{(E->value.p.x + q.x) / 2, (E->value.p.y + q.y) / 2};
                for (int k2 = 0; k2 < s.count; ++k2) {
                    const double b = k2 * t;
                    a.out[1].push_back(Value::point(pl.PointAt(m.x * std::cos(b) - m.y * std::sin(b), m.x * std::sin(b) + m.y * std::cos(b))));
                }
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Cusps in a circular opening: Count lobes whose eyes touch, their centre lines meeting the circle's bar in sharp cusps (a cusped foil ring); the centre lines, the cusps' points, the bars and the steps"));
        ks.push_back(std::move(k));
    }
    // ---- Subdivide: the gaps between foils filled with tangent circles, level after level
    {
        NodeKind k = kind("tracery.subdivide", "Subdivide", cat);
        k.inputs = {in("Plane", Type::Plane, plane(ON_xy_plane)), in("Size", Type::Number, num(100)), in("Count", Type::Integer, integer(3)),
                    in("Levels", Type::Integer, integer(2)), in("Bar", Type::Number, num(4))};
        k.outputs = {listOut("Curves", Type::Geometry), listOut("Construction", Type::Geometry), out("Bars", Type::Geometry), out("Steps", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            tc::MotifSpec s;
            s.motif = "fill";
            s.size = number(a.in[1]), s.count = int(integerOf(a.in[2])), s.levels = int(integerOf(a.in[3])), s.bar = number(a.in[4]);
            return motifOut(a, s, planeIn(a.in[0]), error, 0, 1, 2, 3);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Count foils in a circle, then every gap filled with the circle tangent to its three sides, and each new gap again, Levels deep (circles too small to keep an eye inside their bar are left out)"));
        ks.push_back(std::move(k));
    }
    // ---- Tracery Cut: centre lines cut by a closed curve (Cut, Frame, Whole, Fade)
    {
        NodeKind k = kind("tracery.cut", "Tracery Cut", cat);
        k.inputs = {whole("Curves", Type::Geometry), in("Plane", Type::Plane, plane(ON_xy_plane)), in("Boundary", Type::Geometry), in("Mode", Type::Text, text("frame")),
                    in("Bar", Type::Number, num(6)), in("Frame", Type::Number, num(0)), in("Fade", Type::Number, num(0))};
        k.outputs = {out("Bars", Type::Geometry), listOut("Skeleton", Type::Geometry), out("Pieces", Type::Integer), out("Openings", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[1]);
            auto sk = piecesOf(a, 0, pl, error);
            if (sk.empty()) return false;
            const ON_Curve* bc = curveOf(a.in[2]);
            if (!bc) return error = tr("Boundary: give a closed curve in the plane."), false;
            std::string why;
            auto b = tc::boundaryFromCurve(*bc, pl, tolerance(a.ctx), why);
            if (!b) return error = why, false;
            tc::CutSpec cs;
            cs.mode = words(a.in[3]);
            if (std::find(tc::cutModeNames().begin(), tc::cutModeNames().end(), cs.mode) == tc::cutModeNames().end() || cs.mode == "none")
                return error = tr("Mode is cut, frame, whole or fade."), false;
            cs.frame = number(a.in[5]);
            cs.fadeDistance = number(a.in[6]);
            const double w = number(a.in[4]);
            if (!(w > 0)) return error = tr("Bar must be above 0."), false;
            tc::Field f;
            f.raw = sk;
            for (size_t i = 0; i < sk.size(); ++i) f.rawUnit.push_back(int(i));
            f.curves = tc::mergeCurves(sk);
            f.copies = {tc::Affine2{}};
            f.units = int(sk.size());
            f.cell = tc::boxOf(sk);
            const tc::CutResult r = tc::cutField(f, &*b, cs, w, 1);
            if (!r.ok()) return error = r.why.empty() ? std::string("nothing left inside the boundary") : r.why, false;
            const tc::Graph g = planeGraph(pl);
            std::vector<std::unique_ptr<ON_Curve>> keep;
            std::vector<const ON_Curve*> outer;
            std::vector<std::vector<const ON_Curve*>> openings(1);
            for (const tc::BarLoop& l : r.outerLoops())
                if (auto c = tc::loopCurve(g, l)) outer.push_back(c.get()), keep.push_back(std::move(c));
            const auto ol = r.openingLoops();
            if (!ol.empty())
                for (const tc::BarLoop& l : ol[0])
                    if (auto c = tc::loopCurve(g, l)) openings[0].push_back(c.get()), keep.push_back(std::move(c));
            if (auto brep = tc::barsBrepFromCurves(pl, outer, openings, 0, tolerance(a.ctx), why)) a.out[0].push_back(geometry(std::move(brep)));
            else return error = why, false;
            for (const tc::ProductCurve& c : r.skeleton) a.out[1].push_back(curveValue(pl, c));
            a.out[2].push_back(Value::integer(r.pieces()));
            a.out[3].push_back(Value::integer(ol.empty() ? 0 : (long long)ol[0].size()));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Centre lines cut by a closed Boundary and made into bars: cut (cut off where it passes), frame (a bar along it, every cut line running into it: one piece), whole (only the curves wholly inside), fade (the bars narrowing to nothing towards it over Fade)"));
        ks.push_back(std::move(k));
    }
    // ---- Tracery Map: flat tracery bent onto a surface by its parameters
    {
        NodeKind k = kind("tracery.map", "Tracery Map", cat);
        k.inputs = {whole("Geometry", Type::Geometry), in("Plane", Type::Plane, plane(ON_xy_plane)), in("Surface", Type::Geometry), in("Mode", Type::Text, text("fit")),
                    in("Swap", Type::Boolean, boolean(false)), in("Flip", Type::Boolean, boolean(false))};
        k.outputs = {listOut("Mapped", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[1]);
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* br = brepOf(a.in[2], keep);
            if (!br || br->m_F.Count() < 1) return error = tr("Surface: give a surface (its first face is used)."), false;
            const ON_BrepFace& face = br->m_F[0];
            const std::string mode = words(a.in[3]);
            if (mode != "fit" && mode != "ring") return error = tr("Mode is fit or ring."), false;
            ON_BoundingBox box;
            ON_Xform toPlane;
            toPlane.ChangeBasis(ON_Plane::World_xy, pl);
            for (const Value& v : a.in[0])
                if (const ON_Geometry* g = geometryOf(v)) g->GetTightBoundingBox(box, true, &toPlane);
            if (!box.IsValid() || !(box.m_max.x > box.m_min.x) || !(box.m_max.y > box.m_min.y)) return error = tr("Give flat tracery (curves or bars) lying in the plane."), false;
            const ON_Interval U = face.Domain(0), V = face.Domain(1);
            bool swap = yes(a.in[4]);
            // ring: the pattern's length goes round the closed direction
            if (mode == "ring") {
                if (face.IsClosed(0)) swap = false;
                else if (face.IsClosed(1)) swap = true;
                else return error = tr("Ring needs a surface closed in one direction (a cylinder, a band)."), false;
            }
            const bool flip = yes(a.in[5]);
            const ON_BoundingBox bb = box;
            const ON_Surface* srf = &face;
            const bool rev = face.m_bRev;
            Morph m = [=](const ON_3dPoint& p) {
                ON_3dPoint q = p;
                q.Transform(toPlane);
                double s = (q.x - bb.m_min.x) / (bb.m_max.x - bb.m_min.x), t = (q.y - bb.m_min.y) / (bb.m_max.y - bb.m_min.y);
                if (flip) s = 1 - s;
                const double u = swap ? U.ParameterAt(t) : U.ParameterAt(s), v = swap ? V.ParameterAt(s) : V.ParameterAt(t);
                ON_3dPoint P;
                ON_3dVector N;
                srf->EvNormal(u, v, P, N);
                if (rev) N = -N;
                return P + q.z * N;
            };
            for (const Value& v : a.in[0]) {
                const ON_Geometry* g = geometryOf(v);
                if (!g) continue;
                Deformed d = deform(*g, m, tolerance(a.ctx));
                if (d.geometry) a.out[0].push_back(geometry(std::move(d.geometry)));
                else a.warnings.push_back(d.why);
            }
            a.warnings.push_back("bent onto the surface: no longer exact arcs (fitted within the tolerance)");
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Flat tracery (curves or bars in the plane) bent onto a surface by its parameters: fit (the tracery's extent over the whole surface; Swap, Flip turn it) or ring (its length round the surface's closed direction); height above the plane goes along the surface's normal. For whole copies round a ring with the seam closing use TraceryMap"));
        ks.push_back(std::move(k));
    }
    // ---- Tracery Solid: the bars grown into a solid (steps, sweep or sdf)
    {
        NodeKind k = kind("tracery.solid", "Tracery Solid", cat);
        k.inputs = {whole("Curves", Type::Geometry), in("Plane", Type::Plane, plane(ON_xy_plane)), in("Bar", Type::Number, num(6)),
                    in("Method", Type::Text, text("steps")), in("Height", Type::Number, num(0)), in("Steps", Type::Integer, integer(0)),
                    in("Section", Type::Text, text("round")), in("Profile", Type::Text, text("dome"))};
        k.outputs = {out("Solid", Type::Geometry), out("Volume", Type::Number), out("Closed", Type::Boolean), out("Summary", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[1]);
            const auto sk = piecesOf(a, 0, pl, error);
            if (sk.empty()) return false;
            const double w = number(a.in[2]);
            if (!(w > 0)) return error = tr("Bar must be above 0."), false;
            tc::SolidSpec s;
            s.method = words(a.in[3]);
            s.height = number(a.in[4]);
            s.steps = int(std::max<long long>(0, integerOf(a.in[5])));
            s.section = words(a.in[6]);
            s.profile = words(a.in[7]);
            s.output = "mesh";
            if (auto p = tc::checkSolid(s); !p.empty()) return error = p.front(), false;
            tc::SolidResult r = tc::growSolid(sourceOf(sk, pl, w, 1), s, tolerance(a.ctx));
            if (!r.ok()) return error = r.why, false;
            if (r.brep) a.out[0].push_back(geometry(std::move(r.brep)));
            else a.out[0].push_back(geometry(std::move(r.mesh)));
            a.out[1].push_back(Value::number(r.volume));
            a.out[2].push_back(Value::boolean(r.closed));
            a.out[3].push_back(Value::text(r.summary));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Centre lines' bars grown into a solid: steps (rings set in one after another, each standing higher: exact arcs and lines), sweep (a Section: flat, bevel, round, torus, groove, ridge, swept along each line and joined) or sdf (a Profile: dome, round, ridge from the distance to the lines, junctions blended; a mesh); Height 0 is the bar width"));
        ks.push_back(std::move(k));
    }
    // ---- Tracery Check: manufacturing numbers (jewellery or a cut panel)
    {
        NodeKind k = kind("tracery.check", "Tracery Check", cat);
        k.inputs = {whole("Curves", Type::Geometry), in("Plane", Type::Plane, plane(ON_xy_plane)), in("Bar", Type::Number, num(6)),
                    in("Use", Type::Text, text("jewellery")), in("Metal", Type::Text, text("silver")), maybe(in("Solid", Type::Geometry))};
        k.outputs = {out("OK", Type::Boolean), out("Summary", Type::Text), out("Narrowest", Type::Number), out("Smallest Hole", Type::Number),
                     out("Pieces", Type::Integer), out("Weight", Type::Number), listOut("Problems", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeIn(a.in[1]);
            const auto sk = piecesOf(a, 0, pl, error);
            if (sk.empty()) return false;
            const double w = number(a.in[2]);
            if (!(w > 0)) return error = tr("Bar must be above 0."), false;
            tc::CheckSpec cs;
            cs.use = words(a.in[3]);
            if (cs.use != "jewellery" && cs.use != "panel") return error = tr("Use is jewellery or panel."), false;
            cs.metal = words(a.in[4]);
            if (cs.use == "jewellery" && !(tc::metalDensity(cs.metal) > 0)) return error = tr("Metal: silver, gold18, gold14, gold22, gold24, platinum, palladium, brass, bronze, titanium, steel or wax."), false;
            cs.unitsPerMm = a.ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Millimeters, a.ctx.model->units()) : 1;
            const ON_Geometry* solid = a.in[5].empty() ? nullptr : geometryOf(a.in[5]);
            const tc::CheckResult r = tc::checkSource(sourceOf(sk, pl, w, 1), cs, solid);
            a.out[0].push_back(Value::boolean(r.ok));
            a.out[1].push_back(Value::text(r.summary));
            a.out[2].push_back(Value::number(r.minWire));
            a.out[3].push_back(Value::number(r.minHole));
            a.out[4].push_back(Value::integer(r.pieces));
            a.out[5].push_back(Value::number(r.weight));
            for (const std::string& p : r.problems) a.out[6].push_back(Value::text(p));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Manufacturing numbers of bars round centre lines (and of their Solid when given): for jewellery the narrowest wire, the smallest hole, sharp cusps, pieces, volume and weight in a Metal; for a panel the narrowest rib, the smallest cut gap, corners a cutter cannot reach and the open area; OK and the problems in words"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool traceryKindsAdded = addKindSource([] { return traceryKinds(); });

}  // namespace

// The words the Tracery nodes' names, ports and category use (for tools/i18n; the editor translates each).
const std::vector<std::string>& traceryWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Tracery"),      QT_TRANSLATE_NOOP("DNURBS", "Circle Divide"), QT_TRANSLATE_NOOP("DNURBS", "Foil Ring"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent Circle"), QT_TRANSLATE_NOOP("DNURBS", "Arc Chain"),   QT_TRANSLATE_NOOP("DNURBS", "Mouchette"),
        QT_TRANSLATE_NOOP("DNURBS", "Bar Offset"),   QT_TRANSLATE_NOOP("DNURBS", "Cusp"),          QT_TRANSLATE_NOOP("DNURBS", "Subdivide"),
        QT_TRANSLATE_NOOP("DNURBS", "Tracery Cut"),  QT_TRANSLATE_NOOP("DNURBS", "Tracery Map"),   QT_TRANSLATE_NOOP("DNURBS", "Tracery Solid"),
        QT_TRANSLATE_NOOP("DNURBS", "Tracery Check"), QT_TRANSLATE_NOOP("DNURBS", "Plane"),        QT_TRANSLATE_NOOP("DNURBS", "Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Count"),        QT_TRANSLATE_NOOP("DNURBS", "Angle"),         QT_TRANSLATE_NOOP("DNURBS", "Circle"),
        QT_TRANSLATE_NOOP("DNURBS", "Points"),       QT_TRANSLATE_NOOP("DNURBS", "Steps"),         QT_TRANSLATE_NOOP("DNURBS", "Size"),
        QT_TRANSLATE_NOOP("DNURBS", "Bar"),          QT_TRANSLATE_NOOP("DNURBS", "Cusps"),         QT_TRANSLATE_NOOP("DNURBS", "Layers"),
        QT_TRANSLATE_NOOP("DNURBS", "Curves"),       QT_TRANSLATE_NOOP("DNURBS", "Construction"),  QT_TRANSLATE_NOOP("DNURBS", "Bars"),
        QT_TRANSLATE_NOOP("DNURBS", "A"),            QT_TRANSLATE_NOOP("DNURBS", "B"),             QT_TRANSLATE_NOOP("DNURBS", "C"),
        QT_TRANSLATE_NOOP("DNURBS", "Rules"),        QT_TRANSLATE_NOOP("DNURBS", "Near"),          QT_TRANSLATE_NOOP("DNURBS", "Centre"),
        QT_TRANSLATE_NOOP("DNURBS", "Solutions"),    QT_TRANSLATE_NOOP("DNURBS", "Choice"),        QT_TRANSLATE_NOOP("DNURBS", "Start"),
        QT_TRANSLATE_NOOP("DNURBS", "Ends"),         QT_TRANSLATE_NOOP("DNURBS", "Arcs"),          QT_TRANSLATE_NOOP("DNURBS", "Hub"),
        QT_TRANSLATE_NOOP("DNURBS", "Depth"),        QT_TRANSLATE_NOOP("DNURBS", "Outer"),         QT_TRANSLATE_NOOP("DNURBS", "Openings"),
        QT_TRANSLATE_NOOP("DNURBS", "Levels"),       QT_TRANSLATE_NOOP("DNURBS", "Boundary"),      QT_TRANSLATE_NOOP("DNURBS", "Mode"),
        QT_TRANSLATE_NOOP("DNURBS", "Frame"),        QT_TRANSLATE_NOOP("DNURBS", "Fade"),          QT_TRANSLATE_NOOP("DNURBS", "Skeleton"),
        QT_TRANSLATE_NOOP("DNURBS", "Pieces"),       QT_TRANSLATE_NOOP("DNURBS", "Geometry"),      QT_TRANSLATE_NOOP("DNURBS", "Surface"),
        QT_TRANSLATE_NOOP("DNURBS", "Swap"),         QT_TRANSLATE_NOOP("DNURBS", "Flip"),          QT_TRANSLATE_NOOP("DNURBS", "Mapped"),
        QT_TRANSLATE_NOOP("DNURBS", "Method"),       QT_TRANSLATE_NOOP("DNURBS", "Height"),        QT_TRANSLATE_NOOP("DNURBS", "Section"),
        QT_TRANSLATE_NOOP("DNURBS", "Profile"),      QT_TRANSLATE_NOOP("DNURBS", "Solid"),         QT_TRANSLATE_NOOP("DNURBS", "Volume"),
        QT_TRANSLATE_NOOP("DNURBS", "Closed"),       QT_TRANSLATE_NOOP("DNURBS", "Summary"),       QT_TRANSLATE_NOOP("DNURBS", "Use"),
        QT_TRANSLATE_NOOP("DNURBS", "Metal"),        QT_TRANSLATE_NOOP("DNURBS", "OK"),            QT_TRANSLATE_NOOP("DNURBS", "Narrowest"),
        QT_TRANSLATE_NOOP("DNURBS", "Smallest Hole"), QT_TRANSLATE_NOOP("DNURBS", "Weight"),       QT_TRANSLATE_NOOP("DNURBS", "Problems"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib

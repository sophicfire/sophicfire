// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48A (docs/commands/arches_mouldings.md): arches, the Ionic volute and moulding profiles as construction step
// graphs. Each arch type's span and rise exact; its arcs tangent (G1) at the joints its construction says, pointed where
// it says; no failed step over a range of spans and rises (with and without the ring); the volute's quarters tangent
// and shrinking into the eye; moulding sections closed and planar, swept into closed solids; dragging the span or the
// rise (47B) keeps the type; the commands. DNURBS_TRACERY_OUT=<dir> writes the construction drawings (SVG).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SolidOrientation.h"
#include "core/Tracery.h"
#include "core/TraceryArches.h"
#include "core/TraceryDoc.h"
#include "core/TraceryDrag.h"
#include "core/TraceryMouldings.h"
#include "testing.h"

using namespace dn::tracery;

namespace {

constexpr double kPi = 3.14159265358979323846;

Vec2 startOf(const ProductCurve& c) { return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0), c.c.y + c.r * std::sin(c.a0)} : c.p0; }
Vec2 endOf(const ProductCurve& c)
{
    return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep), c.c.y + c.r * std::sin(c.a0 + c.sweep)} : c.p1;
}
// The unit direction of travel at the start (end = false) or the end.
Vec2 travel(const ProductCurve& c, bool end)
{
    if (!c.isArc) {
        const double l = std::hypot(c.p1.x - c.p0.x, c.p1.y - c.p0.y);
        return {(c.p1.x - c.p0.x) / l, (c.p1.y - c.p0.y) / l};
    }
    const double a = end ? c.a0 + c.sweep : c.a0;
    const double s = c.sweep > 0 ? 1 : -1;
    return {-std::sin(a) * s, std::cos(a) * s};
}
double dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
double crossOf(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double dotOf(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
// The highest point of an arc (exact: the top of its circle when the arc passes it).
double topOf(const ProductCurve& c)
{
    double y = std::max(startOf(c).y, endOf(c).y);
    if (c.isArc) {
        double t = std::fmod(kPi / 2 - c.a0, 2 * kPi);
        if (c.sweep < 0) t = std::fmod(c.a0 - kPi / 2, 2 * kPi);
        if (t < 0) t += 2 * kPi;
        if (t <= std::fabs(c.sweep)) y = std::max(y, c.c.y + c.r);
    }
    return y;
}

const ProductCurve* only(const Evaluation& e, const std::string& product)
{
    const ProductResult* p = e.product(product);
    if (!p || p->status != Status::Ok || p->curves.empty()) {
        std::printf("  product %s: %s\n", product.c_str(), p ? (std::string(statusName(p->status)) + " " + p->why).c_str() : "missing");
        return nullptr;
    }
    return &p->curves[0];
}

std::string failures(const Evaluation& e)
{
    std::string s;
    for (const auto& [n, r] : e.items)
        if (r.status != Status::Ok) s += " " + n + "(" + statusName(r.status) + ": " + r.why + ")";
    for (const ProductResult& p : e.products)
        if (p.status != Status::Ok) s += " " + p.name + "(" + statusName(p.status) + ": " + p.why + ")";
    return s;
}

// The intrados of an arch as worked out: its arcs from A to B. Checks the chain is continuous.
struct Intrados {
    std::vector<ProductCurve> arcs;
    bool ok = false;
};
Intrados intrados(const std::string& type, const Evaluation& e)
{
    Intrados in;
    for (const std::string& n : archJoints(type).arcs) {
        const ProductCurve* c = only(e, n);
        if (!c) return in;
        in.arcs.push_back(*c);
    }
    in.ok = !in.arcs.empty();
    return in;
}

struct ArchCheck {
    bool ok = false;
    double span = 0, rise = 0, worstGap = 0, worstG1 = 0, apexAngle = 0, springTilt = 0;
    std::string why;
};

// Works an arch out and measures it: span, rise, gaps, the worst tangent joint (|cross|), the smallest angle at a point.
ArchCheck measure(const ArchSpec& s)
{
    ArchCheck k;
    std::string why;
    auto g = archGraph(s, "a", &why);
    if (!g) {
        k.why = "no graph: " + why;
        return k;
    }
    const Evaluation full = evaluate(*g);
    if (!full.ok() || !failures(full).empty()) {
        k.why = "failed:" + failures(full);
        return k;
    }
    Graph bare = *g;  // the intrados on its own: without the ring's loop, which takes its arcs in
    bare.products.erase(std::remove_if(bare.products.begin(), bare.products.end(), [](const Product& p) { return p.kind == "loop"; }),
                        bare.products.end());
    const Evaluation e = evaluate(bare);
    const Intrados in = intrados(s.type, e);
    if (!in.ok) {
        k.why = "no intrados";
        return k;
    }
    const ArchJoints j = archJoints(s.type);
    const Vec2 A = startOf(in.arcs.front()), B = endOf(in.arcs.back());
    k.span = dist(A, B);
    k.worstGap = dist(A, s.at);
    for (const ProductCurve& c : in.arcs) k.rise = std::max(k.rise, topOf(c) - s.at.y);
    k.apexAngle = 180;
    for (size_t i = 0; i + 1 < in.arcs.size(); ++i) {
        k.worstGap = std::max(k.worstGap, dist(endOf(in.arcs[i]), startOf(in.arcs[i + 1])));
        const Vec2 a = travel(in.arcs[i], true), b = travel(in.arcs[i + 1], false);
        if (j.tangent[i]) k.worstG1 = std::max(k.worstG1, std::fabs(crossOf(a, b)) + (dotOf(a, b) < 0 ? 1 : 0));
        else k.apexAngle = std::min(k.apexAngle, std::acos(std::clamp(-dotOf(a, b), -1.0, 1.0)) * 180 / kPi);  // the angle inside the point
    }
    k.springTilt = std::fabs(travel(in.arcs.front(), false).x);  // 0: rising straight up from the springing
    k.ok = true;
    return k;
}

void writeOut(const std::string& file, const std::string& text)
{
    const char* dir = std::getenv("DNURBS_TRACERY_OUT");
    if (!dir) return;
    std::ofstream(std::string(dir) + "/" + file) << text;
}

}  // namespace

TEST(arches_48a_span_rise_exact)
{
    for (const std::string& t : archTypes()) {
        for (double span : {100.0, 7.5, 2400.0}) {
            ArchSpec s;
            s.type = t;
            s.span = span;
            s.at = {13, -4};
            std::string why;
            auto rise = archRise(s, &why);
            CHECK(rise.has_value());
            const ArchCheck k = measure(s);
            if (!k.ok) std::printf("  %s span %g: %s\n", t.c_str(), span, k.why.c_str());
            CHECK(k.ok);
            CHECK(std::fabs(k.span - span) < 1e-9 * span);
            CHECK(rise && std::fabs(k.rise - *rise) < 1e-9 * span);
            CHECK(k.worstGap < 1e-9 * span);
        }
    }
    // the rises the types are known by
    auto riseOf = [](const std::string& t, double rise = 0, double ratio = 0) {
        ArchSpec s;
        s.type = t;
        s.rise = rise;
        s.ratio = ratio;
        return measure(s).rise;
    };
    CHECK(std::fabs(riseOf("semicircular") - 50) < 1e-9);
    CHECK(std::fabs(riseOf("equilateral") - 100 * std::sqrt(3.0) / 2) < 1e-9);
    CHECK(std::fabs(riseOf("segmental", 20) - 20) < 1e-9);
    CHECK(std::fabs(riseOf("lancet", 0, 2) - std::sqrt(2 * 10000 - 2500.0)) < 1e-9);  // r = 2 s: h^2 = r s - s^2/4
    CHECK(std::fabs(riseOf("lancet", 120) - 120) < 1e-9);
    CHECK(std::fabs(riseOf("drop", 70) - 70) < 1e-9);
    CHECK(std::fabs(riseOf("three-centred", 30) - 30) < 1e-9);
    CHECK(std::fabs(riseOf("five-centred", 28) - 28) < 1e-9);
    CHECK(std::fabs(riseOf("ogee", 90) - 90) < 1e-9);
    CHECK(std::fabs(riseOf("tudor", 27) - 27) < 1e-9);
    // a type's own limits are refused, saying why
    std::string why;
    ArchSpec bad;
    bad.type = "lancet";
    bad.rise = 60;
    CHECK(!archRise(bad, &why) && why.find("lancet") != std::string::npos);
    bad.type = "segmental";
    bad.rise = 50;
    CHECK(!archRise(bad, &why));
    bad.type = "semicircular";
    bad.rise = 30;
    CHECK(!archRise(bad, &why) && why.find("segmental") != std::string::npos);
    bad.type = "keel-ish";
    CHECK(!archRise(bad, &why));
    CHECK(canonicalArchType("Four-centred") == "tudor" && canonicalArchType("basket handle") == "three-centred" &&
          canonicalArchType("Pointed") == "equilateral");
}

TEST(arches_48a_g1_at_designed_joints)
{
    for (const std::string& t : archTypes()) {
        ArchSpec s;
        s.type = t;
        const ArchCheck k = measure(s);
        CHECK(k.ok);
        const ArchJoints j = archJoints(t);
        const bool tangentJoints = std::count(j.tangent.begin(), j.tangent.end(), true) > 0;
        if (tangentJoints && k.worstG1 > 1e-9) std::printf("  %s: worst G1 joint off by %g\n", t.c_str(), k.worstG1);
        CHECK(k.worstG1 < 1e-9);
        // pointed where the type is pointed, and only there
        const bool pointed = t == "equilateral" || t == "lancet" || t == "drop" || t == "tudor";
        if (pointed) CHECK(k.apexAngle > 1 && k.apexAngle < 179);
        if (t == "ogee") CHECK(k.apexAngle < 1e-6);  // the upper arcs come in vertical from both sides: a needle point
        // rising straight up from the springings, except the segmental arch (its centre is below the springing line)
        if (t != "segmental") CHECK(k.springTilt < 1e-9);
        else CHECK(k.springTilt > 0.1);
    }
    // the look the types are known by: the Tudor point is flat (wide), the lancet sharp
    auto angleOf = [](const std::string& t) {
        ArchSpec s;
        s.type = t;
        return measure(s).apexAngle;
    };
    // (the angle between the two arcs where they meet: the equilateral arch's arcs arrive at 30 degrees, 120 between them)
    CHECK(std::fabs(angleOf("equilateral") - 120) < 1e-7);
    CHECK(angleOf("lancet") < 110 && angleOf("drop") > 130);
    CHECK(angleOf("tudor") > 140);
    // the ogee reverses: its upper arcs bend the other way (their centres outside the arch)
    {
        ArchSpec s;
        s.type = "ogee";
        auto g = archGraph(s, "o");
        const Evaluation e = evaluate(*g);
        const ProductCurve* lo = only(e, "west");
        const ProductCurve* up = only(e, "upper_w");
        CHECK(lo && up && lo->sweep < 0 && up->sweep > 0);  // clockwise (convex) then anticlockwise (concave)
    }
    // the basket handle: three radii, the crown's the largest, joined smoothly (curvature steps only at the joints)
    {
        ArchSpec s;
        s.type = "three-centred";
        auto g = archGraph(s, "b");
        const Evaluation e = evaluate(*g);
        const ProductCurve* w = only(e, "west");
        const ProductCurve* c = only(e, "crown");
        CHECK(w && c && c->r > 2 * w->r);
        s.type = "five-centred";
        g = archGraph(s, "f");
        const Evaluation e5 = evaluate(*g);
        const ProductCurve* r1 = only(e5, "west");
        const ProductCurve* r2 = only(e5, "haunch_w");
        const ProductCurve* r3 = only(e5, "crown");
        CHECK(r1 && r2 && r3 && r1->r < r2->r && r2->r < r3->r);
    }
}

TEST(arches_48a_no_failed_steps_over_ranges)
{
    int made = 0;
    for (const std::string& t : archTypes())
        for (double span : {1.0, 50.0, 100.0, 333.0, 5000.0})
            for (double f : {0.0, 0.1, 0.2, 0.3, 0.42, 0.49, 0.55, 0.7, 0.86, 0.9, 1.2, 1.6}) {
                for (double depth : {0.0, 0.08}) {
                    ArchSpec s;
                    s.type = t;
                    s.span = span;
                    s.rise = f * span;
                    s.depth = depth * span;
                    s.angle = f * 40 - 10;  // the springing line tilted too
                    if (!archRise(s)) continue;  // outside the type: refused before any step
                    const ArchCheck k = measure(s);
                    if (!k.ok) std::printf("  %s span %g rise %g depth %g: %s\n", t.c_str(), span, s.rise, s.depth, k.why.c_str());
                    CHECK(k.ok);
                    if (k.ok) {
                        CHECK(std::fabs(k.span - span) < 1e-8 * span);
                        CHECK(k.worstG1 < 1e-8);
                    }
                    if (depth > 0) {
                        auto g = archGraph(s, "r");
                        const Evaluation e = evaluate(*g);
                        const ProductCurve* ring = only(e, "ring");
                        CHECK(ring != nullptr);
                        if (ring) {
                            const ON_NurbsCurve nc = toNurbs(*g, *ring);
                            CHECK(nc.IsValid() && nc.IsClosed() && nc.IsPlanar());
                        }
                    }
                    ++made;
                }
            }
    CHECK(made > 300);
    // lancet and drop by their ratio over its range; tudor and ogee by their lower and upper radii
    for (double k : {1.05, 1.3, 2.0, 3.5}) {
        ArchSpec s;
        s.type = "lancet";
        s.ratio = k;
        CHECK(measure(s).ok);
    }
    for (double k : {0.55, 0.7, 0.95}) {
        ArchSpec s;
        s.type = "drop";
        s.ratio = k;
        CHECK(measure(s).ok);
    }
    for (double q : {0.1, 0.16, 0.2})
        for (double p : {1.2, 2.2, 3.5}) {
            ArchSpec s;
            s.type = "tudor";
            s.lower = q;
            s.ratio = p;
            const ArchCheck k = measure(s);
            if (!k.ok) std::printf("  tudor lower %g ratio %g: %s\n", q, p, k.why.c_str());
            CHECK(k.ok);
        }
    for (double q : {0.15, 0.3, 0.45}) {
        ArchSpec s;
        s.type = "ogee";
        s.lower = q;
        CHECK(measure(s).ok);
    }
}

TEST(arches_48a_volute_tangent_and_shrinking)
{
    for (int turns : {1, 2, 3, 4, 6})
        for (double ratio : {0.3, 0.5, 0.8})
            for (bool left : {false, true}) {
                VoluteSpec s;
                s.turns = turns;
                s.ratio = ratio;
                s.radius = 80;
                s.eye = 10;
                s.left = left;
                s.at = {5, 7};
                std::string why;
                auto g = voluteGraph(s, "v", &why);
                CHECK(g.has_value());
                if (!g) {
                    std::printf("  volute: %s\n", why.c_str());
                    continue;
                }
                const Evaluation e = evaluate(*g);
                CHECK(e.ok() && failures(e).empty());
                std::vector<ProductCurve> arcs;
                for (int i = 0; i < 4 * turns; ++i)
                    if (const ProductCurve* c = only(e, "v" + std::to_string(i))) arcs.push_back(*c);
                CHECK(int(arcs.size()) == 4 * turns);
                if (int(arcs.size()) != 4 * turns) continue;
                // starts at the top, R above its centre; each a quarter, the way the hand says
                CHECK(std::fabs(startOf(arcs[0]).y - arcs[0].c.y - 80) < 1e-9);
                double worst = 0;
                for (size_t i = 0; i < arcs.size(); ++i) {
                    CHECK(std::fabs(std::fabs(arcs[i].sweep) - kPi / 2) < 1e-9);
                    CHECK((arcs[i].sweep < 0) == !left);
                    if (i + 1 < arcs.size()) {
                        worst = std::max(worst, dist(endOf(arcs[i]), startOf(arcs[i + 1])));
                        const Vec2 a = travel(arcs[i], true), b = travel(arcs[i + 1], false);
                        worst = std::max(worst, std::fabs(crossOf(a, b)) + (dotOf(a, b) < 0 ? 1 : 0));
                        CHECK(arcs[i + 1].r < arcs[i].r);  // shrinking
                        if (i + 4 < arcs.size()) {
                            // the step from quarter to quarter shrinks by the same factor; over a turn by the ratio
                            const double d0 = arcs[i].r - arcs[i + 1].r, d4 = arcs[i + 4].r - arcs[i + 5 < arcs.size() ? i + 5 : i + 4].r;
                            if (i + 5 < arcs.size()) CHECK(std::fabs(d4 / d0 - ratio) < 1e-9);
                        }
                    }
                }
                CHECK(worst < 1e-9);
                // the last quarter meets the eye, tangent
                const ProductCurve* eye = only(e, "eye");
                CHECK(eye && std::fabs(eye->r - 10) < 1e-12);
                if (eye) {
                    const Vec2 end = endOf(arcs.back());
                    CHECK(std::fabs(dist(end, eye->c) - 10) < 1e-9);
                    // tangent: the eye's centre lies on the last arc's radius through its end
                    const Vec2 rad{end.x - arcs.back().c.x, end.y - arcs.back().c.y};
                    const Vec2 toEye{eye->c.x - arcs.back().c.x, eye->c.y - arcs.back().c.y};
                    CHECK(std::fabs(crossOf(rad, toEye)) < 1e-7 * 80);
                }
                // the centres all lie in a small square round the eye's centre
                for (const ProductCurve& c : arcs) CHECK(dist(c.c, {5, 7}) < 0.5 * 80);
            }
    VoluteSpec bad;
    bad.turns = 9;
    std::string why;
    CHECK(!voluteGraph(bad, "v", &why) && !why.empty());
}

TEST(arches_48a_moulding_sections_closed_planar)
{
    for (const std::string& p : mouldingProfiles()) {
        MouldingSpec s;
        s.profile = p;
        s.module = 12;
        std::string why;
        auto g = mouldingGraph(s, "m", &why);
        if (!g) std::printf("  %s: %s\n", p.c_str(), why.c_str());
        CHECK(g.has_value());
        if (!g) continue;
        g->plane = ON_Plane(ON_3dPoint(10, 20, 30), ON_3dVector(1, 1, 0), ON_3dVector(0, 0, 1));  // upright, turned
        const Evaluation e = evaluate(*g);
        if (!failures(e).empty()) std::printf("  %s:%s\n", p.c_str(), failures(e).c_str());
        CHECK(e.ok() && failures(e).empty());
        const ProductCurve* sec = only(e, "section");
        CHECK(sec != nullptr);
        if (!sec) continue;
        const ON_NurbsCurve nc = toNurbs(*g, *sec);
        ON_Plane pl;
        CHECK(nc.IsValid() && nc.IsClosed());
        CHECK(nc.IsPlanar(&pl) && std::fabs(std::fabs(pl.zaxis * g->plane.zaxis) - 1) < 1e-9);
        // the pieces are only drawn as the section: one curve in all
        int curves = 0;
        for (const ProductResult& r : e.products) curves += int(r.curves.size());
        CHECK(curves == 1);
        // a closed region (a positive area) on the wall side
        double area = 0;
        ON_NurbsCurve flat = nc;
        ON_Xform toXY;
        toXY.ChangeBasis(ON_xy_plane, g->plane);
        flat.Transform(toXY);
        for (int k = 0; k < 2000; ++k) {
            const ON_3dPoint a = flat.PointAt(flat.Domain().ParameterAt(k / 2000.0)), b = flat.PointAt(flat.Domain().ParameterAt((k + 1) / 2000.0));
            area += a.x * b.y - b.x * a.y;
        }
        CHECK(std::fabs(area) > 1e-3);
    }
    // the cornice: its size in modules (heights add up; it is about as deep as it is high)
    MouldingSpec c;
    c.profile = "cornice";
    c.module = 10;
    auto g = mouldingGraph(c, "c");
    const Evaluation e = evaluate(*g);
    auto sz = sectionSize(*g, e);
    CHECK(sz && std::fabs(sz->height - 33.4) < 1e-9 && sz->projection > 25 && sz->projection < 35);
    // dragging the module scales the whole section
    Graph g2 = *g;
    CHECK(setRoot(g2, "m", "20"));
    auto sz2 = sectionSize(g2, evaluate(g2));
    CHECK(sz2 && std::fabs(sz2->height - 66.8) < 1e-9);
    // the members' own shapes: the cyma recta's two quarters tangent at the turn, convex below and concave above
    MouldingSpec one;
    one.profile = "cyma_recta";
    auto gc = mouldingGraph(one, "cr");
    const Evaluation ec = evaluate(*gc);
    const ProductCurve* sec = only(ec, "section");
    CHECK(sec && sec->parts.size() == 4);
    if (sec) {
        const ProductCurve& lo = sec->parts[0];
        const ProductCurve& hi = sec->parts[1];
        CHECK(lo.isArc && hi.isArc && lo.sweep > 0 && hi.sweep < 0);
        CHECK(std::fabs(crossOf(travel(lo, true), travel(hi, false))) < 1e-12);
    }
    // a stack of one's own; bad stacks say why
    std::vector<MouldingMember> mm;
    std::string why;
    CHECK(readStack("fillet:0.2,ovolo:0.6:0.1,cavetto", mm, &why) && mm.size() == 3 && mm[1].step == 0.1 && mm[2].height == usualHeight("cavetto"));
    CHECK(!readStack("ovolo,teapot", mm, &why) && why.find("teapot") != std::string::npos);
    MouldingSpec in;
    in.stack = "fillet:0.2:-1";
    CHECK(!mouldingGraph(in, "x", &why) && why.find("wall") != std::string::npos);
}

TEST(arches_48a_sweep_makes_closed_solids)
{
    MouldingSpec c;
    c.profile = "cornice";
    c.module = 10;
    auto g = mouldingGraph(c, "c");
    CHECK(g.has_value());
    if (!g) return;
    // an open L (a mitred corner), a closed rectangle, and a curved path
    ON_Polyline l;
    l.Append(ON_3dPoint(0, 0, 0));
    l.Append(ON_3dPoint(400, 0, 0));
    l.Append(ON_3dPoint(400, 300, 0));
    ON_PolylineCurve open(l);
    ON_Polyline rect;
    for (ON_3dPoint p : {ON_3dPoint(0, 0, 0), ON_3dPoint(500, 0, 0), ON_3dPoint(500, 300, 0), ON_3dPoint(0, 300, 0), ON_3dPoint(0, 0, 0)}) rect.Append(p);
    ON_PolylineCurve closed(rect);
    ON_ArcCurve arc(ON_Arc(ON_3dPoint(0, 0, 0), ON_3dPoint(200, 120, 0), ON_3dPoint(400, 0, 0)));
    int n = 0;
    for (const ON_Curve* path : {static_cast<const ON_Curve*>(&open), static_cast<const ON_Curve*>(&closed), static_cast<const ON_Curve*>(&arc)}) {
        for (bool left : {false, true}) {
            Graph gg = *g;
            CHECK(sectionPlaneAt(*path, left, ON_3dVector::ZAxis, gg.plane));
            const Evaluation e = evaluate(gg);
            const ProductCurve* sec = only(e, "section");
            CHECK(sec != nullptr);
            if (!sec) continue;
            const ON_NurbsCurve nc = toNurbs(gg, *sec);
            std::string why;
            auto b = sweepSection(nc, *path, ON_3dVector::ZAxis, 0.001, &why);
            if (!b) std::printf("  sweep %d: %s\n", n, why.c_str());
            CHECK(b && b->IsValid() && b->IsSolid());
            if (b) {
                CHECK(std::fabs(dn::signedSolidVolume(*b)) > 1000);
                // the moulding stands on the path's level and rises by the section's height
                ON_BoundingBox bb;
                for (int ei = 0; ei < b->m_E.Count(); ++ei) b->m_E[ei].GetTightBoundingBox(bb, true);  // the edges (the caps' planes are padded)
                if (!(std::fabs(bb.m_min.z) < 1e-6 && std::fabs(bb.m_max.z - 33.4) < 1e-3)) std::printf("  z %g..%g\n", bb.m_min.z, bb.m_max.z);
                CHECK(std::fabs(bb.m_min.z) < 1e-6 && std::fabs(bb.m_max.z - 33.4) < 1e-3);
            }
            ++n;
        }
    }
}

TEST(arches_48a_drag_keeps_the_type)
{
    for (const std::string& t : archTypes()) {
        ArchSpec s;
        s.type = t;
        s.depth = 0;
        auto g = archGraph(s, "a");
        CHECK(g.has_value());
        if (!g) continue;
        const Evaluation e = evaluate(*g);
        // the span: drag B (the right springing) out along the springing line
        std::string note, why;
        auto key = archJoints(t).arcs.back();
        auto hs = handlesFor(*g, e, key);
        bool hasB = false;
        for (const Handle& h : hs) hasB |= h.id == "point:B" && h.editable;
        CHECK(hasB);
        auto g2 = dragTo(*g, key, "point:B", {140, 0}, {}, &note, &why);
        if (!g2) std::printf("  %s drag B: %s\n", t.c_str(), why.c_str());
        CHECK(g2.has_value());
        if (!g2) continue;
        const Evaluation e2 = evaluate(*g2);
        CHECK(e2.ok());
        const Intrados in = intrados(t, e2);
        CHECK(in.ok && std::fabs(dist(startOf(in.arcs.front()), endOf(in.arcs.back())) - 140) < 1e-9);
        // still the type: the same shape as an arch of that span made afresh (when the type fixes its rise) and
        // tangent where it was
        ArchSpec s2 = s;
        s2.span = 140;
        double worst = 0, rise = 0;
        const ArchJoints j = archJoints(t);
        for (size_t i = 0; i + 1 < in.arcs.size(); ++i)
            if (j.tangent[i]) worst = std::max(worst, std::fabs(crossOf(travel(in.arcs[i], true), travel(in.arcs[i + 1], false))));
        for (const ProductCurve& c : in.arcs) rise = std::max(rise, topOf(c));
        CHECK(worst < 1e-9);
        if (t == "semicircular") CHECK(std::fabs(rise - 70) < 1e-9);
        if (t == "equilateral") CHECK(std::fabs(rise - 140 * std::sqrt(3.0) / 2) < 1e-9);
        if (t == "lancet" || t == "drop") CHECK(std::fabs(rise - *archRise(s2)) < 1e-9);  // the ratio kept
        // the rise: where the type has a rise grip, drag it up a little
        bool grip = false;
        for (const std::string& a : j.arcs)
            for (const Handle& h : handlesFor(*g2, e2, a))
                if (h.id == "rise:Top" && h.editable) grip = true;
        const bool hasRise = t == "segmental" || t == "three-centred" || t == "five-centred" || t == "ogee" || t == "tudor";
        CHECK(grip == hasRise);
        if (!hasRise) continue;
        std::string arcWithTop;
        for (const std::string& a : j.arcs)
            for (const Handle& h : handlesFor(*g2, e2, a))
                if (h.id == "rise:Top") arcWithTop = a;
        const double newRise = t == "ogee" ? 120 : t == "segmental" ? 40 : 50;
        std::vector<double> v = {newRise};
        Graph g3 = *g2;
        CHECK(setHandleValue(g3, arcWithTop, "rise:Top", v, &why));
        const Evaluation e3 = evaluate(g3);
        if (!e3.ok()) std::printf("  %s rise %g:%s\n", t.c_str(), newRise, failures(e3).c_str());
        CHECK(e3.ok());
        const Intrados in3 = intrados(t, e3);
        double r3 = 0, w3 = 0;
        for (const ProductCurve& c : in3.arcs) r3 = std::max(r3, topOf(c));
        for (size_t i = 0; i + 1 < in3.arcs.size(); ++i)
            if (j.tangent[i]) w3 = std::max(w3, std::fabs(crossOf(travel(in3.arcs[i], true), travel(in3.arcs[i + 1], false))));
        CHECK(std::fabs(r3 - newRise) < 1e-9 && w3 < 1e-9);
        // and with the mouse: the rise grip dragged up, one drag
        auto hs3 = handlesFor(g3, e3, arcWithTop);
        for (const Handle& h : hs3)
            if (h.id == "rise:Top") {
                auto g4 = dragTo(g3, arcWithTop, "rise:Top", {h.at.x, h.at.y + 5}, {}, &note, &why);
                CHECK(g4.has_value());
                if (g4) {
                    const Evaluation e4 = evaluate(*g4);
                    double r4 = 0;
                    for (const ProductCurve& c : intrados(t, e4).arcs) r4 = std::max(r4, topOf(c));
                    CHECK(e4.ok() && std::fabs(r4 - newRise - 5) < 1e-6);
                }
            }
    }
}

TEST(arches_48a_loop_product)
{
    // the loop product itself: pieces turned round to meet, read and written, refused when not closed
    const std::string text = "A = point 0 0\nB = point 10 0\nC = point 0 10\nab: segment A B\nca: segment A C\nK = circle A 10\n"
                             "bc: arc K from B to C ccw\nall: loop ab bc ca\n";
    std::string why;
    auto g = fromText(text, "l", &why);
    CHECK(g.has_value());
    if (!g) return;
    const Evaluation e = evaluate(*g);
    const ProductCurve* c = only(e, "all");
    CHECK(c && c->parts.size() == 3);
    CHECK(e.product("ab")->curves.empty() && e.product("bc")->curves.empty());
    if (c) {
        CHECK(dist(endOf(c->parts[2]), startOf(c->parts[0])) < 1e-12);
        CHECK(dist(startOf(c->parts[2]), {0, 10}) < 1e-12);  // ca turned round: from C to A
        const ON_NurbsCurve nc = toNurbs(*g, *c);
        CHECK(nc.IsClosed() && nc.IsValid());
    }
    CHECK(toText(*g).find("all: loop ab bc ca") != std::string::npos);
    auto back = fromJson(toJson(*g), &why);
    CHECK(back && back->product("all") && back->product("all")->parts.size() == 3);
    auto open = fromText("A = point 0 0\nB = point 10 0\nC = point 10 10\nab: segment A B\nbc: segment B C\nall: loop ab bc\n", "o", &why);
    const Evaluation eo = evaluate(*open);
    CHECK(eo.product("all")->status == Status::Failed && eo.product("all")->why.find("close") != std::string::npos);
    CHECK(!fromText("A = point 0 0\nB = point 1 0\nall: loop ab\nab: segment A B\n", "x", &why));  // parts come before the loop
    // in the document: one closed curve object, made again in place
    dn::Document doc;
    g->name = "Lp";
    applyGraph(doc, *g, "t");
    CHECK(productObjects(doc, "Lp").size() == 1);
    CHECK(setRoot(*g, "C", "10 12"));
    // C moved off the circle: the arc's end fails, the loop waits and keeps its curve
    applyGraph(doc, *g, "t");
    CHECK(productObjects(doc, "Lp").size() == 1);
}

TEST(arches_48a_commands)
{
    dn::Document doc;
    dn::CommandRunner r(doc);
    std::string said;
    r.onMessage([&](const std::string& m) { said += "  | " + m + "\n"; });
    struct Show {
        std::string& s;
        int before = testing::failed;
        ~Show()
        {
            if (testing::failed != before) std::printf("%s", s.c_str());
        }
    } show{said};
    // Arch with options typed in, then a point
    CHECK(r.start("Arch"));
    r.typed("Type=ogee");
    r.typed("Span=120");
    r.typed("Rise=90");
    r.typed("0,0");
    CHECK(!r.active());
    auto names = graphNames(doc);
    CHECK(names.size() == 1 && names[0] == "Ogee1");
    CHECK(productObjects(doc, "Ogee1").size() == 4);
    auto g = loadGraph(doc, "Ogee1");
    CHECK(g && g->item("h") && g->item("h")->args[0] == "90");
    CHECK(doc.undo() && graphNames(doc).empty());
    CHECK(doc.redo());
    // with a ring: one closed curve more ... the intrados and extrados go into the ring
    CHECK(r.start("Arch"));
    r.typed("Type=tudor");
    r.typed("Depth=12");
    r.input(dn::Input::enter());
    CHECK(!r.active());
    CHECK(productObjects(doc, "Tudor1").size() == 1);
    // a refused value says why and keeps waiting
    CHECK(r.start("Arch"));
    r.typed("Type=lancet");
    r.typed("Rise=40");
    r.typed("0,0");
    CHECK(said.find("lancet") != std::string::npos);
    r.input(dn::Input::escape());
    // the sheet: all nine
    CHECK(r.start("Arch"));
    r.typed("Type=All");
    r.typed("Rise=Auto");
    r.typed("Depth=0");
    r.typed("0,300");
    CHECK(graphNames(doc).size() == 2 + 9);
    // Volute
    CHECK(r.start("Volute"));
    r.typed("Turns=2");
    r.typed("Radius=60");
    r.typed("Eye=8");
    r.typed("500,0");
    CHECK(productObjects(doc, "Volute1").size() == 9);
    // Moulding: a section, then a sweep along a curve given by its id
    CHECK(r.start("Moulding"));
    r.typed("Profile=base");
    r.typed("Module=8");
    r.typed("0,-300");
    CHECK(productObjects(doc, "Base1").size() == 1);
    ON_Polyline l;
    l.Append(ON_3dPoint(0, -500, 0));
    l.Append(ON_3dPoint(300, -500, 0));
    l.Append(ON_3dPoint(300, -300, 0));
    const dn::ObjectId path = doc.add(ON_PolylineCurve(l));
    const size_t before = doc.objects().size();
    CHECK(r.start("Moulding"));
    r.typed("Profile=cornice");
    r.typed("Module=10");
    r.typed("Path=" + std::to_string(path));
    r.input(dn::Input::enter());
    CHECK(!r.active());
    CHECK(doc.objects().size() == before + 2);  // the section and the solid
    bool solid = false;
    for (const dn::Object& o : doc.objects())
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) solid |= b->IsSolid();
    CHECK(solid);
    CHECK(said.find("closed solid") != std::string::npos);
    // a stack of one's own
    CHECK(r.start("Moulding"));
    r.typed("Stack=fillet:0.2,cyma_reversa:0.6,fillet:0.1:0.05,cavetto:0.8:0.05");
    r.input(dn::Input::enter());
    CHECK(productObjects(doc, "Moulding1").size() == 1);
}

TEST(arches_48a_drawings)
{
    // The construction drawings (written when DNURBS_TRACERY_OUT is set; always made, to see they are made).
    std::vector<Graph> gs;
    std::vector<Evaluation> es;
    gs.reserve(9);
    es.reserve(9);
    std::vector<SheetPanel> panels;
    double x = 0;
    for (const std::string& t : archTypes()) {
        ArchSpec s;
        s.type = t;
        auto g = archGraph(s, "a");
        gs.push_back(*g);
        es.push_back(evaluate(gs.back()));
        auto rise = archRise(s);
        char cap[96];
        std::snprintf(cap, sizeof cap, "span 100, rise %.1f", rise ? *rise : 0.0);
        panels.push_back({&gs.back(), &es.back(), t, cap, {x, 0}});
        x += 145;
    }
    const std::string sheet = sheetSvg(panels, 1.3, "Arches at one span: construction");
    CHECK(sheet.find("<svg") == 0 && sheet.find("ogee") != std::string::npos);
    writeOut("arches_48a.svg", sheet);
    // the rings
    std::vector<Graph> rg;
    std::vector<Evaluation> re;
    rg.reserve(9);
    re.reserve(9);
    std::vector<SheetPanel> rp;
    x = 0;
    for (const std::string& t : archTypes()) {
        ArchSpec s;
        s.type = t;
        s.depth = 12;
        rg.push_back(*archGraph(s, "a"));
        re.push_back(evaluate(rg.back()));
        rp.push_back({&rg.back(), &re.back(), t, "ring 12 deep", {x, 0}});
        x += 160;
    }
    writeOut("arch_rings_48a.svg", sheetSvg(rp, 1.2, "Arch rings (intrados, extrados, jambs: one closed loop each)"));
    VoluteSpec v;
    v.radius = 80;
    v.eye = 10;
    auto vg = voluteGraph(v, "v");
    const Evaluation ve = evaluate(*vg);
    writeOut("volute_48a.svg", sheetSvg({{&*vg, &ve, "Ionic volute", "3 turns, ratio 0.5 a turn, eye 10", {0, 0}}}, 3.2, "Volute: quarter circles chained tangent"));
    std::vector<Graph> mg;
    std::vector<Evaluation> me;
    mg.reserve(11);
    me.reserve(11);
    std::vector<SheetPanel> mp;
    x = 0;
    for (const std::string& p : mouldingProfiles()) {
        MouldingSpec s;
        s.profile = p;
        s.module = 10;
        mg.push_back(*mouldingGraph(s, "m"));
        me.push_back(evaluate(mg.back()));
        mp.push_back({&mg.back(), &me.back(), p, profileStack(p).size() > 40 ? "a stack" : profileStack(p), {x, 0}});
        x += (p == "cornice" || p == "base") ? 55 : 30;
    }
    writeOut("mouldings_48a.svg", sheetSvg(mp, 4.0, "Moulding sections (module 10)"));
}

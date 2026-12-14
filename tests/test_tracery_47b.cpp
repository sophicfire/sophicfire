// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47B (docs/commands/tracery.md §13): dragging tracery arcs and circles. Each hold keeps its quantity while an end
// moves (centre, third point, rise or radius, start tangent); switching holds never moves the arc; a tangent chain stays
// G1; derived circles drag with their remaining freedom (0, 1 along a locus, 2) and can let go of a relation; an end
// dropped on a meeting or touching point becomes a meet / touch step; symmetric copies follow; one undo step a drag;
// explode to NURBS is one way.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Tracery.h"
#include "core/TraceryDoc.h"
#include "core/TraceryDrag.h"
#include "testing.h"
#include "timing.h"

using namespace dn::tracery;

namespace {

constexpr double kPi = 3.14159265358979323846;

Graph graphOf(const std::string& text)
{
    std::string why;
    auto g = fromText(text, "t", &why);
    if (!g) std::printf("  graph does not read: %s\n", why.c_str());
    return g ? *g : Graph{};
}

bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }
bool nearV(Vec2 a, Vec2 b, double tol = 1e-9) { return std::hypot(a.x - b.x, a.y - b.y) <= tol; }

Value val(const Graph& g, const std::string& n)
{
    const Evaluation e = evaluate(g);
    auto v = valueIn(e, n);
    if (!v) std::printf("  no value for %s\n", n.c_str());
    return v ? *v : Value{};
}

const ProductCurve* curve(const Evaluation& e, const std::string& product, const std::string& key)
{
    const ProductResult* p = e.product(product);
    if (!p) return nullptr;
    for (const ProductCurve& c : p->curves)
        if (c.key == key) return &c;
    return nullptr;
}

Vec2 arcStart(const ProductCurve& c) { return {c.c.x + c.r * std::cos(c.a0), c.c.y + c.r * std::sin(c.a0)}; }
Vec2 arcEnd(const ProductCurve& c) { return {c.c.x + c.r * std::cos(c.a0 + c.sweep), c.c.y + c.r * std::sin(c.a0 + c.sweep)}; }
// The direction of travel at the start / end.
Vec2 dirAt(const ProductCurve& c, double ang)
{
    const double s = c.sweep > 0 ? 1 : -1;
    return {-std::sin(ang) * s, std::cos(ang) * s};
}

std::optional<Handle> handleOf(const std::vector<Handle>& hs, const std::string& id)
{
    for (const Handle& h : hs)
        if (h.id == id) return h;
    std::printf("  no handle %s (have:", id.c_str());
    for (const Handle& h : hs) std::printf(" %s", h.id.c_str());
    std::printf(")\n");
    return std::nullopt;
}

bool sameCurve(const ProductCurve& a, const ProductCurve& b, double tol = 1e-7)
{
    return nearV(a.c, b.c, tol) && near(a.r, b.r, tol) && nearV(arcStart(a), arcStart(b), tol) && nearV(arcEnd(a), arcEnd(b), tol) &&
           near(a.sweep, b.sweep, 1e-7);
}

std::string scratchDir()
{
    const char* d = std::getenv("DNURBS_TRACERY_OUT");
    return d ? d : "";
}

Graph dragged(const Graph& g, const std::string& key, const std::string& handle, Vec2 to, DragOptions o = {}, std::string* note = nullptr)
{
    std::string why;
    auto r = dragTo(g, key, handle, to, o, note, &why);
    if (!r) std::printf("  drag %s %s failed: %s\n", key.c_str(), handle.c_str(), why.c_str());
    return r ? *r : g;
}

}  // namespace

TEST(tracery_47b_centre_radius_arc)
{
    Graph g = graphOf(
        "O = point 0 0\n"
        "r = number 50\n"
        "K = circle O r\n"
        "P = polar K 0\n"
        "Q = polar K 90\n"
        "a: arc K from P to Q ccw\n");
    CHECK(holdOf(g, "a").hold == "centre");
    const Evaluation e = evaluate(g);
    const auto hs = handlesFor(g, e, "a");
    const auto q = handleOf(hs, "slide:Q");
    const auto c = handleOf(hs, "centre:K");
    const auto rad = handleOf(hs, "radius:K");
    CHECK(q && c && rad && q->editable && c->editable && rad->editable);
    CHECK(c && c->item == "O");
    // an end slides on the circle: the centre and radius stay
    Graph g1 = dragged(g, "a", "slide:Q", {-10, 60});
    const Value k1 = val(g1, "K"), q1 = val(g1, "Q");
    CHECK(nearV(k1.p, {0, 0}) && near(k1.r, 50));
    CHECK(near(std::hypot(q1.p.x, q1.p.y), 50, 1e-9));
    CHECK(near(std::atan2(q1.p.y, q1.p.x), std::atan2(60.0, -10.0), 1e-9));
    // the centre moves: the radius stays, the ends go with the circle
    Graph g2 = dragged(g1, "a", "centre:K", {10, 5});
    const Value k2 = val(g2, "K");
    CHECK(nearV(k2.p, {10, 5}) && near(k2.r, 50));
    CHECK(nearV(val(g2, "P").p, {60, 5}));
    // the rim: the radius, the centre stays
    const Evaluation e2 = evaluate(g2);
    const auto rim = handleOf(handlesFor(g2, e2, "a"), "radius:K");
    CHECK(rim && near(rim->value, 50));
    Graph g3 = dragged(g2, "a", "radius:K", {10 + 70, 5});
    CHECK(nearV(val(g3, "K").p, {10, 5}) && near(val(g3, "K").r, 70, 1e-9));
    CHECK(g3.item("r")->args[0] == "70");  // the root holding it
    // typed instead of dragged
    CHECK(setHandleValue(g3, "a", "radius:K", {40}));
    CHECK(near(val(g3, "K").r, 40));
}

TEST(tracery_47b_three_points_and_rise)
{
    // three points: the third point stays while an end moves
    Graph g = graphOf(
        "A = point 0 0\nB = point 50 30\nC = point 100 0\n"
        "K = circle3 A B C\n"
        "a: arc K from A to C via:B\n");
    CHECK(holdOf(g, "a").hold == "points");
    Graph g1 = dragged(g, "a", "point:C", {120, 10});
    const Value k = val(g1, "K");
    CHECK(nearV(val(g1, "B").p, {50, 30}));
    CHECK(near(std::hypot(50 - k.p.x, 30 - k.p.y), k.r, 1e-9));
    CHECK(near(std::hypot(120 - k.p.x, 10 - k.p.y), k.r, 1e-9));
    const Evaluation e1 = evaluate(g1);
    const ProductCurve* c1 = curve(e1, "a", "a");
    CHECK(c1 && nearV(arcEnd(*c1), {120, 10}, 1e-9));
    // the arc runs through B (via): B's angle lies inside the sweep
    if (c1) {
        double ab = std::atan2(30 - c1->c.y, 50 - c1->c.x) - c1->a0;
        ab = std::remainder(ab, 2 * kPi);
        CHECK(c1->sweep > 0 ? (std::fmod(ab + 2 * kPi, 2 * kPi) < c1->sweep) : (std::fmod(-ab + 2 * kPi, 2 * kPi) < -c1->sweep));
    }

    // ends and rise: r = (c^2/4 + h^2) / 2h; dragging an end keeps h
    Graph r = graphOf(
        "A = point 0 0\nC = point 100 0\n"
        "H = apex A C 30\n"
        "K = circle3 A H C\n"
        "a: arc K from A to C via:H\n");
    CHECK(holdOf(r, "a").hold == "rise");
    CHECK(near(val(r, "K").r, (100.0 * 100 / 4 + 900) / 60, 1e-9));
    Graph r1 = dragged(r, "a", "point:C", {120, 0});
    CHECK(near(val(r1, "K").r, (120.0 * 120 / 4 + 900) / 60, 1e-9));  // 75
    CHECK(r1.item("H")->args[2] == "30");
    // the rise grip past half the chord: the greater arc
    Graph r2 = dragged(r1, "a", "rise:H", {60, 80});
    CHECK(near(val(r2, "K").r, (3600.0 + 6400) / 160, 1e-9));
    const Evaluation e2 = evaluate(r2);
    const ProductCurve* big = curve(e2, "a", "a");
    CHECK(big && std::fabs(big->sweep) > kPi);
    // switched to its radius (nothing moves), dragging an end keeps r
    const ProductCurve before = *curve(evaluate(r1), "a", "a");
    std::string why;
    CHECK(switchHold(r1, "a", "radius", &why));
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    CHECK(holdOf(r1, "a").hold == "radius");
    CHECK(sameCurve(*curve(evaluate(r1), "a", "a"), before));
    Graph r3 = dragged(r1, "a", "point:C", {140, 0});
    CHECK(near(val(r3, "K").r, 75, 1e-9));
    const Value h3 = val(r3, "H");
    CHECK(near(h3.p.y, 75 - std::sqrt(75.0 * 75 - 70 * 70), 1e-9));
    // the rise grip in radius hold: the radius changes, the ends stay
    Graph r4 = dragged(r3, "a", "rise:H", {70, 40});
    CHECK(near(val(r4, "K").r, (140.0 * 140 / 4 + 1600) / 80, 1e-9));
    CHECK(nearV(val(r4, "C").p, {140, 0}));
}

TEST(tracery_47b_switch_holds_never_moves)
{
    Graph g = graphOf(
        "A = point 0 0\nC = point 100 20\n"
        "H = apex A C -25\n"
        "K = circle3 A H C\n"
        "a: arc K from A to C via:H offsets -2,2\n");
    const ProductCurve start = *curve(evaluate(g), "a", "a");
    // round all the holds, twice, and back
    const std::vector<std::string> order = {"radius", "tangent", "centre", "points", "rise", "centre", "tangent", "points", "radius", "rise"};
    for (const std::string& h : order) {
        std::string why;
        const bool ok = switchHold(g, "a", h, &why);
        if (!ok) std::printf("  switch to %s: %s\n", h.c_str(), why.c_str());
        CHECK(ok);
        CHECK(holdOf(g, "a").hold == h);
        const Evaluation e = evaluate(g);
        const ProductCurve* c = curve(e, "a", "a");
        CHECK(c && sameCurve(*c, start));
        CHECK(e.product("a")->curves.size() == 3);
        CHECK(validate(g).empty());
    }
    // nextHold cycles
    CHECK(!nextHold(g, "a").empty());
    // no leftover helpers: one hold's helpers at a time
    int helpers = 0;
    for (const Item& it : g.items) helpers += it.name.rfind("K_", 0) == 0 ? 1 : 0;
    CHECK(helpers == 1);  // K_h (rise)
    // each hold's handles
    const Evaluation e = evaluate(g);
    CHECK(handleOf(handlesFor(g, e, "a"), "rise:K_h"));
    CHECK(switchHold(g, "a", "tangent"));
    CHECK(handleOf(handlesFor(g, evaluate(g), "a"), "turn:K_t"));
    CHECK(switchHold(g, "a", "centre"));
    CHECK(handleOf(handlesFor(g, evaluate(g), "a"), "slide:A"));
    // a derived arc cannot switch
    auto tre = example("trefoil");
    std::string why;
    CHECK(tre && !switchHold(*tre, "foil", "rise", &why) && !why.empty());
}

TEST(tracery_47b_tangent_chain_g1)
{
    Graph g;
    g.name = "c";
    std::string why;
    CHECK(addChain(g, "c", {0, 0}, 0, {{100, 50}, {200, 0}, {260, 80}}, &why));
    auto g1check = [&](const Graph& gr, double startDeg) {
        const Evaluation e = evaluate(gr);
        CHECK(e.ok());
        for (int i = 0; i < 3; ++i) CHECK(curve(e, "c" + std::to_string(i), "c" + std::to_string(i)));
        const ProductCurve* c0 = curve(e, "c0", "c0");
        if (c0) {
            const Vec2 d = dirAt(*c0, c0->a0);
            CHECK(near(std::atan2(d.y, d.x) * 180 / kPi, startDeg, 1e-7));
        }
        for (int i = 0; i + 1 < 3; ++i) {
            const ProductCurve* a = curve(e, "c" + std::to_string(i), "c" + std::to_string(i));
            const ProductCurve* b = curve(e, "c" + std::to_string(i + 1), "c" + std::to_string(i + 1));
            if (!a || !b) continue;
            CHECK(nearV(arcEnd(*a), arcStart(*b), 1e-9));  // G0
            CHECK(nearV(dirAt(*a, a->a0 + a->sweep), dirAt(*b, b->a0), 1e-9));  // G1
        }
    };
    g1check(g, 0);
    CHECK(holdOf(g, "c1").hold == "tangent");
    // the shared end dragged: both neighbours change, still G1, the start tangent kept
    Graph a = dragged(g, "c1", "point:c_p2", {210, 40});
    CHECK(nearV(val(a, "c_p2").p, {210, 40}));
    g1check(a, 0);
    // the start direction turned
    const Evaluation ea = evaluate(a);
    const auto t0 = handleOf(handlesFor(a, ea, "c0"), "turn:c_t0");
    CHECK(t0 && t0->editable);
    Graph b = dragged(a, "c0", "turn:c_t0", {10, 10});
    g1check(b, 45);
    // a later arc's start direction follows the one before: not its own to turn
    const auto t1 = handleOf(handlesFor(b, evaluate(b), "c1"), "turn:c_t1");
    CHECK(t1 && !t1->editable && t1->why.find("G1") != std::string::npos);
    // the second arc switched to its rise and back to tangent: it chains on again (arcend), G1 kept
    CHECK(switchHold(b, "c1", "rise", &why));
    CHECK(switchHold(b, "c1", "tangent", &why));
    CHECK(b.item("c_k1")->op == "arcto" && b.item("c_k1")->args[1] == "c_t1");  // the chain's own direction taken again
    Graph c = dragged(b, "c1", "point:c_p2", {230, 20});
    g1check(c, 45);
    if (!scratchDir().empty()) std::ofstream(scratchDir() + "/chain.svg") << drawingSvg(c, evaluate(c), 800);
}

TEST(tracery_47b_freedom_and_release)
{
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    const Evaluation e = evaluate(*g);
    const auto hs = handlesFor(*g, e, "foil");
    const auto f = handleOf(hs, "centre:F");
    CHECK(f && f->dof == 0 && !f->editable && f->why.find("Outer, M1 and M2") != std::string::npos);
    CHECK(f && f->touches.size() == 3);
    // what it is made from can be dragged: the outer circle (one step up)
    const auto outer = handleOf(hs, "radius:Outer");
    CHECK(outer && outer->editable && outer->upstream);
    CHECK(handleOf(hs, "fixed:T") && handleOf(hs, "fixed:T'"));  // the ends: where the foils touch
    CHECK(freedomOf(*g, "F") == 0 && freedomOf(*g, "Outer") == 3);
    {
        Drag d(*g, "foil", "centre:F", f->at);
        CHECK(!d.ok() && d.why().find("determined by") != std::string::npos);
    }
    // let go of M2: one freedom left, the centre runs along a locus; still inside Outer and touching M1
    const Value f0 = val(*g, "F");
    DragOptions o;
    o.release = "M2";
    Drag d(*g, "foil", "centre:F", f0.p, o);
    CHECK(d.ok());
    if (!d.ok()) std::printf("  %s\n", d.why().c_str());
    CHECK(d.handle().dof == 1);
    CHECK(d.move({f0.p.x - 8, f0.p.y - 10}));
    const Value f1 = *valueIn(d.eval(), "F");
    const Value outerV = *valueIn(d.eval(), "Outer"), m1 = *valueIn(d.eval(), "M1"), m2 = *valueIn(d.eval(), "M2");
    CHECK(!nearV(f1.p, f0.p, 1e-3));
    CHECK(near(std::hypot(f1.p.x - outerV.p.x, f1.p.y - outerV.p.y) + f1.r, outerV.r, 1e-6));  // inside, touching
    CHECK(near(std::fabs(m1.dir.x * (f1.p.y - m1.p.y) - m1.dir.y * (f1.p.x - m1.p.x)), f1.r, 1e-6));  // touching M1
    CHECK(!near(std::fabs(m2.dir.x * (f1.p.y - m2.p.y) - m2.dir.y * (f1.p.x - m2.p.x)), f1.r, 1e-3));  // not M2 any more
    bool locus = false, released = false, touch = false;
    for (const Marker& m : d.markers()) {
        locus = locus || (m.kind == "locus" && !m.paths.empty() && m.paths[0].size() > 10);
        released = released || (m.kind == "released" && m.text == "M2");
        touch = touch || (m.kind == "touch" && m.text == "M1");
    }
    CHECK(locus && released && touch);
    // the copies follow: Fs.1 is F turned a third
    const Value fs1 = *valueIn(d.eval(), "Fs.1");
    const double t = 2 * kPi / 3;
    CHECK(nearV(fs1.p, {f1.p.x * std::cos(t) - f1.p.y * std::sin(t), f1.p.x * std::sin(t) + f1.p.y * std::cos(t)}, 1e-9));
    std::string note;
    Graph out = d.finish(&note);
    CHECK(out.item("F")->op == "tangent" && out.item("F")->args.size() == 3 && out.item("F")->args[1] == "M1");
    CHECK(note.find("let go of M2") != std::string::npos);
    // dragged back to where it touched M2: the relation comes back
    o.release.clear();
    Drag back2(out, "foil", "centre:F", f1.p, o);
    CHECK(back2.ok() && back2.handle().dof == 1);  // the released step drags along its locus without letting go of more
    CHECK(back2.move(f0.p));
    std::string note2;
    Graph again = back2.finish(&note2);
    // dragged back along its locus: the old radius again
    CHECK(near(val(again, "F").r, f0.r, 1e-4));
    // let go of M2 but put back where it touched it: the relation comes back, the step as it was
    o.release = "*";
    Drag keep(*g, "foil", "centre:F", f0.p, o);
    CHECK(keep.ok() && !keep.released().empty());
    CHECK(keep.move({f0.p.x + 0.01, f0.p.y}));
    std::string note3;
    Graph kept = keep.finish(&note3);
    CHECK(itemLine(*kept.item("F")) == itemLine(*g->item("F")));
    CHECK(note3.find("again") != std::string::npos);

    // released for good, step by step: 0 -> 1 -> 2 -> 3 freedoms, the circle never moving
    Graph r = *g;
    CHECK(releaseRelation(r, "F", "M2"));
    CHECK(freedomOf(r, "F") == 1 && nearV(val(r, "F").p, f0.p, 1e-9));
    CHECK(releaseRelation(r, "F", "M1"));
    CHECK(freedomOf(r, "F") == 2 && r.item("F")->op == "touching" && nearV(val(r, "F").p, f0.p, 1e-9) && near(val(r, "F").r, f0.r, 1e-9));
    // two freedoms: the centre goes anywhere, the circle stays inside Outer touching it
    const Evaluation er = evaluate(r);
    const auto c2 = handleOf(handlesFor(r, er, "foil"), "centre:F");
    CHECK(c2 && c2->editable && c2->dof == 2);
    Graph r2 = dragged(r, "foil", "centre:F", {5, 40});
    const Value fr = val(r2, "F");
    CHECK(nearV(fr.p, {5, 40}) && near(std::hypot(5, 40) + fr.r, 100, 1e-9));
    CHECK(releaseRelation(r2, "F", "Outer"));
    CHECK(r2.item("F")->op == "circle" && freedomOf(r2, "F") == 3);
}

TEST(tracery_47b_one_freedom_locus)
{
    Graph g = graphOf(
        "O = point 0 0\n"
        "Outer = circle O 100\n"
        "M = line O 90\n"
        "F = tangent Outer M 30 in:Outer right:M up\n"
        "f: circle F\n");
    const Value f0 = val(g, "F");
    CHECK(near(f0.r, 30) && near(f0.p.x, 30, 1e-9));
    // the centre dragged sideways: it stays on its locus (touching both), its radius changes
    Drag d(g, "f", "centre:F", f0.p);
    CHECK(d.ok() && d.handle().dof == 1);
    CHECK(d.move({48, 10}));
    const Value f1 = *valueIn(d.eval(), "F");
    CHECK(near(f1.p.x, f1.r, 1e-9));                              // touching M (x = 0)
    CHECK(near(std::hypot(f1.p.x, f1.p.y) + f1.r, 100, 1e-6));   // inside Outer, touching
    CHECK(f1.r > 35);
    std::printf("  one-freedom move: %.1f us to work the graph out\n", d.evalMicros());
}

TEST(tracery_47b_snap_makes_a_relation)
{
    Graph g = graphOf(
        "A = point 0 0\nB = point 100 0\n"
        "CA = circle A 60\nCB = circle B 60\n"
        "P = point -40 -60\nQ = point 40 -90\n"
        "H = apex P Q 10\n"
        "K = circle3 P H Q\n"
        "a: arc K from P to Q via:H\n"
        "ca: circle CA\n");
    const double top = std::sqrt(60.0 * 60 - 50 * 50);
    // dropped near where CA and CB meet above: P becomes that meeting point, with a rule for the upper one
    DragOptions o;
    o.snapRadius = 3;
    Drag d(g, "a", "point:P", val(g, "P").p, o);
    CHECK(d.ok());
    CHECK(d.move({50.8, top - 1.1}));
    CHECK(d.snapLine().find("P = meet CA CB") == 0);
    bool snapMark = false;
    for (const Marker& m : d.markers()) snapMark = snapMark || m.kind == "snap";
    CHECK(snapMark);
    std::string note;
    Graph s = d.finish(&note);
    CHECK(s.item("P")->op == "meet" && s.item("P")->rules.size() == 1);
    CHECK(note.find("meet") != std::string::npos);
    CHECK(validate(s).empty() && s.indexOf("P") > s.indexOf("CB"));
    CHECK(nearV(val(s, "P").p, {50, top}, 1e-9));
    // it is a relation now: CA grows, P follows the meeting point, the arc's end with it
    CHECK(putLine(s, "CA = circle A 70"));
    const double x = (100.0 * 100 + 70 * 70 - 60 * 60) / 200;
    CHECK(nearV(val(s, "P").p, {x, std::sqrt(70.0 * 70 - x * x)}, 1e-9));
    const Evaluation es = evaluate(s);
    const ProductCurve* c = curve(es, "a", "a");
    CHECK(c && nearV(arcStart(*c), {x, std::sqrt(70.0 * 70 - x * x)}, 1e-9));
    // far from anything: no snap, P stays a free point
    Graph f = dragged(g, "a", "point:P", {-20, -40}, o);
    CHECK(f.item("P")->op == "point");
    // Shift (no snapping): no relation even when near
    DragOptions off = o;
    off.snap = false;
    Graph n = dragged(g, "a", "point:P", {50.5, top}, off);
    CHECK(n.item("P")->op == "point");

    // a touching point: two circles touching
    Graph t = graphOf(
        "A = point 0 0\nE = point 50 0\n"
        "C1 = circle A 30\nC2 = circle E 20\n"
        "P = point 0 -50\nQ = point 60 -60\n"
        "H = apex P Q 5\n"
        "K = circle3 P H Q\n"
        "a: arc K from P to Q via:H\n");
    Graph t1 = dragged(t, "a", "point:P", {30.4, 0.3}, o);
    CHECK(t1.item("P")->op == "touch");
    CHECK(nearV(val(t1, "P").p, {30, 0}, 1e-9));
    // an end that slides on its circle snaps only to points on that circle
    Graph cr = graphOf(
        "O = point 0 0\nK = circle O 50\n"
        "D = point 60 0\nCD = circle D 40\n"
        "P = polar K 200\nQ = polar K 300\n"
        "a: arc K from P to Q ccw\n");
    const double mx = (60.0 * 60 + 50 * 50 - 40 * 40) / 120;
    Graph c1 = dragged(cr, "a", "slide:Q", {mx + 0.5, -std::sqrt(50.0 * 50 - mx * mx) - 0.4}, o);
    CHECK(c1.item("Q")->op == "meet" && c1.item("Q")->args[0] == "K");
    CHECK(nearV(val(c1, "Q").p, {mx, -std::sqrt(50.0 * 50 - mx * mx)}, 1e-9));
}

TEST(tracery_47b_symmetric_copies_and_document)
{
    dn::Document doc;
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    g->name = "Rose";
    applyGraph(doc, *g, "Tracery test");
    const auto ids = productObjects(doc, "Rose");
    CHECK(ids.size() == 11);
    // the handles of a copy sit where that copy is
    const Evaluation e = evaluate(*g);
    const auto h0 = handleOf(handlesFor(*g, e, "foil"), "centre:F");
    const auto h1 = handleOf(handlesFor(*g, e, "foil#1"), "centre:F");
    CHECK(h0 && h1);
    if (h0 && h1) {
        const double t = 2 * kPi / 3;
        CHECK(nearV(h1->at, {h0->at.x * std::cos(t) - h0->at.y * std::sin(t), h0->at.x * std::sin(t) + h0->at.y * std::cos(t)}, 1e-9));
    }
    // dragging the outer circle's rim from a copy: every foil follows, one undo step
    const size_t undoBefore = doc.undoNames().size();
    const auto rim = handleOf(handlesFor(*g, e, "foil#2"), "radius:Outer");
    CHECK(rim);
    const Vec2 dir{rim->at.x / 100, rim->at.y / 100};
    Drag d(*g, "foil#2", "radius:Outer", rim->at);
    CHECK(d.ok());
    // frames: the graph worked out at every move
    const auto t0 = std::chrono::steady_clock::now();
    const int frames = 60;
    for (int i = 1; i <= frames; ++i) CHECK(d.move({dir.x * (100 + i), dir.y * (100 + i)}));
    const double perFrame = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / frames;
    std::printf("  rim drag: %.1f us a frame (the graph alone %.1f us)\n", perFrame, d.evalMicros());
    CHECK(perFrame < testing::loadScaled(20000));
    Graph out = d.finish();
    CHECK(out.item("R")->args[0] == "160");
    const ApplyResult a = applyGraph(doc, out, "Tracery drag");
    CHECK(a.eval.ok() && a.replaced == 11 && a.added == 0);
    CHECK(doc.undoNames().size() == undoBefore + 1);
    const double rr = 160 * std::sin(kPi / 3) / (1 + std::sin(kPi / 3));
    const Evaluation e2 = evaluate(*loadGraph(doc, "Rose"));
    for (int k = 0; k < 3; ++k) CHECK(near(valueIn(e2, "Fs." + std::to_string(k))->r, rr, 1e-9));
    CHECK(doc.undo());
    CHECK(loadGraph(doc, "Rose")->item("R")->args[0] == "100");
    CHECK(doc.redo());

    // explode: plain NURBS, the graph gone; one undo step brings it back
    const int n = explodeGraph(doc, "Rose", "Tracery explode");
    CHECK(n == 11);
    CHECK(graphNames(doc).empty() && productObjects(doc, "Rose").empty());
    CHECK(doc.find(ids[0].first) && productOf(doc, ids[0].first).first.empty());
    CHECK(doc.objects().size() == 11);
    CHECK(doc.undo());
    CHECK(graphNames(doc).size() == 1 && productObjects(doc, "Rose").size() == 11);
    CHECK(explodeGraph(doc, "Nothing", "x") == -1);
}

TEST(tracery_47b_command)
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
    CHECK(r.start("TraceryGraph"));
    r.typed("new Path");
    r.typed("chain c 0,0 0 100,50 200,0");
    CHECK(productObjects(doc, "Path").size() == 2);
    r.typed("handles c1");
    CHECK(said.find("point:c_p2") != std::string::npos && said.find("turn:c_t1") != std::string::npos);
    r.typed("hold c0 rise");
    CHECK(loadGraph(doc, "Path")->item("c_k0")->op == "circle3");
    r.typed("hold c0 tangent");
    r.typed("drag c1 point:c_p2 210,40");
    auto g = loadGraph(doc, "Path");
    CHECK(g && g->item("c_p2")->args[0] == "210" && g->item("c_p2")->args[1] == "40");
    r.typed("value c0 turn:c_t0 30");
    g = loadGraph(doc, "Path");
    CHECK(g && g->item("c_t0") && g->item("c_t0")->args[1] == "30" && !g->item("c_k0_t"));
    r.input(dn::Input::enter());
    CHECK(!r.active());
    // the whole run: one undo step
    CHECK(doc.undo() && graphNames(doc).empty());
    CHECK(doc.redo() && productObjects(doc, "Path").size() == 2);
    // explode, typed
    CHECK(r.start("TraceryGraph"));
    r.typed("explode Path");
    r.input(dn::Input::enter());
    CHECK(graphNames(doc).empty() && doc.objects().size() == 2);
}

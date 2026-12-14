// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47A (docs/commands/tracery.md): the construction step graph: every step, every branch rule, failure and
// recovery (a parameter sweep that crosses a failure and comes back without a branch flipping), the text and JSON forms,
// the document (undo, redo, 3dm), the TraceryGraph command, exact rational arcs.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Tracery.h"
#include "core/TraceryDoc.h"
#include "core/nodes/Json.h"
#include "testing.h"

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

const ItemResult& res(const Evaluation& e, const std::string& n)
{
    static ItemResult none;
    const ItemResult* r = e.item(n);
    if (!r) std::printf("  no result for %s\n", n.c_str());
    return r ? *r : none;
}

bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }
bool nearP(const Value& v, double x, double y, double tol = 1e-9) { return near(v.p.x, x, tol) && near(v.p.y, y, tol); }
bool ok(const Evaluation& e, const std::string& n) { return res(e, n).status == Status::Ok; }

// Evaluates and keeps `last` as the document does.
Evaluation step(Graph& g)
{
    Evaluation e = evaluate(g);
    g.last = e.last;
    return e;
}

std::string scratchDir()
{
    const char* d = std::getenv("DNURBS_TRACERY_OUT");
    return d ? d : "";
}

}  // namespace

TEST(tracery_47a_basic_steps)
{
    Graph g = graphOf(
        "a = number 3\n"
        "b = expr a*2+1\n"
        "P = point 0 0\n"
        "Q = xy 10 0\n"
        "M = mid P Q\n"
        "D = divide P Q 1/5\n"
        "L = line P Q\n"
        "L2 = line P 90\n"
        "N = perp L M\n"
        "K = parallel L D\n"
        "E = polar P 10 90\n"
        "C = circle P 5\n"
        "C2 = circle P E\n"
        "F = polar C 180\n"
        "Z = center C\n"
        "B1 = bisector Q P E\n"
        "B2 = bisector L L2\n"
        "Md = mediator P Q\n"
        "C3 = circle3 P Q E\n"
        "Oc = offset C 2\n"
        "Ol = offset L 3\n"
        "Mi = mirror E L\n"
        "Ro = rotate Q P 90\n"
        "Sc = scale C Q 2\n"
        "Ar = array Q P 4\n");
    const Evaluation e = evaluate(g);
    CHECK(e.ok());
    CHECK(near(res(e, "b").value.number, 7));
    CHECK(nearP(res(e, "M").value, 5, 0));
    CHECK(nearP(res(e, "D").value, 2, 0));
    CHECK(res(e, "L").value.kind == Value::Kind::Line && near(res(e, "L").value.dir.x, 1));
    CHECK(near(res(e, "L2").value.dir.y, 1));
    CHECK(near(res(e, "N").value.dir.y, 1) && nearP(res(e, "N").value, 5, 0));
    CHECK(near(res(e, "K").value.dir.x, 1) && nearP(res(e, "K").value, 2, 0));
    CHECK(nearP(res(e, "E").value, 0, 10));
    CHECK(near(res(e, "C").value.r, 5));
    CHECK(near(res(e, "C2").value.r, 10));
    CHECK(nearP(res(e, "F").value, -5, 0));
    CHECK(nearP(res(e, "Z").value, 0, 0));
    CHECK(near(res(e, "B1").value.dir.x, std::sqrt(0.5)) && near(res(e, "B1").value.dir.y, std::sqrt(0.5)));
    CHECK(near(res(e, "B2").value.dir.x, std::sqrt(0.5)) && near(res(e, "B2").value.dir.y, std::sqrt(0.5)));
    CHECK(nearP(res(e, "Md").value, 5, 0) && near(res(e, "Md").value.dir.y, 1));
    CHECK(nearP(res(e, "C3").value, 5, 5) && near(res(e, "C3").value.r, std::sqrt(50.0)));
    CHECK(near(res(e, "Oc").value.r, 7));
    CHECK(nearP(res(e, "Ol").value, 0, 3));
    CHECK(nearP(res(e, "Mi").value, 0, -10));
    CHECK(nearP(res(e, "Ro").value, 0, 10));
    CHECK(nearP(res(e, "Sc").value, -10, 0) && near(res(e, "Sc").value.r, 10));
    CHECK(res(e, "Ar").entries.size() == 4);
    if (res(e, "Ar").entries.size() == 4) {
        CHECK(nearP(res(e, "Ar").entries[1], 0, 10));
        CHECK(nearP(res(e, "Ar").entries[2], -10, 0));
    }
}

TEST(tracery_47a_meet_touch)
{
    Graph g = graphOf(
        "A = point 0 0\nB = point 6 0\n"
        "CA = circle A 5\nCB = circle B 5\n"
        "X = line A B\n"
        "Up = meet CA CB up\nDn = meet CA CB down\n"
        "Lf = meet CA X left\nRt = meet CA X right\n"
        "V = line B 90\nLL = meet X V\n"
        "T1 = circle B 1\nTo = touch CA T1\n"          // internal: B is 6 from A, 5 + 1 = 6 -> external
        "Big = circle A 10\nTi = touch Big T1\n"       // T1 at distance 6, 10 - 1 = 9: no
        "TL = line B 90\nTc = circle A 6\nTt = touch Tc TL\n");
    const Evaluation e = evaluate(g);
    CHECK(nearP(res(e, "Up").value, 3, 4));
    CHECK(nearP(res(e, "Dn").value, 3, -4));
    CHECK(nearP(res(e, "Lf").value, -5, 0));
    CHECK(nearP(res(e, "Rt").value, 5, 0));
    CHECK(nearP(res(e, "LL").value, 6, 0));
    CHECK(ok(e, "To") && nearP(res(e, "To").value, 5, 0));
    CHECK(res(e, "Ti").status == Status::Failed);
    CHECK(ok(e, "Tt") && nearP(res(e, "Tt").value, 6, 0));
    CHECK(res(e, "Up").solutions == 2 && res(e, "Up").choice.find("up") != std::string::npos);
    // internal touch: circle of radius 2 inside CA at distance 3 (5 - 2 = 3)
    Graph h = graphOf("A = point 0 0\nCA = circle A 5\nB = point 3 0\nCi = circle B 2\nT = touch CA Ci\nT2 = touch Ci CA\n");
    const Evaluation f = evaluate(h);
    CHECK(nearP(res(f, "T").value, 5, 0));
    CHECK(nearP(res(f, "T2").value, 5, 0));
}

TEST(tracery_47a_branch_rules)
{
    // two meeting points (3, 4) and (3, -4); each rule picks one
    const std::string base = "A = point 0 0\nB = point 6 0\nCA = circle A 5\nCB = circle B 5\nX = line A B\nXr = line B A\n"
                             "H = point 3 10\nS = point 3 -1\nBig = circle H 9\n";
    struct Case {
        const char* rules;
        double y;
    };
    const Case cases[] = {{"near:H", 4}, {"far:H", -4}, {"left:X", 4}, {"right:X", -4}, {"left:Xr", -4},
                          {"inside:Big", 4}, {"outside:Big", -4}, {"in:Big", 4}, {"out:Big", -4}, {"up", 4}, {"down", -4},
                          {"near:S", -4}};
    for (const Case& c : cases) {
        Graph g = graphOf(base + "P = meet CA CB " + c.rules + "\n");
        const Evaluation e = evaluate(g);
        const bool good = ok(e, "P") && nearP(res(e, "P").value, 3, c.y);
        if (!good) std::printf("  rule %s gave status %s\n", c.rules, statusName(res(e, "P").status));
        CHECK(good);
        CHECK(!res(e, "P").ambiguous);
    }
    // left / right (bare): the meeting points of a circle and a horizontal line
    {
        Graph g = graphOf("A = point 0 0\nC = circle A 5\nX = line A 0\nP = meet C X left\nQ = meet C X right\n");
        const Evaluation e = evaluate(g);
        CHECK(nearP(res(e, "P").value, -5, 0) && nearP(res(e, "Q").value, 5, 0));
    }
    // a filter nothing satisfies: failed, saying which rule
    {
        Graph g = graphOf(base + "Far = point 100 100\nFarC = circle Far 1\nP = meet CA CB inside:FarC\n");
        const Evaluation e = evaluate(g);
        CHECK(res(e, "P").status == Status::Failed && res(e, "P").why.find("inside:FarC") != std::string::npos);
    }
    // every rule holds, also after a sorter left one: up gives (3, 4), which is not outside Big
    {
        Graph g = graphOf(base + "P = meet CA CB up outside:Big\n");
        CHECK(res(evaluate(g), "P").status == Status::Failed);
    }
    // no rule: ambiguous, the leftmost (then lowest) taken, and said
    {
        Graph g = graphOf(base + "P = meet CA CB\n");
        const Evaluation e = evaluate(g);
        CHECK(ok(e, "P") && res(e, "P").ambiguous && nearP(res(e, "P").value, 3, -4));
        // with a last value near the upper one, that one is kept (continuity)
        g.last["P"] = Value::point({3.1, 3.9});
        const Evaluation f = evaluate(g);
        CHECK(nearP(res(f, "P").value, 3, 4));
    }
    // a rule on a name not before the step is an error found by validate
    {
        std::string why;
        CHECK(!fromText(base + "P = meet CA CB near:Q\nQ = point 0 0\n", "t", &why));
        CHECK(why.find("comes later") != std::string::npos);
    }
}

TEST(tracery_47a_apollonius)
{
    // three equal circles apart: eight tangent circles
    Graph g = graphOf(
        "A = point 0 0\nB = point 6 0\nC = point 3 5\n"
        "CA = circle A 1\nCB = circle B 1\nCC = circle C 1\n"
        "G = point 3 1.9\n"
        "S = tangent CA CB CC out:CA out:CB out:CC small\n"   // the small one between them
        "L = tangent CA CB CC around:CA around:CB around:CC\n"  // the one around them all
        "M = tangent CA CB CC in:CA\n"                        // inside one of them: none
        "N = tangent CA CB CC out:CA out:CB around:CC\n");
    const Evaluation e = evaluate(g);
    CHECK(res(e, "S").solutions == 8);
    const Value s = res(e, "S").value;
    auto tangentOut = [](const Value& c, double cx, double cy, double r) { return near(std::hypot(c.p.x - cx, c.p.y - cy), c.r + r, 1e-7); };
    auto tangentAround = [](const Value& c, double cx, double cy, double r) { return near(std::hypot(c.p.x - cx, c.p.y - cy), c.r - r, 1e-7); };
    CHECK(ok(e, "S") && tangentOut(s, 0, 0, 1) && tangentOut(s, 6, 0, 1) && tangentOut(s, 3, 5, 1));
    const Value l = res(e, "L").value;
    CHECK(ok(e, "L") && tangentAround(l, 0, 0, 1) && tangentAround(l, 6, 0, 1) && tangentAround(l, 3, 5, 1));
    CHECK(near(s.p.x, 3, 1e-9) && near(l.p.x, 3, 1e-9) && near(s.p.y, l.p.y, 1e-9));  // the circumcentre of A B C
    CHECK(res(e, "M").status == Status::Failed);
    const Value n = res(e, "N").value;
    CHECK(ok(e, "N") && tangentOut(n, 0, 0, 1) && tangentOut(n, 6, 0, 1) && tangentAround(n, 3, 5, 1));
    // three lines (an equilateral triangle): the incircle and three excircles
    Graph t = graphOf(
        "A = point 0 0\nB = point 2 0\nC = point 1 1.7320508075688772\n"
        "AB = line A B\nBC = line B C\nCA = line C A\n"
        "G = point 1 0.5773502691896257\n"
        "I = tangent AB BC CA near:G\n"
        "E = tangent AB BC CA right:AB\n");
    const Evaluation te = evaluate(t);
    CHECK(res(te, "I").solutions == 4);
    CHECK(nearP(res(te, "I").value, 1, 0.5773502691896257, 1e-9) && near(res(te, "I").value.r, 0.5773502691896257, 1e-9));
    CHECK(ok(te, "E") && res(te, "E").value.p.y < 0 && near(res(te, "E").value.r, std::sqrt(3.0), 1e-9));
    // three points: the circle through them
    Graph p = graphOf("A = point 0 0\nB = point 4 0\nC = point 0 3\nK = tangent A B C\n");
    const Evaluation pe = evaluate(p);
    CHECK(res(pe, "K").solutions == 1 && nearP(res(pe, "K").value, 2, 1.5) && near(res(pe, "K").value.r, 2.5));
    // a circle, a line and a point
    Graph m = graphOf("O = point 0 0\nC = circle O 2\nY = point 0 -5\nX = line Y 0\nP = point 4 -3\n"
                      "K = tangent C X P out:C left:X small\n");
    const Evaluation me = evaluate(m);
    const Value k = res(me, "K").value;
    CHECK(ok(me, "K"));
    CHECK(near(std::hypot(k.p.x, k.p.y), k.r + 2, 1e-7));  // touches C outside
    CHECK(near(k.p.y + 5, k.r, 1e-7));                      // touches the line, above it
    CHECK(near(std::hypot(k.p.x - 4, k.p.y + 3), k.r, 1e-7));  // through P
    // two objects and a radius
    Graph r = graphOf("O = point 0 0\nC = circle O 5\nX = line O 0\nH = point 0 10\n"
                      "K = tangent C X 1 out:C left:X near:H\nJ = tangent C X 1 in:C left:X large\n");
    const Evaluation re = evaluate(r);
    CHECK(ok(re, "K") && near(res(re, "K").value.r, 1) && near(res(re, "K").value.p.y, 1) && near(std::hypot(res(re, "K").value.p.x, 1), 6));
    CHECK(ok(re, "J") && near(res(re, "J").value.p.y, 1) && near(std::hypot(res(re, "J").value.p.x, 1), 4));
}

TEST(tracery_47a_trefoil)
{
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    Evaluation e = step(*g);
    CHECK(e.ok());
    if (!e.ok()) std::printf("%s", report(*g, e).c_str());
    const double R = 100, rr = R * std::sin(kPi / 3) / (1 + std::sin(kPi / 3));
    CHECK(near(res(e, "F").value.r, rr, 1e-9));
    CHECK(nearP(res(e, "F").value, 0, R - rr, 1e-9));
    CHECK(res(e, "Fs").entries.size() == 3);
    const ProductResult* foil = e.product("foil");
    CHECK(foil && foil->status == Status::Ok && foil->curves.size() == 9);  // 3 foils x (centre + 2 offsets)
    if (foil && !foil->curves.empty()) {
        const ProductCurve& c = foil->curves[0];
        CHECK(near(std::fabs(c.sweep), 300 * kPi / 180, 1e-9));  // the outer 300 degrees of each foil
        // exact rational arc: every point of the NURBS lies on the circle
        const ON_NurbsCurve nc = toNurbs(*g, c);
        CHECK(nc.IsRational() && nc.Degree() == 2);
        double worst = 0;
        for (int i = 0; i <= 200; ++i) {
            const double t = nc.Domain().ParameterAt(i / 200.0);
            const ON_3dPoint p = nc.PointAt(t);
            worst = std::max(worst, std::fabs(std::hypot(p.x - c.c.x, p.y - c.c.y) - c.r));
        }
        CHECK(worst < 1e-11);
        // the arc runs from T' to T
        const Value& Tp = res(e, "T'").value;
        const Value& T = res(e, "T").value;
        const ON_3dPoint s = nc.PointAtStart(), en = nc.PointAtEnd();
        CHECK(near(s.x, Tp.p.x, 1e-9) && near(s.y, Tp.p.y, 1e-9) && near(en.x, T.p.x, 1e-9) && near(en.y, T.p.y, 1e-9));
    }
    // n = 4..8 foils: r = R·sin(π/n)/(1+sin(π/n))
    for (int n = 4; n <= 8; ++n) {
        CHECK(setRoot(*g, "n", std::to_string(n)));
        e = step(*g);
        CHECK(e.ok() && near(res(e, "F").value.r, R * std::sin(kPi / n) / (1 + std::sin(kPi / n)), 1e-9));
        CHECK(e.product("foil")->curves.size() == size_t(3 * n));
    }
    // the drawing
    CHECK(setRoot(*g, "n", "3"));
    e = step(*g);
    const std::string svg = drawingSvg(*g, e, 900);
    CHECK(svg.find("<svg") == 0 && svg.find("<path") != std::string::npos && svg.find(">T'<") != std::string::npos);
    if (!scratchDir().empty()) {
        std::ofstream(scratchDir() + "/trefoil.svg") << svg;
        std::ofstream(scratchDir() + "/trefoil_clean.svg") << drawingSvg(*g, e, 900, false);
        auto p = example("pointed");
        if (p) std::ofstream(scratchDir() + "/pointed.svg") << drawingSvg(*p, evaluate(*p), 700);
        auto f = example("foils");
        if (f) std::ofstream(scratchDir() + "/foils6.svg") << drawingSvg(*f, evaluate(*f), 900);
    }
}

TEST(tracery_47a_failure_and_recovery_sweep)
{
    // Two circles meet above the line between their centres; CA's radius swept down past where they part and back.
    Graph g = graphOf(
        "r = number 60\n"
        "A = point 0 0\nB = point 100 0\n"
        "CA = circle A r\nCB = circle B 60\n"
        "X = line A B\n"
        "P = meet CA CB left:X\n"         // above
        "Q = mirror P X\n"
        "CP = circle P 10\n"
        "ring: circle CP\n"
        "arcA: arc CA from Q to P ccw\n");
    std::vector<double> rs;
    for (double r = 60; r >= 30; r -= 2.5) rs.push_back(r);
    for (double r = 30; r <= 60; r += 2.5) rs.push_back(r);
    bool flipped = false, sawFail = false, recovered = false, staleKept = true;
    Value lastGoodP;
    for (double r : rs) {
        CHECK(setRoot(g, "r", std::to_string(r)));
        const Evaluation e = step(g);
        const ItemResult& p = res(e, "P");
        if (r < 40 + 1e-9) {  // at 40 the circles only touch, on X: not left of it
            sawFail = sawFail || p.status == Status::Failed;
            CHECK(p.status == Status::Failed && e.firstFailure == "P");
            // apart: they do not meet; touching (r = 40): the one point is on X, not left of it
            CHECK(p.why.find(r < 40 - 1e-9 ? "do not meet" : "left:X") != std::string::npos);
            CHECK(res(e, "Q").status == Status::Blocked && res(e, "Q").blockedBy == "P");
            CHECK(res(e, "CP").status == Status::Blocked);
            // the last valid result kept
            staleKept = staleKept && p.stale && nearP(p.value, lastGoodP.p.x, lastGoodP.p.y, 1e-12);
            CHECK(e.product("ring")->status == Status::Blocked && e.product("ring")->curves.empty());
            CHECK(e.product("arcA")->status == Status::Blocked);
            CHECK(ok(e, "CA"));  // upstream unharmed
        } else {
            CHECK(p.status == Status::Ok && !p.stale);
            if (p.value.p.y <= 0) flipped = true;
            if (sawFail) recovered = true;
            lastGoodP = p.value;
            CHECK(res(e, "Q").value.p.y < 0);
            CHECK(e.product("arcA")->status == Status::Ok && e.product("arcA")->curves.size() == 1);
            // arcA runs anticlockwise from Q (below) to P (above): through the right side of CA
            if (!e.product("arcA")->curves.empty()) {
                const ProductCurve& c = e.product("arcA")->curves[0];
                CHECK(c.sweep > 0 && c.sweep < kPi + 1e-9);
            }
        }
    }
    CHECK(sawFail && recovered && !flipped && staleKept);

    // A circle of a given radius tangent outside two circles, above the line of their centres; the second circle moved
    // away until no such circle fits (D > 30) and back.
    Graph t = graphOf(
        "D = number 20\n"
        "O = point 0 0\nC1 = circle O 10\n"
        "Q = xy D 0\nC2 = circle Q 10\n"
        "X = line O Q\n"
        "K = tangent C1 C2 5 out:C1 out:C2 left:X\n"
        "k: circle K\n");
    bool tflip = false, tfail = false, tback = false;
    for (double d : {20.0, 25.0, 29.0, 31.0, 40.0, 60.0, 40.0, 29.5, 22.0, 20.0}) {
        CHECK(setRoot(t, "D", std::to_string(d)));
        const Evaluation e = step(t);
        const ItemResult& k = res(e, "K");
        if (d > 30) {
            CHECK(k.status == Status::Failed && k.stale && e.product("k")->status == Status::Blocked);
            tfail = true;
            continue;
        }
        CHECK(k.status == Status::Ok && !k.ambiguous);
        if (tfail) tback = true;
        if (k.value.p.y <= 0) tflip = true;
        CHECK(near(std::hypot(k.value.p.x, k.value.p.y), 15, 1e-9) && near(std::hypot(k.value.p.x - d, k.value.p.y), 15, 1e-9));
    }
    CHECK(tfail && tback && !tflip);
}

TEST(tracery_47a_products)
{
    Graph g = graphOf(
        "O = point 0 0\nC = circle O 10\nA = polar C 0\nB = polar C 90\nAx = line O B\n"
        "s: arc C from A to B short offsets -1,1\n"
        "l: arc C from A to B long\n"
        "w: arc C from A to B cw\n"
        "full: circle C\n"
        "seg: segment A B offsets 2 nocentre\n"
        "arr: arc C from A to B array O 4\n"
        "mir: arc C from A to B short mirror Ax\n");
    const Evaluation e = evaluate(g);
    const auto* s = e.product("s");
    CHECK(s && s->curves.size() == 3 && near(s->curves[0].sweep, kPi / 2) && near(s->curves[1].r, 9) && near(s->curves[2].r, 11));
    CHECK(s && s->curves[1].key == "s/o1");
    CHECK(near(e.product("l")->curves[0].sweep, -3 * kPi / 2));
    CHECK(near(e.product("w")->curves[0].sweep, -3 * kPi / 2));
    CHECK(e.product("full")->curves[0].full);
    const auto* seg = e.product("seg");
    CHECK(seg && seg->curves.size() == 1 && seg->curves[0].key == "seg/o1");
    // A (10,0) to B (0,10): the left normal of AB is (-1,-1)/√2
    CHECK(seg && near(seg->curves[0].p0.x, 10 - std::sqrt(2.0)) && near(seg->curves[0].p0.y, -std::sqrt(2.0)));
    CHECK(e.product("arr")->curves.size() == 4 && e.product("arr")->curves[2].key == "arr#2");
    const auto* m = e.product("mir");
    CHECK(m && m->curves.size() == 2 && m->curves[1].key == "mir~m");
    if (m && m->curves.size() == 2) {
        // mirrored across the y axis: the copy runs from (0,10) to (-10,0)
        const ON_NurbsCurve nc = toNurbs(g, m->curves[1]);
        CHECK(near(nc.PointAtStart().x, 0, 1e-9) && near(nc.PointAtStart().y, 10, 1e-9));
        CHECK(near(nc.PointAtEnd().x, -10, 1e-9) && near(nc.PointAtEnd().y, 0, 1e-9));
    }
    // an end not on the circle: failed, nothing made
    Graph bad = graphOf("O = point 0 0\nC = circle O 10\nP = point 3 3\nA = polar C 0\nx: arc C from A to P\n");
    const Evaluation be = evaluate(bad);
    CHECK(be.product("x")->status == Status::Failed && be.product("x")->curves.empty() && be.product("x")->why.find("not on C") != std::string::npos);
    // a cw arc comes out as a NURBS running clockwise
    const ON_NurbsCurve w = toNurbs(g, e.product("w")->curves[0]);
    CHECK(near(w.PointAtStart().x, 10, 1e-9) && near(w.PointAtEnd().y, 10, 1e-9));
    const ON_3dPoint mid = w.PointAt(w.Domain().Mid());
    CHECK(mid.x < 0 && mid.y < 0);
}

TEST(tracery_47a_text_json_validate)
{
    for (const std::string& n : exampleNames()) {
        auto ex = example(n);
        CHECK(ex && evaluate(*ex).ok());
    }
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    const std::string text = toText(*g);
    auto again = fromText(text, "trefoil");
    CHECK(again && toText(*again) == text);
    step(*g);
    const std::string js = dn::json::write(toJson(*g));
    auto parsed = dn::json::parse(js);
    auto back = parsed ? fromJson(*parsed) : std::nullopt;
    CHECK(back && toText(*back) == text && back->last.size() == g->last.size());
    CHECK(back && back->last.count("Fs.2") && near(back->last.at("Fs.2").r, g->last.at("Fs.2").r, 0));
    // evaluation JSON names every item and product
    const std::string ej = dn::json::write(evaluationJson(*g, evaluate(*g)));
    CHECK(ej.find("\"F\"") != std::string::npos && ej.find("\"foil#2/o1\"") != std::string::npos);
    // problems
    std::string why;
    CHECK(!fromText("A = point 0 0\nA = point 1 1\n", "t", &why) && why.find("two items") != std::string::npos);
    CHECK(!fromText("A = frobnicate 1\n", "t", &why) && why.find("no step") != std::string::npos);
    CHECK(!fromText("C = circle C 1\n", "t", &why) && why.find("itself") != std::string::npos);
    CHECK(!fromText("C = circle P 1\nP = point 0 0\n", "t", &why) && why.find("later") != std::string::npos);
    CHECK(!fromText("A = point 0 0\nc: arc Q from A to A\n", "t", &why) && why.find("no item Q") != std::string::npos);
    CHECK(!fromText("left = number 1\n", "t", &why));
    // a wrong kind is an error when worked out, not a crash
    Graph k = graphOf("A = point 0 0\nB = meet A A\nC = circle B 1\n");
    const Evaluation ke = evaluate(k);
    CHECK(res(ke, "B").status == Status::Error && res(ke, "C").status == Status::Blocked && ke.firstFailure == "B");
    // an expression that does not read
    Graph x = graphOf("a = number 1\nb = expr a*(2\n");
    CHECK(res(evaluate(x), "b").status == Status::Error);
    // editing
    Graph ed = graphOf("A = point 0 0\nC = circle A 5\nD = offset C 1\nE = center D\nk: circle D\n");
    CHECK(putLine(ed, "C = circle A 7"));
    CHECK(near(res(evaluate(ed), "D").value.r, 8));
    CHECK(!putLine(ed, "C = circle Z 7", &why));
    std::vector<std::string> gone;
    CHECK(removeNamed(ed, "C", &gone) && gone.size() == 4 && ed.items.size() == 1 && ed.products.empty());
    CHECK(!setRoot(ed, "A", "1", &why));
    CHECK(setRoot(ed, "A", "1,2") && ed.items[0].args[1] == "2");
}

TEST(tracery_47a_document_undo_3dm)
{
    dn::Document doc;
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    g->name = "Rose";
    ApplyResult a = applyGraph(doc, *g, "Tracery test");
    CHECK(a.eval.ok() && a.added == 11 && a.objects.size() == 11);  // 2 outer offsets + 9 foil arcs
    CHECK(graphNames(doc).size() == 1 && graphNames(doc)[0] == "Rose");
    CHECK(productObjects(doc, "Rose").size() == 11);
    const auto before = productObjects(doc, "Rose");
    // change a root: same objects, new geometry, one undo step
    auto loaded = loadGraph(doc, "Rose");
    CHECK(loaded.has_value());
    CHECK(setRoot(*loaded, "R", "150"));
    ApplyResult b = applyGraph(doc, *loaded, "Tracery test");
    CHECK(b.replaced == 11 && b.added == 0 && b.removed == 0);
    CHECK(productObjects(doc, "Rose") == before);
    const dn::Object* o = doc.find(before[0].first);
    CHECK(o && o->geometry);
    ON_BoundingBox box = o->geometry->BoundingBox();
    CHECK(box.m_max.x > 146);  // the outer ring's inner edge at R = 150 - w/2
    CHECK(doc.undo());
    CHECK(loadGraph(doc, "Rose")->item("R")->args[0] == "100");
    box = doc.find(before[0].first)->geometry->BoundingBox();
    CHECK(box.m_max.x < 100);
    CHECK(doc.redo());
    CHECK(loadGraph(doc, "Rose")->item("R")->args[0] == "150");
    // a failing step keeps the curves as they were
    auto f = loadGraph(doc, "Rose");
    CHECK(putLine(*f, "F = tangent Outer M1 M2 in:Outer around:Outer near:A"));
    ApplyResult c = applyGraph(doc, *f, "Tracery test");
    CHECK(!c.eval.ok() && c.eval.firstFailure == "F" && c.kept == 9 && c.removed == 0);
    CHECK(c.summary.find("failed") != std::string::npos);
    CHECK(productObjects(doc, "Rose").size() == 11);
    // more foils, then fewer: curves added, then the extra ones removed
    CHECK(putLine(*f, "F = tangent Outer M1 M2 in:Outer near:A"));
    CHECK(setRoot(*f, "n", "4"));
    ApplyResult d4 = applyGraph(doc, *f, "Tracery test");
    CHECK(d4.eval.ok() && d4.added == 3 && productObjects(doc, "Rose").size() == 14);
    CHECK(setRoot(*f, "n", "3"));
    ApplyResult d = applyGraph(doc, *f, "Tracery test");
    CHECK(d.eval.ok() && d.removed == 3 && productObjects(doc, "Rose").size() == 11);
    // the 3dm file keeps the graph and the curves' links
    const std::string path = (scratchDir().empty() ? std::string("/tmp") : scratchDir()) + "/tracery_47a_roundtrip.3dm";
    std::string err;
    CHECK(dn::write3dm(doc, path, &err));
    dn::Document re;
    CHECK(dn::read3dm(re, path, &err));
    std::string lwhy;
    auto rg = loadGraph(re, "Rose", &lwhy);
    if (!rg) std::printf("  reopened: %s (%s)\n", lwhy.c_str(), err.c_str());
    else if (toText(*rg) != toText(*f)) std::printf("  reopened text:\n%s\nwas:\n%s\n", toText(*rg).c_str(), toText(*f).c_str());
    CHECK(rg && toText(*rg) == toText(*f));
    CHECK(rg && rg->last.size() == d.graph.last.size());
    CHECK(productObjects(re, "Rose").size() == 11);
    // and editing goes on after reopening: the same objects replaced
    if (rg) {
        CHECK(setRoot(*rg, "n", "4"));
        const auto ids = productObjects(re, "Rose");
        ApplyResult e2 = applyGraph(re, *rg, "Tracery test");
        CHECK(e2.eval.ok() && e2.replaced == 11 && e2.added == 3);
        CHECK(productOf(re, ids[0].first).first == "Rose");
    }
    std::remove(path.c_str());
    // deleting
    CHECK(deleteGraph(doc, "Rose", "Tracery test"));
    CHECK(graphNames(doc).empty() && productObjects(doc, "Rose").empty());
    CHECK(doc.undo() && graphNames(doc).size() == 1 && productObjects(doc, "Rose").size() == 11);
}

TEST(tracery_47a_command)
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
    r.typed("new Arch pointed");
    CHECK(r.active());
    CHECK(productObjects(doc, "Arch").size() == 3);
    r.typed("set b 200");
    r.typed("mid: segment A Apex");
    CHECK(productObjects(doc, "Arch").size() == 4);
    r.typed("remove mid");
    r.input(dn::Input::enter());
    CHECK(!r.active());
    auto g = loadGraph(doc, "Arch");
    CHECK(g && g->item("b")->args[0] == "200" && !g->product("mid"));
    CHECK(productObjects(doc, "Arch").size() == 3);
    // the whole run is one undo step
    CHECK(doc.undo());
    CHECK(graphNames(doc).empty() && productObjects(doc, "Arch").empty());
    CHECK(doc.redo() && productObjects(doc, "Arch").size() == 3);
    // a line that does not read changes nothing
    CHECK(r.start("TraceryGraph"));
    r.typed("Apex = meet CA Nothing up");
    r.input(dn::Input::enter());
    auto arch = loadGraph(doc, "Arch");
    CHECK(arch && arch->item("Apex") && arch->item("Apex")->args.size() == 2 && arch->item("Apex")->args[1] == "CB");
}

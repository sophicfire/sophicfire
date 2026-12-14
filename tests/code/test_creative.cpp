// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39E (docs/commands/batch39_plan.md): p5-style creative coding in run_code, on a document of its own (CoreHost).
// The noise's range and smoothness, the same seed giving the same geometry value for value, real circles / arcs /
// ellipses / beziers / curves through points (not polygons), the transform stack, fill and colours, 5000 lines in one
// undo step with their time, every example (run_code and the script.js node), and ten sketch snippets written the way
// p5 sketches are.
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>
#include <string>

#include "code/CodeCreative.h"
#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ScriptNode.h"
#include "../testing.h"
#include "../timing.h"

namespace {

struct Sketch {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    Sketch()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text, int maxObjects = 5000)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.seconds = 60;
        o.maxObjects = maxObjects;
        o.summary = QStringLiteral("creative test");
        auto r = dn::code::runCode(host, o);
        if (!r.ok) std::printf("    error (line %d): %s\n", r.line, r.error.toUtf8().constData());
        return r;
    }
    const ON_Geometry* geom(qint64 id) const
    {
        const dn::Object* o = doc.find(dn::ObjectId(id));
        return o ? o->geometry.get() : nullptr;
    }
    const ON_Curve* curve(const dn::code::RunResult& r, int i) const
    {
        if (i >= r.made.size()) return nullptr;
        return ON_Curve::Cast(geom(r.made[i].toObject().value(QStringLiteral("id")).toInteger()));
    }
};

// Every object's geometry as text (control points to 1e-12), for comparing two runs.
std::string fingerprint(const dn::Document& doc)
{
    std::string out;
    char buf[96];
    for (const dn::Object& o : doc.objects()) {
        const ON_Geometry* g = o.geometry.get();
        ON_NurbsCurve nc;
        ON_NurbsSurface ns;
        if (auto* c = ON_Curve::Cast(g); c && c->GetNurbForm(nc)) {
            for (int i = 0; i < nc.CVCount(); ++i) {
                ON_4dPoint p;
                nc.GetCV(i, p);
                std::snprintf(buf, sizeof buf, "%.12f %.12f %.12f %.12f;", p.x, p.y, p.z, p.w);
                out += buf;
            }
        } else if (auto* m = ON_Mesh::Cast(g)) {
            for (int i = 0; i < m->VertexCount(); ++i) {
                std::snprintf(buf, sizeof buf, "%.6f %.6f %.6f;", m->m_V[i].x, m->m_V[i].y, m->m_V[i].z);
                out += buf;
            }
        } else {
            const ON_BoundingBox b = g->BoundingBox();
            std::snprintf(buf, sizeof buf, "box %.9f %.9f %.9f %.9f %.9f %.9f;", b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
            out += buf;
        }
        std::snprintf(buf, sizeof buf, " c%u\n", unsigned(o.color.WindowsRGB()));
        out += buf;
    }
    return out;
}

std::string json(const QJsonValue& v)
{
    if (v.isArray()) return QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact).toStdString();
    if (v.isObject()) return QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact).toStdString();
    return QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString();
}

}  // namespace

// Acceptance 2: noise is 0..1, spread over most of it, and smooth: neighbouring samples differ little (the largest
// step over 1/1000 of a lattice cell, measured), with no jumps across the lattice's cells.
TEST(creative_noise_range_and_smoothness)
{
    Sketch s;
    auto r = s.code(QStringLiteral(
        "noiseSeed(5);\n"
        "let lo = 1, hi = 0, step = 0, sum = 0, n = 0;\n"
        "for (let i = 0; i < 20000; i++) {\n"
        "  const x = i * 0.0137, y = (i % 97) * 0.31, z = (i % 13) * 0.7;\n"
        "  const v = noise(x, y, z), w = noise(x + 0.001, y, z);\n"
        "  lo = min(lo, v); hi = max(hi, v); step = max(step, abs(w - v)); sum += v; n++;\n"
        "}\n"
        "noiseDetail(1);\n"
        "let jump = 0;\n"
        "for (let i = 0; i < 2000; i++) { const x = 3 + i * 0.0005; jump = max(jump, abs(noise(x + 0.0005, 1.3) - noise(x, 1.3))); }\n"
        "return {lo, hi, step, mean: sum / n, jump, lattice: noise(4, 5, 6)};"));
    CHECK(r.ok);
    const QJsonObject v = r.returned.toObject();
    const double lo = v.value(QStringLiteral("lo")).toDouble(), hi = v.value(QStringLiteral("hi")).toDouble();
    std::printf("    noise: min %.4f max %.4f mean %.4f, largest step over 0.001: %.5f, over 0.0005 (one octave): %.5f\n", lo, hi,
                v.value(QStringLiteral("mean")).toDouble(), v.value(QStringLiteral("step")).toDouble(), v.value(QStringLiteral("jump")).toDouble());
    CHECK(lo >= 0 && hi <= 1);
    CHECK(hi - lo > 0.5);
    CHECK(std::abs(v.value(QStringLiteral("mean")).toDouble() - 0.5) < 0.08);
    CHECK(v.value(QStringLiteral("step")).toDouble() < 0.01);
    CHECK(v.value(QStringLiteral("jump")).toDouble() < 0.002);
    CHECK(std::abs(v.value(QStringLiteral("lattice")).toDouble() - 0.5) < 1e-12);  // gradient noise is 0 (here 0.5) on the lattice
    // Seeds: the same seed the same values; another seed others.
    r = s.code(QStringLiteral("noiseSeed(9); randomSeed(9); const a = [noise(1.5, 2.5), random(), randomGaussian()];\n"
                              "noiseSeed(9); randomSeed(9); const b = [noise(1.5, 2.5), random(), randomGaussian()];\n"
                              "noiseSeed(10); randomSeed(10); const c = [noise(1.5, 2.5), random()];\n"
                              "return [a[0] === b[0] && a[1] === b[1] && a[2] === b[2], a[0] !== c[0] && a[1] !== c[1]];"));
    CHECK(r.ok && r.returned.toArray().at(0).toBool() && r.returned.toArray().at(1).toBool());
}

// Acceptance 1: a sketch with the same seeds run twice in fresh models gives the same geometry, value for value.
TEST(creative_same_seed_same_geometry)
{
    const QString sketch = QString::fromUtf8(dn::code::creativeExamples()[0].code).replace(QStringLiteral("pipe(1.6, {cap: 'round'});"), QString()) +
                           QStringLiteral("\nrandomSeed(3); for (let i = 0; i < 50; i++) circle(random(400), random(400), random(5, 20));\n");
    Sketch a, b;
    auto ra = a.code(sketch), rb = b.code(sketch);
    CHECK(ra.ok && rb.ok);
    CHECK(a.doc.objects().size() == 190 && b.doc.objects().size() == 190);
    const std::string fa = fingerprint(a.doc), fb = fingerprint(b.doc);
    CHECK(!fa.empty() && fa == fb);
    // A sketch without seeds differs (as in a browser).
    Sketch c, d;
    c.code(QStringLiteral("for (let i = 0; i < 5; i++) point(random(100), random(100));"));
    d.code(QStringLiteral("for (let i = 0; i < 5; i++) point(random(100), random(100));"));
    CHECK(fingerprint(c.doc) != fingerprint(d.doc));
}

// Acceptance 3: circle, arc, ellipse, bezier and curveVertex make real curves, not polygons.
TEST(creative_real_curves)
{
    Sketch s;
    auto r = s.code(QStringLiteral(
        "circle(10, 20, 30);\n"                                   // 0: a circle radius 15
        "arc(0, 0, 40, 40, 0, HALF_PI);\n"                        // 1: a quarter arc radius 20
        "ellipse(100, 0, 60, 20);\n"                              // 2: an ellipse 30 x 10
        "bezier(0, 0, 10, 40, 50, 40, 60, 0);\n"                  // 3: one cubic bezier
        "beginShape(); curveVertex(0, 0); curveVertex(0, 0); curveVertex(30, 20); curveVertex(60, -10); curveVertex(90, 5); curveVertex(90, 5); endShape();\n"  // 4
        "arc(200, 0, 40, 40, 0, PI, PIE);\n"                      // 5: a half pie, closed
        "rect(0, 100, 40, 20, 5);\n"                              // 6: a rounded rectangle
        "beginShape(); vertex(0, 0); bezierVertex(10, 10, 20, 10, 30, 0); bezierVertex(40, -10, 50, -10, 60, 0); endShape();\n"  // 7
        "return drawn().map(s => s.kind);"));
    CHECK(r.ok && r.made.size() == 8);
    ON_Arc circle;
    const ON_Curve* c0 = s.curve(r, 0);
    CHECK(c0 && ON_ArcCurve::Cast(c0) && c0->IsArc(nullptr, &circle) && circle.IsCircle() && std::abs(circle.Radius() - 15) < 1e-12 &&
          circle.Center().DistanceTo(ON_3dPoint(10, 20, 0)) < 1e-12);
    ON_Arc arc;
    const ON_Curve* c1 = s.curve(r, 1);
    CHECK(c1 && ON_ArcCurve::Cast(c1) && c1->IsArc(nullptr, &arc) && std::abs(arc.Radius() - 20) < 1e-12 && std::abs(arc.AngleRadians() - ON_PI / 2) < 1e-12);
    const ON_Curve* c2 = s.curve(r, 2);
    CHECK(c2 && c2->IsClosed() && !c2->IsArc() && ON_NurbsCurve::Cast(c2) && ON_NurbsCurve::Cast(c2)->IsRational());
    // On the ellipse exactly: (x - 100)^2 / 30^2 + y^2 / 10^2 = 1 everywhere.
    double worst = 0;
    for (int i = 0; i <= 100; ++i) {
        const ON_3dPoint p = c2->PointAt(c2->Domain().ParameterAt(i / 100.0));
        worst = std::max(worst, std::abs((p.x - 100) * (p.x - 100) / 900 + p.y * p.y / 100 - 1));
    }
    CHECK(worst < 1e-12);
    const ON_NurbsCurve* b = ON_NurbsCurve::Cast(s.curve(r, 3));
    CHECK(b && b->Degree() == 3 && b->CVCount() == 4 && b->CV(1) && ON_3dPoint(b->CV(1)).DistanceTo(ON_3dPoint(10, 40, 0)) < 1e-12);
    // Through its points (the first and last only steer), smooth (one degree-3 curve).
    const ON_NurbsCurve* cv = ON_NurbsCurve::Cast(s.curve(r, 4));
    CHECK(cv && cv->Degree() == 3);
    if (cv)
        for (const ON_3dPoint q : {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 20, 0), ON_3dPoint(60, -10, 0), ON_3dPoint(90, 5, 0)}) {
            CHECK(cv->PointAt(dn::closestParameter(*cv, q)).DistanceTo(q) < 1e-9);
        }
    const ON_Curve* pie = s.curve(r, 5);
    CHECK(pie && pie->IsClosed() && ON_PolyCurve::Cast(pie) && ON_PolyCurve::Cast(pie)->Count() == 3);
    const ON_PolyCurve* rr = ON_PolyCurve::Cast(s.curve(r, 6));
    CHECK(rr && rr->IsClosed() && rr->Count() == 8);
    int arcs = 0;
    for (int i = 0; rr && i < rr->Count(); ++i) arcs += rr->SegmentCurve(i)->IsArc() ? 1 : 0;
    CHECK(arcs == 4);
    const ON_NurbsCurve* two = ON_NurbsCurve::Cast(s.curve(r, 7));
    CHECK(two && two->CVCount() == 7);
}

// Acceptance 4: push / translate / rotate / scale / pop stack up and pop puts the transform back; createCanvas turns y.
TEST(creative_transform_stack)
{
    Sketch s;
    auto r = s.code(QStringLiteral(
        "const m0 = getMatrix();\n"
        "push(); translate(100, 0); rotate(HALF_PI); point(10, 0);\n"        // (100, 10)
        "push(); scale(2); translate(5, 0); point(0, 0); pop();\n"           // (100, 10) + rot(2*5,0) = (100, 10)
        "point(0, 0, 7);\n"                                                // (100, 0, 7)
        "pop(); point(10, 0);\n"                                           // (10, 0) again
        "angleMode(DEGREES); push(); rotate(90); point(1, 0); pop();\n"    // (0, 1)
        "push(); rotateX(90); point(0, 1); pop();\n"                       // (0, 0, 1)
        "const back = getMatrix().every((v, i) => v === m0[i]);\n"
        "let threw = false; try { pop(); } catch (e) { threw = true; }\n"
        "return {back, threw};"));
    CHECK(r.ok && r.returned.toObject().value(QStringLiteral("back")).toBool() && r.returned.toObject().value(QStringLiteral("threw")).toBool());
    std::vector<ON_3dPoint> want = {ON_3dPoint(100, 10, 0), ON_3dPoint(100, 10, 0), ON_3dPoint(100, 0, 7), ON_3dPoint(10, 0, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1)};
    CHECK(r.made.size() == int(want.size()));
    for (int i = 0; i < r.made.size() && i < int(want.size()); ++i) {
        const ON_Point* p = ON_Point::Cast(s.geom(r.made[i].toObject().value(QStringLiteral("id")).toInteger()));
        CHECK(p && p->point.DistanceTo(want[size_t(i)]) < 1e-9);
        if (p && p->point.DistanceTo(want[size_t(i)]) >= 1e-9) std::printf("    point %d at %g,%g,%g\n", i, p->point.x, p->point.y, p->point.z);
    }
    // A rotated circle stays a circle; a stretched one is an ellipse; createCanvas puts (0, 0) at the top left.
    Sketch t;
    r = t.code(QStringLiteral("createCanvas(200, 100);\npoint(10, 10);\npush(); rotate(0.7); circle(50, 0, 20); pop();\n"
                              "push(); scale(3, 1); circle(0, 0, 20); pop();\narc(100, 50, 40, 40, 0, HALF_PI);"));
    CHECK(r.ok && r.made.size() == 4);
    const ON_Point* p = ON_Point::Cast(t.geom(r.made[0].toObject().value(QStringLiteral("id")).toInteger()));
    CHECK(p && p->point.DistanceTo(ON_3dPoint(10, 90, 0)) < 1e-9);
    ON_Arc round;
    CHECK(t.curve(r, 1) && ON_ArcCurve::Cast(t.curve(r, 1)) && t.curve(r, 1)->IsArc(nullptr, &round) && round.IsCircle());
    const ON_Curve* e = t.curve(r, 2);
    CHECK(e && !e->IsArc() && e->IsClosed());
    if (e) {
        // Exactly the ellipse x^2 / 30^2 + y^2 / 10^2 = 1 (its centre is the canvas's (0, 0): the model's (0, 100)).
        double worst = 0;
        for (int i = 0; i <= 100; ++i) {
            const ON_3dPoint q = e->PointAt(e->Domain().ParameterAt(i / 100.0));
            worst = std::max(worst, std::abs(q.x * q.x / 900 + (q.y - 100) * (q.y - 100) / 100 - 1));
        }
        CHECK(worst < 1e-12);
    }
    // On the canvas, angles go clockwise from +x (y down): the quarter arc 0..HALF_PI ends below its centre.
    const ON_Curve* a = t.curve(r, 3);
    CHECK(a && a->PointAtEnd().DistanceTo(ON_3dPoint(100, 30, 0)) < 1e-9 && a->PointAtStart().DistanceTo(ON_3dPoint(120, 50, 0)) < 1e-9);
}

// Styles: stroke is the colour, fill makes a surface too, noStroke keeps only it, strokeWeight the print width, layer.
TEST(creative_style_and_bridges)
{
    Sketch s;
    auto r = s.code(QStringLiteral(
        "stroke('#ff8000'); strokeWeight(0.35); layer('art::outlines');\n"
        "const a = circle(0, 0, 10);\n"
        "fill(0, 0, 255); const b = rect(20, 0, 10, 10);\n"
        "noStroke(); const c = triangle(40, 0, 50, 0, 45, 8);\n"
        "noFill(); stroke(0); const d = rect(60, 0, 10, 10);\n"
        "const e = extrude(12, d);\n"
        "const f = rect(80, 0, 10, 10); extrude(5, f, {keep: true});\n"
        "const g = line(0, 50, 100, 50); lift(x => x / 10, g);\n"
        "const h = beginShape(); vertex(0, 80); vertex(50, 90); vertex(100, 80); const k = endShape(); pipe(2, k);\n"
        "return [a.ids.length, b.ids.length, c.ids.length, d.ids.length, f.ids.length, g.ids.length, k.ids.length];"));
    CHECK(r.ok);
    CHECK(json(r.returned) == "[1,2,1,1,2,1,1]");
    auto obj = [&](const QJsonValue& row) { return s.doc.find(dn::ObjectId(row.toObject().value(QStringLiteral("id")).toInteger())); };
    const dn::Object* a = obj(r.made[0]);
    CHECK(a && a->color == ON_Color(255, 128, 0) && std::abs(a->printWidth - 0.35) < 1e-12 && s.doc.layers()[size_t(a->layer)].name == "outlines");
    int surfaces = 0, solids = 0;
    for (const dn::Object& o : s.doc.objects())
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) (b->IsSolid() ? solids : surfaces)++;
    CHECK(surfaces == 2 && solids == 3);
    for (const dn::Object& o : s.doc.objects())
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get()); b && !b->IsSolid()) CHECK(o.color == ON_Color(0, 0, 255));
    const ON_Curve* lifted = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (auto* l = ON_LineCurve::Cast(o.geometry.get())) lifted = l;
    CHECK(lifted && std::abs(lifted->PointAtEnd().z - 10) < 1e-12);
}

// Acceptance 5: 5000 flow-field lines in one batch-made run: one undo step, a time printed.
TEST(creative_five_thousand_lines)
{
    Sketch s;
    const size_t undo0 = s.doc.undoCount();
    QElapsedTimer t;
    t.start();
    auto r = s.code(QStringLiteral(
        "randomSeed(1); noiseSeed(1); createCanvas(1000, 1000); stroke(40);\n"
        "for (let i = 0; i < 5000; i++) {\n"
        "  let x = random(width), y = random(height);\n"
        "  beginShape();\n"
        "  for (let k = 0; k < 12; k++) { vertex(x, y); const a = noise(x * 0.004, y * 0.004) * TWO_PI * 2; x += cos(a) * 4; y += sin(a) * 4; }\n"
        "  endShape();\n"
        "}"));
    const double secs = t.elapsed() / 1000.0;
    CHECK(r.ok && r.made.size() == 5000 && s.doc.objects().size() == 5000);
    CHECK(s.doc.undoCount() == undo0 + 1);
    std::printf("    5000 polylines of 12 points: %.2f s (engine %.2f s), %d dn calls\n", secs, r.seconds, r.calls);
    CHECK(secs < testing::loadScaled(10));  // card 56A
    // Past max_objects the run is stopped and taken back.
    Sketch u;
    r = u.code(QStringLiteral("for (let i = 0; i < 300; i++) point(i, 0);"), 200);
    CHECK(!r.ok && r.error.contains(QStringLiteral("max_objects")) && u.doc.objects().empty());
}

// Acceptance 6 (core side): every example runs in run_code, twice with the same result; and in the script.js node,
// whose first output gives out what the sketch drew.
TEST(creative_examples_run_everywhere)
{
    using namespace dn::nodes;
    for (const auto& ex : dn::code::creativeExamples()) {
        Sketch a, b;
        QElapsedTimer t;
        t.start();
        auto ra = a.code(QString::fromUtf8(ex.code));
        const double secs = t.elapsed() / 1000.0;
        auto rb = b.code(QString::fromUtf8(ex.code));
        CHECK(ra.ok && rb.ok && !ra.made.isEmpty());
        CHECK(fingerprint(a.doc) == fingerprint(b.doc));
        int closed = 0;
        for (const auto& m : ra.made) closed += m.toObject().value(QStringLiteral("closed")).toBool() ? 1 : 0;
        std::printf("    %s: %d objects (%d closed), %.2f s%s%s\n", ex.name, int(ra.made.size()), closed, secs,
                    ra.notes.isEmpty() ? "" : "; note: ", ra.notes.isEmpty() ? "" : ra.notes.join(QStringLiteral("; ")).toUtf8().constData());
        // The node: same code, default ports (output a: Any).
        Graph g;
        const NodeId n = g.add(kJsScriptKind, 0, 0);
        ScriptSpec spec = scriptSpecOf(*g.node(n));
        spec.code = ex.code;
        CHECK(setScriptSpec(g, n, spec));
        dn::Document model;
        EvalContext ctx;
        ctx.model = &model;
        Evaluator ev(g);
        ev.runAll(ctx);
        const NodeState* st = g.state(n);
        CHECK(st && st->error.empty());
        if (st && !st->error.empty()) std::printf("    node: %s\n", st->error.c_str());
        CHECK(st && !st->outputs.empty() && int(st->outputs[0].size()) == ra.made.size());
    }
}

// Acceptance 7: sketch snippets written as p5 sketches are (for loops, random, noise, beginShape, setup / draw, vectors,
// colours) run as written.
TEST(creative_p5_style_snippets)
{
    const char* const snippets[] = {
        // 1 setup + draw, canvas, background, stroke, a grid of circles
        "function setup() {\n  createCanvas(400, 400);\n  background(220);\n}\nfunction draw() {\n  noFill();\n"
        "  for (let x = 20; x < width; x += 40) {\n    for (let y = 20; y < height; y += 40) {\n      circle(x, y, 10 + 20 * noise(x * 0.01, y * 0.01));\n    }\n  }\n  noLoop();\n}",
        // 2 random walk with vectors
        "let pos = createVector(0, 0);\nbeginShape();\nfor (let i = 0; i < 500; i++) {\n  vertex(pos.x, pos.y);\n"
        "  pos.add(p5.Vector.random2D().mult(5));\n}\nendShape();",
        // 3 polar rose with beginShape / CLOSE
        "translate(200, 200);\nbeginShape();\nfor (let a = 0; a < TWO_PI; a += 0.02) {\n  const r = 150 * cos(4 * a);\n"
        "  vertex(r * cos(a), r * sin(a));\n}\nendShape(CLOSE);",
        // 4 HSB colours and rotation
        "colorMode(HSB, 360, 100, 100);\nfor (let i = 0; i < 36; i++) {\n  push();\n  rotate(radians(i * 10));\n"
        "  stroke(i * 10, 80, 90);\n  line(0, 0, 100 + i, 0);\n  pop();\n}",
        // 5 a blob with curveVertex and noise
        "noiseSeed(2);\nbeginShape();\nfor (let i = 0; i < 24; i++) {\n  const a = map(i, 0, 24, 0, TWO_PI);\n"
        "  const r = 80 + 40 * noise(cos(a) + 1, sin(a) + 1);\n  curveVertex(r * cos(a), r * sin(a));\n}\nendShape(CLOSE);",
        // 6 rect grid with rectMode and random fills
        "rectMode(CENTER);\nfor (let i = 0; i < 10; i++) {\n  for (let j = 0; j < 10; j++) {\n"
        "    if (random() > 0.5) fill(random(255), 100, 150); else noFill();\n    rect(i * 30, j * 30, 20, 20, 4);\n  }\n}",
        // 7 recursive tree
        "function branch(len, depth) {\n  line(0, 0, 0, len);\n  translate(0, len);\n  if (depth > 0) {\n"
        "    push(); rotate(0.4); branch(len * 0.7, depth - 1); pop();\n    push(); rotate(-0.4); branch(len * 0.7, depth - 1); pop();\n  }\n}\nbranch(60, 7);",
        // 8 particle system with a class
        "class Particle {\n  constructor() { this.p = createVector(random(100), random(100)); this.v = p5.Vector.fromAngle(random(TWO_PI), 2); }\n"
        "  step() { this.p.add(this.v); this.v.rotate(0.1); }\n}\nconst ps = [];\nfor (let i = 0; i < 20; i++) ps.push(new Particle());\n"
        "for (const q of ps) { beginShape(); for (let k = 0; k < 30; k++) { vertex(q.p.x, q.p.y); q.step(); } endShape(); }",
        // 9 triangles strip with lerpColor
        "const c1 = color('#264653'), c2 = color('#e9c46a');\nbeginShape(TRIANGLE_STRIP);\nfor (let i = 0; i <= 20; i++) {\n"
        "  vertex(i * 10, 0);\n  vertex(i * 10 + 5, 20 + 10 * sin(i));\n}\nstroke(lerpColor(c1, c2, 0.5));\nendShape();",
        // 10 arcs, ellipses, angleMode degrees, bezier
        "angleMode(DEGREES);\nfor (let i = 1; i <= 8; i++) arc(0, 0, i * 20, i * 20, 0, i * 40, PIE);\nellipse(200, 0, 80, 40);\n"
        "bezier(0, 100, 50, 150, 100, 50, 150, 100);\nstrokeWeight(2);\nquad(0, 200, 50, 190, 60, 240, 5, 250);",
    };
    int i = 0;
    for (const char* code : snippets) {
        ++i;
        Sketch s;
        auto r = s.code(QString::fromUtf8(code));
        CHECK(r.ok && !r.made.isEmpty());
        std::printf("    snippet %d: %s, %d objects\n", i, r.ok ? "ran" : "failed", int(r.made.size()));
    }
}

// While writing the examples: DN_CREATIVE_TRY=file runs that sketch and prints its answer.
TEST(creative_try)
{
    const QByteArray path = qgetenv("DN_CREATIVE_TRY");
    if (path.isEmpty()) return;
    QFile f(QString::fromLocal8Bit(path));
    if (!f.open(QIODevice::ReadOnly)) return;
    Sketch s;
    QElapsedTimer t;
    t.start();
    auto r = s.code(QString::fromUtf8(f.readAll()), 50000);
    std::printf("    %.2f s\n%s\n", t.elapsed() / 1000.0, dn::code::runResultText(r).left(3000).toUtf8().constData());
}

// The library adds nothing that reaches outside: its native handle is gone, the sandbox's checks still hold.
TEST(creative_sandbox)
{
    Sketch s;
    auto r = s.code(QStringLiteral("return [typeof __dnCreativeHost, typeof __dnHost, typeof require, typeof noise, typeof dn.box];"));
    CHECK(r.ok && json(r.returned) == "[\"undefined\",\"undefined\",\"undefined\",\"function\",\"function\"]");
    // An unfinished shape is an error; an error in the sketch takes everything back.
    r = s.code(QStringLiteral("circle(0, 0, 10); beginShape(); vertex(0, 0);"));
    CHECK(!r.ok && r.error.contains(QStringLiteral("endShape")) && s.doc.objects().empty());
    r = s.code(QStringLiteral("for (let i = 0; i < 10; i++) circle(i * 10, 0, 5);\nthrow new Error('stop');"));
    CHECK(!r.ok && r.line == 2 && s.doc.objects().empty());
    // A shape with nothing to it (as random walks draw) is left out and told about; the rest is made.
    r = s.code(QStringLiteral("line(5, 5, 5, 5); circle(0, 0, 10); beginShape(); vertex(1, 1); vertex(1, 1); endShape();"));
    CHECK(r.ok && r.made.size() == 1 && r.notes.join(u' ').contains(QStringLiteral("2 shapes had nothing to make")));
    s.doc.undo();
    r = s.code(QStringLiteral("circle(0, 0, 0);"));
    CHECK(!r.ok && r.line == 1 && r.error.contains(QStringLiteral("size is 0")));
}

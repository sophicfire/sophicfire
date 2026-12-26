// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Tracery panel's data (docs/commands/tracery.md section 19, core/TraceryTable.h): a graph as a table (roots with
// what a control needs, steps with their state and reason, products), what tracery a document holds, and where the
// making check's problems are.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Tracery.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryPanels.h"
#include "core/TraceryPattern.h"
#include "core/TracerySolid.h"
#include "core/TraceryTable.h"
#include "testing.h"

using namespace dn::tracery;

namespace {
const RootRow* rootOf(const Table& t, const std::string& name)
{
    for (const RootRow& r : t.roots)
        if (r.name == name) return &r;
    return nullptr;
}
const StepRow* stepOf(const Table& t, const std::string& name)
{
    for (const StepRow& r : t.steps)
        if (r.name == name) return &r;
    return nullptr;
}
}  // namespace

TEST(tracery_table_words)
{
    CHECK(shortNumber(100) == "100");
    CHECK(shortNumber(0.25) == "0.25");
    CHECK(shortNumber(-3.5) == "-3.5");
    CHECK(shortNumber(1e-13) == "0");
    CHECK(shortNumber(1.0 / 3) == "0.333333");
    CHECK(shortNumber(12345678.0).find('e') == std::string::npos);  // never the e form
    Value v;
    v.kind = Value::Kind::Circle;
    v.p = {1, 2};
    v.r = 30;
    CHECK(valueText(v) == "circle at (1, 2), radius 30");
    v.kind = Value::Kind::Point;
    CHECK(valueText(v) == "(1, 2)");
    v.kind = Value::Kind::Line;
    v.dir = {0, 1};
    CHECK(valueText(v) == "line through (1, 2) at 90 deg");
    v.kind = Value::Kind::Number;
    v.number = 7.5;
    CHECK(valueText(v) == "7.5");

    auto c = noteChoices("0 circle, 1 pointed arch, 2 rectangle");
    CHECK(c.size() == 3 && c[1].first == 1 && c[1].second == "pointed arch" && c[2].second == "rectangle");
    CHECK(noteChoices("symmetry count").empty());
    CHECK(noteChoices("circle: radius, arch: span, rectangle: width").empty());
    CHECK(noteChoices("foils: 1 one cusped opening, 0 round foils").empty());
    CHECK(noteChoices("0 equilateral").empty());  // one word alone is not a list
    CHECK(noteChoices("arch: 2 lights and an oculus, or 0").empty());
    CHECK(noteChoices("").empty());
}

TEST(tracery_table_example)
{
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    const Evaluation e = evaluate(*g);
    CHECK(e.ok());
    const Table t = tableOf(*g, e);
    CHECK(!t.roots.empty() && !t.steps.empty() && !t.products.empty());
    CHECK(t.failed == 0 && t.blocked == 0);
    CHECK(t.summary.find("all worked out") != std::string::npos);
    // every item is a root or a step, in the graph's order; every product a row
    CHECK(t.roots.size() + t.steps.size() == g->items.size());
    CHECK(t.products.size() == g->products.size());
    int last = -1;
    for (const StepRow& r : t.steps) {
        CHECK(r.index > last && g->items[size_t(r.index)].name == r.name);
        last = r.index;
        CHECK(!r.text.empty() && r.text.find(" = ") == std::string::npos && r.text.find('#') == std::string::npos);
        CHECK(r.status == Status::Ok && !r.value.empty() && !r.makes.empty());
    }
    for (const ProductRow& r : t.products) CHECK(r.status == Status::Ok && r.curves > 0 && !r.text.empty());
    const RootRow* R = rootOf(t, "R");
    CHECK(R != nullptr);
    if (R) {
        CHECK(R->kind == RootRow::Kind::Number && R->value > 0 && R->lo == 0 && std::fabs(R->hi - 2 * R->value) < 1e-9);
        CHECK(R->text == shortNumber(R->value));
    }
    bool point = false;
    for (const RootRow& r : t.roots) point = point || r.kind == RootRow::Kind::Point;
    CHECK(point);

    // a value that breaks a step: that step failed with its reason, those after it wait for it, the summary says so
    Graph bad = *g;
    std::string why;
    CHECK(setRoot(bad, "R", "-5", &why));
    const Evaluation eb = evaluate(bad);
    const Table tb = tableOf(bad, eb);
    CHECK(!eb.ok() && tb.failed >= 1);
    bool reason = false, waits = false;
    for (const StepRow& r : tb.steps) {
        if (r.status == Status::Failed || r.status == Status::Error) reason = reason || !r.why.empty();
        if (r.status == Status::Blocked) waits = waits || !r.blockedBy.empty();
    }
    CHECK(reason);
    CHECK(tb.blocked == 0 || waits);
    CHECK(tb.summary.find("failed (") != std::string::npos);
    if (tb.blocked) CHECK(tb.summary.find("waiting for") != std::string::npos);
    const RootRow* Rb = rootOf(tb, "R");
    CHECK(Rb && Rb->lo < 0 && Rb->hi == 0);
}

TEST(tracery_table_design_roots)
{
    MotifSpec s;
    auto g = motifGraph(s, "T");
    CHECK(g.has_value());
    if (!g) return;
    const Evaluation e = evaluate(*g);
    const Table t = tableOf(*g, e);
    const RootRow* frame = rootOf(t, "frame");
    CHECK(frame && frame->kind == RootRow::Kind::Choice && frame->choices.size() == 3 && frame->choices[1].second == "pointed arch");
    const RootRow* motif = rootOf(t, "motif");
    CHECK(motif && motif->kind == RootRow::Kind::Choice && motif->choices.size() == 7 && motif->choices[0].second == "foils");
    const RootRow* arch = rootOf(t, "arch");
    CHECK(arch && arch->kind == RootRow::Kind::Choice && arch->choices.size() == 3);
    const RootRow* n = rootOf(t, "n");
    CHECK(n && n->kind == RootRow::Kind::Whole && n->value == 4 && n->lo == 1 && n->hi >= 12 && n->decimals == 0);
    const RootRow* lights = rootOf(t, "lights");
    CHECK(lights && lights->kind == RootRow::Kind::Whole && lights->lo == 0);
    const RootRow* cusps = rootOf(t, "cusps");
    CHECK(cusps && cusps->kind == RootRow::Kind::Whole && cusps->hi == 1);
    const RootRow* S = rootOf(t, "S");
    CHECK(S && S->kind == RootRow::Kind::Number && S->value == 100 && S->lo == 0 && S->hi == 200);
    const RootRow* w = rootOf(t, "w");
    CHECK(w && w->kind == RootRow::Kind::Number && w->value == 6);
    const RootRow* q = rootOf(t, "q");
    CHECK(q && q->kind == RootRow::Kind::Number && q->decimals == 3);
    const RootRow* depth = rootOf(t, "depth");
    CHECK(depth && depth->kind == RootRow::Kind::Number && depth->lo == 0 && depth->hi == 10);
    const RootRow* O = rootOf(t, "O");
    CHECK(O && O->kind == RootRow::Kind::Point && O->text == "0 0");
    // an array's entries are counted in what the step is worth
    const StepRow* Fs = stepOf(t, "Fs");
    CHECK(Fs && Fs->value.rfind("4 x ", 0) == 0);
    // a table of a larger design is made quickly (it is made again at every move of a slider)
    s.motif = "fill";
    s.count = 6;
    s.levels = 3;
    auto big = motifGraph(s, "Big");
    CHECK(big.has_value());
    if (big) {
        const Evaluation eb = evaluate(*big);
        const auto t0 = std::chrono::steady_clock::now();
        Table tb;
        for (int i = 0; i < 20; ++i) tb = tableOf(*big, eb);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
        std::printf("  [table] %zu steps, %zu products: %.3f ms a table\n", tb.steps.size(), tb.products.size(), ms);
        CHECK(tb.steps.size() > 10 && tb.failed == 0);
    }
}

TEST(tracery_table_entries_and_marks)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    CHECK(entries(doc).empty());
    run.holdOptions({{"Example", "Window"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    if (designNames(doc).empty()) return;
    const std::string design = designNames(doc)[0];
    // a plain step graph beside it
    auto tre = example("trefoil");
    CHECK(tre.has_value());
    if (tre) {
        tre->name = "Rose";
        applyGraph(doc, *tre, "Tracery graph Rose");
    }
    run.holdOptions({{"Source", design}, {"Method", "Steps"}, {"Steps", "2"}, {"Height", "6"}});
    CHECK(run.start("TracerySolid"));
    CHECK(solidNames(doc).size() == 1);
    const std::vector<Entry> es = entries(doc);
    CHECK(es.size() == 3);
    if (es.size() == 3) {
        CHECK(es[0].kind == "design" && es[0].name == design && es[0].graph == design && es[0].object == barsOf(doc, design) && es[0].object != 0);
        CHECK(es[1].kind == "graph" && es[1].name == "Rose" && es[1].graph == "Rose" && es[1].object != 0);
        CHECK(es[2].kind == "solid" && es[2].of == design && es[2].graph == design && es[2].object == solidObject(doc, es[2].name));
        CHECK(entryOf(doc, es[0].object) == design);
        CHECK(entryOf(doc, es[1].object) == "Rose");
        CHECK(entryOf(doc, es[2].object) == es[2].name);
    }
    CHECK(entryOf(doc, 987654) == "");

    // the making check says where each problem is
    const SolidSource src = solidSource(doc, design);
    CHECK(src.ok());
    if (!src.ok()) return;
    CheckSpec cs;
    cs.use = "jewellery";
    cs.unitsPerMm = 1;
    const CheckResult fine = checkSource(src, cs, nullptr);
    CHECK(fine.thinWires == 0);
    int wireMarks = 0;
    for (const auto& m : fine.marks) wireMarks += m.kind == "wire";
    CHECK(wireMarks == 0);
    cs.minWire = 50;  // every bar is under 50 mm: each one a place
    cs.minHole = 4000;
    const CheckResult thin = checkSource(src, cs, nullptr);
    CHECK(thin.thinWires > 0 && thin.smallHoles > 0);
    int wires = 0, holes = 0, cusps = 0;
    ON_BoundingBox box;
    if (const dn::Object* o = doc.find(barsOf(doc, design))) box = o->geometry->BoundingBox();
    box.m_min -= ON_3dVector(1, 1, 1);
    box.m_max += ON_3dVector(1, 1, 1);
    bool inside = true, worded = true;
    for (const auto& m : thin.marks) {
        wires += m.kind == "wire";
        holes += m.kind == "hole";
        inside = inside && box.IsPointIn(m.at);
        cusps += m.kind == "cusp";
        if (m.kind == "cusp") worded = worded && m.text.find("30 degrees") != std::string::npos;
        else worded = worded && m.text.find("mm") != std::string::npos && m.size > 0;
    }
    CHECK(cusps == thin.sharpCusps || int(thin.marks.size()) == 200);
    CHECK(wires == std::min(thin.thinWires, 200) || int(thin.marks.size()) == 200);
    CHECK(holes == thin.smallHoles || int(thin.marks.size()) == 200);
    CHECK(inside);  // every place lies on the design
    CHECK(worded);
    std::printf("  [marks] %d thin bars, %d small openings and %d sharp points: %zu places\n", thin.thinWires, thin.smallHoles, thin.sharpCusps, thin.marks.size());
}

// ---- batch 3 (section 19.3): an entry deleted with what is made from it; the Tracery command's rows shared; pictures

TEST(tracery_table_delete)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.holdOptions({{"Example", "Circles6"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    if (designNames(doc).empty()) return;
    const std::string design = designNames(doc)[0];
    auto tre = example("trefoil");
    if (tre) {
        tre->name = "Rose";
        applyGraph(doc, *tre, "Tracery graph Rose");
    }
    run.holdOptions({{"Cell", design}, {"CountX", "2"}, {"CountY", "2"}});
    CHECK(run.start("TraceryField"));
    run.typed("");
    CHECK(patternNames(doc).size() == 1);
    if (patternNames(doc).empty()) return;
    const std::string field = patternNames(doc)[0];
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.holdOptions({{"Source", field}, {"Method", "Steps"}, {"Steps", "2"}, {"Height", "6"}});
    CHECK(run.start("TracerySolid"));
    doc.clearSelection();  // with the new solid still selected the command would open it again
    run.holdOptions({{"Source", design}, {"Method", "Steps"}, {"Steps", "2"}, {"Height", "6"}});
    CHECK(run.start("TracerySolid"));
    CHECK(solidNames(doc).size() == 2);
    CHECK(entries(doc).size() == 5);
    const size_t objectsBefore = doc.objects().size();

    // what goes with what
    const auto withDesign = madeFrom(doc, design);
    CHECK(withDesign.size() == 3 && withDesign[0] == field);
    CHECK(madeFrom(doc, field).size() == 1);
    CHECK(madeFrom(doc, "Rose").empty());
    CHECK(madeFrom(doc, solidNames(doc)[0]).empty());
    CHECK(madeFrom(doc, "Nothing").empty());
    CHECK(!deleteEntry(doc, "Nothing", "Tracery delete"));

    // the step graph alone: one undo step, the design and its pattern untouched
    const size_t undoBefore = doc.undoCount();
    CHECK(deleteEntry(doc, "Rose", "Tracery delete Rose"));
    CHECK(doc.undoCount() == undoBefore + 1);
    CHECK(entries(doc).size() == 4 && !loadGraph(doc, "Rose") && productObjects(doc, "Rose").empty());
    CHECK(doc.undo());
    CHECK(entries(doc).size() == 5 && loadGraph(doc, "Rose").has_value() && doc.objects().size() == objectsBefore);

    // the design: its curves, its bars, its pattern and both solids, one undo step
    const size_t mark = doc.undoCount();
    CHECK(deleteEntry(doc, design, "Tracery delete " + design));
    CHECK(doc.undoCount() == mark + 1);
    const auto left = entries(doc);
    CHECK(left.size() == 1 && left[0].name == "Rose");
    CHECK(designNames(doc).empty() && patternNames(doc).empty() && solidNames(doc).empty());
    CHECK(doc.objects().size() == productObjects(doc, "Rose").size());  // nothing of the others is left in the model
    CHECK(doc.undo());
    CHECK(entries(doc).size() == 5 && designNames(doc).size() == 1 && barsOf(doc, design) != 0 && doc.objects().size() == objectsBefore);

    // a pattern: its solid goes, the design stays
    CHECK(deleteEntry(doc, field, "Tracery delete " + field));
    CHECK(patternNames(doc).empty() && solidNames(doc).size() == 1 && designNames(doc).size() == 1);
}

TEST(tracery_table_design_rows)
{
    // the options that apply: no row of a value that changes nothing
    MotifSpec s;
    auto names = [](const std::vector<dn::OptionState>& o) {
        std::string all;
        for (const auto& x : o) all += x.name + " ";
        return all;
    };
    s.frame = "circle", s.motif = "foils";
    CHECK(names(designOptions(s)) == "Frame Motif Count Size BarWidth Layers Cusps Depth ");
    s.frame = "arch";
    CHECK(names(designOptions(s)).find("Arch Lights Jambs") != std::string::npos && names(designOptions(s)).find("Height") == std::string::npos);
    s.frame = "rectangle", s.motif = "fill";
    CHECK(names(designOptions(s)).find("Height") != std::string::npos && names(designOptions(s)).find("Levels") != std::string::npos && names(designOptions(s)).find("Jambs") == std::string::npos);
    // every option that applies has a row, with or without the examples
    const auto rows = designRows(100, false), withExamples = designRows(100, true);
    CHECK(withExamples.size() == rows.size() + 1 && withExamples[0].option == "Example");
    for (const char* frame : {"circle", "arch", "rectangle"})
        for (const std::string& motif : motifNames()) {
            MotifSpec t;
            t.frame = frame, t.motif = motif;
            for (const auto& o : designOptions(t))
                CHECK(std::any_of(rows.begin(), rows.end(), [&](const auto& r) { return r.option == o.name; }));
        }
    // a value taken, as the panel gives it
    std::string why;
    MotifSpec t;
    CHECK(setDesignOption(t, "Count", "7", why) && t.count == 7);
    CHECK(setDesignOption(t, "Frame", "Arch", why) && t.frame == "arch");
    CHECK(setDesignOption(t, "Motif", "petals", why) && t.motif == "petals");
    CHECK(setDesignOption(t, "Cusps", "Yes", why) && t.cusps);
    CHECK(setDesignOption(t, "Size", "150", why) && t.size == 150);
    CHECK(setDesignOption(t, "Height", "Square", why) && t.height == 0);
    CHECK(setDesignOption(t, "Example", "window", why) && t.frame == "arch" && t.lights == 2);
    const MotifSpec before = t;
    CHECK(!setDesignOption(t, "Count", "99", why) && !why.empty() && t.count == before.count);
    CHECK(!setDesignOption(t, "Size", "-3", why) && t.size == before.size);
    CHECK(!setDesignOption(t, "Depth", "-0.06", why) && t.depth == before.depth);  // no depth below 0
    CHECK(!setDesignOption(t, "Frame", "hexagon", why) && t.frame == before.frame);
    CHECK(!setDesignOption(t, "Nothing", "1", why));
    // what the options say is what the spec is: written and read back
    for (const std::string& ex : motifExampleNames()) {
        const auto spec = motifExample(ex);
        CHECK(spec.has_value());
        if (!spec) continue;
        MotifSpec back = *spec;
        for (const auto& o : designOptions(*spec)) CHECK(setDesignOption(back, o.name, o.value, why));
        CHECK(motifText(back) == motifText(*spec));
    }
}

TEST(tracery_table_thumbnail)
{
    // a design: its bars as closed outlines to fill; a step graph: the curves it draws
    const auto spec = motifExample("circles6");
    CHECK(spec.has_value());
    if (!spec) return;
    auto g = motifGraph(*spec, "T");
    CHECK(g.has_value());
    if (!g) return;
    g->plane = ON_Plane(ON_3dPoint(500, 300, 20), ON_3dVector(0, 0, 1));
    const auto pic = thumbnail(*g);
    CHECK(pic.fill && pic.lines.size() >= 7);  // the outline and the openings
    double far = 0;
    for (const auto& l : pic.lines)
        for (const auto& q : l) far = std::max(far, std::hypot(q.x, q.y));
    CHECK(far > 50 && far < 130);  // about its own origin, not where it lies in the model
    auto tre = example("trefoil");
    CHECK(tre.has_value());
    if (!tre) return;
    const auto lines = thumbnail(*tre);
    CHECK(!lines.fill && lines.lines.size() == 11);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) (void)thumbnail(*g);
    std::printf("  [thumbnail] a design's picture %.2f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20);
}

// ---- batch 2 (section 19.2): forms to fill in, what a step is built on, what goes with it, picking in a view

TEST(tracery_table_forms)
{
    const std::vector<OpForm>& forms = opForms();
    CHECK(forms.size() > ops().size());  // an operation written two ways gives two forms, and the three products
    auto find = [&](const std::string& form) -> const OpForm* {
        for (const OpForm& f : forms)
            if (f.form == form) return &f;
        return nullptr;
    };
    const OpForm* cr = find("circle C RADIUS");
    const OpForm* cp = find("circle C P");
    CHECK(cr && cp);
    if (cr && cp) {
        CHECK(cr->fields.size() == 2 && cr->fields[0].item && !cr->fields[1].item);
        CHECK(cp->fields.size() == 2 && cp->fields[0].item && cp->fields[1].item);
        CHECK(!cr->rules && !cr->product && cr->makes == "circle");
        CHECK(composeLine(*cr, "C1", {"O", "R/2"}, "", "half") == "C1 = circle O R/2  # half");
    }
    const OpForm* meet = find("meet A B [rules]");
    CHECK(meet && meet->rules && meet->fields.size() == 2);
    if (meet) CHECK(composeLine(*meet, "P1", {"Outer", "L"}, "near:Top", "") == "P1 = meet Outer L near:Top");
    const OpForm* arr = find("array X P COUNT [ANGLE]");
    CHECK(arr && arr->fields.size() == 4 && arr->fields[3].optional && !arr->fields[2].item && !arr->rules);
    if (arr) {
        CHECK(composeLine(*arr, "Fs", {"F", "O", "n", ""}, "", "") == "Fs = array F O n");
        CHECK(composeLine(*arr, "Fs", {"F", "O", "n", "30"}, "", "") == "Fs = array F O n 30");
    }
    const OpForm* apexr = find("apexr P Q RADIUS [small|large]");
    CHECK(apexr && apexr->rules && apexr->fields.size() == 3);
    const OpForm* xy = find("xy X Y");
    CHECK(xy && !xy->fields[0].item && !xy->fields[1].item);
    const OpForm* arc = find("draw arc CIRCLE from P to Q");
    CHECK(arc && arc->product && arc->fields.size() == 3);
    if (arc) CHECK(composeLine(*arc, "d1", {"F", "A", "B"}, "long offsets -w/2,w/2", "") == "d1: arc F from A to B long offsets -w/2,w/2");
    const OpForm* seg = find("draw segment from P to Q");
    if (seg) CHECK(composeLine(*seg, "d2", {"A", "B"}, "", "") == "d2: segment from A to B");
    // every form's line reads back as what it says (each slot given a name of the right kind)
    Graph base;
    std::string why;
    for (const char* line : {"R = number 50", "O = point 0 0", "Q = point 30 10", "T = point -20 25", "L = line O Q", "M = line O T", "C = circle O R",
                             "D = circle Q 20", "E = circle T 15"})
        CHECK(putLine(base, line, &why));
    int read = 0, made = 0;
    for (const OpForm& f : forms) {
        if (f.op == "number" || f.op == "point") continue;
        // the kind each slot's word asks for, from the words the forms use
        std::vector<std::string> values;
        int points = 0, lines = 0, circles = 0;
        for (const Slot& s : f.fields) {
            if (!s.item) values.push_back(s.name == "COUNT" ? "3" : s.name == "T" ? "0.5" : s.name == "ANGLE" ? "30" : s.name == "FACTOR" ? "2" : "20");
            else if (s.name == "L" || s.name == "L1" || s.name == "L2" || s.name == "LINE") values.push_back(lines++ ? "M" : "L");
            else if (s.name == "CIRCLE" || (s.name == "C" && (f.op == "center" || f.op == "polar")) || (f.op == "tangent" || f.op == "touch" || f.op == "meet"))
                values.push_back(circles == 0 ? "C" : circles == 1 ? "D" : "E"), ++circles;
            else if (s.name == "X" && (f.op == "offset" || f.op == "touching")) values.push_back("C");
            else values.push_back(points == 0 ? "O" : points == 1 ? "Q" : "T"), ++points;
        }
        Graph g = base;
        const std::string name = freeStepName(g, f.makes, f.product);
        const std::string line = composeLine(f, name, values, "", "");
        if (!putLine(g, line, &why)) {
            std::printf("  form '%s' -> '%s': %s\n", f.form.c_str(), line.c_str(), why.c_str());
            continue;
        }
        ++read;
        const Evaluation e = evaluate(g);
        if (f.product) made += e.product(name) && e.product(name)->status == Status::Ok;
        else {
            made += e.item(name) && e.item(name)->status == Status::Ok;
            // and the step is taken apart into the same form again
            std::vector<std::string> back;
            std::string rules;
            const int at = formOf(g, e, name, back, rules);
            CHECK(at >= 0 && opForms()[size_t(at)].form == f.form);
            if (at < 0 || opForms()[size_t(at)].form != f.form)
                std::printf("  step '%s' read as '%s', written as '%s'\n", line.c_str(), at >= 0 ? opForms()[size_t(at)].form.c_str() : "none", f.form.c_str());
            CHECK(back == values || back.size() < values.size());
        }
    }
    std::printf("  forms: %zu, lines that read: %d, worked out: %d\n", forms.size(), read, made);
    CHECK(read == int(forms.size()) - 2);
    CHECK(made >= read - 3);
}

TEST(tracery_table_inputs_and_dependents)
{
    auto g = example("trefoil");
    CHECK(g.has_value());
    if (!g) return;
    const Evaluation e = evaluate(*g);
    CHECK(e.ok());
    CHECK(baseName("Fs.2") == "Fs" && baseName("Outer") == "Outer" && baseName("a.b") == "a.b" && baseName("x.") == "x.");
    // every step's inputs come before it, and are items of the graph
    for (const Item& it : g->items)
        for (const std::string& in : inputsOf(*g, it.name)) {
            CHECK(g->indexOf(baseName(in)) >= 0);
            CHECK(g->indexOf(baseName(in)) < g->indexOf(it.name));
        }
    for (const Product& p : g->products) CHECK(!inputsOf(*g, p.name).empty());
    // a root that everything rests on takes everything built on it; a product takes nothing
    const Item& first = g->items.front();
    const std::vector<std::string> all = dependents(*g, first.name);
    std::printf("  trefoil: %zu steps, %zu products; removing %s takes %zu with it\n", g->items.size(), g->products.size(), first.name.c_str(), all.size());
    CHECK(!all.empty());
    CHECK(std::find(all.begin(), all.end(), first.name) == all.end());
    CHECK(dependents(*g, g->products.front().name).empty());
    // what goes with a step is exactly what refers to it, directly or through others
    for (const Item& it : g->items) {
        const std::vector<std::string> gone = dependents(*g, it.name);
        Graph copy = *g;
        std::vector<std::string> removed;
        removeNamed(copy, it.name, &removed);
        CHECK(removed.size() == gone.size() + 1);
        CHECK(validate(copy).empty());
        for (const std::string& name : gone) CHECK(copy.indexOf(name) < 0 && !copy.product(name));
    }
    CHECK(dependents(*g, "nothing of that name").empty());
    // a step's text without its name; a free name by what the step makes
    CHECK(stepText(*g, first.name) == itemLine(first).substr(itemLine(first).find(" = ") + 3).substr(0, stepText(*g, first.name).size()));
    CHECK(stepText(*g, g->products.front().name).rfind(g->products.front().kind, 0) == 0);
    CHECK(stepText(*g, "nothing") == "");
    Graph h;
    CHECK(freeStepName(h, "point", false) == "P1" && freeStepName(h, "circle", false) == "C1" && freeStepName(h, "line", false) == "L1");
    CHECK(freeStepName(h, "number", false) == "v1" && freeStepName(h, "curves", true) == "d1" && freeStepName(h, "as X", false) == "S1");
    std::string why;
    CHECK(putLine(h, "P1 = point 0 0", &why));
    CHECK(freeStepName(h, "point", false) == "P2");
    // a step taken apart: the form with its values and rules
    Graph t;
    for (const char* line : {"R = number 100", "O = point 0 0", "Outer = circle O R", "A = polar Outer 90", "B = polar Outer 210", "M = mid A B",
                             "F = tangent Outer A B in:Outer near:M", "G = circle O A"})
        CHECK(putLine(t, line, &why));
    const Evaluation te = evaluate(t);
    std::vector<std::string> values;
    std::string rules;
    int at = formOf(t, te, "F", values, rules);
    CHECK(at >= 0 && opForms()[size_t(at)].form == "tangent A B C [rules]");
    CHECK(values == std::vector<std::string>({"Outer", "A", "B"}) && rules == "in:Outer near:M");
    at = formOf(t, te, "Outer", values, rules);
    CHECK(at >= 0 && opForms()[size_t(at)].form == "circle C RADIUS" && rules.empty());
    at = formOf(t, te, "G", values, rules);
    CHECK(at >= 0 && opForms()[size_t(at)].form == "circle C P");
    at = formOf(t, te, "A", values, rules);
    CHECK(at >= 0 && opForms()[size_t(at)].form == "polar C ANGLE");
    CHECK(formOf(t, te, "none", values, rules) == -1);
    CHECK(inputsOf(t, "F") == std::vector<std::string>({"Outer", "A", "B", "M"}));
}

TEST(tracery_table_hit)
{
    Graph g;
    std::string why;
    for (const char* line : {"R = number 100", "O = point 0 0", "Outer = circle O R", "A = polar Outer 0", "B = polar Outer 90", "L = line O A",
                             "S = circle A 20", "Ss = array S O 4"})
        CHECK(putLine(g, line, &why));
    const Evaluation e = evaluate(g);
    CHECK(e.ok());
    const Extent ext = extentOf(e);
    CHECK(std::fabs(ext.mid.x) < 1e-9 && std::fabs(ext.mid.y) < 1e-9 && ext.reach > 120);
    // a view looking straight down, one unit a pixel, the origin at (500, 500), y up
    auto screen = [](Vec2 p, double& x, double& y) {
        x = 500 + p.x, y = 500 - p.y;
        return true;
    };
    CHECK(hitItem(e, screen, 500, 500, 8) == "O");                    // a point
    CHECK(hitItem(e, screen, 500 + 70.7, 500 - 70.7, 8) == "Outer");  // on the big circle, away from everything else
    CHECK(hitItem(e, screen, 500 + 50, 500 + 2, 8) == "L");           // on the line
    CHECK(hitItem(e, screen, 500 + 100, 500, 8) == "A");              // the point wins over the circle and the line through it
    CHECK(hitItem(e, screen, 500, 500 - 100 - 20, 8) == "Ss.1");      // an array's entry: the small circle about B, at its top
    CHECK(hitItem(e, screen, 500 + 100, 500 - 20, 8) == "S");         // the first of the two that lie on each other
    CHECK(hitItem(e, screen, 500 + 40, 500 - 40, 8).empty());         // nothing near
    CHECK(hitItem(e, screen, 500 - 300, 500, 8).empty());             // the line is not followed beyond the construction
    CHECK(hitItem(e, screen, 500 - 140, 500 + 1, 8) == "L");          // but across it
    // nothing seen: nothing hit
    auto blind = [](Vec2, double&, double&) { return false; };
    CHECK(hitItem(e, blind, 500, 500, 8).empty());
    // a failed step is not there to click
    Graph bad = g;
    CHECK(setRoot(bad, "R", "-5", &why));
    const Evaluation be = evaluate(bad);
    CHECK(!be.ok());
    CHECK(hitItem(be, screen, 500 + 70.7, 500 - 70.7, 8).empty());
    // time: the whole of a larger graph under the cursor
    auto big = example("foils");
    if (big) {
        const Evaluation ev = evaluate(*big);
        const auto t0 = std::chrono::steady_clock::now();
        int hits = 0;
        for (int i = 0; i < 200; ++i) hits += !hitItem(ev, screen, 400 + i, 420 + i / 2, 8).empty();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 200;
        std::printf("  hit test on the foils example (%zu steps): %.3f ms a place, %d of 200 hit\n", big->items.size(), ms, hits);
        CHECK(ms < 2.0);
    }
}

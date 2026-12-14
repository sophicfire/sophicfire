// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71D (docs/commands/batch71_blender_unreal.md, "71D 操作即命令"): every action recorded as a command line
// (core/ActionLog.h). Each kind of action is done by hand on one document, its lines are played on a fresh one, and the
// two must be the same; the macro and the Python script made from the lines run the same lines; note lines never run.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Gumball.h"
#include "core/LayerNames.h"
#include "core/Modifiers.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A document worked by hand, with its recorder on the runner's tap (as the window wires it).
struct Hand {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ActionRecorder rec{doc};
    Hand()
    {
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    std::vector<dn::ActionLine> lines() const { return {rec.lines().begin(), rec.lines().end()}; }
    // The Gumball as the window applies it: recorded, then applied as one step.
    void gumball(const ON_Plane& frame, const ON_Xform& xf, bool copy = false)
    {
        rec.beginExplicit();
        rec.gumball(frame, xf, copy);
        dn::applyGumball(doc, xf, copy);
        rec.endExplicit();
    }
    // A panel's edit: one undo step outside any command, then the window's look at the document.
    template <class F> void panel(const char* step, F change)
    {
        doc.beginUndo(step);
        change();
        doc.endUndo();
        rec.flush();
    }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
};

// A fresh document that plays lines as a macro (ReadCommandFile's player).
struct Played {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Played()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onMessage([this](const std::string& m) { said.push_back(m); });
    }
    bool play(const std::string& text)
    {
        player.play(dn::commandFileLines(text), "actions.txt");
        return !player.playing() && player.stoppedAt() == -1;
    }
    std::string why() const
    {
        std::string s;
        for (const auto& l : said) s += l + "\n";
        return s;
    }
};

ON_Xform rot(double angle, const ON_3dVector& axis, const ON_3dPoint& at)
{
    ON_Xform x;
    x.Rotation(angle, axis, at);
    return x;
}

bool near(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-6; }

// The same model: objects (ids, names, colours, layers by name, where their boxes are), layers, modifier stacks.
std::string difference(const dn::Document& a, const dn::Document& b)
{
    if (a.layers().size() != b.layers().size()) return "layer count " + std::to_string(a.layers().size()) + " vs " + std::to_string(b.layers().size());
    for (size_t i = 0; i < a.layers().size(); ++i) {
        const dn::Layer &x = a.layers()[i], &y = b.layers()[i];
        if (!(x.name == y.name && x.color == y.color && x.visible == y.visible && x.locked == y.locked)) return "layer " + x.name + " / " + y.name;
    }
    if (a.currentLayer() != b.currentLayer()) return "current layer";
    if (a.objects().size() != b.objects().size()) return "object count " + std::to_string(a.objects().size()) + " vs " + std::to_string(b.objects().size());
    for (size_t i = 0; i < a.objects().size(); ++i) {
        const dn::Object &x = a.objects()[i], &y = b.objects()[i];
        const std::string at = "object " + std::to_string(x.id);
        if (x.id != y.id) return at + " id " + std::to_string(y.id);
        if (x.name != y.name) return at + " name " + x.name + " / " + y.name;
        if (x.color != y.color) return at + " colour";
        if (dn::layerFullName(a, x.layer) != dn::layerFullName(b, y.layer)) return at + " layer";
        ON_BoundingBox bx, by;
        x.geometry->GetBoundingBox(bx);
        y.geometry->GetBoundingBox(by);
        if (!near(bx.m_min, by.m_min) || !near(bx.m_max, by.m_max)) return at + " box";
        if (bool(x.modifiers) != bool(y.modifiers)) return at + " stack";
        if (x.modifiers) {
            const auto &s = *x.modifiers, &t = *y.modifiers;
            if (s.layers.size() != t.layers.size() || s.editingBase != t.editingBase) return at + " stack layers";
            for (size_t k = 0; k < s.layers.size(); ++k) {
                const auto &m = s.layers[k], &n = t.layers[k];
                if (m.id != n.id || m.kind != n.kind || m.enabled != n.enabled) return at + " layer " + m.id;
                for (const dn::ModParam& p : m.params) {
                    const dn::ModParam* q = n.param(p.name);
                    if (!q) return at + " param " + p.name;
                    if (p.type == dn::ModParamType::Number && std::abs(p.number - q->number) > 1e-9) return at + " " + m.id + "." + p.name;
                }
            }
        }
    }
    return {};
}

// Every line so far, played on a fresh document, gives the same model.
bool replaysSame(const Hand& h, std::string* why = nullptr)
{
    Played p;
    const std::string text = dn::actionsMacroText(h.lines());
    const bool ran = p.play(text);
    std::string diff = ran ? difference(h.doc, p.doc) : "did not run: " + p.player.stopReason();
    if (!diff.empty()) {
        std::printf("    replay: %s\n--- lines\n%s--- said\n%s", diff.c_str(), text.c_str(), p.why().c_str());
        if (why) *why = diff;
        return false;
    }
    return true;
}

bool hasLine(const Hand& h, const std::string& start)
{
    for (const auto& l : h.rec.lines())
        if (l.text.rfind(start, 0) == 0) return true;
    return false;
}

}  // namespace

TEST(actions_71d_words)
{
    CHECK(dn::actionPointWord(P(1, 2.5, -3)) == "1,2.5,-3");
    CHECK(dn::actionNumberWord(0.1 + 0.2) == "0.3");
    CHECK(dn::actionTextWord("Wall") == "Wall");
    CHECK(dn::actionTextWord("Wall A") == "\"Wall A\"");
    CHECK(dn::actionIdsWord({3, 5}) == "#3+#5");
    CHECK(dn::actionIdsWord({}) == "#none");
    // Words naming objects and parts are read only at the prompts that want them.
    dn::Document doc;
    ON_LineCurve line(P(0, 0), P(10, 0));
    const dn::ObjectId c = doc.add(line);
    dn::Prompt sel;
    sel.selectObjects = true;
    auto w = dn::pickWord("#" + std::to_string(c), sel, doc);
    CHECK(w && w->select && w->ids == std::vector<dn::ObjectId>{c});
    CHECK(dn::pickWord("#99", sel, doc) && !dn::pickWord("#99", sel, doc)->error.empty());
    CHECK(!dn::pickWord("5", sel, doc));
    dn::Prompt pt;  // a point prompt: words go to the command
    CHECK(!dn::pickWord("#1", pt, doc));
    dn::Prompt curve;
    curve.pickCurve = true;
    w = dn::pickWord("#" + std::to_string(c) + "@2,0,0", curve, doc);
    CHECK(w && w->input && w->input->kind == dn::Input::Kind::Curve && w->input->object == c && near(w->input->point, P(2, 0)));
    w = dn::pickWord("#" + std::to_string(c), curve, doc);  // no point: half way along
    CHECK(w && w->input && near(w->input->point, P(5, 0)));
    dn::Prompt edges;
    edges.pickEdges = true;
    w = dn::pickWord("#" + std::to_string(c) + "/e2@1,2,3", edges, doc);
    CHECK(w && w->input && w->input->kind == dn::Input::Kind::Edge && w->input->part == 2);
    w = dn::pickWord("#" + std::to_string(c) + "/e1+#" + std::to_string(c) + "/e4", edges, doc);
    CHECK(w && w->input && w->input->kind == dn::Input::Kind::Edges && w->input->parts.size() == 2 && w->input->parts[1].second == 4);
    CHECK(!dn::pickWord("#" + std::to_string(c) + "/f1@0,0,0", edges, doc));  // a face where edges are asked
}

TEST(actions_71d_commands)
{
    Hand h;
    // A toolbar's Box, its corners clicked and its height typed.
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(10, 20)));
    h.run.typed("5");
    CHECK(!h.run.active() && h.doc.objects().size() == 1);
    CHECK(h.rec.lines().size() == 1 && h.rec.lines().back().text == "Box 0,0,0 10,20,0 5");
    CHECK(replaysSame(h));
    // A command cancelled is not recorded.
    h.run.start("Sphere");
    h.run.input(dn::Input::escape());
    CHECK(h.rec.lines().size() == 1);
    // Typed with an option, as a menu's button gives it.
    h.run.start("Sphere");
    h.run.input(dn::Input::picked(P(30, 0)));
    h.run.typed("3");
    CHECK(h.doc.objects().size() == 2);
    CHECK(replaysSame(h));
    // Move with nothing selected: the objects are picked at its prompt, then Enter: written as #id at that prompt.
    const dn::ObjectId sphere = h.last();
    h.doc.clearSelection();
    h.run.start("Move");
    h.doc.select(sphere);  // a click in the viewport
    h.run.input(dn::Input::enter());
    h.run.input(dn::Input::picked(P(30, 0)));
    h.run.input(dn::Input::picked(P(30, 10)));
    CHECK(!h.run.active());
    CHECK(h.rec.lines().back().text == "Move #" + std::to_string(sphere) + " Enter 30,0,0 30,10,0");
    CHECK(replaysSame(h));
    // A selection made before the command: SelID lines before it (with its name when the object has a name of its own).
    h.doc.clearSelection();
    h.doc.select(1);
    h.run.start("Copy");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(0, 40)));
    h.run.input(dn::Input::enter());
    CHECK(hasLine(h, "SelID #1"));
    CHECK(replaysSame(h));
    // Undo is a command too.
    h.run.start("Undo");
    CHECK(h.rec.lines().back().text == "Undo");
    CHECK(replaysSame(h));
}

TEST(actions_71d_gumball)
{
    Hand h;
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(10, 20)));
    h.run.typed("5");
    h.doc.select(h.last());
    ON_Plane frame(P(5, 10, 2.5), ON_3dVector::XAxis, ON_3dVector::YAxis);
    // Move along an arrow.
    h.gumball(frame, ON_Xform::TranslationTransformation(ON_3dVector(7.25, 0, 0)));
    CHECK(h.rec.lines().back().text == "Move 5,10,2.5 12.25,10,2.5" && h.rec.lines().back().source == "gumball");
    CHECK(replaysSame(h));
    frame.origin = P(12.25, 10, 2.5);
    // Turned about Z, then about X (Rotate3D on the axis).
    h.gumball(frame, rot(30 * ON_PI / 180, ON_3dVector::ZAxis, frame.origin));
    CHECK(h.rec.lines().back().text.rfind("Rotate3D 12.25,10,2.5 12.25,10,3.5 30", 0) == 0);
    CHECK(replaysSame(h));
    h.gumball(frame, rot(-45 * ON_PI / 180, ON_3dVector::XAxis, frame.origin));
    CHECK(replaysSame(h));
    // Scaled along one arrow (Scale1D), then all three alike (Scale).
    h.gumball(frame, ON_Xform::ScaleTransformation(frame, 2, 1, 1));
    CHECK(h.rec.lines().back().text.rfind("Scale1D 12.25,10,2.5 2 13.25,10,2.5", 0) == 0);
    CHECK(replaysSame(h));
    h.gumball(frame, ON_Xform::ScaleTransformation(frame, 1.5, 1.5, 1.5));
    CHECK(h.rec.lines().back().text == "Scale 12.25,10,2.5 1.5");
    CHECK(replaysSame(h));
    // Two arrows' scales at once (the frame's own axes): one Scale1D each.
    h.gumball(frame, ON_Xform::ScaleTransformation(frame, 0.5, 3, 1));
    CHECK(replaysSame(h));
    // Option-drag: a copy.
    h.gumball(frame, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 30)), true);
    CHECK(h.rec.lines().back().text.rfind("Copy ", 0) == 0 && h.doc.objects().size() == 2);
    CHECK(replaysSame(h));
    // Something that is none of these (a shear) is a note.
    ON_Xform shear = ON_Xform::IdentityTransformation;
    shear.m_xform[0][1] = 0.5;
    const auto none = dn::gumballLines(frame, shear, false);
    CHECK(none.empty());
}

TEST(actions_71d_layers_properties)
{
    Hand h;
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(10, 20)));
    h.run.typed("5");
    h.run.start("Sphere");
    h.run.input(dn::Input::picked(P(30, 0)));
    h.run.typed("3");
    const dn::ObjectId box = 1, sphere = h.last();
    // The Layers panel: a new layer, its colour, another layer turned off and locked, the current one.
    int walls = -1;
    h.panel("Layer", [&] {
        dn::Layer l = h.doc.newLayer();
        l.name = "Walls";
        l.color = ON_Color(200, 40, 40);
        walls = h.doc.addLayer(l);
    });
    CHECK(hasLine(h, "-Layer New Walls #c82828"));
    CHECK(replaysSame(h));
    h.panel("Layer", [&] {
        dn::Layer l = h.doc.layers()[size_t(walls)];
        l.color = ON_Color(10, 200, 30);
        h.doc.setLayer(walls, l);
    });
    CHECK(h.rec.lines().back().text == "-Layer Color Walls #0ac81e Enter");
    CHECK(replaysSame(h));
    h.panel("Layer", [&] {
        dn::Layer l = h.doc.newLayer();
        l.name = "Glass Panes";
        h.doc.addLayer(l);
    });
    const int glass = int(h.doc.layers().size()) - 1;
    h.panel("Layer", [&] {
        dn::Layer l = h.doc.layers()[size_t(glass)];
        l.visible = false;
        l.locked = true;
        h.doc.setLayer(glass, l);
    });
    CHECK(hasLine(h, "-Layer Off \"Glass Panes\" Enter") && hasLine(h, "-Layer Lock \"Glass Panes\" Enter"));
    CHECK(replaysSame(h));
    h.panel("Layer", [&] { h.doc.setCurrentLayer(walls); });
    CHECK(h.rec.lines().back().text == "-Layer Current Walls Enter");
    CHECK(replaysSame(h));
    // Renamed and deleted.
    h.panel("Layer", [&] {
        dn::Layer l = h.doc.layers()[size_t(glass)];
        l.name = "Glass";
        h.doc.setLayer(glass, l);
    });
    CHECK(h.rec.lines().back().text == "-Layer Rename \"Glass Panes\" Glass Enter");
    CHECK(replaysSame(h));
    h.panel("Layer", [&] { h.doc.deleteLayer(glass); });
    CHECK(h.rec.lines().back().text == "-Layer Delete Glass Enter");
    CHECK(replaysSame(h));
    // The Properties panel on the selection: a name, a colour, a layer (each selects its objects first).
    h.doc.clearSelection();
    h.doc.select(box);
    h.panel("Properties", [&] { h.doc.setObjectName(box, "Wall A"); });
    CHECK(h.rec.lines().back().text == "SetObjectName \"Wall A\"");
    CHECK(replaysSame(h));
    h.doc.select(sphere);
    h.panel("Properties", [&] {
        h.doc.setObjectColor(box, ON_Color(0, 0, 255));
        h.doc.setObjectColor(sphere, ON_Color(0, 0, 255));
    });
    CHECK(h.rec.lines().back().text == "SetObjectColor #0000ff");
    CHECK(replaysSame(h));
    h.panel("Properties", [&] { h.doc.setObjectLayer(sphere, walls); });
    CHECK(h.rec.lines().back().text == "ChangeLayer Walls");
    CHECK(replaysSame(h));
    h.panel("Properties", [&] { h.doc.setObjectColor(sphere, ON_Color::UnsetColor); });
    CHECK(h.rec.lines().back().text == "SetObjectColor ByLayer");
    CHECK(replaysSame(h));
    // The named box alone selected: SelID #id with its name (card CODEGEN2: not SelName, which picks every object of a name).
    h.doc.clearSelection();
    h.doc.select(box);
    h.run.start("Move");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(0, -5)));
    CHECK(hasLine(h, "SelID #" + std::to_string(box) + " \"Wall A\""));
    CHECK(replaysSame(h));
    // A change with no command form (a print width): a note with its step's name.
    h.panel("Print width", [&] { h.doc.setObjectPrintWidth(box, 0.5); });
    CHECK(h.rec.lines().back().note && h.rec.lines().back().text.rfind("Print width", 0) == 0);
}

TEST(actions_71d_modifiers)
{
    Hand h;
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(4, 4)));
    h.run.typed("24");
    const dn::ObjectId box = h.last();
    h.doc.select(box);
    // The modifier panel's Add (the type's values that suit the object), then a value, a switch, a second layer moved first.
    auto add = [&](dn::ModKind k) {
        h.panel("AddModifier", [&] {
            const dn::Object* o = h.doc.find(box);
            auto s = dn::stackOf(h.doc, *o);
            const auto input = dn::evaluateStack(*s, h.doc.absoluteTolerance(), true).geometry;
            dn::Modifier m = dn::defaultModifier(k, input ? *input : *o->geometry, ON_Plane::World_xy);
            m.id = "m" + std::to_string(s->nextId++);
            s->layers.push_back(m);
            s->cache.resize(s->layers.size());
            dn::applyStack(h.doc, box, s);
        });
    };
    add(dn::ModKind::Twist);
    CHECK(h.rec.lines().back().text == "AddModifier Type=Twist" && h.rec.lines().back().source == "modifiers");
    CHECK(replaysSame(h));
    auto edit = [&](const char* step, auto f) {
        h.panel(step, [&] {
            auto s = std::make_shared<dn::ModifierStack>(*h.doc.find(box)->modifiers);
            f(*s);
            s->cache.clear();
            s->cache.resize(s->layers.size());
            dn::applyStack(h.doc, box, s);
        });
    };
    edit("EditModifiers", [&](dn::ModifierStack& s) {
        std::string why;
        dn::setParam(s.layers[0], "Degrees", "75", &h.doc, why);
    });
    CHECK(h.rec.lines().back().text == "EditModifiers Layer=m1 Degrees=75");
    CHECK(replaysSame(h));
    add(dn::ModKind::Taper);
    edit("EditModifiers", [&](dn::ModifierStack& s) { s.layers[0].enabled = false; });
    CHECK(h.rec.lines().back().text == "EditModifiers Layer=m1 On=No");
    CHECK(replaysSame(h));
    edit("EditModifiers", [&](dn::ModifierStack& s) { std::swap(s.layers[0], s.layers[1]); });
    CHECK(h.rec.lines().back().text == "EditModifiers Layer=m2 Move=0");
    CHECK(replaysSame(h));
    edit("EditModifiers", [&](dn::ModifierStack& s) { s.layers.erase(s.layers.begin() + 1); });
    CHECK(h.rec.lines().back().text == "EditModifiers Layer=m1 Remove=Yes");
    CHECK(replaysSame(h));
    h.panel("CollapseModifiers", [&] { dn::collapseStack(h.doc, box, -1); });
    CHECK(h.rec.lines().back().text == "CollapseModifiers Enter");
    CHECK(replaysSame(h));
}

TEST(actions_71d_notes_never_run)
{
    Hand h;
    // A box dragged over curves (no command form): the run is a note.
    h.rec.note("a brush stroke in Sculpt", "command");
    h.run.start("Point");
    h.run.input(dn::Input::picked(P(1, 1)));
    CHECK(h.rec.lines().size() == 2 && h.rec.lines()[0].note && !h.rec.lines()[1].note);
    const std::string macro = dn::actionsMacroText(h.lines());
    CHECK(macro.find("# note: a brush stroke in Sculpt\n") != std::string::npos);
    // A note that reads like a command is still not run.
    std::vector<dn::ActionLine> tricky = h.lines();
    tricky.insert(tricky.begin(), dn::ActionLine{"Sphere 0,0,0 50", true, false, "edit", 0});
    Played p;
    CHECK(p.play(dn::actionsMacroText(tricky)));
    CHECK(p.doc.objects().size() == 1 && ON_Point::Cast(p.doc.objects()[0].geometry.get()));
    // In Python a note is a comment.
    const std::string py = dn::actionsPythonText(tricky);
    CHECK(py.find("# note: Sphere 0,0,0 50\n") != std::string::npos);
    CHECK(dn::actionsFromPython(py) == std::vector<std::string>{"Point 1,1,0"});
}

TEST(actions_71d_macro_and_python_same)
{
    Hand h;
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(10, 20)));
    h.run.typed("5");
    h.doc.select(h.last());
    h.panel("Properties", [&] { h.doc.setObjectName(1, "Wall \"North\""); });  // a quote cannot go in a word: dropped
    h.gumball(ON_Plane(P(5, 10, 2.5), ON_3dVector::XAxis, ON_3dVector::YAxis), ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 3)));
    h.rec.note("something by hand", "edit");
    // The macro (ReadCommandFile's format) and the Python script give the same lines and the same model.
    const std::string py = dn::actionsPythonText(h.lines());
    std::string fromPy;
    for (const std::string& l : dn::actionsFromPython(py)) fromPy += l + "\n";
    std::string fromMacro;
    for (const auto& l : dn::commandFileLines(dn::actionsMacroText(h.lines()))) fromMacro += l.text + "\n";
    CHECK(fromPy == fromMacro);
    Played a, b;
    CHECK(a.play(dn::actionsMacroText(h.lines())));
    CHECK(b.play(fromPy));
    CHECK(difference(a.doc, b.doc).empty());
    CHECK(a.doc.objects().size() == 1 && a.doc.objects()[0].name == "Wall North");
}

TEST(actions_71d_picks_inside_commands)
{
    Hand h;
    // Objects picked at a command's second "select" prompt (BooleanDifference's cutters): #id words at each prompt.
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(0, 0)));
    h.run.input(dn::Input::picked(P(10, 10)));
    h.run.typed("10");
    h.run.start("Box");
    h.run.input(dn::Input::picked(P(5, 5)));
    h.run.input(dn::Input::picked(P(15, 15)));
    h.run.typed("10");
    h.doc.clearSelection();
    h.run.start("BooleanDifference");
    h.doc.select(1);
    h.run.input(dn::Input::enter());
    h.doc.select(2);
    h.run.input(dn::Input::enter());
    if (h.run.active()) h.run.input(dn::Input::enter());
    CHECK(!h.run.active());
    CHECK(h.rec.lines().back().text.rfind("BooleanDifference #1 Enter #2 Enter", 0) == 0);
    CHECK(replaysSame(h));
    // Curves picked (BlendCrv): #id@x,y,z.
    h.run.start("Line");
    h.run.input(dn::Input::picked(P(0, 30)));
    h.run.input(dn::Input::picked(P(10, 30)));
    const dn::ObjectId a = h.last();
    h.run.start("Line");
    h.run.input(dn::Input::picked(P(20, 35)));
    h.run.input(dn::Input::picked(P(30, 35)));
    const dn::ObjectId b = h.last();
    h.doc.clearSelection();
    h.run.start("BlendCrv");
    h.run.input(dn::Input::pickedCurve(a, P(9, 30)));
    h.run.input(dn::Input::pickedCurve(b, P(21, 35)));
    for (int k = 0; k < 3 && h.run.active(); ++k) h.run.input(dn::Input::enter());
    CHECK(!h.run.active());
    CHECK(h.rec.lines().back().text.find("#" + std::to_string(a) + "@9,30,0") != std::string::npos);
    CHECK(replaysSame(h));
    // A SetObjectName run as a command on a named object: selected by its name as it was before.
    h.doc.clearSelection();
    h.doc.select(a);
    h.run.start("SetObjectName", "First");
    h.doc.clearSelection();
    h.doc.select(b);
    h.run.start("SetObjectName", "Other");
    h.doc.clearSelection();
    h.doc.select(a);
    h.run.start("SetObjectName", "Second");
    CHECK(h.doc.find(a)->name == "Second" && hasLine(h, "SelID #" + std::to_string(a) + " First"));
    CHECK(replaysSame(h));
}

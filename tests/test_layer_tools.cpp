// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Layer, DupLayer, OneLayerOn, OneLayerOff, IsolateLock, UnisolateLock, LockSwap, HighlightObjectLayers,
// LayerStateManager (docs/commands/layer_tools.md, section 5). Row 7's panel side is in test_layers_panel.cpp.
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/LayerNames.h"
#include "core/LayerTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// Layers A, B (with a sublayer B::Sub) and C, one line on each of A, B, C; A current.
struct Setup {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    int a = -1, b = -1, sub = -1, c = -1;
    dn::ObjectId oa = 0, ob = 0, oc = 0;
    Setup()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        auto layer = [&](const char* name, ON_Color col, int parent = -1) {
            dn::Layer l;
            l.name = name;
            l.color = col;
            l.parent = parent;
            return doc.addLayer(l);
        };
        a = layer("A", ON_Color(200, 0, 0));
        b = layer("B", ON_Color(0, 120, 0));
        sub = layer("Sub", ON_Color(0, 0, 200), b);
        c = layer("C", ON_Color(90, 90, 90));
        doc.setCurrentLayer(a);
        oa = doc.add(ON_LineCurve(P(0, 0), P(10, 0)), a);
        ob = doc.add(ON_LineCurve(P(0, 1), P(10, 1)), b);
        oc = doc.add(ON_LineCurve(P(0, 2), P(10, 2)), c);
        doc.clearUndo();
    }
    void enter() { run.input(dn::Input::enter()); }
    const dn::Layer& L(int i) const { return doc.layers()[size_t(i)]; }
    int onLayer(int layer) const
    {
        int n = 0;
        for (const auto& o : doc.objects()) n += o.layer == layer ? 1 : 0;
        return n;
    }
    bool saidAny(const std::string& part) const
    {
        for (const auto& s : said)
            if (s.find(part) != std::string::npos) return true;
        return false;
    }
};
}  // namespace

TEST(layer_tools_1_dup_layer)
{
    Setup s;
    // B made locked and with a linetype-less look of its own, so "the same properties" means something.
    dn::Layer lb = s.L(s.b);
    lb.locked = true;
    s.doc.setLayer(s.b, lb);
    s.doc.clearUndo();
    const size_t layers = s.doc.layers().size(), objects = s.doc.objects().size();
    s.run.typed("DupLayer");
    CHECK(s.run.active() && s.run.prompt().options.size() == 1 && s.run.prompt().options[0].name == "Objects" &&
          s.run.prompt().options[0].value == "Yes");
    s.run.typed("B");
    CHECK(!s.run.active());
    const int copy = dn::findLayer(s.doc, "B 副本");
    CHECK(copy >= 0);
    CHECK(s.doc.layers().size() == layers + 2);  // B 副本 and its sublayer Sub 副本
    CHECK(s.L(copy).color == s.L(s.b).color && s.L(copy).locked && s.L(copy).visible && s.L(copy).parent == s.L(s.b).parent &&
          s.L(copy).linetype == s.L(s.b).linetype);
    const int subCopy = dn::findLayer(s.doc, "Sub 副本");
    CHECK(subCopy >= 0 && s.L(subCopy).parent == copy && s.L(subCopy).color == s.L(s.sub).color);
    CHECK(s.onLayer(copy) == 1 && s.doc.objects().size() == objects + 1);
    // The copy is the same line.
    for (const auto& o : s.doc.objects())
        if (o.layer == copy) {
            const auto* line = ON_LineCurve::Cast(o.geometry.get());
            CHECK(line && line->PointAtStart().DistanceTo(P(0, 1)) < 1e-12 && line->PointAtEnd().DistanceTo(P(10, 1)) < 1e-12);
            CHECK(o.id != s.ob);
        }
    CHECK(s.saidAny("copied to B 副本") && s.saidAny("1 object copied"));
    // One undo step puts everything back.
    CHECK(s.doc.undoName() == "DupLayer");
    s.doc.undo();
    CHECK(s.doc.layers().size() == layers && s.doc.objects().size() == objects && dn::findLayer(s.doc, "B 副本") < 0);
    // A second copy is named apart; Objects=No copies the layer only, and is remembered.
    s.run.typed("DupLayer");
    s.run.typed("Objects=No");
    CHECK(s.run.prompt().options[0].value == "No");
    s.run.typed("B");
    s.run.typed("DupLayer");
    CHECK(s.run.prompt().options[0].value == "No");  // the last choice kept
    s.run.typed("Objects");                         // toggled back
    s.run.typed("B");
    CHECK(dn::findLayer(s.doc, "B 副本") >= 0 && dn::findLayer(s.doc, "B 副本 2") >= 0);
    CHECK(s.onLayer(dn::findLayer(s.doc, "B 副本")) == 0 && s.onLayer(dn::findLayer(s.doc, "B 副本 2")) == 1);
    // Enter takes the layer picked in the Layers panel.
    s.run.setLayerToolHooks([&] { return s.c; }, {}, {});
    s.run.typed("DupLayer");
    CHECK(s.run.prompt().text.find("Enter: C") != std::string::npos);
    s.enter();
    CHECK(dn::findLayer(s.doc, "C 副本") >= 0);
}

TEST(layer_tools_2_one_layer_on)
{
    Setup s;
    CHECK(s.doc.currentLayer() == s.a);
    s.run.typed("OneLayerOn");
    s.run.typed("B");
    CHECK(!s.run.active());
    CHECK(s.doc.currentLayer() == s.b && s.L(s.b).visible);
    CHECK(!s.L(s.a).visible && !s.L(s.c).visible);
    CHECK(s.L(s.sub).visible);  // its own sublayer stays as it was
    for (int i = 0; i < int(s.doc.layers().size()); ++i)
        if (i != s.b && i != s.sub) CHECK(!s.L(i).visible);
    CHECK(s.doc.undoName() == "OneLayerOn");
    s.doc.undo();
    CHECK(s.doc.currentLayer() == s.a && s.L(s.a).visible && s.L(s.c).visible);
    // A sublayer: its parent stays on (otherwise it would not show), and becomes... the sublayer is current.
    s.run.typed("OneLayerOn");
    s.run.typed("B::Sub");
    CHECK(s.doc.currentLayer() == s.sub && s.L(s.sub).visible && s.L(s.b).visible && s.doc.layerShown(s.sub));
    CHECK(!s.L(s.a).visible && !s.L(s.c).visible);
    // The object on B (the parent) still shows; on A and C not.
    CHECK(s.doc.isVisible(*s.doc.find(s.ob)) && !s.doc.isVisible(*s.doc.find(s.oa)) && !s.doc.isVisible(*s.doc.find(s.oc)));
}

TEST(layer_tools_3_one_layer_off)
{
    Setup s;
    std::vector<bool> before;
    for (const auto& l : s.doc.layers()) before.push_back(l.visible);
    s.run.typed("OneLayerOff");
    s.run.typed("C");
    CHECK(!s.run.active() && !s.L(s.c).visible);
    for (int i = 0; i < int(s.doc.layers().size()); ++i)
        if (i != s.c) CHECK(s.L(i).visible == before[size_t(i)]);
    CHECK(s.doc.undoName() == "OneLayerOff");
    // The current layer cannot be turned off: said, and the command keeps asking.
    s.run.typed("OneLayerOff");
    s.run.typed("A");
    CHECK(s.run.active() && s.L(s.a).visible && s.saidAny("cannot be turned off"));
    s.run.input(dn::Input::escape());
}

TEST(layer_tools_4_isolate_lock)
{
    Setup s;
    const dn::ObjectId od = s.doc.add(ON_LineCurve(P(0, 3), P(10, 3)), s.a);
    s.doc.setState(s.oc, false, true);  // locked already
    s.doc.setSelection({s.oa, s.ob});
    s.run.typed("IsolateLock");
    CHECK(!s.run.active());
    CHECK(!s.doc.find(s.oa)->locked && !s.doc.find(s.ob)->locked && s.doc.find(od)->locked && s.doc.find(s.oc)->locked);
    CHECK(s.saidAny("1 object locked; 2 objects left unlocked"));
    s.run.typed("UnisolateLock");
    CHECK(!s.doc.find(od)->locked);
    CHECK(s.doc.find(s.oc)->locked);  // locked before IsolateLock: stays so
    CHECK(s.saidAny("1 object unlocked"));
    // Again with nothing remembered: says so.
    s.run.typed("UnisolateLock");
    CHECK(s.saidAny("Nothing to unlock"));
    // Without a selection it asks for one.
    s.doc.clearSelection();
    s.run.typed("IsolateLock");
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    s.doc.setSelection({s.oa});
    s.enter();
    CHECK(!s.run.active() && s.doc.find(s.ob)->locked && s.doc.find(od)->locked && !s.doc.find(s.oa)->locked);
    // One undo step.
    s.doc.undo();
    CHECK(!s.doc.find(s.ob)->locked && !s.doc.find(od)->locked && s.doc.find(s.oc)->locked);
}

TEST(layer_tools_5_lock_swap)
{
    Setup s;
    s.doc.setState(s.oa, false, true);
    s.run.typed("LockSwap");
    CHECK(!s.run.active());
    CHECK(!s.doc.find(s.oa)->locked && s.doc.find(s.ob)->locked && s.doc.find(s.oc)->locked);
    CHECK(s.saidAny("1 object unlocked, 2 objects locked."));
    s.run.typed("LockSwap");
    CHECK(s.doc.find(s.oa)->locked && !s.doc.find(s.ob)->locked && !s.doc.find(s.oc)->locked);
    s.doc.undo();
    CHECK(!s.doc.find(s.oa)->locked && s.doc.find(s.ob)->locked);
}

TEST(layer_tools_6_layer_states)
{
    Setup s;
    s.run.typed("LayerStateManager");
    CHECK(s.run.active() && s.run.prompt().options.size() == 4 && s.saidAny("No layer states saved yet"));
    s.run.typed("Save");
    s.run.typed("方案一");
    CHECK(s.run.active() && s.saidAny("\"方案一\" saved"));
    s.enter();
    CHECK(!s.run.active() && s.doc.layerStates().size() == 1);
    // Change switches: C off, B locked, A's line... A current stays.
    dn::Layer lc = s.L(s.c);
    lc.visible = false;
    s.doc.setLayer(s.c, lc);
    dn::Layer lb = s.L(s.b);
    lb.locked = true;
    s.doc.setLayer(s.b, lb);
    s.run.typed("LayerStateManager");
    s.run.typed("Restore");
    s.run.typed("方案一");
    s.enter();
    CHECK(s.L(s.c).visible && !s.L(s.b).locked);
    CHECK(s.doc.undoName() == "LayerStateManager");
    s.doc.undo();
    CHECK(!s.L(s.c).visible && s.L(s.b).locked);
    s.doc.redo();
    // A state that turns the current layer off: another layer becomes current.
    dn::Layer la = s.L(s.b);
    s.doc.setCurrentLayer(s.b);
    la = s.L(s.a);
    la.visible = false;
    s.doc.setLayer(s.a, la);
    std::string why;
    CHECK(dn::saveLayerState(s.doc, "A off", &why));
    s.doc.setCurrentLayer(s.a);
    CHECK(dn::restoreLayerState(s.doc, "A off", &why));
    CHECK(!s.L(s.a).visible && s.doc.currentLayer() != s.a && s.doc.layerShown(s.doc.currentLayer()));
    // Rename and delete.
    CHECK(dn::renameLayerState(s.doc, "A off", "Without A", &why) && dn::findLayerState(s.doc, "without a") == 1);
    CHECK(!dn::renameLayerState(s.doc, "Without A", "方案一", &why));
    CHECK(dn::deleteLayerState(s.doc, "Without A", &why) && s.doc.layerStates().size() == 1);
    // Saved and opened again: the state is still there, and restores.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_layer_states.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.layerStates().size() == 1 && back.layerStates()[0] == s.doc.layerStates()[0]);
    const int bc = dn::findLayer(back, "C");
    dn::Layer off = back.layers()[size_t(bc)];
    off.visible = false;
    back.setLayer(bc, off);
    CHECK(dn::restoreLayerState(back, "方案一", &why) && back.layers()[size_t(bc)].visible);
    std::filesystem::remove(path);
    // Encoding survives names with tabs and backslashes; text that is not ours gives none.
    std::vector<dn::LayerState> odd{{"a\tb\\c", {{"X::Y", false, true}}}};
    CHECK(dn::decodeLayerStates(dn::encodeLayerStates(odd)) == odd);
    CHECK(dn::decodeLayerStates("something else").empty());
    // With a window, the command opens it.
    bool shown = false;
    s.run.setLayerToolHooks({}, {}, [&] { shown = true; });
    s.run.typed("LayerStateManager");
    CHECK(shown && !s.run.active());
}

TEST(layer_tools_7_highlight_object_layers)
{
    Setup s;
    const dn::ObjectId os = s.doc.add(ON_LineCurve(P(0, 4), P(10, 4)), s.sub);
    std::vector<int> highlighted;
    s.run.setLayerToolHooks({}, [&](const std::vector<int>& l) { highlighted = l; }, {});
    s.doc.setSelection({s.oc, os});
    const size_t steps = s.doc.undoCount();
    s.run.typed("HighlightObjectLayers");
    CHECK(!s.run.active());
    CHECK((highlighted == std::vector<int>{s.sub, s.c}));
    CHECK(s.saidAny("Layers: B::Sub, C."));
    CHECK(s.doc.undoCount() == steps);  // nothing changed, no undo step
    // Without a selection it asks.
    s.doc.clearSelection();
    s.run.typed("HighlightObjectLayers");
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    s.doc.setSelection({s.oa});
    s.enter();
    CHECK((highlighted == std::vector<int>{s.a}));
}

TEST(layer_tools_layer_command_lists)
{
    Setup s;
    s.run.typed("Layer");
    CHECK(!s.run.active() && s.saidAny("Layers:"));
}

// Card B-B (docs/commands/buttons_finish.md): the Layers panel's New Sublayer, Move Up, Move Down and Move To Parent as
// commands (NewSublayer, MoveLayerUp, MoveLayerDown, MoveLayerToParent); each one undo step, objects keep their layers.
namespace {
// The names of the layers in that layer (-1: the top level), in the panel's order (the table's).
std::vector<std::string> inside(const dn::Document& d, const std::string& parent)
{
    const int p = parent.empty() ? -1 : dn::findLayer(d, parent);
    std::vector<std::string> out;
    for (const auto& l : d.layers())
        if (l.parent == p) out.push_back(l.name);
    return out;
}
// The name of the layer an object is on.
std::string layerNameOf(const dn::Document& d, dn::ObjectId id)
{
    for (const auto& o : d.objects())
        if (o.id == id) return d.layers()[size_t(o.layer)].name;
    return {};
}
std::vector<std::string> tail(std::vector<std::string> v, size_t n) { return {v.end() - long(std::min(n, v.size())), v.end()}; }
}  // namespace

TEST(layer_tools_8_move_layers)
{
    Setup s;
    const dn::ObjectId osub = s.doc.add(ON_LineCurve(P(0, 3), P(10, 3)), s.sub);
    s.doc.clearUndo();
    const auto table = s.doc.layers();
    CHECK((tail(inside(s.doc, ""), 3) == std::vector<std::string>{"A", "B", "C"}));
    // Up: C before B; the objects, the sublayer and the current layer follow their layers.
    s.run.start("MoveLayerUp", "C");
    CHECK(!s.run.active() && s.doc.undoName() == "MoveLayerUp");
    CHECK((tail(inside(s.doc, ""), 3) == std::vector<std::string>{"A", "C", "B"}));
    CHECK(layerNameOf(s.doc, s.oa) == "A" && layerNameOf(s.doc, s.ob) == "B" && layerNameOf(s.doc, s.oc) == "C" &&
          layerNameOf(s.doc, osub) == "Sub");
    CHECK((inside(s.doc, "B") == std::vector<std::string>{"Sub"}));
    CHECK(s.doc.layers()[size_t(s.doc.currentLayer())].name == "A");
    CHECK(s.saidAny("moved up"));
    // One undo puts the table back as it was.
    s.doc.undo();
    CHECK(s.doc.layers() == table && layerNameOf(s.doc, s.oc) == "C" && layerNameOf(s.doc, osub) == "Sub");
    s.doc.redo();
    CHECK((tail(inside(s.doc, ""), 3) == std::vector<std::string>{"A", "C", "B"}));
    s.doc.undo();
    // Down: A after B (Sub goes with B).
    s.run.start("MoveLayerDown", "A");
    CHECK((tail(inside(s.doc, ""), 3) == std::vector<std::string>{"B", "A", "C"}) && s.doc.undoName() == "MoveLayerDown");
    CHECK(layerNameOf(s.doc, s.oa) == "A" && layerNameOf(s.doc, osub) == "Sub" && s.doc.layers()[size_t(s.doc.currentLayer())].name == "A");
    s.doc.undo();
    CHECK(s.doc.layers() == table);
    // The last layer cannot go down, the first cannot go up: said, nothing changed.
    s.run.start("MoveLayerDown", "C");
    CHECK(s.saidAny("last already") && s.doc.layers() == table);
    s.run.start("MoveLayerUp", "Default");
    CHECK(s.saidAny("first already") && s.doc.layers() == table);
    // A sublayer alone among its siblings cannot move either.
    s.run.start("MoveLayerUp", "B::Sub");
    CHECK(s.doc.layers() == table);
    // To parent: Sub out of B, right after B, with its object.
    s.run.start("MoveLayerToParent", "B::Sub");
    CHECK(s.doc.undoName() == "MoveLayerToParent");
    CHECK((tail(inside(s.doc, ""), 4) == std::vector<std::string>{"A", "B", "Sub", "C"}) && inside(s.doc, "B").empty());
    CHECK(layerNameOf(s.doc, osub) == "Sub" && s.saidAny("moved up a level: Sub"));
    s.doc.undo();
    CHECK(s.doc.layers() == table && (inside(s.doc, "B") == std::vector<std::string>{"Sub"}));
    // A top-level layer has no parent to leave.
    s.run.start("MoveLayerToParent", "C");
    CHECK(s.saidAny("top level already") && s.doc.layers() == table);
    // New sublayer: inside A, current, one undo step.
    s.run.start("NewSublayer", "A");
    const std::vector<std::string> inA = inside(s.doc, "A");
    CHECK(inA.size() == 1 && s.doc.layers()[size_t(s.doc.currentLayer())].name == inA[0] && s.doc.undoName() == "NewSublayer");
    // Enter takes the layer picked in the Layers panel.
    s.run.setLayerToolHooks([&] { return dn::findLayer(s.doc, inA[0]); }, {}, {});
    s.run.typed("MoveLayerToParent");
    CHECK(s.run.active());
    s.enter();
    CHECK(inside(s.doc, "A").empty() && s.doc.layers()[size_t(dn::findLayer(s.doc, inA[0]))].parent == -1);
    // Right after A among the top-level layers.
    const auto top = inside(s.doc, "");
    const auto at = std::find(top.begin(), top.end(), "A");
    CHECK(at != top.end() && at + 1 != top.end() && *(at + 1) == inA[0]);
    s.doc.undo();
    s.doc.undo();
    CHECK(s.doc.layers() == table);
}

TEST(layer_tools_9_move_layer_in_table)
{
    // The table move itself: deep sublayers, block members and the current layer follow; a layer cannot go under itself.
    Setup s;
    const int inner = [&] {
        dn::Layer l;
        l.name = "Inner";
        l.parent = s.sub;
        return s.doc.addLayer(l);
    }();
    s.doc.setCurrentLayer(inner);
    s.doc.clearUndo();
    std::string why;
    CHECK(!s.doc.setLayerParent(s.b, inner, &why) && !why.empty());
    CHECK(!s.doc.setLayerParent(s.b, s.b, &why));
    CHECK(!s.doc.moveLayerInTable(-1, 0, &why) && !s.doc.moveLayerInTable(0, 99, &why));
    s.doc.beginUndo("x");
    CHECK(s.doc.moveLayerInTable(inner, 0));
    s.doc.endUndo();
    CHECK(s.doc.layers()[0].name == "Inner" && s.doc.layers()[size_t(s.doc.layers()[0].parent)].name == "Sub");
    CHECK(s.doc.currentLayer() == 0);
    CHECK(s.doc.layers()[size_t(dn::findLayer(s.doc, "Sub"))].parent == dn::findLayer(s.doc, "B"));
    CHECK(layerNameOf(s.doc, s.oa) == "A" && layerNameOf(s.doc, s.ob) == "B" && layerNameOf(s.doc, s.oc) == "C");
    s.doc.undo();
    CHECK(s.doc.currentLayer() == inner && s.doc.layers()[size_t(inner)].name == "Inner");
    // The current layer moved under a layer that is off: that layer is turned on, so the current layer stays shown.
    dn::Layer lc = s.L(s.c);
    lc.visible = false;
    s.doc.setLayer(s.c, lc);
    s.doc.beginUndo("x");
    CHECK(s.doc.setLayerParent(s.b, s.c));
    s.doc.endUndo();
    CHECK(s.doc.layerShown(s.doc.currentLayer()) && s.L(s.c).visible);
}

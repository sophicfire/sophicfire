// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ChangeLayer, ChangeToCurrentLayer, CopyToLayer, MatchLayer, SetLayerToObject (docs/commands/object_layers.md, section 5).
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/LayerNames.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Setup {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    std::vector<dn::ObjectId> ids;
    Setup()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        for (int i = 0; i < 3; ++i) ids.push_back(doc.add(ON_LineCurve(P(0, i), P(10, i))));  // on Default
    }
    int layerOf(dn::ObjectId id) const { return doc.find(id)->layer; }
    bool saidAny(const std::string& part) const
    {
        for (const auto& s : said)
            if (s.find(part) != std::string::npos) return true;
        return false;
    }
};
}  // namespace

TEST(object_layers_change_layer)
{
    // 1: three objects to "Layer 02"; a name that does not exist is said, the command keeps asking.
    Setup s;
    s.doc.setSelection(s.ids);
    s.run.typed("ChangeLayer");
    CHECK(s.run.active() && s.run.prompt().options.size() == 1 && s.run.prompt().options[0].name == "New");
    CHECK(s.saidAny("2 Layer 01"));  // the numbered list
    s.run.typed("Walls");
    CHECK(s.run.active() && s.saidAny("No layer \"Walls\""));
    s.run.typed("layer 02");  // case does not matter
    CHECK(!s.run.active());
    const int l2 = dn::findLayer(s.doc, "Layer 02");
    for (auto id : s.ids) CHECK(s.layerOf(id) == l2);
    CHECK(s.saidAny("3 objects moved to layer Layer 02."));
    CHECK(s.doc.selected().size() == 3);  // they stay selected
    // 8: one undo step puts all three back.
    CHECK(s.doc.undoName() == "ChangeLayer");
    s.doc.undo();
    for (auto id : s.ids) CHECK(s.layerOf(id) == 0);
}

TEST(object_layers_change_layer_new)
{
    // 2: New "Walls": the layer is made and the objects go there; undo takes both back.
    Setup s;
    const size_t layers = s.doc.layers().size();
    s.run.typed("ChangeLayer");
    CHECK(s.run.prompt().selectObjects);
    s.doc.setSelection({s.ids[0], s.ids[1]});
    s.run.input(dn::Input::enter());
    s.run.typed("New");
    CHECK(s.run.active() && !s.run.prompt().selectObjects);
    s.run.typed("Walls");
    CHECK(!s.run.active());
    CHECK(s.doc.layers().size() == layers + 1);
    const int walls = dn::findLayer(s.doc, "walls");
    CHECK(walls == int(layers));
    CHECK(s.layerOf(s.ids[0]) == walls && s.layerOf(s.ids[1]) == walls && s.layerOf(s.ids[2]) == 0);
    s.doc.undo();
    CHECK(s.doc.layers().size() == layers && s.layerOf(s.ids[0]) == 0);
    // A name taken already uses that layer (card 76L-1: a command file that makes its layers can run again);
    // "Parent::Child" makes a sublayer.
    s.doc.setSelection({s.ids[2]});
    s.run.typed("ChangeLayer");
    s.run.typed("New");
    s.run.typed("Layer 01");
    CHECK(!s.run.active() && s.saidAny("already"));
    CHECK(s.doc.layers().size() == layers && s.layerOf(s.ids[2]) == 1);
    s.doc.setSelection({s.ids[2]});
    s.run.typed("ChangeLayer");
    s.run.typed("New");
    s.run.typed("Layer 01::Doors");
    CHECK(!s.run.active());
    const int doors = s.layerOf(s.ids[2]);
    CHECK(s.doc.layers()[size_t(doors)].parent == 1 && dn::layerFullName(s.doc, doors) == "Layer 01::Doors");
}

TEST(object_layers_to_current_and_hidden_layer)
{
    // 3: ChangeToCurrentLayer, with the objects selected first: done at once.
    Setup s;
    s.doc.setCurrentLayer(3);
    s.doc.setSelection({s.ids[0]});
    s.run.typed("ChangeToCurrentLayer");
    CHECK(!s.run.active() && s.layerOf(s.ids[0]) == 3);
    // Onto a layer that is off: they go there, are no longer shown or selected, and that is said.
    dn::Layer off = s.doc.layers()[4];
    off.visible = false;
    CHECK(s.doc.setLayer(4, off));
    s.doc.setSelection({s.ids[1]});
    s.run.typed("ChangeLayer");
    s.run.typed("5");  // by number: the fifth in the list is Layer 04
    CHECK(s.layerOf(s.ids[1]) == 4 && !s.doc.isVisible(*s.doc.find(s.ids[1])) && s.doc.selected().empty());
    CHECK(s.saidAny("is off"));
}

TEST(object_layers_copy_to_layer)
{
    // 4: the originals stay, the copies go to the layer and are selected.
    Setup s;
    s.doc.setObjectName(s.ids[0], "Edge");
    s.doc.setSelection({s.ids[0], s.ids[1]});
    s.run.typed("CopyToLayer");
    CHECK(s.run.prompt().options.empty());
    s.run.typed("Layer 03");
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 5);
    CHECK(s.layerOf(s.ids[0]) == 0 && s.layerOf(s.ids[1]) == 0);
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 2);
    for (auto id : sel) {
        CHECK(id != s.ids[0] && id != s.ids[1]);
        CHECK(s.layerOf(id) == 3);
    }
    bool named = false;
    for (auto id : sel) named = named || s.doc.find(id)->name == "Edge";
    CHECK(named);  // a copy keeps its original's attributes
    s.doc.undo();
    CHECK(s.doc.objects().size() == 3);
}

TEST(object_layers_match_layer)
{
    // 5: the objects go to the reference object's layer.
    Setup s;
    const auto ref = s.doc.add(ON_LineCurve(P(0, 9), P(10, 9)), 2);
    s.doc.setSelection({s.ids[0], s.ids[2]});
    s.run.typed("MatchLayer");
    CHECK(s.run.active() && s.run.prompt().pickCurve);
    s.run.input(dn::Input::pickedCurve(0, ON_3dPoint::UnsetPoint));  // nothing under the click: asked again
    CHECK(s.run.active());
    s.run.input(dn::Input::pickedCurve(ref, P(5, 9)));
    CHECK(!s.run.active());
    CHECK(s.layerOf(s.ids[0]) == 2 && s.layerOf(s.ids[2]) == 2 && s.layerOf(s.ids[1]) == 0);
}

TEST(object_layers_set_layer_to_object)
{
    // 6: the current layer becomes the object's; no undo step is added.
    Setup s;
    const auto ref = s.doc.add(ON_LineCurve(P(0, 9), P(10, 9)), 5);
    s.doc.clearUndo();
    s.run.typed("SetLayerToObject");
    CHECK(s.run.prompt().pickCurve);
    s.run.input(dn::Input::pickedCurve(ref, P(1, 9)));
    CHECK(!s.run.active());
    CHECK(s.doc.currentLayer() == 5);
    CHECK(!s.doc.canUndo());
    CHECK(s.saidAny("Current layer: Layer 05."));
}

TEST(object_layers_names)
{
    // 7: a sublayer by its full name, by a short name only it has, and by number; a short name two layers share is not
    // taken.
    dn::Document d;
    dn::Layer a = d.newLayer();
    a.name = "Doors";
    a.parent = 1;
    const int doors1 = d.addLayer(a);
    CHECK(dn::layerFullName(d, doors1) == "Layer 01::Doors");
    CHECK(dn::findLayer(d, "layer 01::doors") == doors1);
    CHECK(dn::findLayer(d, "Doors") == doors1);
    CHECK(dn::findLayer(d, std::to_string(doors1 + 1)) == doors1);
    a.parent = 2;
    const int doors2 = d.addLayer(a);
    std::string why;
    CHECK(dn::findLayer(d, "Doors", &why) == -1 && why.find("Several") != std::string::npos);
    CHECK(dn::findLayer(d, "Layer 02::Doors") == doors2);
    CHECK(dn::findLayer(d, "99") == -1 && dn::findLayer(d, "0") == -1);
    // Through the command: a sublayer's full name.
    dn::CommandRunner run{d};
    const auto id = d.add(ON_LineCurve(P(0, 0), P(1, 0)));
    d.setSelection({id});
    run.typed("ChangeLayer");
    run.typed("Layer 02::Doors");
    CHECK(d.find(id)->layer == doors2);
}

TEST(object_layers_escape)
{
    // 8: Esc at the layer prompt or the reference prompt changes nothing and leaves no undo step.
    Setup s;
    s.doc.clearUndo();
    s.doc.setSelection(s.ids);
    s.run.typed("ChangeLayer");
    s.run.typed("New");
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.layers().size() == 6);
    s.run.typed("MatchLayer");
    s.run.input(dn::Input::escape());
    s.run.typed("CopyToLayer");
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 3);
    for (auto id : s.ids) CHECK(s.layerOf(id) == 0);
    CHECK(!s.doc.canUndo());
}

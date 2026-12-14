// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Layers: the model side of the Layers panel (docs/commands/layers_panel.md, section 5).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

int layerNamed(const dn::Document& d, const std::string& name)
{
    for (size_t i = 0; i < d.layers().size(); ++i)
        if (d.layers()[i].name == name) return int(i);
    return -1;
}

// One undo step around `f`, as the panel makes it.
template <class F> void step(dn::Document& d, F f)
{
    d.beginUndo("Layer");
    f();
    d.endUndo();
}
}  // namespace

TEST(layers_1_file_layers_listed)
{
    dn::Document d;
    const std::string path = std::string(DNURBS_SOURCE_DIR) + "/examples/rhino_made_objects.3dm";
    if (!std::filesystem::exists(path)) {
        std::printf("  (skipped: examples/rhino_made_objects.3dm is not in the public source)\n");
        return;
    }
    CHECK(dn::read3dm(d, path));
    CHECK(layerNamed(d, "Extrusions") >= 0 && layerNamed(d, "Meshes") >= 0 && layerNamed(d, "Notes") >= 0);
    const int m = layerNamed(d, "Meshes");
    CHECK(m >= 0 && d.layers()[size_t(m)].color == ON_Color(30, 110, 200));
}

TEST(layers_3_current_layer)
{
    dn::Document d;
    dn::CommandRunner run{d};
    step(d, [&] { d.setCurrentLayer(3); });
    run.typed("Line");
    run.typed("0,0");
    run.typed("5,0");
    CHECK(d.objects().size() == 1 && d.objects()[0].layer == 3);
    run.typed("Undo");  // the line
    run.typed("Undo");  // the current layer
    CHECK(d.currentLayer() == 0);
    run.typed("Redo");
    CHECK(d.currentLayer() == 3);
}

TEST(layers_4_5_off_and_locked)
{
    dn::Document d;
    const auto a = d.add(ON_LineCurve(P(0, 0), P(1, 0)), 1);
    d.setSelection({a});
    dn::Layer off = d.layers()[1];
    off.visible = false;
    step(d, [&] { CHECK(d.setLayer(1, off)); });
    CHECK(!d.isVisible(*d.find(a)) && !d.isSelectable(*d.find(a)) && d.selected().empty());
    // The current layer cannot be turned off.
    dn::Layer cur = d.layers()[0];
    cur.visible = false;
    std::string why;
    CHECK(!d.setLayer(0, cur, &why) && why.find("current") != std::string::npos);
    d.undo();
    CHECK(d.isVisible(*d.find(a)) && d.isSelectable(*d.find(a)));
    dn::Layer locked = d.layers()[1];
    locked.locked = true;
    step(d, [&] { d.setLayer(1, locked); });
    CHECK(d.isVisible(*d.find(a)) && !d.isSelectable(*d.find(a)));
    // Making a layer that is off current turns it on.
    step(d, [&] { d.setLayer(2, [&] { auto l = d.layers()[2]; l.visible = false; return l; }()); });
    step(d, [&] { d.setCurrentLayer(2); });
    CHECK(d.layers()[2].visible && d.currentLayer() == 2);
}

TEST(layers_6_rename_and_colour)
{
    dn::Document d;
    dn::Layer l = d.layers()[1];
    std::string why;
    l.name = "Layer 02";
    CHECK(!d.setLayer(1, l, &why) && why.find("name") != std::string::npos);
    l.name = "";
    CHECK(!d.setLayer(1, l, &why));
    l.name = "Walls";
    l.color = ON_Color(10, 20, 30);
    step(d, [&] { CHECK(d.setLayer(1, l)); });
    CHECK(d.layers()[1].name == "Walls" && d.layers()[1].color == ON_Color(10, 20, 30));
    d.undo();
    CHECK(d.layers()[1].name == "Layer 01");
}

TEST(layers_7_new_and_delete)
{
    dn::Document d;
    const dn::Layer n = d.newLayer();
    CHECK(n.name == "Layer 06");
    step(d, [&] {
        const int i = d.addLayer(n);
        d.setCurrentLayer(i);
    });
    CHECK(d.layers().size() == 7 && d.currentLayer() == 6);
    // On layer 4 and on layer 5: deleting the empty layer 2 moves them up, by index, not by name.
    const auto on4 = d.add(ON_LineCurve(P(0, 0), P(1, 0)), 4);
    const auto on5 = d.add(ON_LineCurve(P(0, 1), P(1, 1)), 5);
    std::string why;
    CHECK(!d.deleteLayer(4, &why) && why.find("1 object") != std::string::npos);
    CHECK(!d.deleteLayer(6, &why) && why.find("current") != std::string::npos);
    step(d, [&] { CHECK(d.deleteLayer(2)); });
    CHECK(d.layers().size() == 6 && d.currentLayer() == 5);
    CHECK(d.layers()[size_t(d.find(on4)->layer)].name == "Layer 04" && d.layers()[size_t(d.find(on5)->layer)].name == "Layer 05");
    d.undo();
    CHECK(d.layers().size() == 7 && d.layers()[2].name == "Layer 02" && d.find(on4)->layer == 4 && d.find(on5)->layer == 5);
    CHECK(d.currentLayer() == 6);
    d.redo();
    CHECK(d.layers().size() == 6 && d.find(on4)->layer == 3);
}

TEST(layers_8_objects_to_a_layer)
{
    dn::Document d;
    const auto a = d.add(ON_LineCurve(P(0, 0), P(1, 0)), 0);
    CHECK(d.objectsOnLayer(0) == 1);
    step(d, [&] { CHECK(d.setObjectLayer(a, 3)); });
    CHECK(d.find(a)->layer == 3 && d.objectsOnLayer(3) == 1);
    d.undo();
    CHECK(d.find(a)->layer == 0);
}

TEST(layers_10_sublayers)
{
    dn::Document d;
    dn::Layer parent{"Building", ON_Color(90, 90, 90)}, child{"Walls", ON_Color(200, 0, 0)};
    const int p = d.addLayer(parent);
    child.parent = p;
    const int c = d.addLayer(child);
    const auto w = d.add(ON_LineCurve(P(0, 0), P(1, 0)), c);
    dn::Layer off = d.layers()[size_t(p)];
    off.visible = false;
    step(d, [&] { CHECK(d.setLayer(p, off)); });
    CHECK(!d.layerShown(c) && d.layers()[size_t(c)].visible && !d.isVisible(*d.find(w)));
    dn::Layer lock = d.layers()[size_t(p)];
    lock.visible = true;
    lock.locked = true;
    step(d, [&] { d.setLayer(p, lock); });
    CHECK(d.isVisible(*d.find(w)) && !d.isSelectable(*d.find(w)));
    // Saved and opened: the sublayer still sits in its parent, its own switches kept.
    off = d.layers()[size_t(p)];
    off.visible = false;
    off.locked = false;
    step(d, [&] { d.setLayer(p, off); });
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sublayers.3dm").string();
    CHECK(dn::write3dm(d, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const int bp = layerNamed(back, "Building"), bc = layerNamed(back, "Walls");
    CHECK(bp >= 0 && bc >= 0 && back.layers()[size_t(bc)].parent == bp);
    CHECK(!back.layers()[size_t(bp)].visible && back.layers()[size_t(bc)].visible && !back.layerShown(bc));
    std::filesystem::remove(path);
    // A sublayer cannot be deleted from under... its parent cannot be deleted while it has sublayers.
    std::string why;
    CHECK(!d.deleteLayer(p, &why) && why.find("sublayers") != std::string::npos);
}

TEST(layers_11_saved_and_opened)
{
    dn::Document d;
    dn::Layer l = d.layers()[2];
    l.name = "Glass";
    l.color = ON_Color(0, 150, 160);
    l.locked = true;
    d.setLayer(2, l);
    dn::Layer off = d.layers()[4];
    off.visible = false;
    d.setLayer(4, off);
    d.setCurrentLayer(3);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_layers.3dm").string();
    CHECK(dn::write3dm(d, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.layers().size() == 6 && back.layers()[2].name == "Glass" && back.layers()[2].color == ON_Color(0, 150, 160));
    CHECK(back.layers()[2].locked && !back.layers()[4].visible && back.currentLayer() == 3);
    std::filesystem::remove(path);
}

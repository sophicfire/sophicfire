// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// 修正 2026-11-19 (user: several selected layers could not be deleted at once, nor a layer with objects; asking is enough):
// docs/commands/layers_panel.md. Several layers with their sublayers, with or without the objects on them, the current
// one kept, one undo step.
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/LayerNames.h"
#include "core/LayerTools.h"
#include "testing.h"

namespace {
int layerNamed(const dn::Document& d, const std::string& full)
{
    for (int i = 0; i < int(d.layers().size()); ++i)
        if (dn::layerFullName(d, i) == full) return i;
    return -1;
}
dn::ObjectId pointOn(dn::Document& d, int layer, double x)
{
    const ON_Point p(ON_3dPoint(x, 0, 0));
    return d.add(p, layer);
}
}  // namespace

TEST(delete_layers_several_with_objects_and_sublayers)
{
    dn::Document d;
    const size_t start = d.layers().size();
    auto add = [&](const std::string& name, int parent) {
        dn::Layer l = d.newLayer();
        l.name = name;
        l.parent = parent;
        return d.addLayer(l);
    };
    const int walls = add("实墙", -1);
    const int inner = add("内墙", walls);
    const int glass = add("玻璃", -1);
    const int keep = add("留着", -1);
    pointOn(d, walls, 0);
    pointOn(d, inner, 1);
    pointOn(d, glass, 2);
    pointOn(d, keep, 3);
    const size_t objectsBefore = d.objects().size();

    // What would go: the two chosen and the sublayer; objects on them: 3.
    const auto going = dn::layersToDelete(d, {walls, glass});
    CHECK(going.size() == 3 && dn::objectsOnLayers(d, going) == 3);

    // Without the objects nothing with objects goes, and each is said.
    d.beginUndo("x");
    auto r = dn::deleteLayers(d, {walls, glass}, false);
    d.endUndo();
    CHECK(r.layers == 0 && r.objects == 0 && r.kept.size() == 3);
    CHECK(d.layers().size() == start + 4);

    // With them: all three layers (sublayer first) and their three objects, in one undo step; the other layer stays.
    d.beginUndo("Layer");
    r = dn::deleteLayers(d, {walls, glass}, true);
    d.endUndo();
    CHECK(r.layers == 3 && r.objects == 3 && r.kept.empty());
    CHECK(d.layers().size() == start + 1 && layerNamed(d, "留着") >= 0 && layerNamed(d, "实墙") < 0);
    CHECK(d.objects().size() == objectsBefore - 3);
    d.undo();
    CHECK(d.layers().size() == start + 4 && d.objects().size() == objectsBefore && layerNamed(d, "实墙::内墙") >= 0);

    // The current layer (and the one it sits in) stay, with why; the rest go.
    const int w = layerNamed(d, "实墙"), in = layerNamed(d, "实墙::内墙"), g = layerNamed(d, "玻璃");
    d.setCurrentLayer(in);
    std::vector<std::string> kept;
    const auto g2 = dn::layersToDelete(d, {w, g}, &kept);
    CHECK(g2.size() == 1 && g2[0] == g && kept.size() == 2);
    d.beginUndo("Layer");
    r = dn::deleteLayers(d, {w, g}, true);
    d.endUndo();
    CHECK(r.layers == 1 && r.objects == 1 && layerNamed(d, "实墙::内墙") >= 0 && layerNamed(d, "玻璃") < 0);
}

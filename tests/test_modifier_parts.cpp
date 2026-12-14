// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card MOD-EDGES (docs/commands/batch62_live_modeling.md): a Fillet / Chamfer modifier's edges picked on the layer's input
// (core/Modifiers.h layerInput, layerPartNames, setLayerParts; the ModifierParts command), not typed as names.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/PartNames.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId box(double x, double y, double h)
    {
        for (const std::string& t : {std::string("Box"), std::string("0,0"), std::to_string(x) + "," + std::to_string(y), std::to_string(h)})
            run.typed(t);
        return doc.objects().back().id;
    }
};

bool addLayer(dn::Document& doc, dn::ObjectId id, dn::ModKind k, std::vector<std::pair<std::string, std::string>> values = {})
{
    const dn::Object* o = doc.find(id);
    auto s = dn::stackOf(doc, *o);
    const auto input = dn::evaluateStack(*s, doc.absoluteTolerance(), true).geometry;
    dn::Modifier m = dn::defaultModifier(k, *input, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s->nextId++);
    std::string why;
    for (const auto& [n, v] : values)
        if (!dn::setParam(m, n, v, &doc, why)) return false;
    s->layers.push_back(m);
    doc.beginUndo("add modifier");
    const bool ok = dn::applyStack(doc, id, s);
    doc.endUndo();
    return ok;
}

const ON_Brep* brepOf(const dn::Document& doc, dn::ObjectId id) { return ON_Brep::Cast(doc.find(id)->geometry.get()); }

// The `n` edges of `b` highest up (by their middles).
std::vector<int> topEdges(const ON_Brep& b, size_t n)
{
    std::vector<std::pair<double, int>> z;
    for (int i = 0; i < b.m_E.Count(); ++i) z.emplace_back(-b.m_E[i].PointAt(b.m_E[i].Domain().Mid()).z, i);
    std::sort(z.begin(), z.end());
    std::vector<int> out;
    for (size_t k = 0; k < n && k < z.size(); ++k) out.push_back(z[k].second);
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

TEST(modifier_parts_1_names_on_the_input_after_bend_and_twist)
{
    Session s;
    const auto id = s.box(4, 4, 20);
    CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Degrees", "40"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Bend, {{"Degrees", "25"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Fillet, {{"Radius", "0.3"}}));
    const dn::ModifierStack& st = *s.doc.find(id)->modifiers;
    // No edges yet: waiting for them (the panel says so); the core's problem stays for the AI client.
    CHECK(dn::layerNeedsParts(st.layers[2]));
    CHECK(st.cache[2].problem.find("give the Edges") != std::string::npos);
    CHECK(dn::modParamParts(dn::ModKind::Fillet, "Edges") == 1 && dn::modParamParts(dn::ModKind::Shell, "Open") == 2 &&
          dn::modParamParts(dn::ModKind::Bend, "Degrees") == 0);
    // The layer's input is the box twisted and bent (not the box, not the result).
    const auto in = dn::layerInput(st, 2, s.doc.absoluteTolerance());
    const auto* ib = ON_Brep::Cast(in.get());
    CHECK(ib && ib->m_F.Count() == 6 && in == st.cache[1].geometry);
    // Its four top edges by place are named after the top face, and the names find the same edges again.
    const std::vector<int> top = ib ? topEdges(*ib, 4) : std::vector<int>{};
    const auto names = dn::layerPartNames(st, 2, top, false, s.doc.absoluteTolerance());
    CHECK(names.size() == 4);
    for (const auto& n : names) CHECK(n.find("top") != std::string::npos);
    std::string list;
    for (const auto& n : names) list += (list.empty() ? "" : ",") + n;
    std::string why;
    auto back = dn::layerPartIndices(st, 2, list, false, s.doc.absoluteTolerance(), why);
    std::sort(back.begin(), back.end());
    CHECK(why.empty() && back == top);
    std::printf("  top edges after Twist and Bend: %s\n", list.c_str());

    // Picked with the command: the object shows the input while picking; Enter keeps the names, one undo step.
    const size_t steps = s.doc.undoCount();
    s.run.start("ModifierParts", std::to_string(id) + " m3 Edges");
    CHECK(s.run.active() && s.doc.find(id)->geometry == in);  // no edges yet: the result is the input too
    const ON_Brep* shown = brepOf(s.doc, id);
    CHECK(shown && shown->m_E.Count() == ib->m_E.Count());
    for (int e : top) s.run.input(dn::Input::pickedEdge(id, e, shown->m_E[e].PointAt(shown->m_E[e].Domain().Mid())));
    // A click again drops one, another adds it back; a click on nothing changes nothing.
    s.run.input(dn::Input::pickedEdge(id, top[0], ON_3dPoint::Origin));
    CHECK(s.run.preview(ON_3dPoint::Origin).readout == "3 edges");
    s.run.input(dn::Input::pickedEdge(id, top[0], ON_3dPoint::Origin));
    s.run.input(dn::Input::pickedEdge(0, -1, ON_3dPoint::Origin));
    CHECK(s.run.preview(ON_3dPoint::Origin).readout == "4 edges" && s.run.preview(ON_3dPoint::Origin).marks.size() == 1);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const dn::ModifierStack& after = *s.doc.find(id)->modifiers;
    std::vector<int> picked = dn::layerPartIndices(after, 2, after.layers[2].param("Edges")->text, false, s.doc.absoluteTolerance(), why);
    std::sort(picked.begin(), picked.end());
    CHECK(picked == top && !dn::layerNeedsParts(after.layers[2]));
    CHECK(s.doc.undoCount() == steps + 1);
    std::printf("  picked: %s; the fillet: %s\n", after.layers[2].param("Edges")->text.c_str(),
                after.cache[2].problem.empty() ? "done" : after.cache[2].problem.c_str());
    // Undo: no edges again.
    CHECK(s.doc.undo() && dn::layerNeedsParts(s.doc.find(id)->modifiers->layers[2]));
    CHECK(s.doc.redo());

    // Picking again starts with them picked; Escape leaves everything as it was.
    const auto result2 = s.doc.find(id)->geometry;
    const size_t steps2 = s.doc.undoCount();
    s.doc.setSelection({});
    s.run.typed("ModifierParts");  // no arguments: the selected object's last layer that picks edges
    CHECK(!s.run.active());       // nothing selected
    s.doc.setSelection({id});
    s.run.typed("ModifierParts");
    CHECK(s.run.active() && s.run.preview(ON_3dPoint::Origin).readout == "4 edges");
    // A name typed drops that edge.
    s.run.typed(names[1]);
    CHECK(s.run.preview(ON_3dPoint::Origin).readout == "3 edges");
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.find(id)->geometry == result2 && s.doc.undoCount() == steps2);
}

TEST(modifier_parts_2_box_fillet_and_picked_edges_as_default)
{
    Session s;
    const auto id = s.box(10, 10, 10);
    // Edges picked on their own (Ctrl+Shift click, select_parts) before the Fillet is added are its edges.
    const ON_Brep* b = brepOf(s.doc, id);
    CHECK(b != nullptr);
    if (!b) return;
    const std::vector<int> top = topEdges(*b, 4);
    s.doc.setEdgeParts({{id, top[0]}, {id, top[1]}});
    const auto st = dn::stackOf(s.doc, *s.doc.find(id));
    const std::string names = dn::pickedEdgeNames(s.doc, *st, id);
    CHECK(!names.empty() && std::count(names.begin(), names.end(), ',') == 1);
    CHECK(addLayer(s.doc, id, dn::ModKind::Fillet, {{"Edges", names}, {"Radius", "1"}}));
    CHECK(s.doc.find(id)->modifiers->cache[0].problem.empty() && brepOf(s.doc, id)->m_F.Count() > 6);
    // setLayerParts: all four, the stack worked out again (the fillet then has more faces).
    const int faces2 = brepOf(s.doc, id)->m_F.Count();
    s.doc.beginUndo("pick");
    CHECK(dn::setLayerParts(s.doc, id, 0, "Edges", top));
    s.doc.endUndo();
    CHECK(s.doc.find(id)->modifiers->cache[0].problem.empty() && brepOf(s.doc, id)->m_F.Count() > faces2);
    // Shell's Open takes faces: the top face's name.
    const auto c = s.box(10, 10, 10);
    CHECK(addLayer(s.doc, c, dn::ModKind::Shell, {{"Thickness", "1"}}));
    const auto* cb = ON_Brep::Cast(dn::layerInput(*s.doc.find(c)->modifiers, 0, s.doc.absoluteTolerance()).get());
    int topFace = -1;
    for (int f = 0; cb && f < cb->m_F.Count(); ++f)
        if (cb->m_F[f].BoundingBox().m_min.z > 9.99) topFace = f;
    const auto fn = dn::layerPartNames(*s.doc.find(c)->modifiers, 0, {topFace}, true, s.doc.absoluteTolerance());
    CHECK(fn.size() == 1 && fn[0] == "top");
}

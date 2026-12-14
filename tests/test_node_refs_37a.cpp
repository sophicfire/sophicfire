// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37A (docs/commands/batch37_plan.md, "37A 做完"): model objects in the node graph (core/nodes/ModelRefs.h): every
// kind of object referenced, followed when moved or renamed, deleted ones said; by name / layer / type; refs in op=build;
// the attractor facade's point; the surface_components template (Surface Box + Box Morph); templates found by words and
// in get_guide; a bake placed with an offset or at a point.
#include <cmath>
#include <string>

#include "core/Document.h"
#include "core/ModelingGuide.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/GraphMeasure.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn::nodes;
namespace json = dn::json;

namespace {

json::Value parsedJson(const std::string& text)
{
    std::string why;
    const auto v = json::parse(text, &why);
    if (!v) std::printf("  bad JSON in the test: %s\n", why.c_str());
    return v ? *v : json::Value();
}

void computeAll(Graph& g, dn::Document& model)
{
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
}

const Data* outputOf(const Graph& g, NodeId id, const std::string& out)
{
    const NodeKind* k = g.kindOf(id);
    const NodeState* s = g.state(id);
    const int o = k ? k->outputIndex(out) : -1;
    return s && o >= 0 && size_t(o) < s->outputs.size() ? &s->outputs[size_t(o)] : nullptr;
}

std::string joinedWarnings(const Graph& g, NodeId id)
{
    std::string w;
    if (const NodeState* s = g.state(id))
        for (const auto& x : s->warnings) w += x + " | ";
    return w;
}

// One of each kind of object: curve, surface, polysurface, mesh, SubD, point.
std::vector<dn::ObjectId> sixKinds(dn::Document& model)
{
    std::vector<dn::ObjectId> ids;
    ids.push_back(model.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0))));
    ON_PlaneSurface plane(ON_Plane::World_xy);
    plane.SetExtents(0, ON_Interval(0, 5));
    plane.SetExtents(1, ON_Interval(0, 5));
    ids.push_back(model.add(plane));
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                             ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    ids.push_back(model.add(*box));
    ON_Mesh mesh;
    mesh.m_V.Append(ON_3fPoint(0, 0, 0));
    mesh.m_V.Append(ON_3fPoint(1, 0, 0));
    mesh.m_V.Append(ON_3fPoint(1, 1, 0));
    ON_MeshFace f;
    f.vi[0] = 0, f.vi[1] = 1, f.vi[2] = f.vi[3] = 2;
    mesh.m_F.Append(f);
    ids.push_back(model.add(mesh));
    std::unique_ptr<ON_SubD> subd(ON_SubD::CreateSubDBox(c, ON_SubDEdgeTag::Smooth, 1, 1, 1, nullptr));
    if (subd) ids.push_back(model.add(*subd));
    ids.push_back(model.add(ON_Point(ON_3dPoint(3, 4, 5))));
    return ids;
}

}  // namespace

// Every kind of object referenced by pick; moved, renamed, deleted; the list added to and taken from.
TEST(node_refs_37a_1_every_kind_followed)
{
    dn::Document model;
    const auto ids = sixKinds(model);
    CHECK(ids.size() == 6);
    Graph g;
    const NodeId pick = g.add(kPickKind);
    g.setRefs(pick, uuidsOf(model, ids));
    g.modelChanged(model);
    computeAll(g, model);
    const Data* geo = outputOf(g, pick, "Geometry");
    const Data* types = outputOf(g, pick, "Types");
    CHECK(geo && geo->size() == 6 && types && types->size() == 6);
    if (types && types->size() == 6) {
        const char* want[] = {"Curve", "Surface", "Polysurface", "Mesh", "SubD", "Point"};
        for (size_t i = 0; i < 6; ++i) CHECK(toText((*types)[i]) == want[i]);
    }
    const RefSummary s = summarizeRefs(*g.node(pick), model);
    std::printf("  holds: %s\n", s.text.c_str());
    CHECK(s.count == 6 && s.missing == 0 && s.text.find("1 curve, 1 surface, 1 polysurface, 1 mesh, 1 SubD, 1 point") != std::string::npos);
    CHECK(g.state(pick)->warnings.empty());

    // Moved in the model: the node computes again and gives the moved curve.
    const ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 50));
    std::unique_ptr<ON_Geometry> moved(model.find(ids[0])->geometry->Duplicate());
    moved->Transform(xf);
    CHECK(model.replace(ids[0], *moved, &xf));
    g.modelChanged(model);
    CHECK(g.state(pick)->dirty);
    computeAll(g, model);
    geo = outputOf(g, pick, "Geometry");
    CHECK(geo && !geo->empty() && std::abs((*geo)[0].asGeometry()->get()->BoundingBox().m_min.z - 50) < 1e-9);

    // Renamed: Names follows (a name is no geometry change, still seen).
    CHECK(model.setObjectName(ids[0], "Rail A"));
    g.modelChanged(model);
    CHECK(g.state(pick)->dirty);
    computeAll(g, model);
    const Data* names = outputOf(g, pick, "Names");
    CHECK(names && !names->empty() && toText((*names)[0]) == "Rail A");

    // Deleted: said, how many of how many; Remove Deleted takes it off.
    model.remove(ids[3]);
    g.modelChanged(model);
    computeAll(g, model);
    const std::string w = joinedWarnings(g, pick);
    std::printf("  after a delete: %s\n", w.c_str());
    CHECK(w.find("1 of 6 referenced objects were deleted") != std::string::npos);
    CHECK(outputOf(g, pick, "Geometry")->size() == 5);
    CHECK(summarizeRefs(*g.node(pick), model).text.find("1 deleted from the model") != std::string::npos);
    CHECK(presentRefs(g.node(pick)->refs, model).size() == 5);

    // Add / remove / replace, no repeats.
    const auto a = uuidsOf(model, {ids[0]}), b = uuidsOf(model, {ids[1]});
    auto r = editRefs(a, b, RefEdit::Add);
    CHECK(r.size() == 2);
    r = editRefs(r, a, RefEdit::Add);  // already there
    CHECK(r.size() == 2);
    r = editRefs(r, a, RefEdit::Remove);
    CHECK(r.size() == 1 && r[0] == b[0]);
    CHECK(editRefs(r, a, RefEdit::Replace) == a);
}

// By layer / name / type: objects that match, also ones added later; nothing matching is said.
TEST(node_refs_37a_2_by_name_and_layer)
{
    dn::Document model;
    dn::Layer rails;
    rails.name = "Rails";
    const int railLayer = model.addLayer(rails);
    const auto a = model.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), railLayer);
    const auto b = model.add(ON_LineCurve(ON_3dPoint(0, 5, 0), ON_3dPoint(10, 5, 0)), railLayer);
    model.add(ON_LineCurve(ON_3dPoint(0, 9, 0), ON_3dPoint(10, 9, 0)));  // on the default layer
    model.add(ON_Point(ON_3dPoint(1, 1, 1)), railLayer);
    model.setObjectName(a, "Rail 1");
    model.setObjectName(b, "Rail 2");
    Graph g;
    const NodeId byLayer = g.add(kPickKind), byName = g.add(kPickKind), byType = g.add(kPickKind);
    g.setProp(byLayer, kRefLayer, "rails");  // any case
    g.setProp(byName, kRefName, "Rail*");
    g.setProp(byType, kRefLayer, "Rails");
    g.setProp(byType, kRefType, "Curves");
    CHECK(refsByQuery(*g.node(byLayer)));
    g.modelChanged(model);
    computeAll(g, model);
    CHECK(outputOf(g, byLayer, "Geometry")->size() == 3);
    CHECK(outputOf(g, byName, "Geometry")->size() == 2);
    CHECK(outputOf(g, byType, "Geometry")->size() == 2);
    CHECK(toText((*outputOf(g, byLayer, "Layers"))[0]) == "Rails");
    // A curve added to the layer later joins.
    model.add(ON_LineCurve(ON_3dPoint(0, 7, 0), ON_3dPoint(10, 7, 0)), railLayer);
    g.modelChanged(model);
    CHECK(g.state(byLayer)->dirty && g.state(byType)->dirty);
    computeAll(g, model);
    CHECK(outputOf(g, byLayer, "Geometry")->size() == 4 && outputOf(g, byType, "Geometry")->size() == 3);
    const std::string s = summarizeRefs(*g.node(byType), model).text;
    std::printf("  by type: %s\n", s.c_str());
    CHECK(s.find("by layer Rails, type Curves: 3 objects: 3 curves") != std::string::npos);
    // Nothing matches: said.
    g.setProp(byName, kRefName, "Nope*");
    computeAll(g, model);
    CHECK(outputOf(g, byName, "Geometry")->empty() && joinedWarnings(g, byName).find("No objects in the model match") != std::string::npos);
}

// op=build's "refs": object ids through the window's lookup, or name / layer; mistakes named, nothing changed.
TEST(node_refs_37a_3_refs_in_build)
{
    dn::Document model;
    const auto c = model.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    BuildOptions opts;
    opts.objectRefs = [&](const std::vector<long long>& ids, std::string& why) {
        std::vector<dn::ObjectId> found;
        for (long long x : ids) {
            if (model.find(dn::ObjectId(x))) found.push_back(dn::ObjectId(x));
            else why = "no object " + std::to_string(x);
        }
        return uuidsOf(model, found);
    };
    Graph g;
    const std::string ok = R"({"nodes": [{"name": "rail", "kind": "model.pick", "refs": {"object_ids": [)" + std::to_string(c) +
                           R"(]}}, {"name": "len", "kind": "crv.length"}], "links": ["rail.Geometry -> len.Curve"]})";
    const BuildResult r = buildGraph(g, parsedJson(ok), opts);
    if (!r.ok) std::printf("  %s\n", r.error.c_str());
    CHECK(r.ok);
    g.modelChanged(model);
    computeAll(g, model);
    const NodeId len = findNamedNode(g, "len");
    const Data* l = outputOf(g, len, "Length");
    CHECK(l && l->size() == 1 && std::abs(*(*l)[0].asNumber() - 10) < 1e-9);
    // An id not in the model, refs on another kind, both ways at once: refused with the entry named.
    Graph h;
    BuildResult bad = buildGraph(h, parsedJson(R"({"nodes": [{"name": "p", "kind": "model.pick", "refs": {"object_ids": [999]}}]})"), opts);
    CHECK(!bad.ok && bad.error.find("no object 999") != std::string::npos);
    Graph h2, h3;  // a failed request leaves its graph part done (the window tries on a copy first)
    bad = buildGraph(h2, parsedJson(R"({"nodes": [{"name": "p", "kind": "point", "refs": {"layer": "x"}}]})"), opts);
    CHECK(!bad.ok && bad.error.find("Pick from Model") != std::string::npos);
    bad = buildGraph(h3, parsedJson(R"({"nodes": [{"name": "p", "kind": "model.pick", "refs": {"object_ids": [1], "layer": "x"}}]})"), opts);
    CHECK(!bad.ok && bad.error.find("not both") != std::string::npos);
    // By layer needs no lookup.
    Graph h4;
    const BuildResult byLayer = buildGraph(h4, parsedJson(R"({"nodes": [{"name": "q", "kind": "model.pick", "refs": {"layer": "Default"}}]})"));
    CHECK(byLayer.ok && h4.node(findNamedNode(h4, "q"))->prop(kRefLayer) == "Default");
}

// The attractor facade with a point instead of the line (a switch); the panels grow round the point.
TEST(node_refs_37a_4_attractor_point)
{
    dn::Document model;
    const GraphTemplate* t = findGraphTemplate("attractor_facade");
    CHECK(t != nullptr);
    if (!t) return;
    const json::Value params = parsedJson(R"({"columns": 12, "rows": 8, "attractor": 1, "point_x": 3000, "point_z": 1500})");
    std::string why;
    Graph g;
    CHECK(buildGraph(g, *templateRequest(*t, &params, &why)).ok);
    computeAll(g, model);
    const NodeId panels = findNamedNode(g, "panels");
    const Data* boxes = outputOf(g, panels, "Box");
    CHECK(boxes && boxes->size() == 96);
    if (!boxes || boxes->size() != 96) return;
    // The largest panel is the one nearest the point (3000, 0, 1500): column 2, row 1 (spacing 1500).
    double best = 0;
    ON_3dPoint at;
    for (const Value& v : *boxes) {
        const ON_BoundingBox bb = v.asGeometry()->get()->BoundingBox();
        if (bb.Diagonal().x > best) best = bb.Diagonal().x, at = bb.Center();
    }
    std::printf("  largest panel %.1f at %.0f,%.0f,%.0f\n", best, at.x, at.y, at.z);
    CHECK(std::abs(at.x - 3000) < 1 && std::abs(at.z - 1500) < 1 && best > 1300);
    // Back to the line: a different spread.
    const auto pointMode = measureWatched(g);
    CHECK(setParams(g, parsedJson(R"({"attractor": 0})")).ok);
    computeAll(g, model);
    const auto lineMode = measureWatched(g);
    CHECK(pointMode.size() == 1 && lineMode.size() == 1 && std::abs(pointMode[0].total - lineMode[0].total) > 1);
}

// Components bent onto a curved surface (Surface Box + Box Morph): one per cell, following the surface.
TEST(node_refs_37a_5_surface_components)
{
    dn::Document model;
    const GraphTemplate* t = findGraphTemplate("surface_components");
    CHECK(t != nullptr);
    if (!t) return;
    std::string why;
    Graph g;
    const BuildResult r = buildGraph(g, *templateRequest(*t, nullptr, &why));
    if (!r.ok) std::printf("  %s\n", r.error.c_str());
    CHECK(r.ok);
    computeAll(g, model);
    for (const Node& n : g.nodes())
        if (const NodeState* s = g.state(n.id); s && !s->error.empty()) std::printf("  %s: %s\n", n.prop("name").c_str(), s->error.c_str());
    const NodeId morph = findNamedNode(g, "morph");
    const Data* parts = outputOf(g, morph, "Geometry");
    CHECK(parts && parts->size() == 60);
    if (!parts || parts->empty()) return;
    // Every component is a closed polysurface; the raised corner's components stand higher than the flat corner's.
    double zLow = 1e300, zHigh = -1e300;
    for (const Value& v : *parts) {
        const ON_Brep* b = ON_Brep::Cast(v.asGeometry()->get());
        CHECK(b && b->IsSolid());
        const ON_BoundingBox bb = v.asGeometry()->get()->BoundingBox();
        zLow = std::min(zLow, bb.m_min.z), zHigh = std::max(zHigh, bb.m_max.z);
    }
    std::printf("  60 components, z %.0f .. %.0f\n", zLow, zHigh);
    CHECK(zHigh > 4000 && zLow < 1000);
    const auto before = measureWatched(g);
    CHECK(setParams(g, parsedJson(R"({"u_count": 16, "v_count": 10})")).ok);
    computeAll(g, model);
    CHECK(outputOf(g, morph, "Geometry")->size() == 160);
    std::printf("  %s\n", changeLines(before, measureWatched(g))[0].c_str());
}

// Templates found by plain words (find_commands) and listed in get_guide.
TEST(node_refs_37a_6_templates_findable)
{
    auto first = [](const std::string& q) {
        const auto hits = templatesForQuery(q);
        return hits.empty() ? std::string() : hits[0]->name;
    };
    CHECK(first("attractor point facade") == "attractor_facade");
    CHECK(first("facade panels sized by distance to an attractor") == "attractor_facade");
    CHECK(first("components on a curved surface") == "surface_components");
    CHECK(first("twisting tower") == "twisting_tower");
    CHECK(first("node templates") != "");
    CHECK(templatesForQuery("array along a curve").empty());
    CHECK(templatesForQuery("loft a surface").empty());
    CHECK(templatesForQuery("round the edges of a solid").empty());
    const auto t = dn::guideText("templates");
    CHECK(t && t->find("surface_components") != std::string::npos && t->find("attractor_facade") != std::string::npos);
    const auto n = dn::guideText("nodes");
    CHECK(n && n->find("## Templates") != std::string::npos && n->find("op=template name=twisting_tower") != std::string::npos);
    CHECK(dn::guideText("nodes/templates").has_value());
}

// A bake placed away from the preview: moved by an offset, or its bottom centre put at a point.
TEST(node_refs_37a_7_bake_offset_and_at)
{
    dn::Document model;
    Graph g;
    CHECK(buildGraph(g, parsedJson(R"({"nodes": [{"name": "b", "kind": "sf.center_box", "set": {"X": 5, "Y": 5, "Z": 5}}]})")).ok);
    computeAll(g, model);
    const NodeId b = findNamedNode(g, "b");
    BakePlace off;
    off.offset = ON_3dVector(100, 0, 0);
    const LinkedBake one = bakeLinked(g, {b}, model, {}, false, off);
    CHECK(one.ids.size() == 1);
    ON_BoundingBox bb = model.find(one.ids[0])->geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.x - 95) < 1e-9 && std::abs(bb.m_max.x - 105) < 1e-9);
    BakePlace at;
    at.hasAt = true;
    at.at = ON_3dPoint(1000, 2000, 300);
    const LinkedBake two = bakeLinked(g, {b}, model, {}, false, at);
    bb = model.find(two.ids[0])->geometry->BoundingBox();
    CHECK(std::abs(bb.Center().x - 1000) < 1e-9 && std::abs(bb.Center().y - 2000) < 1e-9 && std::abs(bb.m_min.z - 300) < 1e-9);
    // The graph's own result did not move.
    CHECK(std::abs(g.geometryOf(b)[0]->BoundingBox().m_min.x + 5) < 1e-9);
    // One undo step each.
    CHECK(model.undo() && model.objects().size() == 1);
}

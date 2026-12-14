// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/Bake.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>

#include "core/nodes/Attributes.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

std::vector<NodeId> bakeNodes(const Graph& graph, const std::vector<NodeId>& chosen)
{
    if (!chosen.empty()) return chosen;
    std::vector<NodeId> out;
    for (const Node& n : graph.nodes())
        if (n.preview && n.prop("display.template") != "1") out.push_back(n.id);  // card 44F: a template is a reference, not baked
    return out;
}

namespace {

bool sameName(const std::string& a, const std::string& b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// The index of the node's output named `out` (any case); -1 when it has none.
int outputIndex(const Graph& graph, NodeId id, const std::string& out)
{
    const Node* n = graph.node(id);
    const NodeKind* k = n ? findKind(n->kind) : nullptr;
    if (!k) return -1;
    for (size_t i = 0; i < k->outputs.size(); ++i)
        if (sameName(k->outputs[i].name, out)) return int(i);
    return -1;
}

// One output's geometry, as Graph::geometryOf gives a node's.
void geometryOfData(const Data& d, std::vector<std::shared_ptr<const ON_Geometry>>& into)
{
    for (const Value& v : d) {
        if (const auto* g = v.asGeometry(); g && *g) {
            if ((*g)->ObjectType() != ON::unknown_object_type) into.push_back(*g);
        } else if (const auto* p = v.asPoint()) {
            into.push_back(std::make_shared<ON_Point>(*p));
        }
    }
}

}  // namespace

std::string checkBakeOutput(const Graph& graph, const std::vector<NodeId>& chosen, const std::string& out)
{
    if (out.empty()) return {};
    for (NodeId id : bakeNodes(graph, chosen)) {
        if (outputIndex(graph, id, out) >= 0) continue;
        const Node* n = graph.node(id);
        const NodeKind* k = n ? findKind(n->kind) : nullptr;
        std::string names;
        if (k)
            for (const Port& p : k->outputs) names += (names.empty() ? "" : ", ") + p.name;
        return "Node " + std::to_string(id) + (k ? " (" + k->name + ")" : std::string()) + " has no output '" + out + "'" +
               (names.empty() ? std::string(".") : "; its outputs: " + names + ".") + " Nothing was baked.";
    }
    return {};
}

std::vector<BakeCount> bakeCounts(const Graph& graph, const std::vector<NodeId>& chosen, const std::string& out)
{
    std::vector<BakeCount> counts;
    for (NodeId id : bakeNodes(graph, chosen)) {
        const NodeState* s = graph.state(id);
        const Node* n = graph.node(id);
        const NodeKind* k = n ? findKind(n->kind) : nullptr;
        if (!s) continue;
        for (size_t i = 0; i < s->outputs.size(); ++i) {
            std::vector<std::shared_ptr<const ON_Geometry>> g;
            geometryOfData(s->outputs[i], g);
            if (g.empty()) continue;
            const std::string name = k && i < k->outputs.size() ? k->outputs[i].name : "Output " + std::to_string(i);
            counts.push_back({id, name, int(g.size()), out.empty() || sameName(name, out)});
        }
    }
    return counts;
}

namespace {

std::string nodesText(std::vector<NodeId> nodes)
{
    std::sort(nodes.begin(), nodes.end());
    std::string s;
    for (NodeId n : nodes) s += (s.empty() ? "" : ",") + std::to_string(n);
    return s;
}

// "nodes=7,9;out=Box" (what makes two bakes the same) and the rest of the tag.
std::string bakeIdentity(const std::vector<NodeId>& nodes, const std::string& out) { return "nodes=" + nodesText(nodes) + ";out=" + out; }

// "{...}" as block definition contents keep their id (card 44A).
std::string uuidBraced(const ON_UUID& id)
{
    char b[64] = {};
    ON_UuidToString(id, b);
    return std::string("{") + b + "}";
}

std::string tagOf(const Object& o)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == kBakeKey) return v;
    return {};
}

int bakeNumber(const std::string& tag)
{
    const auto at = tag.find(";bake=");
    return at == std::string::npos ? 0 : std::atoi(tag.c_str() + at + 6);
}

std::vector<ObjectId> bakeImpl(const Graph& graph, const std::vector<NodeId>& chosen, Document& doc, const std::string& out,
                               const std::vector<ObjectId>& takeOut, const std::string& tag, const BakePlace& place = {})
{
    std::vector<std::shared_ptr<const ON_Geometry>> all;
    // Batch 24 card N: definitions for the model (layers, blocks, styles ...) go in before the objects, which may use them.
    std::vector<std::shared_ptr<const ON_Geometry>> contents;
    for (NodeId id : bakeNodes(graph, chosen)) {
        const size_t had = contents.size();
        const int only = out.empty() ? -1 : outputIndex(graph, id, out);
        if (!out.empty() && only < 0) continue;  // checkBakeOutput says so first
        const NodeState* s = graph.state(id);
        if (s)
            for (size_t i = 0; i < s->outputs.size(); ++i)
                if (only < 0 || int(i) == only)
                    for (const Value& v : s->outputs[i])
                        if (model::contentOf(v)) contents.push_back(*v.asGeometry());
        // A node that gives a definition gives only that (not the points and objects it shows beside it).
        if (contents.size() == had) {
            if (only < 0) {
                for (auto& g : graph.geometryOf(id)) all.push_back(std::move(g));
            } else if (s && size_t(only) < s->outputs.size()) {
                geometryOfData(s->outputs[size_t(only)], all);
            }
        } else if (s) {
            // Card 44A: block instances of the definitions this node gives (Copy to Points as instances) go with them.
            std::set<std::string> defs;
            for (size_t c = had; c < contents.size(); ++c)
                if (const auto* co = model::ContentObject::Cast(contents[c].get()); co && co->kind == "block") defs.insert(co->field("id"));
            if (!defs.empty())
                for (size_t i = 0; i < s->outputs.size(); ++i) {
                    if (only >= 0 && int(i) != only) continue;
                    for (const Value& v : s->outputs[i])
                        if (const auto* g = v.asGeometry(); g && *g)
                            if (const auto* r = ON_InstanceRef::Cast(g->get()); r && defs.count(uuidBraced(r->m_instance_definition_uuid)))
                                all.push_back(*g);
                }
        }
    }
    std::vector<ObjectId> ids;
    if (all.empty() && contents.empty()) return ids;
    // Card 37A: moved as a whole (offset, or its bottom centre to a point).
    ON_Xform move = ON_Xform::IdentityTransformation;
    if (place.moves()) {
        ON_BoundingBox box;
        for (const auto& g : all) g->GetBoundingBox(box, true);
        move = bakeMove(place, box);
    }
    doc.beginUndo("Bake");
    for (ObjectId gone : takeOut) doc.remove(gone);  // card 34E: the earlier bake replaced, in the same step
    for (const auto& c : contents) model::applyContent(doc, *model::ContentObject::Cast(c.get()));
    // Card 44A: a definition baked onto the model's block of the same name takes that block's id; its instances follow.
    std::map<std::string, ON_UUID> blockIds;
    for (const auto& c : contents)
        if (const auto* co = model::ContentObject::Cast(c.get()); co && co->kind == "block")
            if (const BlockDefinition* b = doc.blockNamed(co->field("name")); b && uuidBraced(b->id) != co->field("id")) blockIds[co->field("id")] = b->id;
    const int layer = model::ensureLayer(doc, place.layer);  // card 38B: a chosen layer (-1: none chosen)
    for (const auto& g : all) {
        // Batch 24 card M: display tags become the object's colour (and are dropped); a legend row is not baked.
        ON_Color colour;
        bool coloured = false;
        const auto copy = display::bakeCopy(*g, colour, coloured);
        if (!copy) continue;
        if (auto* r = ON_InstanceRef::Cast(copy.get()); r && !blockIds.empty())
            if (const auto it = blockIds.find(uuidBraced(r->m_instance_definition_uuid)); it != blockIds.end()) r->m_instance_definition_uuid = it->second;
        // Card 43A: the attributes and groups it carries go with it, as the geometry's user data (read back by Pick from Model).
        if (const attr::AttrPtr at = attr::attributesOf(g); at && !at->empty()) attr::storeInGeometry(*copy, at.get());
        if (place.moves()) copy->Transform(move);
        // Batch 24 card N: objects carrying attributes get their layer, name, linetype ... ; others go on the current layer.
        const model::Attrs own = model::attrsOf(*copy);
        if (const ObjectId id = model::addWithAttrs(doc, *copy)) {
            ids.push_back(id);
            if (layer >= 0 && !own.layer) doc.setObjectLayer(id, layer);
            if (coloured) doc.setObjectColor(id, colour);
            else if (place.colour && !own.colour) doc.setObjectColor(id, *place.colour);
            if (!tag.empty())
                if (const Object* o = doc.find(id)) {  // card 34E: tied to the graph
                    auto strings = o->userStrings;
                    strings.emplace_back(kBakeKey, tag);
                    doc.setObjectUserStrings(id, std::move(strings));
                }
        }
    }
    // Card 66N-2: objects named into a group (Bake Layer Group) become that group, the name taken off them.
    std::map<std::string, std::vector<ObjectId>> named;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id))
            for (const auto& [k, v] : o->userStrings)
                if (k == kBakeGroupKey) named[v].push_back(id);
    for (const auto& [name, members] : named) {
        const GroupRef g{doc.newGroupId(), name};
        for (ObjectId id : members) {
            const Object* o = doc.find(id);
            if (!o) continue;
            auto strings = o->userStrings;
            auto groups = o->groups;
            strings.erase(std::remove_if(strings.begin(), strings.end(), [](const auto& kv) { return kv.first == kBakeGroupKey; }), strings.end());
            doc.setObjectUserStrings(id, std::move(strings));
            groups.push_back(g);
            doc.setGroups(id, std::move(groups));
        }
    }
    doc.endUndo();
    doc.setSelection(ids);
    return ids;
}

}  // namespace

std::vector<ObjectId> bakedEarlier(const Document& doc, const std::vector<NodeId>& nodes, const std::string& out, int* latest)
{
    const std::string id = bakeIdentity(nodes, out) + ";";
    std::vector<ObjectId> found;
    int best = 0;
    for (const Object& o : doc.objects()) {
        const std::string t = tagOf(o);
        if (t.rfind(id, 0) != 0) continue;
        found.push_back(o.id);
        best = std::max(best, bakeNumber(t));
    }
    if (latest) *latest = best;
    return found;
}

std::vector<ObjectId> bake(const Graph& graph, const std::vector<NodeId>& chosen, Document& doc, const std::string& out)
{
    return bakeLinked(graph, chosen, doc, out, false).ids;
}

ON_Xform bakeMove(const BakePlace& place, const ON_BoundingBox& box)
{
    ON_3dVector d = place.offset;
    if (place.hasAt && box.IsValid()) d += place.at - ON_3dPoint(0.5 * (box.m_min.x + box.m_max.x), 0.5 * (box.m_min.y + box.m_max.y), box.m_min.z);
    return ON_Xform::TranslationTransformation(d);
}

LinkedBake bakeLinked(const Graph& graph, const std::vector<NodeId>& chosen, Document& doc, const std::string& out, bool replace,
                      const BakePlace& place)
{
    LinkedBake r;
    const std::vector<NodeId> nodes = bakeNodes(graph, chosen);
    const std::vector<ObjectId> before = bakedEarlier(doc, nodes, out, &r.earlierVersion);
    r.version = r.earlierVersion + 1;
    r.graphVersion = graph.revision();
    const std::string tag = bakeIdentity(nodes, out) + ";bake=" + std::to_string(r.version) + ";graph=" + std::to_string(r.graphVersion);
    r.ids = bakeImpl(graph, chosen, doc, out, replace ? before : std::vector<ObjectId>{}, tag, place);
    if (r.ids.empty()) {  // nothing baked: nothing replaced either
        r.version = r.earlierVersion;
        r.earlier = before;
        return r;
    }
    (replace ? r.replaced : r.earlier) = before;
    return r;
}

}  // namespace dn::nodes

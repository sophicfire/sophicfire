// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37A (docs/commands/batch37_plan.md, "37A 做完"): model objects brought into the node editor. A Pick from Model
// node (model.pick, shown as "Reference Objects") holds objects of the model either
//   - by pick: the picked objects' UUIDs (Node::refs), which can be replaced, added to or taken from; or
//   - by name / layer / type: wildcard patterns in its settings ref.name, ref.layer, ref.type, so the objects that match
//     now (also ones added later) are the node's.
// Either way the node computes again when one of its objects changes (moved, edited, renamed, put on another layer),
// and says how many were deleted. The editor (Reference Selected, R on the canvas) and MCP (nodes op=reference, and
// "refs" in op=build) use these same functions, so both make the same node.

#include <string>
#include <vector>

#include "core/Document.h"
#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

constexpr const char* kPickKind = "model.pick";
constexpr const char* kRefName = "ref.name";    // object name pattern (* and ? allowed)
constexpr const char* kRefLayer = "ref.layer";  // layer pattern: a full path ("Parent::Child") or a plain name
constexpr const char* kRefType = "ref.type";    // "Curve", "Surface", "Polysurface", "Mesh", "SubD", "Point" ...

// The node takes its objects by name / layer / type (any of ref.name, ref.layer, ref.type set), not by pick.
bool refsByQuery(const Node& n);
// The model's objects (model space, hidden ones too) matching the patterns; empty patterns match everything.
std::vector<const Object*> queryModelObjects(const Document& doc, const std::string& name, const std::string& layer, const std::string& type);
// The objects the node holds now, in order; `missing` (may be null): how many picked objects are no longer in the model.
std::vector<const Object*> referencedObjects(const Node& n, const Document& doc, int* missing = nullptr);

// "{8-4-4-4-12}" for an object.
std::string objectUuidText(const Object& o);
// The UUIDs of these objects (ids not in the model are left out).
std::vector<std::string> uuidsOf(const Document& doc, const std::vector<ObjectId>& ids);

enum class RefEdit { Replace, Add, Remove };
// `now` with `given` put in its place, added (no repeats, in order), or taken out.
std::vector<std::string> editRefs(const std::vector<std::string>& now, const std::vector<std::string>& given, RefEdit how);
// `refs` without the objects no longer in the model.
std::vector<std::string> presentRefs(const std::vector<std::string>& refs, const Document& doc);

// What a node holds, said shortly: "3 objects: 2 curves, 1 surface" (+ "; 1 deleted"), "by layer Rails: 4 curves",
// "nothing yet". `ids` (may be null) gets the objects' ids.
struct RefSummary {
    int count = 0, missing = 0;
    std::string text;  // English, for MCP; the editor shows its own translated words
    std::vector<std::pair<std::string, int>> kinds;  // "Curve": 2 ... in the order first met
    std::string by;                                  // "" (picked), or "name Rail*, layer Facade"
};
RefSummary summarizeRefs(const Node& n, const Document& doc, std::vector<ObjectId>* ids = nullptr);

// For Graph::modelChanged: what the node's objects are now (their geometry, name and layer), to see them change.
std::vector<const ON_Geometry*> refsFingerprint(const Node& n, const Document& doc);

}  // namespace dn::nodes

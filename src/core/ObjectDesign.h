// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 32C (docs/commands/ai_native_features.md, pillar 2 of docs/AI原生路线.md): the model as a design an AI client can
// read, not only geometry.
// - Where each object came from (Object::madeBy, stamped once for every command at the end of its undo step in
//   Document::endUndo): the command, what was typed and picked, its options, the objects it was made from, the commands
//   that changed it since. get_object shows it as made_by, with how to change it (History's children: a value changed and
//   made again with setHistoryValue, or a parent changed).
// - Names and tags: an object's name is 3dm's own (Object::name); its tags and its faces' names and tags are DNURBS's own
//   user data on the object's attributes in the 3dm file (Rhino keeps it unread). find_objects and select take them.
// - Relations between parts (relations): touching face against face (which faces, how much area), coaxial, coplanar
//   (flush), facing faces and the gap between them, tangent, parallel axes, mirror symmetric, the nearest distance.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ObjectInfo.h"

namespace dn {

// Tags as kept: trimmed, lower case, without empties, each once, in the order given.
std::vector<std::string> normalTags(const std::vector<std::string>& tags);

// The face labels of `before` carried over to `after`. Card 39J3: each found again by its face's geometry (the face on
// the same plane / cylinder ... as it was: made smaller by a fillet, partly cut by a boolean; on the same object, also a
// face pushed or pulled); one not found is dropped and said in `lost` ("'top' (face 4)"), never given to another face.
// `sameObject` false: `after` is another object made from `before` (a boolean's result): only the same surface counts.
std::map<int, FaceLabel> followFaceLabels(const ON_Geometry& before, const ON_Geometry& after, const std::map<int, FaceLabel>& labels,
                                          double tol, std::vector<std::string>* lost = nullptr, bool sameObject = true);
// A face's label in words, as `lost` says it: "'top' (face 4)" (its tags when it has no name).
std::string faceLabelWords(int face, const FaceLabel& l);
// Card 39J3: face names a step of `doc` could not find again on its result (Document::stampStep), numbered in order
// over the program's run (the last 50 of each document); MCP's answers say the ones a call's steps lost.
struct LostFaceName {
    unsigned long serial = 0;
    ObjectId id = 0;
    std::string what;  // "'top' (face 4)"
    std::string step;  // the step's name
};
void noteLostFaceName(const Document& doc, ObjectId id, const std::string& what, const std::string& step);
std::vector<LostFaceName> lostFaceNames(const Document& doc);
unsigned long lostFaceNameSerial();
// A face's label with its middle point and normal filled in (for finding it again later); false for a bad index.
bool placeFaceLabel(const ON_Geometry& g, int face, FaceLabel& label);

// ---- the 3dm file: tags, face labels and MadeBy on the attributes as DNURBS's user data.
void designToAttributes(const Object& o, ON_3dmObjectAttributes& attrs);
// Read back onto the object (just read from the file).
void designFromAttributes(Document& doc, ObjectId id, const ON_3dmObjectAttributes& attrs);

// ---- get_object / get_scene: made_by, tags and named faces added to the object's details (or its scene row).
void addDesignDetails(const Document& doc, const Object& o, Info& details);
Info madeByInfo(const Document& doc, const Object& o);
// A face's label as a row ({face, name, tags}).
Info faceLabelInfo(int face, const FaceLabel& l);

// ---- find_objects (and select name= / tag=)
struct FindQuery {
    std::string name;               // a part of the name (any case); `exactName`: the whole name
    bool exactName = false;
    std::vector<std::string> tags;  // the object has all of them (or, with faces, one of its faces has)
    std::string kind;               // "Brep", "Mesh", "curve" (any curve), "surface" ... as get_scene's kind (any case)
    std::string layer;              // the layer's name or full name
    std::optional<double> minSize, maxSize;  // the box's largest side
    std::string faceName;           // objects with a face of this name (part, any case)
    std::vector<std::string> faceTags;
    bool shownOnly = false;         // only objects a click could select (select name= / tag=)
};
struct FoundObject {
    ObjectId id = 0;
    std::vector<int> faces;  // the faces that matched face_name / face_tag
};
std::vector<FoundObject> findObjects(const Document& doc, const FindQuery& q);
// find_objects' answer: one row an object (id, kind, name, tags, layer, size, faces matched).
Info findObjectsInfo(const Document& doc, const FindQuery& q, int limit = 200);

// ---- relations
// Between every two of `ids` (one id: between it and every object near it). Read only.
Info relations(const Document& doc, const std::vector<ObjectId>& ids, double tol);

}  // namespace dn

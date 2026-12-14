// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 60A (docs/commands/batch60_ai_reliability.md): lasting names for a solid's faces and edges, so an AI client can
// say "top" or "hole1.wall" across edits instead of an index that changes with every boolean, fillet or push.
//
// Every face of a polysurface gets two names when the step that made it ends (Document::stampStep):
//   name       short, unique within the solid: top, bottom, side.north, wall, hole1.wall, fillet2, top.a ...
//   long_name  where it came from: "ExtrudeCrv#12/side:crv3.seg2", "Box#5/top", "BooleanDifference#14/cut:Cylinder#9/wall",
//              "FilletEdge#20/fillet:side.east|side.north" (the command, the revision the step made, then the role).
// A step that changes or uses up a named solid hands its names on to what it made: a face lying on the same plane,
// cylinder ... as one before (made smaller by a fillet, cut by a boolean, moved by a push the step said it made) keeps
// its names; one face split into several gets .a, .b ...; several merged into one keep the first's names and list
// the others (merged_from). A face of a cutter that a boolean left in the result is that cutter's face turned inside
// out: hole<N>.<its name>. A face nothing before explains is named by where it faces (top, bottom, side.east ...,
// slope.north, wall) or, for a fillet or a chamfer, fillet<N> / chamfer<N> with the faces it joins.
// Edges are named by the two faces they join, "side.north|top" (the names in alphabetical order; "top|open" for an open
// edge; ".2", ".3" ... when two faces meet along more than one edge), so they last as long as their faces do.
// A name that is gone is never guessed: resolving it says so, and names the face most like the one it was ("name X no
// longer exists (step Y took it); the most similar now is Z because ...").
// SubD faces, edges and vertices are named by their openNURBS component ids (face@12, edge@40, vertex@7), which SubD
// edits keep. Meshes have no lasting names (their faces are renumbered by most edits): indices only.
// Names are kept on the object (undo keeps them) and saved in the 3dm file as DNURBS's own user data (ObjectDesign.cpp).
// No Qt. Answers in English (for the AI client).

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;
using ObjectId = std::uint64_t;

struct FaceName {
    std::string alias;                    // short, unique within the solid
    std::string full;                     // with its source
    std::vector<std::string> mergedFrom;  // long names of the faces merged into this one (with its own), when merged
    bool operator==(const FaceName&) const = default;
};

// A name that is no longer on the solid, with what it looked like then (to say which face is most like it now).
struct GoneName {
    std::string alias, full;
    std::string step;  // the step that took it
    std::string why;   // "split", "removed", "merged into X" ...
    std::string type;  // plane, cylinder ...
    ON_3dPoint where = ON_3dPoint::UnsetPoint;
    ON_3dVector normal = ON_3dVector::ZeroVector;
    double area = 0;
    bool operator==(const GoneName&) const = default;
};

struct PartNames {
    std::vector<FaceName> faces;  // by face index
    std::vector<GoneName> gone;   // the newest last, at most kGoneKept
    int holes = 0, fillets = 0, chamfers = 0;  // the numbers given so far in this solid (hole1, fillet1 ...)
    static constexpr size_t kGoneKept = 48;
    bool operator==(const PartNames&) const = default;
};

// ---- naming at the end of a step ------------------------------------------------------------------------------------

// What a step changed a solid's faces by (the push, the move, the offset it made), so the faces can be followed even
// though their planes moved. Faces are the source's indices before the step.
struct PartHint {
    std::map<int, ON_Xform> moved;  // face moved (translated, turned) as a whole
    std::map<int, double> offset;   // face offset along its outward normal (OffsetFace)
    double shell = 0;               // Shell's thickness: each face has an inner twin this far in
};

// One solid the step's result came from: the object as it was before the step (itself when changed in place, or what
// a boolean used up), with its names (null: named on the spot by where its faces face).
struct NameSource {
    ObjectId id = 0;
    std::shared_ptr<const ON_Geometry> geometry;
    std::shared_ptr<const PartNames> names;
    std::string madeBy;  // the command that made it (for names made on the spot)
    PartHint hint;
    bool sameObject = false;  // the result is this object changed (not another made from it)
    // Card 77N: its faces' areas already measured in this step, shared by the pieces it was made into (Explode of a chain's
    // 259 links measured every link's faces again for every link).
    std::shared_ptr<std::map<int, double>> areas;
};

// What the step was: its command (the undo step's name; "[AI] " and anything after the first word are dropped), the
// revision it makes, and the curves it was given (ExtrudeCrv's sides are named after their curve's segments).
struct NameStep {
    std::string command;
    unsigned long revision = 0;
    std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> curves;
};

// The names of `g`'s faces after the step (null for what is not a polysurface, or one over kMaxNamedFaces faces).
std::shared_ptr<const PartNames> nameParts(const ON_Geometry& g, const NameStep& step, const std::vector<NameSource>& sources, double tol);
constexpr int kMaxNamedFaces = 2000;

// The command word of an undo step's name: "[AI] push_face ..." -> "push_face", "Drag faces" -> "DragFaces".
std::string stepCommandWord(const std::string& stepName);

// The object's names: the ones kept, or (none kept, or kept for a different number of faces: read from a file Rhino
// wrote, changed outside an undo step) named on the spot by where its faces face. Null when it is no polysurface.
std::shared_ptr<const PartNames> partNamesOf(const Object& o, double tol);
// The same for bare geometry (`madeBy`: the command that made it, for the long names).
std::shared_ptr<const PartNames> partNamesFor(const ON_Geometry& g, const std::shared_ptr<const PartNames>& kept, const std::string& madeBy, double tol);

// An edge's names from its faces' ("side.north|top", "Box#3/side.north|Box#3/top"); .2 ... for a second edge between
// the same two faces. By edge index.
struct EdgeName {
    std::string alias, full;
};
std::vector<EdgeName> edgeNames(const ON_Brep& b, const PartNames& names);

// ---- names to indices ---------------------------------------------------------------------------------------------

// A part given by index or by name.
using PartRef = std::variant<int, std::string>;

// The indices of the faces (or edges) `refs` name on the object (an index is taken as it is, checked by the caller).
// A name is matched as the short name, then the long name (any case); a short name split since ("top" when there are
// top.a and top.b) is refused with the pieces named; a gone one is refused with the most similar face (or edge) now.
// Empty `why` on success; `said` gets one line a name ("'top' is face 5").
std::vector<int> resolveParts(const Document& doc, const Object& o, bool faces, const std::vector<PartRef>& refs, std::string& why,
                              std::vector<std::string>* said = nullptr);
// The same for a SubD (face@12, edge@40, vertex@7; kind 0 vertex, 1 edge, 2 face): the index list_faces gives.
std::optional<int> resolveSubDPart(const ON_SubD& s, int kind, const std::string& name, std::string& why);
// A SubD part's name by its component id.
std::string subdPartName(int kind, unsigned componentId);

// "face 5 'top'" / "edge 3 'side.north|top'": how answers say a part.
std::string partWords(const Object& o, bool face, int index, double tol);

}  // namespace dn

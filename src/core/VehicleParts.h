// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67C (docs/commands/batch67_vehicles.md "67C"): a vehicle's parametric parts. Generic parts in our own shapes,
// never any maker's look: wheels (a rim with its spokes, a tyre by its aspect ratio, a brake disc), lamp clusters,
// intakes and grilles, mirrors, door handles, wipers, curved glass, aircraft propellers, rotors, engine nacelles,
// landing gear and window rows, a boat's mast, sails, rails and portholes.
//   - Each part kind has its values (metres, degrees, counts) and, for some, shapes (a lamp slim, round or split).
//   - A part is built in its own frame: x across (to the right as you face the face it sits on), y up the face, z out of
//     it. A wheel's axle and a rotor's axis are its z.
//   - It is placed on a body by a face's lasting name (card 60A: top, side.east, slope.north ...; on a body that kept
//     its names, those) and where on that face: Along and Up from -1 to 1 across the face's extent, or the face's point
//     nearest a point. The same on the 67A package's prisms and on a curved body (card 67B): only the face matters.
//   - Glass, window rows, portholes and rails take their shape from the face itself (glass follows the face's surface,
//     offset off it; windows sit on it one by one; a rail runs round its edge).
// Plain C++, no Qt.

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {
struct PartNames;
}

namespace dn::vehicle {

struct Package;
struct Params;

struct PartValue {
    std::string key;   // spokes, aspect, width ...
    std::string what;  // one line
    double def = 0, lo = 0, hi = 1;
    bool length = false;  // a length (in the model's units when typed); else a count, an angle or a share
};

struct PartKind {
    std::string id;           // wheel, lamp, grille, mirror, handle, wiper, glass, rotor, propeller, nacelle, gear, windows,
                              // portholes, mast, sail, rail
    std::string name, nameZh;  // "Wheel", "车轮"
    std::string what;          // one line
    std::string role;          // the part's role in a package: wheel, rotor, engine, gear, mast, sail, pane, fitting
    std::string face;          // where it usually sits ("side.east")
    std::vector<std::string> shapes;  // the first the default; empty when it has none
    std::vector<PartValue> values;
    bool fromFace = false;  // shaped by the face itself (glass, windows, portholes, rail)
};

const std::vector<PartKind>& partKinds();
const PartKind* partKind(const std::string& id);  // by id or name, any case
// Roles the parts add to a package that are not part of its envelope (measures leave them out).
bool isFittingRole(const std::string& role);

// One part: its kind, its shape and its values (metres, degrees, counts; the kind's defaults for those not given).
struct PartSpec {
    std::string kind = "wheel";
    std::string shape;  // empty: the kind's first
    std::map<std::string, double> v;
    double get(const std::string& key) const;
    std::string shapeOr() const;
};
// "Spokes", "spoke_count" -> "spokes"; empty when the kind has no such value.
std::string partValueOf(const PartKind& k, const std::string& word);
// A shape's index in its kind (-1 when none) and back.
int shapeIndex(const PartKind& k, const std::string& shape);

// Where on a face: the face by name (or index as text), then Along / Up (-1..1 across the face's extent from its
// middle) or the face's point nearest `at`; `out` lifts the part off the face, `turn` turns it round the face's normal.
struct Spot {
    std::string face;
    double along = 0, up = 0, out = 0, turn = 0;
    bool hasAt = false;
    ON_3dPoint at = ON_3dPoint::Origin;
};

// A frame on a face: origin on the face, z its outward normal, y up the face (world z laid on it; on a level face the
// world x), x = y cross z (to the right as you face it). `halfX` / `halfY`: the face's half extent along x and y from
// its middle; `index` the face's index, `name` its name.
struct FaceFrame {
    ON_Plane plane;
    int index = -1;
    std::string name;
    double halfX = 0, halfY = 0;
};
// The face a spot names on `body` (names: the body's kept names; null: named by where each face faces) and the frame at
// the spot. False with why (the names there are) when the face is not found.
bool faceFrame(const ON_Brep& body, const PartNames* names, const Spot& spot, FaceFrame& out, std::string& why);
// The name of the face of `body` nearest a point (names as above).
std::string faceNear(const ON_Brep& body, const PartNames* names, const ON_3dPoint& p);
// The face names of `body`, in index order.
std::vector<std::string> faceNamesOf(const ON_Brep& body, const PartNames* names);

// A part built in its own frame (x across, y up, z out; see above) and moved to `frame`. Not for the kinds shaped by a
// face (glass, windows, portholes, rail).
std::unique_ptr<ON_Brep> makePart(const PartSpec& spec, const ON_Plane& frame, std::string& why);
// A part placed on a body's face (every kind).
std::unique_ptr<ON_Brep> makePartOn(const PartSpec& spec, const ON_Brep& body, const PartNames* names, const Spot& spot, std::string& why);
// A rail along a path (posts every `spacing`, a top rail, a middle rail): the package's sheer.
std::unique_ptr<ON_Brep> railAlong(const std::vector<ON_3dPoint>& path, const PartSpec& spec, const ON_3dVector& up, std::string& why);
// A sail from its three corners (tack, head, clew) bellied `camber` (share of the chord) towards `side`.
std::unique_ptr<ON_Brep> sailOf(const ON_3dPoint& tack, const ON_3dPoint& head, const ON_3dPoint& clew, const ON_3dVector& side, const PartSpec& spec,
                                std::string& why);

// The parts a package gets by default (Params::detail): "basic" (wheels with rims and tyres, rotors and propellers as
// blades, nacelles, landing gear, mast and sails), "full" (also lamps, grilles, mirrors, handles, wipers, glass, window
// rows, portholes, rails), "none" (the plain 67A package). Per-kind values from Params::partValues ("wheel.spokes",
// "lamp.shape" as a shape index). Called by build().
void fitParts(Package& pk, const Params& p);
// "wheel.spokes" -> the kind and its value key (false when either is unknown); a shape given by name -> its index.
bool parsePartKey(const std::string& key, std::string& kind, std::string& value);
// The spec of a kind with a package's part values over its defaults.
PartSpec specOf(const std::string& kind, const Params& p);

}  // namespace dn::vehicle

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67A (docs/commands/batch67_vehicles.md, "67A"): vehicle categories and their packages.
//   - The library: data/vehicles/*.json (schema.json is the format; tools/vehicles/make_data.py writes them), the same
//     layered writing as the architectural styles, the form languages and jewelry (core/FormStyle.h's Library), kind
//     "vehicle": about (names, family, the blind-test group, how it differs from its near relatives), package (the
//     package at one fixed test size, metres and degrees), rules (how the package follows when its main dimension, the
//     wheelbase or the length, is dragged), recognition (3-5 criteria measured on the package).
//   - build(): the package of a category: the ground (or the waterline), the wheels with their wheel arches (or the
//     wings, tail, engines and rotors, or the hull, keel and mast), people as boxes at their hip points (sized from a
//     person's stature), the power and luggage volumes, the body's envelope and the glass envelope. Every part a solid
//     (the ground and the waterline a plane) with its role. Metres; x forward, y left, z up; a wheeled vehicle's rear
//     axle at x 0 on the ground, an aircraft's tail end and a boat's stern at x 0 (a boat's waterline at z 0).
//   - measure() reads the numbers off the parts' geometry (so a package read back from the model is measured as it is
//     now), fit() checks a category's criteria on them, check() is check vehicle_package: the people fit, the wheels
//     can steer inside their arches, ground clearance, approach and departure angles (cars), wing and tail ratios
//     (aircraft), beam and freeboard (boats), each by name with its number and limit.
// Plain C++, no Qt.

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn {
class Document;
struct Object;
}  // namespace dn

namespace dn::vehicle {

using Json = dn::json::Value;

// The library (kind "vehicle", registered with dn::style::libraryOf).
const dn::style::Library& library();
// The categories' ids in id order (card 67D: the form languages in the same library left out); by family (car,
// two-wheeler, heavy, aircraft, boat) in that order.
std::vector<std::string> ids();
// Card 67D: whether a library id is a form language (VehicleLanguage.h) rather than a category.
bool isLanguageEntry(const std::string& id);
std::vector<std::string> families();
std::vector<std::string> idsOfFamily(const std::string& family);
// The blind-test groups (about.group) in the order first met, and their members.
std::vector<std::string> groups();
std::vector<std::string> groupMembers(const std::string& group);
// The id a name stands for (either language, an alias); empty when none.
std::string idOf(const std::string& name);

// The package's number fields (data/vehicles/schema.json's package layer, numbers only), in the schema's order.
const std::vector<std::string>& numberFields();
// "Wheelbase", "wheel_d", "WheelD", "wheel-d" -> "wheel_d"; empty when it is no number field (or "person", "length").
std::string fieldOf(const std::string& word);
// Lengths among the number fields (the rest are angles, counts and shares).
bool isLength(const std::string& field);

// What to build: a category, numbers over its package (metres; angles in degrees), a person's stature.
struct Params {
    std::string category = "sedan";
    std::map<std::string, double> values;  // package fields given (wheelbase, track, front_overhang ...)
    double person = 1.75;                  // stature, metres
    // Card 67C: the parts fitted (VehicleParts.h fitParts): "full" (the default), "basic" or "none" (the plain package),
    // and the parts' own values over the package's choices ("wheel.spokes" = 7, "lamp.shape" = a shape's index ...).
    std::string detail = "full";
    std::map<std::string, double> partValues;
    // Card 67D: a form language (VehicleLanguage.h) shaping the category: its signature moves change the package's
    // numbers and parts before the package and its body are built (values given above keep theirs). Empty: none.
    std::string language;
};
Json paramsJson(const Params& p);
bool paramsFromJson(const Json& j, Params& out);
// "Wheelbase=2.9 Person=1.8" in metres (the rest left out when it is the category's).
std::string paramsText(const Params& p);

struct Part {
    std::shared_ptr<const ON_Geometry> geometry;
    // ground, waterline, wheel, well, body, glass, person, power, luggage, fuselage, wing, htail, vtail, engine, rotor,
    // gear, hull, keel, mast, sail, house
    std::string role;
    std::string name;  // "wheel front left", "row 2" ...
    int people = 0;    // a person part: how many people it holds
    // Card 67B: the package's envelopes a body surface replaces stay (they are measured) but are hidden; the body's
    // own parts: shell (the body's closed NURBS surfaces), window (glass patches of the shell), seam (panel lines on
    // it), cage (the SubD cage the shell is made from, hidden).
    bool hidden = false;
};

// One person: where the hip point is, the head's top, the knee, the shoulders' half width.
struct Person {
    ON_3dPoint hip, knee, heel, head;
    double halfWidth = 0.22;
    int row = 0;
    bool standing = false;
};

struct Package {
    std::string category, name, nameZh, family, form;
    std::map<std::string, double> num;  // the package's numbers as built (category's under the values given, rules applied)
    std::vector<double> seats, power, luggage, house;
    std::string posture, powerPlace, luggagePlace;
    double person = 1.75;
    std::vector<Part> parts;
    std::vector<Person> people;
    std::vector<std::string> notes;  // what the rules did ("front overhang 0.95 -> 0.97 m: follows the wheelbase")
    // Card 67D: the form language it was shaped by (empty: none) and the package values its moves changed.
    std::string language;
    std::set<std::string> languageMoved;
    // Card 67D: the fitted parts' shapes and values as made ("headlamps" -> "slim"; "headlamps.width" -> 0.37), for the
    // measures a part's own frame shows better than its box (a lamp on a rounded corner).
    std::map<std::string, std::string> fittedShapes;
    std::map<std::string, double> fittedValues;
    double n(const std::string& k, double fallback = 0) const
    {
        auto it = num.find(k);
        return it == num.end() ? fallback : it->second;
    }
};

// Card 67B (VehicleBody.cpp): the body surfaces over the package (body > 0, the default): a car's body, a soft box for a
// bus, tram, locomotive or a truck's cab, a motorcycle's tank and seat, a fuselage with airfoil wings and tail, a boat's
// hull; each from side, plan and section profiles of the package's numbers -> a cage of sections built half and mirrored
// (a SubD with reflect symmetry) -> one NURBS surface; wheel arches cut, glass patches, panel lines on the surface
// (GapCut=1 cuts them in as grooves GapW wide and GapD deep). Called by build().
void buildBody(Package& p);

// The package. False with why when the category is unknown or a value cannot be built.
bool build(const Params& p, Package& out, std::string& why);
// The numbers the package is built from: the category's, the values given over them, the rules applied (a dragged
// wheelbase or length moving the overhangs, the cabin, the span or the beam); `notes` says what followed.
bool resolveNumbers(const Json& entry, const Params& p, std::map<std::string, double>& num, std::vector<std::string>& notes, std::string& why);

// ---------------------------------------------------------------- measures, criteria, check

// The measure names (schema's recognition enum) and what each is.
const std::vector<std::pair<std::string, std::string>>& measureNames();
// Every measure that applies to this package, read off its parts (and, for the people and the angles the parts do not
// carry, its numbers).
std::map<std::string, double> measure(const Package& p);
// The category's recognition criteria on the package.
dn::form::FitResult fit(const Package& p, const Json& entry);
dn::form::FitResult fitId(const Package& p, const std::string& id);

// check vehicle_package: one item a requirement.
struct CheckItem {
    std::string item;   // people_fit, headroom, shoulder_room, knee_room, steer, ground_clearance, approach_angle,
                        // departure_angle, wheels_on_ground, turning_circle, wing_aspect, htail_ratio, vtail_ratio,
                        // htail_volume, vtail_volume, tail_rotor, rotor_overlap, cabin_width, belly, beam, freeboard,
                        // stability
    bool pass = true;
    double value = 0, limit = 0;
    bool hasValue = false, hasLimit = false;
    std::string unit;   // "m", "deg", "", "ratio"
    std::string text;   // one line in our words
    std::string level = "pass";  // pass, fail, info
};
std::vector<CheckItem> check(const Package& p);
std::string checkText(const std::vector<CheckItem>& items, const std::string& name = "vehicle_package");

// Card 67B (VehicleSurface.cpp): check vehicle_surface: the body's surfaces as reflections would show them. Closed
// shells and their weight (control points), curvature continuity across the centre plane, the highlight lines' flow
// (breaks where the curvature jumps, wobbles where a panel has a bump or a dent; core/SurfaceQuality.h highlightFlow),
// the zebra numbers of core/SurfaceQuality.h (the Gaussian curvature changing sign, inflections), the wheels seen
// through their arches; each finding with where it is on the vehicle ("door, left, 0.62 m up").
std::vector<CheckItem> checkSurface(const Package& p);
// Where a point (package metres) is on the vehicle, in words: "front wing left", "roof", "hull bow, bottom".
std::string regionOf(const Package& p, const ON_3dPoint& at);

// Card 67E: a category or a form language described in words (Vehicle Describe=, describe_style kind=vehicle name=):
// names, family, summary, test size, how it differs, the package's numbers, its rules and criteria (a language:
// VehicleLanguage.h languageText). Empty when the name is neither.
std::string describeText(const std::string& name);
// Every category by family and every language, one line each (Vehicle List, describe_style kind=vehicle).
std::string listText();

// ---------------------------------------------------------------- in a document

// Where a package sits in the model: its frame (x forward, z up; the origin at the rear axle on the ground, an
// aircraft's tail end, a boat's stern on the waterline) and model units per metre.
struct Place {
    ON_Plane frame = ON_Plane::World_xy;
    double unitsPerMetre = 1;
    ON_Xform xform() const;    // package metres -> model
    ON_Xform inverse() const;  // model -> package metres
    std::string text() const;
    static bool parse(const std::string& s, Place& out);
};

// The user text keys every part carries.
extern const char* const kIdKey;        // "Vehicle.Id": one package's parts share it
extern const char* const kRoleKey;      // "Vehicle.Role"
extern const char* const kPartKey;      // "Vehicle.Part"
extern const char* const kParamsKey;    // "Vehicle.Params" (JSON of Params)
extern const char* const kPlaceKey;     // "Vehicle.Place"
extern const char* const kPeopleKey;    // "Vehicle.People" (a person part's count)

// A display colour for a role.
ON_Color roleColour(const std::string& role);

// The package a document's objects make (those carrying a package id among `objs`, or every part of the package one of
// them belongs to): its params and place from their user text, its parts as they are now in package metres. False when
// none of them is a vehicle part.
bool fromDocument(const Document& doc, const std::vector<const Object*>& objs, Package& out, Place& place, std::string& why);

}  // namespace dn::vehicle

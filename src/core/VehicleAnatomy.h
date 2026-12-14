// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67F (docs/commands/batch67_vehicles.md "67F"): a car's anatomy. The named hard points a car is drawn from, after
// the general, public conventions of car design (in our own words): the cowl point and the windscreen's foot, the
// A-pillar's foot and top, the roof's front and rear headers, the B, C (and D) pillars, the belt line where the
// glasshouse sits on the body, the shoulder line under it, the daylight opening (DLO: the side glass's outline), the
// bonnet's shut lines along the fender tops and at the cowl, the front fascia with its bumper line, the grille opening
// between the headlamps, the lamps in the body's corners, the door cut lines following the pillars, the sill.
//   - anatomyOf(): the hard points of a package from its numbers (package metres; x forward, y left, z up; the rear
//     axle at x 0). The body (VehicleBody.cpp) builds the greenhouse, the glass, the pillars and the panel lines from
//     them; the fittings (fitCarAnatomy) are placed by them, not by loose face coordinates.
//   - The typical ranges a category keeps (data/vehicles/<id>.json, the "anatomy" layer, written by
//     tools/vehicles/make_data.py): the windscreen's rake from vertical, the pillars' widths seen from the side, the
//     DLO's share of the height, the cowl's height over the front axle, the front axle to the cowl point.
//   - checkAnatomy() is check vehicle_anatomy: measured on the parts as they are (so a package read back from the model
//     is checked as it is now): the pillars there and in their ranges, the windscreen's rake, the wipers parked on the
//     cowl under the glass's foot, the mirrors at the A-pillar's foot, the handles on the shoulder line inside a door,
//     the door cuts at the pillars and clear of the arches, the grille in the fascia between the lamps, the lamps in the
//     corners, no fitting floating off the body or sunk into it.
// Plain C++, no Qt.

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/Vehicle.h"
#include "opennurbs.h"

namespace dn::vehicle {

// One opening of the side glass (front to rear) and the pillar behind it.
struct SideOpening {
    std::string name;  // "front door glass", "rear door glass", "quarter glass"
    bool door = true;  // a door's glass (the door's cut lines follow it); a fixed quarter glass is not
};

// The typical range of one anatomy measure (the category's "anatomy" layer).
struct AnatomyRange {
    double lo = 0, hi = 0;
    bool set = false;
};

struct Anatomy {
    bool car = false;      // a car with a closed glasshouse (the convertible: only its windscreen frame)
    bool open = false;     // roof down: no greenhouse, an A-pillar frame round the windscreen
    std::string pillars;   // the pillars along the side, front to rear: "ABC", "ABCD"
    std::vector<SideOpening> openings;
    // The axles and the ends.
    double frontAxle = 0, nose = 0, tail = 0, wheelR = 0, width = 0;
    // The windscreen: its foot at the centre (the cowl point) and its top (the roof's front header); the roof's rear
    // header; the rear glass's foot.
    double cowlX = 0, cowlZ = 0, headerX = 0, roofZ = 0, roofRearX = 0, rearBaseX = 0, rearBaseZ = 0;
    double screenBow = 0.12;  // the windscreen's centre ahead of its corners (plan)
    double rearBow = 0.1;     // the rear glass's centre behind its corners
    // The belt (the glass's foot on the side) at the cowl and its rise to the rear; the shoulder line under it.
    double beltZ = 0, beltRise = 0, shoulderZ = 0;
    // The side glass's top (the DLO's top; the roof rail above it).
    double dloTopZ = 0, rail = 0.07;
    // Pillar widths seen from the side (across the pillar), by letter; the B pillar's middle at the belt.
    std::map<char, double> pillarWidth;
    double bX = 0;
    // A quarter glass's pillar (C on a car with a quarter glass) middle at the belt; the rear door's glass rear edge.
    double cX = 0;
    // The doors' cut lines at the belt: the front door's front edge (behind the A-pillar's foot) and rear edge (the B
    // pillar), the rear door's rear edge (the C pillar's foot, round the rear arch); the sill (the doors' bottom).
    double frontDoorFrontX = 0, frontDoorRearX = 0, rearDoorRearX = 0, sillZ = 0;
    int doors = 2;  // doors each side
    // The front: the bonnet's front edge, the bumper line, the lamps' and the grille's heights.
    double bonnetFrontX = 0, bumperFrontZ = 0, bumperRearZ = 0;
    double lampZ0 = 0, lampZ1 = 0, tailLampZ0 = 0, tailLampZ1 = 0;
    bool pillarsBlack = false;  // the B and rear pillars dark (a floating roof)
    std::map<std::string, AnatomyRange> ranges;
    // The belt's height at x (it rises to the rear by beltRise from the cowl to the tail).
    double beltAt(double x) const;
};

// The hard points of a package (a car; `car` false otherwise) from its numbers and its category's anatomy layer.
Anatomy anatomyOf(const Package& p);
// The category's anatomy ranges ("screen_rake", "a_pillar" ... ) from the library; empty for a category without one.
std::map<std::string, AnatomyRange> anatomyRanges(const std::string& category);

// Whether cars are built by their anatomy (the greenhouse, the glass between pillars, the fittings by the hard points):
// yes, unless DNURBS_VEHICLE_67F_OFF is set (the preview tool's "before" pictures: the 67B-67E body as it was).
bool anatomyBuilt();

// check vehicle_anatomy (cars; other vehicles: one info item).
std::vector<CheckItem> checkAnatomy(const Package& p);

// ---------------------------------------------------------------- tools the body and the fittings share

// A closed thin solid lying on a surface: a grid of points on it (rows along the part, each row across it) and their
// outward normals, from `below` under the surface to `above` over it (a lamp's lens, the grille's opening, a wiper's
// blade). Made as a small closed skin (rings round its section, a point at each end).
std::unique_ptr<ON_Brep> conformalSlab(const std::vector<std::vector<ON_3dPoint>>& grid, const std::vector<std::vector<ON_3dVector>>& normals, double below,
                                       double above);

// Rays against a package's body surfaces (meshed once).
class BodyRays {
public:
    void add(const ON_Brep& b, double tol = 0.004);
    bool empty() const { return tris_.empty(); }
    // The first hit from `from` along `dir` (within `reach`): the point and the surface's normal facing back along the
    // ray. False when nothing is hit.
    bool hit(const ON_3dPoint& from, const ON_3dVector& dir, double reach, ON_3dPoint& at, ON_3dVector& normal) const;
    // The nearest distance from a point to the meshed surfaces (and the nearest point).
    double distance(const ON_3dPoint& q, ON_3dPoint* nearest = nullptr) const;

private:
    struct Tri {
        ON_3dPoint a, b, c;
        ON_3dVector n;
    };
    std::vector<Tri> tris_;
    // The surfaces themselves: a ray the mesh lets through (a face the mesher left out, round a Boolean's cut) is cast
    // on them.
    std::vector<std::shared_ptr<const ON_Brep>> breps_;
    bool hitMesh(const ON_3dPoint& from, const ON_3dVector& dir, double reach, ON_3dPoint& at, ON_3dVector& normal) const;
};

// The car's fittings placed by its hard points on its body surfaces (headlamps and tail lamps in the corners, the grille
// opening and the lower intake in the fascia, the mirrors on the sail at the A-pillar's foot, the handles on the
// shoulder line in each door, the wipers parked on the cowl along the glass's foot). Called by fitParts for a car with
// a body; the shapes and values from the package's part values (Params::partValues, a language's).
void fitCarAnatomy(Package& pk, const Params& p);

}  // namespace dn::vehicle

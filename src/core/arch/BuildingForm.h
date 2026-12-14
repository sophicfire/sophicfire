// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59C (docs/commands/batch59_curved_architecture.md, "59C 曲面体块变成建筑"): what Building Rules needs to build on
// a mass that is not an upright prism (a 59A twisted or leaning block, a ramp-roofed house, a SubD blob, a mesh): the
// mass's own surface between two heights, facade by facade.
//
// A storey's band is cut at a few heights (51A's sections: closed breps, extrusions, SubD and meshes alike). Each ring
// of the foot section is matched to its ring at the other heights (corner to corner where the corners agree, by length
// round a smooth ring, else by the nearest point), split into facades (corner to corner: a sharp corner or a tight round;
// card 59C2: a smooth run however far it turns is one facade, a ring with no corner one facade wrapped all the way round)
// and each facade said to be:
//   Upright  the same at every height (a vertical wall, as before 59C);
//   Plane    a straight wall in one vertical plane whose ends move (a side wall under a sloping roof, a leaning block's
//            side): built upright with its outline following the ends;
//   Morph    sloped, twisted or curved: built on a straight line of its length and moved onto the true surface by
//            Morph (walls, openings, balconies and all), levels kept level.
// Our own code: sections from core/arch/Floors.h, the rest plain openNURBS.

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/UrbanPlan.h"
#include "opennurbs.h"

namespace dn::arch::building::form {

using Pt = ON_2dPoint;
using Ring = std::vector<Pt>;
using Region = dn::urban::Region;

// The masses' section at height z: regions, outer rings counterclockwise and holes clockwise (51A's cut).
std::vector<Region> sections(const std::vector<const ON_Geometry*>& masses, double z, double tol);

// Whether a geometry is a mass this takes (a closed brep or extrusion, a SubD, a mesh).
bool isMassGeometry(const ON_Geometry& g);

// A closed mesh of the mass to cut (fine: within 2 mm of a metre-sized surface): cutting a mesh is many times faster
// than intersecting a polysurface's surfaces, and a SubD's surface (not its cage) is what is cut. Null when it cannot be
// meshed (then the mass is cut as it is).
std::shared_ptr<const ON_Geometry> cutMesh(const ON_Geometry& g, double m);
// The box of what is cut (a SubD's surface, not its cage).
ON_BoundingBox cutBox(const ON_Geometry& g);

struct Facade {
    enum class Kind { Upright, Plane, Morph };
    Kind kind = Kind::Upright;
    std::vector<double> zs;                          // the heights it was cut at, from the foot up
    std::vector<std::vector<ON_3dPoint>> pts;        // per height: the run's points (z the height)
    std::vector<double> us;                          // per point: length along the foot run from its start
    Pt a;                                            // the straight line it is built on: from a along d, length L
    ON_2dVector d{1, 0};
    double L = 0;
    bool curved = false;                             // the foot run is not straight
    bool closed = false;                             // card 59C2: wrapped all the way round (no corner): its ends meet
    double turn = 0;                                 // how far it turns (radians)
    bool roofLike = false;                           // slopes more than a wall (offset along its normal)
    double slope = 0;                                // its steepest slope from level (radians, 90 degrees upright)
    std::vector<std::pair<double, double>> extent;   // Plane: the ends along the line at each height
    double bearing = 0;                              // degrees clockwise from north the foot looks to

    // The true surface at length u along the facade and height z (extended past the ends and heights).
    ON_3dPoint at(double u, double z) const;
    // Outward and level (unit).
    ON_3dVector out(double u, double z) const;
    // The surface's outward normal (unit).
    ON_3dVector normal(double u, double z) const;
};

struct RingBand {
    bool hole = false;
    std::vector<Facade> facades;
    Ring corners;                // the facades' starts at the foot: a polygon for the corner rules
    bool matched = true;         // found at every height (false: built upright from the foot)
};

struct Band {
    std::vector<RingBand> rings;
    std::vector<Region> foot;    // the foot section
    std::vector<std::string> notes;
    bool upright() const;        // every facade upright
};

// The band of the masses between z0 and z1 (a storey, or a band of the roof above the last one): cut at z0, z1 and, where
// the surface bends between them, at the middle and quarters. Lengths in model units, m of them a metre.
Band band(const std::vector<const ON_Geometry*>& masses, double z0, double z1, double tol, double m);
// The same with the sections given (a cache of them: a storey's cuts are shared with its slab and the next storey's).
using SectionFn = std::function<std::vector<Region>(double z)>;
Band band(const SectionFn& sections, double z0, double z1, double tol, double m);

// What Morph moves a brep by.
struct MorphMap {
    const Facade* f = nullptr;
    bool alongNormal = false;    // roof-like: thickness along the surface's normal (else level)
    // Openings kept flat: points with u in [u0, u1] go onto the plane through the surface's corners of the opening
    // [u0, u1] x [z0, z1] (a flat pane, even on a wall curved both ways), `in` further in along its normal.
    struct Flat {
        double u0 = 0, u1 = 0, z0 = 0, z1 = 0, in = 0;
    };
    std::vector<Flat> flats;
    double stepU = 0;            // spans of at most this along u where the facade curves (0: none; not within a flat)
    // Card 59C2: where the spans break along u (spanBreaks): the same places for every piece of the facade, closer where
    // it turns tighter (a face and the edges on it then agree); empty: spans of stepU.
    std::vector<double> breaksU;
    ON_3dPoint operator()(const ON_3dPoint& p) const;
};

// Card 59C2: lengths along a curved facade where its spans break: every `angle` (radians) of turn of its foot, and at
// most `most` apart (0: no most).
std::vector<double> spanBreaks(const Facade& f, double angle, double most);

// Each point of `b` (built on the facade's straight line: u along d from a, w out, z up) put on the true surface:
// f.at(u, z) + w * (out or normal). Faces and edges are made NURBS first, cubic along u with spans of stepU where the
// facade curves, with knots at the cut heights; the trims stay as they are.
void morph(ON_Brep& b, const MorphMap& map);

// How far in a flat pane over [u0, u1] x [z0, z1] must sit so it nowhere stands out of the surface.
double flatInset(const Facade& f, double u0, double u1, double z0, double z1);
// The gentlest slope (rise over run) of the facade between two of its cut heights where it moves level (-1: none).
double gentlest(const Facade& f);

}  // namespace dn::arch::building::form

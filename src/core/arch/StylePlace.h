// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49B (docs/commands/style_components.md): the style components placed on a 45C building. A style's elements.list
// names component types (data/arch_components, builders style.*); Building Rules finds them here and puts them where
// 49A left placeholders: a portico's columns become columns of the order with an entablature round three sides and a
// pediment; a Chinese gallery's columns become eave columns with beams, que-ti and bracket sets under an eave purlin;
// the roof's cornice slab becomes a moulded cornice, the parapet a balustrade, the plinth a platform with steps;
// punched windows get surrounds, corners quoins, piers giant pilasters; a pitched roof gets tile rolls, ridges and
// upturned corners, and bracket sets under its eave. Everything goes into a kit in model coordinates (the caller turns
// its groups into the building's pieces). Plain C++, no Qt.

#include <functional>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/arch/ComponentType.h"
#include "core/arch/Roof.h"
#include "core/arch/StyleKit.h"

namespace dn::arch::building::styled {

using dn::component::TypePtr;

// The components a building's style lists, by the role they play here (null: not listed).
struct Set {
    TypePtr order, pilaster, entablature, cornice, pediment, balustrade, surround, arched, quoins;  // classical
    TypePtr platform, bracket, eaveColumn, beam, queti, tiles, corner;                              // chinese
    TypePtr post;                                                                                   // modern
    TypePtr buttress, pinnacle, rose, gableWall, dome, iwan, fins, spire;                           // card 49C: extras
    std::vector<std::string> used;     // the ids found
    std::vector<std::string> unknown;  // names that are no component (49A rule words, or wrong)
    double m = 1;                      // model units per metre
    bool full = true;
    bool light = false;                // a tall building (over four storeys): plainer surrounds, fewer balusters and tile rolls
    bool any() const { return !used.empty(); }
    bool chinese() const { return bracket || eaveColumn || beam || tiles || corner || platform; }
    // millimetres to model units
    double mm(double v) const { return v / 1000 * m; }
};
// The style's element names resolved (ids or aliases, through `types` then the library).
Set resolve(const std::vector<std::string>& names, const std::function<TypePtr(const std::string&)>& types, double m, bool full);

// A classical portico: columns of the order on a line `depth` out from the wall run a -> b (outwards on its right)
// between `from` and `to` along it, standing on z, `h` to the top of the entablature; the entablature round its three
// sides back to the wall; a pediment over the front (or a flat top). False when the order cannot stand there.
bool portico(kit::Kit& k, const Set& s, const Pt& a, const Pt& b, double from, double to, double depth, double z, double h, bool pediment);
// Columns of the order at `cols` on the counterclockwise ring `ring` (their axes), an entablature round it.
bool peristyle(kit::Kit& k, const Set& s, const Ring& ring, const std::vector<Pt>& cols, double z, double h);

// A Chinese gallery: eave columns at `cols` (on the counterclockwise ring `ring`; its corners are columns too), beams
// and a plate round the ring, que-ti, bracket sets on the columns and between them, an eave purlin `reach` out; all
// from z up to z + h. The fen from the cai-fen grade nearest the column size (metres).
struct Gallery {
    bool ok = false;
    double top = 0;    // the eave purlin's top
    double reach = 0;  // how far out of the ring the purlin stands
    double fen = 0;
    int grade = 0;
};
Gallery gallery(kit::Kit& k, const Set& s, const Ring& ring, const std::vector<Pt>& cols, double z, double h, double columnM);
// Bracket sets on a wall's top (the plan's rings, outwards on the right of counterclockwise rings): a plate, sets at
// the corners and about every `bay`, the wall carried up between them, an eave purlin. Returns their height (0: none).
double bracketRing(kit::Kit& k, const Set& s, const Region& plan, double z, double bay, double fen, double wall);
// A pitched roof dressed: tile rolls on its slopes, ridges on its ridges and hips (end ornaments on the main ridge),
// its corners turned up.
void roofDress(kit::Kit& k, const Set& s, const roof::Result& rr, double fen, double pitch, double fascia, bool corners);
// The roof's own turned-up corners for a style with tiles or flying corners (roof::Params::cornerLift, cornerPush,
// cornerReach); nothing for others. Before roof::build; roofDress then adds only the corner beams' ends.
void cornerLift(const Set& s, roof::Params& p, double fen);

// A surround round an opening u0..u1 x v0..v1 of a facade (its wall face at A, along U, out N); head: none, cornice,
// triangular, segmental.
void surround(kit::Kit& k, const Set& s, const ON_3dPoint& A, const ON_3dVector& U, const ON_3dVector& N, double u0, double u1, double v0, double v1,
              const std::string& head);
// Quoins up a convex corner c (the incoming facade along uIn, outwards nIn) from z0 to z1.
void quoins(kit::Kit& k, const Set& s, const Pt& c, const ON_2dVector& uIn, double z0, double z1);
// A giant pilaster at u along a facade (wall face at A, along U, out N), from z0 to z1, `width` wide.
void pilaster(kit::Kit& k, const Set& s, const ON_3dPoint& A, const ON_3dVector& U, const ON_3dVector& N, double u, double z0, double z1, double width);
// A moulded cornice round a plan's rings, its top at `top`, `height` high, reaching `proj` out.
void corniceRing(kit::Kit& k, const Set& s, const Region& plan, double top, double height, double proj, double wall);
// A balustrade along every edge of a plan's rings, standing on z, `height` high, its middle `inset` in from the line.
void balustradeRing(kit::Kit& k, const Set& s, const Region& plan, double z, double height, double inset, double pedestal);
// The platform's dressing round the plinth region g (z0 up h): a base course, a coping, steps in front of the entrance
// (centred on `at` on the edge a -> b, `width` wide).
void platform(kit::Kit& k, const Set& s, const Region& g, double z0, double h, bool steps, const Pt& a, const Pt& b, const Pt& at, double width);
// A post (pilotis) of the style's type at c from z, h high, d across.
void post(kit::Kit& k, const Set& s, const Pt& c, double z, double h, double d);

// ---- card 49C (docs/commands/batch49_styles.md): components the 49C styles need that 49B built but did not place.
struct Extras {
    Ring base;                      // the ground storey's outer ring (counterclockwise): buttresses, fins, the iwan
    std::vector<Ring> baseHoles;    // its courtyards (for the dome's place on a ring building)
    std::vector<double> edgeTop;    // for each edge of `base`: the wall top of the highest storey that still has it
    Region top;                     // the top storey's plan: domes, spires, pinnacles, gables
    double z0 = 0;                  // the wall's foot (on the plinth)
    double zBody = 0;               // the top of the base (fins start there)
    double wallTop = 0;             // the top storey's wall top
    double roofZ = 0;               // flat roofs: the roof's top (on the slab)
    double parapet = 0;             // flat roofs: the parapet's height
    bool flat = true;
    double pitch = 30, overhang = 0, eaveZ = 0;  // pitched roofs
    std::vector<int> gables;        // pitched roofs: the edges of `top`'s outer ring standing as gables
    int entrance = -1;              // the entrance edge of `base`
    std::function<int(double)> bays;  // the bays of a facade of this length
};
bool hasExtras(const Set& s);
// Buttresses (with their pinnacles) at the bay lines of every facade, pinnacles on a flat roof's corners, Art Deco
// fins at the bay lines rising past the parapet, a rose window in each gable, stepped gable walls (马头墙) over the
// gables, a dome (or a setback spire) on a flat roof, an iwan portal at the entrance.
void extras(kit::Kit& k, const Set& s, const Extras& e);

}  // namespace dn::arch::building::styled

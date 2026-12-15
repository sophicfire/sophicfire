// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49B (docs/commands/style_components.md, docs/commands/batch49_styles.md): the style component library. Each
// component is modelled by its own rules in module units: the five classical orders (column height in lower diameters,
// entasis, flutes, bases and capitals; the Ionic volute is 48A's construction), the entablature (48A moulding stacks),
// pediments, pilasters, arcades on 48A arches, window surrounds, quoins, balustrades; the Chinese platform, bracket sets
// by the cai-fen grade (48B's data), eave columns, beams and que-ti, lattice doors, stepped gable walls, upturned eave
// corners, tile rolls and ridges, the hanging-flower gate, leak windows and brick-and-stone walling; medieval pointed
// windows, buttresses, flying buttresses, rose windows (47C tracery), pinnacles and arcades; modern pilotis, sun
// breakers, louvres, board-marked concrete, skylights, cantilevers, space trusses, double skins, perforated panels,
// battens, green balconies and membranes; Japanese verandas, deep eaves, shoji, projecting lattices and earth walls;
// Islamic domes, arcades, iwans and lattice screens; Art Nouveau ironwork, Art Deco fins and spires, Secession grids.
//
// A component is built into a kit (core/arch/StyleKit.h) at the kit's place, in its own frame: x along the wall,
// y out towards the viewer, z up (a mirrored frame is fine: the kit turns the faces). Its type (data/arch_components/*.json, builder style.*)
// gives every size in modules; the module is a length (a classical order's lower diameter, a Chinese hall's fen, a
// foot ...). Building Rules (core/arch/BuildingRules.cpp) places them into facade bays, colonnades, cornices and roofs
// with the helpers below. Plain C++ and openNURBS, no Qt.

#include <map>
#include <string>
#include <vector>

#include "core/arch/ComponentType.h"
#include "core/arch/StyleKit.h"

namespace dn::arch::parts {

using kit::Kit;
using kit::Place;
using kit::V2;
using Values = dn::component::Values;

struct Made {
    bool ok = false;
    std::string why;
    double width = 0, height = 0, depth = 0;  // model units: its overall size
    std::map<std::string, double> dims;       // named sizes (model units): "shaft", "capital", "entablature" ...
};

struct Ctx {
    double module = 1;  // model units in one module
    bool full = true;   // full detail (flutes, leaves, dentils, tile rolls); false: the simple reading from afar
};

// The builders (schema "builders": style.order, style.entablature ...), and whether a builder is one of them.
const std::vector<std::string>& builders();
bool isStyleBuilder(const std::string& builder);
// The family a builder belongs to (classical, chinese, medieval, modern, japanese, islamic, decorative).
std::string familyOf(const std::string& builder);

// The component at the kit's place. `a` are the builder's arguments (numbers in modules, angles in degrees, counts;
// choices as words); a missing argument takes the builder's own default.
Made build(const std::string& builder, const Values& a, const Ctx& c, Kit& k);

// ---------------------------------------------------------------- classical orders
struct Order {
    std::string name;
    double height = 8;       // the column (base, shaft, capital) in lower diameters
    double base = 0.5, capital = 0.5;
    double entablature = 2;  // in diameters (a quarter of the column)
    double architrave = 0.25, frieze = 0.375, cornice = 0.375;  // shares of the entablature
    int flutes = 0;
    bool fillets = false;    // flutes parted by fillets (Ionic and later), or meeting in sharp arrises (Doric)
    double entasis = 5.0 / 6.0;  // the upper diameter over the lower
};
// tuscan, doric, ionic, corinthian, composite (any case; "" or unknown: tuscan).
const Order& order(const std::string& name);
const std::vector<std::string>& orderNames();

// A column of `order`, lower diameter D (model units), standing on the kit's origin (axis up z); `height` in
// diameters (0: the order's). base: "auto", "attic", "tuscan", "none". Pilaster: a flat pilaster against the wall
// (y = 0 is the wall face, it stands out along +y). Returns the sizes (shaft, capital, base, top radius).
Made column(Kit& k, const Order& o, double D, double height, const std::string& base, bool pilaster, bool full, int flutes = -1);
// An entablature of `o` (lower diameter D) swept along `path` (kit coordinates, z = the architrave's foot), its front
// on the side `right` of the path's direction (seen from above), standing back `back` behind the architrave face.
// Triglyphs (Doric) and dentils / modillions (Ionic and later) along each straight run in full detail; Doric triglyphs
// over `axes` (points on the path's runs: column axes), and halfway between them.
Made entablature(Kit& k, const Order& o, double D, const std::vector<ON_3dPoint>& path, bool closed, bool right, double back, bool full,
                 const std::vector<ON_3dPoint>& axes = {}, double heightD = 0);
// The entablature's front profile (projection, height) in diameters, from 48A's moulding stacks.
std::vector<V2> entablatureProfile(const Order& o, double heightD = 0);
// A cornice alone (the entablature's top member) as a section (projection, height) for a height h (model units).
std::vector<V2> corniceProfile(const Order& o, double h);
// A pediment over a front `width` wide (model units, the cornice's outer edges) at the kit's origin (its foot's middle
// on the entablature top, front face at y = 0): raking cornices, a tympanum set back, a gable roof `depth` back.
Made pediment(Kit& k, const Order& o, double D, double width, double pitchDeg, double depth, bool full);
// A balustrade along a line (kit x from 0 to `length`), `height` high: plinth, rail, vase balusters, pedestals about
// every `pedestal` (model units, 0: only at the ends).
Made balustrade(Kit& k, double length, double height, double pedestal, bool full, bool light = false);

// ---------------------------------------------------------------- arches (48A) and openings
// The intrados of an arch from (-span/2, 0) over the crown to (span/2, 0): 48A's arch types (semicircular,
// equilateral, lancet, drop, segmental, three-centred, five-centred, ogee, tudor) and horseshoe; rise 0: the type's.
std::vector<V2> archCurve(const std::string& type, double span, double rise, int pieces);
// An arched (or square) opening's outline in the wall plane (x across, y up from the sill): jambs to `spring`, then the
// arch. Counterclockwise.
std::vector<V2> archOpening(const std::string& type, double width, double spring, double rise, int pieces);

// ---------------------------------------------------------------- Chinese (cai-fen)
// One fen of a cai-fen grade in metres (48B's data: grade 1 to 8).
double fenMetres(int grade);
// The grade whose standard column (36 fen across, a tingtang hall's) is nearest `columnM` metres.
int gradeForColumn(double columnM);
// A bracket set (dougong) on the kit's origin (the top of the column or plate it sits on), facing +y; `jumps` 1 or 2
// (four or five puzuo), kind "column", "between" or "corner" (corner: projecting along +y and -x too and on the
// diagonal). In fen (model units per fen). dims: "height", "reach" (how far out its eave purlin stands).
Made bracketSet(Kit& k, double fen, int jumps, const std::string& kind, bool full);
// The height and reach of a bracket set in fen.
double bracketHeightFen(int jumps);
double bracketReachFen(int jumps);

// Tile rolls on a sloped planar roof face (its outline, counterclockwise seen from above; downhill unit vector): a roll
// every `pitch` (model units) running down the slope, `r` round. Faces of the rolls made.
// joined: the face is one strip of a slope cut in pieces (a roof turned up at its corners): the rolls on a grid fixed in
// the model (level, along the slope's eave) so the pieces' rolls line up, running to the piece's edges without gaps.
int tileRolls(Kit& k, const std::vector<ON_3dPoint>& face, const ON_3dVector& normal, const ON_3dVector& downhill, double pitch, double r,
              bool joined = false);
// A ridge piece along a line (a to b) `w` wide and `h` high above it, with raised ends (kind "main": the end ornaments
// turned up; "hip": plain).
void ridge(Kit& k, const ON_3dPoint& a, const ON_3dPoint& b, double w, double h, const std::string& kind, bool full);
// An upturned eave corner (flying corner) at a convex eave corner `c` between the eave lines coming in along `in` and
// going out along `out` (level units), at the eave's height; `reach` how far along each eave it lifts, `lift` how high
// the tip rises, `push` how far it reaches out past the corner, `t` the eave's thickness.
// band false: only the corner beam's end (仔角梁), for a roof that turns up at its corners itself (roof::Params::cornerLift):
// `c` is then the lifted corner, `lift` the beam end's own upturn past it.
void flyingCorner(Kit& k, const ON_3dPoint& c, const ON_3dVector& in, const ON_3dVector& out, double reach, double lift, double push, double t,
                  double pitchDeg, bool full, bool band = true);

}  // namespace dn::arch::parts

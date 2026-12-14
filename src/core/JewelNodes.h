// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-1 (docs/commands/batch66_jewelry_language.md, "66N" items 1-7): the geometry behind the jewelry and placing
// nodes. Like card 66S's tools (core/ScaleTools.h, core/ScaleDecor.h) every length here is in model units; the nodes take
// the defaults from the scale (core/Scales.h), the method never changes with it, so the same prong is a ring's claw at
// the Jewelry scale and a glass fin's point fixing at the Architecture scale.
//
//   outline points  points on any closed outline by a rule: six, cross, symmetric, diagonal, by count, free (angles)
//   place modes     graded sizes along a curve, at shares of it, in a range of it, between two rails, on anchors, in
//                   a rectangle (straight or staggered rows), sized by carats (or weight)
//   prongs          prong types (round, claw, V, flat, double, bead, button) round a piece or at given points
//   bezels          single, double, an outer ring, or swept along any outline
//   gallery, basket an under-gallery (posts, crosses or arches between two rails), a net plate with openings (Voronoi,
//                   honeycomb, or given cells such as a batch 47 tracery's), a basket or a lantern
//   groove, hole    a cutter between two curves (channel, claw, bright cut, flow), seats and straight or tapered holes
//   rope, beads, chain  line parts along a curve
//   flow onto       a straight design carried onto a ring, a bangle, a Moebius band, any curve's band or a surface
//
// The ideas come from the public pages of jewelry tools named in the batch doc (their feature lists only); the code,
// names and drawings are our own. Plain C++, no Qt.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Jewelry.h"
#include "core/ScaleTools.h"
#include "opennurbs.h"

namespace dn::jewelnodes {

namespace st = dn::scaletools;

// A word out of a list (any case; a unique start is enough); -1 when none.
int namedIndex(const std::string& text, const std::vector<std::string>& names);

// ---------------------------------------------------------------- frames and sweeps

// A frame along a curve at a length: origin on it, x along it, z "up" (the curve's plane normal when it is planar, else
// a frame turned as little as it can), y = z x x.
class CurveFrames {
public:
    explicit CurveFrames(const ON_Curve& c, const ON_3dVector* up = nullptr, int samples = 256);
    bool ok() const { return m_length > 0; }
    double length() const { return m_length; }
    bool closed() const { return m_closed; }
    ON_Plane at(double len) const;
    // The plane the curve lies in (when it does) and its middle (the centroid of its samples).
    bool planar() const { return m_planar; }
    ON_3dPoint middle() const { return m_mid; }

private:
    std::vector<double> m_s;
    std::vector<ON_3dPoint> m_p;
    std::vector<ON_3dVector> m_t, m_z;
    double m_length = 0;
    bool m_closed = false, m_planar = false;
    ON_3dPoint m_mid;
};

// A tube-like surface through rows of points: row j is the section at station j (every row the same number of points,
// a closed loop not repeating its first). `smooth`: the section is a smooth (cubic, periodic) loop, else a polygon.
// `closedAlong`: the stations go round (periodic), else the ends are capped flat. A closed solid, or null.
std::unique_ptr<ON_Brep> loftRows(const std::vector<std::vector<ON_3dPoint>>& rows, bool smooth, bool closedAlong, double tol);
// A round tube of radius r(i) round the points (each station's radius), closed round when `closed`.
std::unique_ptr<ON_Brep> tubeThrough(const std::vector<ON_3dPoint>& pts, const std::vector<double>& radii, bool closed, double tol);
// A closed polyhedron from rings of an outline (each ring: offset d outward, height z in `frame`), capped at both ends
// when `capped` (else the first and last ring must be the same: a loop of a profile).
std::unique_ptr<ON_Brep> outlineRings(const std::vector<ON_2dPoint>& outline, const std::vector<std::pair<double, double>>& prof,
                                      const ON_Plane& frame, bool capped);
// A closed curve as a counterclockwise polygon in its plane (at most `most` corners), and that plane (z up when it can).
bool polygonOf(const ON_Curve& c, std::vector<ON_2dPoint>& poly, ON_Plane& plane, int most = 160);

// ---------------------------------------------------------------- outline points

enum class PointRule { Six, Cross, Symmetric, Diagonal, Count, Free };
const std::vector<std::string>& pointRuleNames();
std::optional<PointRule> pointRuleNamed(const std::string& text);
struct OutlinePointSettings {
    PointRule rule = PointRule::Six;
    int count = 6;              // Symmetric, Count (Six 6, Cross and Diagonal 4)
    double angle = 0;           // degrees the set is turned (0: the first point at the top, along the plane's y)
    std::vector<double> at;     // Free: angles in degrees from the top (clockwise as seen from above, as a clock)
    double inset = 0;           // moved in (out when below 0) from the outline, in its plane
};
struct OutlinePoint {
    ON_3dPoint p;
    ON_3dVector tangent, outward;
    double t = 0;  // the curve's parameter
};
// The points; the plane used (origin: the outline's middle). Empty, with why, when the curve is not closed.
std::vector<OutlinePoint> outlinePoints(const ON_Curve& outline, const OutlinePointSettings& s, ON_Plane* plane = nullptr,
                                        std::string* why = nullptr);

// ---------------------------------------------------------------- placing modes (place.along)

enum class PlaceMode { Auto, Fixed, Gradient, Specified, Between, Crossings, Anchors, Rectangle, Staggered, Range, Carats };
const std::vector<std::string>& placeModeNames();
std::optional<PlaceMode> placeModeNamed(const std::string& text);

// Where along a curve `length` long the pieces go (their middles) and their sizes: sizes from `sizeAt(u)` (u 0..1 along),
// `gap` apart; `count` 0: as many as fit. The pieces fill the length evenly (a closed curve all round).
struct Layout {
    std::vector<double> at, sizes;
};
Layout layoutBySize(double length, bool closed, const std::function<double(double)>& sizeAt, double gap, int count);
// Graded: `mid` at the middle (a closed curve's half-way round), `end` at the ends, smoothly.
std::function<double(double)> gradedSize(double mid, double end, bool closed);

struct PlaceRequest {
    PlaceMode mode = PlaceMode::Fixed;
    std::vector<const ON_Curve*> curves;
    const ON_Curve* second = nullptr;        // Between: the other rail
    const ON_Geometry* surface = nullptr;    // the pieces stand on it when given
    std::vector<ON_3dPoint> anchors;         // Anchors
    std::vector<double> at;                  // Specified: shares 0..1 along; Range: from, to (shares)
    double size = 1, sizeTo = 0, gap = 0.2;  // sizeTo: Gradient's ends (0: half the size), Specified's last
    int count = 0, rows = 0;
    ON_3dVector up = ON_3dVector::ZAxis;
    double tol = 0.001;
};
// The placements for every mode but Auto, Fixed-by-carats sizing and Crossings (those are core/ScaleTools.h's
// placeAlong with the size set). Empty with why when the inputs do not suit the mode.
std::vector<st::Placement> placeByMode(const PlaceRequest& r, std::string* why = nullptr);
// A gem's width (mm) for a weight in carats (its cut's proportions); 0 when it cannot be.
double gemWidthForCarats(const GemSpec& base, double carats);

// ---------------------------------------------------------------- prongs

enum class ProngType { Round, Claw, V, Flat, Double, Bead, Button };
const std::vector<std::string>& prongTypeNames();
std::optional<ProngType> prongTypeNamed(const std::string& text);
struct ProngSet {
    ProngType type = ProngType::Round;
    int count = 4;
    double diameter = 0.7;
    double height = 0;  // above the piece's top (0: half a diameter over it)
    double below = -1;  // below its bottom (-1: one diameter; Button: four, the arm back to the structure)
    double angle = 0;   // degrees the set is turned
};
// Prongs round a piece (count spread round its outline, a rectangle's at its corners) or at the given points (the piece
// they are nearest, or standing along `up` when there is no piece).
std::vector<std::unique_ptr<ON_Brep>> prongs(const std::vector<st::PieceShape>& pieces, const std::vector<ON_3dPoint>& points,
                                             const ProngSet& s, const ON_3dVector& up = ON_3dVector::ZAxis);

// ---------------------------------------------------------------- bezels

enum class BezelKind { Single, Double, Outer, Sweep };
const std::vector<std::string>& bezelKindNames();
std::optional<BezelKind> bezelKindNamed(const std::string& text);
struct BezelSet {
    BezelKind kind = BezelKind::Single;
    double wall = 0.5, lip = 0.2, height = 0;  // height: the wall's (0: the piece's own, or 3 walls along an outline)
    double gap = 0;                            // Double: between the walls (0: half a wall)
};
std::vector<std::unique_ptr<ON_Brep>> bezels(const std::vector<st::PieceShape>& pieces, const BezelSet& s);
// Sweep along an outline: a wall up from the curve's plane, its lip leaning in (or out with `outside`).
std::unique_ptr<ON_Brep> bezelAlong(const ON_Curve& outline, const BezelSet& s, bool outside, std::string* why = nullptr);

// ---------------------------------------------------------------- gallery and basket

enum class GalleryKind { Posts, Cross, Arches, Net };
const std::vector<std::string>& galleryKindNames();
std::optional<GalleryKind> galleryKindNamed(const std::string& text);
struct GallerySet {
    GalleryKind kind = GalleryKind::Arches;
    int count = 8;           // posts round
    double bar = 0.5;        // the posts' and rails' size
    double depth = 0;        // below the piece (0: 0.6 of its size across)
    double taper = 0.75;     // the bottom rail's size as a share of the top's
    // Net: a plate under the piece with openings
    std::string pattern = "Voronoi";  // Voronoi, Hex (scaletools' lattice)
    double cell = 2.5, frame = 0.6, thickness = 0.8;
    std::vector<const ON_Curve*> cells;  // given openings (a batch 47 tracery's cells) instead of the pattern
};
std::vector<std::unique_ptr<ON_Brep>> gallery(const std::vector<st::PieceShape>& pieces, const GallerySet& s, double tol,
                                              std::string* why = nullptr);

enum class BasketKind { Basket, Lantern };
const std::vector<std::string>& basketKindNames();
std::optional<BasketKind> basketKindNamed(const std::string& text);
struct BasketSet {
    BasketKind kind = BasketKind::Basket;
    int count = 4, rails = 2;
    double diameter = 0.7;
    double depth = 0;   // below the piece (0: 0.7 of its size across)
    double base = 0.45; // the foot's size as a share of the piece's
    double bulge = 0.3; // Lantern: how far the prongs bow out (share of the piece's half size)
    double angle = 0;
};
std::vector<std::unique_ptr<ON_Brep>> basket(const std::vector<st::PieceShape>& pieces, const BasketSet& s, double tol);

// ---------------------------------------------------------------- grooves and holes

enum class GrooveKind { Channel, Claw, BrightCut, Flow };
const std::vector<std::string>& grooveKindNames();
std::optional<GrooveKind> grooveKindNamed(const std::string& text);
struct GrooveSet {
    GrooveKind kind = GrooveKind::Channel;
    double width = 0;    // one curve only: the groove's width (two: the rails give it)
    double depth = 0;    // below the rails (0: 0.8 of the width)
    double above = 1;    // the cutter stands this far over them
    double bevel = 0;    // BrightCut: the bevel's width (0: a third of the groove's width)
    double pitch = 0;    // Claw: from one claw to the next (0: the width)
    ON_3dVector up = ON_3dVector::ZAxis;
    const ON_Geometry* surface = nullptr;  // up from it when given
    double tol = 0.001;
};
std::vector<std::unique_ptr<ON_Brep>> groove(const ON_Curve& a, const ON_Curve* b, const GrooveSet& s, std::string* why = nullptr);

enum class HoleKind { Seat, Straight, Taper };
const std::vector<std::string>& holeKindNames();
std::optional<HoleKind> holeKindNamed(const std::string& text);
struct HoleSet {
    HoleKind kind = HoleKind::Seat;
    double size = 0, sizeTo = 0;  // straight and tapered holes: across (graded from size to sizeTo over the list)
    double depth = 3, above = 1;
    st::CutSettings cut;          // seats
};
// Holes at pieces (seats: core/ScaleTools.h's cutterFor; straight and tapered: through their middles) or at points
// (along `normals`, or `up`).
std::vector<std::unique_ptr<ON_Brep>> holes(const std::vector<st::PieceShape>& pieces, const std::vector<ON_3dPoint>& points,
                                            const std::vector<ON_3dVector>& normals, const HoleSet& s, const ON_3dVector& up,
                                            std::string* why = nullptr);

// ---------------------------------------------------------------- rope, beads, chain

enum class RopeKind { Plain, Square, Trapezoid, Graded, Double };
const std::vector<std::string>& ropeKindNames();
std::optional<RopeKind> ropeKindNamed(const std::string& text);
struct RopeSet {
    RopeKind kind = RopeKind::Plain;
    double size = 1;     // across
    double sizeTo = 0;   // Graded: at the ends (0: half)
    int strands = 3;
    double lay = 0;      // one turn's length (0: 3.4 sizes)
    bool left = false;   // the twist's hand
    double tol = 0.001;
};
struct RopeResult {
    std::vector<std::unique_ptr<ON_Brep>> parts;
    int turns = 0;
    std::string why;
};
RopeResult rope(const ON_Curve& path, const RopeSet& s, const ON_3dVector* up = nullptr);

enum class BeadKind { Round, Graded, Faceted, GradedFaceted };
const std::vector<std::string>& beadKindNames();
std::optional<BeadKind> beadKindNamed(const std::string& text);
struct BeadSet {
    BeadKind kind = BeadKind::Round;
    double size = 1.5, sizeTo = 0, gap = 0.1;
    int count = 0;
    int facets = 12;     // round a faceted bead
    double wire = 0;     // a wire through them, this thick (0: none)
    double tol = 0.001;
};
struct BeadResult {
    std::vector<std::unique_ptr<ON_Brep>> beads;
    std::unique_ptr<ON_Brep> wire;
    std::vector<ON_3dPoint> centres;
    std::vector<double> sizes;
    std::string why;
};
BeadResult beadsAlong(const ON_Curve& path, const BeadSet& s, const ON_3dVector* up = nullptr);
// A faceted bead: `facets` round, four bands, its axis along `frame`'s x.
std::unique_ptr<ON_Brep> facetedBead(const ON_Plane& frame, double size, int facets);

// Card 66F added Rope (round rings, each through the next two, turning round the chain: the twisted look) and made Box
// a folded box link (each square link bent up into a U, every next one a quarter turn round).
enum class LinkKind { Cable, Oval, Box, Curb, Figaro, Rope };
const std::vector<std::string>& linkKindNames();
std::optional<LinkKind> linkKindNamed(const std::string& text);
struct ChainSet {
    LinkKind kind = LinkKind::Cable;
    double wire = 0.8;
    double length = 0;   // a link's inside length (0: by the kind: 3.5 wires round, 5 oval ...)
    double width = 0;    // inside width (0: by the kind)
    double total = 0;    // the chain's length (0: the curve's)
    int closed = -1;     // -1: as the curve is, 0 open, 1 closed
    double tol = 0.001;
    // Card 66F
    double start = 0;    // an open chain starts this far along the curve
    bool check = true;   // look for links that touch (ChainResult::clashes)
    bool fill = false;   // an open chain's links stretched a little (never squeezed) to end exactly at the end
    bool flatEnds = false;  // an open chain's first and last links lie flat (one dropped when it would stand)
    bool solids = true;  // false: only the centre lines and ends (fast, for fitting)
};
// Card 66F: two links whose wires come closer than a wire's thickness (less an allowance): a tight bend, or the chain
// running into itself.
struct ChainClash {
    int a = 0, b = 0;      // the links (in order along the chain)
    ON_3dPoint at;         // where
    double overlap = 0;    // by how much the wires go into each other
    double along = 0;      // how far along the curve
    double bend = 0;       // the curve's bend radius there (0: straight)
};
struct ChainResult {
    std::vector<std::unique_ptr<ON_Brep>> links;
    double pitch = 0, length = 0;
    bool closed = false;
    std::string why;
    // Card 66F.
    std::vector<std::vector<ON_3dPoint>> lines;  // each link's centre line (a closed polygon, its start not repeated)
    double wire = 0, width = 0;                  // the wire, and a link's outside width
    std::vector<ChainClash> clashes;             // when ChainSet::check
    // An open chain's ends: the end link's farthest point on its wire (a ring through the end link is centred there:
    // two rings link when each one's centre lies on the other's wire), the way out, and the end link's plane normal.
    ON_3dPoint hook[2];
    ON_3dVector out[2], across[2];
};
ChainResult chain(const ON_Curve& path, const ChainSet& s, const ON_3dVector* up = nullptr);
// Card 66F: a link kind's proportions. The default inside length and width for a wire, the outside width a wire gives
// (what a jeweller calls the chain's width), and the wire for an outside width.
void linkInside(LinkKind k, double wire, double& length, double& width);
double linkWidthForWire(LinkKind k, double wire);
double linkWireForWidth(LinkKind k, double width);
// Pairs of links (centre lines, from ChainResult::lines) whose wires come closer than `wire - allow`; links next to
// each other touch at most (their wires pass through each other's openings). `closed`: the last link is next to the
// first. `along`: each link's place along the curve (for the report; may be empty).
std::vector<ChainClash> chainClashes(const std::vector<std::vector<ON_3dPoint>>& lines, double wire, double allow, bool closed,
                                     const std::vector<double>& along = {});
// The tightest radius a chain of these settings lies round (in the plane of the curve) without its links touching,
// found by trying arcs; 0 when even a straight chain clashes.
double chainMinBend(const ChainSet& s);
// A catenary through a and b, `length` long (at least the span; it sags along `down`): a hanging chain's curve.
std::unique_ptr<ON_Curve> catenary(const ON_3dPoint& a, const ON_3dPoint& b, double length, const ON_3dVector& down = -ON_3dVector::ZAxis);

// ---------------------------------------------------------------- flow onto

enum class FlowTarget { Ring, Bangle, Mobius, Curve, Surface };
const std::vector<std::string>& flowTargetNames();
std::optional<FlowTarget> flowTargetNamed(const std::string& text);
struct FlowSet {
    FlowTarget target = FlowTarget::Ring;
    double diameter = 0;  // Ring, Bangle, Moebius without a target curve: inside (0: the design's length round once)
    int repeat = 1;       // copies of the design along (0: as many as fit at its own length)
    int layers = 1;       // copies across
    double layerGap = 0;
    double grade = 1;     // across and out at the ends (the back of a ring) as a share of the middle
    double halfTurns = 1; // Moebius
    double tol = 0.001;
};
struct FlowResult {
    std::vector<std::unique_ptr<ON_Geometry>> geometry;
    int copies = 0;
    double stretch = 1;   // along: target length / design length
    std::string why;
};
// The design (curves, surfaces, solids, meshes) lies along x in the xy plane, across y, out along z. Carried onto the
// target: a curve's band (Ring, Bangle and Moebius make their own circle or oval when `target` is null), or a surface
// (its sheet: lengths along its parameter lines, out along its normal).
FlowResult flowOnto(const std::vector<const ON_Geometry*>& design, const ON_Geometry* target, const FlowSet& s);

}  // namespace dn::jewelnodes

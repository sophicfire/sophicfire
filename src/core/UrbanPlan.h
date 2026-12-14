// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45B (docs/commands/procedural_architecture.md, 45B): streets, blocks and lots in a plane, and building footprints
// on lots by rule. Our own code from publicly described methods: blocks are the parts of a site no road strip covers
// (each road a centre line with a width); lots come from recursive straight splits of a block's oriented bounding box,
// from double-loaded rows along its long axis, or from a band of a set depth along every street edge with the corners
// as corner lots (the idea of parcel subdivision papers such as Vanegas et al. 2012, written here our own way); footprints
// are set back from the lot's front, side and rear edges and shaped by a rule (slab, point tower, perimeter block, L,
// or the whole buildable area) to a site coverage and a floor area ratio.
//
// Everything is 2D (x, y in the model's units, metres expected for the defaults). The work horse is a planar
// arrangement of segments: every segment split where it meets another, the faces traced, then faces labelled by a
// predicate (inside the site and outside every road, inside the lot and outside its setbacks ...) and dissolved by label.
// Offsets with different distances per edge are made the same way (the offset lines and arcs are candidate edges; a
// face is kept when its inside point is far enough from each edge), so no case of a classic offset algorithm can break it.
// No Qt; no openNURBS geometry beyond ON_2dPoint.

#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::urban {

using Pt = ON_2dPoint;
using Ring = std::vector<Pt>;  // a closed loop, the first point not repeated

struct Region {
    Ring outer;               // counterclockwise
    std::vector<Ring> holes;  // clockwise
    double area() const;      // outer less the holes
    bool contains(const Pt& p) const;
};

// ---- small geometry
double signedArea(const Ring& r);
bool inRing(const Ring& r, const Pt& p);
double distToSegment(const Pt& p, const Pt& a, const Pt& b, double* t = nullptr);
double distToRing(const Ring& r, const Pt& p);
Pt centroid(const Ring& r);
// Collinear and repeated points left out (within `tol`).
Ring simplify(const Ring& r, double tol);

// The smallest-area rectangle round the points: centre, the long axis `u` (unit) and half lengths (hu >= hv).
struct Obb {
    Pt c;
    ON_2dVector u{1, 0};
    double hu = 0, hv = 0;
};
Obb orientedBox(const std::vector<Pt>& pts);

// ---- the planar arrangement
struct Seg {
    Pt a, b;
};

class Arrangement {
public:
    // `eps`: points closer than it are one point; an end within it of another segment splits that segment.
    Arrangement(const std::vector<Seg>& segs, double eps);

    int faceCount() const { return int(m_faces.size()); }
    double faceArea(int f) const { return m_faces[size_t(f)].area; }
    const Pt& faceInside(int f) const { return m_faces[size_t(f)].inside; }

    // Half-edges (h ^ 1 is h's twin): where each starts and ends, the face on its left (-1: outside every face).
    int halfEdgeCount() const { return int(m_to.size()); }
    const Pt& from(int h) const { return m_v[size_t(m_to[size_t(h ^ 1)])]; }
    const Pt& to(int h) const { return m_v[size_t(m_to[size_t(h)])]; }
    int faceOf(int h) const { return m_faceOf[size_t(h)]; }

    // The regions of each label (faces labelled -1 are left out): result[label] is that label's regions.
    std::vector<std::vector<Region>> dissolve(const std::vector<int>& label, int labels) const;
    // For each pair of labels whose faces touch, the length they share (adj[a] lists (b, length)).
    std::vector<std::vector<std::pair<int, double>>> adjacency(const std::vector<int>& label, int labels) const;

private:
    struct Face {
        std::vector<int> cycles;  // its outline cycle, then its holes'
        double area = 0;
        Pt inside;
    };
    std::vector<Pt> m_v;
    std::vector<int> m_to, m_next, m_faceOf;
    std::vector<std::vector<int>> m_cycles;  // half-edges of each cycle
    std::vector<Face> m_faces;
    std::vector<Ring> cycleRings(const std::vector<int>& halfEdges) const;
};

// The parts of the arrangement of `segs` whose faces' inside points pass `keep`.
std::vector<Region> regionWhere(const std::vector<Seg>& segs, double eps, const std::function<bool(const Pt&)>& keep);
// The region's edges as segments (outer, then the holes).
void addSegments(const Region& r, std::vector<Seg>& segs);
void addSegments(const Ring& r, std::vector<Seg>& segs);

// The points of `r` at least `dist[e]` from each of its edges e (edges numbered round the outer ring, then each hole's);
// a distance of 0 leaves that edge where it is.
std::vector<Region> setbackRegion(const Region& r, const std::vector<double>& dist, double eps);
// The same through card 45A's straight skeleton (mitred corners; `arcs` gets its arcs up to the largest distance);
// `ok` false when the skeleton could not take the region (then nothing is returned).
std::vector<Region> skeletonSetback(const Region& r, const std::vector<double>& dist, std::vector<Seg>* arcs, bool& ok);
std::vector<Region> inset(const Region& r, double d, double eps);
// The points within `d` of the region (corners rounded).
std::vector<Region> outset(const Region& r, double d, double eps);
// The region cut by the infinite line through p along dir.
std::vector<Region> splitByLine(const Region& r, const Pt& p, const ON_2dVector& dir, double eps);

// A tolerance for a drawing of this size (about a millionth of it, at least 1e-6).
double epsFor(const std::vector<Pt>& pts);

// ---- roads and blocks
struct Road {
    std::vector<Pt> pts;  // the centre line
    bool closed = false;
    double width = 20;    // the whole reserve: carriageway and pavements
    // Its ends: round (a dead end, or a joint with a road as wide or wider) or straight (a wider road ending on a narrower
    // one); blocksFromRoads sets them. A straight end is also how far the road reaches: nothing past it is road.
    bool roundStart = true, roundEnd = true;
};

struct Block {
    Region shape;
    std::vector<unsigned char> front;  // per edge of the outer ring (edge i: point i to i + 1): it faces a road
    int id = 0;
};

struct BlocksResult {
    std::vector<Block> blocks;
    std::vector<Road> roads;  // as used: ends snapped onto other roads, ends at the site's edge carried out past it
    std::vector<std::string> notes;
};
// The blocks between the roads, inside `site` when it has points (else only what the roads enclose). Blocks smaller
// than `minArea` (traffic islands) are left out.
BlocksResult blocksFromRoads(std::vector<Road> roads, const Ring& site, double minArea = 40);

struct RoadSurfaces {
    std::vector<Region> carriageway;
    std::vector<Region> pavements;  // one per block: the kerb line with the block as its hole
    std::vector<Ring> kerbs;        // the kerb line round each block
};
// Pavements `pavement` wide round every block, kerb corners rounded to `kerbRadius`, the rest of the road reserve
// (inside the site, when given) the carriageway. `roundBlocks` (46E, OSM roads with no pavement): the block's own corners
// are rounded too; otherwise the kerb never cuts into the block (with no pavement its corners stay sharp).
RoadSurfaces roadSurfaces(const BlocksResult& b, const Ring& site, double pavement, double kerbRadius, bool roundBlocks = false);

// ---- lots
enum class LotMethod { Split, Rows, Perimeter };
// "split" / "obb" / 0, "rows" / "strip" / 1, "perimeter" / "street" / 2.
bool readLotMethod(const std::string& text, LotMethod& m);
const char* lotMethodName(LotMethod m);

struct LotParams {
    LotMethod method = LotMethod::Perimeter;
    double frontage = 24;     // the width aimed for along the street
    double minFrontage = 14;  // narrower lots are merged into a neighbour
    double depth = 32;        // rows and perimeter: how deep the lots go from the street
    double targetArea = 900;  // split: lots are split until about this size
    long long seed = 1;       // split: how far off the middle each cut falls (0: in the middle)
    double cornerAngle = 35;  // degrees: a turn of the street edge sharper than this is a corner
};

struct Lot {
    Region shape;
    std::vector<unsigned char> front;  // per edge of the outer ring
    int block = 0;
    double area = 0, frontage = 0;
    ON_2dVector facing{0, -1};  // outward normal of its longest street edge
    bool corner = false;        // its street edges turn a corner
    bool interior = false;      // no street edge (the inside of a deep block, kept open)
};

std::vector<Lot> subdivideBlock(const Block& block, const LotParams& p, std::vector<std::string>* notes = nullptr);
// The street edges of a lot from the block's: edge i is on a street edge of the block.
std::vector<unsigned char> frontEdges(const Ring& lot, const std::vector<Seg>& streetEdges, double eps);
// Fills area, frontage, facing and corner from the shape and front.
void describeLot(Lot& lot, double cornerAngle);

// ---- footprints
struct FootprintParams {
    double front = 3, side = 0, rear = 8;  // setbacks (no side setback: buildings meet as a street wall)
    double coverage = 0.5;                 // at most this share of the lot built over
    double far = 2.5;                      // floor area ratio aimed for
    int minStoreys = 2, maxStoreys = 18;
    double storeyHeight = 3.2;
    std::string type = "auto";             // auto, slab, point, perimeter, l, full
    double depth = 14;                     // building depth of slabs, wings and perimeter blocks
    double tower = 26;                     // a point tower's side
    double maxLength = 72;                 // longest slab
};

struct Footprint {
    Region shape;
    Region buildable;
    std::string type;  // slab, point, perimeter, l, full
    int storeys = 0;
    double height = 0, area = 0, gfa = 0;
};
// The footprint on one lot (front: its street edges; empty: the longest edge). False with `why` when nothing fits.
bool footprintForLot(const Region& lot, std::vector<unsigned char> front, bool corner, const FootprintParams& p, Footprint& out,
                     std::string& why);

}  // namespace dn::urban

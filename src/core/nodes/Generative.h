// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72H (docs/commands/batch72_node_ecosystem.md, 72H 生成式小工具): generative tools, without Qt.
//
//   Part 1  discrete aggregation: parts with connectors (planes, z out of the part) joined one at a time, by chance, by a
//           list of rules taken in turn (a graph grammar), or towards attractors (field-guided); parts never pass into
//           each other and may be kept inside a boundary. Complements tile.wfc (WFC fills cells; this joins parts).
//   Part 2  phyllotaxis (points round the golden angle on a disc, a sphere, a cylinder or any surface, by equal area),
//           iterated function systems (chaos game: fern, Sierpinski, tree, custom maps; rewriting: dragon, Levy C, Koch,
//           Sierpinski arrowhead) and strange-attractor trails (Lorenz, Rossler, Aizawa, Thomas, Halvorsen, Chen, Dadras).
//   Part 3  agents: a flock (separation, alignment, cohesion) in space or on a mesh; crawlers on a mesh leaving and
//           following a trail (stigmergy), running downhill or wandering; force-directed bundling of lines.
//   Part 4  a volume lattice following a solid's surface: the skin laid out in quads, cell layers marched inwards along
//           the distance field, thicker (Grade) the deeper, struts graded by depth or attractors.
//
// Our own code from the textbook methods named at each function (Reynolds 1987 for flocks, Jones 2010 for the
// trail-following agents, Holten & van Wijk 2009 for edge bundling, Barnsley 1988 for IFS, Vogel 1979 for phyllotaxis).
// Only the ideas in the public component lists of Wasp, Assembler, Culebra, PhylloMachine, Chimpanzee, IntraLattice and
// Axolotl were looked at, never their code or definitions.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/PolyMesh.h"
#include "opennurbs.h"

namespace dn {
class TriangleTree;
}

namespace dn::nodes::gen {

// ---------------------------------------------------------------- part 1: aggregation

// A part as given: its mesh where it was drawn and its connectors (origin where it joins, z out of the part, x the way
// a joined part's x lines up).
struct AggPart {
    std::string name;
    ON_Mesh mesh;
    std::vector<ON_Plane> connectors;
};
// Connectors at the middle of each side of the part's bounding box (z out), for a part given without any.
std::vector<ON_Plane> boxConnectors(const ON_BoundingBox& box);

// "A0>B1": connector 0 of part A takes connector 1 of part B. A name may be '*' or empty (any part), a connector '*' or
// left off (any). Rules are written one a line or separated by ';' or ','. Random and Field take a rule both ways.
struct AggRule {
    std::string a, b;  // empty: any part
    int ca = -1, cb = -1;  // -1: any connector
};
std::vector<AggRule> parseAggRules(const std::string& text, std::string& why);

enum class AggMode { Random, Grammar, Field };
struct AggOptions {
    int count = 50;          // parts to place (the first, at Start, included)
    AggMode mode = AggMode::Random;
    unsigned seed = 1;
    int turns = 4;           // ways a part may turn about the connector's axis (1, 2, 4 ...)
    bool collide = true;     // parts may not pass into one another
    int start = 0;           // the first part
    ON_Plane startPlane = ON_Plane::World_xy;
    std::vector<ON_3dPoint> attractors;  // Field: grow towards these (none: keep compact round the start)
    double randomness = 0.1;  // Field: noise on the score, as a share of a part's size
    const TriangleTree* boundary = nullptr;  // a closed mesh the parts must stay inside
    std::function<bool()> stop;
};
struct AggPlaced {
    int part = 0;
    ON_Xform xform = ON_Xform::IdentityTransformation;  // from where the part was drawn
    int parent = -1;  // the placed part it joined (-1: the first)
};
struct AggResult {
    std::vector<AggPlaced> placed;
    std::vector<std::pair<int, int>> links;  // placed parts joined (by a rule, or connectors that met)
    std::vector<ON_Plane> open;              // connectors still free, in the world
    int tried = 0, clashes = 0, outside = 0;
    std::string why;  // empty when it worked (fewer parts than asked is not an error: see placed.size())
};
AggResult aggregate(const std::vector<AggPart>& parts, const std::vector<AggRule>& rules, const AggOptions& o);

// ---------------------------------------------------------------- part 2: phyllotaxis, IFS, attractors

enum class PhylloShape { Disc, Sphere, Cylinder, Cone };
struct PhylloOptions {
    int count = 300;
    double angle = 137.50776405;  // degrees between one point and the next
    double spacing = 1;           // disc: point k at spacing * sqrt(k) from the centre
    PhylloShape shape = PhylloShape::Disc;
    double radius = 10, height = 10;  // sphere, cylinder, cone
};
struct PhylloPoint {
    ON_3dPoint p;
    ON_3dVector normal;
    double size = 0;  // about half the distance to its neighbours
};
// In the shape's own frame (z up, centred on the origin; disc in XY).
std::vector<PhylloPoint> phyllotaxis(const PhylloOptions& o);
// On a surface: point k where the area from the surface's start (in v) is k/(n) of the whole, round u by the angle
// (whole turns on a surface closed in u, else the fraction of u).
std::vector<PhylloPoint> phyllotaxisOnSurface(const ON_Surface& s, int count, double angleDeg);
// The two families of spirals (parastichies) a phyllotaxis shows: the Fibonacci steps whose neighbours lie closest, each
// family's lines joining k, k + F, k + 2F ...
std::vector<ON_Polyline> parastichies(const std::vector<PhylloPoint>& pts, int* first = nullptr, int* second = nullptr);

enum class IfsPreset { Fern, Sierpinski, Carpet, Tree, Maple, Custom, Dragon, Levy, Koch, Arrowhead };
bool ifsIsCurve(IfsPreset p);
// One affine map of the plane: x' = a x + b y + e, y' = c x + d y + f, chosen with weight p.
struct AffineMap {
    double a, b, c, d, e, f, p;
};
std::vector<AffineMap> ifsMaps(IfsPreset p);
// "a b c d e f p; ..." (p may be left off: by area).
std::vector<AffineMap> parseMaps(const std::string& text, std::string& why);
// The chaos game: `count` points (the first ones dropped), in the maps' own plane.
std::vector<ON_2dPoint> chaosGame(const std::vector<AffineMap>& maps, int count, unsigned seed);
// A rewriting curve after `iterations`, in its own plane (start at 0,0, first step along x).
std::vector<ON_2dPoint> ifsCurve(IfsPreset p, int iterations);

enum class AttractorType { Lorenz, Rossler, Aizawa, Thomas, Halvorsen, Chen, Dadras };
// The trails from `trails` starts near `start` (jittered by seed), `steps` steps of dt (0: the type's own) after
// dropping `skip` steps, by Runge-Kutta 4, in the system's own coordinates.
std::vector<ON_Polyline> attractorTrails(AttractorType t, int trails, int steps, double dt, int skip, const ON_3dPoint& start, unsigned seed);
double attractorStep(AttractorType t);  // the dt that draws it well
ON_3dPoint attractorStart(AttractorType t);

// ---------------------------------------------------------------- part 3: agents

// A surface for agents to live on: nearest point and normal (built over a mesh).
struct AgentSurface {
    std::shared_ptr<const TriangleTree> tree;
    double size = 1;  // the mesh's bounding box diagonal
    ON_3dPoint nearest(const ON_3dPoint& p, ON_3dVector* normal = nullptr) const;
    bool valid() const { return bool(tree); }
};
AgentSurface agentSurface(const ON_Mesh& m);

struct FlockOptions {
    int count = 60, steps = 200;
    double separation = 1.5, alignment = 1, cohesion = 1;
    double radius = 2;       // how far an agent sees its neighbours
    double speed = 0.3;      // the step length
    double size = 10;        // the start box (and the space they keep to with no bounds or surface)
    ON_3dPoint centre = ON_3dPoint::Origin;
    std::vector<ON_3dPoint> attractors;
    double attraction = 0.5;
    unsigned seed = 1;
    const AgentSurface* surface = nullptr;  // on a mesh: moved along it
    const TriangleTree* bounds = nullptr;   // a closed mesh they keep inside
    std::function<bool()> stop;
};
// Reynolds' boids: each step every agent turns towards its neighbours' heading (alignment), their centre (cohesion) and
// away from the close ones (separation), then moves `speed`. Trails are where each went.
std::vector<ON_Polyline> flock(const FlockOptions& o, std::vector<ON_3dVector>* headings = nullptr);

enum class CrawlFollow { Trail, Slope, Wander };
struct CrawlOptions {
    int count = 100, steps = 300;
    double stepLength = 0.2;
    double sensorAngle = 35, sensorDistance = 0.8, turnAngle = 25;  // degrees, model units
    double deposit = 1, decay = 0.05;  // trail laid a step; share that fades a step
    double wander = 10;  // degrees of random turn a step
    CrawlFollow follow = CrawlFollow::Trail;
    ON_3dVector down = ON_3dVector(0, 0, -1);  // Slope
    std::vector<ON_3dPoint> starts;  // none: random over the mesh by area
    unsigned seed = 1;
    std::function<bool()> stop;
};
struct CrawlResult {
    std::vector<ON_Polyline> trails;
    std::vector<double> density;  // per mesh point: trail left near it (0..1)
};
// Agents crawling over a mesh: each step an agent looks ahead left, ahead and right (sensorAngle, sensorDistance), turns
// towards the most trail (Trail: Jones' physarum rule), downhill (Slope) or at random (Wander), moves a step along the
// surface and lays trail; the trail fades by `decay` a step and spreads a little.
CrawlResult crawl(const PolyMesh& mesh, const CrawlOptions& o);

struct BundleOptions {
    int cycles = 5, iterations = 50;  // per cycle (halved each cycle); points a line doubled each cycle
    double stiffness = 0.1;           // the springs along a line
    double step = 0.04;               // first cycle's move, as a share of the lines' mean length (halved each cycle)
    double compatibility = 0.6;       // lines less alike than this do not pull each other
    int smooth = 2;                   // rounds of smoothing at the end
    std::function<bool()> stop;
};
// Force-directed edge bundling (Holten and van Wijk 2009): lines alike in angle, length and place pull each other's points
// together, springs keep each line in one piece; ends stay put.
std::vector<ON_Polyline> bundle(const std::vector<ON_Polyline>& lines, const BundleOptions& o);

// ---------------------------------------------------------------- part 4: a lattice following a solid's surface

enum class LatticeCell { Vertical, Crossed, Pyramid, Octet };
struct VolumeLatticeOptions {
    double cell = 1;      // the cells' size at the skin
    int layers = 4;       // cell layers at most (fewer where the solid is thin)
    double grade = 1.0;   // each layer deeper this many times as thick as the one above
    LatticeCell pattern = LatticeCell::Crossed;
    bool remesh = true;   // lay the skin out again as quads of about `cell` (else its own faces)
    std::function<bool(double)> progress;
};
struct VolumeLatticeResult {
    PolyMesh skin;                       // the skin the cells follow
    std::vector<ON_Line> struts;
    std::vector<double> strutDepth;      // per strut: how deep its middle is, 0 at the skin .. 1 at the deepest layer
    std::vector<ON_3dPoint> nodes;
    std::vector<double> nodeDepth;
    int layers = 0;                      // layers made
    int dropped = 0;                     // nodes left out where the solid was too thin
    std::string why;
};
VolumeLatticeResult volumeLattice(const ON_Mesh& solid, const VolumeLatticeOptions& o);

// Tubes along the struts, radius per strut, balls of the larger radius at the nodes (rNode per node, 0: none).
ON_Mesh strutTubes(const std::vector<ON_Line>& struts, const std::vector<double>& radius, const std::vector<ON_3dPoint>& nodes,
                   const std::vector<double>& nodeRadius, int sides = 6);

}  // namespace dn::nodes::gen

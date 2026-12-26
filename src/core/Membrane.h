// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Membrane (docs/commands/membrane.md): an elastic cloth held at anchors. It starts from a coarse net of four-sided faces
// (the cage), drawn at the cloth's own size; every face is divided evenly, the anchors are put where they are wanted and
// the cloth between them finds its balance. Its parts pull like stretched threads and never push, so it hangs in smooth
// hollow curves between the anchors; holes and cuts are new free edges. No cables: how tight an edge is, is a number.

#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/GenRecord.h"
#include "core/SubDNet.h"
#include "opennurbs.h"

namespace dn {

struct MembraneAnchor {
    int face = 0;  // where on the cage: a face and the place across it (0..1 each way)
    double u = 0, v = 0;
    ON_3dPoint at;  // where it is held
};

// A stretch of the cage's open edge held on a curve (an edge of something else), leaving it along `across`.
struct MembraneSeam {
    std::vector<int> chain;  // cage points
    bool closed = false;
    std::vector<ON_3dPoint> curve;    // evenly along it, from chain.front() to chain.back() (closed: once round)
    std::vector<ON_3dVector> across;  // unit: the way the neighbour's surface runs on; empty: only held
    double width = 0;                 // how far in the cloth bends over from that way to its own
    int object = -1, part = -1;       // whose edge: which of the objects it is joined to, and the edge's index there
};

struct MembraneSettings {
    int density = 8;         // each cage face divided this many ways: 1, 2, 4, 8, 16, 32
    double elasticity = 40;  // 0..100: how much smaller than drawn the cloth would be if let go
    double tightness = 0;    // 0..100: the free edges' own pull (more: straighter edges)
    double neck = 20;        // 0..100: no part narrower than this percentage of its drawn size
};

struct MembraneModel {
    std::vector<ON_3dPoint> points;         // the cage, as drawn
    std::vector<std::array<int, 4>> faces;  // a triangle repeats its last point
    bool smooth = false;                    // from a SubD: divided as a SubD is
    std::set<int> tips;                     // from a SubD, until anchorCorners has used them: the points it keeps sharp
    std::vector<MembraneAnchor> anchors;
    std::map<std::pair<int, int>, std::pair<ON_3dVector, ON_3dVector>> fixedEdges;  // held along: how far each end was moved
    std::map<int, double> holes;            // face -> size, 0..100 (100: the whole face)
    bool joinHoles = true;                  // holes in faces side by side are one opening
    std::set<std::pair<int, int>> cuts;     // edges cut open
    std::vector<MembraneSeam> seams;
    MembraneSettings s;
    // A membrane that was edited by hand and given to Membrane again (the user, 2026-12-26): the cloth starts as the net
    // was left, not as a first guess stretched between the anchors, and its own size is that shape's, so that with
    // Elasticity 0 nothing pulls and it stays as it was put. `shape`: the points the cage does not have (the net's
    // points between the cage's), for the cage's first division, its second ...: where that division puts a point (the
    // ones before it placed as the net has them), and where the net has it. Divided further than its net (the cloth
    // finer than the faces), a SubD's goes on as a SubD does: the cloth is its smooth surface (MembraneShape::lift).
    bool keepShape = false;
    std::vector<std::vector<std::pair<ON_3dPoint, ON_3dPoint>>> shape;

    bool empty() const { return faces.empty(); }
    static std::pair<int, int> key(int a, int b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); }
};

// The cage of a SubD, a mesh (each with no more than a few thousand faces) or an untrimmed surface (`cells` each way).
// Empty with `why` for anything else. Nothing is anchored.
// `most`: the faces it may have (a membrane's own net, edited and taken again, may have more: its cloth is no finer for it).
MembraneModel membraneOf(const ON_Geometry& g, int cells, std::string* why = nullptr, size_t most = 4000);
// A cage read from a membrane's own net (membraneOf: nothing anchored yet), where that net is a coarser cage with every
// face divided in two each way: that coarser cage, and true. The points that stay are the net's own; `tips` are kept
// where they stay. False, and nothing changed, where the net is not such a division all over (a face taken out of a
// cell, a bridge one face wide, a three-sided face). Where two cages fit (a tube: one, and the same turned by a face),
// the one that keeps the most tips.
bool membraneCoarser(MembraneModel& m);
// What holds it to begin with, for each part of the cage: a sheet's corners (points of one face only); another shape's
// corners, where its sharp edges and rims turn, as anchors, and those that run round gently (a tube's rims) held along.
// Each rim is judged on its own; a SubD's points kept sharp are its corners.
void anchorCorners(MembraneModel& m);
// The rims and rings held all along held at their points instead, and back (held all along again where anchorCorners would);
// anchors that were moved keep their places. False when there are none.
bool holdRings(MembraneModel& m, bool along);
std::set<std::pair<int, int>> membraneRings(const MembraneModel& m);  // the edges of those rims and rings
// The place on the cage nearest a point: an anchor held at `at` (face -1: there is no cage).
MembraneAnchor membranePlace(const MembraneModel& m, const ON_3dPoint& near, const ON_3dPoint& at);

// The divided cloth. vertex(face, i, j) gives a place's point; a piece taken out has no face.
struct MembraneShape {
    std::vector<ON_3dPoint> rest, x;         // as drawn, and in balance
    std::vector<std::array<int, 4>> faces;   // a triangle repeats its last point
    std::vector<int> cageFace;               // of each face
    std::vector<std::array<std::array<double, 2>, 4>> uv;  // of each face's corners in its cage face
    std::vector<char> held;                  // of each point
    std::vector<int> anchorPoint;            // of each anchor (-1: its place was taken out)
    std::vector<std::pair<int, int>> rim;    // the open edges
    std::vector<std::pair<int, int>> rimCage;  // of each: the cage edge it lies on ((-1, -1): a hole's)
    std::vector<int> rimFace;                  // of each: the cage face it is of
    std::vector<std::vector<std::vector<int>>> seamColumns;  // per seam, in order along it: the points from the rim in
    int steps = 0;
    bool coarser = false;  // than the cloth (membraneResult)
    // Of an edited membrane taken again (MembraneModel::keepShape) that is a SubD: the cloth is the smooth surface, the
    // net that was given runs outside it. `lift`: of each point of that net, how far the net's point is from the
    // cloth's own place there (the result's net is the cloth's points moved by it: with nothing changed, the net as it
    // was given); `liftCells`: how finely divided the grid is that it is for. `given`: this shape's points get it, and
    // none is moved out for the smooth surface to pass through (membraneNet).
    std::vector<ON_3dVector> lift;
    int liftCells = 0;
    bool given = false;
    bool empty() const { return faces.empty(); }
};

// Balances it. `from`: an earlier shape of the same cage and density to go on from (a quick answer while dragging:
// `quick`), else from coarse to fine.
MembraneShape relaxMembrane(const MembraneModel& m, const MembraneShape* from = nullptr, bool quick = false);

// The same cloth with fewer faces, for a SubD that is light to edit: each cage face divided `density` ways (more where an
// anchor is held at a place of its own), its net the cloth's points there. `s`: relaxMembrane(m)'s.
MembraneShape membraneResult(const MembraneModel& m, const MembraneShape& s, int density);

// The result: the points as a SubD's control net (anchors on the surface, pointed at the rim) or a mesh, `thickness` thick
// (0: a sheet).
ON_Mesh membraneMesh(const MembraneShape& s, double thickness = 0);
SubDNet membraneNet(const MembraneShape& s, std::vector<int>* to = nullptr);  // `to`: shape point -> net point
std::unique_ptr<ON_SubD> membraneSubD(const MembraneShape& s, double thickness, std::string* why = nullptr);
// How far each point of a sheet goes, for a thickness of two, to either side: its normal, and where the sheet turns
// sharply round a point (a tip) the direction that faces all the faces there, up to twice as long.
std::vector<ON_3dVector> thicknessNormals(const std::vector<ON_3dPoint>& x, const std::vector<std::array<int, 4>>& faces);
// The coarse net's lines on the cloth (pairs of shape points), and those lines kept with the result, so they are drawn on
// it as they were while it was shaped (cachedSubDRim): pairs of the result's points, the record's last list.
std::vector<std::pair<int, int>> membraneLines(const MembraneShape& s);
void keepMembraneLines(GenRecord& r, const ON_Geometry& g, const MembraneShape& s, double thickness);

// ---- changing the cage

// The open chain through the cage's open edge a-b, between corners (or once round).
EdgeChain membraneEdgeChain(const MembraneModel& m, int a, int b);
// The line of edges through one inside the cage, straight across at each crossing of four (or once round).
EdgeChain membraneInnerChain(const MembraneModel& m, int a, int b);
// A hole's faces and rim made part of the cage, so the rim can be bridged; gives the rim.
EdgeChain bakeHole(MembraneModel& m, int face, std::map<int, int>* to = nullptr);  // `to`: where the other faces went (-1: gone)
// The faces of the opening a face's hole is part of (with joinHoles: those side by side); empty with no hole there.
std::set<int> membraneHole(const MembraneModel& m, int face);
// The cuts made part of the cage: their two sides become open edges of their own, which can be bridged, held or attached
// (a cut of one section inside the cloth stays a mark: its sides share both ends). False when there is nothing to do.
bool bakeCuts(MembraneModel& m);
// Another membrane added (its points after these); gives the offset of its points.
int appendMembrane(MembraneModel& m, const MembraneModel& other);
// Faces from one open chain to another, `rows` deep, in one cloth. Joined the way round the two meet best (bridgeOrder),
// or with `otherWay` the other; where that way would twist one cloth so that it has no two sides, the way that does not
// is taken instead (`usedOther`: the way it was joined).
bool bridgeMembrane(MembraneModel& m, const EdgeChain& a, const EdgeChain& b, int rows, std::string* why = nullptr, bool otherWay = false,
                    bool* usedOther = nullptr);

// ---- joined to something else

// The edge `part` of a polysurface (edge index), a SubD (edge id) or a mesh (topology edge index), on to the next corner
// either way for the last two: its curve and the way its surface runs on past it. False when it is not an open edge.
bool seamOfEdge(const ON_Geometry& g, int part, MembraneSeam& out, std::string* why = nullptr);
// The open chain held on that curve, whichever way round fits best; anchors and held edges on the chain go.
bool attachMembrane(MembraneModel& m, const EdgeChain& c, MembraneSeam seam, std::string* why = nullptr);
// The membrane and the objects its seams are on (`others`, by MembraneSeam::object) as one SubD, mesh or polysurface;
// null with `why` when they do not join.
std::unique_ptr<ON_Geometry> joinMembrane(const MembraneModel& m, const MembraneShape& s, const std::vector<std::shared_ptr<const ON_Geometry>>& others,
                                          bool mesh, double tol, std::string* why = nullptr);

// ---- kept on the result for editing again
GenRecord membraneRecord(const MembraneModel& m);
MembraneModel membraneOfRecord(const GenRecord& r);  // where the object is now

}  // namespace dn

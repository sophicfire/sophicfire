// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Picking objects on screen. The caller supplies the view's projection, so this works for any
// viewport and can be tested without one. Distances and rectangles are in screen pixels.

#include <functional>
#include <optional>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

using Projector = std::function<ON_2dPoint(const ON_3dPoint&)>;  // world point -> screen pixel

// The polyline used to draw and pick an object (a line: its two ends; circles and arcs: a segment
// every 3 degrees or less; other curves: 65 samples).
std::vector<ON_3dPoint> displayPoints(const ON_Geometry& g);

// The curves that draw an object as a wireframe: a curve is itself; a surface or polysurface (Brep)
// is its edges plus its structure lines (isocurves at the interior knots of each curved face; on a trimmed face only
// their parts inside its trims, card CUTWIRE).
std::vector<std::unique_ptr<ON_Curve>> wireCurves(const ON_Geometry& g);
// The same as model-space polylines (displayPoints of each wire curve).
std::vector<std::vector<ON_3dPoint>> wireframe(const ON_Geometry& g);
// 2026-12-15: while one is held (on this thread), wireframe() keeps what it works out for each geometry and gives it
// again: for a run of picks over a document that does not change meanwhile (Markup's save picks once per object it
// found, each pick working out the wireframes of everything near: a 7770-solid bridge, the same ones dozens of times).
struct WireframeMemo {
    WireframeMemo();
    ~WireframeMemo();
    WireframeMemo(const WireframeMemo&) = delete;
    WireframeMemo& operator=(const WireframeMemo&) = delete;
};
// The box round a text's, leader's or dimension's words (closed: five points), at the size the document draws them;
// empty for anything else. Clicking anywhere in it picks the object.
std::vector<ON_3dPoint> textBoxOf(const Document& doc, const ON_Geometry& g);

// The polyline to draw an object in a particular view: curves are subdivided until the polyline is
// within `tolerance` pixels of the true curve on screen, so they stay smooth at any zoom.
std::vector<ON_3dPoint> screenPoints(const ON_Geometry& g, const Projector& project, double tolerance = 0.25);

// One wire curve (a polycurve's segments come one by one) with its starting samples, worked out once.
struct WireSamples {
    std::shared_ptr<const ON_Curve> curve;
    std::vector<double> ts;         // starting parameters (empty when exact)
    std::vector<ON_3dPoint> pts;    // the points there
    std::vector<ON_3dPoint> mids;   // the points halfway between
    bool exact = false;             // a line or polyline: pts is the curve
};
// Card MEM1: about how much memory an object's wire samples take (core/CacheRegistry.h).
size_t wireBytes(const std::shared_ptr<const std::vector<WireSamples>>& ws);
// An object's wire curves with their samples, made once and kept while the geometry exists (drawing
// every frame then only projects them, evaluating the curve just where a view needs more points).
std::shared_ptr<const std::vector<WireSamples>> cachedWire(const std::shared_ptr<const ON_Geometry>& g);
// What Shaded views draw as lines: for a mesh only its open edges (its outline), otherwise cachedWire.
std::shared_ptr<const std::vector<WireSamples>> cachedOutline(const std::shared_ptr<const ON_Geometry>& g);
// A SubD's open edges and creases only (a membrane shown with its faces: docs/commands/membrane.md).
std::shared_ptr<const std::vector<WireSamples>> cachedSubDRim(const std::shared_ptr<const ON_Geometry>& g);
// Arctic and Pen (docs/commands/display_modes.md): an object's edges alone, with no structure lines and no smooth seams; for a mesh its
// open edges and its sharp ones (the faces on either side turning by more than 30 degrees).
std::shared_ptr<const std::vector<WireSamples>> cachedEdges(const std::shared_ptr<const ON_Geometry>& g);
// Card 77M: a mesh's open and sharp edges (cachedEdges) as curves, for a node result's preview; empty for other geometry.
std::vector<std::shared_ptr<const ON_Curve>> meshCreases(const std::shared_ptr<const ON_Geometry>& g);
// Card 77M: a face's own seam with the surface going on smoothly across it (a sphere's, a cylinder's, a closed loft's):
// no edge of the form, so the ink modes leave it out (beside an outline it read as a doubled line). A seam where the
// surface folds (a closed section starting at a corner) is an edge like any other.
bool smoothSeam(const ON_BrepEdge& e);
// Technical and Artistic (docs/commands/display_modes_more.md): a surface's or polysurface's boundaries and creases
// alone (no seams, no edges where faces join smoothly); otherwise as cachedEdges.
std::shared_ptr<const std::vector<WireSamples>> cachedCreaseEdges(const std::shared_ptr<const ON_Geometry>& g);
// Card 39G2: the edges Technical leaves out where two faces of a surface or polysurface join smoothly (a fillet's or a
// blend's seams with its neighbours; not a face's own seam); nothing for other objects.
std::shared_ptr<const std::vector<WireSamples>> cachedSmoothJoinEdges(const std::shared_ptr<const ON_Geometry>& g);
// An SDF object's lines in wireframe (修正 2026-11-19, docs/commands/sdf.md): its dense mesh has no edges worth drawing,
// and a sphere or torus no creases either, so it would not show at all. Three sections across each axis (at a quarter,
// half and three quarters of its box) and its sharp edges (faces turning by more than 40 degrees).
std::shared_ptr<const std::vector<WireSamples>> cachedSdfWire(const std::shared_ptr<const ON_Geometry>& g);
// A mesh's edges (or only its open ones, used by one face) joined into polylines. With `creaseCos` above -1, the
// open ones and those whose two faces' normals meet at a cosine below it.
// Card 39S: an n-gon's inner edges (between two of its own triangles) are never in them: an n-gon shows as its sides.
// Card 77I: `runCos`, when given (and `creaseCos` above -1), gets each run's mean cosine between the faces on its edges
// (an open edge counts as -1).
std::vector<std::vector<ON_3dPoint>> meshEdgeRuns(const ON_Mesh& m, bool openOnly, double creaseCos = -2, std::vector<double>* runCos = nullptr);
// Roadmap 15, item 4: a mesh of more faces than this is drawn in lines by a budget of points (wireframe(): the outline
// whole, of the other edge runs one in k); up to it every edge is a line as before.
inline constexpr int kDenseMeshFaces = 1000000;
inline constexpr size_t kDenseMeshWirePoints = 1500000;
// Runs of a dense mesh's edges kept to the budget. The runs are of very different lengths (a few go round the whole
// mesh, most are short), so whole runs cannot be picked: each is cut into pieces of at most 48 points and of the pieces
// one in k is kept, picked evenly over the list. What is left are short strokes of real edges all over the mesh.
template <class Run>
void thinDenseRuns(std::vector<Run>& runs)
{
    size_t total = 0;
    for (const Run& run : runs) total += run.size();
    if (total <= kDenseMeshWirePoints) return;
    const size_t k = (total + kDenseMeshWirePoints - 1) / kDenseMeshWirePoints;
    constexpr size_t kPiece = 48;
    std::vector<Run> kept;
    std::uint32_t n = 0;
    for (const Run& run : runs)
        for (size_t a = 0; a + 1 < run.size(); a += kPiece - 1, ++n) {
            if ((n * 2654435761u >> 12) % k != 0) continue;
            kept.emplace_back(run.begin() + std::ptrdiff_t(a), run.begin() + std::ptrdiff_t(std::min(run.size(), a + kPiece)));
        }
    runs = std::move(kept);
}
// Card 39S: per topology edge of `m`, 1 when it lies inside one n-gon (every face on it belongs to that n-gon): not
// drawn and not picked, as the n-gon is one face.
std::vector<char> meshNgonInnerEdges(const ON_Mesh& m);
// ---- batch 18, sculpt card (docs/commands/sculpt.md): lines already made for this geometry (a mesh being sculpted: its
// runs of edges with the points moved), kept instead of working them out (half a second for half a million faces, at
// every mouse move): `kind` 0 its cachedOutline, 1 its cachedEdges, 2 its cachedWire (every edge).
void seedMeshWires(const std::shared_ptr<const ON_Geometry>& g, int kind, std::shared_ptr<const std::vector<WireSamples>> ws);
// Every edge of a dense mesh being sculpted, in pieces of which only those under the brush are new at each move
// (SculptLiveEdges): what the views draw in place of its cachedWire while the geometry lives.
void seedMeshWirePieces(const std::shared_ptr<const ON_Geometry>& g, std::vector<std::shared_ptr<const std::vector<WireSamples>>> pieces);
std::vector<std::shared_ptr<const std::vector<WireSamples>>> seededMeshWirePieces(const std::shared_ptr<const ON_Geometry>& g);
// A mesh with more faces than this shows only its outline in Shaded (its face edges would turn it black and slow); Sculpt
// keeps the edges of any mesh up to it live. Card 39S: 20 000 -> 200 000.
inline constexpr int kMeshWiresUpTo = 200000;
// The lines seeded for it (kind as above); null when none were.
std::shared_ptr<const std::vector<WireSamples>> seededMeshWires(const std::shared_ptr<const ON_Geometry>& g, int kind);
// The polyline for one cached wire curve in a view (as screenPoints above).
std::vector<ON_3dPoint> screenPoints(const WireSamples& w, const Projector& project, double tolerance = 0.25);

// The selectable object closest to `cursor`, if it is within `tolerance` pixels; 0 otherwise.
ObjectId pickNearest(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance);
// Every object within `tolerance` pixels of the cursor (docs/commands/pick_overlapping.md), in the order clicks take them:
// point objects and dots first (they win over anything else, as pickNearest), then the rest; nearer first, and of
// equally near ones the later added first. pickNearest gives the first.
std::vector<ObjectId> pickAll(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance);

// Clicking again on overlapping objects (docs/commands/pick_overlapping.md). `next` says which of the objects under a
// click it takes: a plain click (Replace) the first, and, clicked again within `near` pixels on the same objects, the
// next one round; an adding click (Add) the first one not yet selected; a removing click (Remove) the first one selected.
// `index` (if given) gets its place among them.
struct PickCycle {
    enum class Mode { Replace, Add, Remove };
    ObjectId next(const Document& doc, const std::vector<ObjectId>& under, const ON_2dPoint& at, Mode mode, size_t* index = nullptr,
                  double near = 4.0);
    void reset() { m_valid = false; }

private:
    bool m_valid = false;
    ON_2dPoint m_at;
    std::vector<ObjectId> m_under;
    size_t m_index = 0;
};

// "curve, Layer 01" (what an object is and its layer, for messages and the Option-click list).
std::string objectLabel(const Document& doc, ObjectId id);

// Card PERF-DWG: whether any selectable object has faces (a surface, mesh, SubD, or an instance whose block holds one):
// a 2D drawing has none, so nothing can hide behind a face.
bool anyPickableFaces(const Document& doc);
// Whether a block holds anything with faces (itself or in a block it uses); kept per block-table version.
bool blockHoldsFaces(const Document& doc, const ON_UUID& block);
// Card PERF-DWG: pickFace for many points seen from one place (a frame's dimensions tested one by one): the faces
// found and projected once, each with its box on the screen, so a point tests only those under it.
class FaceHits {
public:
    FaceHits(const Document& doc, const Projector& project, std::function<double(const ON_3dPoint&)> distance);
    ~FaceHits();
    // As pickFace at `cursor`.
    ObjectId at(const ON_2dPoint& cursor, double* hitDistance = nullptr) const;

private:
    struct Part;
    std::vector<Part> m_parts;
    std::function<double(const ON_3dPoint&)> m_distance;
};
// The surface whose shaded face is under `cursor` (Shaded viewports), the nearest to the viewer by
// `distance` (larger is farther); 0 if none.
ObjectId pickFace(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                  const ON_2dPoint& cursor, double* hitDistance = nullptr);

// A click in a Shaded view: edges and curves within `tolerance` pixels come first, unless another
// object's face is in front of them there (no picking through a face); otherwise the face under the
// cursor. `distance` measures from the viewer (larger is farther).
ObjectId pickShaded(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                    const ON_2dPoint& cursor, double tolerance);
// A click in a Shaded view: everything pickAll finds whose drawn point nearest the cursor no face hides (a curve lying
// on a surface's edge, the user 2026-11-14), in pickAll's order.
std::vector<ObjectId> pickAllVisible(const Document& doc, const Projector& project,
                                     const std::function<double(const ON_3dPoint&)>& distance, const ON_2dPoint& cursor,
                                     double tolerance);

// A part of an object: an edge or a face of a surface or polysurface, by its index in the brep.
struct SubRef {
    ObjectId id = 0;
    int index = -1;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;  // where on it the click was (world)
    explicit operator bool() const { return id != 0; }
};
// The surface edge nearest `cursor` within `tolerance` pixels. With `distance` (Shaded views), not one that
// another object's face hides there.
// `only` (card 75F): these objects' edges only (empty: any object's); a face of another object still hides one.
SubRef pickEdge(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                const std::function<double(const ON_3dPoint&)>& distance = {}, const std::vector<std::uint64_t>& only = {});
// The surface edges in the screen rectangle between `a` and `b`: wholly inside it (a window), or touching
// it at all (`crossing`). Edges hidden behind faces are included, as objects are in a box selection.
// Which of the groups of points a box takes in: a window those wholly inside, a crossing box those with any point inside.
// The curve object or surface edge nearest `cursor` within `tolerance` pixels (index: the edge's, -1 for a curve
// object), passing over the objects in `skip`; `at` is the nearest point on its display polyline. With `distance`
// (Shaded views), not one that a face nearer the viewer hides there.
SubRef pickCurveOrEdge(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                       const std::vector<std::uint64_t>& skip, const std::function<double(const ON_3dPoint&)>& distance = {});
std::vector<int> groupsInRect(const std::vector<std::vector<ON_3dPoint>>& groups, const Projector& project, const ON_2dPoint& a,
                              const ON_2dPoint& b, bool crossing);
std::vector<SubRef> edgesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                bool crossing);
// The faces of surfaces and polysurfaces a box takes in: a window those whose whole outline is inside, a crossing box
// those whose outline touches it or lies inside it (or that hold the box: the box lies on the face).
std::vector<SubRef> facesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                bool crossing);
// The face of a surface or polysurface under `cursor` (nearest the viewer by `distance`); where no face is
// hit, the first face of the edge within `tolerance` pixels.
// `only` (card 75F): these objects' faces only (empty: any object's).
SubRef pickBrepFace(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                    const ON_2dPoint& cursor, double tolerance, const std::vector<std::uint64_t>& only = {});

// The face of a mesh object under `cursor` (nearest the viewer by `distance`; index: the mesh face), for commands that
// pick mesh faces (ExtractMeshFaces, docs/commands/extract_mesh_faces.md); nothing when no mesh face is there.
SubRef pickMeshFace(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                    const ON_2dPoint& cursor);
// The faces of mesh objects a box takes in: a window those with every corner inside, a crossing box those with an edge
// touching it (or holding it).
std::vector<SubRef> meshFacesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                    bool crossing);
// A mesh object's edge or vertex for the commands that edit one (docs/commands/mesh_edge_edits.md): the topology edge
// (or vertex) nearest `cursor` within `tolerance` pixels (index: in ON_Mesh::Topology()). With `distance` (Shaded
// views), not one hidden behind a face nearer the viewer.
SubRef pickMeshEdge(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                    const std::function<double(const ON_3dPoint&)>& distance = {});
SubRef pickMeshVertex(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                      const std::function<double(const ON_3dPoint&)>& distance = {});
// The mesh topology edges a box takes in (a window: both ends inside; crossing: touching it), and the topology
// vertices inside it.
std::vector<SubRef> meshEdgesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                    bool crossing);
std::vector<SubRef> meshVerticesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b);

// Where the cursor lies on one face of a brep (nearest the viewer where it overlaps itself); nothing
// when the cursor is off the face.
std::optional<ON_3dPoint> hitOnFace(const std::shared_ptr<const ON_Geometry>& brep, int face, const Projector& project,
                                    const std::function<double(const ON_3dPoint&)>& distance, const ON_2dPoint& cursor);

// The point of the object's display polyline (surfaces: wireframe) nearest `cursor` on screen, in world
// coordinates.
ON_3dPoint nearestDisplayPoint(const ON_Geometry& g, const Projector& project, const ON_2dPoint& cursor);

// A shown control point (PointsOn) within `tolerance` pixels of `cursor`, the nearest one.
struct PointRef {
    ObjectId id = 0;
    int index = -1;
    explicit operator bool() const { return id != 0; }
};
PointRef pickControlPoint(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance);
// Shown control points inside the rectangle.
std::vector<PointRef> pickControlPointsInRect(const Document& doc, const Projector& project, const ON_2dPoint& a,
                                              const ON_2dPoint& b);

// Window selection (crossing = false): objects entirely inside the rectangle.
// Crossing selection (crossing = true): objects inside or touching it.
std::vector<ObjectId> pickInRect(const Document& doc, const Projector& project, const ON_2dPoint& a,
                                 const ON_2dPoint& b, bool crossing);

// The screen polylines an object is picked by (its wireframe, a text's box), cut where they leave the view; for the area
// selections (docs/commands/area_select.md).
// textBox false: a text's or leader's words left without the box round them (what is drawn, not what is picked).
std::vector<std::vector<ON_2dPoint>> screenPiecesOf(const Document& doc, const Object& o, const Projector& project, bool textBox = true);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sketch objects (docs/commands/sketch_face_model.md, sketch_push_pull.md): DNURBS's own direct-modelling objects, made
// only of points, straight edges and planar polygon faces (with holes). Neighbouring faces share their edge, edges meeting
// share their point. Drawing a line that closes a planar loop makes a face, a line across a face splits it, deleting an
// edge merges the two coplanar faces on it (or removes the faces of an edge that is not between coplanar faces), and a
// face can be pushed or pulled.
//
// In the document a Sketch object is ordinary geometry marked as a Sketch (so drawing, picking, moving, undo and the
// file all work as for other objects):
//   - with faces: an ON_Brep of planar faces (a polysurface Rhino opens as it is). Loose edges (lines touching no face)
//     ride along as extra 3d curves at the end of the brep's curve list, which no brep edge uses (so they move with it).
//   - without faces: an ON_PolylineCurve going along every loose edge (an edge may be gone along twice, there and back).
//   - both carry the geometry user string kSketchKey (value: "v1;w=<loose edges>;soft=..;hidden=..;arc=..").
// Every edit reads the geometry into a SketchModel, changes it and writes it back (toGeometry): the model is not kept
// between commands.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;

// The user string marking a Sketch object (key, as written in the file).
inline constexpr const wchar_t* kSketchKey = L"DNURBS.Sketch";

class SketchModel {
public:
    struct Vertex {
        ON_3dPoint p;
        bool alive = true;
    };
    struct Edge {
        int v[2] = {-1, -1};
        bool soft = false;    // drawn as part of a smooth surface (a circle's side): not drawn (sketch_edit_tools.md, Ctrl)
        bool hidden = false;  // not drawn, still splits faces (sketch_edit_tools.md, Shift)
        int curve = -1;       // the circle or arc it is a piece of (-1: a plain line); walls pushed from two pieces of the
                              // same curve meet at a soft edge
        bool alive = true;
    };
    struct Face {
        // Vertex indices; consecutive ones (and the last with the first) are edges. The outer loop goes
        // counterclockwise seen from the side the normal points to, holes clockwise.
        std::vector<int> outer;
        std::vector<std::vector<int>> holes;
        ON_3dVector normal = ON_3dVector::ZAxis;  // unit; the face's front (outside of a solid)
        ON_Color color = ON_Color::UnsetColor;     // its own colour (sketch_groups_paint.md); unset: the object's
        bool alive = true;
    };

    // `tol`: the document's absolute tolerance (points closer are one, a point closer to an edge lies on it).
    // `angleTol`: radians; faces turning less are coplanar (the document has no angle tolerance: 1 degree).
    explicit SketchModel(double tol = 0.001, double angleTol = ON_PI / 180.0);

    double tolerance() const { return m_tol; }
    double angleTolerance() const { return m_angleTol; }

    // ---- reading. Indices are stable while the model lives (removed items stay as dead entries); compact() renumbers.
    const std::vector<Vertex>& vertices() const { return m_v; }
    const std::vector<Edge>& edges() const { return m_e; }
    const std::vector<Face>& faces() const { return m_f; }
    int vertexCount() const;  // alive ones
    int edgeCount() const;
    int faceCount() const;
    // Loose edges: alive edges no face uses.
    int looseEdgeCount() const;
    ON_3dPoint point(int v) const { return m_v[size_t(v)].p; }
    // The alive vertex within tolerance of p (-1: none).
    int findVertex(const ON_3dPoint& p) const;
    // The alive edge between two vertices (-1: none).
    int findEdge(int a, int b) const;
    // Alive edges at a vertex.
    std::vector<int> edgesAt(int v) const;
    // Alive faces with the edge on one of their loops; alive faces with the vertex on a loop.
    std::vector<int> facesOfEdge(int e) const;
    std::vector<int> facesAt(int v) const;
    // A face's plane (origin its first vertex, z its normal), area, centre (of its outer loop's area) and every loop.
    ON_Plane facePlane(int f) const;
    double faceArea(int f) const;
    ON_3dPoint faceCenter(int f) const;
    std::vector<std::vector<int>> faceLoops(int f) const;
    // Whether p (on or near the face's plane) lies inside the face (not in a hole); on its boundary counts as inside.
    bool pointInFace(int f, const ON_3dPoint& p) const;
    // The face whose area holds p (within tolerance of its plane), or -1.
    int faceAt(const ON_3dPoint& p) const;
    // Whether two faces lie in one plane (normals parallel either way within the angle tolerance).
    bool coplanar(int f, int g) const;
    ON_BoundingBox boundingBox() const;

    // ---- drawing
    // A point: an existing one within tolerance, or a new one (splitting the edge it lies on). Returns its index.
    int addVertex(const ON_3dPoint& p);
    // A line from a to b: it is broken where it meets existing points and edges (and they are broken where it crosses
    // them), parts lying on existing edges are not doubled, and every planar loop it closes becomes a face (a loop inside
    // a face splits it, a loop inside a face's area leaves a hole there and a face of its own). Returns the edges made.
    std::vector<int> addEdge(const ON_3dPoint& a, const ON_3dPoint& b, int curve = -1);
    // A chain of lines (closed: back to the first point too), all added before faces are looked for.
    std::vector<int> addPolyline(const std::vector<ON_3dPoint>& pts, bool closed, int curve = -1);
    // A new id for a circle or arc (Edge::curve).
    int newCurveId();
    // Splits an edge at p (moved onto it); the faces using it get the new point. Returns the new vertex.
    int splitEdge(int e, const ON_3dPoint& p);

    // ---- erasing
    // Deletes an edge: between exactly two coplanar faces the faces merge into one; otherwise the faces using it go too
    // (their other edges stay). A point left between two edges in a straight line is taken out (the two become one).
    bool deleteEdge(int e);
    // Deletes a face only: its edges stay.
    bool deleteFace(int f);

    // ---- push / pull (sketch_push_pull.md)
    struct PushPullResult {
        bool ok = false;
        std::string why;
        int face = -1;              // the pushed face where it ended up (-1: it went, e.g. pushed through or flat)
        double distance = 0;        // the distance used (a push deeper than the solid is stopped at its far side)
        bool through = false;       // pushed through: a hole
    };
    // Moves face `f` by `distance` along its normal (positive: out). Out from a solid it grows side faces (or, where the
    // faces round it run along the normal, stretches them); in, it cuts in; to the far side of the solid it makes a hole;
    // back to where faces meet it merges into them. A free face (an edge no other face uses) makes a block and stays as
    // its back. `keepStart` (Ctrl): side faces always, never stretching or merging, so the face's old edges stay as a ring.
    // On a closed solid (card SK-PUSH; with Ctrl too since card 75F, the old edges kept as the ring) it works as a solid: out adds the prism the face sweeps, in takes it
    // away; faces it crosses are cut along the lines where they meet, faces lying on each other facing each other cancel,
    // pushed past the far side it is a hole with nothing left beyond.
    PushPullResult pushPull(int f, double distance, bool keepStart = false);
    // How far face `f` can be pushed in before it reaches the far side of the solid (a face parallel to it behind it,
    // under it); 0 when there is none.
    double throughDistance(int f) const;

    // ---- the whole
    void clear();
    void compact();  // drops dead entries (indices change)
    // Moves every point.
    void transform(const ON_Xform& xf);
    // Adds every face and edge of another model (no faces are looked for).
    void append(const SketchModel& other);
    // Replaces the model by these points, edges and faces as they are: nothing is joined, split or closed (a file reader's
    // way in, core/Skp.cpp). Edges and loops name points by index; every side of a face must be among the edges.
    void setRaw(const std::vector<ON_3dPoint>& points, std::vector<Edge> edges, std::vector<Face> faces);

    // ---- conversion
    // Whether geometry is marked as a Sketch object.
    static bool isSketch(const ON_Geometry& g);
    // Reads a Sketch object's geometry, or (`requireMark` false) any brep of planar faces with straight (or polyline)
    // edges, or polyline curves. False with `why` when it cannot.
    bool fromGeometry(const ON_Geometry& g, bool requireMark = true, std::string* why = nullptr);
    // The model as document geometry, marked: one brep for the faces (with the loose edges), or, with no faces, one
    // polyline per connected set of loose edges. Empty when nothing is left.
    std::vector<std::unique_ptr<ON_Geometry>> toGeometry() const;
    // The faces as a plain polysurface (not marked, no loose edges); null when there are no faces. `faceOfBrep` gets the
    // model face of each brep face.
    // `tidy` (SketchToPolysurface): a four-sided face without holes an untrimmed surface with its corners as control points,
    // others a plane just round the face, so control points show no box bigger than the face.
    std::unique_ptr<ON_Brep> toBrep(std::vector<int>* faceOfBrep = nullptr, bool tidy = false) const;
    // Loose edges as point chains (each a run of edges).
    std::vector<std::vector<ON_3dPoint>> looseChains() const;
    // The model face for a face index of the brep toGeometry wrote (the same order); -1 when out of range.
    int faceForBrepFace(int brepFace) const;

    // ---- editing (docs/commands/sketch_edit_tools.md, sketch_groups_paint.md; src/core/SketchEdit.cpp)
    void setEdgeSoft(int e, bool on);
    void setEdgeHidden(int e, bool on);
    // The circle or arc an edge is a piece of (-1: none); later newCurveId()s come after it (card SK-ROUND).
    void setEdgeCurve(int e, int curve);
    void setFaceColor(int f, const ON_Color& c);
    // A face's outer loop moved `d` into the face (negative: out of it), corners mitred; empty when it would fold over
    // itself or leave the face. offsetFace draws it (the face gets a ring and an inner face).
    std::vector<ON_3dPoint> offsetLoop(int f, double d) const;
    bool offsetFace(int f, double d);
    // FollowMe: face `profile` swept along a path (points in order; `closed`: back to the first), mitred at corners. A
    // closed path is started where the profile stands on it (the profile face then lies inside the sweep and goes); an
    // open one keeps the profile as its start and gets an end face. Returns the faces made (0: refused, with `why`).
    int followMe(int profile, const std::vector<ON_3dPoint>& path, bool closed, std::string* why = nullptr);
    // Moves (transforms) some points; faces they leave out of plane are folded into flat pieces along new edges.
    bool transformVertices(const std::vector<int>& vertices, const ON_Xform& xf);
    // The loops where a plane cuts the model's faces (the section), and the model cut in two by it: the half on the
    // plane's front (`front`) and behind (`back`), each closed with the section. False when the plane misses it.
    std::vector<std::vector<ON_3dPoint>> sectionLoops(const ON_Plane& plane) const;
    bool splitByPlane(const ON_Plane& plane, SketchModel& front, SketchModel& back) const;
    // Faces and edges taken out as a model of their own (the faces' edges come along; `remove`: they leave this model,
    // edges other faces still use stay here too).
    SketchModel extract(const std::vector<int>& faces, const std::vector<int>& edges, bool remove);
    // Adds another model's faces and edges, joining points that meet (unlike append, which keeps them apart).
    void merge(const SketchModel& other);
    // A face from points (outer loop, holes), its points joined to existing ones; `normal` its front. Returns its index.
    int addFaceRaw(const std::vector<ON_3dPoint>& outer, const std::vector<std::vector<ON_3dPoint>>& holes,
                   const ON_3dVector& normal, const ON_Color& color = ON_Color::UnsetColor);
    // Everything joined to a face or edge through shared points: (faces, edges).
    std::pair<std::vector<int>, std::vector<int>> connected(int face, int edge) const;
    // Whether a point lies inside the closed solid the faces make (counting crossings of a ray).
    bool insideSolid(const ON_3dPoint& p) const;
    // The alive edge nearest p within `within` (-1: none).
    int edgeNear(const ON_3dPoint& p, double within) const;

private:
    int vertexFor(const ON_3dPoint& p);  // an existing point within tolerance, or a new one (no splitting)
    void foldFace(int f, const std::vector<char>& moved);
    double m_tol, m_angleTol;
    int m_nextCurve = 0;
    std::vector<Vertex> m_v;
    std::vector<Edge> m_e;
    std::vector<Face> m_f;

    int newVertex(const ON_3dPoint& p);
    int newEdgeRaw(int a, int b, int curve = -1);  // no splitting, no faces
    int newFace(Face f);
    void orientFace(Face& f) const;
    double loopArea(const std::vector<int>& loop, const ON_3dVector& n) const;  // signed, about n
    bool onPlane(const ON_3dPoint& p, const ON_Plane& pl) const;
    bool samePlane(const ON_Plane& a, const ON_Plane& b) const;
    bool edgeOnPlane(int e, const ON_Plane& pl) const;
    bool loopHasEdge(const std::vector<int>& loop, int a, int b) const;
    void insertInLoops(int a, int b, int w);
    void updateFaces(const std::vector<int>& newEdges);
    void rebuildPlane(const ON_Plane& plane, const std::vector<int>& newEdges);
    void healVertex(int v);
    void killEdge(int e);
    void mergeVertex(int from, int into);
    void cleanDegenerate();
    void dropUnused(const std::vector<int>& edgesWithFacesBefore);
    void mergeCoincident(int f);
    // Push/pull on a closed solid as a boolean (SketchBoolean.cpp): false when the face is not on a closed shell (or the
    // result would not be closed), and nothing is changed.
    // `keepStart` (Ctrl, card 75F): the face's old edges stay as a ring (no merging across them).
    bool solidPushPull(int f, double d, PushPullResult& r, bool keepStart);
    // Puts existing point w into edge e (which it lies on): two edges, and the faces using e go through w.
    void insertVertexInEdge(int e, int w);
    ON_3dVector defaultNormal(const std::vector<int>& outer, const ON_3dVector& n) const;
    friend struct SketchModelTestAccess;
};

// ---- document helpers
// Whether a document object is a Sketch object.
bool isSketchObject(const Object& o);
// The model of a Sketch object (nothing when it is not one).
std::optional<SketchModel> sketchModelOf(const Document& doc, std::uint64_t id);
// Writes a model into the document: replaces object `id` (0: adds a new one); a model of several separate loose pieces
// with no faces adds the others as new objects, an empty model deletes the object. Returns the ids now holding it.
std::vector<std::uint64_t> storeSketch(Document& doc, std::uint64_t id, const SketchModel& model);
// What a Sketch object's brep shows as lines: its edges but the soft and hidden ones, and its loose edges (empty when g is
// not a Sketch brep).
std::vector<std::unique_ptr<ON_Curve>> sketchWireCurves(const ON_Geometry& g);
// The Sketch object a point touches (lies on one of its faces, edges or points), the first found; 0 when none.
// `skip`: objects passed over.
std::uint64_t sketchObjectAt(const Document& doc, const ON_3dPoint& p, std::uint64_t skip = 0);

// ---- groups (docs/commands/sketch_groups_paint.md): a Sketch object marked as a group keeps to itself: lines drawn
// touching it are not joined into it (sketchObjectAt passes it over) unless it is the group being edited
// (Document::sketchGroupEdit). The mark is the geometry user string kSketchGroupKey; storeSketch keeps it.
inline constexpr const wchar_t* kSketchGroupKey = L"DNURBS.SketchGroup";
bool isSketchGroup(const Object& o);
// Marks or unmarks a Sketch object as a group (undoable: its geometry is replaced). False when it is not one.
bool setSketchGroup(Document& doc, std::uint64_t id, bool group);

}  // namespace dn

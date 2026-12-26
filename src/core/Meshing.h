// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Display meshes for surfaces (shaded viewports). See docs/commands/shaded_display.md, section 4.
// The mesh is only for drawing: the surface stays exact. Untrimmed faces give quads (a parameter
// grid, refined until each cell is close to the surface); quads at a pole collapse to triangles;
// trimmed planar faces (caps) are triangulated inside their boundary; other trimmed faces get a
// Delaunay triangulation in their (u, v) of boundary and grid points, kept inside the trims.

#include <array>
#include <memory>
#include <utility>
#include <cstdint>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct DisplayMesh {
    std::vector<ON_3dPoint> vertices;
    std::vector<ON_3dVector> normals;  // unit, pointing to the face's front (its m_bRev applied)
    // Quads (a, b, c, d); a triangle repeats its last corner (c == d).
    std::vector<std::array<int, 4>> faces;
    // Card 77M: at a surface's pole (a cone's tip) two triangles side by side have a point each at the one place, with
    // different normals: the flat triangle between them (those two points and the corner the two share). An outline found
    // from the normals (the ink display modes) runs through it to the tip; nothing else draws it. Only in cachedMesh.
    std::vector<std::array<int, 3>> poleFlats;
    // Card SCULPT-AI-P (docs/commands/sculpt_ai.md): a mesh shown again at each move of a Sculpt stroke, with the same
    // faces and as many points, only some of them moved. Meshes of one `liveSeries` (not 0) are such; `liveFrame` counts
    // the moves, and `liveChanges` lists for the latest of them the points each moved (frame, points; one entry a frame,
    // the newest last), so a view holding an earlier frame's points on the graphics card sends only those again
    // (GlShadedRenderer::liveCached) instead of the whole mesh.
    using LiveChanges = std::vector<std::pair<long, std::shared_ptr<const std::vector<int>>>>;
    std::uint64_t liveSeries = 0;
    long liveFrame = 0;
    std::shared_ptr<const LiveChanges> liveChanges;
    int quadCount() const;
    int triangleCount() const;
    double area() const;
};

// Batch 18, sculpt card (docs/commands/sculpt.md, 修正 2026-11-17): the faces' sides, each once, as pairs of vertex
// indices (Sculpt's polygon frame draws them). A side two faces share is listed once; an open side too.
std::vector<std::uint32_t> displayMeshEdges(const DisplayMesh& m);

struct MeshSettings {
    double maxDeviation = 0.01;  // model units: how far a cell's middle may be from the surface
    double maxAngle = 10.0;      // degrees between normals across a cell
    int maxPerSpan = 256;        // cap on divisions of one span
    double maxEdge = 0;          // card document_settings: a cell side longer than this is split (0: no limit)
    double minEdge = 0;          // card document_settings: a cell side shorter than this is not split (0: no limit)
    // Card NPICK-2 (closedMesh only): flat faces get even, well-shaped triangles of about this side (their edges divided
    // evenly, points added inside, no angle under about 28 degrees where the outline allows); 0: only the outline's points
    // (the fewest triangles) unless maxEdge is set.
    double flatEdge = 0;
    size_t maxGridPoints = 400000;  // meshBrep: no more points than this inside one trimmed face
};

// ---- Card document_settings (docs/commands/document_settings.md): the file's display mesh precision, which
// displaySettings follows. Coarse: about five times as far off the surface and 25 degrees between normals; Smooth: as
// displaySettings has always made them; Custom: the given angle, deviation (0: Smooth's, by the object's size) and cell
// side limits (0: none).
enum class MeshPrecision { Coarse, Smooth, Custom };
struct DisplayPrecision {
    MeshPrecision style = MeshPrecision::Smooth;
    double maxAngle = 10;      // degrees (Custom)
    double maxDeviation = 0;   // model units (Custom; 0: by the object's size)
    double maxEdge = 0;        // model units (Custom; 0: no limit)
    double minEdge = 0;        // model units (Custom; 0: no limit)
    bool operator==(const DisplayPrecision&) const = default;
};
DisplayPrecision displayPrecision();
// Sets it; when it differs from the one in use, every display mesh is made again when next drawn.
void setDisplayPrecision(const DisplayPrecision& p);

// One mesh for all the brep's faces that can be meshed (untrimmed faces and planar trimmed faces).
DisplayMesh meshBrep(const ON_Brep& b, const MeshSettings& s = {});
// Card 61E: meshBrep with each face's surface first shrunk to the face (on a copy). A solid from OCCT keeps a fillet's
// surface far larger than the fillet; the cells, sized over the whole surface, then left chords across the fillet
// (a diagram showed holes there, and lines behind showed through). For pictures (the diagrams, Make2D's hiding).
DisplayMesh meshBrepShrunk(const ON_Brep& b, const MeshSettings& s = {});

// Mesh and Export (docs/commands/mesh_and_export.md): a mesh of the brep in which every edge's points are
// shared by the faces on both sides, so a closed polysurface gives a closed mesh. Each face keeps its own
// copies of the shared points (same positions, its own normals: creases stay sharp). `unrecovered`:
// boundary segments that could not be made mesh edges (0 when all went well).
// Where a vertex of closedMesh comes from: the face, and its parameters on that face's surface (just to the side of a
// crease, for a point copied for each side).
struct MeshSource {
    int face = 0;
    ON_2dPoint uv;
};
ON_Mesh closedMesh(const ON_Brep& b, const MeshSettings& s, int* unrecovered = nullptr, std::vector<MeshSource>* sources = nullptr);
// The three Quality levels for Mesh and Export (0 coarse, 1 medium, 2 fine), by the object's size: the
// mesh within 0.5 % / 0.1 % / 0.02 % of its box's diagonal of the surface, normals 20 / 10 / 5 degrees apart.
MeshSettings meshQuality(const ON_Geometry& g, int quality);

// The settings for drawing (and picking) an object: the deviation grows with its size,
// max(0.01, 0.0002 x its box's diagonal), so a large curved surface is not cut into tens of thousands of
// points; the angle limit stays, so curved parts stay smooth (docs/commands/clipboard_and_display.md).
MeshSettings displaySettings(const ON_Geometry& g);
// The same at a given precision instead of the file's (an object's own, docs/commands/render_leftovers.md).
MeshSettings displaySettings(const ON_Geometry& g, const DisplayPrecision& p);

// The mesh for this geometry, made once and kept while the geometry exists (geometry is immutable
// once in a document). Null for geometry that has no faces.
// The display mesh of a surface, polysurface or mesh object, made once per geometry (null for others).
std::shared_ptr<const DisplayMesh> cachedMesh(const std::shared_ptr<const ON_Geometry>& g);
// 2026-12-16: the display meshes of these surfaces and polysurfaces made now, on every core at once, and kept as
// cachedMesh keeps them (those kept already are passed over). A model just opened: its first picture meshed thousands of
// solids one after the other (a 7770-solid bridge: 11 s). Each geometry is meshed by one thread only; call it while
// nothing else reads them.
void prepareDisplayMeshes(const std::vector<std::shared_ptr<const ON_Geometry>>& geometry);
// Batch 20, render_leftovers card (RenderMeshProperties): a surface or polysurface at its object's own precision (null
// `own`: the file's, as above); made once per geometry and precision. Meshes and SubDs: as above.
std::shared_ptr<const DisplayMesh> cachedMesh(const std::shared_ptr<const ON_Geometry>& g, const DisplayPrecision* own);
// RefreshShade (docs/commands/display_modes_more.md): every display mesh made again when next drawn.
void refreshDisplayMeshes();
// ---- batch 18, sculpt card (docs/commands/sculpt.md): a display mesh already made for this geometry (a mesh being
// sculpted, worked out from the last one at each mouse move), kept as its cached mesh instead of making one.
void seedDisplayMesh(const std::shared_ptr<const ON_Geometry>& g, std::shared_ptr<const DisplayMesh> mesh);
// Roadmap 15: the seeded display meshes of geometry that is gone, let go now (seedDisplayMesh does it too, but only at
// its next call: Sculpt asks before it takes a buffer back, so the one of the move before last has come back by then).
void forgetGoneDisplayMeshes();
// About how much memory a display mesh takes.
size_t meshBytes(const DisplayMesh& m);
// Lets go of the zebra stripes' finer meshes (made again when drawn); about how much they took (ClearAnalysisMeshes).
size_t clearZebraMeshes();
// ClearAllMeshes (docs/commands/undo_edit_more.md): lets go of every display mesh (shaded surfaces, polysurfaces, meshes,
// SubDs, faces for picking, zebra's), made again when next drawn; about how much memory they took, and (`count`) how many
// objects' meshes those were.
size_t clearDisplayMeshes(size_t* count = nullptr);
// The same, finer (normals at most 5 degrees apart): for zebra stripes, which show every corner of a mesh.
std::shared_ptr<const DisplayMesh> cachedZebraMesh(const std::shared_ptr<const ON_Geometry>& g);
// Each face of a surface or polysurface meshed on its own (for picking a face), made once per geometry; null for
// other geometry.
std::shared_ptr<const std::vector<DisplayMesh>> cachedFaceMeshes(const std::shared_ptr<const ON_Geometry>& g);
// A mesh object's own faces as a display mesh.
DisplayMesh displayOf(const ON_Mesh& m);
// A mesh object as it is shaded: its own normals, except at sharp corners (a vertex normal more than 40° from a face's
// direction), where that face's corner is shaded from the faces near its own direction only.
DisplayMesh displayOfMeshObject(const ON_Mesh& m);

// A polygon with holes in a plane, cut into triangles (MeshPolyline): the outer loop and the holes (either way round),
// `points` the corners used (the loops joined by cuts, so a corner can appear twice); triangles counterclockwise.
std::vector<std::array<int, 3>> triangulatePolygon(std::vector<ON_2dPoint> outer, std::vector<std::vector<ON_2dPoint>> holes,
                                                   std::vector<ON_2dPoint>& points);
// The Delaunay triangulation of points in a plane (MeshFromPoints), counterclockwise, as indices into `pts`. Points at
// one place are used once: `used` (if given) gets for each point the index the triangles use for it.
std::vector<std::array<int, 3>> delaunayTriangles(const std::vector<ON_2dPoint>& pts, std::vector<int>* used = nullptr);

}  // namespace dn

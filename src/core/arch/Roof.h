// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45A (docs/commands/procedural_architecture.md, 屋顶): roofs over any plan outline (with courtyards) from the
// weighted straight skeleton (StraightSkeleton.h): hip, gable, shed, hip-and-gable (歇山), half-hip, flat-topped hip
// (盝顶) and mansard; eaves overhang, fascia, a ridge height limit that turns the top flat. The result is a closed
// solid of planar faces (Booleans with walls), each face described (kind, pitch, downhill direction, area, which plan
// edge it rises from), plus the ridge, hip, valley and eave lines. Plain C++ and openNURBS, no Qt.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::arch::roof {

enum class Type { Hip, Gable, Shed, HipAndGable, HalfHip, FlatTop, Mansard };

// "hip", "gable", "shed", "hip-and-gable" (or "xieshan", "歇山"), "half-hip", "flat-top" ("盝顶"), "mansard"; false
// when not one of them.
bool typeFromName(const std::string& name, Type& t);
const char* typeName(Type t);

struct Params {
    Type type = Type::Hip;
    double pitch = 30;        // degrees, the slope (a mansard's upper slope)
    double lowerPitch = 70;   // mansard: the steep lower slope
    double overhang = 0;      // eaves beyond the outline, model units
    double fascia = 0;        // thickness of the roof's edge below the eave line (0: the solid ends in a knife edge)
    double ridgeLimit = 0;    // > 0: highest the roof rises above the eave line; flat above
    double breakRatio = -1;   // hip-and-gable, half-hip, flat-top, mansard: where the lower part stops, as a share of
                              // that part's full height (< 0: the type's own default)
    double wallTop = 0;       // z of the outline: the roof surface passes over the outline here (the eave is lower)
    std::vector<int> gableEdges;  // edges standing as gables (indices through all loops in order); empty: chosen
    bool autoGables = true;       // choose the short ends when gableEdges is empty
    int shedLowEdge = -1;         // shed: the edge at the low side (-1: the longest)
    // Card 73C: the ridge moved off the middle this far (model units; + toward north, or east when the ridge runs
    // north-south), the eaves where they were: the slopes on either side of it are of unequal length, the shorter one
    // steeper. A roof whose ridges are not one straight line keeps its ridge (a warning says so).
    double ridgeShift = 0;
    // Card 74G: 举折, the slopes sagging between ridge and eaves (0: straight; 1: the most): each slope steeper toward
    // the ridge and flatter toward the eaves, as purlins set lower and lower down a Chinese roof. The slopes stay planar
    // strips (six a slope, cut along level lines), so the roof is still a closed solid of planar faces.
    double curve = 0;
    // A Chinese eave's corners (起翘, 出翘): at each hip's foot that is a convex eave corner the roof itself (slopes,
    // eave, fascia, soffit and hip) rises up to `cornerLift` and reaches out up to `cornerPush` along the corner's
    // bisector, both fading as the square of the way in, to nothing `cornerReach` along the eaves from the corner (at
    // most 0.4 of either eave). Model units; 0: straight corners. The faces near the corners are cut into strips across
    // the bisector so the roof stays a closed solid of planar faces.
    double cornerLift = 0, cornerPush = 0, cornerReach = 0;
};

enum class FaceKind { Slope, Gable, Flat, Fascia, Soffit };
const char* faceKindName(FaceKind k);

struct Face {
    std::vector<ON_3dPoint> outer;               // counterclockwise seen from outside the solid
    std::vector<std::vector<ON_3dPoint>> holes;  // clockwise
    FaceKind kind = FaceKind::Slope;
    int edge = -1;            // the outline edge it rises from (-1: none)
    double pitch = 0;         // degrees from level
    ON_3dVector downhill = ON_3dVector(0, 0, 0);  // level unit vector down the slope (zero for flat and vertical faces)
    double area = 0;          // true area
    ON_3dVector normal = ON_3dVector::ZAxis;      // out of the solid
};

struct Result {
    bool ok = false;
    std::string why;
    std::vector<std::string> warnings;
    std::vector<Face> faces;
    std::unique_ptr<ON_Brep> solid;
    std::vector<int> faceOfBrepFace;  // the Face of each brep face
    std::vector<ON_Line> ridges, hips, valleys, eaves;
    std::vector<int> gableEdges;  // the edges that stood as gables
    double eaveZ = 0, topZ = 0;
    double volume = 0;            // from the faces (divergence theorem)
    bool closed = false;          // the brep is a closed solid
    int liftedCorners = 0;        // eave corners turned up (Params::cornerLift)
};

Result build(const std::vector<std::vector<ON_2dPoint>>& loops, const Params& p, double tol);

// The gables a plan would get when none are given: on each outer loop, the edges whose two corners turn the same way
// as the loop and that are no longer than their neighbours (the ends of wings), never two side by side.
std::vector<int> autoGables(const std::vector<std::vector<ON_2dPoint>>& loops);

// ---- Card 74C6 (docs/commands/batch74_design_moves_library.md, "74C6 完成"): a roof that is a shape of its own, not the
// top of the mass (roof_plane, wavy_roof: core/arch/StyleMovesRoofShape.cpp). The solids here are smooth where the roof
// is curved (one face a curved run, so a drawing shows the roof's edge as one line, not facets) and closed.

// One side of a section (s along, z up): a polyline (planar faces), a smooth run (one cubic through the points) or a row
// of arcs (points start, middle, end, middle, end ...: an arc through each three; each arc its own face).
struct Run {
    enum class Kind { Polyline, Smooth, Arcs };
    Kind kind = Kind::Polyline;
    std::vector<ON_2dPoint> pts;  // s rising
};

// The section between `top` and `bottom` (both from the same s to the same s; closed by upright lines at the ends) in the
// plane `pl` (x along s, y up), pushed `width` along pl's normal: a closed solid, normals out. Null with why when not.
std::unique_ptr<ON_Brep> sectionSolid(const ON_Plane& pl, const Run& top, const Run& bottom, double width, double tol, std::string& why);

// The section (r out from the axis from r0 > 0, z up) between `top` and `bottom` turned once round the upright axis
// through `centre`: a closed ring solid (a dished disc with a hole r0 for a column), normals out.
std::unique_ptr<ON_Brep> revolvedSolid(const ON_3dPoint& centre, const Run& top, const Run& bottom, double tol, std::string& why);

// A surface z = top(a, b) over the rectangle origin + a * U + b * V (a in [0, lu], b in [0, lv]; U, V level unit vectors),
// sampled na x nb and made one smooth face, carried down `thickness`: a closed shell solid.
std::unique_ptr<ON_Brep> fieldSolid(const ON_3dPoint& origin, const ON_3dVector& U, const ON_3dVector& V, double lu, double lv,
                                    const std::function<double(double, double)>& top, double thickness, int na, int nb, double tol, std::string& why);

// A brim round the outline `ring` (counterclockwise, at height z): reaching `reach` out from it, its outer edge turned up
// `upturn` on an arc (`steps` planar strips out), `thickness` thick: a closed solid of planar faces.
std::unique_ptr<ON_Brep> brimSolid(const std::vector<ON_2dPoint>& ring, double z, double reach, double upturn, double thickness, int steps, double tol,
                                   std::string& why);

// Card 74C6: roof_tilt, roof_overhang_max, roof_wave_count, roof_lift (core/arch/ArchFit.h's parts measures); once.
void registerMeasures();

}  // namespace dn::arch::roof

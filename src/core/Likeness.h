// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card LIKE (docs/commands/likeness.md): does the model look like the thing? The comparing a person does when drawing
// from a subject, as numbers an AI client can act on: the big proportions, the outline in each view, where the form
// turns, the main lines, then the details, always the biggest difference first.
//
//   silhouettes  the object's outline against a reference (a mesh or an object in the model, or a reference image
//                placed on a view's plane) in the side, top, front and rear views (orthographic): overlap (intersection
//                over union), what of ours lies outside the reference (over) and what of the reference we miss (under),
//                and the largest gaps along each edge of the outline, where they are along the length or height, and
//                which named region, cage station or named loop they fall on;
//   landmarks    named points on ours and on the reference (placed as point objects "landmark:NAME" and
//                "landmark.ref:NAME", or given), and ones suggested from the outlines (extreme points, the outline's
//                tight bends); their differences as shares of the overall length, width and height, biggest first;
//   lines        a curve (or a named loop of a SectionCage) against a matching curve on the reference, or the
//                reference's outline in a view: how far apart, where the curvature peaks, where ours is flatter or
//                tighter, kinks and wobbles the reference does not have, and how evenly the curvature changes (one
//                number); or one curve alone: its line quality;
//   turns        where the reference's surface turns (creases, ridges, valleys and tight rounds), each with its turn
//                angle and radius, and for each whether ours turns there too: missing, softened, sharpened, misplaced,
//                and the turns ours has that the reference does not.
//
// Methods only: nothing here knows what the object is. No Qt; the window reads the images and draws the pictures.

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ImageMeasure.h"

namespace dn {

// ---- requests

// A reference image placed in the model: its lower left corner at plane.origin, plane.xaxis to the right, plane.yaxis
// up, width x height model units (as a view's placed background bitmap, reference_image op=place mode=plane).
struct LikenessImage {
    std::string view;  // the view it is for: side, top, front, rear, or a viewport's name (Front, Right, Top ...)
    RgbImage image;
    ON_Plane plane = ON_xy_plane;
    double width = 0, height = 0;
    std::string path;
};

struct LikenessLandmark {
    std::string name;
    std::optional<ON_3dPoint> ours, ref;
};

// A line to compare: ours (a curve object, or "#id/loop:NAME" style: a SubD's named loop) and the reference's (a
// curve object, or its outline in a view: refView set; none: line quality alone).
struct LikenessLineSpec {
    std::string name;
    ObjectId oursId = 0;
    std::string oursLoop;   // a named loop (user text cage.loop.NAME) of oursId's SubD
    ObjectId refId = 0;
    std::string refView;    // the reference's outline in this view (the edge nearest ours: top, bottom, front, rear)
    std::string refEdge;    // "top", "bottom", "start", "end" or empty (nearest)
    // Ours given as points (tests, scripts): used when no object is named.
    std::vector<ON_3dPoint> oursPoints, refPoints;
    // Card CAGE5: a target line traced on a picture: the image placed for imageView (side, top, front, rear or a
    // viewport's name), its points in that image's pixels (x right, y down). Compared in that view, flattened.
    std::string imageView;
    std::vector<ON_2dPoint> refPixels;
    // Card CAGE5: also compare the two lines flattened into these views (each view's mean and largest distance).
    std::vector<std::string> inViews;
};

struct LikenessLimits {
    double iou = 0.92, iouWarn = 0.85;          // a view's overlap
    double gap = 0.02, gapWarn = 0.04;          // the largest gap, a share of the reference's size across that edge
    double landmark = 0.02, landmarkWarn = 0.04;
    double evenness = 0.7, evennessWarn = 0.5;  // a line's curvature evenness
};

struct LikenessRequest {
    std::vector<ObjectId> ours, ref;   // ref empty: the model's reference objects (SetReference)
    std::vector<std::string> views;    // empty: side, top, front (the rear's outline is the front's mirror image)
    int lengthAxis = -1;               // -1: the reference's longest horizontal extent
    int resolution = 480;              // pixels along a view's longer side
    int halfAxis = -2;                 // -2: found (ours on one side of a world plane the reference crosses), -1 none
    std::vector<LikenessImage> images;
    bool silhouettes = true;
    bool landmarks = false;            // also suggested landmarks (placed and given ones are always compared)
    std::vector<LikenessLandmark> marks;
    std::vector<LikenessLineSpec> lines;
    bool turns = false;
    int maxTurns = 12;
    double turnsSeconds = 15;          // card CAGE3: the turns' time limit; what was not measured by then is listed
    double smallParts = 0.03;          // card CAGE3: the reference's separate parts under this share of its size have no turns
    bool drawing = false;              // card CAGE3: the structure drawings (axis, sections at the stations, outline, turn lines)
    std::vector<double> drawingStations;  // card CAGE3: where the reference's sections are drawn (empty: its outline's turns)
    LikenessLimits limits;
    struct Region {
        std::string name;
        ON_BoundingBox box;
    };
    std::vector<Region> regions;
};

// ---- results

struct LikenessGap {
    std::string edge;        // top, bottom (along the length), start, end (the ends, along the height)
    bool over = false;       // true: ours reaches beyond the reference there; false: ours is short (missing)
    double from = 0, to = 0; // along the edge, model units (u for top / bottom, v for the ends)
    double fromShare = 0, toShare = 0;  // the same as shares of the reference's extent (0: its start)
    double maxGap = 0;       // the largest distance between the outlines there, model units
    double at = 0;           // where (model units along the edge)
    double share = 0;        // maxGap as a share of the reference's extent across the edge (its height for top/bottom)
    double area = 0;         // the gap's area, model units squared (the order: largest first)
    ON_2dPoint where;        // the point on the reference's outline at the largest gap (u, v)
    std::string region;      // named region, loop or station it falls on
    std::string hint;        // what to change (a SectionCage station when ours has one)
};

struct LikenessView {
    std::string name;        // side, top, front, rear, or a viewport's name
    int uAxis = 0, vAxis = 2;
    double uSign = 1, vSign = 1;
    std::string uWord, vWord;  // "x", "-y" ...
    bool ok = false;
    std::string why;
    std::string refKind;     // "mesh" or "image"
    std::string refPath;
    double iou = 0, over = 0, under = 0;  // over / under: shares of the reference's area
    std::vector<LikenessGap> gaps;        // largest first
    double refU0 = 0, refU1 = 0, refV0 = 0, refV1 = 0;  // the reference's extent (u, v)
    double oursU0 = 0, oursU1 = 0, oursV0 = 0, oursV1 = 0;
    bool mirrored = false;   // ours (a half) mirrored for this view
    // The raster both were drawn on: pixel (i, j) is u = u0 + (i + 0.5) * px, v = v1 - (j + 0.5) * px.
    int w = 0, h = 0;
    double u0 = 0, v1 = 0, px = 1;
    std::vector<unsigned char> oursMask, refMask;
    ON_2dPoint toPixel(double u, double v) const { return ON_2dPoint((u - u0) / px, (v1 - v) / px); }
};

struct LandmarkDiff {
    std::string name, source;  // source: placed, given, suggested
    std::string view;          // suggested ones: the view they come from
    ON_3dPoint ours = ON_3dPoint::UnsetPoint, ref = ON_3dPoint::UnsetPoint;
    bool hasOurs = false, hasRef = false;
    double dLength = 0, dWidth = 0, dHeight = 0;  // shares of the reference's length, width, height (ours - ref)
    double worst = 0;                              // the largest of those, absolute
    std::string text;
};

struct CurvatureFeature {
    double at = 0;      // share of the curve's length (0 .. 1)
    double value = 0;   // curvature (1 / units) or angle (degrees) for a kink
};

struct LineQuality {
    bool ok = false;
    std::string why;
    double length = 0;
    int inflections = 0;
    std::vector<CurvatureFeature> inflectionsAt, kinks, flats, wobbles, peaks;
    double evenness = 1;     // 0..1: 1 the curvature changes evenly (taut), low: wobbly or kinked
    double maxCurvature = 0;
    std::string verdict;
};

struct LineCompare {
    std::string name;
    bool ok = false;
    std::string why;
    std::string refWhat;     // what it was compared with
    LineQuality ours, ref;
    bool hasRef = false;
    double meanOff = 0, maxOff = 0, maxOffAt = 0;  // position: mean and largest distance, where (share along ours)
    double offShare = 0;                           // maxOff over the reference line's length
    struct Stretch {
        double from = 0, to = 0;  // shares along the line
        bool flatter = true;      // ours flatter (false: tighter) than the reference there
        double ratio = 1;         // ours' curvature over the reference's
    };
    std::vector<Stretch> stretches;
    std::vector<std::pair<double, double>> peakShift;  // each reference peak's place and ours' nearest peak's (shares)
    std::vector<std::string> notes;
    // Card CAGE5: the distance in single views (both lines flattened into the view): mean and largest, where.
    struct ViewOff {
        std::string view, why;
        bool ok = false;
        double meanOff = 0, maxOff = 0, maxOffAt = 0;
    };
    std::vector<ViewOff> perView;
};

struct TurnInfo {
    std::string name;            // turn.1 ...
    std::string kind;            // sharp, ridge, valley, round
    std::vector<ON_3dPoint> points;
    ON_3dPoint centre;
    ON_3dVector tangent;
    double length = 0;
    double angle = 0;            // degrees the surface turns across it
    double radius = 0;           // model units (0: a crease, sharper than the mesh shows)
    double sharpness = 0;
    std::string view;            // the view it is clearest in
};

struct TurnMatch {
    TurnInfo ref;
    std::string status;          // matched, missing, softened, sharpened, misplaced
    double oursAngle = 0, oursRadius = 0;
    double offset = 0, offsetShare = 0;
    ON_3dPoint oursCentre = ON_3dPoint::UnsetPoint;
    std::string oursLine;        // crease, named loop NAME, tight loop pair, surface only, none
    double severity = 0;
    std::string text;
};

struct LikenessResult {
    std::string why;             // set: nothing measured
    std::vector<std::string> notes;
    int lengthAxis = 0;
    int halfAxis = -1;
    double length = 0, width = 0, height = 0;  // the reference's extents
    std::vector<LikenessView> views;
    std::vector<LandmarkDiff> landmarks;
    std::vector<LineCompare> lines;
    std::vector<TurnInfo> refTurns, oursTurns;
    std::vector<TurnMatch> turnMatches;
    std::vector<TurnInfo> extraTurns;  // ours turns where the reference does not
    // Card CAGE3: the turns' time: seconds taken, and what the time limit left unmeasured (said, never silently dropped).
    double turnsSeconds = 0;
    std::vector<std::string> turnsNotMeasured;
    int smallPartsDropped = 0;
    // Card CAGE3: the structure drawings (ours and the reference's), when asked for.
    struct Section {
        double at = 0;
        std::string why;                                 // why a station is there (its outline's turn) or "station sN"
        std::vector<std::vector<ON_3dPoint>> loops;      // the section's cut, as polylines
        ON_3dPoint centre;                               // the middle of the cut's box
        double across = 0, up = 0;                       // half its width and height (the centre cross's arms)
    };
    struct Drawing {
        std::string who;                                 // "ours" or "reference"
        ON_3dPoint axis0, axis1;                         // the length's axis through the middle
        std::vector<Section> sections;
        std::vector<std::vector<ON_3dPoint>> turnLines;  // the turns' lines (ours: its creases, tight pairs and named loops)
        std::vector<std::array<ON_3dPoint, 3>> tris;     // the surface (its outline is found in each view)
        std::vector<double> otherStations;               // the other drawing's stations (ticks on this axis: do they line up?)
        int lengthAxis = 0;
    };
    std::vector<Drawing> drawings;
};

LikenessResult measureLikeness(const Document& doc, const LikenessRequest& req);

// ---- the parts (exposed for tests)

// Line quality of points along a curve (in order; closed: the last joins the first); normal: the plane the signed
// curvature is taken in (null: the points' best plane).
LineQuality lineQuality(const std::vector<ON_3dPoint>& pts, bool closed = false, const ON_3dVector* normal = nullptr);
// Two lines compared (both resampled by length; ref reversed when it runs the other way).
LineCompare compareLines(const std::vector<ON_3dPoint>& ours, const std::vector<ON_3dPoint>& ref, const ON_3dVector* normal = nullptr);

// Triangles in 3D (a's points), for turns. Card CAGE3: `grid` (made by indexTriSoup) lists the triangles by cell, so a
// section through a point reads only the triangles near it.
struct TriSoupGrid {
    double cell = 1;
    ON_3dPoint origin;
    int nx = 1, ny = 1, nz = 1;
    std::vector<std::vector<int>> cells;
};
struct TriSoup {
    std::vector<std::array<ON_3dPoint, 3>> tris;
    ON_BoundingBox box;
    std::shared_ptr<const TriSoupGrid> grid;
};
// The soup's triangles by cell (about `perSide` cells along its longest side).
void indexTriSoup(TriSoup& s, int perSide = 40);
// Card CAGE3: the soup without its small separate parts (a badge, a lamp lens, a number plate on a low-poly model): the
// pieces (triangles joined by shared points) whose box's middle extent is under `share` of the whole's diagonal and
// whose diagonal is under 4 x that. `dropped` counts the pieces left out.
TriSoup withoutSmallParts(const TriSoup& s, double share, int* dropped = nullptr);
TriSoup triSoupOf(const Document& doc, const std::vector<ObjectId>& ids, int want = 20000);
// The surface's turn across a line at `p` running along `t`: the section square to t through p, its turning near p.
struct TurnSection {
    bool ok = false;
    double angle = 0;     // radians, absolute
    double radius = 0;
    ON_3dPoint centre;    // the middle of the turn
    ON_3dVector normal;   // the surface's mean normal there (outward guess: away from the soup's centre)
    double distance = 0;  // how far the section's nearest point was from p
};
TurnSection turnAcross(const TriSoup& s, const ON_3dPoint& p, const ON_3dVector& t, double window);
// Card CAGE3: seconds > 0 a time limit: the feature lines not measured by then are counted in `unmeasured`.
std::vector<TurnInfo> findTurns(const TriSoup& s, int maxTurns, double seconds = 0, int* unmeasured = nullptr);

// The lines and the turns of a measuring (LikenessLines.cpp, LikenessTurns.cpp), called by measureLikeness.
void likenessLines(const Document& doc, const LikenessRequest& req, const std::vector<LikenessView>& views, int lengthAxis, LikenessResult& r);
void likenessTurns(const Document& doc, const LikenessRequest& req, const TriSoup& ours, const TriSoup& ref, LikenessResult& r);
// Card CAGE3: the structure drawings (LikenessDrawing.cpp): ours and the reference as an axis, sections at the stations
// (ours: its cage's, else where its outline turns; the reference's: where its outline turns, or drawing_stations), the
// turn lines and the surface for the outline. Uses the turns when they were measured.
void likenessDrawings(const Document& doc, const LikenessRequest& req, const TriSoup& ours, const TriSoup& ref, LikenessResult& r);

// One line of text per view, landmark, line and turn, for the check's summary.
std::string likenessSummary(const LikenessResult& r);

}  // namespace dn

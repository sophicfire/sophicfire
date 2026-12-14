// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39G1 (docs/commands/batch39_plan.md): the object's silhouette on a reference image, read better than "differs
// from the one background colour", and how well a model's silhouette matches it.
//
// What went wrong before (39F's rescoring): a viewport's backdrop is not one colour (the grid's floor is a shade
// darker, its lines darker still, the world axes red and green), so the one background colour got a wide tolerance,
// and a lit surface close to the backdrop read as background: on a revolved body only the dark seam lines were left
// on its lit side, and they were taken for its outline; the red X axis touching the object was taken into its box.
//
// Now: the background is every colour common round the border (each with its own small spread), a pixel is the
// object's when it is far from all of them; thin lines (an axis, a grid line, under 5 px across) are opened away;
// holes inside it that only come near the backdrop's colour (shading passing through it, gaps between seams) are
// filled, those of the backdrop's own colour (a ring's hole) left open; the largest piece left is the object.
// Still no image recognition: on a plain backdrop only.
//
// No Qt.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/ImageMeasure.h"

namespace dn {

// The colours round the image's border (each a cluster: its mean and how far its own pixels spread), those with at
// least 2% of the border.
struct BackdropColour {
    std::uint32_t colour = 0;
    double share = 0, spread = 0;
};
std::vector<BackdropColour> backdropColours(const RgbImage& img);
// How far a pixel is from the backdrop (the nearest of its colours, less that colour's own spread): > 0 the object.
// A tinted backdrop's own shades (the same tint a little lighter or darker: a grid's floor inside the view, its lines)
// are the backdrop too (0); a pixel of another tint (a neutral grey surface lit to nearly the backdrop's brightness) is
// not, however close.
double backdropDistance(const std::vector<BackdropColour>& backdrop, std::uint32_t pixel);

// The object on the image: a mask over the whole image (1: its pixels), its box and pixel count.
struct ObjectMask {
    int width = 0, height = 0;
    std::vector<unsigned char> mask;
    PixelBox box;
    int pixels = 0;
    int thinDropped = 0;   // pixels of thin lines touching it left out (an axis, grid lines)
    int holesFilled = 0;   // pixels inside it near the backdrop's colours taken in (shading through it, seams' gaps)
    int nearBackdrop = 0;  // its pixels the one-colour test (isForeground) calls background: a low-contrast surface
    bool lineDrawing = false;  // only thin lines differ (a line drawing): those kept, their inside filled
    bool empty() const { return pixels <= 0; }
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height && mask[size_t(y) * size_t(width) + size_t(x)]; }
};
struct ObjectMaskOptions {
    int thin = 2;           // lines up to 2 x thin across are left out (0: none)
    double holeShare = 0.5;  // a hole is the backdrop showing through (left open) when this share of it is a backdrop colour
    double tight = 9;       // a pixel this far (RGB) beyond the nearest backdrop colour's spread is the object's
    // Card CAGE5: renders of a shaded wireframe on a light backdrop (a base mesh's picture). shadows: a cast shadow
    // (neutral, a little darker than the backdrop, smooth, no lines in it) is the backdrop's. wireCells: a hole
    // walled in by thin lines (a cell of the wireframe whose shading passes through the backdrop's colour) is the
    // object's, not the backdrop showing through.
    bool shadows = false;
    bool wireCells = false;
};
ObjectMask objectMask(const RgbImage& img, const std::optional<PixelBox>& clip = std::nullopt, const ObjectMaskOptions& o = {});

// Where a mask covers the line a -> b (pixels from a), the runs at least minRun long.
std::vector<Span> maskSpans(const ObjectMask& m, const ON_2dPoint& a, const ON_2dPoint& b, double minRun = 0);

// A filled triangle on a mask of w x h (the pixels whose centres are inside, and its corners' pixels).
void fillMaskTriangle(std::vector<unsigned char>& m, int w, int h, const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c);

// Two silhouettes of the same size compared (the same camera: a 2D comparison, not 3D): intersection over union, the
// share of the union only one of them covers, and the largest deviation: the pixel of one farthest from the other.
struct OutlineMatch {
    bool ok = false;
    double iou = 0;
    double onlyImage = 0, onlyModel = 0;  // shares of the union
    int imagePixels = 0, modelPixels = 0;
    double worst = 0;                 // pixels
    ON_2dPoint worstAt;               // where (pixels)
    bool worstImageBeyond = false;    // true: the image reaches beyond the model there; false: the model beyond the image
    double meanOff = 0;               // the outlines' mean distance apart (pixels; both ways)
};
OutlineMatch compareOutlines(const std::vector<unsigned char>& model, const std::vector<unsigned char>& image, int w, int h);

// ---- Card 39H1: where two silhouettes differ, piece by piece (ImageSilhouette.cpp). The pixels only one of them
// covers, in connected pieces; a piece counts when it reaches at least minReach px beyond the other silhouette (the
// drawn outline line's own pixel or two along every edge left out) and has minPixels; the largest first, at most
// maxCount (pixels within 1.5 px of the other outline are no piece's). imageOnly: the image's silhouette covers it and the model's does not (the model is short there).
struct MismatchRegion {
    bool imageOnly = true;
    PixelBox box;
    int pixels = 0;
    ON_2dPoint centroid;
    double reach = 0;    // how far it reaches beyond the other silhouette (pixels): the part's missing / extra length
    ON_2dPoint reachAt;  // where
};
std::vector<MismatchRegion> mismatchRegions(const std::vector<unsigned char>& model, const std::vector<unsigned char>& image, int w, int h,
                                            int maxCount = 5, double minReach = 2.5, int minPixels = 12);
// Each pixel's distance (pixels, chamfer) to the nearest set pixel of a mask of w x h.
std::vector<float> distanceToMask(const std::vector<unsigned char>& mask, int w, int h);

// ---- Card 39H1: reading the image before modelling (ImageWidths.cpp). Still no recognition: the object's mask
// (objectMask) and the luminance along a line, sampled every quarter pixel (a local zoom: bilinear between pixels).

// Luminance (0..255) at a point of the image (pixel centres at +0.5), bilinear.
double lumaAt(const RgbImage& img, double x, double y);
// A drawn edge: where along a line (pixels from its start) and the dark line's width (0: no line found, a plain step).
struct DrawnEdge {
    double at = 0;
    double lineWidth = 0;
    bool line = false;
};
// Coming from outside an object at `from` (its mask's edge) inward along `dir` (unit): the dark outline line drawn
// there (darker than 45% of the backdrop's luminance), starting within `startWithin` px of `from` and ending before
// `maxIn` (a dark object, no line inside it: nothing). `at` is the line's middle (its darkness's centroid): the true
// edge, where a mask's edge lies half the line's width outside it.
std::optional<DrawnEdge> edgeFromOutside(const RgbImage& img, const ON_2dPoint& from, const ON_2dVector& dir, double maxIn, double backLuma,
                                         double startWithin = 3);
// The edge nearest `p` along `dir` within +-radius: a dark line's middle when one is there (the nearest), else the
// strongest step in luminance (nearer ones preferred). `at`: signed pixels from p along dir.
std::optional<DrawnEdge> snapEdge(const RgbImage& img, const ON_2dPoint& p, const ON_2dVector& dir, double radius, double backLuma);
// Card 39J1: snapEdge for one end `p` of a measured segment (to `other`: a thin tube's or rod's width), held to the
// edges that cross the segment: looked for only on the segment's own line, from `radius` outside the end to 45% of
// the way in toward the other end (no more than radius: so the near side's end never takes the far side's line); the
// edge must run across the line: found again on two lines beside it (`side` px each way), its slant from square to
// the segment at most maxTiltDeg (a seam or an isocurve running along the segment is no edge for it); and it must
// bound what the segment's middle lies on: the object (or, for a gap, the backdrop) on its inner side; the object's
// outline (the backdrop outside) before a line inside it. Nothing that passes: no edge, `why` says what was there,
// and the end is kept where it was given. The edge's `at` is along the unit direction from p toward other.
struct SnapAcross {
    std::optional<DrawnEdge> edge;
    double tiltDeg = 0;  // the edge's slant from square to the segment
    int rejected = 0;    // edges near the end left out (slanted, not found beside the line, or bounding something else)
    bool outline = false;  // the edge found is the object's outline (the backdrop on its outer side)
    std::string why;     // when nothing was taken
};
SnapAcross snapEdgeAcross(const RgbImage& img, const ON_2dPoint& p, const ON_2dPoint& other, double radius, double maxTiltDeg = 35, double side = 1.5);

// The object's width across an axis at positions along it (pixels from `base` along the unit `dir`), read on the mask
// (its outer edges on the line square to the axis) and, with lineCorrect, taken in to the middles of the outline lines
// drawn there (half a line's width each side, which a thin rod's width otherwise gains).
struct ImageWidth {
    double at = 0;
    bool found = false;
    ON_2dPoint left, right;             // the edges, image pixels (left: on the -normal side; normal = dir turned +90 deg on the image)
    double width = 0, rawWidth = 0;     // pixels: corrected; the mask's outer edges
    double lineLeft = 0, lineRight = 0; // the outline lines' widths found there (0: none)
    double err = 0;                     // the width's uncertainty, +- pixels
    double centreOff = 0;               // the middle's offset from the axis along the normal (pixels)
    int pieces = 0;                     // runs the line crosses (outer edges taken)
};
std::vector<ImageWidth> widthsAcross(const RgbImage& img, const ObjectMask& m, const ON_2dPoint& base, const ON_2dVector& dir,
                                     const std::vector<double>& at, double backLuma, bool lineCorrect = true);
// The mask's extent along `dir` from `base`: the smallest and largest (p - base).dir over its pixels (their far sides).
std::pair<double, double> maskExtentAlong(const ObjectMask& m, const ON_2dPoint& base, const ON_2dVector& dir);
// The backdrop's luminance (its most common colour round the border).
double backdropLuma(const RgbImage& img);

// An ellipse whose centre is held on a line of the image (p0 + s dir, dir unit): a rim, a step or a bowl's mouth of a
// body turned about that axis. Seeded by fitEllipseRobust (seedMiddle as there), points far off dropped as there.
// `along`: s, the centre's place on the line (pixels from p0).
std::optional<Ellipse2d> fitEllipseCentreOn(const std::vector<ON_2dPoint>& pts, const ON_2dPoint& p0, const ON_2dVector& dir, double* along,
                                            double* rms = nullptr, int* used = nullptr, double seedMiddle = 0);
// A circle square to a model axis with its centre on it (origin + h axis, radius r), drawn by `project` (model point
// to image pixel), fitted to points of the image: its height h and radius r. h0, r0 a start (r0 <= 0: worked out).
struct AxisCircle {
    double h = 0, r = 0, rms = 0;
    int used = 0;
};
std::optional<AxisCircle> fitCircleOnAxis(const std::vector<ON_2dPoint>& pts, const std::function<ON_2dPoint(const ON_3dPoint&)>& project,
                                          const ON_3dPoint& origin, const ON_3dVector& axis, std::optional<double> h0 = std::nullopt,
                                          double r0 = 0, double seedMiddle = 0);  // seedMiddle: as fitEllipseRobust's, for the start

}  // namespace dn

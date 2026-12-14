// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39B1 (docs/commands/batch39_plan.md): measuring on a reference image, for MCP's reference_image op=measure and
// op=guess and view_proportions sections=. The image is fitted into a view the way a screen-fixed background bitmap
// is (ViewImages' fittedRect); with the view's camera matched to the image, an image pixel is a ray of the view.
//
// DNURBS still does no image recognition: what it reads of the pixels is only where the image differs from its
// background (the colour most common round its border), along a line or in a box: an object's silhouette on a plain
// backdrop. The client reads everything else and can give the edges itself.
//
// No Qt: the window hands the pixels (RgbImage) and its rays.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// An image's pixels, 0xRRGGBB, rows from the top.
struct RgbImage {
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;
    std::uint32_t at(int x, int y) const { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
    bool empty() const { return width <= 0 || height <= 0 || pixels.size() != size_t(width) * size_t(height); }
};

// The image fitted into a view of vw x vh (as fittedRect): view = origin + scale * image.
struct ImageFit {
    double x0 = 0, y0 = 0, scale = 1;
    static ImageFit of(double imageWidth, double imageHeight, double viewWidth, double viewHeight);
    ON_2dPoint toView(const ON_2dPoint& p) const { return ON_2dPoint(x0 + scale * p.x, y0 + scale * p.y); }
    ON_2dPoint toImage(const ON_2dPoint& p) const { return ON_2dPoint((p.x - x0) / scale, (p.y - y0) / scale); }
};

// The image's background: the colour most common on its border (in steps of 16 a channel), and how far (0..441, RGB
// distance) a pixel may be from it and still count as background.
struct ImageBackground {
    std::uint32_t colour = 0xffffff;
    double tolerance = 40;
    double share = 0;  // the share of the border in that colour (low: no plain backdrop, reading it is unreliable)
};
ImageBackground imageBackground(const RgbImage& img);
bool isForeground(const RgbImage& img, const ImageBackground& bg, int x, int y);

// An interval along a line, in pixels from its start.
struct Span {
    double from = 0, to = 0;
    double length() const { return to - from; }
};
// The intervals' union, those closer than `join` merged.
std::vector<Span> mergeSpans(std::vector<Span> spans, double join = 0);

// A box: left, top, right, bottom (pixels).
struct PixelBox {
    double left = 0, top = 0, right = 0, bottom = 0;
    bool contains(double x, double y) const { return x >= left && x <= right && y >= top && y <= bottom; }
};

// Where the image differs from its background along the line a -> b (image pixels): runs at least `minRun` long (a
// thin grid line or noise left out), only inside `clip` when given. Pixels from a.
std::vector<Span> foregroundSpans(const RgbImage& img, const ImageBackground& bg, const ON_2dPoint& a, const ON_2dPoint& b,
                                  const std::optional<PixelBox>& clip = std::nullopt, double minRun = 2.5,
                                  const std::vector<unsigned char>* only = nullptr);  // only: the pixels of one piece (largestPiece)
// The box round the largest connected piece of what differs from the background (inside `clip`): a label, an axis
// icon or a speck apart from the object left out (a grid line touching it is not: clip it out). Pieces of fewer than
// `minCount` pixels never count. Nothing when the image is all background.
// The largest piece itself: its box, its pixel count and a mask over the whole image (1: its pixels).
struct ImagePiece {
    PixelBox box;
    int pixels = 0;
    std::vector<unsigned char> mask;
};
std::optional<ImagePiece> largestPiece(const RgbImage& img, const ImageBackground& bg, const std::optional<PixelBox>& clip = std::nullopt,
                                       int minCount = 3);
std::optional<PixelBox> foregroundBox(const RgbImage& img, const ImageBackground& bg, const std::optional<PixelBox>& clip = std::nullopt,
                                      int minCount = 3);

// Lengths read with a known one: model units per image pixel from a known length between two points.
std::optional<double> unitsPerPixel(const ON_2dPoint& a, const ON_2dPoint& b, double knownLength);

// ---- Sizes the image hides (card 39B1, sticking point 6): estimates from common proportions, each said to be a
// guess, or worked out from sizes the client knows (then not a guess). Lengths in millimetres, angles in degrees.
// Known keys: span (across the ridge, the gable's width), length, ridge_height, wall_height (to the eaves),
// roof_pitch, storeys, storey_height, width (the seen side), depth, overhang.
struct HiddenSize {
    std::string name;
    double value = 0, low = 0, high = 0;  // the estimate and the usual range (equal when worked out)
    bool guess = true;
    bool angle = false;  // degrees, else millimetres
    std::string how;     // where it comes from
    std::string check;   // how to check it on the image
};
// The names op=guess knows, with a line each.
const std::vector<std::pair<std::string, std::string>>& hiddenSizeNames();
// Each asked name (unknown names: an entry with `how` saying so and value 0).
std::vector<HiddenSize> guessHiddenSizes(const std::vector<std::string>& asked, const std::map<std::string, double>& knownMm);

// ---- Card 39F: ellipses on the image, and the circle or ellipse in space they show. A circle (a wheel's rim, a
// cylinder's top) or an elliptical section seen in perspective is an ellipse on the image; with the view's camera and
// one assumption (the plane it lies on, its plane's normal with something that fixes its depth, or that it is a true
// circle) the ellipse gives its real centre, half axes and orientation.

// An ellipse on the image: centre, half axes a >= b, the angle (radians, from +x toward +y, pixels down) of a's axis.
struct Ellipse2d {
    double cx = 0, cy = 0, a = 0, b = 0, angle = 0;
    ON_2dPoint at(double t) const;  // the point at parameter t (radians)
};
// The ellipse through points (5 or more; a+c=1 conic fitted, then refined on the points' distances). Nothing when
// they do not make an ellipse. `rms`: the points' distance to it, root mean square (their units).
std::optional<Ellipse2d> fitEllipse(const std::vector<ON_2dPoint>& pts, double* rms = nullptr);
// The same, dropping points far from it (a silhouette's straight sides, a speck) and fitting again: those within
// max(minKeep, 2.5 x the spread) stay. `used`: how many stayed.
std::optional<Ellipse2d> fitEllipseRobust(const std::vector<ON_2dPoint>& pts, double* rms = nullptr, int* used = nullptr, double minKeep = 1.0,
                                         double seedMiddle = 0);  // seedMiddle: first fitted to that middle share of the points (in order)

// The outline of the largest piece that differs from the background inside `clip` (its holes filled), on the edge
// between it and the background (pixel units, half a pixel out from the pixels' centres): all of it, or only the side
// seen from one direction (top: each column's highest point; bottom, left, right alike).
enum class OutlineSide { All, Top, Bottom, Left, Right };
std::vector<ON_2dPoint> pieceOutline(const RgbImage& img, const ImageBackground& bg, const std::optional<PixelBox>& clip, OutlineSide side);

// An ellipse (or circle) in space.
struct SpaceEllipse {
    ON_3dPoint centre;
    ON_3dVector normal, major, minor;  // unit: the plane's normal, a's direction, b's
    double a = 0, b = 0;               // half axes, a >= b
    // Half its extent along a direction (unit or not, projected onto the plane).
    double halfExtent(const ON_3dVector& dir) const;
    // Its lowest point along `dir` (the smallest dir . x).
    double lowest(const ON_3dVector& dir) const;
};
// An image pixel's ray (from the camera into the scene).
using PixelRay = std::function<ON_Line(const ON_2dPoint&)>;
// The image ellipse carried onto a plane along the rays (a conic stays a conic): its shape there.
std::optional<SpaceEllipse> ellipseOnPlane(const Ellipse2d& img, const PixelRay& ray, const ON_Plane& plane);
// The plane offsets along `normal` that put the carried ellipse where `rule` (on a plane offset d, the ellipse there:
// the value wanted, 0) says: a few secant steps from d0; the offset found, or nothing.
std::optional<double> solvePlaneOffset(const Ellipse2d& img, const PixelRay& ray, const ON_3dVector& normal, double d0,
                                       const std::function<std::optional<double>(const SpaceEllipse&)>& rule);
// The normals of the planes that cut the camera's cone through the ellipse in a circle: two in general (one image
// ellipse fits two tilts, mirror images about the line of sight), one when seen square. Each with how round the cut
// is (b / a, 1 a circle). The planes are taken through `through`.
// The same ellipse moved along `dir` (a cylinder's, a wheel's or a drum's other rim): the offset in -range..range at
// which the solid between the two (convex: the hull of both drawings, `project`: model point to image pixel) best
// fits `pts`, the solid's outline read `inset` pixels outside it (the drawn edge line). `matched`: the points within
// 2 px of it; `rms` theirs.
struct ShiftFit {
    double offset = 0, rms = 0;
    int matched = 0;
};
std::optional<ShiftFit> fitShiftAlong(const SpaceEllipse& s, const ON_3dVector& dir, const std::vector<ON_2dPoint>& pts,
                                      const std::function<ON_2dPoint(const ON_3dPoint&)>& project, double range, double inset = 0);
struct CircleNormal {
    ON_3dVector normal;
    double roundness = 0;
};
std::vector<CircleNormal> circleNormals(const Ellipse2d& img, const PixelRay& ray, const ON_3dPoint& through);

// ---- Card 39G2: a length along a known direction (src/core/ImageMeasureAlong.cpp).
// A segment of the image measured on a plane facing the camera gives its length across the view: an edge that runs
// at a slant to the image (a plate's thickness along z seen from above, a height seen from below) comes out shortened
// by the cosine of that slant (6 mm read as 4.2 at 45 degrees). Knowing its direction, the length is exact: from the
// point `from` (where the segment's first end lands), the point on the line along `dir` that the second end's ray
// passes closest to. `along`: the signed length (model units, along `dir`); `miss`: how far the ray passes from
// that line (0 when the segment on the image runs exactly that way). Nothing when the ray runs along the line.
struct AlongLength {
    double along = 0, miss = 0;
};
std::optional<AlongLength> lengthAlong(const ON_3dPoint& from, const ON_3dVector& dir, const ON_Line& ray);
// The angle (degrees, 0..90) between a segment on the image and a direction there (both in pixels; the direction's
// sign does not count). 90 when either is a point.
double imageAngleDeg(const ON_2dVector& segment, const ON_2dVector& direction);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): checking a level of the model against a reference image.
// The AI client measures ratios on the image itself (DNURBS does no image recognition); this measures the same ratios
// on the model as one viewport shows it: each part's projected outline (its silhouette, from its display mesh), its
// box in the view, its share of the whole, the gaps between parts, and how symmetric the whole is about its vertical
// middle. Ratios written as "body.h/whole.h" are compared with the ones the client measured.
// Also the camera a two-point perspective photo was taken with, from its two vanishing points.
//
// No Qt: the window hands its viewport's projection (Projector) and size; tests use their own projection.

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/Picking.h"
#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

struct ProportionPartSpec {
    std::string label;  // its name, or "#id"
    std::vector<ObjectId> ids;
};
// The parts measured when none are named: the visible objects of the model with faces (surfaces, polysurfaces,
// extrusions, meshes, SubD; pictures left out; curves too with `curves`), objects of the same name as one part, an
// unnamed one as "#id".
std::vector<ProportionPartSpec> defaultProportionParts(const Document& doc, bool curves = false);

struct ProjectedPart {
    std::string label;
    std::vector<ObjectId> ids;
    bool shown = false;                             // some of it in front of the camera
    double left = 0, top = 0, right = 0, bottom = 0;  // its box in the view, pixels from the top left
    double area = 0;                                // its silhouette's area, pixels squared
    double width() const { return right - left; }
    double height() const { return bottom - top; }
};

struct ViewProportions {
    double viewWidth = 0, viewHeight = 0;
    std::vector<ProjectedPart> parts;
    ProjectedPart whole;  // all of them
    // The whole silhouette against its mirror image about the whole's vertical middle: the share that matches (1:
    // symmetric) and the height (fraction of the whole's, from its top) where they differ most.
    double symmetry = 1, symmetryWorst = 0;
    struct Gap {
        size_t a = 0, b = 0;
        double pixels = 0;     // between the nearest points of the two silhouettes (0: touching or overlapping)
        bool overlap = false;  // their silhouettes overlap in this view
    };
    std::vector<Gap> gaps;
    double cell = 1;  // the size, pixels, of the grid the silhouettes were drawn on (the accuracy)
};

ViewProportions measureViewProportions(const Document& doc, const Projector& project, double viewWidth, double viewHeight,
                                       const std::vector<ProportionPartSpec>& parts);

// A ratio of the measured view: "A/B", each side a part's (or "whole"'s) w, h, cx, cy, left, right, top, bottom or area
// ("body.h/whole.h"), or gap(a,b) (pixels between the two silhouettes); "symmetry" alone. Nothing, with `why`, when it
// cannot be read.
std::optional<double> viewRatio(const ViewProportions& v, const std::string& expr, std::string* why);
struct RatioCompare {
    std::string expr, error;
    double want = 0, got = 0, off = 0;  // off: (got - want) / want (want 0: got itself)
    bool ok = false;
};
// Each wanted ratio against the measured one, within `tol` (a fraction: 0.05 is 5%; for a wanted 0, got within tol).
std::vector<RatioCompare> compareViewRatios(const ViewProportions& v, const std::vector<std::pair<std::string, double>>& wanted, double tol);

// Card 37D: the same read-out of the reference image itself, from the parts' boxes the client reads on it (pixels from
// the image's top left; each from two opposite corners or more points round the part, the box round them); "whole"
// the whole object's box, else the boxes' union. Areas are the boxes'; gaps those between the boxes.
struct ImagePartBox {
    std::string label;
    double left = 0, top = 0, right = 0, bottom = 0;
};
ViewProportions imageProportions(const std::vector<ImagePartBox>& boxes);
// The ratios worth comparing between an image's read-out and the model's: whole.w/whole.h, and for each part in both
// (by label, any case) its w/whole.h, h/whole.h, cx/whole.w and cy/whole.h.
std::vector<std::string> sharedRatios(const ViewProportions& image, const ViewProportions& model);

// Card 37D: a round object's camera tilt from one horizontal circle's ellipse in the image: looking down asin(minor /
// major) degrees at that circle (0: seen edge on, 90: from straight above). Nothing for axes that are not > 0.
std::optional<double> tiltFromEllipse(double axisA, double axisB);

// The read-out as text: `view` its name, `unitsPerPixel` model units per pixel on the view plane (parallel views; 0:
// not told).
std::string viewProportionsText(const ViewProportions& v, const std::vector<RatioCompare>& compared, const std::string& view,
                                double unitsPerPixel = 0);

// ---- Card 39B1: the model's silhouette along a line of the view, and its cut by a plane.
// Where the parts' display meshes (curves: their points) cover the line a -> b of the view (pixels, as `project`
// gives them): intervals in pixels from a, merged.
struct SilhouetteSpan {
    double from = 0, to = 0;
};
std::vector<SilhouetteSpan> silhouetteSpans(const Document& doc, const Projector& project, const std::vector<ObjectId>& ids,
                                            const ON_2dPoint& a, const ON_2dPoint& b);
// Card 39G1: the objects' silhouette drawn on a mask of w x h (1: covered), each point placed by `toPixel` (NaN:
// behind the camera); for comparing with an image's silhouette under the same camera (ImageSilhouette's
// compareOutlines).
std::vector<unsigned char> silhouetteMask(const Document& doc, const std::function<ON_2dPoint(const ON_3dPoint&)>& toPixel,
                                          const std::vector<ObjectId>& ids, int w, int h);
// The box round where the objects' display meshes cross `plane` (their section there); nothing when they do not reach it.
std::optional<ON_BoundingBox> sectionBox(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane);
// The points of that section, for its extent along a direction.
std::vector<ON_3dPoint> sectionPoints(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane);

// ---- A photo's camera from two vanishing points (pixels from the top left of an image of imageWidth x imageHeight),
// those of two square horizontal directions (a building's two walls). `level`: verticals stay vertical in the photo
// (two-point perspective): the camera looks level and the horizon's height is the lens shift. The lens is told for a
// viewport of viewWidth x viewHeight with the photo fitted in it (as BackgroundBitmap fits one fixed to the screen).
// Card 36B: `third`, the vertical direction's vanishing point (three-point perspective: verticals converge), gives the
// principal point too (the three points' orthocentre); `principal` gives it (an off-centre, cropped photo). Without
// either and not level, the principal point is the image's middle; a tilted horizon gives a roll.
struct VanishingCamera {
    bool ok = false;
    std::string why;
    double focal = 0;   // pixels of the image
    double lens = 0;    // 35 mm lens of the viewport (DNURBS's: focal pixels = lens / 12 x half the view's shorter side)
    double yaw = 0;     // degrees from the first direction to the principal ray's, turning toward the second
    double pitch = 0;   // degrees the principal ray looks down (0 with level)
    double roll = 0;    // degrees the camera is turned about its line of sight, as the viewport's roll
    double horizon = 0; // the horizon's height in the image at its middle, fraction from its top
    ON_2dPoint principal = ON_2dPoint::Origin;  // pixels
    bool threePoint = false, principalGiven = false, principalEstimated = false;
    double offCentre = 0;      // degrees between the principal ray and the ray through the image's middle
    double verticalCheck = 0;  // three-point: degrees between the third point's direction and the vertical worked out
    ON_3dVector look = ON_3dVector::ZeroVector;  // the ray through the image's middle in (first, second, Z) (unit)
};
VanishingCamera cameraFromVanishingPoints(const ON_2dPoint& first, const ON_2dPoint& second, double imageWidth, double imageHeight,
                                          bool level, double viewWidth, double viewHeight, const ON_2dPoint* third = nullptr,
                                          const ON_2dPoint* principal = nullptr);
// The camera's direction in the model (through the image's middle), the first direction being `firstAxis` (horizontal;
// the second is it turned 90 degrees counterclockwise seen from above).
ON_3dVector vanishingViewDirection(const VanishingCamera& c, const ON_3dVector& firstAxis);

}  // namespace dn

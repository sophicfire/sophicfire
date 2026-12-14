// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39Z (docs/commands/batch39_plan.md): a photo's camera from pairs of points: model points [x, y, z] and the pixels
// where the photo shows them (from its top left). For objects with no straight lines or circles to read vanishing points
// or ellipses from (a sculpted chair): four or more pairs give the eye, the direction, the tilt and the lens; with the lens
// known, three are enough. A pinhole camera looking through the photo's middle (as the viewport's camera does: no lens
// shift), square pixels. Solved by least squares on the pixels (Levenberg-Marquardt from many starting directions);
// the answer says how far each pair's pixel is from where the camera puts its point (RMS and the worst).
//
// The lens is told as the viewport's (ViewProportions' cameraFromVanishingPoints uses the same): with the photo fitted in a
// view of viewWidth x viewHeight (as reference_image op=place fits one fixed to the screen), the view's focal length in
// pixels is lens / 24 x the view's shorter side; the photo's focal length in its own pixels is that over the scale the
// photo is drawn at.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct PointPairCamera {
    bool ok = false;
    std::string why;
    ON_3dPoint eye = ON_3dPoint::UnsetPoint;
    ON_3dPoint target = ON_3dPoint::UnsetPoint;  // on the line of sight, as far as the points' middle
    ON_3dVector direction = ON_3dVector::ZeroVector, up = ON_3dVector::ZeroVector;  // unit
    double focal = 0;     // pixels of the photo
    double lens = 0;      // the viewport's lens (see above)
    double roll = 0;      // degrees about the line of sight, as the viewport's roll (0: the model's z looks up)
    double angleWide = 0, angleHigh = 0;  // degrees the photo spans across and up
    double rms = 0;       // pixels of the photo
    double worst = 0;
    int worstPair = -1;
    std::vector<double> misses;  // each pair's miss, pixels
};

// `lens`: when given (the viewport's lens), only the place and direction are solved.
PointPairCamera cameraFromPointPairs(const std::vector<ON_3dPoint>& model, const std::vector<ON_2dPoint>& pixels, double imageWidth,
                                     double imageHeight, double viewWidth, double viewHeight, std::optional<double> lens = std::nullopt);

// Where a camera puts a model point on the photo (pixels from its top left); for checking and tests.
ON_2dPoint projectToPhoto(const ON_3dPoint& eye, const ON_3dVector& direction, const ON_3dVector& up, double focal, double imageWidth,
                          double imageHeight, const ON_3dPoint& p);

// The viewport's lens for a photo focal length (pixels of the photo) and back.
double lensForPhotoFocal(double focal, double imageWidth, double imageHeight, double viewWidth, double viewHeight);
double photoFocalForLens(double lens, double imageWidth, double imageHeight, double viewWidth, double viewHeight);

}  // namespace dn

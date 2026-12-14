// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Zooming a view to objects (ZoomExtents, ZoomSelected; docs/commands/zoom_extents.md): which box to
// show, and the view settings that fit it.

#include "core/Document.h"

namespace dn {

// The box of the objects on shown layers (locked ones count), or of the selected ones only. Invalid
// when there are none.
ON_BoundingBox zoomBox(const Document& doc, bool selectedOnly);

// Boxes smaller than this (model units) are shown at this size, so a tiny object is not magnified
// without end.
constexpr double kMinZoomSize = 1.0;
// The share of the view the box fills (the rest is margin all round).
constexpr double kZoomFill = 0.9;

// An orthographic view looking down `plane`'s normal, drawn as screen = middle + pan + scale * (x, -y)
// in the plane's axes: the scale (pixels per unit) and pan (pixels) that fit `box` in w x h pixels.
struct OrthoFit {
    double scale = 1;
    double panX = 0, panY = 0;
};
OrthoFit fitOrtho(const ON_BoundingBox& box, const ON_Plane& plane, double w, double h);

// A perspective camera with these unit axes and focal length (pixels) keeps its direction: the target
// (the point it looks at, centred on screen) and distance that fit `box` in w x h pixels.
struct PerspectiveFit {
    ON_3dPoint target;
    double distance = 1;
};
PerspectiveFit fitPerspective(const ON_BoundingBox& box, const ON_3dVector& forward, const ON_3dVector& right,
                              const ON_3dVector& up, double focal, double w, double h);

}  // namespace dn

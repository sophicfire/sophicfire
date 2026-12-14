// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Linear dimensions (docs/commands/dim_linear.md): made from points, measured, and laid out for drawing: the dimension
// line, extension lines, arrows and the number. Kept as openNURBS linear dimensions, so they go to and from 3dm files
// as dimensions Rhino can edit.

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// DNURBS's own dimension style (text and arrows 2.5 model units high, 2 decimal places, no unit shown), with a fixed id.
const ON_DimStyle& defaultDimStyle();
// The styles a new document starts with (docs/commands/annotation_styles.md): DNURBS's own (millimetres, 2 decimal
// places), millimetres in whole numbers, and inches in fractions; fixed ids.
std::vector<std::shared_ptr<const ON_DimStyle>> standardAnnotationStyles();
// The model's unit, for numbers shown in another unit (a style showing inches in a millimetre model); millimetres unless
// set. The window sets it from the document before drawing.
void setDimensionModelUnits(ON::LengthUnitSystem units);
// A length as a style shows it: its unit, length factor, decimal places or fraction, zero suppression, prefix and suffix.
std::string formatDimensionLength(double length, const ON_DimStyle& style);

enum class DimKind {
    Auto,        // horizontal or vertical (in the construction plane), whichever way the dimension line is pulled
    Horizontal,  // along the construction plane's x
    Vertical,    // along its y
    Aligned,     // along the line between the two points
};

// The dimension between `p1` and `p2` with its line through `linePoint`, in `cplane` (points are taken onto it). For
// Auto and Aligned, points running mostly along the plane's normal (a height) give an upright dimension instead, standing
// out from them along heightSide, as far as `linePoint` lies that way, measuring their true distance (see isHeight).
// Null when the points make no length in that direction.
std::unique_ptr<ON_DimLinear> makeLinearDimension(DimKind kind, const ON_Plane& cplane, const ON_3dPoint& p1,
                                                  const ON_3dPoint& p2, const ON_3dPoint& linePoint);
// Whether the two points lie more one above the other (along the plane's normal) than apart in the plane.
bool isHeight(const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2);
// A height's dimension stands out from the points along this: the construction plane's x or y (either way) nearest
// the line point's direction from them (with no direction, -x).
ON_3dVector heightSide(const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2, const ON_3dPoint& linePoint);
// Which way Auto goes for these points: Horizontal or Vertical.
DimKind autoDirection(const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2, const ON_3dPoint& linePoint);

// The number shown: the measurement with the style's decimal places.
std::string dimensionText(const ON_DimLinear& d, const ON_DimStyle& style);

struct DimDrawing {
    std::vector<std::vector<ON_3dPoint>> lines;       // the dimension line and the two extension lines
    std::vector<std::array<ON_3dPoint, 3>> arrows;    // filled triangles: tip first
    std::string text;
    ON_3dPoint textCenter;                            // the middle of the number
    ON_3dPoint lineMiddle;                            // the middle of the dimension line (the number sits above it)
    ON_3dVector textX, textY;                         // its reading direction and up, unit
    double textHeight = 2.5;
    double textWidth = 0;                             // about (for picking: the box round the number)
    // Text and leaders (Annotation.h): the words may have several lines ('\n'), `blockHeight` tall from the first
    // line's top to the last one's foot; `textAlign` says which edge of the block `textCenter` is on across the
    // reading direction (-1 left, 0 middle, 1 right), and the words are drawn as written (`keepAsWritten`: never
    // turned round to read from the other side, as a dimension's number is).
    double blockHeight = 0;
    int textAlign = 0;
    bool keepAsWritten = false;
    // docs/commands/annotation_styles.md: each arrow's kind (ON_Arrowhead::arrow_type, as a number; none given: solid
    // triangles), and the font family the words are drawn in (empty: the drawing font).
    std::vector<int> arrowKinds;
    std::string fontFamily;
};
// `modelSpaceScaling`: the style's model space scale applies (a file's setting, on unless turned off).
DimDrawing dimensionDrawing(const ON_DimLinear& d, const ON_DimStyle& style, bool modelSpaceScaling = true);

// ---- radius, diameter and angle (docs/commands/dim_radial_angle.md)

// The kinds of dimension DNURBS shows: linear, radial (radius, diameter) and angular; and text and leaders, laid out
// the same way (Annotation.h).
bool isShownDimension(const ON_Geometry& g);
// Any of those laid out for drawing (empty for anything else).
DimDrawing anyDimensionDrawing(const ON_Geometry& g, const ON_DimStyle& style, bool modelSpaceScaling = true);

// The circle a curve has at the point nearest `at`: an arc's or circle's own, otherwise the circle of curvature there.
// False where the curve is straight.
bool circleAt(const ON_Curve& c, const ON_3dPoint& at, ON_Circle& circle);
// A radius (or diameter) dimension of `circle`, its leader pointing out to `linePoint` (taken onto the circle's plane).
std::unique_ptr<ON_DimRadial> makeRadialDimension(bool diameter, const ON_Circle& circle, const ON_3dPoint& linePoint);
// The angle between two lines (each the side of the click on it, `on1` / `on2`), the arc through `arcPoint`: which of the
// angles they make is the one the arc point lies in. Null for parallel lines.
std::unique_ptr<ON_DimAngular> makeAngleDimension(const ON_Line& l1, const ON_3dPoint& on1, const ON_Line& l2, const ON_3dPoint& on2,
                                                  const ON_3dPoint& arcPoint);
// An arc's angle at its centre, the dimension arc through `arcPoint` (or on the arc itself).
std::unique_ptr<ON_DimAngular> makeArcAngleDimension(const ON_Arc& arc, const ON_3dPoint& arcPoint);
// The angle at `vertex` from `p1` to `p2`, the arc through `arcPoint`. Null when the three points lie in a line.
std::unique_ptr<ON_DimAngular> makePointsAngleDimension(const ON_3dPoint& vertex, const ON_3dPoint& p1, const ON_3dPoint& p2,
                                                        const ON_3dPoint& arcPoint);

}  // namespace dn

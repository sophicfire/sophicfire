// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card document_settings (docs/commands/document_settings.md): the file's own settings, as DocumentProperties (File >
// Settings...) shows them. One value for all of them, so the window changes them as one undo step. Each is kept in the
// 3dm where openNURBS has a place for it (units and tolerances, display mesh, annotation scaling, linetype scale, notes,
// earth location), so Rhino reads the same values; the page linetype scale has none and is a DNURBS document string.

#include <string>

#include "core/Meshing.h"
#include "opennurbs.h"

class ONX_Model;

namespace dn {

class Document;

// Where on earth the model is (Shadows takes its sun from it when it is set).
struct EarthLocation {
    bool set = false;
    double latitude = 0;    // degrees north
    double longitude = 0;   // degrees east
    double elevation = 0;   // metres
    double north = 90;      // degrees from the world x axis to north, counterclockwise (90: north is +y)
    // Batch 19, views_windows card (EarthAnchorPoint): the model's point at that place on earth.
    ON_3dPoint modelPoint = ON_3dPoint::Origin;
    bool operator==(const EarthLocation&) const = default;
};

// Batch 20, render_leftovers card (docs/commands/render_leftovers.md, ShowSafeFrame): the frame drawn on the viewports
// round the part a picture of `width` x `height` pixels takes (the largest rectangle of that shape the view holds, in its
// middle). Kept in the 3dm's render settings (safe frame and image size), which Rhino reads.
struct SafeFrame {
    bool on = false;
    bool perspectiveOnly = false;
    int width = 1024, height = 1024;
    bool operator==(const SafeFrame&) const = default;
};
// The frame's rectangle in a view `viewWidth` x `viewHeight` (x, y of its top left corner, width, height).
struct FrameRect {
    double x = 0, y = 0, width = 0, height = 0;
};
FrameRect safeFrameRect(double viewWidth, double viewHeight, int width, int height);
// "16:9" and the like (also "16x9", "1.5"): width over height; 0 when not understood.
double parseAspect(const std::string& text);

// The ones the document had no place for before this card.
struct DocExtras {
    double angleTolerance = 1.0;  // degrees
    int distanceDisplay = 0;      // 0 decimal, 1 fractional, 2 feet and inches
    int displayPrecision = 3;     // decimal places (fractional: 1/2^n)
    DisplayPrecision mesh;        // display mesh precision
    bool layoutSpaceScaling = true;
    double pageLinetypeScale = 1.0;  // the dashes on page layouts, times this
    EarthLocation location;
    SafeFrame safeFrame;  // batch 20, render_leftovers card
    bool operator==(const DocExtras&) const = default;
};

struct DocSettings {
    ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters;
    double absoluteTolerance = 0.001;
    bool modelSpaceScaling = true;
    double linetypeScale = 1.0;  // model linetypes (the Linetypes panel's scale)
    std::string notes;
    bool notesOnOpen = false;
    DocExtras extras;
    bool operator==(const DocSettings&) const = default;
};

// DocumentProperties' OK: the settings in one undo step named "DocumentProperties". When the units change and `scale`,
// every object is scaled to keep its real size (and the absolute tolerance with it, unless it was changed too). Returns
// how many objects were scaled.
int applyDocumentSettings(Document& doc, const DocSettings& s, bool scale);

// The distance display's names, as the window lists them.
const char* distanceDisplayName(int mode);
const char* meshPrecisionName(MeshPrecision p);

// A value's text as the file's distance display shows it (decimal places, or a fraction).
std::string formatDistance(const DocExtras& e, double value);

// Batch 20, render_leftovers card (RenderMeshProperties): a display mesh precision as 3dm render mesh settings (Coarse:
// Rhino's fast mesh, Smooth: its quality mesh, Custom: the given values on the quality mesh), and back.
ON_MeshParameters renderMeshParameters(const DisplayPrecision& p);
DisplayPrecision precisionOfRenderMesh(const ON_MeshParameters& mp);

// Writes / reads the settings the document did not keep before this card (File3dm calls these after the others).
void writeDocSettings(const Document& doc, ONX_Model& model);
void readDocSettings(Document& doc, const ONX_Model& model);

inline constexpr const char* kPageLinetypeScaleKey = "DNURBS.PageLinetypeScale";
inline constexpr const char* kMeshPrecisionKey = "DNURBS.DisplayMeshPrecision";

}  // namespace dn

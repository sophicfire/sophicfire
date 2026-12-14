// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card DWG-A (docs/commands/dwg_import.md): our own DXF reader, written from the published DXF format (group codes), no
// other project's code. ASCII and binary DXF; lines, polylines (bulges as arcs, 2D and 3D, polyface and polygon meshes),
// arcs, circles, ellipses, splines, points, text, blocks (as Sophicfire blocks, nested, scaled, turned), 3D faces, solids,
// hatch boundaries (as curves), dimensions (as the lines they draw), the layer table, entities' own extrusion directions
// (OCS to WCS by the arbitrary axis algorithm) and $INSUNITS. Kinds it does not read are counted and reported.
// A .dwg is converted to DXF first by a converter the user installs (core/DwgConvert.h).

#include <map>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// What one DXF import did, for the report line and for tests.
struct DxfReport {
    std::map<std::string, int> read;     // entity type -> how many were made into objects (or block members)
    std::map<std::string, int> skipped;  // entity type -> how many were left out (a kind not read, or one with no shape)
    int layers = 0;                      // layers in the file's table (or met on entities)
    int newLayers = 0;                   // of those, made new in the model (Import merges by name)
    int blocks = 0;                      // block definitions made (only the ones some INSERT uses)
    int paperSpace = 0;                  // entities on a paper-space layout, left out
    int hidden = 0;                      // objects made hidden (invisible entities, layers off or frozen are layers')
    int insunits = 0;                    // $INSUNITS as in the file (0: none)
    ON::LengthUnitSystem units = ON::LengthUnitSystem::None;  // the file's units (None when it says none)
    double scale = 1;                    // from the file's units to the model's
    bool binary = false;                 // a binary DXF
    std::string version;                 // $ACADVER ("AC1032"), empty when not given
    std::string brokeOff;                // why reading stopped early (a bad group code), empty when it read to the end
    // The report line: "Read plan.dxf: 12 LINE, 3 ARC ...; left out ...; 5 layers (2 new); units ...".
    std::string text(const std::string& file) const;
};

struct DxfOptions {
    // Open (not Import): the document is empty and becomes the drawing: its units are the file's (nothing is scaled),
    // the file's layer table replaces its layers.
    bool open = false;
    ON_Xform place = ON_Xform::IdentityTransformation;  // Import: applied after scaling to the model's units
};

// Reads the DXF in `bytes` (ASCII or binary) into `doc`. `ids` gets the new model objects. False with `error` when it is
// not a DXF or nothing could be read; a file that breaks off part way keeps what came before (report.brokeOff says so).
// The undo step is the caller's.
bool importDxfData(Document& doc, const std::string& bytes, const DxfOptions& options, std::vector<ObjectId>& ids,
                   DxfReport& report, std::string& error);
// The same, from a file.
bool importDxf(Document& doc, const std::string& path, const DxfOptions& options, std::vector<ObjectId>& ids,
               DxfReport& report, std::string& error);

// ---- pieces, public for tests
// AutoCAD Color Index -> RGB (1 red ... 7 drawn black on our white, 8/9 greys, 10-249 the hue wheel, 250-255 greys).
ON_Color aciColor(int index);
// $INSUNITS -> units (None for 0 and unknown values).
ON::LengthUnitSystem dxfUnits(int insunits);
// The object coordinate system of an extrusion direction (the arbitrary axis algorithm): OCS -> WCS.
ON_Xform dxfOcs(const ON_3dVector& extrusion);
// A polyline's points with bulges (tan of a quarter of each segment's included angle, + counter-clockwise) as one curve:
// a polyline curve when every bulge is 0, else lines and arcs in a polycurve. Null with fewer than two different points.
std::unique_ptr<ON_Curve> bulgePolyline(const std::vector<ON_3dPoint>& points, const std::vector<double>& bulges, bool closed);
// MTEXT's text without its formatting codes (\P new line, {\fArial|b1;...}, \~, \\ ...).
std::string mtextPlain(const std::string& raw);

}  // namespace dn

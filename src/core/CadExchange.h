// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// STEP and IGES files read and written (docs/commands/step_iges.md, card STEP-IGES): exact surfaces and solids to and
// from other CAD programs. The core does not link OCCT: a program built with it installs OCCT's reader and writer here
// (setCadExchange, src/occt/OcctExchange) as it starts; without it these files are refused with the reason.
//
// What is here: which files these are, what read pieces become in the model (units, layers, names, colours), what of
// the model is written (polysurfaces, surfaces, curves, points, a SubD as its NURBS patches, block instances in place)
// and what is left out, the read-back check after writing, and the answers' wording.

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"

namespace dn {

// One thing read from a file: a polysurface (ON_Brep), a curve or a point, with what the file says of it.
struct CadPiece {
    std::unique_ptr<ON_Geometry> geometry;
    std::string name;   // UTF-8; empty: the file gives none
    std::string layer;  // the file's layer (STEP presentation layer, IGES level); empty: none
    ON_Color colour = ON_Color::UnsetColor;
};

struct CadReadOptions {
    bool sew = true;  // faces that belong to no shell are joined where their edges meet (IGES files are often loose faces)
};

struct CadReadResult {
    bool ok = false;
    std::string why;  // when not ok
    std::vector<CadPiece> pieces;
    ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters;  // what the pieces' numbers are in
    std::string fileUnits;  // as the file says it ("INCH"); empty: it does not say
    std::string format;     // "STEP AP214", "IGES 5.3" ...
    int sewnFaces = 0;      // loose faces that were joined to others
    int facesLost = 0;      // faces that could not be brought in
    int splitShapes = 0;    // solids or shells that came in face by face (they could not be converted whole)
    std::vector<std::string> notes;  // sentences for the answer (why faces were lost ...)
};

struct CadWriteItem {
    const ON_Geometry* geometry = nullptr;  // an ON_Brep, ON_Curve or ON_Point
    std::string name, layer;
    ON_Color colour = ON_Color::UnsetColor;
};

struct CadWriteOptions {
    ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters;  // the numbers' unit, written into the file
    std::string schema = "AP214";  // STEP: AP214, AP242 or AP203
};

struct CadWriteResult {
    bool ok = false;
    std::string why;
    int written = 0;                                  // items in the file
    std::vector<std::pair<int, std::string>> failed;  // items (by index) that could not be written, and why
    std::string format;                               // "STEP AP214", "IGES 5.3"
    // The numbers were scaled into this unit (the model's own unit is not one these files can name); None: not scaled.
    ON::LengthUnitSystem scaledTo = ON::LengthUnitSystem::None;
};

using CadReader = std::function<CadReadResult(const std::string& path, bool iges, const CadReadOptions&)>;
using CadWriter = std::function<CadWriteResult(const std::string& path, bool iges, const std::vector<CadWriteItem>&, const CadWriteOptions&)>;
void setCadExchange(CadReader reader, CadWriter writer);
bool cadExchangeAvailable();

// Whether the path ends in .step, .stp (STEP) or .igs, .iges (IGES), any case.
bool isCadFile(const std::string& path, bool* iges = nullptr);

// Import: the file's solids, shells, curves and points added to `doc`, scaled from the file's unit to the model's and
// moved by `place`; layers by name (made when missing), names and colours kept. `report`: what came in, or why nothing
// did (then the model is as it was). The undo step is the caller's.
bool importCad(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report,
               const CadReadOptions& options = {});

// What the read-back after writing found.
struct CadExportResult {
    bool ok = false;
    std::string report;
    int objects = 0;      // objects of the model that are in the file
    int closed = 0, open = 0, curves = 0, points = 0;  // what they were written as
    int leftOut = 0;      // objects not written (meshes ...)
    long long bytes = 0;
    bool checked = false;                  // the file was read back
    std::vector<std::string> differences;  // empty: it matches
    double seconds = 0;
};

// Export: these objects written to `path` (.step / .stp / .igs / .iges) in the model's unit, then read back and
// compared (how many closed, their volume, the box, the names).
CadExportResult exportCad(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, const std::string& schema = "AP214");

}  // namespace dn

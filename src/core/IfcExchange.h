// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card IFC (docs/commands/ifc.md): IFC files read and written. An IFC file holds a building's elements (walls, slabs,
// columns, doors, windows, stairs, roofs, spaces ...), each with its body, its name, the storey it is in, its type and
// its properties. Read: each element with a body becomes an object that keeps what it is (its class, storey, type and
// properties as user text; a layer by storey and class). Written: the model's objects as elements of a project, a
// site, a building and its storeys, building objects (core/arch) as walls, slabs, doors ... and the rest as proxies;
// a block instance as an assembly (IfcElementAssembly) with the block's objects as its parts; the file is read back
// and compared. All of it is Sophicfire's own code (core/IfcFile, IfcRead, IfcWrite): no IFC
// library, and no OCCT.

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"

namespace dn {

// Whether the path ends in .ifc (any case).
bool isIfcFile(const std::string& path);

// One body read from a file, with what the file says of its element.
struct IfcPiece {
    std::unique_ptr<ON_Geometry> geometry;  // an ON_Brep or an ON_Mesh, in the file's unit, where the file places it
    int product = 0;        // the element it belongs to (an element with several bodies gives several pieces)
    std::string cls;        // "IfcWall"
    std::string name, guid, storey, container, type, tag, material, layer;
    double storeyElevation = 0;  // its storey's height, in the file's unit (when it has a storey)
    ON_Color colour = ON_Color::UnsetColor;
    std::vector<std::pair<std::string, std::string>> properties;  // "Pset_WallCommon.IsExternal" = "true"
    int assembly = -1;      // the assembly it is a part of (the innermost): its place in IfcReadResult::assemblies
};

// An assembly (IfcElementAssembly) that has parts among the pieces: a whole made of elements, as a truss of its
// members, or a block instance written by Sophicfire.
struct IfcAssembly {
    std::string name, guid, type, tag;
    int parent = -1;    // the assembly it is itself a part of
    bool body = false;  // it has a body of its own too (then it is among the pieces as well)
    int parts = 0;      // elements with a body that are parts of it, directly
};

struct IfcStorey {
    std::string name;
    double elevation = 0;  // in the file's unit
};

struct IfcReadResult {
    bool ok = false;
    std::string why;  // when not ok
    std::string schema;       // "IFC4"
    std::string application;  // the program that wrote the file, when it says
    std::vector<IfcPiece> pieces;
    // The file's length unit: `units`, or `toUnits` of it (a unit openNURBS has no name for: 1 unit = toUnits x units).
    ON::LengthUnitSystem units = ON::LengthUnitSystem::Meters;
    double toUnits = 1;
    std::vector<IfcStorey> storeys;  // from the lowest up
    std::vector<IfcAssembly> assemblies;  // a whole before its parts' own assemblies
    int products = 0;       // elements whose body came in
    int noBody = 0;         // elements that have no body in the file (only an axis, a footprint ...)
    int failed = 0;         // elements whose body could not be made
    std::map<std::string, int> skipped;  // bodies of kinds this version does not read: the kind and how many
    int openingsCut = 0, openingsFailed = 0;
    int openingsQuick = 0;  // of those cut: as two flat outlines (the opening goes straight through)
    int clipsFailed = 0;    // bodies left whole because their clipping could not be done
    int entities = 0;
    std::vector<std::string> notes;
};

// The file's text read. `units` and `tolerance`: the model's (the bodies are built in the file's unit with that
// tolerance converted into it).
IfcReadResult readIfc(const std::string& text, ON::LengthUnitSystem units, double tolerance);

// Import: the file's elements added to `doc`, scaled from the file's unit to the model's and moved by `place`; a layer
// for each storey with a sublayer for each class (spaces on a sublayer that is switched off), names, colours and user
// text set, an element's several bodies as a group, an assembly's parts as a group (each part names its assembly in the
// user text ifc_assembly and ifc_assembly_guid, and the assemblies that one is in, in ifc_assembly_path). `report`: what came in, or why nothing did (then the model is as
// it was). The undo step is the caller's.
bool importIfc(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report);

struct IfcWriteOptions {
    std::string schema = "IFC4";  // or "IFC2X3"
    int quality = 1;              // curved bodies as facets: 0 coarse, 1 medium, 2 fine (core/Meshing.h's meshQuality)
    std::string name;             // the project's name (empty: "Sophicfire model")
    std::string fileName;         // for the header
    long long time = 0;           // seconds since 1970 for the header (0: now)
};

struct IfcExportResult {
    bool ok = false;
    std::string report;
    int objects = 0;   // objects of the model that are in the file
    int elements = 0;  // elements written
    int storeys = 0;
    int exact = 0, faceted = 0, meshes = 0;  // bodies written as polygons as they are, cut into facets, and meshes
    int leftOut = 0;   // objects not written (curves, points, annotations ...)
    std::map<std::string, int> leftOutWhy;
    int levels = 0;    // levels of the model, written as storeys
    int grids = 0;     // grids, not written
    int missing = 0;   // ids that are not in the model
    int subds = 0;
    int instances = 0;   // block instances written as one element (they name a class of their own in ifc_class)
    int assemblies = 0;  // assemblies written (IfcElementAssembly): block instances (those inside other blocks too), and
                         // the assemblies that objects name as theirs in the user text ifc_assembly
    int parts = 0;       // elements that are parts of those assemblies
    int named = 0, namedParts = 0;  // of those: the assemblies objects name, and the parts directly in them
    int sharedBodies = 0;  // bodies of blocks that are in the file once and used by several instances
    int sharedUses = 0;    // how many elements use them
    int scaled = 0;        // block instances that are scaled, mirrored or sheared: their parts have bodies of their own
    int unrecovered = 0;  // curved bodies whose facets do not close everywhere
    std::string schema;
    std::vector<IfcStorey> storeyList;
    std::map<std::string, int> classes;     // "IfcWall": 12
    std::map<std::string, int> otherClass;  // "IfcLamp as IfcFlowTerminal": 2
    double volume = 0;   // of the closed bodies, as written
    ON_BoundingBox box;  // of everything written
    std::vector<std::string> notes;
    long long bytes = 0;
    bool checked = false;                  // the file was read back
    std::vector<std::string> differences;  // empty: it matches
    double seconds = 0;
};

// Export: these objects written to `path` (.ifc) in the model's unit, then read back and compared (how many elements
// of each class, the closed bodies' volume, the box).
IfcExportResult exportIfc(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, const IfcWriteOptions& options = {});

// The file's text for these objects (exportIfc writes it); `result` gets the counts.
std::string writeIfc(const Document& doc, const std::vector<ObjectId>& ids, const IfcWriteOptions& options, IfcExportResult& result);

}  // namespace dn

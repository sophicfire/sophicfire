// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SketchUp files (docs/commands/skp.md): .skp read into a model and a model written as .skp, with the open-source library
// OpenSKP (MIT, third_party/openskp); nothing of SketchUp's own is used or needed. A big .skp takes gigabytes while it is
// read, and a damaged one may bring the reader down, so the window does both in a process of its own (setSkpWorker:
// this program again, --skp-worker), the model going between them as a temporary .3dm. Without a worker (tests, tools)
// the work is done here.

#include <functional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

struct SkpReadOptions {
    // The model's units (Import: the open model's). None: millimeters for a metric file, inches for a file in inches,
    // feet or yards, millimeters when the file does not say.
    ON::LengthUnitSystem units = ON::LengthUnitSystem::None;
    // A component's or group's own faces become a Sketch object (push and pull go on working) up to this many, a mesh
    // above it; the whole file keeps at most `sketchFacesTotal` such faces (the smallest parts first).
    int sketchFaces = 1000;
    int sketchFacesTotal = 30000;
};

// What came in, or went out.
struct SkpReport {
    std::string version;  // the SketchUp version that wrote the file ("21.0.339")
    long long faces = 0;  // as placed (a component's counted at every place)
    int definitionFaces = 0;                    // counted once
    int sketches = 0, meshes = 0, curves = 0;   // objects and block members made
    int blocks = 0, instances = 0, groups = 0, tags = 0, scenes = 0, materials = 0, textures = 0;
    int hidden = 0;                             // objects hidden, or on a tag that is off
    int notRead = 0;                            // dimensions, texts, section planes and guides (counted, left out)
    int skipped = 0;                            // writing: objects SketchUp has no kind for
    int dimensions = 0, texts = 0;              // writing: dimensions and texts
    ON_BoundingBox box;                         // of everything placed, in the model's units
    std::vector<std::string> notes;             // what the user should know (differences found when read back)
};

// Reads `path` into `doc` (an empty model of its own: its layers, blocks and views are replaced). False with `error`.
bool readSkp(const std::string& path, const SkpReadOptions& options, Document& doc, SkpReport& report, std::string& error);
// Writes these objects (SketchUp 2017's format, which every version since opens), then reads the file back and compares.
bool writeSkp(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality, SkpReport& report,
              std::string& error);

// One line for the command history.
std::string skpReadLine(const SkpReport& r, const std::string& file, ON::LengthUnitSystem units);
std::string skpWriteLine(const SkpReport& r, const std::string& file);

// ---- the process of its own. Runs `args` (after the program) and waits; `why` when it could not run, crashed or took too long.
using SkpWorker = std::function<bool(const std::vector<std::string>& args, std::string& why)>;
void setSkpWorker(SkpWorker worker);
// What the worker process does: "read" in.skp out.3dm units answer.txt, or "write" in.3dm out.skp quality answer.txt.
int skpWorkerMain(const std::vector<std::string>& args);

// What Open, Import and Export call: through the worker when there is one. `report`: the full line.
bool loadSkp(Document& doc, const std::string& path, ON::LengthUnitSystem units, std::string& report);
bool saveSkp(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality, std::string& report);

}  // namespace dn

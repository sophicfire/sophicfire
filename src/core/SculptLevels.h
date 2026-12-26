// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SCULPT-AI-F (docs/commands/sculpt_ai.md, section 8): subdivision levels and sculpt layers of a mesh.
//
// Masses first, details after: a mesh is subdivided into finer levels, each keeping only what was sculpted on it, as
// each point's offset from where subdividing the level below puts it, measured in that point's own frame (its normal
// and two directions across the surface). A change on a low level therefore carries the finer levels' detail along.
// A layer is a set of such offsets on one level with a strength and a switch: turned down or off, the form goes back
// by that much; nothing has to be sculpted again.
//
// Nothing hooks into the brushes. What was sculpted is read off the object when the next levels or layers command
// runs: the object's points against where the kept levels and layers put them; the difference goes to the current
// layer when it is on the shown level, else to the shown level itself. Any command that moves a mesh's points and
// keeps its faces is taken up this way (Sculpt, SculptStroke, ProjectToTarget, Smooth ...). One that changes the faces
// (Remesh, dynamic topology) leaves the levels unusable: the commands say so and Reset starts again from the mesh.
//
// The subdivision rules here (Loop for a mesh of triangles, Catmull-Clark for any other) and the order of the points
// they make are part of the file format: the offsets are kept by point number. They are written here for that reason
// and must not change; a new rule would be a new scheme number.
//
// Kept on the mesh as user data and saved in the 3dm; another program reads the mesh of the level shown.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SculptLevelInfo {
    int points = 0;
    int faces = 0;
};

struct SculptLayerInfo {
    std::string name;
    int level = 0;
    double strength = 1;
    bool on = true;
    bool current = false;  // strokes are kept in it (while its level is the one shown)
    int moved = 0;         // points it moves
    double maxMove = 0;    // the largest, at strength 1
};

struct SculptLevelsState {
    bool has = false;        // the mesh carries levels or layers
    std::string why;         // not empty: they cannot be used as the mesh is now (its faces changed since)
    std::string scheme;      // "Loop" or "CatmullClark"
    int current = 0;         // the level shown
    std::vector<SculptLevelInfo> levels;  // 0 is the coarsest
    std::vector<SculptLayerInfo> layers;
    // Sculpted since the last levels or layers command, and where the next one will keep it.
    int pending = 0;
    double pendingMax = 0;
    std::string pendingTo;
};

// What a command did to the object as shown.
struct SculptLevelsChange {
    int pointsBefore = 0, pointsAfter = 0, facesBefore = 0, facesAfter = 0;
    bool samePoints = false;  // as many points before and after: the three below are meant
    int moved = 0;
    double maxMove = 0, meanMove = 0;
    ON_3dPoint maxAt = ON_3dPoint::UnsetPoint;
    bool closed = false;  // before and after: the volumes are meant
    double volumeBefore = 0, volumeAfter = 0;
};

struct SculptLevelsResult {
    std::shared_ptr<const ON_Geometry> geometry;  // the object as it is to be now; null: `why`
    std::string why;
    std::string note;  // said along with a result (layers dropped with their level ...)
    SculptLevelsChange change;
    SculptLevelsState state;  // after
};

enum class SculptLevelsOp { Add, SetLevel, DeleteHigher, DeleteLower, Reset };
// Add: the highest level subdivided once more and shown (the first Add makes the mesh level 0). SetLevel: `level`
// shown. DeleteHigher / DeleteLower: the levels above / below the one shown dropped (below: the one shown becomes
// level 0, lower layers become part of it). Reset: levels and layers dropped, the mesh as shown kept.
SculptLevelsResult sculptLevels(const ON_Mesh& mesh, SculptLevelsOp op, int level = 0);

enum class SculptLayerOp { New, Strength, On, Off, Merge, Delete, Current };
// New: a layer on the level shown, made the current one. Strength / On / Off: of the layer named (no name: the current
// one). Merge: the layer becomes part of its level as it shows now (at its strength; off: nothing of it). Delete: the
// layer and what it holds gone. Current: strokes are kept in the layer named from now on; no name: in the level itself.
SculptLevelsResult sculptLayer(const ON_Mesh& mesh, SculptLayerOp op, const std::string& name, double strength = 1);

// Read only (what was sculpted since the last command is counted, not taken up).
SculptLevelsState sculptLevelsState(const ON_Geometry& g);
bool hasSculptLevels(const ON_Geometry& g);
// A mesh made anew for the same object (its faces changed: a stroke with dynamic topology, Sculpt's Remesh) keeps the
// levels of the one it replaces, so they are not lost without a word: reading them then says that the mesh no longer
// matches and that Reset starts again. Nothing when `from` has none or `to` is not a mesh.
void keepSculptLevels(const ON_Geometry& from, ON_Geometry& to);

// The most faces Add makes (more is refused with the numbers).
inline constexpr int kSculptLevelsMostFaces = 8000000;

}  // namespace dn

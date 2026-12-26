// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SculptMark / SculptEvaluate (docs/commands/sculpt_ai.md, card SCULPT-AI-B): what changed on an object between two
// moments, in numbers an AI client can act on. A mark keeps the object as it is now (its geometry is shared, not
// copied: a mark costs nothing until the object is edited); the evaluation compares the object as it is now with a
// mark (or with another object): how far the surface went out and in (signed), how much volume was added and how much
// taken (apart, not only the net), the places that changed most, and each orthogonal view's outline before and after.
// It measures; it changes nothing.

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "opennurbs.h"

namespace dn {

struct SculptEvaluation {
    bool ok = false;
    std::string why;  // when not ok
    // Same points and faces: each point compared with itself, along the normal it had. Otherwise each point of the
    // object as it is now against the nearest place of the earlier one, signed by that place's normal.
    bool samePoints = false;
    bool approximate = false;  // a SubD: on the net of its limit points; a surface: on its control net's places
    int points = 0, moved = 0;
    double threshold = 0;  // a point moved when it went further than this
    double maxOut = 0, maxIn = 0;  // furthest out (0 or more) and in (0 or less)
    ON_3dPoint maxOutAt = ON_3dPoint::UnsetPoint, maxInAt = ON_3dPoint::UnsetPoint;
    double mean = 0;     // signed, over the points that moved
    double median = 0, p90 = 0;  // of the distances (no sign), over the points that moved
    double outShare = 0, inShare = 0;  // parts of the points that moved
    double sideways = 0;  // samePoints: the furthest a point slid across its normal
    // Volume: added where the surface went out, taken where it went in (each point's distance times the area it stands
    // for); and, both closed, the two volumes themselves.
    double added = 0, taken = 0;
    bool volumes = false;
    double volumeBefore = 0, volumeAfter = 0;
    std::string volumeWhy;
    ON_3dVector boxMin = ON_3dVector::ZeroVector, boxMax = ON_3dVector::ZeroVector;  // how the box's corners moved
    struct Region {
        bool out = true;
        int points = 0;
        ON_3dPoint centre = ON_3dPoint::Origin;
        ON_3dVector size = ON_3dVector::ZeroVector;
        double peak = 0;  // signed
        ON_3dPoint peakAt = ON_3dPoint::Origin;
        double volume = 0;  // added (out) or taken (in), 0 or more
    };
    std::vector<Region> regions;  // the largest by volume first, at most 8
    int regionCount = 0;          // all of them
    struct Outline {
        const char* view = "";  // Top (down z), Front (along y), Right (along x)
        double widthBefore = 0, heightBefore = 0, areaBefore = 0;
        double widthAfter = 0, heightAfter = 0, areaAfter = 0;
    };
    std::array<Outline, 3> outlines;
    std::vector<std::string> notes;
    // For a picture: the object as it is now, a signed distance at each point.
    std::vector<ON_3dPoint> at;
    std::vector<double> distance;
    std::vector<std::array<int, 4>> faces;  // a triangle has d = -1
};

// `before` and `after` are meshes, SubDs, surfaces or polysurfaces (what Sculpt takes).
SculptEvaluation sculptEvaluate(const ON_Geometry& before, const ON_Geometry& after, double tolerance);
// In words: a first line, then indented ones. `what`: what it was compared with ("mark \"blockin\"", "object 4").
std::string sculptEvaluationText(const SculptEvaluation& e, const std::string& what);

// Marks: kept in memory for the documents open (not saved), at most 8 for a document, the oldest dropped.
struct SculptMark {
    std::string name;
    ObjectId id = 0;
    std::shared_ptr<const ON_Geometry> geometry;
    unsigned long long serial = 0;
};
// Adds a mark (one of the same name on the same object is replaced). Returns the name of the mark dropped to make room.
std::string sculptAddMark(const Document& doc, ObjectId id, const std::string& name, std::shared_ptr<const ON_Geometry> g);
// The document's marks, oldest first (those whose object is gone are dropped first).
std::vector<SculptMark> sculptMarksOf(const Document& doc);
// `name` empty: the object's newest mark.
std::shared_ptr<const SculptMark> sculptFindMark(const Document& doc, ObjectId id, const std::string& name);
bool sculptDropMark(const Document& doc, ObjectId id, const std::string& name);

// What the last SculptEvaluate did, for the MCP tool `sculpt` (answered as JSON, with a picture made from `at`).
struct SculptEvaluateRun {
    unsigned long long serial = 0;
    ObjectId id = 0;
    std::string against;
    SculptEvaluation evaluation;
};
SculptEvaluateRun& lastSculptEvaluate();

}  // namespace dn

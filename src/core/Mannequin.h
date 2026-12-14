// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 68A (docs/commands/batch68_garments.md, "68A"): a parametric mannequin for draping garments (the Mannequin command
// and the garment.body node). No Qt here.
//
// - Measures (cm): stature, bust (or chest), waist, hip, shoulder width, arm length (shoulder point to wrist), inside leg;
//   base body types woman, man and child; poses stand, walk, sit and arms up. Size tables (China GB, EU, US) in
//   data/garment/sizes.json (built in; <settings>/garment/sizes.json wins), one middle size per body type marked as the
//   fixed test mannequin.
// - The body is our own construction from public body proportions: cross-sections (rings) at the measuring heights, each
//   an ellipse of the body type's depth-to-width ratio scaled so that a tape round it (its convex hull) is the girth asked
//   for, a woman's bust with two forward lobes; the torso, neck and head one tube, each arm and leg a tube along its pose's
//   joints, each foot a closed form; one SubD (its parts separate, overlapping where limbs meet the torso, as a dress form's
//   do), its control points moved so the smooth surface passes through the rings. No body-model library, no scanned data.
// - Measuring lines on the smooth surface, with lasting ids: bust, waist and hip lines (closed, round the torso), the left
//   and right shoulder lines (side neck point to shoulder point), the left and right side seams (armpit to hip), the centre
//   front and centre back (neck to crotch). The girths are measured back off the made surface (a tape round the section).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ObjectInfo.h"
#include "opennurbs.h"

namespace dn {
class Document;
struct Object;
using ObjectId = std::uint64_t;
}

namespace dn::garment {

struct BodyMeasures {
    double height = 160, bust = 84, waist = 68, hip = 90, shoulder = 39.4, arm = 50.5, leg = 73;  // cm
};

struct SizeRow {
    std::string system;  // "GB", "EU", "US"
    std::string body;    // "woman", "man", "child"
    std::string size;    // "160/84A", "38", "M"
    BodyMeasures m;
    bool test = false;   // the fixed test mannequin of its body type
};

// The size table (the user's copy when there is one and it reads, else the built-in one).
const std::vector<SizeRow>& sizeTable();
std::string sizesText();
void setSizesFile(const std::string& path);  // tests; "" for the usual places (reloads)
// A row by system, body and size (any case; size "" or "test": the body's test size in that system, else its test size).
const SizeRow* findSize(const std::string& system, const std::string& body, const std::string& size);
// The sizes a system has for a body (for messages).
std::string sizeNames(const std::string& system, const std::string& body);

enum class Pose { Stand, Walk, Sit, ArmsUp };
std::optional<Pose> parsePose(const std::string& s);
const char* poseName(Pose p);  // "Stand", "Walk", "Sit", "ArmsUp"
// "woman", "man" or "child" (also female/male/kid, 女/男/儿童); empty when none.
std::string parseBody(const std::string& s);

struct MannequinSpec {
    std::string body = "woman";
    std::string system = "GB";
    std::string size;  // from the table (empty: measures given)
    BodyMeasures m;
    Pose pose = Pose::Stand;
    ON_3dPoint at = ON_3dPoint::Origin;  // where it stands (the floor between its feet)
    double unitsPerCm = 10;              // model units in a centimetre
};
// The spec of a table row (its measures), standing at the origin, in millimetres.
MannequinSpec specOf(const SizeRow& r);

struct MannequinLine {
    std::string id;      // "bust", "waist", "hip", "shoulder_left", "shoulder_right", "side_left", "side_right",
                         // "centre_front", "centre_back"
    std::string label;   // its Chinese name (胸围线 ...)
    std::vector<ON_3dPoint> points;
    bool closed = false;
    double length = 0;   // model units (a closed line: the tape round it, its convex hull)
};

struct Mannequin {
    bool ok = false;
    std::string why;
    std::shared_ptr<ON_SubD> body;
    std::vector<MannequinLine> lines;
    BodyMeasures measured;  // cm, off the made surface: stature, girths (tape), shoulder width, arm, leg
    int controlPoints = 0;
    int parts = 0;
};
Mannequin buildMannequin(const MannequinSpec& s);
const MannequinLine* lineOf(const Mannequin& m, const std::string& id);

// ---- in the document -----------------------------------------------------------------------------------------------------

constexpr const char* kMannequinLayer = "人台";
constexpr const char* kMannequinKey = "DNURBS.Mannequin";          // the body's user text: its spec (JSON)
constexpr const char* kMannequinLineKey = "DNURBS.MannequinLine";  // a line's user text: its id
constexpr const char* kMannequinOfKey = "DNURBS.MannequinOf";      // a line's user text: its body's id

struct MannequinMade {
    ObjectId body = 0;
    std::vector<ObjectId> lines;
    std::string name;  // the body's name ("mannequin", "mannequin2" ...); the lines are "<name>.bust" ...
    Mannequin m;
};
// Made into the document (inside the open undo step), on the 人台 layer. Null with `why`.
std::optional<MannequinMade> addMannequin(Document& doc, const MannequinSpec& s, std::string* why = nullptr);
std::string specJson(const MannequinSpec& s);
std::optional<MannequinSpec> specFromJson(const std::string& text);
// The body's spec when the object is a mannequin.
std::optional<MannequinSpec> mannequinOf(const Object& o);
// "woman GB 160/84A, Stand: bust 84.0 cm (asked 84) ..." for the command line and MCP.
std::string measuresLine(const MannequinSpec& s, const Mannequin& m);
Info mannequinInfo(const MannequinSpec& s, const Mannequin& m);

}  // namespace dn::garment

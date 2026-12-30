// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Balloon modelling (batch 18, docs/commands/balloon.md): BalloonTube, BalloonBreak, BalloonJoin and the import of the
// user's own DONG BALLOON LAB scenes (JSON). Written after that tool's way of working (its tubes, breaks, joins and
// rebuilds), in C++ and on DNURBS's own objects:
//
// - A balloon tube is a centerline curve (a cubic through the clicked points, one piece between each two of them: the
//   Catmull-Rom family, uniform, centripetal or chordal) and a round SubD tube along it (8 points round each ring, rings
//   about 0.9 radius apart, a round cap on each open end). The tube is the curve's History child: change the curve and
//   the tube follows.
// - The tube carries a mark (user strings on its geometry): its radius, caps, the centerline's kind and points, and the
//   centerline sampled, so BalloonBreak, BalloonJoin and the snapping to balloons work on it without the curve.
// - A balloon sphere (from the import) is a SubD sphere with a mark of its centre and radius.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// ---- centerlines

enum class BalloonCurve { CatmullRom, Centripetal, Chordal };
const char* balloonCurveName(BalloonCurve c);  // "CatmullRom", "Centripetal", "Chordal"
std::optional<BalloonCurve> balloonCurveNamed(const std::string& name);  // also the JSON's "catmullrom" ...

// The centerline through the points: one cubic piece between each two (and from the last back to the first when
// closed), each piece a Bezier made exactly from the Catmull-Rom piece (tension 0.5; the ends of an open one continued
// straight, as the user's tool does). Marked as a balloon centerline of that kind. Null for fewer than 2 points (3
// closed).
std::unique_ptr<ON_NurbsCurve> balloonCenterline(const std::vector<ON_3dPoint>& pts, bool closed, BalloonCurve kind);
// The kind a centerline was made as (unset for other curves).
std::optional<BalloonCurve> balloonCurveOf(const ON_Curve& c);
// The points a curve goes through as a centerline: a balloon centerline's own points (when it still has its pieces),
// else points sampled along it and thinned (within a small part of `radius`). A closed one's first point not repeated.
std::vector<ON_3dPoint> balloonThroughPoints(const ON_Curve& c, double radius);

// A curve as points along it, evenly by length (for the tube's rings, the cuts and the snapping).
struct BalloonPath {
    std::vector<ON_3dPoint> pts;  // dense samples (a closed one ends where it started)
    std::vector<double> at;       // length along it to each sample
    bool closed = false;
    double length() const { return at.empty() ? 0 : at.back(); }
    ON_3dPoint pointAt(double s) const;    // s clamped (a closed one: wrapped)
    ON_3dVector tangentAt(double s) const;
    double nearest(const ON_3dPoint& p, double* distance = nullptr) const;  // length along it of the nearest point
};
BalloonPath balloonPath(const ON_Curve& c);
BalloonPath balloonPath(const std::vector<ON_3dPoint>& polyline, bool closed);

// ---- the tube

// The rings of a round tube along a path, for the tube's SubD and for the lab's drawing alike (so what Convert makes is
// what was drawn): `step` radii apart measured along the tube's outer side, so there are more where it bends. Each its
// centre, the way along (t) and a direction across (n), carried along without twisting; a closed path's last ring is not
// its first again. A centerline that hardly leaves one straight piece, beside the radius, is followed as that piece.
struct BalloonRing {
    ON_3dPoint center;
    ON_3dVector t, n;
};
struct BalloonRings {
    std::vector<BalloonRing> rings;
    BalloonRing middle;  // half way along
    double way = 0;      // the length along the outer side: the path's own when straight
    bool closed = false;
};
BalloonRings balloonRings(const BalloonPath& path, double radius, double step);

struct BalloonTubeOptions {
    double radius = 0.18;
    bool capStart = true, capEnd = true;  // round caps (an open tube; a closed one has none)
    bool nurbs = false;                   // Output=NURBS: the SubD made into a polysurface
};
struct BalloonTubeMade {
    std::unique_ptr<ON_Geometry> geometry;  // ON_SubD (or ON_Brep with nurbs)
    std::string error;
    int rings = 0, controlPoints = 0;
};
constexpr int kBalloonSides = 8;  // points round each ring
// The tube along a centerline. Marked (balloonInfo) with the radius, caps and the centerline.
BalloonTubeMade balloonTube(const ON_Curve& centerline, const BalloonTubeOptions& o, double tol);

// ---- marks

struct BalloonInfo {
    bool sphere = false;
    double radius = 0;
    // tube:
    bool closed = false, capStart = true, capEnd = true;
    BalloonCurve kind = BalloonCurve::CatmullRom;
    std::vector<ON_3dPoint> through;  // the centerline's points
    std::vector<ON_3dPoint> path;     // the centerline sampled (a closed one ends where it started)
    // sphere:
    ON_3dPoint center = ON_3dPoint::UnsetPoint;
};
std::optional<BalloonInfo> balloonInfo(const ON_Geometry& g);
void markBalloon(ON_Geometry& g, const BalloonInfo& info);

// ---- snapping to balloons (SnapToBalloons)

struct BalloonHit {
    ObjectId id = 0;
    ON_3dPoint point;     // on the balloon's surface (moved `offset` along the normal)
    ON_3dVector normal;   // out of the balloon
    double distance = 0;  // along the ray
};
// The first balloon (marked tube or sphere, shown) the ray meets, by the balloons' exact round shapes (each tube a
// chain of round-ended pieces along its centerline). `ray` from the viewer's side on.
std::optional<BalloonHit> balloonRayHit(const Document& doc, const ON_Line& ray, double offset = 0);
// The same on balloons that are not objects (BalloonLab's): each its id and mark (a tube's `path`, or a sphere's centre).
struct BalloonShape {
    ObjectId id = 0;
    BalloonInfo info;
};
std::optional<BalloonHit> balloonRayHit(const std::vector<BalloonShape>& balloons, const ON_Line& ray, double offset = 0);
// The balloon tube nearest a point within `within` of its surface, with the length along its centerline there.
struct BalloonNear {
    ObjectId id = 0;
    double along = 0;
    double distance = 0;  // from the surface
};
std::optional<BalloonNear> balloonTubeNear(const Document& doc, const ON_3dPoint& p, double within);

// ---- BalloonBreak, BalloonJoin, Rebuild (each gives the new centerlines' points)

// Cut out one radius on each side of length `at` along the centerline (so the two new round ends just touch): an open
// tube gives two pieces, a closed one one open piece. Empty with `why` when the tube is too short there.
std::vector<std::vector<ON_3dPoint>> balloonBreak(const ON_Curve& centerline, double radius, double at, std::string* why = nullptr);

enum class BalloonBridge { Straight, Tangent };
struct BalloonJoined {
    std::vector<ON_3dPoint> points;
    bool closed = false;
    BalloonCurve kind = BalloonCurve::CatmullRom;
    double radius = 0;
    bool capStart = true, capEnd = true;
    double gap = 0;  // how far apart the ends joined were
};
// Two open tubes joined at their nearest ends (either may be turned round); radii within 2 % of each other.
std::optional<BalloonJoined> balloonJoin(const BalloonInfo& a, const BalloonInfo& b, BalloonBridge bridge, std::string* why = nullptr);
// One open tube closed into a loop.
std::optional<BalloonJoined> balloonClose(const BalloonInfo& a, BalloonBridge bridge, std::string* why = nullptr);
bool balloonRadiiMatch(double a, double b);

// Rebuild: `count` points (2-128; a closed one at least 3) evenly along the centerline.
std::vector<ON_3dPoint> balloonRebuild(const ON_Curve& centerline, int count);

// ---- in the document

// A centerline and its tube added (the tube the centerline's History child, recorded whatever the Record History
// button says: the card keeps the centerline with the tube). Ids 0 with `why` when the tube could not be made.
struct BalloonAdded {
    ObjectId curve = 0, tube = 0;
    int controlPoints = 0;
};
BalloonAdded addBalloonTube(Document& doc, const std::vector<ON_3dPoint>& pts, bool closed, BalloonCurve kind,
                            const BalloonTubeOptions& o, int layer = -1, std::string* why = nullptr);
// A tube that is there made again along `centerline` with these options, in place (its id, layer, name and colour kept):
// its centerline (its History parent) becomes this one unless null, and History is recorded with the new radius and
// caps; a tube with no centerline of its own stays without. False with `why` when the tube cannot be made.
bool replaceBalloonTube(Document& doc, ObjectId tube, const ON_Curve* centerline, const BalloonTubeOptions& o, std::string* why = nullptr);
// The centerline a tube was made from (its History parent, when it is still there), else 0.
ObjectId balloonCenterlineOf(const Document& doc, ObjectId tube);
// The tube made from a centerline (its History child), else 0.
ObjectId balloonTubeOf(const Document& doc, ObjectId centerline);
// The tube's centerline as a curve: the parent's geometry when there is one, else made again from the mark.
std::unique_ptr<ON_Curve> balloonCenterlineCurve(const Document& doc, ObjectId tube);

// The tube's mark with its centerline's points as the centerline now is (it may have been edited since the tube was
// marked); a sphere's mark as it is. Unset for anything else.
std::optional<BalloonInfo> balloonCurrentInfo(const Document& doc, ObjectId balloon);
// A balloon sphere (a SubD sphere, marked); null when it could not be made. Added to the document: 0 when not.
std::unique_ptr<ON_Geometry> balloonSphere(const ON_3dPoint& center, double radius);
ObjectId addBalloonSphere(Document& doc, const ON_3dPoint& center, double radius, int layer = -1);

// ---- the Balloon panel's edits (docs/commands/balloon.md, 修正 2026-11-17): after the user's DONG BALLOON LAB, each
// copy a balloon of its own (a tube: a new centerline and its tube, History as usual), colour, layer and material kept.

// The balloons among these objects: tubes (a centerline picked stands for its tube) and spheres, each once, in order.
std::vector<ObjectId> balloonsAmong(const Document& doc, const std::vector<ObjectId>& ids);
// A balloon copied through a transform (rigid, or a mirror); 0 with `why` when it could not be made.
ObjectId balloonCopy(Document& doc, ObjectId balloon, const ON_Xform& x, std::string* why = nullptr);
// `count` in all along `step` (the originals the first; count 2-64): the copies' ids.
std::vector<ObjectId> balloonArrayLinear(Document& doc, const std::vector<ObjectId>& balloons, const ON_3dVector& step, int count);
// `count` in all round the axis (evenly over a full turn; count 2-64).
std::vector<ObjectId> balloonArrayPolar(Document& doc, const std::vector<ObjectId>& balloons, const ON_Line& axis, int count);
// Mirrored copies in the plane.
std::vector<ObjectId> balloonMirror(Document& doc, const std::vector<ObjectId>& balloons, const ON_Plane& plane);
// `count` (1-32) in-between balloons of two tubes (both open or both closed) or two spheres: the centerlines sampled
// evenly by length and lined up (an open one turned round, a closed one turned round and its start moved, whichever
// lies closest), points, radius and colour blended. Empty with `why` when the two cannot be blended.
std::vector<ObjectId> balloonTween(Document& doc, ObjectId a, ObjectId b, int count, std::string* why = nullptr);
// Tween's points for two centerlines (for the tests): count rows of points, the first nearest `a`.
std::vector<std::vector<ON_3dPoint>> balloonTweenPoints(const ON_Curve& a, const ON_Curve& b, bool closed, int count);
// The balloons (tubes with their centerlines) given a colour; how many.
int balloonSetColor(Document& doc, const std::vector<ObjectId>& balloons, const ON_Color& color);

// What the Balloon panel and the balloon commands remember between runs (BalloonTube's options, the next tube's colour,
// Tween, Array and Mirror).
struct BalloonSettings {
    double radius = 0.18;
    BalloonCurve kind = BalloonCurve::CatmullRom;
    int plane = 0;  // 0 CPlane, 1 XY, 2 XZ, 3 YZ
    double offset = 0;
    bool snap = true;
    double snapOffset = 0;
    bool closed = false;
    bool nurbs = false;
    int rebuild = 6;
    ON_Color color = ON_Color::UnsetColor;  // the next tube's colour (unset: its layer's)
    int tweenCount = 3;
    int arrayCount = 4;    // linear, in all
    int arrayAxis = 0;     // 0 X, 1 Y, 2 Z
    double arraySpacing = 0.35;
    int polarCount = 8;    // polar, in all
    int polarAxis = 2;
    int mirrorAxis = 0;    // the mirror plane's normal
    ON_3dPoint center = ON_3dPoint::Origin;  // polar array's and mirror's centre
    // Symmetry (修正 2026-12-29, the user: balloons drawn and edited mirrored): bits 1 X, 2 Y, 4 Z, planes through `center`
    // square to those axes; 0 off. BalloonLab and BalloonTube make and change both sides at once.
    int symmetry = 0;
    int symmetryLast = 1;  // the axes Symmetry turns on again
    bool labCanRedo = false;  // the lab has something to redo itself; the lab sets it
    int labSelected = 0;   // the lab's balloons Radius and Curve act on now (0: the next tube's); the lab sets it
};
BalloonSettings& balloonSettings();
// ---- symmetry
// "None", "X", "YZ" ...; and back (None or Off, any of the letters X, Y, Z, On: as it was last). None: not one.
std::string balloonSymmetryName(int axes);
std::optional<int> balloonSymmetryOf(const std::string& text);
int balloonSymmetryNext(int axes);  // Symmetry typed alone: None, X, Y, Z, None ...
// The mirror images a point has across those planes, itself left out: 1, 3 or 7 of them, each its own inverse.
std::vector<ON_Xform> balloonSymmetryImages(int axes, const ON_3dPoint& center);
// Where the image of each of `a`'s points is among `b`'s (in b's order, turned round, or for a loop starting elsewhere):
// the index in `b` for each. Empty when b is not a's image within `tol`; `off` gets the largest distance.
std::vector<int> balloonImageOrder(const std::vector<ON_3dPoint>& a, const ON_Xform& image, const std::vector<ON_3dPoint>& b, bool closed,
                                   double tol, double* off = nullptr);
// A point close to a symmetry plane put on it (within `tol`), so a balloon can be drawn in the middle.
ON_3dPoint balloonOntoSymmetry(ON_3dPoint p, int axes, const ON_3dPoint& center, double tol);
// The panel's colour swatches (latex-balloon colours).
const std::vector<ON_Color>& balloonSwatches();
ON_3dVector balloonAxis(int axis);  // 0 X, 1 Y, 2 Z
// BalloonColor's colours: "#rrggbb", "r,g,b" (0-255), a swatch's number (1-12) or ByLayer (unset); and back to text.
std::optional<ON_Color> balloonColorOf(const std::string& text);
std::string balloonColorText(const ON_Color& c);

// ---- DONG BALLOON LAB scenes

struct DongBalloon {
    bool sphere = false;
    std::string id;
    std::vector<ON_3dPoint> points;  // tube (in DNURBS's axes: the file's y up turned to z up)
    ON_3dPoint center = ON_3dPoint::Origin;  // sphere
    double radius = 0.18;
    bool closed = false, hidden = false, capStart = true, capEnd = true;
    BalloonCurve kind = BalloonCurve::CatmullRom;
    ON_Color color = ON_Color::UnsetColor;
    std::string material;
    std::string source;  // BalloonLab's kept scene: the document's balloon this one is (its object ID), when it is one
};
// Reads the JSON the user's tool exports ({"balloons": [...]}, or the list alone). The file's y-up axes turned so its
// up is DNURBS's z: (x, y, z) -> (x, -z, y). False with `why` when it is not such a file.
// `taken`: the kept scene's list of the document's balloons the lab works on (it may have no balloons then).
bool readDongBalloons(const std::string& text, std::vector<DongBalloon>& out, std::string& why, std::vector<std::string>* taken = nullptr);
// The other way: a scene in the tool's JSON ({"app", "version", "balloons": [...]}, its y up), which it opens and
// readDongBalloons reads back as it was (BalloonLab's kept scene, its export).
std::string writeDongBalloons(const std::vector<DongBalloon>& balloons, const std::vector<std::string>& taken = {});
// Two of BalloonLab's kept scenes in one, `a`'s balloons first (each balloon and each taken object of both).
std::string joinedDongBalloons(const std::string& a, const std::string& b);
// Whether a file's text looks like one (Import tells it from other JSON).
bool looksLikeDongBalloons(const std::string& text);
// Import of such a file: each tube its centerline and tube, each sphere a SubD sphere, colours kept (the material's
// name kept as a user string). `report` says what was made.
bool importDongBalloons(Document& doc, const std::string& path, std::vector<ObjectId>& ids, std::string& report);

}  // namespace dn

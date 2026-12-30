// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 19, views_windows card (docs/commands/views_windows.md): the model's side of BackgroundBitmap, Picture,
// PerspectiveMatch, ExportBitmaps, Zoom1To1Calibrate, BoxEdit, MeshRepair and the help cards. No Qt: each is tested on
// its own (tests/test_views_windows.cpp); the window draws and asks.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// ---- BackgroundBitmap: a picture shown in one viewport. On a plane (tracing, parallel views): its lower left corner at
// the plane's origin, `width` along its x axis and `height` along its y axis. Fixed to the screen (`screen`, perspective
// views, PerspectiveMatch): fitted in the viewport, keeping its proportions, whatever the camera does.
struct ViewBitmap {
    std::string path;
    bool screen = false;
    ON_Plane plane = ON_xy_plane;
    double width = 0, height = 0;
    bool gray = false, hidden = false;
    double opacity = 1;  // cards 35L-0 / 35L-A: a reference image faded (0..1); kept in the 3dm since card 36B
};
// Card 36B: the view's viewport carries the opacity (below 1) as this user string; the 3dm keeps it as a document user
// string, this key and "." and the viewport's id.
inline constexpr const wchar_t* kViewBitmapOpacityKey = L"DNURBS.ViewBitmapOpacity";
// Kept in the 3dm where Rhino keeps them: on a plane as the view's trace image, fixed to the screen as its wallpaper.
// Null clears both.
void putViewBitmap(const ViewBitmap* b, ON_3dmView& view);
std::optional<ViewBitmap> viewBitmapOf(const ON_3dmView& view);
// The four corners: lower left, lower right, upper right, upper left.
std::array<ON_3dPoint, 4> rectangleCorners(const ON_Plane& plane, double width, double height);
// A picture's rectangle from two corners picked on `cplane`: `aspect` (height / width, 0: free) keeps the proportions,
// the width going by the second corner's x (the height then follows, on the side the second corner is). The result's
// plane has its origin at the lower left corner and the cplane's axes. False when the corners give no area.
bool pictureRectangle(const ON_Plane& cplane, const ON_3dPoint& a, const ON_3dPoint& b, double aspect, ON_Plane& plane, double& width,
                      double& height);
// Align: the bitmap moved, turned in its plane and scaled so that a0 goes to b0 and a1 to b1 (all taken in its plane).
// False when a0 and a1 are the same point.
bool alignViewBitmap(ViewBitmap& b, const ON_3dPoint& a0, const ON_3dPoint& a1, const ON_3dPoint& b0, const ON_3dPoint& b1);
// Where a picture of w x h pixels shows when fitted into a viewport of vw x vh: (left, top, width, height) in its pixels.
std::array<double, 4> fittedRect(double w, double h, double vw, double vh);

// ---- Picture: a flat surface showing a picture. The picture's file is a user string of the surface's geometry, so
// moving, turning or scaling the surface takes the picture along (the picture spans the surface's four corners).
inline constexpr const wchar_t* kPictureKey = L"DNURBS.Picture";
// A brep of one face, its surface spanning the plane's 0..width x 0..height; null when it has no area.
ON_Brep* newPictureSurface(const ON_Plane& plane, double width, double height, const std::string& path);
std::string picturePath(const ON_Geometry& g);  // empty: not a picture
// The surface's corners as the picture's: lower left, lower right, upper right, upper left. False when not a picture.
bool pictureCorners(const ON_Geometry& g, std::array<ON_3dPoint, 4>& corners);

// ---- ExportBitmaps: every picture file the document uses (Pictures, the viewports' background bitmaps), each once.
// `views`: the viewports' bitmaps as the window has them now (the document's saved views are taken too).
std::vector<std::string> documentBitmaps(const Document& doc, const std::vector<ViewBitmap>& views = {});
// Copies them into `folder` (made when missing); a name already there gets a number ("plan (2).png"). Returns how many
// were copied; `why` lists those that could not be (missing files).
int exportBitmaps(const std::vector<std::string>& files, const std::string& folder, std::string* why = nullptr);

// ---- PerspectiveMatch: a camera as DNURBS's perspective viewports have one (ViewportWidget::camera()): where it is,
// which way it looks (yaw and pitch in degrees, as the viewport keeps them), turned about the line of sight (roll,
// degrees) and its 35 mm lens; the focal length in pixels is lens / 12 times half the view's shorter side.
struct MatchCamera {
    ON_3dPoint eye = ON_3dPoint::Origin;
    double yaw = 0, pitch = 0, roll = 0, lens = 50;
};
struct MatchPair {
    ON_3dPoint world;
    ON_2dPoint screen;  // pixels, from the top left
};
// The camera looking from `eye` at `target`.
MatchCamera matchCameraLooking(const ON_3dPoint& eye, const ON_3dPoint& target, double lens, double roll);
// Where the camera sees `p` in a view of w x h pixels; false in `inFront` when it is behind the camera.
ON_2dPoint projectMatch(const MatchCamera& c, const ON_3dPoint& p, double w, double h, bool* inFront = nullptr);
ON_3dVector matchForward(const MatchCamera& c);
// The camera that sees each pair's world point at its screen point best (least squares, from `start`): at least 4
// pairs. Nothing when it does not converge to a camera in front of the points; `rms`: the error left, in pixels.
std::optional<MatchCamera> matchPerspective(const std::vector<MatchPair>& pairs, double w, double h, const MatchCamera& start,
                                            double* rms = nullptr);

// ---- Zoom1To1Calibrate: a line drawn `drawnMm` long by the system's pixels per mm measured `measuredMm`: the pixels per
// mm that make it right (0 when either is not positive).
double calibratedPixelsPerMm(double systemPerMm, double drawnMm, double measuredMm);

// ---- BoxEdit: the selection's box (world axes); the transform that gives it a new centre and size (each axis scaled
// about the old centre, then moved); applied as one undo step "BoxEdit". A size of 0 where the box is flat keeps it flat.
ON_BoundingBox selectionBox(const Document& doc, const std::vector<ObjectId>& ids);
ON_Xform boxEditTransform(const ON_BoundingBox& box, const ON_3dPoint& centre, const ON_3dVector& size);
int applyBoxEdit(Document& doc, const std::vector<ObjectId>& ids, const ON_Xform& xf);

// ---- MeshRepair: what is wrong with a mesh, and the command that mends each.
struct MeshRepairReport {
    bool valid = true;
    int vertices = 0, faces = 0;
    int nakedEdges = 0;         // edges with one face (holes, open borders)
    int nonManifoldEdges = 0;   // edges with three or more faces
    int degenerateFaces = 0;    // faces with no area or a vertex twice
    // 2026-12-30: which (the first 100), where the first is, and what counts as no area: a height across the longest side
    // of at most this, in model units (a ten-millionth of the mesh's size, so the same faces in every unit).
    std::vector<int> degenerateList;
    ON_3dPoint firstDegenerate = ON_3dPoint::UnsetPoint;
    double degenerateHeight = 0;
    int duplicateFaces = 0;     // faces on the same vertices as an earlier one
    int pieces = 0;             // parts not joined to each other
    bool normalsAgree = true;   // neighbouring faces turned the same way
    bool closed = false;
    bool clean() const
    {
        return valid && !nakedEdges && !nonManifoldEdges && !degenerateFaces && !duplicateFaces && pieces <= 1 && normalsAgree;
    }
};
MeshRepairReport meshRepairReport(const ON_Mesh& mesh);
// The lines MeshRepair lists: each problem found with the command that mends it ("" when only shown).
struct RepairStep {
    std::string problem;  // e.g. "3 naked edges (holes)"
    std::string command;  // e.g. "FillMeshHoles"
    std::string args;     // its options, e.g. "Type=NonManifold"
};
std::vector<RepairStep> repairSteps(const MeshRepairReport& r);

// ---- Help: DNURBS's own cards (docs/commands/*.md). A card's title, commands ("命令：" line) and ids ("内部 ID：").
struct HelpCard {
    std::string file;   // e.g. "folded_shell.md"
    std::string title;  // the first heading, without "功能卡："
    std::vector<std::string> commands, ids;
};
HelpCard helpCardOf(const std::string& file, const std::string& text);
// The card for a command (by name, case-insensitive, or by its id); null when none.
const HelpCard* cardForCommand(const std::vector<HelpCard>& cards, const std::string& nameOrId);
// The cards whose title, file, commands or ids contain `text` (case-insensitive), all for an empty text.
std::vector<const HelpCard*> searchCards(const std::vector<HelpCard>& cards, const std::string& text);

}  // namespace dn

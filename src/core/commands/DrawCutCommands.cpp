// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT (docs/commands/draw_cut.md): DrawCut and the commands round it (core/DrawCut.h).
//   DrawCut Mode=Cut Shape=Rect Face=top Center=0,0 Size=20,10 Depth=Through Fillet=2 Array=3,15,X Live=Yes
//       on the selected solid (or Object=#id): one line, nothing asked. Center= / Corner= take x,y in the face's own plane
//       (0,0 its middle; x level, y up the face) or a world point x,y,z on it. Without them: click a face, draw the shape
//       (the click is its first corner or centre), drag the depth (Enter: through), then it stops for changes; Enter cuts.
//   EditCutters Depth=8 / Size=30,10 / Array=5,12,X / Mode=Join / Rotate90 / List
//       the selected cutters (Cutter=#id) made again from their changed recipes; the cuts follow.
//   ApplyCutters [DeleteCutters=Yes]   the selected objects' cuts baked; the cutters kept (or deleted).
//   ExtractCutter [Layer=m3 | Faces=top,cut2.floor]   a cut's cutter put on the Cutters layer again (to cut elsewhere with
//       Shape=Custom), or the border of faces as a closed curve there.
// Each run is one undo step.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <thread>
#include <cctype>
#include <cmath>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/HardSurface.h"
#include "core/Make2D.h"
#include "core/Modifiers.h"
#include "core/ObjectInfo.h"
#include "core/ParamOptions.h"
#include "core/PartNames.h"
#include "core/PartsByIndex.h"
#include "core/SketchInfer.h"
#include "core/SubD.h"  // card MTOOLS
#include "core/Tr.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::pair<std::string, std::string> splitAssign(const std::string& t)
{
    const size_t eq = t.find('=');
    if (eq == std::string::npos) return {t, {}};
    return {t.substr(0, eq), t.substr(eq + 1)};
}

std::vector<double> nums(const std::string& s)
{
    std::vector<double> out;
    std::stringstream ss(s);
    std::string p;
    while (std::getline(ss, p, ',')) {
        char* end = nullptr;
        const double v = std::strtod(p.c_str(), &end);
        if (p.empty() || !end || *end) return {};
        out.push_back(v);
    }
    return out;
}

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

bool yes(const std::string& v)
{
    const std::string t = lowerOf(v);
    return t.empty() || t == "yes" || t == "y" || t == "true" || t == "1" || t == "on";
}

// ---- DrawCut follow-up 2 (docs/commands/model_tools.md, "Many copies"): in the window (not scripted, not in tests), the
// exact cut runs on a thread of its own: the preview's after a short wait (the coarse cut drawn meanwhile), the cut's
// on Enter while the prompt says so and Escape stops it. A cut guessed to take long is asked about first.
struct BackgroundWork {
    std::atomic<bool> done{false}, cancel{false};
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
};

std::shared_ptr<BackgroundWork> startWork(std::function<void()> work)
{
    auto w = std::make_shared<BackgroundWork>();
    // Left to run out when the command is gone (OCCT's Boolean cannot be stopped midway); its result is not used.
    std::thread([w, work = std::move(work)] {
        if (!w->cancel) work();
        w->done = true;
    }).detach();
    return w;
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

std::atomic<double> g_msPerCopy{50};  // learned from each cut: how long one copy of a cutter took
constexpr double kAskAboveMs = 2000;  // a cut guessed longer is asked about first
constexpr int kPreviewWaitMs = 150;   // the exact preview waits this long after the last change

void learnCutTime(double ms, long copies)
{
    if (copies < 1 || !(ms > 0)) return;
    g_msPerCopy = 0.5 * g_msPerCopy + 0.5 * (ms / double(copies));
}

std::string secondsText(double ms)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, ms < 10000 ? "%.1f s" : "%.0f s", ms / 1000.0);
    return buf;
}

// Remembered between runs.
double g_angleSnap = 45;
bool g_autoView = true, g_preview = true;
std::optional<CutSpec> g_last;  // Repeat
std::string g_lastMirror;  // its Mirror= axes
// Card DCUT-3: the next cut's defaults, set in the DrawCut panel with no DrawCut running (each run starts from them).
// Made on first use: a CutSpec made while the program starts may copy opennurbs' constants (UnsetPoint, World_xy) before
// they are set (all zero: the radial centre read as the origin; found in card DCUT-4).
CutSpec& defaultsSpec()
{
    static CutSpec s;
    return s;
}
std::string g_defaultMirror;
bool g_defaultSquare = false;
bool g_defaultFromCenter = false;  // drawing a rectangle from its centre (else from a corner)
bool g_defaultDepthGiven = false;  // a depth set in the panel: drawing goes on to the pause, not to asking for a depth
double g_grid = -1;               // the face grid's step: below 0 found from the face's size, 0 off

// What the recipe options take, shared by DrawCut and EditCutters. `mirrors` gets Mirror='s axes (resolved against the
// target later). Returns "" when taken, "?" when the key is not a recipe option, else why the value is refused.
std::string takeSpecOption(CutSpec& s, const std::string& key, const std::string& value, const Document& doc, std::string* mirrors, bool* square)
{
    const std::string k = lowerOf(key);
    const std::string v = value;
    auto number = [&](double& out) -> std::string {
        const auto n = nums(v);
        if (n.size() != 1) return key + " takes a number.";
        out = n[0];
        return {};
    };
    if (k == "mode") {
        auto m = cutModeNamed(v);
        if (!m) return "Mode is Cut, Join, Slice, Intersect, Inset, Knife, Make, Loop or Gap.";
        s.mode = *m;
        return {};
    }
    if (k == "shape") {
        auto m = cutShapeNamed(v);
        if (!m) return "Shape is Rect, Circle, Polygon, Polyline, Custom, Curve, Ring or Plane.";
        s.shape = *m;
        return {};
    }
    if (k == "align") {
        auto m = cutAlignNamed(v);
        if (!m) return "Align is Surface, View, CPlane or Object.";
        s.align = *m;
        return {};
    }
    if (k == "mirrorframe") {  // DrawCut follow-up 2
        auto f = cutFrameNamed(v);
        if (!f) return "MirrorFrame is Object, World or CPlane.";
        s.modFrame = *f;
        return {};
    }
    if (k == "from") {
        const std::string t = lowerOf(v);
        if (t != "center" && t != "centre" && t != "corner") return "From is Corner or Center.";
        s.fromCenter = t != "corner";
        return {};
    }
    if (k == "square") {
        if (square) *square = yes(v);
        return {};
    }
    if (k == "depth") {
        const std::string t = lowerOf(v);
        if (t == "through") s.depthKind = CutDepth::Through;
        else if (t == "toface") s.depthKind = CutDepth::ToFace;
        else {
            double d = 0;
            if (!number(d).empty() || !(d > 0)) return "Depth is a length above zero, Through or ToFace.";
            s.depthKind = CutDepth::Value, s.depth = d;
        }
        return {};
    }
    if (k == "size") {
        const auto n = nums(v);
        if (n.size() == 1 && n[0] > 0) {
            s.width = s.height = n[0];
            s.radius = n[0] / 2;
            return {};
        }
        if (n.size() != 2 || !(n[0] > 0) || !(n[1] > 0)) return "Size is width,height (two lengths above zero).";
        s.width = n[0], s.height = n[1];
        return {};
    }
    if (k == "width") return number(s.width);
    if (k == "height") return number(s.height);
    if (k == "radius") return number(s.radius);
    if (k == "diameter") {
        double d = 0;
        auto w = number(d);
        s.radius = d / 2;
        return w;
    }
    if (k == "sides") {
        double d = 0;
        auto w = number(d);
        if (w.empty() && d < 3) return "Sides is 3 or more.";
        s.sides = int(d);
        return w;
    }
    if (k == "angle") return number(s.angle);
    if (k == "points") {
        std::vector<ON_2dPoint> pts;
        std::stringstream ss(v);
        std::string p;
        while (std::getline(ss, p, ';')) {
            if (p.empty()) continue;
            const auto n = nums(p);
            if (n.size() != 2) return "Points is x,y;x,y;... in the drawing plane.";
            pts.emplace_back(n[0], n[1]);
        }
        if (pts.size() < 2) return "Points needs two or more points (x,y;x,y;...).";
        s.points = pts;
        // Card DCUT-4: a curve's points stay a curve's; card MTOOLS: a plane's line stays a plane's.
        if (s.shape != CutShape::Curve && s.shape != CutShape::Plane) s.shape = CutShape::Polyline;
        return {};
    }
    if (k == "closed") {
        s.closed = yes(v);
        return {};
    }
    if (k == "curve") {
        std::string t = v;
        if (!t.empty() && t[0] == '#') t = t.substr(1);
        const Object* o = doc.find(ObjectId(std::strtoull(t.c_str(), nullptr, 10)));
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c && o) {  // a cutter made before (ExtractCutter's): its outline
            if (auto cs = cutSpecOf(*o)) {
                std::string why;
                if (auto out = cutOutline(*cs, doc.absoluteTolerance(), why)) {
                    // Kept in the cutter's own plane coordinates, so it is drawn where this cut's plane is.
                    ON_Xform local;
                    local.Rotation(cs->plane, ON_xy_plane);
                    out->Transform(local);
                    s.custom = std::shared_ptr<const ON_Curve>(out.release());
                    s.customLocal = true;
                    s.shape = CutShape::Custom;
                    return {};
                }
            }
        }
        if (!c) return "Curve takes a closed curve (or a cutter) as #id.";
        s.custom = std::shared_ptr<const ON_Curve>(c->DuplicateCurve());
        s.customLocal = false;
        s.shape = CutShape::Custom;
        return {};
    }
    if (k == "fillet") return number(s.fillet);
    if (k == "chamfer") return number(s.chamfer);
    if (k == "edgefillet") return number(s.edgeFillet);
    if (k == "side") {
        auto m = cutSideNamed(v);
        if (!m) return "Side is Top, Bottom, Both or None.";
        s.side = *m;
        return {};
    }
    if (k == "taper") return number(s.taper);
    if (k == "wedge") {
        if (lowerOf(v) == "no" || lowerOf(v) == "none") {
            s.wedge = -1;
            return {};
        }
        double w = 0;
        if (!number(w).empty() || w < 0 || w > 1) return "Wedge is 0..1 (where the slope starts along the shape) or No.";
        s.wedge = w;
        return {};
    }
    if (k == "thickness") return number(s.thickness);
    if (k == "gap") return number(s.gap);
    // Card MTOOLS.
    if (k == "tilt") {
        double t = 0;
        if (!number(t).empty() || std::abs(t) > 180) return "Tilt is degrees from straight into the face, about the line, -180..180.";
        s.tilt = t;
        return {};
    }
    // MTOOLS follow-up: the plane's other turns and its move along its normal.
    if (k == "roll" || k == "spin") {
        double t = 0;
        if (!number(t).empty() || std::abs(t) > 180) return std::string(k == "roll" ? "Roll" : "Spin") + " is degrees, -180..180.";
        (k == "roll" ? s.roll : s.spin) = t;
        return {};
    }
    if (k == "offset") return number(s.offset);
    if (k == "flip") {
        s.flip = yes(v);
        return {};
    }
    if (k == "lip") {
        const std::string t = lowerOf(v);
        if (t != "sharp" && t != "soft") return "Lip is Sharp (creased) or Soft (on a SubD).";
        s.lipSharp = t == "sharp";
        return {};
    }
    if (k == "array") {
        // count,spacing[,X|Y[,rows,rowSpacing]] or a grid nx,ny,sx,sy (card DCUT-4); a spacing of Auto (or 0) is worked
        // out from the shape (one and a half times its extent that way).
        std::vector<std::string> p;
        {
            std::stringstream ss(v);
            std::string part;
            while (std::getline(ss, part, ',')) p.push_back(part);
        }
        auto len = [](const std::string& t, double& out) {
            if (lowerOf(t) == "auto" || t.empty()) return out = 0, true;
            const auto n = nums(t);
            if (n.size() != 1 || n[0] < 0) return false;
            out = n[0];
            return true;
        };
        const std::string a = p.empty() ? std::string() : p[0];
        const auto n1 = nums(a);
        if (lowerOf(a) == "no" || lowerOf(a) == "none" || lowerOf(a) == "off" || (n1.size() == 1 && n1[0] <= 1 && p.size() < 4)) {
            s.arrayCount = 1, s.arrayRows = 1;
            return {};
        }
        const char* form = "Array is count,spacing[,X|Y[,rows,rowSpacing]] (Array=4,15,X), or a grid nx,ny,sx,sy (Array=4,3,15,12); a spacing may be Auto.";
        const bool grid = p.size() == 4 && lowerOf(p[2]) != "x" && lowerOf(p[2]) != "y";
        if (grid) {
            const auto ny = nums(p[1]);
            double sx = 0, sy = 0;
            if (n1.size() != 1 || ny.size() != 1 || n1[0] < 1 || ny[0] < 1 || !len(p[2], sx) || !len(p[3], sy)) return form;
            s.arrayCount = int(n1[0]), s.arrayRows = int(ny[0]), s.arraySpacing = sx, s.arrayRowSpacing = sy, s.arrayAxis = 0;
            return {};
        }
        double sp = 0;
        if (n1.size() != 1 || n1[0] < 1 || p.size() < 2 || !len(p[1], sp)) return form;
        s.arrayCount = int(n1[0]), s.arraySpacing = sp;
        s.arrayAxis = p.size() > 2 && lowerOf(p[2]) == "y" ? 1 : 0;
        s.arrayRows = 1, s.arrayRowSpacing = 0;
        if (p.size() > 3) {
            const auto nr = nums(p[3]);
            double rs = 0;
            if (nr.size() != 1 || nr[0] < 1 || (p.size() > 4 && !len(p[4], rs))) return form;
            s.arrayRows = int(nr[0]), s.arrayRowSpacing = rs;
        }
        return {};
    }
    if (k == "rows") {  // card DCUT-4: rows of the row (a grid): count[,spacing]
        const auto n = nums(v.substr(0, v.find(',')));
        if (lowerOf(v) == "no" || lowerOf(v) == "none" || (n.size() == 1 && n[0] <= 1)) return s.arrayRows = 1, std::string();
        if (n.size() != 1) return "Rows is count[,spacing] (Rows=3,12).";
        s.arrayRows = int(n[0]);
        if (v.find(',') != std::string::npos) {
            const std::string t = v.substr(v.find(',') + 1);
            const auto m = nums(t);
            s.arrayRowSpacing = lowerOf(t) == "auto" ? 0 : m.size() == 1 ? m[0] : s.arrayRowSpacing;
        }
        return {};
    }
    if (k == "radial") {
        // count[,angle[,turn]] (card DCUT-4): Radial=6, Radial=5,180 (an arc, both ends), Radial=8,360,No (kept as drawn).
        std::vector<std::string> p;
        {
            std::stringstream ss(v);
            std::string part;
            while (std::getline(ss, part, ',')) p.push_back(part);
        }
        const auto n = nums(p.empty() ? std::string() : p[0]);
        if (lowerOf(v) == "no" || lowerOf(v) == "none" || lowerOf(v) == "off") return s.radialCount = 0, std::string();
        if (n.size() != 1) return "Radial is count[,angle[,Yes|No]] (Radial=6, Radial=5,180, Radial=8,360,No).";
        s.radialCount = int(n[0]);
        if (p.size() > 1) {
            const auto a = nums(p[1]);
            if (a.size() != 1 || !(std::abs(a[0]) > 0)) return "Radial's angle is the total in degrees (360: all round).";
            s.radialAngle = a[0];
        }
        if (p.size() > 2) s.radialTurn = yes(p[2]);
        return {};
    }
    if (k == "radialangle") {
        double d = 0;
        auto w = number(d);
        if (w.empty() && !(std::abs(d) > 0)) return "RadialAngle is the total in degrees (360: all round).";
        if (w.empty()) s.radialAngle = d;
        return w;
    }
    if (k == "radialturn") {
        s.radialTurn = yes(v);
        return {};
    }
    if (k == "radialaxis") {
        const std::string t = lowerOf(v);
        if (t == "normal" || t == "face" || t == "auto") s.radialAxis = ON_3dVector::ZeroVector;
        else if (t == "x") s.radialAxis = ON_3dVector::XAxis;
        else if (t == "y") s.radialAxis = ON_3dVector::YAxis;
        else if (t == "z") s.radialAxis = ON_3dVector::ZAxis;
        else if (const auto n = nums(v); n.size() == 3 && ON_3dVector(n[0], n[1], n[2]).Length() > 0) s.radialAxis = ON_3dVector(n[0], n[1], n[2]);
        else return "RadialAxis is Normal (the face's), X, Y, Z or a direction x,y,z.";
        return {};
    }
    if (k == "corner") {  // card DCUT-4: Corner=Round|Chamfer|Sharp|Auto[,size]
        const size_t c = v.find(',');
        auto m = cutCornerNamed(v.substr(0, c));
        if (!m) return "Corner is Round, Chamfer, Sharp or Auto (Fillet= and Chamfer= decide), with a size: Corner=Chamfer,2.";
        s.corner = *m;
        if (c != std::string::npos) {
            const std::string t = v.substr(c + 1);
            const auto n = nums(t);
            if (lowerOf(t) == "auto") s.cornerSize = 0;
            else if (n.size() == 1 && n[0] >= 0) s.cornerSize = n[0];
            else return "Corner's size is a length (or Auto).";
        }
        return {};
    }
    if (k == "cornersize") {
        if (lowerOf(v) == "auto") return s.cornerSize = 0, std::string();
        return number(s.cornerSize);
    }
    if (k == "curvekind") {
        const std::string t = lowerOf(v);
        if (t != "through" && t != "control" && t != "interp" && t != "cv") return "CurveKind is Through (the curve passes the points) or Control (they pull it).";
        s.curveThrough = t == "through" || t == "interp";
        return {};
    }
    if (k == "ringwidth") return number(s.ringWidth);
    if (k == "inner") {
        auto w = number(s.ringInner);
        if (w.empty()) s.ringWidth = 0;  // the inner radius decides the width
        return w;
    }
    if (k == "loopwidth") {
        if (lowerOf(v) == "auto") return s.loopWidth = 0, std::string();
        return number(s.loopWidth);
    }
    if (k == "profile") {
        auto m = loopProfileNamed(v);
        if (!m) return "Profile is Square, Round or V.";
        s.profile = *m;
        return {};
    }
    if (k == "loopplane") {
        const std::string t = lowerOf(v);
        if (t != "across" && t != "face") return "LoopPlane is Across (square to the face, through the point) or Face (along the face, LoopOffset in).";
        s.loopAcross = t == "across";
        return {};
    }
    if (k == "loopoffset") return number(s.loopOffset);
    if (k == "radialcenter") {
        const auto n = nums(v);
        if (n.size() != 3) return "RadialCenter is a world point x,y,z.";
        s.radialCenter = ON_3dPoint(n[0], n[1], n[2]);
        return {};
    }
    if (k == "mirror") {
        if (mirrors) *mirrors = v;
        return {};
    }
    if (k == "live") {
        s.live = yes(v);
        return {};
    }
    if (k == "anglesnap") {
        double d = 0;
        auto w = number(d);
        g_angleSnap = d;
        s.angleSnap = d;
        return w;
    }
    return "?";
}

// Mirror=X,Y (or -X): planes through the middle of the target along its own axes.
// DrawCut follow-up 2: X, Y, Z are `frame`'s axes and the planes go through its origin (cutFrameFor: the object's own
// frame, the world's, or the construction plane's; MirrorFrame=).
std::vector<ON_Plane> mirrorPlanes(const std::string& axes, const ON_Plane& frame, std::string& why)
{
    std::vector<ON_Plane> out;
    if (axes.empty() || lowerOf(axes) == "no" || lowerOf(axes) == "none") return out;
    const ON_3dPoint c = frame.origin;
    std::stringstream ss(axes);
    std::string a;
    while (std::getline(ss, a, ',')) {
        std::string t = lowerOf(a);
        if (!t.empty() && (t[0] == '-' || t[0] == '+')) t = t.substr(1);
        ON_3dVector n;
        if (t == "x") n = frame.xaxis;
        else if (t == "y") n = frame.yaxis;
        else if (t == "z") n = frame.zaxis;
        else {
            why = "Mirror is X, Y and/or Z (the axes MirrorFrame= picks: the object's own by default), e.g. Mirror=X or Mirror=X,Y.";
            return {};
        }
        out.push_back(ON_Plane(c, n));
    }
    return out;
}

// Mirror planes back to the axes text (X,Y ...) against the target's own axes; "No" when none.
std::string mirrorText(const std::vector<ON_Plane>& planes, const ON_Plane* frame)
{
    if (planes.empty()) return "No";
    std::string out;
    for (const ON_Plane& p : planes) {
        std::string a = "?";
        if (frame) {
            const ON_3dVector axes[3] = {frame->xaxis, frame->yaxis, frame->zaxis};
            for (int i = 0; i < 3; ++i)
                if (std::abs(axes[i] * p.zaxis) > 0.999) a = std::string(1, "XYZ"[i]);
        }
        out += (out.empty() ? "" : ",") + a;
    }
    return out;
}

// DrawCut follow-up 2: the frame a cutter's Mirror axes are read against: the one it was made in, else (older recipes)
// the object's own.
std::optional<ON_Plane> frameOfSpec(const CutSpec& s, const Object* target)
{
    if (s.frameSet) return s.frame;
    if (target) return cutFrameFor(*target, CutFrame::Object, ON_Plane::World_xy);
    return std::nullopt;
}

std::string lengthOrAuto(double v) { return v > 0 ? num(v) : "Auto"; }
std::string arrayText(const CutSpec& s)
{
    if (s.arrayCount <= 1 && s.arrayRows <= 1) return "No";
    std::string t = std::to_string(std::max(1, s.arrayCount)) + "," + lengthOrAuto(s.arraySpacing) + (s.arrayAxis ? ",Y" : ",X");
    if (s.arrayRows > 1) t += "," + std::to_string(s.arrayRows) + "," + lengthOrAuto(s.arrayRowSpacing);  // card DCUT-4: a grid
    return t;
}
// Card DCUT-4: count[,angle,turn].
std::string radialText(const CutSpec& s)
{
    if (s.radialCount <= 1) return "0";
    return std::to_string(s.radialCount) + "," + num(s.radialAngle) + "," + (s.radialTurn ? "Yes" : "No");
}
std::string depthText(const CutSpec& s)
{
    return s.depthKind == CutDepth::Through ? "Through" : s.depthKind == CutDepth::ToFace ? "ToFace" : num(s.depth);
}
std::string gridText() { return g_grid < 0 ? "Auto" : g_grid == 0 ? "Off" : num(g_grid); }

// The recipe's options as the prompt and the DrawCut panel show them (card DCUT-3), in the panel's order.
std::vector<OptionState> recipeOptions(const CutSpec& s, const std::string& mirror, bool square, bool fromCenter)
{
    using K = OptionState::Kind;
    std::vector<OptionState> o;
    o.push_back(valueOption("Mode", cutModeName(s.mode), K::Choice, {"Cut", "Join", "Slice", "Intersect", "Inset", "Knife", "Make", "Loop", "Gap"}));
    o.push_back(valueOption("Shape", cutShapeName(s.shape), K::Choice, {"Rect", "Circle", "Polygon", "Polyline", "Custom", "Curve", "Ring", "Plane"}));
    o.push_back(valueOption("Sides", std::to_string(s.sides), K::Number));
    // Card DCUT-4.
    o.push_back(valueOption("Corner", cutCornerName(s.corner), K::Choice, {"Auto", "Sharp", "Round", "Chamfer"}));
    o.push_back(valueOption("CornerSize", lengthOrAuto(s.cornerSize), K::Text));
    o.push_back(valueOption("CurveKind", s.curveThrough ? "Through" : "Control", K::Choice, {"Through", "Control"}));
    o.push_back(valueOption("RingWidth", num(ringWidthOf(s)), K::Number));
    o.push_back(valueOption("LoopWidth", lengthOrAuto(s.loopWidth), K::Text));
    o.push_back(valueOption("Profile", loopProfileName(s.profile), K::Choice, {"Square", "Round", "V"}));
    o.push_back(valueOption("LoopPlane", s.loopAcross ? "Across" : "Face", K::Choice, {"Across", "Face"}));
    o.push_back(valueOption("LoopOffset", num(s.loopOffset), K::Number));
    o.push_back(valueOption("From", fromCenter ? "Center" : "Corner", K::Choice, {"Corner", "Center"}));
    o.push_back(valueOption("Square", square ? "Yes" : "No", K::Toggle));
    o.push_back(valueOption("Align", cutAlignName(s.align), K::Choice, {"Surface", "View", "CPlane", "Object"}));
    o.push_back(valueOption("Depth", depthText(s), K::Text));
    o.push_back(valueOption("Offset", num(s.offset), K::Number));
    o.push_back(valueOption("Array", arrayText(s), K::Text));
    o.push_back(valueOption("Radial", radialText(s), K::Text));
    o.push_back(valueOption("Mirror", mirror.empty() ? "No" : mirror, K::Text));
    o.push_back(valueOption("MirrorFrame", cutFrameName(s.modFrame), K::Choice, {"Object", "World", "CPlane"}));  // follow-up 2
    o.push_back(valueOption("Fillet", num(s.fillet), K::Number));
    o.push_back(valueOption("Chamfer", num(s.chamfer), K::Number));
    o.push_back(valueOption("Side", cutSideName(s.side), K::Choice, {"None", "Top", "Bottom", "Both"}));
    o.push_back(valueOption("Thickness", num(s.thickness), K::Number));
    o.push_back(valueOption("Taper", num(s.taper), K::Number));
    o.push_back(valueOption("Wedge", s.wedge < 0 ? "No" : num(s.wedge), K::Text));
    o.push_back(valueOption("Angle", num(s.angle), K::Number));
    // Card MTOOLS.
    o.push_back(valueOption("Tilt", num(s.tilt), K::Number));
    o.push_back(valueOption("Roll", num(s.roll), K::Number));  // MTOOLS follow-up
    o.push_back(valueOption("Spin", num(s.spin), K::Number));
    o.push_back(valueOption("Flip", s.flip ? "Yes" : "No", K::Toggle));
    o.push_back(valueOption("Gap", num(gapWidthOf(s)), K::Number));
    o.push_back(valueOption("Lip", s.lipSharp ? "Sharp" : "Soft", K::Choice, {"Sharp", "Soft"}));
    o.push_back(valueOption("Live", s.live ? "Yes" : "No", K::Toggle));
    return o;
}

// ---- the face's grid and snap points (card DCUT-3) ----------------------------------------------------------------------

// A round step near `x`: 1, 2 or 5 times a power of ten.
double niceStep(double x)
{
    if (!(x > 0)) return 0;
    const double p = std::pow(10.0, std::floor(std::log10(x)));
    const double f = x / p;
    return p * (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10);
}

// A face's points to start or snap a cutter on: its middle (the middle of its outer border), its edges' middles and its
// corners, in `plane` (the drawing plane), and its grid: lines `step` apart through the middle, over the face's extent.
struct FaceSnaps {
    bool ok = false;
    ON_Plane plane;
    ON_3dPoint centre = ON_3dPoint::UnsetPoint;
    std::vector<ON_3dPoint> mids, corners;
    double step = 0;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;  // the face's extent in the plane, about the centre
};

FaceSnaps faceSnapsOf(const Document& doc, ObjectId id, int face, const ON_Plane* drawing)
{
    FaceSnaps fs;
    const Object* o = doc.find(id);
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = o ? polysurfaceOf(*o, holder) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return fs;
    const ON_BrepFace& f = b->m_F[face];
    const ON_BrepLoop* outer = f.OuterLoop();
    if (!outer) return fs;
    ON_BoundingBox ob;
    std::vector<const ON_BrepEdge*> edges;
    for (int ti = 0; ti < outer->TrimCount(); ++ti)
        if (const ON_BrepEdge* e = outer->Trim(ti)->Edge()) e->GetBoundingBox(ob, true), edges.push_back(e);
    if (!ob.IsValid()) return fs;
    if (drawing) {
        fs.plane = *drawing;
    } else if (!cutPlaneOnFace(*b, face, ob.Center(), fs.plane)) {
        return fs;
    }
    const bool flat = f.IsPlanar(nullptr, doc.absoluteTolerance());
    fs.centre = flat ? fs.plane.ClosestPointTo(ob.Center()) : pointOnFace(*b, face, ob.Center());
    if (!fs.centre.IsValid()) return fs;
    const double tol = doc.absoluteTolerance();
    auto add = [&](std::vector<ON_3dPoint>& to, const ON_3dPoint& p) {
        for (const ON_3dPoint& q : to)
            if (q.DistanceTo(p) <= tol) return;
        to.push_back(p);
    };
    double xmin = 1e300, xmax = -1e300, ymin = 1e300, ymax = -1e300;
    double cx = 0, cy = 0;
    fs.plane.ClosestPointTo(fs.centre, &cx, &cy);
    for (const ON_BrepEdge* e : edges) {
        add(fs.corners, e->PointAtStart());
        add(fs.corners, e->PointAtEnd());
        add(fs.mids, e->PointAt(e->Domain().Mid()));
        for (int i = 0; i <= 8; ++i) {
            double x = 0, y = 0;
            fs.plane.ClosestPointTo(e->PointAt(e->Domain().ParameterAt(i / 8.0)), &x, &y);
            xmin = std::min(xmin, x - cx), xmax = std::max(xmax, x - cx), ymin = std::min(ymin, y - cy), ymax = std::max(ymax, y - cy);
        }
    }
    fs.x0 = xmin, fs.x1 = xmax, fs.y0 = ymin, fs.y1 = ymax;
    if (flat) fs.step = g_grid < 0 ? niceStep(std::max(xmax - xmin, ymax - ymin) / 20) : g_grid;
    fs.ok = true;
    return fs;
}

// The snap near `p` (a point on the drawing plane) within `radius`: the face's middle, an edge's middle, a corner, else a
// crossing of the grid. Empty when none is that near.
struct FaceSnap {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    std::string name;
    int shape = 0;  // the cue's marker: 4 centre, 1 middle, 0 corner, 3 grid
    bool centre = false;
};
std::optional<FaceSnap> snapOnFace(const FaceSnaps& fs, const ON_3dPoint& p, double radius, bool grid)
{
    if (!fs.ok || !p.IsValid()) return std::nullopt;
    FaceSnap best;
    double bd = radius;
    auto look = [&](const ON_3dPoint& q, const char* name, int shape, bool centre) {
        const ON_3dPoint onPlane = fs.plane.ClosestPointTo(q);
        const double d = onPlane.DistanceTo(p);
        if (d <= bd) bd = d, best = {onPlane, name, shape, centre};
    };
    look(fs.centre, "Face Center", 4, true);
    for (const ON_3dPoint& q : fs.mids) look(q, "Edge Middle", 1, false);
    for (const ON_3dPoint& q : fs.corners) look(q, "Corner", 0, false);
    if (best.point.IsValid()) return best;
    if (grid && fs.step > 0) {
        double cx = 0, cy = 0, x = 0, y = 0;
        fs.plane.ClosestPointTo(fs.centre, &cx, &cy);
        fs.plane.ClosestPointTo(p, &x, &y);
        const double gx = cx + std::round((x - cx) / fs.step) * fs.step, gy = cy + std::round((y - cy) / fs.step) * fs.step;
        const ON_3dPoint q = fs.plane.PointAt(gx, gy);
        if (q.DistanceTo(p) <= radius) return FaceSnap{q, "Grid", 3, false};
    }
    return std::nullopt;
}

// The grid's lines and the snap points as preview marks (light lines, green dots), over the face's extent.
void addFaceGrid(Preview& p, const FaceSnaps& fs)
{
    if (!fs.ok) return;
    double cx = 0, cy = 0;
    fs.plane.ClosestPointTo(fs.centre, &cx, &cy);
    if (fs.step > 0) {
        PreviewMarks g;
        g.color = ON_Color(150, 156, 160);
        g.width = 1.0f;
        const int nx0 = int(std::ceil(fs.x0 / fs.step - 1e-9)), nx1 = int(std::floor(fs.x1 / fs.step + 1e-9));
        const int ny0 = int(std::ceil(fs.y0 / fs.step - 1e-9)), ny1 = int(std::floor(fs.y1 / fs.step + 1e-9));
        if (nx1 - nx0 <= 60 && ny1 - ny0 <= 60) {
            auto line = [&](double ax, double ay, double bx, double by) {
                g.curves.push_back(std::make_shared<ON_LineCurve>(fs.plane.PointAt(cx + ax, cy + ay), fs.plane.PointAt(cx + bx, cy + by)));
            };
            for (int i = nx0; i <= nx1; ++i) line(i * fs.step, fs.y0, i * fs.step, fs.y1);
            for (int j = ny0; j <= ny1; ++j) line(fs.x0, j * fs.step, fs.x1, j * fs.step);
            p.marks.push_back(std::move(g));
        }
    }
    PreviewMarks d;
    d.color = ON_Color(40, 170, 60);
    d.width = 1.0f;
    d.dots.push_back(fs.centre);
    for (const ON_3dPoint& q : fs.mids) d.dots.push_back(q);
    for (const ON_3dPoint& q : fs.corners) d.dots.push_back(q);
    if (d.dots.size() <= 200) p.marks.push_back(std::move(d));
}

const ON_Brep* brepTarget(const Object& o, std::unique_ptr<ON_Brep>& holder) { return polysurfaceOf(o, holder); }

// The face of `b` nearest p.
int nearestFace(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double bd = 1e300;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_3dPoint q = pointOnFace(b, f, p);
        if (!q.IsValid()) continue;
        const double d = q.DistanceTo(p);
        if (d < bd) bd = d, best = f;
    }
    return best;
}

// The point on the target's surface straight along -n from above p (p itself when nothing is hit).
ON_3dPoint ontoTop(const ON_Brep* b, const ON_3dPoint& p, const ON_3dVector& n)
{
    if (!b) return p;
    const double R = 2 * std::max(1.0, b->BoundingBox().Diagonal().Length());
    ON_3dPoint start = p - n * ((p - b->BoundingBox().Center()) * n) + n * R;
    const double t = rayToBrep(*b, start, -n, 2 * R + R);
    return t >= 0 ? start - n * t : p;
}

// ---------------------------------------------------------------------------------------------------- DrawCut

class DrawCutCommand : public Command {
public:
    const char* name() const override { return "DrawCut"; }
    ~DrawCutCommand() override
    {
        if (m_cutting) m_cutting->cancel = true;
        if (m_previewWork) m_previewWork->cancel = true;
    }

    // DrawCut follow-up 2: the exact preview started once the changes stop for kPreviewWaitMs, drawn when it is ready.
    bool poll(std::string&) override
    {
        bool redraw = false;
        if (m_previewWork && m_previewWork->done) {
            m_readyKey = m_previewWorkKey;
            m_previewWork.reset();
            if (m_readyKey == m_wantKey) m_previewDirty = true, redraw = true;
        }
        if (!m_previewWork && m_pending && msSince(m_pendingAt) >= kPreviewWaitMs) {
            m_previewWork = startWork(std::move(m_pending));
            m_previewWorkKey = m_pendingKey;
            m_pending = nullptr;
            m_pendingKey.clear();
        }
        return redraw;
    }

    // DrawCut follow-up 2: the background cut done: applied (drawCut finds its Booleans kept).
    std::optional<Step> pollStep(CommandContext& ctx) override
    {
        if (!m_cutting || !m_cutting->done) return std::nullopt;
        learnCutTime(msSince(m_cutting->t0), m_cuttingCopies);
        m_cutting.reset();
        m_warmed = true;
        return run(ctx);
    }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_spec = defaultsSpec();  // card DCUT-3: the defaults set in the DrawCut panel (CutSpec{} until then)
        m_spec.plane = ON_Plane::World_xy;
        m_spec.angleSnap = g_angleSnap;
        m_mirror = g_defaultMirror;
        m_square = g_defaultSquare;
        m_fromCenter = g_defaultFromCenter;
        m_depthGiven = g_defaultDepthGiven;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry && !ON_Curve::Cast(o->geometry.get())) m_target = id;
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) said += take(ctx, w);
        if (!said.empty() && m_failed) return {Step::State::Cancelled, {}, said};
        if (oneLine() && !ctx.optionsWaiting) return run(ctx);
        if (m_target && m_planeAsked()) {
            std::string why;
            if (resolvePlane(ctx, why)) m_stage = haveShape() ? (depthReady() ? Stage::Pause : Stage::Depth) : Stage::Shape;
            else said += why;
        }
        Step st = cont(ctx, said);
        // Options typed with the name come one by one after this (CommandRunner::applyHeld); then Enter runs it.
        if (ctx.optionsWaiting) st.prompt.enterAfterOptions = true;
        m_heldOptions = ctx.optionsWaiting;  // card 58G: until the first input that is not one of them
        return st;
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        m_heldOptions = m_heldOptions && in.kind == Input::Kind::Text && in.text.find('=') != std::string::npos;
        if (m_cutting) {  // DrawCut follow-up 2: cutting in the background: only Escape, which stops it
            if (in.kind != Input::Kind::Escape) return cont(ctx, {});
            m_cutting->cancel = true;
            m_cutting.reset();
            return {Step::State::Cancelled, {}, "DrawCut: stopped; nothing was cut."};
        }
        if (m_askingLong) {  // DrawCut follow-up 2: a long cut asked about: Enter cuts, Escape goes back to the pause
            m_askingLong = false;
            if (in.kind == Input::Kind::Enter) {
                m_longConfirmed = true;
                return run(ctx);
            }
            if (in.kind == Input::Kind::Escape) return cont(ctx, "DrawCut: not cut; fewer copies make it quicker.");
        }
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Center) {  // card DCUT-4: back to the pause, the centre as it was
                m_stage = Stage::Pause;
                return cont(ctx, {});
            }
            if ((m_stage == Stage::Pause || m_stage == Stage::Depth) && m_spec.mode == CutMode::Loop) {
                m_stage = Stage::Face;  // a loop has no shape to draw again: its place is picked again
                return cont(ctx, {});
            }
            if (m_stage == Stage::Pause || m_stage == Stage::Depth) {
                m_stage = Stage::Shape;
                m_poly.clear();
                return cont(ctx, {});
            }
            if (m_stage == Stage::Shape) {
                m_stage = Stage::Face;
                m_poly.clear();
                m_infer.reset();
                return cont(ctx, {});
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (in.kind == Input::Kind::Drag && m_stage == Stage::Pause) return dragHandle(ctx, in);  // card DCUT-3
        if (in.kind == Input::Kind::Text && m_stage == Stage::Pause && m_spec.shape == CutShape::Plane && in.text.find('=') == std::string::npos) {
            // MTOOLS follow-up: a number after a drag of the plane's gizmo sets that drag (degrees, or a length).
            const auto n = nums(in.text);
            if (n.size() == 1 && planeTyped(ctx, n[0])) return cont(ctx, {});
        }
        if (in.kind == Input::Kind::Text && (m_stage == Stage::Face || m_stage == Stage::Shape) && m_infer.typed(in.text)) return cont(ctx, {});
        if (in.kind == Input::Kind::Text && m_stage == Stage::Shape && in.text.find('=') == std::string::npos) {
            // A length typed while drawing (card DCUT-2): the polyline's next point that far the way the cursor shows, a
            // circle's or polygon's radius, a rectangle's width,height.
            const auto n = nums(in.text);
            if (n.size() == 1 && (m_spec.shape == CutShape::Polyline || m_spec.shape == CutShape::Curve)) {
                if (!(n[0] > 0)) return cont(ctx, "Type a length above zero.");
                if (m_poly.empty()) m_poly.push_back(ON_2dPoint(0, 0));
                return polyPoint(ctx, m_poly.back() + n[0] * typedWay());
            }
            if (n.size() == 1 && (m_spec.shape == CutShape::Circle || m_spec.shape == CutShape::Polygon || m_spec.shape == CutShape::Ring)) {
                if (!(n[0] > 0)) return cont(ctx, "Type a radius above zero.");
                m_spec.radius = n[0];
                if (m_spec.shape == CutShape::Polygon && m_lastWay) m_spec.angle = std::atan2(m_lastWay->y, m_lastWay->x) * 180.0 / ON_PI;
                m_shapeGiven = true;
                m_infer.reset();
                m_stage = depthReady() ? Stage::Pause : Stage::Depth;
                m_previewDirty = true;
                return cont(ctx, {});
            }
            if (n.size() == 2 && m_spec.shape == CutShape::Rect) {
                if (!(n[0] > 0) || !(n[1] > 0)) return cont(ctx, "Type width,height above zero.");
                m_spec.width = n[0], m_spec.height = n[1];
                m_shapeGiven = true;
                m_infer.reset();
                m_stage = depthReady() ? Stage::Pause : Stage::Depth;
                m_previewDirty = true;
                return cont(ctx, {});
            }
        }
        if (in.kind == Input::Kind::Text) {
            std::string said;
            std::istringstream is(in.text);
            std::string w;
            while (is >> w) said += take(ctx, w);
            if (m_failed) {
                m_failed = false;
                // Card 58G (item 21): a value refused among the options typed with the name (DrawCut Shape=Slot ...)
                // stops the command: the cut it would make is not the one asked for. Typed at a prompt, it asks again.
                if (m_heldOptions) return {Step::State::Cancelled, {}, said + "Nothing was done."};
                return cont(ctx, said);
            }
            if (m_stage == Stage::Face && oneLine() && !ctx.optionsWaiting) return run(ctx);
            if (m_target && m_planeAsked() && (m_stage == Stage::Face || !m_planeResolved)) {
                std::string why;
                if (resolvePlane(ctx, why)) {
                    if (m_stage == Stage::Face) m_stage = haveShape() ? (depthReady() ? Stage::Pause : Stage::Depth) : Stage::Shape;
                } else {
                    said += why;
                }
            }
            if (m_stage == Stage::Shape && haveShape()) m_stage = depthReady() ? Stage::Pause : Stage::Depth;
            if (m_stage == Stage::Depth && depthReady()) m_stage = Stage::Pause;
            m_previewDirty = true;
            return cont(ctx, said);
        }
        if ((in.kind == Input::Kind::Face || in.kind == Input::Kind::Point) && m_stage == Stage::Center) {
            // Card DCUT-4: the radial copies' centre, snapped to a face's middle (an edge's middle, a corner) when near.
            ON_3dPoint c = in.point;
            std::optional<FaceSnap> snap;
            if (in.kind == Input::Kind::Face && in.object) snap = firstSnap(ctx, in.point, in.object, in.part);
            if (!snap) snap = snapOnFace(m_faceSnaps, m_spec.plane.ClosestPointTo(c), snapRadius(ctx, c, m_faceSnaps), false);
            if (snap) c = snap->point;
            m_spec.radialCenter = c;
            if (m_spec.radialCount < 2) m_spec.radialCount = 6;
            m_stage = Stage::Pause;
            m_previewDirty = true;
            return cont(ctx, {});
        }
        if (in.kind == Input::Kind::Face && in.object && m_stage == Stage::Face) {
            m_target = ObjectId(in.object);
            m_face = in.part;
            m_faceName.clear();
            // Card DCUT-3: the face's middle, an edge's middle, a corner or the grid first (started at the middle, the
            // rectangle is drawn from its centre); else the first point inferred as Sketch drawing infers (a corner, an
            // edge's middle, level with one ...).
            const auto fsnap = firstSnap(ctx, in.point, in.object, in.part);
            m_at = fsnap ? fsnap->point : facePoint(ctx, in.point, std::make_pair(in.object, in.part));
            if (fsnap && fsnap->centre) m_fromCenter = true;
            m_infer.reset();
            m_center2.reset();
            std::string why;
            if (!resolvePlane(ctx, why, true)) return cont(ctx, why);
            m_stage = haveShape() ? (depthReady() ? Stage::Pause : Stage::Depth) : Stage::Shape;
            m_poly.clear();
            m_previewDirty = true;
            return cont(ctx, {});
        }
        if ((in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) && m_stage == Stage::Shape) {
            // Anywhere on the drawing plane, on the face or past it (card DCUT-2): the cutter may run over an edge.
            const auto face = in.kind == Input::Kind::Face ? std::optional(std::make_pair(in.object, in.part)) : std::nullopt;
            const ON_3dPoint q = planePoint(ctx, in.point, face).point;
            m_infer.reset();
            return shapePoint(ctx, q);
        }
        if (in.kind == Input::Kind::Point && m_stage == Stage::Depth) {
            const double d = gridDepth(std::abs((in.point - m_spec.plane.origin) * m_spec.plane.zaxis));  // card DCUT-3: in grid steps
            if (d > ctx.doc.absoluteTolerance()) m_spec.depthKind = CutDepth::Value, m_spec.depth = d;
            m_depthGiven = true;
            m_stage = Stage::Pause;
            m_previewDirty = true;
            return cont(ctx, {});
        }
        if (in.kind == Input::Kind::Enter) {
            switch (m_stage) {
            case Stage::Face:
                if (oneLine()) return run(ctx);
                return cont(ctx, "Click a face of a solid to draw on (or give Face= and Center=).");
            case Stage::Center:
                m_stage = Stage::Pause;
                return cont(ctx, {});
            case Stage::Shape:
                if ((m_spec.shape == CutShape::Polyline || m_spec.shape == CutShape::Curve) && m_poly.size() >= 2) return finishPolyline(ctx);
                return cont(ctx, "Draw the shape, or type its size (Size=w,h, Radius=r, Points=x,y;...).");
            case Stage::Depth:
                if (m_spec.mode == CutMode::Join) {
                    m_spec.depthKind = CutDepth::Value;
                    if (!(m_spec.depth > 0)) m_spec.depth = 5;
                } else {
                    m_spec.depthKind = CutDepth::Through;
                }
                m_depthGiven = true;
                m_stage = Stage::Pause;
                m_previewDirty = true;
                return cont(ctx, {});
            case Stage::Pause: return run(ctx);
            }
        }
        return cont(ctx, {});
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview p;
        if (m_stage == Stage::Face) {
            // The first point's inference on the face under the cursor, with the face's grid and snap points (card DCUT-3).
            if (!cursor.IsValid() || !ctx.faceUnderCursor) return p;
            const auto [obj, face] = *ctx.faceUnderCursor;
            const FaceSnaps fs = faceSnapsOf(ctx.doc, ObjectId(obj), face, nullptr);
            addFaceGrid(p, fs);
            if (const auto s = firstSnap(ctx, cursor, obj, face)) {
                addSnapCue(p, *s);
                return p;
            }
            const auto r = faceInfer(ctx, cursor, *ctx.faceUnderCursor);
            if (r) addSketchCue(p, ctx.doc, ctx, *r, std::nullopt, {});
            return p;
        }
        if (m_stage == Stage::Shape) {
            if (!cursor.IsValid()) return p;
            CutSpec s = m_spec;
            addFaceGrid(p, m_faceSnaps);
            const Placed pl = planePoint(ctx, cursor, std::nullopt);
            const ON_3dPoint q = pl.point;
            for (const ON_2dPoint& v : m_poly) p.markers.push_back(s.plane.PointAt(v.x, v.y));
            p.markers.push_back(s.plane.origin);
            std::string dim;
            if (shapeFrom(s, q)) {
                std::string why;
                auto c = cutOutline(s, ctx.doc.absoluteTolerance(), why);
                if (c) p.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
                dim = readout(s);
                if (s.shape == CutShape::Polyline || s.shape == CutShape::Curve) {
                    const ON_3dPoint last = m_poly.empty() ? s.plane.origin : s.plane.PointAt(m_poly.back().x, m_poly.back().y);
                    dim = lengthText(ctx.doc, last.DistanceTo(q));
                } else {
                    coarseInto(p, ctx, s);  // card DCUT-3: the cut as it would be, at once (the mode shows)
                }
            }
            p.readout = dim;
            if (pl.snap) addSnapCue(p, *pl.snap);
            else addSketchCue(p, ctx.doc, ctx, pl.inferred, pl.from, dim);
            if (p.sketch) {
                p.sketch->cursor = q;
                p.sketch->dimension = dim;
                p.sketch->axisPlane = sketchAxisPlane(s.plane.zaxis);
                if (pl.angleSnapped) p.sketch->lines.push_back({{pl.from ? *pl.from : s.plane.origin, q}, ON_Color(120, 120, 120), true});
            }
            return p;
        }
        if (m_stage == Stage::Center) {
            // Card DCUT-4: the cutter as it is, the face's snap points, the centre under the cursor and the copies about it.
            refreshPreview(ctx);
            p = m_cached;
            ON_3dPoint c = cursor;
            std::optional<FaceSnap> snap;
            if (ctx.faceUnderCursor) snap = firstSnap(ctx, cursor, ctx.faceUnderCursor->first, ctx.faceUnderCursor->second);
            if (!snap && cursor.IsValid()) snap = snapOnFace(m_faceSnaps, m_spec.plane.ClosestPointTo(cursor), snapRadius(ctx, cursor, m_faceSnaps), false);
            if (snap) c = snap->point, addSnapCue(p, *snap);
            addFaceGrid(p, m_faceSnaps);
            if (c.IsValid()) {
                CutSpec s = m_spec;
                s.radialCenter = c;
                if (s.radialCount < 2) s.radialCount = 6;
                std::string why;
                if (auto o = cutOutline(s, ctx.doc.absoluteTolerance(), why))
                    for (const ON_Xform& x : cutCopyTransforms(s, nullptr, ctx.doc.absoluteTolerance())) {
                        std::unique_ptr<ON_Curve> k(o->DuplicateCurve());
                        k->Transform(x);
                        p.curves.push_back(std::shared_ptr<const ON_Curve>(k.release()));
                    }
                p.markers.push_back(c);
            }
            p.readout = "radial centre";
            return p;
        }
        if (m_stage == Stage::Depth) {
            std::string why;
            auto c = cutOutline(m_spec, ctx.doc.absoluteTolerance(), why);
            double d = (cursor - m_spec.plane.origin) * m_spec.plane.zaxis;
            d = (d < 0 ? -1 : 1) * gridDepth(std::abs(d));
            if (c) {
                std::shared_ptr<const ON_Curve> top(c->DuplicateCurve());
                c->Translate(m_spec.plane.zaxis * d);
                p.curves.push_back(top);
                p.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
            }
            p.guides.push_back({m_spec.plane.origin, m_spec.plane.origin + m_spec.plane.zaxis * d});
            if (std::abs(d) > ctx.doc.absoluteTolerance()) {
                CutSpec s = m_spec;
                s.depthKind = CutDepth::Value, s.depth = std::abs(d);
                coarseInto(p, ctx, s);
            }
            p.readout = "depth " + lengthText(ctx.doc, std::abs(d)) + " (Enter: through)";
            return p;
        }
        if (m_stage == Stage::Pause) {
            if (m_dragging) {
                // Card DCUT-3: dragging a handle: the cutter and the coarse cut (the exact one when the handle is let go).
                std::string why;
                const double tol = ctx.doc.absoluteTolerance();
                const Object* o = ctx.doc.find(m_target);
                std::unique_ptr<ON_Brep> holder;
                const ON_Brep* b = o ? polysurfaceOf(*o, holder) : nullptr;
                CutSpec s = m_spec;
                if (b && s.depthKind != CutDepth::Value) s.depthKind = CutDepth::Value, s.depth = farDepth(*o, s.plane);
                CutterBuild cb = buildCutter(s, nullptr, tol);
                ON_Plane cutPl;
                if (s.shape == CutShape::Plane && o && cutPlaneOf(s, cutPl)) planeShapeInto(p, cutPl, o->geometry->BoundingBox());  // MTOOLS follow-up
                else if (cb.solid)
                    for (int e = 0; e < cb.solid->m_E.Count(); ++e)
                        if (ON_Curve* c = cb.solid->m_E[e].DuplicateCurve()) p.curves.push_back(std::shared_ptr<const ON_Curve>(c));
                p.highlight = true;
                coarseInto(p, ctx, m_spec);
                p.readout = std::string(cutModeName(m_spec.mode)) + " " + readout(m_spec) + " (coarse while dragging)";
            } else {
                refreshPreview(ctx);
                p = m_cached;
            }
            for (const HandleGeo& h : handleGeos(ctx)) {
                Preview::Handle ph;
                ph.base = h.base, ph.tip = h.tip, ph.text = h.text;
                ph.style = h.style, ph.color = h.color, ph.path = h.path;
                ph.active = m_dragging && h.kind == m_grab;
                if (ph.active && ph.text.empty() && h.style != 4) ph.text = handleName(h.kind);
                p.moreHandles.push_back(ph);
            }
            return p;
        }
        return p;
    }

    // ---- card DCUT-3: the panel's switches, the face's snaps, the handles, the coarse preview ----

    // Called by the window when the panel or the command line changed the shape mid-draw: see take().
    // Card DCUT-4: an array's spacing and count, its rows' spacing and count.
    // MTOOLS follow-up: the cutting plane's gizmo: along its normal (an arrow), in it (the square in the middle), turned
    // about its x (red arc) and y (green arc) and spun about its normal (blue ring); a click on the red side flips it.
    enum class Handle {
        Depth, Wedge, Fillet, Move, Rotate, ArraySpacing, ArrayCount, RowSpacing, RowCount, Tilt,
        PlaneMove, PlaneSlide, PlaneTurnX, PlaneTurnY, PlaneSpin, PlaneFlip
    };
    struct HandleGeo {
        Handle kind;
        ON_3dPoint base, tip;
        ON_3dVector dir;
        std::string text;
        int style = 0, color = -1;  // Prompt::DragHandle's
        std::vector<ON_3dPoint> path;
    };

    // How far the target reaches below the drawing plane (a Through cutter's depth for the coarse preview).
    static double farDepth(const Object& o, const ON_Plane& pl)
    {
        const ON_BoundingBox bb = o.geometry->BoundingBox();
        ON_3dPoint corners[8];
        bb.GetCorners(corners);
        double far = 0;
        for (const ON_3dPoint& q : corners) far = std::max(far, (pl.origin - q) * pl.zaxis);
        return far * 1.02 + 1e-3 * std::max(1.0, bb.Diagonal().Length());
    }

    static const char* handleName(Handle h)
    {
        switch (h) {
        case Handle::Tilt: return "tilt";  // card MTOOLS
        case Handle::PlaneMove: return "offset";
        case Handle::PlaneSlide: return "slide";
        case Handle::PlaneTurnX: return "turn about x";
        case Handle::PlaneTurnY: return "turn about y";
        case Handle::PlaneSpin: return "spin";
        case Handle::PlaneFlip: return "flip";
        case Handle::Depth: return "depth";
        case Handle::Wedge: return "wedge";
        case Handle::Fillet: return "fillet";
        case Handle::Move: return "move";
        case Handle::Rotate: return "turn";
        case Handle::ArraySpacing: return "spacing";
        case Handle::ArrayCount: return "count";
        case Handle::RowSpacing: return "row spacing";
        case Handle::RowCount: return "rows";
        }
        return "";
    }

    // The coarse cut (mesh Boolean of the target's coarse mesh) drawn red into p.
    void coarseInto(Preview& p, const CommandContext& ctx, CutSpec s) const
    {
        if (!g_preview || s.mode == CutMode::Make || s.mode == CutMode::Knife) return;
        const Object* o = ctx.doc.find(m_target);
        if (!o || !o->geometry) return;
        const double tol = ctx.doc.absoluteTolerance();
        if (s.depthKind != CutDepth::Value) s.depthKind = CutDepth::Value, s.depth = farDepth(*o, s.plane);
        if (s.mode == CutMode::Inset || s.mode == CutMode::Slice) {
            if (s.mode == CutMode::Inset) s.depth = std::max(s.thickness, tol * 10);
            s.mode = CutMode::Cut;
        }
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* body = s.mode == CutMode::Loop ? polysurfaceOf(*o, holder) : nullptr;  // card DCUT-4: a loop needs the object
        if (s.mode == CutMode::Loop && m_spec.depthKind != CutDepth::Value) s.depthKind = m_spec.depthKind;
        CutterBuild cb = buildCutter(s, body, tol);
        if (!cb.solid) return;
        const CoarseCut cc = coarseCutPreview(o->geometry, *cb.solid, s.mode, tol);
        m_lastCoarseMs = cc.ms;
        if (!cc.ok) return;
        PreviewMarks mk;
        mk.color = ON_Color(232, 71, 43);
        mk.width = 2.0f;
        for (const ON_Polyline& e : cc.edges) mk.curves.push_back(std::make_shared<ON_PolylineCurve>(e));
        p.marks.push_back(std::move(mk));
    }

    // Card DCUT-4: the loop's depth as it would be cut now.
    double loopDepthNow(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_target);
        return loopDepthOf(m_spec, o && o->geometry ? o->geometry->BoundingBox() : ON_BoundingBox());
    }

    // Depth in the grid's steps (the face's grid on): at least one step.
    double gridDepth(double d) const
    {
        const double step = m_faceSnaps.ok ? m_faceSnaps.step : 0;
        if (!(step > 0)) return d;
        return std::max(step, std::round(d / step) * step);
    }

    // How near (world) a snap takes the cursor: about ten pixels, else 1.5% of the face's size.
    double snapRadius(const CommandContext& ctx, const ON_3dPoint& at, const FaceSnaps& fs) const
    {
        if (ctx.pixelSize) {
            const double px = ctx.pixelSize(at);
            if (px > 0 && std::isfinite(px)) return 10 * px;
        }
        const double size = fs.ok ? std::max(fs.x1 - fs.x0, fs.y1 - fs.y0) : 0;
        return std::max(10 * ctx.doc.absoluteTolerance(), 0.015 * size);
    }

    // The first point's snap on a face (its middle, an edge's middle, a corner, then the grid), or none.
    std::optional<FaceSnap> firstSnap(const CommandContext& ctx, const ON_3dPoint& at, std::uint64_t obj, int face) const
    {
        const FaceSnaps fs = faceSnapsOf(ctx.doc, ObjectId(obj), face, nullptr);
        if (!fs.ok) return std::nullopt;
        const ON_3dPoint q = fs.plane.ClosestPointTo(at);
        return snapOnFace(fs, q, snapRadius(ctx, q, fs), true);
    }

    static void addSnapCue(Preview& p, const FaceSnap& s)
    {
        if (!p.sketch) p.sketch = Preview::SketchCue{};
        p.sketch->marks.push_back({s.point, s.shape, ON_Color(40, 170, 60), s.name});
        p.sketch->cursor = s.point;
    }

    // The outline's extent along the shape's own x (for the wedge handle) and its size.
    bool outlineSpan(const CommandContext& ctx, ON_3dVector& wx, double& umin, double& umax, double& size) const
    {
        std::string why;
        if (m_spec.mode == CutMode::Loop) {  // card DCUT-4: no outline; the handles sized by the loop's width
            const Object* o = ctx.doc.find(m_target);
            const double w = loopWidthOf(m_spec, o && o->geometry ? o->geometry->BoundingBox() : ON_BoundingBox());
            wx = m_spec.plane.xaxis;
            size = 10 * w;
            umin = -size / 2, umax = size / 2;
            return true;
        }
        auto c = cutOutline(m_spec, ctx.doc.absoluteTolerance(), why);
        if (!c) return false;
        const double a = m_spec.angle * ON_PI / 180.0;
        wx = std::cos(a) * m_spec.plane.xaxis + std::sin(a) * m_spec.plane.yaxis;
        if (m_spec.shape != CutShape::Rect && m_spec.shape != CutShape::Polygon) wx = m_spec.plane.xaxis;
        umin = 1e300, umax = -1e300;
        const ON_Interval d = c->Domain();
        for (int i = 0; i <= 64; ++i) {
            const double u = (c->PointAt(d.ParameterAt(i / 64.0)) - m_spec.plane.origin) * wx;
            umin = std::min(umin, u), umax = std::max(umax, u);
        }
        size = std::max(c->BoundingBox().Diagonal().Length(), 10 * ctx.doc.absoluteTolerance());
        return umax > umin;
    }

    // A corner of the outline to hang the fillet handle on, with the way into the shape there.
    bool filletCorner(ON_3dPoint& corner, ON_3dVector& in) const
    {
        const ON_Plane& pl = m_spec.plane;
        ON_2dPoint c, prev, next;
        if (m_spec.shape == CutShape::Rect) {
            const double a = m_spec.angle * ON_PI / 180.0, ca = std::cos(a), sa = std::sin(a);
            const double x = m_spec.fromCenter ? m_spec.width / 2 : m_spec.width, y = m_spec.fromCenter ? m_spec.height / 2 : m_spec.height;
            const double cx = m_spec.fromCenter ? 0 : m_spec.width / 2, cy = m_spec.fromCenter ? 0 : m_spec.height / 2;
            corner = pl.PointAt(x * ca - y * sa, x * sa + y * ca);
            in = pl.PointAt(cx * ca - cy * sa, cx * sa + cy * ca) - corner;
            return in.Unitize();
        }
        if (m_spec.shape == CutShape::Polygon) {
            const double a = m_spec.angle * ON_PI / 180.0;
            corner = pl.PointAt(m_spec.radius * std::cos(a), m_spec.radius * std::sin(a));
            in = pl.origin - corner;
            return in.Unitize();
        }
        if (m_spec.shape == CutShape::Polyline && m_spec.closed && m_spec.points.size() >= 3) {
            const auto& pts = m_spec.points;
            ON_2dPoint mid(0, 0);
            for (const auto& q : pts) mid += q;
            mid = mid / double(pts.size());
            corner = pl.PointAt(pts[0].x, pts[0].y);
            in = pl.PointAt(mid.x, mid.y) - corner;
            return in.Unitize();
        }
        return false;
    }

    // MTOOLS follow-up: the target's box (the plane is drawn inside it, the gizmo sized by it).
    ON_BoundingBox targetBox(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_target);
        return o && o->geometry ? o->geometry->BoundingBox() : ON_BoundingBox();
    }
    // The gizmo's frame: the cutting plane's, with y unflipped (into the object as drawn) and z = x cross y.
    struct GizmoFrame {
        ON_3dPoint c;
        ON_3dVector x, y, n;  // n: towards the side taken away
        double r = 1;         // the gizmo's size
    };
    std::optional<GizmoFrame> gizmoFrame(const CommandContext& ctx, const CutSpec& s) const
    {
        ON_Plane cp;
        if (!cutPlaneOf(s, cp)) return std::nullopt;
        GizmoFrame g;
        g.c = cp.origin, g.x = cp.xaxis, g.y = s.flip ? -cp.yaxis : ON_3dVector(cp.yaxis), g.n = cp.zaxis;
        const ON_BoundingBox bb = targetBox(ctx);
        g.r = bb.IsValid() ? 0.22 * bb.Diagonal().Length() : 10;
        if (!(g.r > 0)) g.r = 1;
        return g;
    }
    // The side of the box past the plane (what is cut away), as the box's faces cut by the plane.
    static std::vector<std::vector<ON_3dPoint>> removedSide(const ON_Plane& cp, const ON_BoundingBox& box0, double margin)
    {
        std::vector<std::vector<ON_3dPoint>> out;
        if (!box0.IsValid()) return out;
        ON_BoundingBox box = box0;
        box.m_min -= ON_3dVector(margin, margin, margin), box.m_max += ON_3dVector(margin, margin, margin);
        ON_3dPoint c[8];
        box.GetCorners(c);
        static const int F[6][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
        for (const auto& f : F) {
            std::vector<ON_3dPoint> poly;
            for (int i = 0; i < 4; ++i) {
                const ON_3dPoint a = c[f[i]], b = c[f[(i + 1) % 4]];
                const double da = (a - cp.origin) * cp.zaxis, db = (b - cp.origin) * cp.zaxis;
                if (da >= 0) poly.push_back(a);
                if ((da >= 0) != (db >= 0)) poly.push_back(a + (b - a) * (da / (da - db)));
            }
            if (poly.size() >= 3) out.push_back(poly);
        }
        return out;
    }
    std::vector<HandleGeo> planeGizmo(const CommandContext& ctx) const
    {
        std::vector<HandleGeo> out;
        const auto g = gizmoFrame(ctx, m_spec);
        if (!g) return out;
        const double R = g->r, ring = 0.8 * R;
        const ON_3dPoint c = g->c;
        const bool held = m_dragging || m_grabbing;
        auto label = [&](Handle k, const std::string& t) { return held && m_grab == k ? t : std::string(); };
        auto arc = [&](const ON_3dVector& from, const ON_3dVector& up, double rad, double a0, double a1) {
            std::vector<ON_3dPoint> pts;
            const int n = std::max(12, int(std::ceil(std::abs(a1 - a0) / 5)));
            for (int i = 0; i <= n; ++i) {
                const double a = (a0 + (a1 - a0) * i / n) * ON_PI / 180.0;
                pts.push_back(c + rad * (std::cos(a) * from + std::sin(a) * up));
            }
            return pts;
        };
        // The removed side of the object's box, tinted (a click flips the plane).
        const ON_BoundingBox bb = targetBox(ctx);
        ON_Plane cp(c, g->x, ON_CrossProduct(g->n, g->x));
        for (auto& f : removedSide(cp, bb, 0)) {
            HandleGeo h{Handle::PlaneFlip, c, c, g->n, ""};
            h.style = 4, h.color = 4, h.path = std::move(f);
            out.push_back(std::move(h));
        }
        {  // spin: a blue ring round the normal
            HandleGeo h{Handle::PlaneSpin, c, c + g->x * R, g->x, label(Handle::PlaneSpin, "spin " + num(m_shownAngle) + "°")};
            h.style = 1, h.color = 2, h.path = arc(g->x, g->y, R, 0, 360);
            out.push_back(std::move(h));
        }
        {  // turn about x: a red arc across the plane on its y side
            HandleGeo h{Handle::PlaneTurnX, c, c + g->y * ring, g->x, label(Handle::PlaneTurnX, "about x " + num(m_shownAngle) + "°")};
            h.style = 1, h.color = 0, h.path = arc(g->y, g->n, ring, -50, 50);
            out.push_back(std::move(h));
        }
        {  // turn about y: a green arc across the plane on its x side
            HandleGeo h{Handle::PlaneTurnY, c, c + g->x * ring, g->y, label(Handle::PlaneTurnY, "about y " + num(m_shownAngle) + "°")};
            h.style = 1, h.color = 1, h.path = arc(g->x, g->n, ring, -50, 50);
            out.push_back(std::move(h));
        }
        {  // along the normal: a blue arrow with its shaft through the middle
            HandleGeo h{Handle::PlaneMove, c - g->n * (0.35 * R), c + g->n * R, g->n, label(Handle::PlaneMove, "offset " + lengthText(ctx.doc, m_spec.offset))};
            h.style = 3, h.color = 2;
            out.push_back(std::move(h));
        }
        {  // in the plane: the small square in the middle
            const double q = 0.07 * R;
            HandleGeo h{Handle::PlaneSlide, c, c, g->n, label(Handle::PlaneSlide, "slide " + lengthText(ctx.doc, m_shownSlide))};
            h.style = 2, h.color = 3;
            h.path = {c + q * (g->x + g->y), c + q * (-g->x + g->y), c + q * (-g->x - g->y), c + q * (g->x - g->y)};
            out.push_back(std::move(h));
        }
        return out;
    }

    // MTOOLS follow-up: the plane turned by `deg` about `axis` through the gizmo's middle, or moved by `move` (world), from
    // the spec at the press; the middle stays where it was for a turn.
    void planeFromGrab(const CommandContext& ctx, const ON_3dVector& axis, double deg, const ON_3dVector& move)
    {
        const auto g0 = gizmoFrame(ctx, m_grabSpec);
        if (!g0) return;
        CutSpec s = m_grabSpec;
        ON_3dPoint centre = g0->c + move;
        if (deg != 0) {
            ON_Xform r;
            r.Rotation(deg * ON_PI / 180.0, axis, ON_3dPoint::Origin);
            ON_3dVector x = g0->x, y = g0->y;
            x.Transform(r), y.Transform(r);
            if (!setPlaneAngles(s, x, y)) return;
        }
        // Slide and Offset that put the middle at `centre` with these turns.
        CutSpec at = s;
        at.slide = ON_2dVector::ZeroVector, at.offset = 0;
        const auto g = gizmoFrame(ctx, at);
        if (!g) return;
        const ON_3dVector d = centre - g->c;
        s.slide = ON_2dVector(d * g->x, d * g->y);
        s.offset = d * g->n;
        m_spec = s;
    }
    // The angle (degrees) the ray turns about `axis` through `c` from the press; Shift: 5° steps.
    std::optional<double> turnOf(const CommandContext& ctx, const ON_Line& ray, const ON_3dPoint& c, const ON_3dVector& axis) const
    {
        const ON_Plane pl(c, axis);
        double t = 0;
        if (!ON_Intersect(ray, pl, &t)) return std::nullopt;
        ON_3dVector v1 = ray.PointAt(t) - c, v0 = m_grabPoint - c;
        v1 -= (v1 * axis) * axis, v0 -= (v0 * axis) * axis;
        if (!v0.Unitize() || !v1.Unitize()) return std::nullopt;
        double a = std::atan2(ON_CrossProduct(v0, v1) * axis, v0 * v1) * 180.0 / ON_PI;
        if (ctx.held() & CommandContext::HeldShift) a = std::round(a / 5.0) * 5.0;
        return a;
    }
    // A typed number after a drag of the plane's gizmo: that drag's value (a turn's degrees, a move's length).
    bool planeTyped(const CommandContext& ctx, double v)
    {
        const auto g0 = gizmoFrame(ctx, m_grabSpec);
        if (!g0 || m_spec.shape != CutShape::Plane) return false;
        switch (m_grab) {
        case Handle::PlaneMove: planeFromGrab(ctx, g0->n, 0, g0->n * v); break;
        case Handle::PlaneTurnX: planeFromGrab(ctx, g0->x, v, ON_3dVector::ZeroVector); break;
        case Handle::PlaneTurnY: planeFromGrab(ctx, g0->y, v, ON_3dVector::ZeroVector); break;
        case Handle::PlaneSpin: planeFromGrab(ctx, g0->n, v, ON_3dVector::ZeroVector); break;
        default: return false;
        }
        m_shownAngle = v;
        m_previewDirty = true;
        return true;
    }

    // The handles shown after the shape is drawn: depth, wedge, fillet, move, turn (each an arrow to drag).
    std::vector<HandleGeo> handleGeos(const CommandContext& ctx) const
    {
        std::vector<HandleGeo> out;
        if (m_stage != Stage::Pause || !haveShape()) return out;
        ON_3dVector wx;
        double umin = 0, umax = 0, size = 0;
        if (!outlineSpan(ctx, wx, umin, umax, size)) return out;
        const ON_Plane& pl = m_spec.plane;
        const ON_3dVector z = pl.zaxis;
        const double arrow = 0.3 * size;
        const bool join = m_spec.mode == CutMode::Join;
        if (m_spec.shape == CutShape::Plane) return planeGizmo(ctx);
        double bottom = m_bottom;
        if (m_spec.depthKind == CutDepth::Value) bottom = join ? m_spec.depth : -m_spec.depth;
        else if (!(std::abs(bottom) > 0)) bottom = -size;
        const ON_3dPoint far = pl.origin + z * bottom;
        if (m_spec.mode == CutMode::Loop) bottom = -loopDepthNow(ctx);
        if (m_spec.mode == CutMode::Loop) {  // card DCUT-4: the groove's depth into the face, no wedge
            const std::string t = "depth " + lengthText(ctx.doc, -bottom);
            out.push_back({Handle::Depth, pl.origin, pl.origin + z * bottom - z * (0.3 * size), -z, t});
        } else if (m_spec.mode != CutMode::Knife && m_spec.mode != CutMode::Inset) {
            const std::string t = m_spec.depthKind == CutDepth::Value ? (join ? "height " : "depth ") + lengthText(ctx.doc, m_spec.depth) : depthText(m_spec);
            out.push_back({Handle::Depth, pl.origin, far, join ? z : -z, t});
            const double w = m_spec.wedge < 0 ? 1.0 : m_spec.wedge;
            const ON_3dPoint start = far + wx * (umin - 0.15 * (umax - umin));
            const ON_3dPoint at = far + wx * (umin + w * (umax - umin));
            out.push_back({Handle::Wedge, start, at, wx, m_spec.wedge < 0 ? "" : "wedge " + num(m_spec.wedge)});
        }
        ON_3dPoint corner;
        ON_3dVector in;
        const bool byCorner = m_spec.corner == CutCorner::Round || m_spec.corner == CutCorner::Chamfer;  // card DCUT-4
        const double cornerNow = byCorner ? m_spec.cornerSize : m_spec.fillet;
        if (m_spec.mode != CutMode::Loop && filletCorner(corner, in)) {
            const double r = std::max(cornerNow, 0.12 * size);
            const char* what = byCorner && m_spec.corner == CutCorner::Chamfer ? "chamfer " : byCorner ? "corner " : "fillet ";
            out.push_back({Handle::Fillet, corner - in * (0.15 * size), corner + in * r, in, cornerNow > 0 ? what + lengthText(ctx.doc, cornerNow) : ""});
        }
        const ON_3dPoint top = pl.origin + z * (0.05 * size);
        // Only a value is written by an arrow (the names crowd a small cutter): the one dragged says what it is.
        out.push_back({Handle::Move, top, top + pl.xaxis * arrow, pl.xaxis, ""});
        const ON_3dVector side = ON_CrossProduct(z, wx);
        const ON_3dPoint rim = pl.origin + side * (0.5 * (umax - umin) + 0.1 * size);
        out.push_back({Handle::Rotate, rim - wx * (0.5 * arrow), rim + wx * (0.5 * arrow), wx, ""});
        // Card DCUT-4: an array's arrows: on the second copy (drag: the spacing) and past the last (drag: how many).
        const double tol = ctx.doc.absoluteTolerance();
        if (m_spec.arrayCount > 1 || m_spec.arrayRows > 1) {
            const Object* o = ctx.doc.find(m_target);
            std::unique_ptr<ON_Brep> holder;
            const ON_Brep* b = o ? polysurfaceOf(*o, holder) : nullptr;
            CutSpec one = m_spec;
            one.radialCount = 0, one.mirrors.clear();
            const auto xs = cutCopyTransforms(one, b, tol);
            const ON_3dPoint o0 = pl.origin + z * (0.05 * size);
            auto arrows = [&](int count, size_t stride, Handle sp, Handle cn, const ON_3dVector& dir, const char* what) {
                if (count < 2 || xs.size() < stride * size_t(count)) return;
                const ON_3dPoint second = xs[stride] * o0, last = xs[stride * size_t(count - 1)] * o0;
                const double spacing = second.DistanceTo(o0);
                out.push_back({sp, second - dir * (0.15 * arrow), second + dir * (0.5 * arrow), dir, ""});
                out.push_back({cn, last + dir * (0.35 * spacing), last + dir * (0.35 * spacing + arrow), dir,
                               std::string(what) + std::to_string(count) + " @ " + lengthText(ctx.doc, spacing)});
            };
            const ON_3dVector ax = m_spec.arrayAxis == 1 ? pl.yaxis : pl.xaxis, ay = m_spec.arrayAxis == 1 ? pl.xaxis : pl.yaxis;
            arrows(std::max(1, m_spec.arrayCount), 1, Handle::ArraySpacing, Handle::ArrayCount, ax, "");
            arrows(m_spec.arrayRows, size_t(std::max(1, m_spec.arrayCount)), Handle::RowSpacing, Handle::RowCount, ay, "rows ");
        }
        return out;
    }

    Prompt::DragHandle dragHandleOf(const HandleGeo& h) const
    {
        Prompt::DragHandle d;
        d.base = h.base, d.tip = h.tip, d.dir = h.dir;
        d.style = h.style, d.color = h.color, d.path = h.path;
        d.skipSnaps = {m_target};
        return d;
    }

    // The point on the drawing plane under the mouse ray.
    std::optional<ON_3dPoint> rayOnPlane(const CommandContext& ctx) const
    {
        if (!ctx.cursorRay) return std::nullopt;
        const ON_Line& r = *ctx.cursorRay;
        const ON_3dVector d = r.Direction();
        const double den = d * m_spec.plane.zaxis;
        if (std::abs(den) < 1e-12) return std::nullopt;
        const double t = ((m_spec.plane.origin - r.from) * m_spec.plane.zaxis) / den;
        return r.from + d * t;
    }

    // Turns the cutter about its middle by `deg` (the rectangle's and polygon's Angle, else the drawing plane).
    void turn(double deg)
    {
        if (m_spec.shape == CutShape::Rect || m_spec.shape == CutShape::Polygon) {
            m_spec.angle += deg;
            return;
        }
        m_spec.plane.Rotate(deg * ON_PI / 180.0, m_spec.plane.zaxis, m_spec.plane.origin);
    }

    Step dragHandle(CommandContext& ctx, const Input& in)
    {
        const double tol = ctx.doc.absoluteTolerance();
        if (in.part == 0) {
            const auto hs = handleGeos(ctx);
            int i = -1;
            if (in.text.rfind("arrow ", 0) == 0) i = std::atoi(in.text.c_str() + 6);
            if (i < 0 || size_t(i) >= hs.size()) return cont(ctx, {});
            m_grab = hs[size_t(i)].kind;
            m_grabbing = true;
            m_grabSpec = m_spec;
            m_grabPoint = rayOnPlane(ctx).value_or(m_spec.plane.origin);
            m_shownAngle = 0, m_shownSlide = 0;
            if (m_grab == Handle::PlaneFlip) {  // MTOOLS follow-up: a click on the side taken away flips the plane
                m_spec.flip = !m_spec.flip;
                m_grabbing = false;
                m_previewDirty = true;
                return cont(ctx, {});
            }
            if (const auto g = gizmoFrame(ctx, m_spec); g && ctx.cursorRay) {
                const ON_Line& ray = *ctx.cursorRay;
                double t = 0;
                if (m_grab == Handle::PlaneMove) m_grabPoint = closestOnLineToRay(ON_Line(g->c, g->c + g->n), ray);
                else if (m_grab == Handle::PlaneSlide && ON_Intersect(ray, ON_Plane(g->c, g->n), &t)) m_grabPoint = ray.PointAt(t);
                else if (m_grab == Handle::PlaneTurnX && ON_Intersect(ray, ON_Plane(g->c, g->x), &t)) m_grabPoint = ray.PointAt(t);
                else if (m_grab == Handle::PlaneTurnY && ON_Intersect(ray, ON_Plane(g->c, g->y), &t)) m_grabPoint = ray.PointAt(t);
                else if (m_grab == Handle::PlaneSpin && ON_Intersect(ray, ON_Plane(g->c, g->n), &t)) m_grabPoint = ray.PointAt(t);
            }
            return cont(ctx, {});
        }
        if (!m_grabbing) return cont(ctx, {});
        m_dragging = in.part == 1;
        if (in.part == 2) m_grabbing = false;
        if (!ctx.cursorRay) return cont(ctx, {});
        const ON_Line ray = *ctx.cursorRay;
        const ON_Plane& pl0 = m_grabSpec.plane;
        ON_3dVector wx;
        double umin = 0, umax = 0, size = 0;
        if (const auto g = gizmoFrame(ctx, m_grabSpec); g && m_spec.shape == CutShape::Plane) {
            // MTOOLS follow-up: the plane's gizmo.
            switch (m_grab) {
            case Handle::PlaneMove: {
                const ON_3dPoint q = closestOnLineToRay(ON_Line(g->c, g->c + g->n), ray);
                const double d = (q - m_grabPoint) * g->n;
                planeFromGrab(ctx, g->n, 0, g->n * d);
                break;
            }
            case Handle::PlaneSlide: {
                double t = 0;
                if (!ON_Intersect(ray, ON_Plane(g->c, g->n), &t)) break;
                ON_3dVector d = ray.PointAt(t) - m_grabPoint;
                d -= (d * g->n) * g->n;
                m_shownSlide = d.Length();
                planeFromGrab(ctx, g->n, 0, d);
                break;
            }
            case Handle::PlaneTurnX:
            case Handle::PlaneTurnY:
            case Handle::PlaneSpin: {
                const ON_3dVector axis = m_grab == Handle::PlaneTurnX ? g->x : m_grab == Handle::PlaneTurnY ? g->y : g->n;
                if (const auto a = turnOf(ctx, ray, g->c, axis)) {
                    m_shownAngle = *a;
                    planeFromGrab(ctx, axis, *a, ON_3dVector::ZeroVector);
                }
                break;
            }
            default: break;
            }
            m_previewDirty = true;
            return cont(ctx, {});
        }
        switch (m_grab) {
        case Handle::Tilt: {  // card MTOOLS: the lean from straight in, about the line, in 5° steps
            ON_Plane cp;
            CutSpec flat = m_grabSpec;
            flat.tilt = 0;
            if (!cutPlaneOf(flat, cp)) break;
            // The plane square to the line through its middle: the ray meets it where the handle is pulled to.
            const ON_3dVector down = -pl0.zaxis, left = ON_CrossProduct(pl0.zaxis, cp.xaxis);
            const double den = ray.Direction() * cp.xaxis;
            if (std::abs(den) < 1e-12) break;
            const double t = ((cp.origin - ray.from) * cp.xaxis) / den;
            const ON_3dVector d = ray.PointAt(t) - cp.origin;
            double a = std::atan2(d * left, d * down) * 180.0 / ON_PI;
            if (m_grabSpec.flip) a = -a;
            m_spec.tilt = std::clamp(std::round(a / 5.0) * 5.0, -80.0, 80.0);
            break;
        }
        case Handle::Depth: {
            const ON_3dPoint q = closestOnLineToRay(ON_Line(pl0.origin, pl0.origin - pl0.zaxis), ray);
            double d = (q - pl0.origin) * pl0.zaxis;
            d = m_spec.mode == CutMode::Join ? d : -d;
            if (d > tol) m_spec.depthKind = CutDepth::Value, m_spec.depth = gridDepth(d);
            break;
        }
        case Handle::Wedge: {
            if (!outlineSpan(ctx, wx, umin, umax, size)) break;
            const double bottom = m_spec.depthKind == CutDepth::Value ? (m_spec.mode == CutMode::Join ? m_spec.depth : -m_spec.depth) : m_bottom;
            const ON_3dPoint far = pl0.origin + pl0.zaxis * bottom;
            const ON_3dPoint q = closestOnLineToRay(ON_Line(far, far + wx), ray);
            double w = ((q - far) * wx - umin) / (umax - umin);
            w = std::round(std::clamp(w, 0.0, 1.0) * 20) / 20;  // in twentieths
            m_spec.wedge = w >= 1 ? -1 : w;
            break;
        }
        case Handle::Fillet: {
            ON_3dPoint corner;
            ON_3dVector in3;
            if (!filletCorner(corner, in3)) break;
            const ON_3dPoint q = closestOnLineToRay(ON_Line(corner, corner + in3), ray);
            double r = (q - corner) * in3;
            outlineSpan(ctx, wx, umin, umax, size);
            const double most = m_spec.shape == CutShape::Rect ? 0.499 * std::min(m_spec.width, m_spec.height) : 0.45 * size;
            r = std::clamp(r, 0.0, most);
            if (r < 0.02 * size) r = 0;
            if (m_spec.corner == CutCorner::Round || m_spec.corner == CutCorner::Chamfer) m_spec.cornerSize = r;  // card DCUT-4
            else m_spec.fillet = r;
            break;
        }
        case Handle::Move: {
            const auto p = rayOnPlane(ctx);
            if (!p) break;
            ON_3dPoint o = pl0.origin + (*p - m_grabPoint);
            if (const auto s = snapOnFace(m_faceSnaps, m_spec.plane.ClosestPointTo(o), snapRadius(ctx, o, m_faceSnaps), true)) o = s->point;
            m_spec.plane.origin = m_spec.plane.ClosestPointTo(o);
            break;
        }
        case Handle::ArraySpacing:
        case Handle::ArrayCount:
        case Handle::RowSpacing:
        case Handle::RowCount: {
            // Card DCUT-4: along the array's axis from the first copy: the second copy's place (spacing) or the last's (count).
            const bool rows = m_grab == Handle::RowSpacing || m_grab == Handle::RowCount;
            const ON_3dVector dir = (m_grabSpec.arrayAxis == 1) != rows ? pl0.yaxis : pl0.xaxis;
            const ON_3dPoint q = closestOnLineToRay(ON_Line(pl0.origin, pl0.origin + dir), ray);
            const double t = (q - pl0.origin) * dir;
            const double step = m_faceSnaps.ok && m_faceSnaps.step > 0 ? m_faceSnaps.step : 0;
            if (m_grab == Handle::ArraySpacing || m_grab == Handle::RowSpacing) {
                double sp = step > 0 ? std::round(t / step) * step : t;
                if (!(sp > tol)) break;
                (rows ? m_spec.arrayRowSpacing : m_spec.arraySpacing) = sp;
            } else {
                // The spacing as it is now (worked out when Auto), then the count that reaches the point dragged to.
                const auto xs = cutCopyTransforms(m_grabSpec, nullptr, tol);
                const size_t stride = rows ? size_t(std::max(1, m_grabSpec.arrayCount)) : 1;
                const double sp = xs.size() > stride ? (xs[stride] * pl0.origin).DistanceTo(pl0.origin) : 0;
                if (!(sp > tol)) break;
                const int n = std::clamp(1 + int(std::lround(t / sp)), 2, 200);
                if (rows) m_spec.arrayRows = n, m_spec.arrayRowSpacing = sp;
                else m_spec.arrayCount = n, m_spec.arraySpacing = sp;
            }
            break;
        }
        case Handle::Rotate: {
            const auto p = rayOnPlane(ctx);
            if (!p) break;
            double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            pl0.ClosestPointTo(m_grabPoint, &x0, &y0);
            pl0.ClosestPointTo(*p, &x1, &y1);
            const double ox = 0, oy = 0;
            double a = (std::atan2(y1 - oy, x1 - ox) - std::atan2(y0 - oy, x0 - ox)) * 180.0 / ON_PI;
            a = std::round(a / 15.0) * 15.0;
            m_spec.angle = m_grabSpec.angle;
            m_spec.plane = m_grabSpec.plane;
            turn(a);
            break;
        }
        }
        m_previewDirty = true;
        return cont(ctx, {});
    }

    // A change of shape mid-draw (card DCUT-3): sizes kept across rectangle, circle and polygon; a polyline or a custom
    // outline is drawn again.
    void shapeSwitched(CutShape from)
    {
        const CutShape to = m_spec.shape;
        if (from == to) return;
        const auto byPoints = [](CutShape k) { return k == CutShape::Polyline || k == CutShape::Curve; };
        // MTOOLS follow-up: a line drawn as a polyline (open, no Thickness yet) made the plane's line: its ends kept.
        if (to == CutShape::Plane && byPoints(from)) {
            std::vector<ON_2dPoint> pts = m_stage == Stage::Shape && m_poly.size() >= 2 ? m_poly : m_shapeGiven ? m_spec.points : std::vector<ON_2dPoint>{};
            if (pts.size() >= 2 && pts.front().DistanceTo(pts.back()) > 0) {
                m_spec.points = {pts.front(), pts.back()};
                m_spec.closed = false;
                m_poly.clear();
                m_shapeGiven = true;
                if (m_stage == Stage::Shape) m_stage = depthReady() ? Stage::Pause : Stage::Depth;
                m_previewDirty = true;
                return;
            }
        }
        if (m_stage == Stage::Shape && byPoints(from) && !byPoints(to)) m_poly.clear();
        if (!m_shapeGiven) return;
        const bool round = to == CutShape::Circle || to == CutShape::Polygon || to == CutShape::Ring;
        if (from == CutShape::Rect && round) {
            m_spec.radius = 0.5 * std::max(m_spec.width, m_spec.height);
        } else if ((from == CutShape::Circle || from == CutShape::Polygon || from == CutShape::Ring) && to == CutShape::Rect) {
            m_spec.width = m_spec.height = 2 * m_spec.radius;
            m_spec.fromCenter = true;
        } else if (round && (from == CutShape::Circle || from == CutShape::Polygon || from == CutShape::Ring)) {
            // radius kept
        } else if (byPoints(from) && byPoints(to)) {
            // Card DCUT-4: a polyline's points made a curve's (through them) and back.
        } else if (byPoints(to) && from == CutShape::Rect) {
            const double hw = m_spec.width / 2, hh = m_spec.height / 2;
            const double cx = m_spec.fromCenter ? 0 : hw, cy = m_spec.fromCenter ? 0 : hh;  // a rectangle from its corner
            const double a = m_spec.angle * ON_PI / 180.0, ca = std::cos(a), sa = std::sin(a);
            m_spec.points.clear();
            for (const ON_2dPoint& q : {ON_2dPoint(cx - hw, cy - hh), ON_2dPoint(cx + hw, cy - hh), ON_2dPoint(cx + hw, cy + hh), ON_2dPoint(cx - hw, cy + hh)})
                m_spec.points.emplace_back(q.x * ca - q.y * sa, q.x * sa + q.y * ca);
            m_spec.closed = true;
            m_spec.angle = 0;
        } else {
            // Nothing to carry over: draw it again from the same first point.
            m_shapeGiven = false;
            if (m_stage == Stage::Pause || m_stage == Stage::Depth) m_stage = Stage::Shape;
        }
        m_previewDirty = true;
    }

private:
    enum class Stage { Face, Shape, Depth, Pause, Center };  // Center: card DCUT-4, the radial copies' centre picked
    Stage m_stage = Stage::Face;
    CutSpec m_spec;
    ObjectId m_target = 0;
    int m_face = -1;
    std::string m_faceName;
    std::optional<ON_3dPoint> m_at;      // a world point on the face
    std::optional<ON_2dPoint> m_center2;  // x,y in the face's plane
    bool m_corner = false;                // Corner= given (the rectangle from its corner)
    bool m_shapeGiven = false, m_depthGiven = false, m_square = false, m_failed = false;
    bool m_heldOptions = false;  // card 58G: options typed with the name still being given
    bool m_planeResolved = false;
    std::string m_mirror;
    std::vector<ON_2dPoint> m_poly;
    SketchInferState m_infer;
    mutable std::optional<ON_2dVector> m_lastWay;  // where the cursor last pointed from the last point (typed lengths)
    mutable bool m_previewDirty = true;
    mutable Preview m_cached;
    // DrawCut follow-up 2: the cut running in the background (Enter), the long cut asked about, the exact preview's work
    // (waiting kPreviewWaitMs, or running) and the cut it was for, the one whose result is ready.
    std::shared_ptr<BackgroundWork> m_cutting;
    long m_cuttingCopies = 0;
    bool m_askingLong = false, m_longConfirmed = false, m_warmed = false;
    double m_askedMs = 0;
    mutable std::shared_ptr<BackgroundWork> m_previewWork;
    mutable std::string m_previewWorkKey, m_pendingKey, m_readyKey, m_wantKey;
    mutable std::function<void()> m_pending;
    mutable std::chrono::steady_clock::time_point m_pendingAt;
    // Card DCUT-3.
    bool m_fromCenter = false;     // a rectangle drawn from its centre (From=Center), else from a corner
    FaceSnaps m_faceSnaps;         // the picked face's snap points and grid, in the drawing plane
    mutable double m_bottom = 0;   // how far the last exact cutter reached into the face (below 0)
    mutable double m_lastCoarseMs = 0;
    bool m_dragging = false, m_grabbing = false;
    Handle m_grab = Handle::Depth;
    CutSpec m_grabSpec;
    double m_shownAngle = 0, m_shownSlide = 0;  // MTOOLS follow-up: the gizmo's drag so far (its label)
    mutable std::string m_lastSaid;             // the last line said (never said twice running)
    ON_3dPoint m_grabPoint = ON_3dPoint::UnsetPoint;

    bool m_planeAsked() const { return m_face >= 0 || !m_faceName.empty() || m_at || m_center2; }
    // Knife scores the faces and Inset's depth comes from its thickness: neither asks for a depth.
    // Card MTOOLS: a plane goes through the whole object, a gap through it unless Depth= is given (a groove).
    bool depthReady() const
    {
        return m_depthGiven || m_spec.mode == CutMode::Knife || m_spec.mode == CutMode::Inset || m_spec.mode == CutMode::Loop ||
               m_spec.mode == CutMode::Gap || m_spec.shape == CutShape::Plane;
    }
    // Card DCUT-4: a loop needs no shape (it goes round where the plane cuts the object).
    bool haveShape() const { return m_shapeGiven || m_spec.mode == CutMode::Loop; }
    // A shape drawn point by point (clicks, Enter to finish).
    // Card MTOOLS: a plane's line too (two points: done at the second).
    bool pointByPoint() const { return m_spec.shape == CutShape::Polyline || m_spec.shape == CutShape::Curve || m_spec.shape == CutShape::Plane; }
    // Make with nothing selected is drawn on the construction plane (Center= on it).
    bool oneLine() const { return haveShape() && ((m_target && m_planeAsked()) || (!m_target && m_spec.mode == CutMode::Make)); }

    static std::string readout(const CutSpec& s)
    {
        switch (s.shape) {
        case CutShape::Rect: return num(s.width) + " x " + num(s.height);
        case CutShape::Circle: return "radius " + num(s.radius);
        case CutShape::Polygon: return std::to_string(s.sides) + " sides, radius " + num(s.radius);
        case CutShape::Ring: return "ring, radius " + num(s.radius) + ", width " + num(ringWidthOf(s));
        case CutShape::Plane: {  // card MTOOLS
            std::string t = "plane, tilt " + num(s.tilt) + "°";
            if (s.roll != 0) t += ", roll " + num(s.roll) + "°";
            if (s.spin != 0) t += ", spin " + num(s.spin) + "°";
            if (s.offset != 0) t += ", offset " + num(s.offset);
            return t;
        }
        default: return s.mode == CutMode::Gap ? "gap " + num(gapWidthOf(s)) : std::string();
        }
    }

    // Takes one Name=Value (or a bare word); returns what to say.
    std::string take(CommandContext& ctx, const std::string& word)
    {
        const auto [key, value] = splitAssign(word);
        const std::string k = lowerOf(key);
        if (word.find('=') == std::string::npos) {
            if (k == "repeat") {
                if (!g_last) return "There is no cut to repeat yet. ";
                const ON_Plane keep = m_spec.plane;
                m_spec = *g_last;
                if (m_mirror.empty()) m_mirror = g_lastMirror;
                m_spec.plane = keep;
                m_spec.radialCenter = ON_3dPoint::UnsetPoint;
                m_shapeGiven = m_depthGiven = true;
                m_face = -1, m_faceName.clear(), m_at.reset(), m_center2.reset();
                return "Repeating the last cut's settings (" + std::string(cutModeName(m_spec.mode)) + " " + cutShapeName(m_spec.shape) + "): click a face or give Face= and Center=. ";
            }
            if (k == "rotate90") {
                turn(90);  // card DCUT-3: any shape
                m_previewDirty = true;
                return {};
            }
            if (k == "pickcenter" || k == "pickcentre") {  // card DCUT-4: the radial copies' centre clicked in the view
                if (m_stage != Stage::Pause) return m_failed = true, "PickCenter works once the shape is drawn (at the pause). ";
                m_stage = Stage::Center;
                return {};
            }
            if (auto m = cutModeNamed(key)) {
                m_spec.mode = *m;
                m_previewDirty = true;
                return {};
            }
            if (auto s = cutShapeNamed(key)) {
                const CutShape was = m_spec.shape;
                m_spec.shape = *s;
                shapeSwitched(was);
                return {};
            }
            m_failed = true;
            return "Unknown input \"" + word + "\". ";
        }
        if (k == "object" || k == "target") {
            std::string t = value;
            if (!t.empty() && t[0] == '#') t = t.substr(1);
            const ObjectId id = ObjectId(std::strtoull(t.c_str(), nullptr, 10));
            if (!ctx.doc.find(id)) return m_failed = true, "No object " + value + ". ";
            m_target = id;
            m_planeResolved = false;
            return {};
        }
        if (k == "face") {
            m_faceName = value;
            m_face = -1;
            m_planeResolved = false;
            return {};
        }
        // Corner= is the rectangle's corner (a point) or, a word (card DCUT-4), how the outline's corners are finished.
        const bool cornerWord = k == "corner" && cutCornerNamed(value.substr(0, value.find(','))).has_value();
        if (!cornerWord && (k == "center" || k == "centre" || k == "corner" || k == "at")) {
            const auto n = nums(value);
            m_corner = k == "corner";
            if (n.size() == 2) m_center2 = ON_2dPoint(n[0], n[1]), m_at.reset();
            else if (n.size() == 3) m_at = ON_3dPoint(n[0], n[1], n[2]), m_center2.reset();
            else return m_failed = true, key + " is x,y (in the face's plane, 0,0 its middle) or a world point x,y,z. ";
            m_planeResolved = false;  // placed again by it (it may come after Face=)
            return {};
        }
        if (k == "autoview") {
            g_autoView = yes(value);
            return {};
        }
        if (k == "preview") {
            g_preview = yes(value);
            m_previewDirty = true;
            return {};
        }
        if (k == "grid") {  // card DCUT-3: the face grid's step (Auto, Off or a length)
            const std::string t = lowerOf(value);
            if (t == "auto") g_grid = -1;
            else if (t == "off" || t == "no" || t == "0") g_grid = 0;
            else if (const auto n = nums(value); n.size() == 1 && n[0] > 0) g_grid = n[0];
            else return m_failed = true, "Grid is Auto, Off or a step above zero. ";
            if (m_planeResolved && m_target) m_faceSnaps = faceSnapsOf(ctx.doc, m_target, m_face, &m_spec.plane);
            m_previewDirty = true;
            return {};
        }
        const CutShape shapeWas = m_spec.shape;
        const std::string why = takeSpecOption(m_spec, key, value, ctx.doc, &m_mirror, &m_square);
        if (why == "?") return m_failed = true, "DrawCut has no option '" + key + "'. ";
        if (!why.empty()) return m_failed = true, why + " ";
        if (k == "size" || k == "radius" || k == "diameter" || k == "points" || k == "curve" || k == "width" || k == "height") m_shapeGiven = true;
        if (k == "depth") m_depthGiven = true;
        if (k == "from") m_fromCenter = m_spec.fromCenter;
        if ((k == "mirror" || k == "mirrorframe") && m_planeResolved) {  // DrawCut follow-up 2: the preview shows them at once
            if (const Object* t = m_target ? ctx.doc.find(m_target) : nullptr) {
                std::string mw;
                m_spec.frame = cutFrameFor(*t, m_spec.modFrame, ctx.cplane);
                m_spec.frameSet = true;
                m_spec.mirrors = mirrorPlanes(m_mirror, m_spec.frame, mw);
                if (!mw.empty()) return m_failed = true, mw + " ";
            }
        }
        if (k == "shape") shapeSwitched(shapeWas);
        if (k == "square" && m_square && m_shapeGiven && m_spec.shape == CutShape::Rect) m_spec.height = m_spec.width;
        if (m_spec.shape == CutShape::Custom && m_spec.custom) m_shapeGiven = true;
        m_previewDirty = true;
        return {};
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (m_cutting) {  // DrawCut follow-up 2
            p.text = m_cuttingCopies == 1 ? tr("Cutting 1 copy in the background (Escape stops)")
                                         : tr("Cutting %1 copies in the background (Escape stops)", m_cuttingCopies);
            return p;
        }
        if (m_askingLong) {
            p.text = tr("This cut may take about %1. Press Enter to cut (in the background), Escape to change it", secondsText(m_askedMs));
            return p;
        }
        p.valueOptions = true;
        auto opt = [&](const std::string& n, const std::string& v, OptionState::Kind kind, std::vector<std::string> ch = {}) {
            p.options.push_back(valueOption(n, v, kind, std::move(ch)));
        };
        // Card DCUT-3: the recipe's options in the DrawCut panel's order (the panel shows what the prompt lists); those that
        // do not apply now are left out (the panel greys them).
        const bool rectLike = m_spec.shape == CutShape::Rect;
        for (OptionState& o : recipeOptions(m_spec, m_mirror, m_square, m_fromCenter)) {
            if (o.name == "Align" && !(m_stage == Stage::Face || m_stage == Stage::Pause)) continue;
            if (o.name == "Sides" && m_spec.shape != CutShape::Polygon) continue;
            // Card DCUT-4: each new option only where it does something.
            const bool cornered = m_spec.shape == CutShape::Rect || m_spec.shape == CutShape::Polygon || m_spec.shape == CutShape::Polyline || m_spec.shape == CutShape::Custom;
            if ((o.name == "Corner" || o.name == "CornerSize") && (!cornered || m_spec.mode == CutMode::Loop)) continue;
            if (o.name == "CornerSize" && m_spec.corner != CutCorner::Round && m_spec.corner != CutCorner::Chamfer) continue;
            if (o.name == "CurveKind" && m_spec.shape != CutShape::Curve) continue;
            if (o.name == "RingWidth" && m_spec.shape != CutShape::Ring) continue;
            if ((o.name == "Tilt" || o.name == "Flip" || o.name == "Roll" || o.name == "Spin") && m_spec.shape != CutShape::Plane)
                continue;  // card MTOOLS
            if ((o.name == "Gap" || o.name == "Lip") && m_spec.mode != CutMode::Gap) continue;
            if ((o.name == "LoopWidth" || o.name == "Profile" || o.name == "LoopPlane") && m_spec.mode != CutMode::Loop) continue;
            if (o.name == "LoopOffset" && (m_spec.mode != CutMode::Loop || m_spec.loopAcross)) continue;
            if ((o.name == "Square" || o.name == "From") && !rectLike) continue;
            if (o.name == "Angle" && !(rectLike || m_spec.shape == CutShape::Polygon)) continue;
            p.options.push_back(std::move(o));
        }
        if (pointByPoint()) {
            opt("Closed", m_spec.closed ? "Yes" : "No", OptionState::Kind::Toggle);
            if (m_spec.shape == CutShape::Polyline) opt("AngleSnap", num(m_spec.angleSnap), OptionState::Kind::Number);
        }
        opt("AutoView", g_autoView ? "Yes" : "No", OptionState::Kind::Toggle);
        opt("Preview", g_preview ? "Yes" : "No", OptionState::Kind::Toggle);
        opt("Grid", gridText(), OptionState::Kind::Text);
        if (m_stage == Stage::Pause) {
            p.options.push_back({"Rotate90", ""});
            if (m_spec.mode != CutMode::Loop) p.options.push_back({"PickCenter", ""});  // card DCUT-4
            for (const HandleGeo& h : handleGeos(ctx)) p.moreHandles.push_back(dragHandleOf(h));  // card DCUT-3
        }
        if (g_last && m_stage == Stage::Face) p.options.push_back({"Repeat", ""});
        switch (m_stage) {
        case Stage::Face:
            p.text = tr("Click a face to draw the cutter on (or give Face=, Center=, Size= ...)");
            p.faceUnderCursor = true;
            p.pointOffFace = false;
            p.sketchInfer = p.noSnap = true;  // the first point inferred (card DCUT-2)
            break;
        case Stage::Shape:
            if (m_spec.shape == CutShape::Rect) p.text = tr("Opposite corner of the rectangle (or Size=w,h)");
            else if (m_spec.shape == CutShape::Circle) p.text = tr("Radius (or Radius=)");
            else if (m_spec.shape == CutShape::Polygon) p.text = tr("Radius of the polygon's corners (or Radius=)");
            else if (m_spec.shape == CutShape::Polyline) p.text = m_poly.size() < 2 ? tr("Next point of the outline") : tr("Next point (Enter to finish)");
            else if (m_spec.shape == CutShape::Ring) p.text = tr("Outer radius of the ring (or Radius=; RingWidth= its width)");
            else if (m_spec.shape == CutShape::Plane) p.text = tr("Other end of the line the cutting plane goes through (Tilt= leans it)");  // card MTOOLS
            else if (m_spec.shape == CutShape::Curve)
                p.text = m_poly.size() >= 2      ? tr("Next point of the curve (Enter to finish; click the first point to close it)")
                         : m_spec.curveThrough ? tr("Next point of the curve (it passes through them)")
                                               : tr("Next point of the curve (they pull it)");
            else p.text = tr("Give the outline: Curve=#id (a closed curve)");
            // Points anywhere on the drawing plane, past the face too, with Sketch drawing's inference (card DCUT-2).
            p.faceUnderCursor = p.pointOffFace = true;
            p.sketchInfer = p.noSnap = true;
            break;
        case Stage::Depth: {
            p.text = m_spec.mode == CutMode::Join ? tr("Height (Enter: 5)") : tr("Depth (Enter: through)");
            p.constrainTo = ON_Line(m_spec.plane.origin, m_spec.plane.origin - m_spec.plane.zaxis);
            break;
        }
        case Stage::Center:
            p.text = tr("Click the radial copies' centre (a face's middle snaps; Enter keeps it as it is)");
            p.faceUnderCursor = true;
            p.pointOffFace = true;
            break;
        case Stage::Pause:
            if (m_spec.shape == CutShape::Plane) {  // MTOOLS follow-up
                p.text = tr("Press Enter to make the cut (first drag the plane: the blue arrow moves it, the red and green arcs tilt it, the blue "
                            "ring spins it, the square slides it, Shift turns in 5° steps, a number sets the last drag; click the red side "
                            "to flip it; Escape to draw again)");
                p.noSnap = true;  // the gizmo follows the mouse ray: no snap marker while it is dragged
            } else {
                p.text = tr("Press Enter to make the cut (first drag an arrow: depth down the middle, wedge along the floor, fillet at a corner, move on "
                            "top, turn at the side; or change options; Escape to draw again)");
            }
            break;
        }
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const
    {
        // MTOOLS follow-up: the same line is never said twice running (Enter pressed again repeated it).
        if (!msg.empty()) {
            if (msg == m_lastSaid) msg.clear();
            else m_lastSaid = msg;
        }
        return {Step::State::Continue, prompt(ctx), std::move(msg)};
    }

    // The shape from its first point (the plane's origin) and the point `q` given now.
    bool shapeFrom(CutSpec& s, const ON_3dPoint& q) const
    {
        double x = 0, y = 0;
        s.plane.ClosestPointTo(q, &x, &y);
        switch (s.shape) {
        case CutShape::Rect: {
            const double a = -s.angle * ON_PI / 180.0;
            const double rx = x * std::cos(a) - y * std::sin(a), ry = x * std::sin(a) + y * std::cos(a);
            double w = std::abs(rx), h = std::abs(ry);
            if (m_square) w = h = std::max(w, h);
            if (!(w > 0) || !(h > 0)) return false;
            if (m_fromCenter && !m_corner) {  // card DCUT-3: From= (a click on the face middle sets Center)
                s.width = 2 * w, s.height = 2 * h;
            } else {
                // From a corner: kept as its centre (the rectangle's middle moved there).
                const double cx = (rx < 0 ? -w : w) / 2, cy = (ry < 0 ? -h : h) / 2;
                const double b = s.angle * ON_PI / 180.0;
                s.plane.origin = s.plane.PointAt(cx * std::cos(b) - cy * std::sin(b), cx * std::sin(b) + cy * std::cos(b));
                s.width = w, s.height = h;
                s.fromCenter = true;
            }
            return true;
        }
        case CutShape::Circle:
        case CutShape::Ring:
        case CutShape::Polygon: {
            const double r = std::hypot(x, y);
            if (!(r > 0)) return false;
            s.radius = r;
            if (s.shape == CutShape::Polygon) s.angle = std::atan2(y, x) * 180.0 / ON_PI;
            return true;
        }
        case CutShape::Polyline:
        case CutShape::Curve: {
            std::vector<ON_2dPoint> pts = m_poly;
            if (pts.empty()) pts.push_back(ON_2dPoint(0, 0));
            pts.push_back(ON_2dPoint(x, y));
            s.points = pts;
            s.closed = false;
            if (!(s.thickness > 0)) s.thickness = 0.01;  // only to show the line
            return true;
        }
        default: return false;
        }
    }

    ON_2dPoint snapped(const ON_2dPoint& from, const ON_2dPoint& to) const
    {
        if (!(m_spec.angleSnap > 0)) return to;
        const double dx = to.x - from.x, dy = to.y - from.y, len = std::hypot(dx, dy);
        if (len <= 0) return to;
        const double step = m_spec.angleSnap * ON_PI / 180.0;
        const double a = std::round(std::atan2(dy, dx) / step) * step;
        return ON_2dPoint(from.x + len * std::cos(a), from.y + len * std::sin(a));
    }

    Step shapePoint(CommandContext& ctx, const ON_3dPoint& q)
    {
        if (pointByPoint()) {
            double x = 0, y = 0;
            m_spec.plane.ClosestPointTo(q, &x, &y);
            if (m_poly.empty()) m_poly.push_back(ON_2dPoint(0, 0));
            return polyPoint(ctx, ON_2dPoint(x, y));
        }
        if (m_spec.shape == CutShape::Custom) return cont(ctx, "Shape=Custom takes Curve=#id.");
        if (!shapeFrom(m_spec, q)) return cont(ctx, "Too small: give the other corner or a radius.");
        m_shapeGiven = true;
        m_stage = depthReady() ? Stage::Pause : Stage::Depth;
        m_previewDirty = true;
        return cont(ctx, {});
    }

    // A polyline's next point (plane coordinates): back on the first closes it, on the last is passed over.
    Step polyPoint(CommandContext& ctx, const ON_2dPoint& p)
    {
        const double tol = ctx.doc.absoluteTolerance();
        if (m_poly.empty()) m_poly.push_back(ON_2dPoint(0, 0));
        if (p.DistanceTo(m_poly.back()) <= tol) return cont(ctx, {});
        if (m_poly.size() >= 3 && p.DistanceTo(m_poly.front()) <= tol) {
            m_spec.closed = true;
            return finishPolyline(ctx);
        }
        m_poly.push_back(p);
        if (m_spec.shape == CutShape::Plane && m_poly.size() >= 2) return finishPolyline(ctx);  // card MTOOLS: a line is two points
        return cont(ctx, {});
    }

    // The way a typed length goes from the last point: where the cursor last pointed, else along the last segment, else x.
    ON_2dVector typedWay() const
    {
        ON_2dVector d(1, 0);
        if (m_lastWay && m_lastWay->Length() > 0) d = *m_lastWay;
        else if (m_poly.size() >= 2) d = m_poly.back() - m_poly[m_poly.size() - 2];
        if (!d.Unitize()) d = ON_2dVector(1, 0);
        return d;
    }

    // ---- inference while drawing (card DCUT-2): Sketch drawing's reference lines on the drawing plane.

    // The points the extensions always run from and the directions inferred along, for drawing on face `face` of
    // `object` in `plane`: the face's corners and edge middles, the corners of the object's other cutters, the points
    // placed; along the face's straight edges and square to them, along the segments placed and square to the last.
    InferExtras extrasFor(const Document& doc, std::uint64_t object, int face, const ON_Plane& plane, const std::vector<ON_3dPoint>& placed) const
    {
        InferExtras ex;
        const double tol = doc.absoluteTolerance();
        auto addPoint = [&](const ON_3dPoint& p) {
            const ON_3dPoint q = plane.ClosestPointTo(p);
            for (const ON_3dPoint& t : ex.tracked)
                if (t.DistanceTo(q) <= tol) return;
            if (ex.tracked.size() < 160) ex.tracked.push_back(q);
        };
        auto addDir = [&](const ON_Line& l, bool perpendicularToo) {
            ON_3dVector d = l.Direction();
            d = d - (d * plane.zaxis) * plane.zaxis;
            if (!d.Unitize()) return;
            ex.directions.push_back({d, false, l});
            if (perpendicularToo) ex.directions.push_back({ON_CrossProduct(plane.zaxis, d), true, l});
        };
        const Object* o = doc.find(object);
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = o ? polysurfaceOf(*o, holder) : nullptr;
        if (b && face >= 0 && face < b->m_F.Count()) {
            const ON_BrepFace& f = b->m_F[face];
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* loop = f.Loop(li);
                for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                    const ON_BrepEdge* e = loop->Trim(ti)->Edge();
                    if (!e) continue;
                    addPoint(e->PointAtStart());
                    addPoint(e->PointAt(e->Domain().Mid()));
                    if (e->IsLinear()) addDir(ON_Line(e->PointAtStart(), e->PointAtEnd()), true);
                }
            }
        }
        // The corners of the object's other cutters.
        if (o)
            for (ObjectId c : cuttersOf(doc, object))
                if (const Object* co = doc.find(c); co && co->geometry)
                    if (const ON_Brep* cb = ON_Brep::Cast(co->geometry.get()); cb && cb->m_V.Count() <= 400)
                        for (int v = 0; v < cb->m_V.Count(); ++v) addPoint(cb->m_V[v].point);
        for (const ON_3dPoint& p : placed) addPoint(p);
        for (size_t i = 0; i + 1 < placed.size(); ++i) addDir(ON_Line(placed[i], placed[i + 1]), i + 2 == placed.size());
        return ex;
    }

    // The first point's inference on a flat face (nothing on a curved one).
    std::optional<InferResult> faceInfer(const CommandContext& ctx, const ON_3dPoint& cursor, const std::pair<std::uint64_t, int>& face) const
    {
        ON_Plane pl;
        if (!sketchFacePlane(ctx.doc, face.first, face.second, pl)) return std::nullopt;
        const InferExtras ex = extrasFor(ctx.doc, face.first, face.second, pl, {});
        return m_infer.infer(ctx.doc, ctx, cursor, std::nullopt, {}, pl, std::optional(std::optional(face)), &ex);
    }
    ON_3dPoint facePoint(const CommandContext& ctx, const ON_3dPoint& clicked, const std::pair<std::uint64_t, int>& face) const
    {
        const auto r = faceInfer(ctx, clicked, face);
        return r && r->point.IsValid() ? r->point : clicked;
    }

    struct Placed {
        ON_3dPoint point;
        InferResult inferred;
        std::optional<ON_3dPoint> from;
        bool angleSnapped = false;
        std::optional<FaceSnap> snap;  // card DCUT-3: the face's middle, an edge's middle, a corner or the grid
    };
    // The point being drawn on the drawing plane, inferred (on the face or past it); without an inference a polyline's
    // segment keeps to AngleSnap's steps.
    Placed planePoint(const CommandContext& ctx, const ON_3dPoint& cursor, std::optional<std::pair<std::uint64_t, int>> face) const
    {
        Placed out;
        const ON_Plane& pl = m_spec.plane;
        std::vector<ON_3dPoint> own{pl.origin};
        if (pointByPoint())
            for (size_t i = 1; i < m_poly.size(); ++i) own.push_back(pl.PointAt(m_poly[i].x, m_poly[i].y));
        out.from = own.back();
        const InferExtras ex = extrasFor(ctx.doc, m_target, m_face, pl, own);
        std::optional<std::optional<std::pair<std::uint64_t, int>>> f;
        if (face) f = std::optional(face);
        out.inferred = m_infer.infer(ctx.doc, ctx, cursor, out.from, own, pl, f, &ex);
        out.point = pl.ClosestPointTo(out.inferred.point.IsValid() ? out.inferred.point : cursor);
        bool none = out.inferred.kind == InferKind::None || out.inferred.kind == InferKind::OnFace;
        // Card DCUT-3: the face's own snap points come before the inference (a point placed already, Endpoint, stays
        // first: closing a polyline); the grid only when nothing else was found.
        const ON_3dPoint onPlane = pl.ClosestPointTo(cursor);
        const double radius = snapRadius(ctx, onPlane, m_faceSnaps);
        if (out.inferred.kind != InferKind::Endpoint) {
            if (auto fsnap = snapOnFace(m_faceSnaps, onPlane, radius, false)) {
                out.point = fsnap->point, out.snap = fsnap, none = false;
            } else if (none) {
                if (auto g = snapOnFace(m_faceSnaps, onPlane, radius, true)) out.point = g->point, out.snap = g, none = false;
            }
        }
        double x0 = 0, y0 = 0, x = 0, y = 0;
        pl.ClosestPointTo(*out.from, &x0, &y0);
        pl.ClosestPointTo(out.point, &x, &y);
        if (none && m_spec.shape == CutShape::Polyline && m_spec.angleSnap > 0) {
            const ON_2dPoint sp = snapped(ON_2dPoint(x0, y0), ON_2dPoint(x, y));
            out.angleSnapped = sp.DistanceTo(ON_2dPoint(x, y)) > ctx.doc.absoluteTolerance();
            out.point = pl.PointAt(sp.x, sp.y);
            x = sp.x, y = sp.y;
        }
        if (std::hypot(x - x0, y - y0) > ctx.doc.absoluteTolerance()) m_lastWay = ON_2dVector(x - x0, y - y0);
        return out;
    }

    Step finishPolyline(CommandContext& ctx)
    {
        m_spec.points = m_poly;
        // Card DCUT-4: a curve stays one; card MTOOLS: a plane's line too.
        if (m_spec.shape != CutShape::Curve && m_spec.shape != CutShape::Plane) m_spec.shape = CutShape::Polyline;
        if (m_spec.shape == CutShape::Plane) {
            if (m_poly.size() < 2) return cont(ctx, "A plane cut needs a line: click its second point.");
            m_spec.points.resize(2);
            m_spec.closed = false;
        } else if (m_spec.closed && m_poly.size() >= 3) {
        } else {
            m_spec.closed = false;
            // Card MTOOLS: a gap's line is as wide as the gap.
            if (!(m_spec.thickness > 0) && m_spec.mode != CutMode::Gap)
                return cont(ctx, "An open outline needs Thickness= (the slot's width), or Shape=Plane for a cut along the line; type it, then Enter.");
        }
        m_poly.clear();
        m_shapeGiven = true;
        m_stage = depthReady() ? Stage::Pause : Stage::Depth;
        m_previewDirty = true;
        return cont(ctx, {});
    }

    // The drawing plane from the face, the point and Align=.
    bool resolvePlane(CommandContext& ctx, std::string& why, bool clicked = false)
    {
        const Object* o = ctx.doc.find(m_target);
        if (!o || !o->geometry) return why = "Select the solid to cut (or Object=#id).", false;
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = brepTarget(*o, holder);
        const ON_Mesh* mesh = ON_Mesh::Cast(o->geometry.get());
        ON_Mesh subdSurface;
        if (!b && !mesh) {
            if (const ON_SubD* sd = ON_SubD::Cast(o->geometry.get())) {
                // Card MTOOLS: a SubD is drawn on like a mesh (its surface), for a plane cut or a gap.
                if (m_spec.shape != CutShape::Plane && m_spec.mode != CutMode::Gap)
                    return why = "The object is a SubD: DrawCut cuts a SubD only with Shape=Plane or Mode=Gap; turn it into a polysurface (ToNURBS) or "
                                 "a mesh (ToMesh) for the other cuts.",
                           false;
                subdSurface = subdSurfaceMesh(*sd, 2);
                mesh = &subdSurface;
            } else {
                return why = "DrawCut cuts closed polysurfaces and closed meshes.", false;
            }
        }
        const double tol = ctx.doc.absoluteTolerance();
        int face = m_face;
        if (b && !m_faceName.empty()) {
            std::vector<PartRef> refs;
            const auto n = nums(m_faceName);
            if (n.size() == 1 && std::floor(n[0]) == n[0]) refs.push_back(int(n[0]));
            else refs.push_back(m_faceName);
            std::string w;
            auto idx = resolveParts(ctx.doc, *o, true, refs, w);
            if (idx.empty() || !w.empty()) return why = "Face=" + m_faceName + ": " + (w.empty() ? "not found" : w), false;
            face = idx.front();
            if (face < 0 || face >= b->m_F.Count()) return why = "Face " + m_faceName + " is not on the object.", false;
        }
        if (b && face < 0 && m_at) face = nearestFace(*b, *m_at);
        // AutoView: a click in a parallel standard view draws along the view.
        CutAlign align = m_spec.align;
        std::optional<Make2DView> view;
        if (ctx.viewNamed) view = ctx.viewNamed("");
        if (clicked && g_autoView && align == CutAlign::Surface && view && !view->perspective) align = CutAlign::View;
        ON_Plane pl;
        if (align == CutAlign::Surface) {
            if (mesh) {
                if (!m_at) return why = "On a mesh give Center= as a world point x,y,z on it (or click it).", false;
                // The mesh's vertex nearest the point, and its normal.
                ON_Mesh m(*mesh);
                if (!m.HasVertexNormals()) m.ComputeVertexNormals();
                int best = -1;
                double bd = 1e300;
                for (int i = 0; i < m.VertexCount(); ++i) {
                    const double d = ON_3dPoint(m.m_V[i]).DistanceTo(*m_at);
                    if (d < bd) bd = d, best = i;
                }
                if (best < 0 || !m.HasVertexNormals()) return why = "No point of the mesh there.", false;
                ON_3dVector n(m.m_N[best]);
                if (!n.Unitize()) return why = "The mesh has no direction there.", false;
                ON_3dVector x = std::abs(n.z) > 0.9 ? ON_3dVector::XAxis - n * n.x : ON_CrossProduct(ON_3dVector::ZAxis, n);
                x.Unitize();
                pl = ON_Plane(*m_at, x, ON_CrossProduct(n, x));
            } else {
                if (face < 0) {
                    if (!m_center2) return why = "Give Face= (a name from list_faces or an index) or Center= as a world point.", false;
                    face = nearestFace(*b, b->BoundingBox().Center() + ON_3dVector(0, 0, b->BoundingBox().Diagonal().Length()));
                }
                ON_3dPoint near = m_at ? *m_at : faceMiddlePoint(*b, face);
                if (!cutPlaneOnFace(*b, face, near, pl)) return why = "The face's plane could not be found there.", false;
                if (!m_at && b->m_F[face].IsPlanar(nullptr, tol)) {
                    // A flat face's middle: the middle of its outer border (holes and pockets cut in it before do not
                    // move it, so Center= means the same place after them).
                    ON_BoundingBox ob;
                    if (const ON_BrepLoop* outer = b->m_F[face].OuterLoop())
                        for (int ti = 0; ti < outer->TrimCount(); ++ti)
                            if (const ON_BrepEdge* e = outer->Trim(ti)->Edge()) e->GetBoundingBox(ob, true);
                    if (ob.IsValid()) pl.origin = pl.ClosestPointTo(ob.Center());
                }
                if (m_center2 && !m_at) {
                    const ON_3dPoint q = pl.PointAt(m_center2->x, m_center2->y);
                    const ON_3dPoint onF = pointOnFace(*b, face, q);
                    ON_Plane p2;
                    if (onF.IsValid() && cutPlaneOnFace(*b, face, onF, p2) && p2.zaxis * pl.zaxis > 0.999) {
                        // A flat face: keep the axes, the origin moved (the axes of a curved face are taken at the point).
                        pl.origin = q;
                    } else if (onF.IsValid() && cutPlaneOnFace(*b, face, onF, p2)) {
                        pl = p2;
                    } else {
                        pl.origin = q;
                    }
                }
            }
        } else {
            ON_Plane base = ctx.cplane;
            if (align == CutAlign::View && view) base = ON_Plane(view->center.IsValid() ? view->center : ON_3dPoint::Origin, view->right, view->up);
            if (align == CutAlign::Object) {
                base = o->frame;
                if (b && face >= 0) {  // the frame's axis nearest the face's normal is the one cut along
                    ON_Plane fp;
                    if (cutPlaneOnFace(*b, face, m_at ? *m_at : faceMiddlePoint(*b, face), fp)) {
                        const ON_3dVector axes[3] = {o->frame.xaxis, o->frame.yaxis, o->frame.zaxis};
                        int best = 2;
                        double bd = -1;
                        for (int i = 0; i < 3; ++i)
                            if (std::abs(axes[i] * fp.zaxis) > bd) bd = std::abs(axes[i] * fp.zaxis), best = i;
                        const ON_3dVector z = axes[best] * (axes[best] * fp.zaxis < 0 ? -1.0 : 1.0);
                        const ON_3dVector x = axes[(best + 1) % 3];
                        base = ON_Plane(fp.origin, x, ON_CrossProduct(z, x));
                    }
                }
            }
            ON_3dPoint at;
            if (m_at) at = *m_at;
            else if (m_center2) at = base.PointAt(m_center2->x, m_center2->y);
            else if (b && face >= 0) at = faceMiddlePoint(*b, face);
            else at = o->geometry->BoundingBox().Center();
            pl = ON_Plane(at, base.xaxis, base.yaxis);
            // On the object's surface along the plane's normal (the top seen along it), so depths count from the surface.
            std::unique_ptr<ON_Brep> mb;
            pl.origin = ontoTop(b, pl.origin, pl.zaxis);
            if (align == CutAlign::View && clicked && m_spec.depthKind == CutDepth::Through) m_depthGiven = m_depthGiven || false;
        }
        m_spec.plane = pl;
        m_spec.align = align == CutAlign::View && m_spec.align == CutAlign::Surface && clicked ? CutAlign::View : m_spec.align;
        if (m_corner) m_spec.fromCenter = false;
        if (m_square && m_spec.shape == CutShape::Rect) m_spec.height = m_spec.width;
        std::string mw;
        m_spec.frame = cutFrameFor(*o, m_spec.modFrame, ctx.cplane);  // DrawCut follow-up 2
        m_spec.frameSet = true;
        m_spec.mirrors = mirrorPlanes(m_mirror, m_spec.frame, mw);
        if (!mw.empty()) return why = mw, false;
        m_face = face;
        m_planeResolved = true;
        m_faceSnaps = faceSnapsOf(ctx.doc, m_target, m_face, &m_spec.plane);  // card DCUT-3
        (void)tol;
        return true;
    }

    // MTOOLS follow-up: the cutting plane inside the object's box grown by a margin: its outline and a light fill.
    static void planeShapeInto(Preview& p, const ON_Plane& cp, const ON_BoundingBox& bb)
    {
        const auto poly = planeInBox(cp, bb, 0.06 * bb.Diagonal().Length());
        if (poly.size() < 3) return;
        ON_Polyline frame;
        for (const ON_3dPoint& q : poly) frame.Append(q);
        frame.Append(poly.front());
        p.curves.push_back(std::make_shared<ON_PolylineCurve>(frame));
        p.fills.push_back({PreviewPolyline(poly.begin(), poly.end())});
    }

    void refreshPreview(const CommandContext& ctx) const
    {
        if (!m_previewDirty) return;
        // Card DCUT-4: a line with many options (DrawCut Face=top ... Radial=12) asked for the exact preview after each one
        // (26 s for twelve copies on a cylinder in the window): wait for the last of them.
        if (ctx.optionsWaiting) return;
        m_previewDirty = false;
        m_cached = Preview{};
        const double tol = ctx.doc.absoluteTolerance();
        const Object* o = ctx.doc.find(m_target);
        if (!o) return;
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = polysurfaceOf(*o, holder);
        std::unique_ptr<ON_Brep> boxHolder;  // card MTOOLS: a mesh's or SubD's box gives the cutter its reach
        if (!b && o->geometry) {
            ON_3dPoint corners[8];
            o->geometry->BoundingBox().GetCorners(corners);
            boxHolder.reset(ON_BrepBox(corners));
        }
        CutterBuild cb = buildCutter(m_spec, b ? b : boxHolder.get(), tol);
        if (!cb.solid) {
            m_cached.readout = cb.why;
            return;
        }
        m_bottom = m_spec.mode == CutMode::Join ? cb.top : cb.bottom;  // card DCUT-3: where the depth handle sits
        ON_Plane cutPl;
        if (m_spec.shape == CutShape::Plane && cutPlaneOf(m_spec, cutPl)) {
            // Card MTOOLS, follow-up: the cutting plane drawn where it meets the object's box (a little bigger), lightly
            // filled; the side taken away is tinted by the gizmo's handles.
            planeShapeInto(m_cached, cutPl, o->geometry->BoundingBox());
        } else {
            for (int e = 0; e < cb.solid->m_E.Count(); ++e)
                if (ON_Curve* c = cb.solid->m_E[e].DuplicateCurve()) m_cached.curves.push_back(std::shared_ptr<const ON_Curve>(c));
        }
        m_cached.highlight = true;
        // DrawCut follow-up 2: the mirror planes drawn faintly (dashed, lightly filled) where they cross the object's box.
        for (const ON_Plane& mp : m_spec.mirrors) {
            const ON_BoundingBox bb = o->geometry->BoundingBox();
            const auto poly = planeInBox(mp, bb, 0.04 * bb.Diagonal().Length());
            if (poly.size() < 3) continue;
            PreviewPolyline g(poly.begin(), poly.end());
            g.push_back(poly.front());
            m_cached.guides.push_back(g);
            m_cached.fills.push_back({PreviewPolyline(poly.begin(), poly.end())});
        }
        m_cached.readout = std::string(cutModeName(m_spec.mode)) + " " + readout(m_spec);
        if (g_preview && b && m_spec.mode != CutMode::Make && m_spec.mode != CutMode::Knife) {
            std::string why;
            const std::string op = m_spec.mode == CutMode::Join ? "Union" : m_spec.mode == CutMode::Intersect ? "Intersection" : "Difference";
            if (ctx.progress && ctx.windows()) {
                // DrawCut follow-up 2: in the window the exact cut is worked out on a thread (after kPreviewWaitMs without
                // a change); the coarse cut shows meanwhile. Its result is kept, so the call below finds it when ready.
                const std::string key = std::to_string(b->DataCRC(0)) + "|" + std::to_string(cb.solid->DataCRC(0)) + "|" + op + "|" +
                                        std::to_string(m_spec.plane.zaxis.x) + "," + std::to_string(m_spec.plane.zaxis.y) + "," +
                                        std::to_string(m_spec.plane.zaxis.z);
                m_wantKey = key;
                if (key != m_readyKey) {
                    coarseInto(m_cached, ctx, m_spec);
                    m_cached.readout = std::string(cutModeName(m_spec.mode)) + " " + readout(m_spec) +
                                       (cb.copies > 1 ? ", " + std::to_string(cb.copies) + " copies" : "") + " (working out the exact cut)";
                    if (!(m_previewWork && m_previewWorkKey == key) && m_pendingKey != key) {
                        auto body = std::make_shared<ON_Brep>(*b);
                        std::shared_ptr<ON_Brep> cutter(cb.solid->Duplicate());
                        const ON_3dVector up = m_spec.plane.zaxis;
                        m_pending = [body, cutter, op, up, tol] {
                            std::string w;
                            (void)applyCutterBoolean(*body, *cutter, op, ON_3dVector::ZeroVector, 0, CutSide::None, up, tol, w);
                        };
                        m_pendingKey = key;
                    }
                    m_pendingAt = std::chrono::steady_clock::now();  // each change waits again
                    return;
                }
            }
            auto res = applyCutterBoolean(*b, *cb.solid, op, ON_3dVector::ZeroVector, 0, CutSide::None, m_spec.plane.zaxis, tol, why);
            if (auto* rb = ON_Brep::Cast(res.get())) {
                PreviewMarks mk;
                mk.color = ON_Color(232, 71, 43);
                mk.width = 2.4f;
                // Only the edges where the cutter is (the ones the cut makes), not the whole object's outline.
                ON_BoundingBox near = cb.solid->BoundingBox();
                const double pad = 10 * tol;
                near.m_min -= ON_3dVector(pad, pad, pad);
                near.m_max += ON_3dVector(pad, pad, pad);
                for (int e = 0; e < rb->m_E.Count(); ++e) {
                    const ON_BoundingBox eb = rb->m_E[e].BoundingBox();
                    if (!near.Includes(eb)) continue;
                    if (ON_Curve* c = rb->m_E[e].DuplicateCurve()) mk.curves.push_back(std::shared_ptr<const ON_Curve>(c));
                }
                m_cached.marks.push_back(mk);
                m_cached.readout = std::string(cutModeName(m_spec.mode)) + " " + readout(m_spec) + (cb.copies > 1 ? ", " + std::to_string(cb.copies) + " copies" : "");
            } else {
                m_cached.readout = "the cut would fail: " + why;
            }
        }
    }

    Step run(CommandContext& ctx)
    {
        std::string why;
        if (!m_target) {
            if (m_spec.mode != CutMode::Make) return {Step::State::Cancelled, {}, "DrawCut: select the solid to cut (or Object=#id)."};
        } else if (!m_planeResolved && !resolvePlane(ctx, why)) {
            return {Step::State::Cancelled, {}, "DrawCut: " + why};
        }
        if (!m_target) {
            m_spec.plane = ctx.cplane;
            if (m_at) m_spec.plane.origin = *m_at;
            else if (m_center2) m_spec.plane.origin = ctx.cplane.PointAt(m_center2->x, m_center2->y);
        }
        if (m_square && m_spec.shape == CutShape::Rect) m_spec.height = m_spec.width;
        if (const Object* t = m_target ? ctx.doc.find(m_target) : nullptr) {  // Mirror= may come after the face
            std::string mw;
            m_spec.frame = cutFrameFor(*t, m_spec.modFrame, ctx.cplane);  // DrawCut follow-up 2
            m_spec.frameSet = true;
            m_spec.mirrors = mirrorPlanes(m_mirror, m_spec.frame, mw);
            if (!mw.empty()) return {Step::State::Cancelled, {}, "DrawCut: " + mw};
        }
        // DrawCut follow-up 2: in the window, the cut's Booleans on a thread of their own first (asked first when long).
        const long copies = cutCopyCount(m_spec);
        if (copies > kMaxCutCopies)
            return {Step::State::Cancelled, {}, "DrawCut: Array, Radial and Mirror make " + std::to_string(copies) + " copies of this cutter; at most " +
                                                    std::to_string(kMaxCutCopies) + " (fewer copies, or two cutters)."};
        if (!m_warmed && m_target && ctx.progress && ctx.windows()) {
            const double guess = double(copies) * g_msPerCopy;
            if (guess > kAskAboveMs && !m_longConfirmed) {
                m_askingLong = true;
                m_askedMs = guess;
                return cont(ctx, "DrawCut: " + std::to_string(copies) + " copies of the cutter; this cut may take about " + secondsText(guess) +
                                     ". Enter cuts (in the background, Escape stops), Escape goes back to change it.");
            }
            if (copies > 1 || guess > 300)
                if (auto work = drawCutWarmup(ctx.doc, m_target, m_spec)) {
                    m_cutting = startWork(std::move(work));
                    m_cuttingCopies = copies;
                    return cont(ctx, {});
                }
        }
        const bool warmed = m_warmed;
        m_warmed = m_longConfirmed = false;
        DrawCutResult r = drawCut(ctx.doc, m_target, m_spec);
        if (!r.ok) return {Step::State::Cancelled, {}, r.text()};
        if (!warmed)
            for (const auto& [what, ms] : r.steps)
                if (what == "boolean") learnCutTime(ms, copies);
        g_last = m_spec;
        g_lastMirror = m_mirror;
        ctx.doc.setSelection({r.target ? r.target : r.cutter});
        std::string where = m_spec.align == CutAlign::Surface ? (m_faceName.empty() ? "face " + std::to_string(m_face) : "face '" + m_faceName + "'")
                                                              : std::string("Align=") + cutAlignName(m_spec.align);
        return {Step::State::Done, {}, std::string("DrawCut ") + cutModeName(m_spec.mode) + " " + cutShapeName(m_spec.shape) + " on " + where + ": " + r.text()};
    }
};

// ---------------------------------------------------------------------------------------------------- EditCutters

std::vector<ObjectId> selectedCutters(const Document& doc)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected()) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (cutSpecOf(*o)) {
            out.push_back(id);
            continue;
        }
        for (ObjectId c : cuttersOf(doc, id))  // a target selected: its cutters
            if (std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
    }
    return out;
}

// Card DCUT-LIST: the words of a line, a "quoted text" kept whole (Name="front vent").
std::vector<std::string> quotedWords(const std::string& args)
{
    std::vector<std::string> out;
    std::string w;
    bool quoted = false, any = false;
    for (char ch : args) {
        if (ch == '"') {
            quoted = !quoted;
            any = true;
            continue;
        }
        if (!quoted && std::isspace(static_cast<unsigned char>(ch))) {
            if (any || !w.empty()) out.push_back(w);
            w.clear();
            any = false;
            continue;
        }
        w += ch;
    }
    if (any || !w.empty()) out.push_back(w);
    return out;
}

// Card DCUT-LIST: "#3,#7" (or "3;7") as object ids.
std::vector<ObjectId> idList(const std::string& v)
{
    std::vector<ObjectId> out;
    std::string t;
    for (char ch : v + ",") {
        if (ch == ',' || ch == ';') {
            if (!t.empty() && t[0] == '#') t = t.substr(1);
            if (!t.empty()) out.push_back(ObjectId(std::strtoull(t.c_str(), nullptr, 10)));
            t.clear();
        } else if (!std::isspace(static_cast<unsigned char>(ch))) {
            t += ch;
        }
    }
    return out;
}

// Card DCUT-LIST: whether a cutter's cut is on (the layers using it on its target all on).
bool cutterCutOn(const Document& doc, ObjectId cutter)
{
    const auto users = cutterUsers(doc, cutter);
    if (users.empty()) return true;
    const Object* t = doc.find(users.front().first);
    for (int i : users.front().second)
        if (!t->modifiers->layers[size_t(i)].enabled) return false;
    return true;
}

class EditCuttersCommand : public Command {
public:
    const char* name() const override { return "EditCutters"; }
    // Card DCUT-LIST: a line's words come whole to start() (Name="front vent" keeps its space; Cutters= is read before
    // the selection is looked at).
    bool takesArguments() const override { return true; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string said;
        for (const std::string& w : quotedWords(args)) said += take(ctx, w);
        if (m_list) return list(ctx);
        if (wantsChange() && !targets(ctx.doc).empty() && !ctx.optionsWaiting) return apply(ctx);
        return cont(ctx, said);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            for (const std::string& w : quotedWords(in.text)) said += take(ctx, w);
            if (m_list) return list(ctx);
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (targets(ctx.doc).empty()) return {Step::State::Cancelled, {}, "Select the cutters (or the objects they cut) to change."};
            if (!wantsChange()) return list(ctx);
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::vector<std::pair<std::string, std::string>> m_changes;
    bool m_list = false;
    // Card DCUT-LIST: the cutters named by Cutters= (the selection left as it is), and what the list's buttons do.
    std::vector<ObjectId> m_ids;
    std::optional<std::string> m_cut, m_frame, m_name;
    bool m_duplicate = false, m_delete = false;

    bool wantsChange() const { return !m_changes.empty() || m_cut || m_frame || m_name || m_duplicate || m_delete; }
    std::vector<ObjectId> targets(const Document& doc) const
    {
        if (m_ids.empty()) return selectedCutters(doc);
        std::vector<ObjectId> out;
        for (ObjectId id : m_ids)
            if (doc.find(id) && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
        return out;
    }

    std::string take(CommandContext& ctx, const std::string& w)
    {
        const auto [k, v] = splitAssign(w);
        const std::string kl = lowerOf(k);
        const bool word = w.find('=') == std::string::npos;
        if (kl == "list" && word) return m_list = true, std::string();
        if (kl == "enter" && word) return {};  // a line's closing Enter (start() makes the changes at once)
        if (kl == "cutter") {
            std::string t = v;
            if (!t.empty() && t[0] == '#') t = t.substr(1);
            const ObjectId id = ObjectId(std::strtoull(t.c_str(), nullptr, 10));
            if (!ctx.doc.find(id)) return "No object " + v + ". ";
            ctx.doc.setSelection({id});
            return {};
        }
        if (kl == "cutters") {  // card DCUT-LIST: these cutters, the selection kept as it is
            m_ids = idList(v);
            for (ObjectId id : m_ids)
                if (!ctx.doc.find(id)) return "No object " + std::to_string(id) + ". ";
            return {};
        }
        if (kl == "cut") {
            const std::string t = lowerOf(v);
            if (t != "on" && t != "off" && t != "toggle" && t != "yes" && t != "no") return "Cut is On, Off or Toggle. ";
            m_cut = t == "yes" ? "on" : t == "no" ? "off" : t;
            return {};
        }
        if (kl == "frame") {
            const std::string t = lowerOf(v);
            if (t != "show" && t != "hide" && t != "toggle") return "Frame is Show, Hide or Toggle. ";
            m_frame = t;
            return {};
        }
        if (kl == "name") return m_name = v, std::string();
        if (kl == "duplicate" && word) return m_duplicate = true, std::string();
        if (kl == "delete" && word) return m_delete = true, std::string();
        m_changes.emplace_back(k, v);
        return {};
    }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = targets(ctx.doc).empty();
        p.enterAfterOptions = true;
        p.valueOptions = true;
        p.text = p.selectObjects ? tr("Select cutters (or the objects they cut), then the changes (Depth=8, Size=30,10 ...). Press Enter when done")
                                 : tr("Changes for the cutters (Depth=, Size=, Radius=, Array=, Mode= ...; Rotate90; Cut=Off, Frame=Hide). Press "
                                      "Enter to make them");
        for (const char* n : {"Depth", "Size", "Radius", "Offset", "Fillet", "Array", "Mode"}) p.options.push_back(valueOption(n, "", OptionState::Kind::Text));
        p.options.push_back({"Rotate90", ""});
        // Card DCUT-LIST: the cut on or off, the frame shown or hidden, a name, a copy, gone.
        p.options.push_back(valueOption("Cut", m_cut ? *m_cut : "", OptionState::Kind::Choice, {"On", "Off", "Toggle"}));
        p.options.push_back(valueOption("Frame", m_frame ? *m_frame : "", OptionState::Kind::Choice, {"Show", "Hide", "Toggle"}));
        p.options.push_back(valueOption("Name", m_name ? *m_name : "", OptionState::Kind::Text));
        p.options.push_back({"Duplicate", ""});
        p.options.push_back({"Delete", ""});
        p.options.push_back({"List", ""});
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step list(CommandContext& ctx)
    {
        std::string s;
        for (ObjectId id : targets(ctx.doc)) {
            const Object* o = ctx.doc.find(id);
            auto spec = cutSpecOf(*o);
            s += "Cutter " + std::to_string(id) + (o->name.empty() ? std::string() : " '" + o->name + "'") + ": " +
                 (spec ? cutSpecText(*spec) : std::string("(no recipe)"));
            for (const auto& [t, idx] : cutterUsers(ctx.doc, id)) {
                s += "; used by object " + std::to_string(t) + " layer";
                for (int i : idx) {
                    const Modifier& m = ctx.doc.find(t)->modifiers->layers[size_t(i)];
                    s += " " + m.id + (m.enabled ? "" : " (off)");
                }
            }
            if (o->hidden) s += "; its frame hidden";
            s += "\n";
        }
        if (s.empty()) s = "No cutters selected.";
        return {Step::State::Done, {}, s};
    }

    // Card DCUT-LIST: Delete, Name=, Frame=, Cut=, Duplicate on each cutter.
    void listChanges(CommandContext& ctx, const std::vector<ObjectId>& ids, std::vector<ObjectId>& made, std::string& said, int& done)
    {
        int k = 0;
        for (ObjectId id : ids) {
            ++k;
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const std::string who = "Cutter " + std::to_string(id);
            std::string why;
            if (m_delete) {
                bool pieces = false;
                if (!deleteCutter(ctx.doc, id, &pieces, &why)) {
                    said += who + ": " + why + ". ";
                    continue;
                }
                ++done;
                said += who + " deleted with its cut" + (pieces ? " and the piece it made" : std::string()) + ". ";
                continue;
            }
            if (m_name) {
                const std::string n = ids.size() == 1 || m_name->empty() ? *m_name : *m_name + "-" + std::to_string(k);
                ctx.doc.setObjectName(id, n);
                ++done;
                said += who + (n.empty() ? " has no name now. " : " named '" + n + "'. ");
            }
            if (m_frame) {
                o = ctx.doc.find(id);
                const bool hide = *m_frame == "toggle" ? !o->hidden : *m_frame == "hide";
                ctx.doc.setState(id, hide, o->locked);
                ++done;
                said += who + (hide ? ": its frame hidden (the cut stays). " : ": its frame shown. ");
            }
            if (m_cut) {
                const bool on = *m_cut == "toggle" ? !cutterCutOn(ctx.doc, id) : *m_cut == "on";
                if (!setCutterCut(ctx.doc, id, on, &why)) {
                    said += who + ": " + why + ". ";
                } else {
                    ++done;
                    said += who + (on ? ": its cut on again. " : ": its cut off (the object as if not cut; the cutter kept). ");
                }
            }
            if (m_duplicate) {
                const ObjectId c = duplicateCutter(ctx.doc, id, &why);
                if (!c) {
                    said += who + ": " + why + ". ";
                } else {
                    ++done;
                    made.push_back(c);
                    said += who + " copied in place as cutter " + std::to_string(c) + " (selected: move it, and its own cut follows). ";
                }
            }
        }
    }

    Step apply(CommandContext& ctx)
    {
        std::string said;
        int done = 0;
        const std::vector<ObjectId> ids = targets(ctx.doc);
        std::vector<ObjectId> made;
        listChanges(ctx, ids, made, said, done);
        if (m_delete || m_changes.empty()) {
            if (!made.empty()) ctx.doc.setSelection(made);
            if (!done) return {Step::State::Cancelled, {}, said.empty() ? "No cutter was changed." : said};
            return {Step::State::Done, {}, said};
        }
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            auto spec = cutSpecOf(*o);
            if (!spec) {
                said += "Object " + std::to_string(id) + " has no DrawCut recipe (move it to change the cut). ";
                continue;
            }
            CutSpec s = *spec;
            std::string mirror;
            bool square = false, mirrorGiven = false, frameGiven = false;
            for (const auto& [k, v] : m_changes) {
                const std::string kl = lowerOf(k);
                if (kl == "rotate90") {
                    s.angle += 90;
                    continue;
                }
                if (kl == "move") {  // along the drawing plane: x,y
                    const auto n = nums(v);
                    if (n.size() != 2) return {Step::State::Cancelled, {}, "EditCutters: Move is x,y along the cutter's drawing plane."};
                    s.plane.origin = s.plane.PointAt(n[0], n[1]);
                    continue;
                }
                const std::string why = takeSpecOption(s, k, v, ctx.doc, &mirror, &square);
                if (why == "?") return {Step::State::Cancelled, {}, "EditCutters has no option '" + k + "'."};
                if (!why.empty()) return {Step::State::Cancelled, {}, "EditCutters: " + why};
                if (kl == "mirror") mirrorGiven = true;
                if (kl == "mirrorframe") frameGiven = true;  // DrawCut follow-up 2
            }
            if (square && s.shape == CutShape::Rect) s.height = s.width;
            if (mirrorGiven || frameGiven) {
                const auto users = cutterUsers(ctx.doc, id);
                const Object* t = users.empty() ? nullptr : ctx.doc.find(users.front().first);
                // MirrorFrame alone: the same axes (X, Y ...) taken in the new frame.
                if (!mirrorGiven) {
                    const auto old = frameOfSpec(*spec, t);
                    mirror = mirrorText(spec->mirrors, old ? &*old : nullptr);
                }
                std::string mw;
                if (t) {
                    s.frame = cutFrameFor(*t, s.modFrame, ctx.cplane);
                    s.frameSet = true;
                    s.mirrors = mirrorPlanes(mirror, s.frame, mw);
                } else {
                    s.mirrors.clear();
                }
                if (!mw.empty()) return {Step::State::Cancelled, {}, "EditCutters: " + mw};
            }
            std::string why;
            const auto users = cutterUsers(ctx.doc, id);
            std::vector<double> before;
            for (const auto& u : users) before.push_back(0), (void)u;
            if (!rebuildCutter(ctx.doc, id, s, &why)) {
                said += "Cutter " + std::to_string(id) + ": " + why + ". ";
                continue;
            }
            ++done;
            said += "Cutter " + std::to_string(id) + " made again";
            for (const auto& [t, idx] : users) {
                const Object* to = ctx.doc.find(t);
                std::string problem;
                if (to && to->modifiers)
                    for (int i : idx)
                        if (size_t(i) < to->modifiers->cache.size() && !to->modifiers->cache[size_t(i)].problem.empty()) problem = to->modifiers->cache[size_t(i)].problem;
                said += "; object " + std::to_string(t) + (problem.empty() ? " follows" : " could not follow: " + problem);
            }
            said += ". ";
        }
        if (!made.empty()) ctx.doc.setSelection(made);
        if (!done) return {Step::State::Cancelled, {}, said.empty() ? "No cutter was changed." : said};
        return {Step::State::Done, {}, said};
    }
};

// ---------------------------------------------------------------------------------------------------- ApplyCutters

class ApplyCuttersCommand : public Command {
public:
    const char* name() const override { return "ApplyCutters"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) said += take(w);
        if ((!m_ids.empty() || !targets(ctx.doc).empty()) && !ctx.optionsWaiting) return apply(ctx);
        return cont(ctx, said);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) return cont(ctx, take(in.text));
        if (in.kind == Input::Kind::Enter) {
            if (m_ids.empty() && targets(ctx.doc).empty()) return {Step::State::Cancelled, {}, "Select the objects whose cuts to bake (ones with live cuts)."};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    bool m_delete = false;
    std::vector<ObjectId> m_ids;
    std::string take(const std::string& w)
    {
        const auto [k, v] = splitAssign(w);
        if (lowerOf(k) == "deletecutters") m_delete = yes(v);
        else if (lowerOf(k) == "keepcutters") m_delete = !yes(v);
        else if (lowerOf(k) == "cutters" || lowerOf(k) == "cutter") m_ids = idList(v);  // card DCUT-LIST: only these cutters' cuts
        else return "ApplyCutters has no option '" + k + "'. ";
        return {};
    }
    static std::vector<ObjectId> targets(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : doc.selected()) {
            const Object* o = doc.find(id);
            if (!o) continue;
            if (o->modifiers) {
                for (const Modifier& m : o->modifiers->layers)
                    if (m.kind == ModKind::Boolean) {
                        out.push_back(id);
                        break;
                    }
                continue;
            }
            for (const auto& [t, idx] : cutterUsers(doc, id))  // a cutter selected: the objects it cuts
                if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
            (void)0;
        }
        return out;
    }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = targets(ctx.doc).empty();
        p.enterAfterOptions = true;
        p.valueOptions = true;
        p.text = p.selectObjects ? tr("Select objects with live cuts to bake. Press Enter when done") : tr("Press Enter to bake the cuts");
        p.options.push_back(valueOption("DeleteCutters", m_delete ? "Yes" : "No", OptionState::Kind::Toggle));
        p.options.push_back(valueOption("Cutters", "", OptionState::Kind::Text));  // card DCUT-LIST
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }
    Step apply(CommandContext& ctx)
    {
        std::string said;
        int n = 0;
        if (!m_ids.empty()) {  // card DCUT-LIST: only these cutters' cuts baked, the others stay live
            for (ObjectId c : m_ids) {
                std::string why;
                const auto users = cutterUsers(ctx.doc, c);
                if (!applyCutter(ctx.doc, c, m_delete, &why)) {
                    said += "Cutter " + std::to_string(c) + ": " + why + ". ";
                    continue;
                }
                ++n;
                said += "Cutter " + std::to_string(c) + "'s cut baked into object" + (users.size() == 1 ? " " : "s");
                for (size_t k = 0; k < users.size(); ++k) said += (k ? ", " : "") + std::to_string(users[k].first);
                said += m_delete ? "; the cutter deleted. " : "; the cutter stays (it cuts nothing now). ";
            }
            if (!n) return {Step::State::Cancelled, {}, said.empty() ? "Nothing was baked." : said};
            return {Step::State::Done, {}, said};
        }
        for (ObjectId id : targets(ctx.doc)) {
            std::string why;
            const int k = applyCutters(ctx.doc, id, m_delete, &why);
            if (k < 0) {
                said += "Object " + std::to_string(id) + ": " + why + ". ";
                continue;
            }
            n += k;
            said += "Object " + std::to_string(id) + ": " + std::to_string(k) + (k == 1 ? " cut" : " cuts") + " baked into its shape" +
                    (m_delete ? ", the cutters no longer used deleted. " : "; the cutters stay on the Cutters layer. ");
        }
        if (!n) return {Step::State::Cancelled, {}, said.empty() ? "Nothing was baked." : said};
        return {Step::State::Done, {}, said};
    }
};

// ---------------------------------------------------------------------------------------------------- ExtractCutter

class ExtractCutterCommand : public Command {
public:
    const char* name() const override { return "ExtractCutter"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w;
        while (is >> w) take(w);
        if (target(ctx.doc) && !ctx.optionsWaiting && !args.empty()) return apply(ctx);
        return cont(ctx, {});
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            take(in.text);
            return cont(ctx, {});
        }
        if (in.kind == Input::Kind::Enter) {
            if (!target(ctx.doc)) return {Step::State::Cancelled, {}, "Select the object whose cut (or faces) to take the cutter from."};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::string m_layer, m_faces;
    void take(const std::string& w)
    {
        const auto [k, v] = splitAssign(w);
        if (lowerOf(k) == "layer") m_layer = v;
        else if (lowerOf(k) == "faces") m_faces = v;
    }
    static ObjectId target(const Document& doc)
    {
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry) return id;
        if (!doc.faceParts().empty()) return doc.faceParts().front().first;
        return 0;
    }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = !target(ctx.doc);
        p.enterAfterOptions = true;
        p.valueOptions = true;
        p.text = p.selectObjects ? tr("Select the object with the cut. Press Enter when done")
                                 : tr("Press Enter to take the cutter out (Layer=m3, or Faces=...)");
        p.options.push_back(valueOption("Layer", m_layer, OptionState::Kind::Text));
        p.options.push_back(valueOption("Faces", m_faces, OptionState::Kind::Text));
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }
    Step apply(CommandContext& ctx)
    {
        const ObjectId t = target(ctx.doc);
        std::string why;
        std::vector<int> faces;
        if (!m_faces.empty() || (!ctx.doc.faceParts().empty() && m_layer.empty())) {
            if (!m_faces.empty()) {
                std::vector<PartRef> refs;
                std::stringstream ss(m_faces);
                std::string f;
                while (std::getline(ss, f, ',')) {
                    const auto n = nums(f);
                    if (n.size() == 1 && std::floor(n[0]) == n[0]) refs.push_back(int(n[0]));
                    else refs.push_back(f);
                }
                faces = resolveParts(ctx.doc, *ctx.doc.find(t), true, refs, why);
                if (faces.empty() || !why.empty()) return {Step::State::Cancelled, {}, "ExtractCutter: " + (why.empty() ? std::string("no faces") : why)};
            } else {
                for (const auto& [o, f] : ctx.doc.faceParts())
                    if (o == t) faces.push_back(f);
            }
            const ObjectId id = extractFacesOutline(ctx.doc, t, faces, &why);
            if (!id) return {Step::State::Cancelled, {}, "ExtractCutter: " + why};
            ctx.doc.setSelection({id});
            return {Step::State::Done, {}, "The border of " + std::to_string(faces.size()) + (faces.size() == 1 ? " face" : " faces") + " is curve " +
                                               std::to_string(id) + " on the Cutters layer: cut with it by DrawCut Shape=Custom Curve=#" + std::to_string(id) + "."};
        }
        const ObjectId id = extractCutter(ctx.doc, t, m_layer, &why);
        if (!id) return {Step::State::Cancelled, {}, "ExtractCutter: " + why};
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "The cutter is object " + std::to_string(id) +
                                           " on the Cutters layer: move it and AddModifier Type=Boolean Cutter=#" + std::to_string(id) +
                                           " on another solid, or use it again with DrawCut Shape=Custom."};
    }
};

}  // namespace

// ---- card DCUT-3: the DrawCut panel with no DrawCut running -----------------------------------------------------------------

std::vector<OptionState> drawCutPanelOptions(const Document& doc, ObjectId cutter)
{
    if (cutter) {
        const Object* c = doc.find(cutter);
        const auto spec = c ? cutSpecOf(*c) : std::nullopt;
        if (!spec) return {};
        const auto users = cutterUsers(doc, cutter);
        const Object* t = users.empty() ? nullptr : doc.find(users.front().first);
        std::vector<OptionState> out;
        const auto fr = frameOfSpec(*spec, t);
        for (OptionState& o : recipeOptions(*spec, mirrorText(spec->mirrors, fr ? &*fr : nullptr), false, spec->fromCenter))
            if (o.name != "Align" && o.name != "Live" && o.name != "From") out.push_back(std::move(o));  // fixed once cut
        return out;
    }
    std::vector<OptionState> out = recipeOptions(defaultsSpec(), g_defaultMirror, g_defaultSquare, g_defaultFromCenter);
    out.push_back(valueOption("AutoView", g_autoView ? "Yes" : "No", OptionState::Kind::Toggle));
    out.push_back(valueOption("Preview", g_preview ? "Yes" : "No", OptionState::Kind::Toggle));
    out.push_back(valueOption("Grid", gridText(), OptionState::Kind::Text));
    return out;
}

std::string setDrawCutDefault(const Document& doc, const std::string& key, const std::string& value)
{
    const std::string k = lowerOf(key);
    if (k == "autoview") return g_autoView = yes(value), std::string();
    if (k == "preview") return g_preview = yes(value), std::string();
    if (k == "grid") {
        const std::string t = lowerOf(value);
        if (t == "auto") g_grid = -1;
        else if (t == "off" || t == "no" || t == "0") g_grid = 0;
        else if (const auto n = nums(value); n.size() == 1 && n[0] > 0) g_grid = n[0];
        else return "Grid is Auto, Off or a step above zero.";
        return {};
    }
    if (k == "from") {  // only how a rectangle is drawn by clicks (Center= and Corner= still place typed ones)
        const std::string t = lowerOf(value);
        if (t != "center" && t != "centre" && t != "corner") return "From is Corner or Center.";
        g_defaultFromCenter = t != "corner";
        return {};
    }
    if (k == "mirror") {
        const std::string t = lowerOf(value);
        g_defaultMirror = t == "no" || t == "none" ? std::string() : value;
        return {};
    }
    CutSpec s = defaultsSpec();
    bool square = g_defaultSquare;
    std::string mirror;
    const std::string why = takeSpecOption(s, key, value, doc, &mirror, &square);
    if (why == "?") return "DrawCut has no option '" + key + "'.";
    if (!why.empty()) return why;
    s.plane = ON_Plane::World_xy;
    defaultsSpec() = s;
    g_defaultSquare = square;
    if (k == "depth") g_defaultDepthGiven = true;
    return {};
}

void resetDrawCutDefaults()
{
    defaultsSpec() = CutSpec{};
    g_defaultMirror.clear();
    g_defaultSquare = g_defaultFromCenter = g_defaultDepthGiven = false;
    g_grid = -1;
    g_preview = g_autoView = true;
}

}  // namespace dn

DN_COMMAND("DrawCut", dn::DrawCutCommand())
DN_COMMAND("EditCutters", dn::EditCuttersCommand())
DN_COMMAND("ApplyCutters", dn::ApplyCuttersCommand())
DN_COMMAND("ExtractCutter", dn::ExtractCutterCommand())

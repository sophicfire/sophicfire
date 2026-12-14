// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// One-shot object snaps (docs/commands/osnap_oneshot.md): a short name typed (or picked from the snap menu) while a
// command asks for a point - End, Mid, Between, From, AlongLine ... - decides how the next point is found, for that
// point only; then the ticked (persistent) snaps apply again. Those that need points or an object first (Between, From,
// AlongLine, AlongParallel, OnCrv, OnSrf, OnPolysrf, PerpFrom, TanFrom) gather them, and one-shots typed meanwhile nest:
// From, then Mid, finds the base point with Mid only.
//
// The window gives the cursor (OneShotQuery) and each click; this class says where the cursor's point is and which
// points the command gets. Not an undo step.

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Snap.h"

namespace dn {

enum class OneShot {
    None,
    End, Near, Point, Mid, Cen, Int, Perp, Tan, Quad, Knot, Vertex,  // a snap kind, for one point
    PerpFrom, TanFrom,                                               // a curve, then the point off it
    OnCrv, OnSrf, OnPolysrf,                                         // an object, then a point on it
    Between, From, AlongLine, AlongParallel,
    Multiple, NoSnap,
    // Batch 19 (docs/commands/analysis_annotation.md): a curve, then the point a percentage of its length from the end
    // nearer the pick (1 % steps under the cursor; a number typed gives that percentage exactly).
    Percentage,
};

// The one-shot a typed word names: the short name ("End", "Mid", "PerpFrom") or the command's ("Endobjectsnap",
// "Midpointobjectsnap", "PerpendicularFromobjectsnap", "Multipleobjectsnaps"), any case, with a leading ' or _ allowed.
OneShot oneShotFor(const std::string& word);
const char* oneShotName(OneShot k);  // the short name
const char* oneShotCommandName(OneShot k);  // its name in the command list ("Endobjectsnap")
// All of them, in the order of the snap menu (Shift + right click).
const std::vector<OneShot>& oneShotMenu();
// The persistent snap kind a one-shot is for (End ... Vertex); None for the others.
SnapKind oneShotKind(OneShot k);
// Whether a prompt asks for a point, so one-shot snaps apply (not selecting, not picking curves, edges or faces, not
// Sketch drawing's own inference, not a prompt that turns snaps off).
bool promptWantsPoint(const Prompt& p);

// Where the cursor is, as the window sees it.
struct OneShotQuery {
    const Document* doc = nullptr;
    Projector project;                                  // empty: a typed point (no cursor)
    ON_2dPoint cursor = ON_2dPoint::Origin;
    ON_3dPoint plain = ON_3dPoint::UnsetPoint;          // the cursor's point without snaps (Ortho applied)
    SnapSettings settings;                              // the ticked snaps, as the window has them
    std::optional<ON_3dPoint> last;                     // the command's last point (Perp, Tan)
    std::vector<std::vector<ON_3dPoint>> extra;         // the command's work in progress (findSnap's extra)
    std::vector<const ON_Curve*> extraCurves;
    std::function<double(const ON_3dPoint&)> distance;  // depth in shaded views; empty: none
};

struct OneShotPoint {
    SnapResult snap;                            // the snap found (kind None: the cursor's own point)
    ON_3dPoint point = ON_3dPoint::UnsetPoint;  // the point a click here gives
};

class OneShotSnaps {
public:
    // A one-shot typed while `prompt` is shown: false (with `message`) when it does not apply there.
    bool type(OneShot k, const Prompt& prompt, std::string& message);
    bool active() const { return !m_frames.empty() || m_multiple; }
    bool multiple() const { return m_multiple; }
    // "[End]", "[Between: 第 2 点]", "[From › Mid]"; empty when none is active.
    std::string label() const;
    // The cursor's point.
    OneShotPoint at(const OneShotQuery& q) const;
    // A click (or a typed point) where at() gave `p`: the points the command gets (none while gathering; two for
    // PerpFrom and TanFrom: the point on the curve, then this one). `message` says what happened, when worth saying.
    std::vector<ON_3dPoint> take(const ON_3dPoint& p, const OneShotQuery& q, std::string& message);
    // A point typed on the command line while one-shots gather or constrain: relative coordinates count from From's
    // base point when it has one (else from `last`). Nothing when the text is not a point.
    // `doc` (batch 19): with Percentage waiting for its point, a number typed is the percentage along its curve.
    std::optional<ON_3dPoint> typedPoint(const std::string& text, const ON_Plane& cplane,
                                         const std::optional<ON_3dPoint>& last, const Document* doc = nullptr) const;
    // Guides (the line of AlongLine, the points gathered) and the label beside the cursor at `cursor`.
    void decorate(Preview& preview, const ON_3dPoint& cursor) const;
    // Esc, the command ended or asks for something else: all dropped (MultipleOsnaps too).
    void clear()
    {
        m_frames.clear();
        m_multiple = false;
    }
    // The base of a From waiting for its point (Ortho and typed relative points count from it).
    std::optional<ON_3dPoint> fromBase() const;

private:
    struct Frame {
        OneShot kind = OneShot::None;
        std::set<SnapKind> kinds;     // a snap kind's frame (more with MultipleOsnaps)
        std::vector<ON_3dPoint> pts;  // points gathered
        ObjectId object = 0;          // the object picked (OnCrv, OnSrf, OnPolysrf, PerpFrom, TanFrom)
        int part = -1;                // its edge (OnCrv on a surface edge) or face (OnSrf); -1 the object itself
        bool picked() const { return object != 0; }
        // Points still to gather before the frame gives its point (0: it gives one with the next).
        int pointsToGather() const;
        bool wantsObject() const;
    };
    std::vector<Frame> m_frames;  // bottom first; the top one takes the next click
    bool m_multiple = false;
    mutable double m_percentShown = -1;  // Percentage: where the cursor last was, for the label

    ON_3dPoint constrain(const Frame& f, const ON_3dPoint& p, const OneShotQuery& q) const;
    OneShotPoint topPoint(const OneShotQuery& q) const;
};

// Where the lines from `from` touch `c` (tangents seen along `normal`).
std::vector<ON_3dPoint> tangentPointsFrom(const ON_Curve& c, const ON_3dPoint& from, const ON_3dVector& normal);
// The feet of the perpendiculars from `from` to `c`.
std::vector<ON_3dPoint> perpendicularPointsFrom(const ON_Curve& c, const ON_3dPoint& from);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cameras (docs/commands/camera_views.md): LensLength, Setlenslength, ZoomLens, DollyZoom, PerspectiveAngle, Camera,
// PlaceCameraAndTarget, PlaceTarget, MoveTargetToObjects, TiltView, Set2-PointPerspective, OrientCameraToSrf, Turntable,
// WalkAbout, SynchronizeViews, LinkedViewports, Togglelinkedviews, LockViewport.
//
// They change the active viewport's camera only, through CommandContext::viewAction (the window does it, one step on the
// view history each), so none is an undo step of the model. What the camera is now comes from CommandContext::cameraInfo.
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/CameraMath.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/OrientOnSrf.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lowerKey(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
        if (!std::isspace(c) && c != '_' && c != '-') out.push_back(char(std::tolower(c)));
    return out;
}

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}

std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

std::string shortNum(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

// A number typed, or nothing.
std::optional<double> typedNumber(const std::string& text)
{
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(v)) return std::nullopt;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end) return std::nullopt;
    return v;
}

bool act(CommandContext& ctx, const std::string& op, double value = 0) { return ctx.viewAction && ctx.viewAction(op, value); }

std::optional<CommandContext::CameraInfo> info(const CommandContext& ctx)
{
    return ctx.cameraInfo ? ctx.cameraInfo() : std::nullopt;
}

Step finished(const std::string& msg) { return {Step::State::Done, {}, msg}; }
Step cancelled(const std::string& msg = {}) { return {Step::State::Cancelled, {}, msg}; }
Step more(Prompt p, const std::string& msg = {}) { return {Step::State::Continue, std::move(p), msg}; }

const char* kNoViewport = "No viewport to do that in.";
const char* kNotPerspective = "The active viewport is a parallel view: this works in a Perspective view.";

// A number asked for once: LensLength / Setlenslength (mm), PerspectiveAngle (degrees), TiltView (degrees).
class CameraNumberCommand : public Command {
public:
    enum class Kind { Lens, Angle, Tilt };
    CameraNumberCommand(const char* name, Kind kind) : m_name(name), m_kind(kind) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto cam = info(ctx);
        if (!cam) return cancelled(kNoViewport);
        if (m_kind != Kind::Tilt && !cam->perspective) return cancelled(kNotPerspective);
        if (cam->locked) return cancelled("The viewport is locked (LockViewport, or Unlock in its title menu).");
        m_now = m_kind == Kind::Lens ? cam->lens : m_kind == Kind::Angle ? viewAngleForLens(cam->lens) : cam->roll;
        if (!args.empty()) return input(ctx, Input::typed(args));
        return more(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return finished({});  // kept as it is
        if (in.kind != Input::Kind::Text) return more(prompt());
        if (m_kind == Kind::Tilt && (lowerKey(in.text) == "reset" || lowerKey(in.text) == "level")) {
            act(ctx, "roll", 0);
            return finished("The view is level again.");
        }
        const auto v = typedNumber(in.text);
        if (!v) return more(prompt(), "Type a number.");
        switch (m_kind) {
        case Kind::Lens:
            if (!(*v > 0)) return more(prompt(), "The lens length is more than 0.");
            act(ctx, "lens", *v);
            return finished("Lens length " + shortNum(std::clamp(*v, 1.0, 10000.0)) + " mm.");
        case Kind::Angle:
            if (!(*v > 0 && *v < 180)) return more(prompt(), "The view angle is between 0 and 180 degrees.");
            act(ctx, "lens", lensForViewAngle(*v));
            return finished("View angle " + shortNum(*v) + " degrees (lens " + shortNum(lensForViewAngle(*v)) + " mm).");
        case Kind::Tilt:
            act(ctx, "roll", m_now + *v);
            return finished("View tilted " + shortNum(*v) + " degrees.");
        }
        return finished({});
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        switch (m_kind) {
        case Kind::Lens: p.text = "Lens length, 35 mm equivalent <" + shortNum(m_now) + ">"; break;
        case Kind::Angle: p.text = "View angle across the corners, degrees <" + shortNum(m_now) + ">"; break;
        case Kind::Tilt:
            p.text = "Angle to tilt the view by (now " + shortNum(m_now) + ")";
            p.options.push_back({"Reset", {}});
            break;
        }
        return p;
    }
    const char* m_name;
    Kind m_kind;
    double m_now = 0;
};

// ZoomLens / DollyZoom: a drag in the view changes the lens (the camera stays; or moves too, so the target keeps its
// size); a number typed sets it.
class LensDragCommand : public Command {
public:
    LensDragCommand(const char* name, bool dolly) : m_name(name), m_dolly(dolly) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto cam = info(ctx);
        if (!cam) return cancelled(kNoViewport);
        if (!cam->perspective) return cancelled(kNotPerspective);
        if (cam->locked) return cancelled("The viewport is locked.");
        if (!args.empty()) return input(ctx, Input::typed(args));
        if (!act(ctx, m_dolly ? "tool:dollyzoom" : "tool:zoomlens")) return cancelled(kNoViewport);
        Prompt p;
        p.text = m_dolly ? "Drag up or down in the view (the lens and the distance change together), or type a lens length"
                         : "Drag up or down in the view to change the lens, or type a lens length";
        return more(p);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        act(ctx, "tool:none");
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return finished({});
        if (in.kind == Input::Kind::Text) {
            const auto v = typedNumber(in.text);
            if (v && *v > 0) {
                act(ctx, m_dolly ? "dollylens" : "lens", *v);
                return finished("Lens length " + shortNum(std::clamp(*v, 1.0, 10000.0)) + " mm.");
            }
        }
        return finished({});
    }

private:
    const char* m_name;
    bool m_dolly;
};

// On / Off / Toggle switches: Camera (the display), Set2-PointPerspective, LinkedViewports, LockViewport; Toggle... at once.
class CameraSwitchCommand : public Command {
public:
    CameraSwitchCommand(const char* name, const char* op, const char* what, bool ask) : m_name(name), m_op(op), m_what(what), m_ask(ask) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    bool takesArguments() const override { return true; }  // card 77G: "LockViewport Off" on a line sets it

    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return input(ctx, Input::typed(args));
        if (!m_ask) return set(ctx, -1);
        Prompt p;
        p.text = std::string(m_what) + ": press Enter to switch it";
        for (const char* o : {"On", "Off", "Toggle"}) p.options.push_back({o, {}});
        return more(p);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return set(ctx, -1);
        const std::string k = lowerKey(in.text);
        if (k == "on" || k == "yes") return set(ctx, 1);
        if (k == "off" || k == "no") return set(ctx, 0);
        return set(ctx, -1);
    }

private:
    Step set(CommandContext& ctx, int value)
    {
        if (!info(ctx)) return cancelled(kNoViewport);
        act(ctx, m_op, value);
        // What it is now: the window answers with the state through the same op asked with -2.
        const bool on = act(ctx, m_op, -2);
        return finished(std::string(m_what) + (on ? " on." : " off."));
    }
    const char *m_name, *m_op, *m_what;
    bool m_ask;
};

// Card 39M2d: a clicked point, or one typed (x,y,z; MCP types its points), as other point prompts take them.
std::optional<ON_3dPoint> typedOrPicked(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point) return in.point.IsValid() ? std::optional<ON_3dPoint>(in.point) : std::nullopt;
    if (in.kind != Input::Kind::Text) return std::nullopt;
    auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (p) ctx.lastPoint = p;
    return p;
}

// PlaceCameraAndTarget: the camera's place, then the point it looks at.
class PlaceCameraAndTargetCommand : public Command {
public:
    const char* name() const override { return "PlaceCameraAndTarget"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto cam = info(ctx);
        if (!cam) return cancelled(kNoViewport);
        if (cam->locked) return cancelled("The viewport is locked.");
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const auto pt = typedOrPicked(ctx, in);
        if (!pt) return more(prompt(), in.kind == Input::Kind::Text ? "Pick the point, or type it (x,y,z)." : "");
        if (!m_eye.IsValid()) {
            m_eye = *pt;
            return more(prompt());
        }
        if (pt->DistanceTo(m_eye) < 1e-9) return more(prompt(), "The target cannot be where the camera is.");
        act(ctx, "placecamera:" + pointText(m_eye) + "," + pointText(*pt));
        return finished("Camera placed.");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_eye.IsValid() && cursor.IsValid()) pv.guides.push_back({m_eye, cursor});
        if (m_eye.IsValid()) pv.markers.push_back(m_eye);
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_eye.IsValid() ? "Target location" : "Camera location";
        return p;
    }
    ON_3dPoint m_eye = ON_3dPoint::UnsetPoint;
};

// PlaceTarget: the camera stays, turned towards a point.
class PlaceTargetCommand : public Command {
public:
    const char* name() const override { return "PlaceTarget"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto cam = info(ctx);
        if (!cam) return cancelled(kNoViewport);
        if (cam->locked) return cancelled("The viewport is locked.");
        m_eye = cam->perspective ? cam->eye : ON_3dPoint::UnsetPoint;
        Prompt p;
        p.text = "Target location";
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const auto pt = typedOrPicked(ctx, in);
        if (!pt) {
            Step s = start(ctx, {});
            if (in.kind == Input::Kind::Text && s.state == Step::State::Continue) return more(s.prompt, "Pick the point, or type it (x,y,z).");
            return s;
        }
        act(ctx, "placetarget:" + pointText(*pt));
        return finished("Target placed.");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_eye.IsValid() && cursor.IsValid()) pv.guides.push_back({m_eye, cursor});
        return pv;
    }

private:
    ON_3dPoint m_eye = ON_3dPoint::UnsetPoint;
};

// MoveTargetToObjects: the target to the middle of the objects' box (the view then turns round them).
class MoveTargetToObjectsCommand : public Command {
public:
    const char* name() const override { return "MoveTargetToObjects"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!info(ctx)) return cancelled(kNoViewport);
        if (!ctx.doc.selected().empty()) return apply(ctx);
        Prompt p;
        p.text = "Select objects to aim the camera at. Press Enter when done";
        p.selectObjects = true;
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled("Nothing selected.") : apply(ctx);
        return start(ctx, {});
    }

private:
    Step apply(CommandContext& ctx)
    {
        ON_BoundingBox box;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry) box.Union(o->geometry->BoundingBox());
        if (!box.IsValid()) return cancelled("The objects have no extent.");
        if (const auto cam = info(ctx); cam && cam->locked) return cancelled("The viewport is locked.");
        act(ctx, "placetarget:" + pointText(box.Center()));
        return finished("Target moved to the objects' middle.");
    }
};

// OrientCameraToSrf: looking straight at a surface point, along its normal, from as far as the camera was.
class OrientCameraToSrfCommand : public Command {
public:
    const char* name() const override { return "OrientCameraToSrf"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto cam = info(ctx);
        if (!cam) return cancelled(kNoViewport);
        if (cam->locked) return cancelled("The viewport is locked.");
        m_distance = cam->eye.IsValid() && cam->target.IsValid() ? cam->eye.DistanceTo(cam->target) : 0;
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text && lowerKey(in.text) == "flip") return m_flip = !m_flip, more(prompt());
        if (in.kind != Input::Kind::Face) return more(prompt(), "Click a point on a surface.");
        const Object* o = ctx.doc.find(in.object);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        ON_Plane frame;
        if (!b || in.part < 0 || in.part >= b->m_F.Count() || !faceFrameAt(b->m_F[in.part], in.point, m_flip, 0, frame))
            return more(prompt(), "Click a point on a surface.");
        double d = m_distance;
        if (!(d > 0)) d = std::max(10.0, b->BoundingBox().Diagonal().Length() * 2);
        act(ctx, "placecamera:" + pointText(frame.origin + frame.zaxis * d) + "," + pointText(frame.origin));
        return finished("Camera looking at the surface.");
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Point on the surface to look at";
        p.faceUnderCursor = true;
        p.options.push_back({"Flip", m_flip ? "Yes" : "No"});
        return p;
    }
    double m_distance = 0;
    bool m_flip = false;
};

// Turntable / WalkAbout: the window runs it until Esc (or Enter).
class CameraRunCommand : public Command {
public:
    CameraRunCommand(const char* name, const char* op, const char* prompt, bool perspectiveOnly)
        : m_name(name), m_op(op), m_prompt(prompt), m_perspectiveOnly(perspectiveOnly) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto cam = info(ctx);
        if (!cam) return cancelled(kNoViewport);
        if (m_perspectiveOnly && !cam->perspective) return cancelled(kNotPerspective);
        if (cam->locked) return cancelled("The viewport is locked.");
        const std::string a = lowerKey(args);
        // WalkAbout's toolbar buttons (Walk forward ..., Elevator up / down, the step sizes): one step, or the step size
        // set, and done. The same words typed while WalkAbout runs do it without ending the walk.
        if (isWalk() && !a.empty()) {
            std::string said;
            if (!walkWord(ctx, a, said)) return cancelled(said.empty() ? "WalkAbout: unknown option \"" + args + "\"." : said);
            if (m_askingStep) return more(stepPrompt(), said);
            return finished(said);
        }
        // Turntable, One cycle: one turn round the target, then it ends by itself.
        m_once = !isWalk() && (a == "onecycle" || a == "once" || a == "onerevolution");
        m_walking = isWalk();
        if (!act(ctx, std::string(m_op) + ":start", m_once ? 1 : 0)) return cancelled(kNoViewport);
        Prompt p;
        p.text = m_once ? "The view turns once round its target. Press Esc to stop" : m_prompt;
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_askingStep) {  // StepSize custom: the length of a step
            if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
                if (!m_walking) return finished({});
                m_askingStep = false;
                return more(walkPrompt());
            }
            const auto v = in.kind == Input::Kind::Text ? typedNumber(in.text) : std::nullopt;
            if (!v || !(*v > 0)) return more(stepPrompt(), "Type a length greater than zero.");
            act(ctx, "walksize", -*v);  // negative: a length, not a share of the distance to the target
            m_askingStep = false;
            const std::string said = "Walk step: " + lengthText(ctx.doc, *v) + ".";
            if (!m_walking) return finished(said);
            return more(walkPrompt(), said);
        }
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            act(ctx, std::string(m_op) + ":stop");
            if (m_once && in.kind == Input::Kind::Enter) return finished("One turn done.");
            return finished("Stopped.");
        }
        if (isWalk() && in.kind == Input::Kind::Text) {
            std::string said;
            if (!walkWord(ctx, lowerKey(in.text), said)) return more(walkPrompt(), said.empty() ? "Unknown input: \"" + in.text + "\"" : said);
            if (m_askingStep) return more(stepPrompt(), said);
            return more(walkPrompt(), said);
        }
        Prompt p;
        p.text = m_once ? "The view turns once round its target. Press Esc to stop" : m_prompt;
        return more(p);
    }

private:
    bool isWalk() const { return std::string(m_op) == "walk"; }
    Prompt walkPrompt() const
    {
        Prompt p;
        p.text = m_prompt;
        return p;
    }
    static Prompt stepPrompt()
    {
        Prompt p;
        p.text = "Length of a walk step";
        return p;
    }
    // A WalkAbout button's words (spaces and case taken out): a step in a direction, or a step size. False when the
    // words mean none of them (or the view would not take the step: `said` says why).
    bool walkWord(CommandContext& ctx, const std::string& a, std::string& said)
    {
        static const struct {
            const char* word;
            int dir;
            const char* done;
        } steps[] = {{"walkforward", 0, "Walked forward."},     {"walkback", 1, "Walked back."},
                     {"walkbackward", 1, "Walked back."},       {"walkleft", 2, "Walked left."},
                     {"walkright", 3, "Walked right."},         {"elevatorup", 4, "Went up."},
                     {"elevatordown", 5, "Went down."}};
        for (const auto& s : steps)
            if (a == s.word) {
                if (!act(ctx, "walkstep", s.dir)) return said = "The step could not be taken: WalkAbout works in a Perspective view.", false;
                said = s.done;
                return true;
            }
        // Step sizes: a share of the distance from the camera to its target (medium: a hundredth, as the keys).
        static const struct {
            const char* word;
            double share;
            const char* name;
        } sizes[] = {{"stepsizesmall", 0.0025, "small"},           {"stepsizemediumsmall", 0.005, "medium small"},
                     {"stepsizemedium", 0.01, "medium"},           {"stepsizemediumlarge", 0.02, "medium large"},
                     {"stepsizelarge", 0.05, "large"}};
        for (const auto& s : sizes)
            if (a == s.word) {
                act(ctx, "walksize", s.share);
                char buf[96];
                std::snprintf(buf, sizeof buf, "Walk step: %s (%g%% of the distance to the target).", s.name, s.share * 100);
                said = buf;
                return true;
            }
        if (a == "stepsizecustom") {
            m_askingStep = true;
            return true;
        }
        return false;
    }

    bool m_once = false;        // Turntable, One cycle
    bool m_askingStep = false;  // WalkAbout, step size custom: waiting for the length
    bool m_walking = false;     // WalkAbout running (a word typed during it), not a button's one step
    const char *m_name, *m_op, *m_prompt;
    bool m_perspectiveOnly;
};

// SynchronizeViews: the other parallel views take the active one's scale and middle.
class SynchronizeViewsCommand : public Command {
public:
    const char* name() const override { return "SynchronizeViews"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!act(ctx, "synchronize")) return cancelled("The active viewport is a Perspective view: pick a parallel one to match the others to.");
        return finished("The parallel views match the active one.");
    }
    Step input(CommandContext&, const Input&) override { return finished({}); }
};

}  // namespace

}  // namespace dn

DN_COMMAND("LensLength", dn::CameraNumberCommand("LensLength", dn::CameraNumberCommand::Kind::Lens))
DN_COMMAND("Setlenslength", dn::CameraNumberCommand("Setlenslength", dn::CameraNumberCommand::Kind::Lens))
DN_COMMAND("PerspectiveAngle", dn::CameraNumberCommand("PerspectiveAngle", dn::CameraNumberCommand::Kind::Angle))
DN_COMMAND("TiltView", dn::CameraNumberCommand("TiltView", dn::CameraNumberCommand::Kind::Tilt))
DN_COMMAND("ZoomLens", dn::LensDragCommand("ZoomLens", false))
DN_COMMAND("DollyZoom", dn::LensDragCommand("DollyZoom", true))
DN_COMMAND("Camera", dn::CameraSwitchCommand("Camera", "showcamera", "Camera display", false))
DN_COMMAND("Set2-PointPerspective", dn::CameraSwitchCommand("Set2-PointPerspective", "twopoint", "Two-point perspective", true))
DN_COMMAND("LinkedViewports", dn::CameraSwitchCommand("LinkedViewports", "linkviews", "Linked viewports", true))
DN_COMMAND("Togglelinkedviews", dn::CameraSwitchCommand("Togglelinkedviews", "linkviews", "Linked viewports", false))
DN_COMMAND("LockViewport", dn::CameraSwitchCommand("LockViewport", "lockviewport", "Viewport lock", false))
DN_COMMAND("PlaceCameraAndTarget", dn::PlaceCameraAndTargetCommand())
DN_COMMAND("PlaceTarget", dn::PlaceTargetCommand())
DN_COMMAND("MoveTargetToObjects", dn::MoveTargetToObjectsCommand())
DN_COMMAND("OrientCameraToSrf", dn::OrientCameraToSrfCommand())
DN_COMMAND("Turntable", dn::CameraRunCommand("Turntable", "turntable", "The view turns round its target. Press Esc to stop", false))
DN_COMMAND("WalkAbout", dn::CameraRunCommand("WalkAbout", "walk",
                                             "Walk: arrow keys or W A S D, Q and E down and up, Shift faster; drag to look round. Press Esc to end",
                                             true))
DN_COMMAND("SynchronizeViews", dn::SynchronizeViewsCommand())

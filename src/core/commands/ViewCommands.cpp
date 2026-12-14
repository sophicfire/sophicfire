// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ViewCommands.h"

#include <cctype>
#include <cmath>
#include <cstdlib>

namespace dn {

namespace {

std::string key(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
        if (!std::isspace(c) && c != '_' && c != '-') out.push_back(char(std::tolower(c)));
    return out;
}

Step done(const std::string& msg) { return {Step::State::Done, {}, msg}; }

bool act(CommandContext& ctx, const std::string& op, double value = 0)
{
    return ctx.viewAction && ctx.viewAction(op, value);
}

}  // namespace

Step ViewActionCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string op = m_op;
    if (op == "rotatecamera" && !args.empty()) op += ":" + key(args);
    if (!act(ctx, op)) {
        if (op == "undoview") return done("No view before this one.");
        if (op == "redoview") return done("No view to go forward to.");
        return {Step::State::Cancelled, {}, "No viewport to do that in."};
    }
    return done(m_done);
}

Prompt ViewChoiceCommand::prompt() const
{
    Prompt p;
    // No points are asked: no snaps looked for at every mouse move (修正 2026-11-24, the user: Zoom's window froze in a
    // big model, each move of the drag searching every curve for a snap).
    p.noSnap = true;
    if (m_askFactor) {
        p.text = "Zoom factor (more than 1: closer)";
        return p;
    }
    switch (m_kind) {
    case Kind::Zoom:
        // 2026-11-22, the user: having to pick Window before dragging is backwards. A drag zooms to that window at once,
        // as soon as Zoom starts; the options are the other ways.
        p.text = "Zoom (drag a window, or choose)";
        for (const char* o : {"Window", "Dynamic", "Target", "Factor", "Extents", "Selected", "OneToOne", "OneToOneCalibration"})
            p.options.push_back({o, {}});
        break;
    case Kind::SetView:
        p.text = "View to set";
        for (const char* o : {"Top", "Bottom", "Front", "Back", "Right", "Left", "Perspective", "CPlaneTop", "CPlaneBottom",
                              "CPlaneFront", "CPlaneBack", "CPlaneRight", "CPlaneLeft", "TwoPointPerspective"})
            p.options.push_back({o, {}});
        break;
    case Kind::RotateCamera:
        p.text = "Turn the view";
        for (const char* o : {"Left", "Right", "Up", "Down"}) p.options.push_back({o, {}});
        break;
    case Kind::ZoomFactor: p.text = "Zoom factor (more than 1: closer)"; break;
    }
    return p;
}

Step ViewChoiceCommand::start(CommandContext& ctx, const std::string& args)
{
    if (m_kind == Kind::ZoomFactor) m_askFactor = true;
    if (!args.empty()) return choose(ctx, args);
    if (m_kind == Kind::Zoom) act(ctx, "tool:zoomwindow");  // a drag in any view zooms to it; the window then ends Zoom
    return {Step::State::Continue, prompt(), {}};
}

Step ViewChoiceCommand::choose(CommandContext& ctx, const std::string& choiceIn)
{
    std::string k = key(choiceIn);
    if (m_kind == Kind::Zoom) {
        if (k.rfind("zoom", 0) == 0) k = k.substr(4);  // "Zoom Window" from the menu
        // The window dragged at the first prompt (the window sends this when the drag is done).
        if (k == "dragdone") return done({});
        // Another way chosen: the drag armed at the start no longer waits.
        if (k != "window" && k != "dynamic" && k != "target") act(ctx, "tool:none");
        if (k == "window") return act(ctx, "tool:zoomwindow") ? done("Drag a window to zoom to.") : done("No viewport.");
        if (k == "dynamic") return act(ctx, "tool:zoomdynamic") ? done("Drag up to zoom in, down to zoom out.") : done("No viewport.");
        if (k == "target") return act(ctx, "tool:zoomtarget") ? done("Drag a window round the new target.") : done("No viewport.");
        if (k == "extents" || k == "extentsall" || k == "allextents") {
            act(ctx, k == "extents" ? "zoomextents" : "zoomextentsall");
            return done({});
        }
        if (k == "selected" || k == "selectedall") {
            act(ctx, k == "selected" ? "zoomselected" : "zoomselectedall");
            return done({});
        }
        // Card 39A (docs/commands/batch39_plan.md): View > Zoom > One to One (one millimetre of the model as one on the
        // screen, as Zoom1To1) and One to One Calibration (the screen measured, as Zoom1To1Calibrate).
        if (k == "onetoone" || k == "1to1")
            return act(ctx, "zoom1to1") ? done("One millimetre of the model is one on the screen.")
                                        : Step{Step::State::Cancelled, {}, "No viewport, or the screen's size is unknown."};
        if (k == "onetoonecalibration" || k == "1to1calibrate" || k == "1to1calibration")
            return act(ctx, "calibrate1to1") ? done({}) : Step{Step::State::Cancelled, {}, "No screen to calibrate."};
        if (k == "factor") {
            m_askFactor = true;
            return {Step::State::Continue, prompt(), {}};
        }
        return {Step::State::Continue, prompt(), "Choose how to zoom."};
    }
    if (m_kind == Kind::SetView) {
        // "World Top", "Top", "CPlane Top", "CPlaneTop".
        // Card 58F: "World" and "CPlane" as words of their own (a line's words given one by one: "SetView World Top")
        // wait for the view's name; they were refused as no view.
        if (k == "world" || k == "cplane") {
            m_said = k;
            return {Step::State::Continue, prompt(), {}};
        }
        if (!m_said.empty()) {
            k = m_said + k;
            m_said.clear();
        }
        if (k.rfind("world", 0) == 0) k = k.substr(5);
        // Card 39A: Two Point Perspective, the Perspective view with its verticals kept upright (Set2-PointPerspective).
        if (k == "twopointperspective" || k == "2pointperspective") {
            if (!act(ctx, "setview:perspective")) return {Step::State::Cancelled, {}, "No viewport to do that in."};
            act(ctx, "twopoint", 1);
            return done("Two-point perspective.");
        }
        const bool side = k.rfind("cplane", 0) == 0;
        if (side) k = k.substr(6);
        if (act(ctx, std::string(side ? "cplaneview:" : "setview:") + k)) return done({});
        return {Step::State::Continue, prompt(), "No view by that name."};
    }
    if (m_kind == Kind::RotateCamera) {
        if (k == "left" || k == "right" || k == "up" || k == "down") {
            act(ctx, "rotatecamera:" + k);
            return done({});
        }
        return {Step::State::Continue, prompt(), "Left, Right, Up or Down."};
    }
    return {Step::State::Continue, prompt(), {}};
}

Step ViewChoiceCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
        if (m_kind == Kind::Zoom && !m_askFactor) act(ctx, "tool:none");  // the drag armed at the start
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
    if (m_askFactor) {
        char* end = nullptr;
        const double f = std::strtod(in.text.c_str(), &end);
        if (end == in.text.c_str() || !(f > 0) || !std::isfinite(f)) return {Step::State::Continue, prompt(), "Type a number more than 0."};
        act(ctx, "zoomfactor", f);
        return done({});
    }
    return choose(ctx, in.text);
}

}  // namespace dn

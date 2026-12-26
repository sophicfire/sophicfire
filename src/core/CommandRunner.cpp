// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CommandRunner.h"
#include "core/GenRecord.h"
#include "core/ActionLog.h"
#include "core/Cage.h"
#include "core/History.h"
#include "core/ClippingPlane.h"
#include "core/Picking.h"
#include "core/Check.h"
#include "core/Tr.h"
#include "core/PointInput.h"
#include "core/PausedDomains.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace dn {

bool selectKindAllows(unsigned kinds, const ON_Geometry& g)
{
    if (kinds == SelectAnyKind) return true;
    if (ON_InstanceRef::Cast(&g)) return kinds & SelectBlocks;
    // A SubD: its own kind (the selection filter), and also where only meshes are asked for (MeshBoolean and the like
    // use its display mesh; a filter that turns SubD off keeps surfaces on, so it is not taken there).
    if (ON_SubD::Cast(&g)) return (kinds & SelectSubD) || ((kinds & SelectMeshes) && !(kinds & SelectSurfaces));
    if (ON_ClippingPlaneSurface::Cast(&g)) return kinds & SelectClippingPlanes;
    if (ON_Light::Cast(&g)) return kinds & SelectLights;
    if (isCage(g)) return kinds & SelectOthers;  // a cage (docs/commands/cage_edit.md): "other"
    if (ON_Curve::Cast(&g)) return kinds & SelectCurves;
    if (ON_Point::Cast(&g) || ON_PointCloud::Cast(&g)) return kinds & SelectPoints;
    if (const auto* b = ON_Brep::Cast(&g)) return kinds & (b->m_F.Count() > 1 ? SelectPolysurfaces : SelectSurfaces);
    if (ON_Surface::Cast(&g)) return kinds & SelectSurfaces;
    if (ON_Mesh::Cast(&g)) return kinds & SelectMeshes;
    if (ON_Annotation::Cast(&g) || ON_TextDot::Cast(&g) || ON_Hatch::Cast(&g)) return kinds & SelectAnnotations;
    return kinds & SelectOthers;
}

namespace {

std::string pointText(const ON_3dPoint& p)
{
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.6g,%.6g,%.6g", p.x, p.y, p.z);
    return buf;
}

std::string describe(const Input& in)
{
    switch (in.kind) {
    case Input::Kind::Point: return "point " + pointText(in.point);
    case Input::Kind::Text: return "typed \"" + in.text + "\"";
    case Input::Kind::Enter: return "Enter";
    case Input::Kind::Escape: return "Esc";
    case Input::Kind::Curve: return "curve #" + std::to_string(in.object) + " at " + pointText(in.point);
    case Input::Kind::Box:
        return std::string(in.crossing ? "crossing" : "window") + " box over " + std::to_string(in.samples.size()) + " curves";
    case Input::Kind::Edge: return "edge " + std::to_string(in.part) + " of #" + std::to_string(in.object) + " at " + pointText(in.point);
    case Input::Kind::Face: return "face " + std::to_string(in.part) + " of #" + std::to_string(in.object) + " at " + pointText(in.point);
    case Input::Kind::Edges: {
        std::string s = "edges";
        for (const auto& [id, e] : in.parts) s += " #" + std::to_string(id) + "/" + std::to_string(e);
        return s;
    }
    case Input::Kind::Groups: return "box over " + std::to_string(in.parts.size()) + " groups";
    case Input::Kind::Faces: {
        std::string s = "faces";
        for (const auto& [id, f] : in.parts) s += " #" + std::to_string(id) + "/" + std::to_string(f);
        return s;
    }
    case Input::Kind::Stroke: return "stroke";
    case Input::Kind::Drag:  // batch 15, terrain card: a brush's press, move or release
        return std::string(in.part == 0 ? "brush down at " : in.part == 2 ? "brush up at " : "brush at ") + pointText(in.point);
    }
    return "?";
}

// The commands that may take broken objects (docs/commands/open_broken_objects.md): those that only read them, move or
// copy them whole, take them apart, select, show or hide them. Every other command refuses them, so a command added
// later is kept from them until it is named here.
bool takesBroken(const std::string& name)
{
    static const char* const names[] = {
        "Check", "CheckNewObjects", "What", "List", "InvertandHide", "ShowEdges", "RebuildEdges", "ExtractBadSrf", "RefitTrim", "ReplaceEdge", "ZoomNaked", "ShowEdgesOff", "EdgeTools", "Delete", "Hide", "Show", "ShowSelected", "HideSwap", "Isolate", "Unisolate", "Lock",
        "Unlock", "UnlockSelected", "Move", "Copy", "Rotate", "Rotate3D", "Scale", "Scale2D", "Scale1D", "Mirror",
        "Orient", "Orient3Pt", "Explode", "ExtractSrf", "Group", "Ungroup", "UngroupAll", "AddToGroup", "RemoveFromGroup",
        "SetGroupName", "SetLinetype", "Export", "Undo", "Redo", "Invert", "Cancel", "UndoView", "RedoView", "Plan", "4View",
        "4ViewthenZoomAllExtents", "4ViewZoom", "MaxViewport", "RotateView", "Pan", "SetView", "RotateCamera", "NamedCPlane",
        "UndoCPlane", "RedoCPlane", "UndoCPlaneChange", "RedoCPlaneChange", "Togglelinetypedisplay", "Isometric",
        "NortheastView", "NorthwestView", "SoutheastView", "Southwestview", "OneView", "CloseViewport", "ViewCaptureToFile",
        "ViewCaptureToClipboard"};
    for (const char* n : names)
        if (name == n) return true;
    for (const char* prefix : {"Sel", "Zoom", "CPlane"})
        if (name.rfind(prefix, 0) == 0) return true;
    return false;
}

// ---- Batch 27B (docs/commands/mcp_ai_modeling.md): options written Name=Value.
std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

const OptionState* offeredOption(const Prompt& p, const std::string& name)
{
    const std::string n = lowered(name);
    for (const OptionState& o : p.options)
        if (lowered(o.name) == n) return &o;
    return nullptr;
}

// Yes, True, On, Y (and No, False, Off, N) are one value each, whichever the option shows.
std::string yesNo(const std::string& v)
{
    const std::string l = lowered(v);
    if (l == "yes" || l == "true" || l == "on" || l == "y") return "yes";
    if (l == "no" || l == "false" || l == "off" || l == "n") return "no";
    return l;
}

// Whether the option's shown value is the one typed: numbers by value, words ignoring case (the typed word may be the
// start of the shown one, "Mode=Ind" for Individual), Yes/No by meaning.
// Card 37B: half a unit in the last digit a number is shown with ("4.28915": 5e-6), when it is shown with four or more
// significant digits (rounded for showing, as %g does); 0 otherwise ("1", "2.5": taken as exact).
double shownRounding(const std::string& shown)
{
    const size_t e = shown.find_first_of("eE");
    const std::string mant = shown.substr(0, e);
    int sig = 0, decimals = 0;
    bool afterPoint = false, leading = true;
    for (char c : mant) {
        if (c == '.') {
            afterPoint = true;
            continue;
        }
        if (!std::isdigit(static_cast<unsigned char>(c))) continue;
        if (afterPoint) ++decimals;
        if (c != '0') leading = false;
        if (!leading) ++sig;
    }
    if (sig < 4) return 0;
    int exp = 0;
    if (e != std::string::npos) exp = std::atoi(shown.c_str() + e + 1);
    return 0.5 * std::pow(10.0, exp - decimals) * (1 + 1e-9);
}

bool sameValue(const std::string& shown, const std::string& typed)
{
    if (shown.empty() || typed.empty()) return false;
    const auto a = parseNumber(shown), b = parseNumber(typed);
    // Card 37B: a value typed with more digits than the option shows (ExtrudeCrvTapered DraftAngle=4.289153328819018,
    // shown 4.28915) is the value it has, not one refused.
    if (a && b) return std::abs(*a - *b) <= std::max(1e-9 * std::max(1.0, std::abs(*a)), shownRounding(shown));
    const std::string s = yesNo(shown), t = yesNo(typed);
    return s == t || (t.size() < s.size() && s.compare(0, t.size(), t) == 0 && t != "yes" && t != "no");
}

bool samePrompt(const Prompt& a, const Prompt& b)
{
    if (a.text != b.text || a.options.size() != b.options.size()) return false;
    for (size_t i = 0; i < a.options.size(); ++i)
        if (a.options[i].name != b.options[i].name || a.options[i].value != b.options[i].value) return false;
    return true;
}

std::string brokenRefusal(size_t n)
{
    return n == 1 ? tr("%1 selected object is not valid: Check tells why; RebuildEdges may repair it, ExtractBadSrf takes its bad faces out.", n)
                  : tr("%1 selected objects are not valid: Check tells why; RebuildEdges may repair it, ExtractBadSrf takes its bad faces out.", n);
}

}  // namespace

size_t CommandRunner::brokenAmong(const std::vector<ObjectId>& ids) const
{
    size_t n = 0;
    for (ObjectId id : ids)
        if (const Object* o = m_ctx.doc.find(id); o && o->broken) ++n;
    return n;
}

void CommandRunner::notePicked(const std::vector<std::uint64_t>& ids)
{
    for (std::uint64_t id : ids)
        if (id && std::find(m_runPicked.begin(), m_runPicked.end(), id) == m_runPicked.end()) m_runPicked.push_back(id);
}

void CommandRunner::log(std::string line, bool newCommand)
{
    if (newCommand) {
        m_logStarts.push_back(m_log.size());
        while (m_logStarts.size() > std::size_t(kLogCommands)) {
            const std::size_t drop = m_logStarts[1];
            m_log.erase(m_log.begin(), m_log.begin() + std::ptrdiff_t(drop));
            m_logStarts.pop_front();
            for (auto& s : m_logStarts) s -= drop;
        }
    }
    m_log.push_back(std::move(line));
}

namespace {
// busy(): counts a call into the running command while it lasts.
struct InCommand {
    int& n;
    explicit InCommand(int& c) : n(c) { ++n; }
    ~InCommand() { --n; }
    InCommand(const InCommand&) = delete;
    InCommand& operator=(const InCommand&) = delete;
};
// Card 71C: counts start() and input() calls under way, so the run tap hears only the outermost input.
struct TapDepth {
    int& n;
    explicit TapDepth(int& c) : n(c) { ++n; }
    ~TapDepth() { --n; }
    TapDepth(const TapDepth&) = delete;
    TapDepth& operator=(const TapDepth&) = delete;
};
}  // namespace

void CommandRunner::endRunning(const std::string& by)
{
    ++m_ending;
    m_back.reset();
    std::optional<Step> last;
    Back back;
    {
        InCommand in(m_inCommand);
        last = m_cmd->interrupted(m_ctx, by);
        if (last && last->state == Step::State::Done) back = {m_cmd->name(), m_cmd->comesBack(m_ctx.doc)};
    }
    if (last && last->state != Step::State::Continue) {
        apply(*last);
        if (back.ask) m_back = std::move(back);
    }
    // Escape cancels it; one that only goes a step back (a command with prompts of its own) gets it again.
    for (int i = 0; m_cmd && i < 8; ++i) input(Input::escape());
    if (m_cmd) apply({Step::State::Cancelled, {}, {}});
    --m_ending;
}

bool CommandRunner::comeBack()
{
    if (!m_back || m_cmd || m_ending || m_starting) return false;
    const std::string args = m_back->ask(m_ctx.doc);
    if (args.empty()) return false;
    const std::string name = std::exchange(m_back, std::nullopt)->name;
    return args != "-" && start(name, args);
}

bool CommandRunner::start(const std::string& name, const std::string& args)
{
    if (m_inputObserver)  // card 36B: the MCP input log
        m_inputObserver((busy() ? "start refused (" + runningName() + " is busy): " : std::string("start ")) + name + (args.empty() ? "" : " " + args));
    if (busy()) return false;
    const TapDepth tapDepth(m_tapDepth);  // card 71C
    // ---- card draw_partials_finish (docs/commands/draw_partials_finish.md): ByLine, ByArc, ByArcToPoint and
    // ByArcWithCenter started while Polyline (or Lines) runs set how its next segment is drawn; it goes on.
    if (m_cmd && (std::string(m_cmd->name()) == "Polyline" || std::string(m_cmd->name()) == "Lines")) {
        std::string n = name;
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (n == "byline" || n == "byarc" || n == "byarctopoint" || n == "byarcwithcenter") {
            input(Input::typed(name));
            return true;
        }
    }
    if (m_ask) {  // card OPT-CLICK: the Escape below cancels the command, not only its value prompt
        m_prompt = m_ask->back;
        m_ask.reset();
    }
    auto cmd = createCommand(name);
    if (cmd && m_startGuard)  // card PAUSEAI: refused before the running command is touched
        if (const std::string why = m_startGuard(cmd->name()); !why.empty()) {
            say(why);
            m_nextHeld.clear();
            return false;
        }
    if (m_cmd) endRunning(cmd ? cmd->name() : name);
    if (!cmd) {
        say(tr("%1: not implemented yet", name));
        return false;
    }
    m_afterAsk.reset();
    if (asksBeforeEdit(m_ctx.doc, cmd->name())) {  // docs/commands/membrane.md
        m_afterAsk = AfterAsk{cmd->name(), args, m_nextHeld};
        m_nextHeld.clear();
        cmd = editAskCommand(cmd->name());
    }
    m_cmd = std::move(cmd);
    ++m_runs;  // docs/commands/osnap_more.md: SmartTrack's points are kept for one run
    const std::string cmdName = m_cmd->name();
    log(args.empty() ? cmdName : cmdName + " " + args, true);
    if (!takesBroken(cmdName))
        if (const size_t n = brokenAmong(m_ctx.doc.selected())) {
            say("Command: " + cmdName);
            say(brokenRefusal(n));
            m_nextHeld.clear();
            m_cmd.reset();
            m_prompt = {};
            if (m_promptChanged) m_promptChanged();
            return true;
        }
    m_held = std::move(m_nextHeld);  // batch 27B: options typed with the name
    m_nextHeld.clear();
    if (m_actionTap.started) m_actionTap.started(cmdName, args, m_held);  // card 71D
    m_pointGiven = false;
    m_tookInput = false;  // Repeat (docs/commands/tools_files.md)
    m_runArgs = args;
    if (m_tap) m_tap->runStarted(cmdName, args, m_held, m_ctx.cplane);  // card 71C
    if (cmdName != "Undo" && cmdName != "Redo" && cmdName != "Repeat") {  // these are not worth repeating by accident
        m_lastName = cmdName;
        m_lastArgs = args;
        m_lastHeld = m_held;  // batch 27B: repeated with the same options
    }
    if (m_cmd->recordsUndo()) m_ctx.doc.beginUndo(cmdName);
    m_runPicked.clear();  // batch 32C
    m_lastTyped.clear();
    m_runOptions.clear();
    m_seenOptions.clear();  // card 39G3
    m_strokeView.reset();   // card 77G
    m_lastWasEscape = false;  // card 39M2a
    say("Command: " + cmdName);
    // Card 58E: a command of a domain the user dropped (vehicles, clothing, shoes; data/mcp/paused_domains.json
    // hidden_in_ui) has no menu item or button; typed, it still runs, and says the domain is dropped.
    if (const std::string note = dn::paused::droppedNotice(cmdName); !note.empty()) say(note);
    if (m_started) m_started(cmdName);
    m_before.reset();
    if (checkNewObjects() && cmdName != "CheckNewObjects") {
        m_before.emplace();
        for (const Object& o : m_ctx.doc.objects()) (*m_before)[o.id] = o.geometry.get();
    }
    Step step;
    const bool waiting = !m_held.empty();
    {
        InCommand in(m_inCommand);
        m_ctx.optionsWaiting = waiting;
        const std::vector<ObjectId> selBefore = m_ctx.doc.selected();  // batch 32C: taken when the command reads it
        const unsigned long reads = m_ctx.doc.selectionReads();
        step = m_cmd->start(m_ctx, args);
        if (m_ctx.doc.selectionReads() != reads) notePicked(selBefore);
        m_ctx.optionsWaiting = false;
    }
    m_starting = true;
    apply(step);
    m_starting = false;
    // Batch 27B: the options typed with the name, at the first prompt; a command waiting for them on a ready selection
    // then runs.
    const bool enterAfter = waiting && m_cmd && m_prompt.enterAfterOptions;
    if (m_cmd && !m_held.empty()) applyHeld(true);
    if (m_cmd && enterAfter) {
        ++m_quietTap;  // card 71D: the runner's own Enter is no input of the user's
        input(Input::enter());
        --m_quietTap;
    }
    comeBack();  // it ran at once
    return true;
}

std::optional<std::pair<std::string, std::string>> CommandRunner::optionAssignment(const std::string& text)
{
    const size_t eq = text.find('=');
    if (eq == std::string::npos || eq == 0 || eq + 1 >= text.size()) return std::nullopt;
    if (!std::isalpha(static_cast<unsigned char>(text[0]))) return std::nullopt;
    for (size_t i = 0; i < eq; ++i)
        if (!std::isalnum(static_cast<unsigned char>(text[i])) && text[i] != '_') return std::nullopt;
    for (size_t i = eq + 1; i < text.size(); ++i)
        if (std::isspace(static_cast<unsigned char>(text[i]))) return std::nullopt;
    return std::pair{text.substr(0, eq), text.substr(eq + 1)};
}

bool CommandRunner::typedStroke(const std::string& text)
{
    if (!m_cmd || !m_prompt.brushDrag) return false;
    const size_t eq = text.find('=');
    if (eq == std::string::npos) return false;
    std::string key = text.substr(0, eq);
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const std::string value = text.substr(eq + 1);
    if (key == "strokeview") {
        const auto v = parsePoint(value, ON_Plane::World_xy, std::nullopt);
        ON_3dVector d = v ? ON_3dVector(*v) : ON_3dVector::ZeroVector;
        if (!d.Unitize()) {
            say(tr("StrokeView takes the way the stroke looks, as dx,dy,dz (0,0,-1 looks straight down)."));
            return true;
        }
        m_strokeView = d;
        return true;
    }
    if (key != "stroke") return false;
    // The points, ';' between them: on the construction plane when given as x,y.
    std::vector<ON_3dPoint> pts;
    size_t at = 0;
    while (at <= value.size()) {
        size_t end = value.find(';', at);
        if (end == std::string::npos) end = value.size();
        const std::string one = value.substr(at, end - at);
        if (!one.empty()) {
            const auto p = parsePoint(one, m_ctx.cplane, m_ctx.lastPoint);
            if (!p) {
                say(tr("Stroke: \"%1\" is not a point; write Stroke=x,y,z;x,y,z;... (no spaces).", one));
                return true;
            }
            pts.push_back(*p);
        }
        if (end == value.size()) break;
        at = end + 1;
    }
    if (pts.empty()) {
        say(tr("Stroke: give one point or more: Stroke=x,y,z;x,y,z;..."));
        return true;
    }
    m_ctx.lastPoint = pts.back();
    // Between the points as a hand moves: a dozen steps a stretch.
    std::vector<ON_3dPoint> path{pts.front()};
    for (size_t i = 1; i < pts.size(); ++i)
        for (int k = 1; k <= 12; ++k) path.push_back(pts[i - 1] + (pts[i] - pts[i - 1]) * (k / 12.0));
    if (path.size() == 1) path.push_back(path.front());  // one point: pressed and let go there
    ON_3dVector look = m_strokeView ? *m_strokeView : -m_ctx.cplane.zaxis;
    look.Unitize();
    ON_BoundingBox box;
    for (const Object& o : m_ctx.doc.objects())
        if (o.geometry) {
            ON_BoundingBox b;
            if (o.geometry->GetBoundingBox(b, false) && b.IsValid()) box.Union(b);
        }
    for (const ON_3dPoint& p : path) box.Set(p, true);
    const double reach = std::max(1.0, 4 * box.Diagonal().Length());
    const std::optional<ON_Line> rayBefore = m_ctx.cursorRay;
    if (!m_quietLog) log("  typed \"" + text + "\"");
    ++m_quietTap;  // the recorders keep the Stroke= word (taken before this), not its moves
    ++m_quietLog;
    for (size_t i = 0; i < path.size() && m_cmd; ++i) {
        m_ctx.cursorRay = ON_Line(path[i] - look * reach, path[i] + look * reach);
        Input d{Input::Kind::Drag, path[i], {}, 0};
        d.part = i == 0 ? 0 : i + 1 == path.size() ? 2 : 1;
        input(d);
    }
    --m_quietLog;
    --m_quietTap;
    m_ctx.cursorRay = rayBefore;
    return true;
}

void CommandRunner::assignOption(const std::string& text, const std::string& name, const std::string& value)
{
    if (typedStroke(text)) return;  // card 77G: Stroke= given with the command's name
    const Prompt before = m_prompt;
    const OptionState* offered = offeredOption(before, name);
    // The command first: some read Name=Value themselves (FilletEdge, SDFEdit, SubD commands ...), some take values no
    // prompt shows. It took it when it ended, its prompt changed, it said nothing, or it changed the document (MoveUVN's
    // U=1 moves the points and says so).
    if (!m_quietLog) log("  typed \"" + text + "\"");
    m_tookInput = true;
    Step step;
    const unsigned long changes = m_ctx.doc.changeCount();
    {
        InCommand busyNow(m_inCommand);
        step = m_cmd->input(m_ctx, Input::typed(text));
    }
    if (step.state != Step::State::Continue || !samePrompt(step.prompt, before) || step.message.empty() ||
        m_ctx.doc.changeCount() != changes) {
        apply(step);
        return;
    }
    // It answered with a message and the same prompt. If it answers a word that means nothing the same way, it did not
    // understand the form (ExtrudeCrv's "Unknown input", ProjectToCPlane's "Select objects"); otherwise it read it and
    // refused the value (GridOptions' "Spacing=-1"): that answer stands.
    {
        const std::string probe = "=?";
        Step other;
        {
            InCommand busyNow(m_inCommand);
            other = m_cmd->input(m_ctx, Input::typed(probe));
        }
        auto general = [](std::string m, const std::string& typed) {
            for (size_t at; (at = m.find(typed)) != std::string::npos;) m.replace(at, typed.size(), "\x01");
            return m;
        };
        const bool understood = other.state != Step::State::Continue || !samePrompt(other.prompt, before) ||
                                general(other.message, probe) != general(step.message, text);
        if (understood) {
            apply(step);
            return;
        }
    }
    if (offered) {
        if (sameValue(offered->value, value)) {  // it has that value already
            if (m_promptChanged) m_promptChanged();
            return;
        }
        const bool outer = !m_applyingHeld;
        m_applyingHeld = true;  // the prompts on the way are not given the held options
        giveOption(offered->name, value, step.message);
        m_applyingHeld = !outer;
        if (outer && m_cmd && !m_held.empty()) applyHeld(false);
        return;
    }
    // Not offered here: kept for a later prompt (Copy's InPlace, Rotate's Copy typed with the name).
    for (auto& h : m_held)
        if (lowered(h.first) == lowered(name)) {
            h.second = value;
            return;
        }
    m_held.push_back({name, value});
    // Batch 33C: typed with the name (held, given at the first prompt), it is simply kept: said only when typed at a
    // prompt; one never used is said at the end ("option ... was not used").
    if (!m_applyingHeld) say(tr("%1 is not an option here; it is kept for a later prompt.", name + "=" + value));
    if (m_promptChanged) m_promptChanged();
}

void CommandRunner::giveOption(const std::string& name, const std::string& value, const std::string& refused)
{
    const OptionState* o = offeredOption(m_prompt, name);
    if (!o) return;
    const std::string first = o->value, exact = o->name;
    const std::string yn = yesNo(value);
    if (first.empty() && yn == "no") return;  // an action not wanted (InPlace=No)
    std::string last = first;
    const size_t said = m_saidCount;
    // When the value could not be given: the command's own answer to Name=Value says why, unless it spoke since.
    auto notTaken = [&] {
        if (!m_cmd) return;
        const OptionState* now = offeredOption(m_prompt, name);
        if (now && !sameValue(now->value, value) && m_saidCount == said && !refused.empty()) say(refused);
    };
    // Batch 33C: the steps it types for the option are not logged again: the log already has Name=Value once.
    struct Quiet {
        int& n;
        explicit Quiet(int& c) : n(c) { ++n; }
        ~Quiet() { --n; }
    } quiet(m_quietLog);
    for (int i = 0; i < 40 && m_cmd; ++i) {
        input(Input::typed(exact));
        if (!m_cmd) return;
        const OptionState* now = offeredOption(m_prompt, name);
        if (now && sameValue(now->value, value)) return;
        if (!now || now->value == last) {
            // The name asked for the value (a number, a choice of its own), or did its action (InPlace).
            if (first.empty() && yn == "yes") return;
            input(Input::typed(value));
            return notTaken();
        }
        if (now->value == first) {  // round all its values
            say(tr("%1 cannot be %2.", exact, value));
            return;
        }
        last = now->value;
    }
}

void CommandRunner::applyHeld(bool firstPrompt)
{
    if (m_applyingHeld || !m_cmd) return;
    m_applyingHeld = true;
    // At the first prompt all of them are given as if typed there (the command may read some itself); later, those the
    // prompt offers. One not taken is kept again (assignOption).
    const std::string cmdName = m_cmd->name();
    auto pending = std::move(m_held);
    m_held.clear();
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto& [name, value] = pending[i];
        if (!m_cmd) {  // an earlier one ended the command: the rest were not used
            say(tr("%1: option %2 was not used.", cmdName, name + "=" + value));
            continue;
        }
        if (!firstPrompt && !offeredOption(m_prompt, name)) {
            m_held.push_back(pending[i]);
        } else {
            // Batch 33C: given again at a later prompt, it is not logged again (the first prompt logged it).
            if (!firstPrompt) ++m_quietLog;
            // Card 39Z: the command may wait with costly work until the last of them (MultiPipe remade the whole pipe
            // for each option typed with its name).
            m_ctx.optionsWaiting = i + 1 < pending.size();
            assignOption(name + "=" + value, name, value);
            m_ctx.optionsWaiting = false;
            if (!firstPrompt) --m_quietLog;
        }
    }
    m_applyingHeld = false;
}

void CommandRunner::input(const Input& in)
{
    if (m_inputObserver && !(in.kind == Input::Kind::Drag && in.part == 1))  // card 36B: the MCP input log (not each move of a stroke)
        m_inputObserver(!m_cmd ? "no command running: " + describe(in)
                        : busy() ? "dropped, " + runningName() + " is busy: " + describe(in)
                                 : runningName() + " <- " + describe(in) + (m_prompt.selectObjects ? " (" + std::to_string(m_ctx.doc.selected().size()) + " selected)" : ""));
    const bool outerInput = m_tapDepth == 0;  // card 71C
    const TapDepth tapDepth(m_tapDepth);
    if (!m_cmd || busy()) return;
    // Card OPT-CLICK: the open value prompt answered, or a Name=Value command's option named alone. Before the recorders:
    // they see the Name=Value it becomes (giveValue), not the click, the value, Enter or Escape of the short prompt.
    if (m_ask && answerAsk(in)) return;
    if (in.kind == Input::Kind::Text && !m_ask && !m_quietLog && !m_applyingHeld && !optionAssignment(in.text))
        if (const OptionState* o = offeredOption(m_prompt, in.text); o && optionKind(*o, m_prompt) != OptionState::Kind::Plain)
            if (askValue(OptionState(*o))) return;
    // Merge of 71C and 71D: 71C records the outer input as typed (a 71D pick word too: on a rerun it is read back the
    // same way), before 71D turns a pick word into the selection or the part it names.
    if (outerInput && m_tap) m_tap->runInput(in, m_prompt);  // card 71C
    if (pickWordTaken(in)) return;  // card 71D: objects or parts named by a word
    if (m_actionTap.input && !m_quietTap) m_actionTap.input(in, m_prompt);  // card 71D
    if (in.kind == Input::Kind::Text && typedStroke(in.text)) return;  // card 77G
    if (in.kind == Input::Kind::Text)
        if (const auto nv = optionAssignment(in.text)) return assignOption(in.text, nv->first, nv->second);
    if (!m_quietLog) log("  " + describe(in));
    // Broken objects are kept from the commands that would work on their geometry: picked, or chosen with Enter.
    if (!takesBroken(m_cmd->name())) {
        size_t n = 0;
        if (in.kind == Input::Kind::Enter && m_prompt.selectObjects) n = brokenAmong(m_ctx.doc.selected());
        else if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve)
            n = brokenAmong({ObjectId(in.object)});
        else if (in.kind == Input::Kind::Faces || in.kind == Input::Kind::Edges) {
            std::vector<ObjectId> ids;
            for (const auto& [id, part] : in.parts) ids.push_back(ObjectId(id));
            n = brokenAmong(ids) ? 1 : 0;
        }
        if (n) {
            say(brokenRefusal(n));
            if (m_promptChanged) m_promptChanged();
            return;
        }
    }
    // Card OPT-CLICK: an unmarked option with a value named alone, in case the command does not understand the name.
    std::optional<OptionState> pendingAsk;
    if (in.kind == Input::Kind::Text && !m_quietLog && !m_applyingHeld)
        if (const OptionState* o = offeredOption(m_prompt, in.text); o && !o->value.empty() && optionKind(*o, m_prompt) == OptionState::Kind::Plain) {
            pendingAsk = *o;
            pendingAsk->kind = guessedKind(*o);
        }
    const unsigned long changesBefore = m_ctx.doc.changeCount();
    m_lastWasEscape = in.kind == Input::Kind::Escape;  // card 39M2a
    if (in.kind == Input::Kind::Point) m_ctx.lastPoint = in.point;
    const auto before = m_ctx.lastPoint;
    const bool wasPoint = in.kind == Input::Kind::Point;
    m_tookInput = true;
    m_lastTyped = in.kind == Input::Kind::Text ? in.text : std::string();  // batch 33C
    Step step;
    {
        InCommand busyNow(m_inCommand);
        // Batch 32C: what it was given (picked objects, parts; the selection when it reads it), for MadeBy.
        if (in.object) notePicked({in.object});
        for (const auto& [id, part] : in.parts)
            if (id) notePicked({id});
        const std::vector<ObjectId> selBefore = m_ctx.doc.selected();
        const unsigned long reads = m_ctx.doc.selectionReads();
        step = m_cmd->input(m_ctx, in);
        if (m_ctx.doc.selectionReads() != reads) notePicked(selBefore);
    }
    // Card OPT-CLICK: an option with a value named alone (clicked, or typed) that the command did not understand (it
    // answered with the same prompt, calling the word unknown: Cloner's 'Unknown input "Origin"') is asked for its value
    // instead, in a short prompt; the value is given as Name=Value. (A command marked with OptionState::kind never gets
    // here.) No probe word is sent: a command that understood the name may be waiting for its value (FloorsFromMass).
    auto refused = [&] {
        const std::string m = lowered(step.message);
        return step.state == Step::State::Continue && samePrompt(step.prompt, m_prompt) && m.find("unknown") != std::string::npos &&
               (m.find(lowered(in.text)) != std::string::npos || m.find("unknown option") != std::string::npos) &&
               m_ctx.doc.changeCount() == changesBefore;
    };
    if (pendingAsk && refused()) {
        askValue(*pendingAsk);
        return;
    }
    apply(step);
    // A point was given (picked, or typed and taken by the command): Ortho works from it next.
    if (m_cmd && (wasPoint || (m_ctx.lastPoint && (!before || !(*before == *m_ctx.lastPoint))))) m_pointGiven = true;
}

// Card 71D (docs/commands/batch71_blender_unreal.md): a word naming objects or parts, at a prompt that wants them, as
// the "All actions" page writes them ("#3+#5" at a "select objects" prompt sets the selection; "#3@x,y,z" a curve picked,
// "#3/e2@x,y,z" an edge, "#3/f0@x,y,z" a face, "#3/e1+#3/e4" a box of edges). True when the word was taken.
bool CommandRunner::pickWordTaken(const Input& in)
{
    if (in.kind != Input::Kind::Text) return false;
    const auto w = pickWord(in.text, m_prompt, m_ctx.doc);
    if (!w) return false;
    if (!w->error.empty()) {
        say(w->error);
        if (m_promptChanged) m_promptChanged();
        return true;
    }
    if (w->parts) {
        // Card CAGE: SubD parts picked (as Ctrl+Shift picks them); the command takes them with Enter.
        m_ctx.doc.setSubDParts(*w->parts);
        if (m_promptChanged) m_promptChanged();
        return true;
    }
    if (w->select) {
        // The recorder sees the new selection with the next input (as if picked in a viewport).
        m_ctx.doc.setSelection(w->ids);
        if (m_promptChanged) m_promptChanged();
        return true;
    }
    if (w->input) input(*w->input);
    return true;
}

bool CommandRunner::repeatLast()
{
    if (!canRepeat() || busy()) return false;
    const std::string name = m_lastName, args = m_lastArgs;
    m_nextHeld = m_lastHeld;
    return start(name, args);
}

void CommandRunner::typed(const std::string& text)
{
    if (busy()) return;
    if (!m_cmd) {
        // Card 75F (F09): a command typed with its own arguments after its name ("ModifierParts 3 m1 Edges").
        if (const size_t sp = text.find(' '); sp != std::string::npos) {
            const std::string name = text.substr(0, sp);
            const size_t rest = text.find_first_not_of(' ', sp);
            if (const auto c = createCommand(name); c && c->takesArguments()) {
                start(name, rest == std::string::npos ? std::string() : text.substr(rest));
                return;
            }
        }
        if (!text.empty()) start(text);
        else repeatLast();  // Enter with nothing typed repeats the last command
        return;
    }
    if (m_prompt.startsCommands && !m_ask && !text.empty()) {
        const std::string name = text.substr(0, text.find(' '));
        if (name != "Undo" && name != "Redo" && createCommand(name)) {
            start(name);
            return;
        }
    }
    input(text.empty() ? Input::enter() : Input::typed(text));
}

bool CommandRunner::chooseOption(std::size_t i)
{
    if (!m_cmd || i >= m_prompt.options.size()) return false;
    const std::string name = m_prompt.options[i].name;  // copy: the input replaces the prompt
    input(Input::typed(name));
    return true;
}

// ---- Card OPT-CLICK (docs/commands/batch46_plan.md) ----------------------------------------------------------------------

OptionState::Kind CommandRunner::guessedKind(const OptionState& o)
{
    using K = OptionState::Kind;
    if (!o.choices.empty()) return K::Choice;
    if (o.value.empty()) return K::Plain;  // an action (Remove, List)
    const std::string yn = yesNo(o.value);
    if (yn == "yes" || yn == "no") return K::Toggle;
    if (parseNumber(o.value)) return K::Number;
    return K::Text;
}

OptionState::Kind CommandRunner::optionKind(const OptionState& o, const Prompt& p)
{
    using K = OptionState::Kind;
    if (o.kind != K::Plain || !p.valueOptions) return o.kind;
    return guessedKind(o);
}

void CommandRunner::escapeKey()
{
    if (!m_ask || busy()) {
        m_ctx.escapeKey = true;
        input(Input::escape());
        m_ctx.escapeKey = false;
        return;
    }
    if (m_inputObserver) m_inputObserver(runningName() + " <- Escape (back from " + m_ask->name + ")");
    m_prompt = m_ask->back;
    m_ask.reset();
    if (m_promptChanged) m_promptChanged();
}

bool CommandRunner::askValue(const OptionState& o)
{
    using K = OptionState::Kind;
    K kind = o.kind != K::Plain ? o.kind : optionKind(o, m_prompt);
    std::vector<std::string> choices = o.choices;
    if (kind == K::Plain) return false;
    if (kind == K::Toggle) {
        const std::string yn = yesNo(o.value);
        if (yn == "yes" || yn == "no") {
            giveValue(o.name, yn == "yes" ? "No" : "Yes");
            return true;
        }
        kind = K::Choice;  // not set yet: asked
        choices = {"Yes", "No"};
    }
    if (kind == K::Choice && choices.empty()) kind = K::Text;
    const std::string shown = o.value.empty() ? o.name : o.name + " <" + o.value + ">";
    Prompt p;
    switch (kind) {
    case K::Choice:
        p.text = shown;
        for (const std::string& c : choices) p.options.push_back({c, {}});
        break;
    case K::Number: p.text = tr("%1. Type a number", shown); break;
    case K::Point: p.text = tr("%1. Click or type a point", shown); break;
    default: p.text = tr("%1. Type a value", shown); break;
    }
    m_ask = ValueAsk{o.name, o.value, kind, choices, m_prompt};
    m_prompt = std::move(p);
    if (m_promptChanged) m_promptChanged();
    return true;
}

bool CommandRunner::answerAsk(const Input& in)
{
    using K = OptionState::Kind;
    const ValueAsk a = *m_ask;
    switch (in.kind) {
    case Input::Kind::Enter:  // nothing typed: the value stays
        m_prompt = a.back;
        m_ask.reset();
        if (m_promptChanged) m_promptChanged();
        return true;
    case Input::Kind::Escape:  // given by code (a file opened, another command): the command is cancelled (escapeKey goes back)
        m_prompt = a.back;
        m_ask.reset();
        return false;
    case Input::Kind::Text: {
        if (optionAssignment(in.text)) {  // Name=Value typed: taken as ever, at the command's prompt
            m_prompt = a.back;
            m_ask.reset();
            return false;
        }
        std::string v = in.text;
        if (a.kind == K::Choice) {  // a choice by its name in any case, or by the start of it when only one starts so
            const std::string l = lowered(v);
            const std::string* found = nullptr;
            int starts = 0;
            for (const std::string& c : a.choices) {
                if (lowered(c) == l) {
                    found = &c;
                    starts = 1;
                    break;
                }
                if (lowered(c).rfind(l, 0) == 0) found = &c, ++starts;
            }
            if (found && starts == 1) v = *found;
        }
        if (a.kind == K::Number && !parseNumber(v)) {
            say(tr("%1 takes a number.", a.name));
            if (m_promptChanged) m_promptChanged();
            return true;
        }
        giveValue(a.name, v);
        return true;
    }
    case Input::Kind::Point:
        if (a.kind == K::Point) {
            giveValue(a.name, pointText(in.point));
            return true;
        }
        break;
    default: break;
    }
    if (m_promptChanged) m_promptChanged();  // not an answer to this prompt: it still waits
    return true;
}

void CommandRunner::giveValue(const std::string& name, const std::string& value)
{
    if (m_ask) {
        m_prompt = m_ask->back;
        m_ask.reset();
    }
    // Given as if typed at the command's prompt: the recorders (71C, 71D) and the log see Name=Value.
    const int depth = m_tapDepth;
    m_tapDepth = 0;
    input(Input::typed(name + "=" + value));
    m_tapDepth = depth;
}

void CommandRunner::checkNew()
{
    if (!m_before || !checkNewObjects()) return;
    // The curves, surfaces, polysurfaces and meshes the command made or changed: said only when one is not valid.
    std::vector<std::string> bad;
    for (const Object& o : m_ctx.doc.objects()) {
        const auto it = m_before->find(o.id);
        if (it != m_before->end() && it->second == o.geometry.get()) continue;
        const ON_Geometry* g = o.geometry.get();
        if (!(ON_Curve::Cast(g) || ON_Brep::Cast(g) || ON_Mesh::Cast(g))) continue;
        const CheckResult r = checkGeometry(*g, m_ctx.doc.absoluteTolerance());
        if (!r.valid) bad.push_back(objectLabel(m_ctx.doc, o.id) + ": " + r.summary);
    }
    if (bad.empty()) return;
    std::string msg = bad.size() == 1 ? tr("Check: %1 new object is not valid", bad.size()) : tr("Check: %1 new objects are not valid", bad.size());
    for (const std::string& b : bad) msg += "\n  " + b;
    say(msg);
}

std::string CommandRunner::cancelReason() const
{
    const std::string name = m_cmd ? m_cmd->name() : "";
    const Prompt& p = m_prompt;
    if (p.text.empty()) return tr("%1 stopped: it found nothing to work on.", name);
    if (p.stroke > 0 || p.brushDrag)
        return tr("%1 stopped: nothing was drawn at \"%2\". It takes drags in a viewport; typed (through MCP too), give points and Enter, or Stroke=x,y,z;x,y,z;... where the command draws with a brush.", name, p.text);
    if (p.selectObjects && p.pickPoints)
        return tr("%1 stopped: no control points were selected at \"%2\". Turn them on (PointsOn) and pick them (through MCP: select_parts), then Enter.", name, p.text);
    if (p.selectObjects)
        return tr("%1 stopped: nothing was selected at \"%2\". Select what it asks for (through MCP: the select tool with ids from get_scene, before the command or while it waits), then Enter.", name, p.text);
    if (p.pickEdges || p.pickMeshEdges)
        return tr("%1 stopped: no edge was given at \"%2\" (through MCP: send_input part={\"id\": ID, \"edge\": i}, the indices from list_edges).", name, p.text);
    if (p.pickFaces || p.pickMeshFaces || p.faceUnderCursor)
        return tr("%1 stopped: no face was given at \"%2\" (through MCP: send_input part={\"id\": ID, \"face\": i}, the indices from list_faces).", name, p.text);
    if (p.pickCurve || p.curveUnderCursor)
        return tr("%1 stopped: no curve was given at \"%2\" (through MCP: send_input object={\"id\": ID}).", name, p.text);
    return tr("%1 stopped: nothing was given at \"%2\" (a point is typed x,y,z; through MCP also send_input click=[x,y,z]).", name, p.text);
}

void CommandRunner::apply(const Step& given)
{
    // Card 39M2a (docs/commands/command_sweep_report.md 4.3): "X: cancelled" alone, after Enter or an input it could
    // not use, did not say why; it says what was missing (also the reason a played file, MCP's run_command, gives).
    Step step = given;
    m_ask.reset();  // card OPT-CLICK: the command's own answer replaces a value prompt
    if (step.state == Step::State::Cancelled && step.message.empty() && !m_lastWasEscape && m_cmd) step.message = cancelReason();
    if (!step.message.empty()) say(step.message);
    if (step.state == Step::State::Continue) {
        m_prompt = step.prompt;
        m_runOptions.clear();  // batch 32C: the options as the last prompt shows them
        for (const OptionState& o : step.prompt.options)
            if (!o.value.empty()) m_runOptions.emplace_back(o.name, o.value);
        for (const OptionState& o : step.prompt.options)  // card 39G3
            if (std::find(m_seenOptions.begin(), m_seenOptions.end(), o.name) == m_seenOptions.end()) m_seenOptions.push_back(o.name);
        if (!m_starting && !m_held.empty() && !m_applyingHeld) applyHeld(false);  // batch 27B
        if (!m_cmd) return;  // a held option ended it (its callbacks have run)
    } else {
        // Batch 27B: options typed with Name=Value that no prompt offered.
        if (!m_held.empty()) {
            std::string list;
            for (const auto& [n, v] : m_held) list += (list.empty() ? "" : ", ") + n + "=" + v;
            // Card 39G3: with the options its prompts offered, so a wrong name (Cylinder Direction=X: Axis=X) shows.
            std::string offered;
            for (const std::string& o : m_seenOptions) offered += (offered.empty() ? "" : ", ") + o;
            const std::string cmdName = m_cmd ? m_cmd->name() : "";
            if (offered.empty())
                say(m_held.size() == 1 ? tr("%1: option %2 was not used.", cmdName, list) : tr("%1: options %2 were not used.", cmdName, list));
            else
                say(m_held.size() == 1 ? tr("%1: option %2 was not used (its options: %3).", cmdName, list, offered)
                                       : tr("%1: options %2 were not used (its options: %3).", cmdName, list, offered));
            m_held.clear();
        }
        const std::string name = m_cmd ? m_cmd->name() : "";
        const std::string args = m_runArgs;
        const bool tookInput = m_tookInput;
        m_lastEnded = {name, step.state == Step::State::Cancelled, step.message,
                       m_cmd ? m_cmd->wordsAfterEnd() : std::string()};  // batch 27C, 29A
        if (m_cmd && m_cmd->recordsUndo()) {
            if (step.state == Step::State::Done) {
                // Batch 32C (docs/commands/ai_native_features.md): what it was given, kept with what it made.
                StepDetails d;
                for (size_t i = m_logStarts.empty() ? 0 : m_logStarts.back(); i < m_log.size() && d.input.size() < 40; ++i) d.input.push_back(m_log[i]);
                d.options = m_runOptions;
                // Batch 33C: a number typed at the last prompt answers the option the prompt asks for ("Offset distance"
                // with Distance=1.00 shown, 3 typed: Distance 3), so the options say the values used, not the ones shown.
                if (!m_lastTyped.empty()) {
                    char* end = nullptr;
                    std::strtod(m_lastTyped.c_str(), &end);
                    const bool number = end && end != m_lastTyped.c_str() && *end == 0;
                    const std::string asked = lowered(m_prompt.text);
                    if (number)
                        for (auto& [n, v] : d.options) {
                            char* vend = nullptr;
                            std::strtod(v.c_str(), &vend);
                            if (vend && vend != v.c_str() && asked.find(lowered(n)) != std::string::npos) {
                                v = m_lastTyped;
                                break;
                            }
                        }
                }
                d.picked = m_runPicked;
                m_ctx.doc.setStepDetails(std::move(d));
            }
            if (step.state == Step::State::Done) m_ctx.doc.endUndo();
            else m_ctx.doc.cancelUndo();
        }
        if (m_tap && m_cmd && step.state == Step::State::Done) m_tap->runValues(m_cmd->valuesUsed());  // card 71F
        if (m_tap) m_tap->runEnded(name, step.state == Step::State::Done);  // card 71C
        historyCommandEnded();  // docs/commands/history.md: a pressed Record History button lets go once used
        // Release the command before the callbacks, so they see an idle runner.
        m_cmd.reset();
        m_prompt = {};
        if (step.state == Step::State::Done) checkNew();
        m_before.reset();
        if (m_actionTap.ended) m_actionTap.ended(name, step.state == Step::State::Done);  // card 71D
        if (step.state == Step::State::Done && m_finished) m_finished(name);
        if (step.state == Step::State::Cancelled) {
            say(tr("%1: cancelled", name));
            if (m_cancelled) m_cancelled(name);
        }
        if (const int n = takeGenRecordsLost())  // docs/commands/membrane.md
            say(n == 1 ? tr("A membrane was reshaped by hand: it is plain geometry now (Undo brings its anchors back).")
                       : tr("%1 membranes were reshaped by hand: they are plain geometry now (Undo brings their anchors back).", std::to_string(n)));
        if (auto next = std::exchange(m_afterAsk, std::nullopt); next && step.state == Step::State::Done && !m_cmd) {
            m_nextHeld = std::move(next->held);
            start(next->name, next->args);
            return;
        }
        if (comeBack()) return;  // start() has told the window about the new prompt
        // Repeat (docs/commands/tools_files.md): it starts again, unless it ended without input (it would never stop) or
        // the callbacks started something else.
        if (step.state == Step::State::Done && m_autoRepeat && !m_repeatHeld && tookInput && !m_cmd && name != "Undo" &&
            name != "Redo" && name != "Repeat") {
            m_nextHeld = m_lastHeld;
            start(name, args);
            return;  // start() has told the window about the new prompt
        }
    }
    if (m_promptChanged) m_promptChanged();
}

std::string CommandRunner::promptLine() const
{
    if (!m_cmd) return tr("Command");
    std::string s = m_prompt.text;
    if (!m_prompt.options.empty()) {
        s += " (";
        for (const auto& o : m_prompt.options) s += " " + o.name + (o.value.empty() ? "" : "=" + o.value);
        s += " )";
    }
    return s;
}

Preview CommandRunner::preview(const ON_3dPoint& cursor) const
{
    return m_cmd ? m_cmd->preview(m_ctx, cursor) : Preview{};
}

bool CommandRunner::poll()
{
    if (!m_cmd || busy()) return false;
    std::string line;
    std::optional<Step> step;
    bool changed = false;
    {
        InCommand in(m_inCommand);
        changed = m_cmd->poll(line);
        if (!line.empty()) say(line);
        // Batch 18 (docs/commands/remesh_retopo.md): background work that ends the command.
        step = m_cmd->pollStep(m_ctx);
    }
    if (step) {
        apply(*step);
        return true;
    }
    return changed;
}

void CommandRunner::say(const std::string& s)
{
    ++m_saidCount;
    if (!m_logStarts.empty() && s.rfind("Command: ", 0) != 0) log("  : " + s);
    if (m_message) m_message(s);
}

}  // namespace dn

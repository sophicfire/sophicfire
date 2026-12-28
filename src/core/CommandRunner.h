// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Runs one command at a time and keeps its prompt; the UI talks only to this class.

#include <deque>
#include <map>
#include <functional>
#include <vector>
#include <memory>
#include <string>

#include "core/Command.h"

namespace dn {

class CommandRunner {
public:
    const Document& document() const { return m_ctx.doc; }
    explicit CommandRunner(Document& doc) : m_ctx{doc}
    {
        m_ctx.repeatMode = [this](int mode) {  // Repeat (docs/commands/tools_files.md)
            m_autoRepeat = mode < 0 ? !m_autoRepeat : mode > 0;
            return m_autoRepeat;
        };
    }

    // Starts a command by typed name; any running command is cancelled first.
    // Returns false (and reports through the message callback) if the command is not implemented.
    bool start(const std::string& name, const std::string& args = {});
    void input(const Input& in);
    // Text from the command line: starts a command when idle, otherwise goes to the running command.
    void typed(const std::string& text);
    // Picks the i-th option of the current prompt, as if its name had been typed (clicking an
    // option on the command line). Returns false when no command runs or i is out of range.
    bool chooseOption(std::size_t i);
    // ---- Card OPT-CLICK (docs/commands/batch46_plan.md): an option of a Name=Value command (OptionState::kind, or
    // Prompt::valueOptions) clicked, or its name typed alone: a Yes/No flips; otherwise a short prompt of its own asks for
    // the value ("Mode <Grid>" with the choices as options, "CountX <3>. Type a number", "Origin. Click or type a point"),
    // shown instead of the command's; the value given is passed on as Name=Value. Enter with nothing keeps the old value and
    // Escape goes back to the command's prompt (the command goes on); Name=Value typed there is taken as ever.
    bool askingValue() const { return bool(m_ask); }
    // The Escape key pressed by the user: with a value prompt open, back to the command's prompt; otherwise Escape given
    // to the command. (Input::escape() given by code always cancels the command: a file opened, another command started.)
    void escapeKey();
    void end() { if (m_cmd && !busy()) endRunning({}), m_back.reset(); }  // by code (saving): its work kept when it can be, else cancelled
    // The kind an option is taken as (its own, or the one valueOptions gives it).
    static OptionState::Kind optionKind(const OptionState& o, const Prompt& p);
    // The kind an option's value suggests (choices, Yes/No, a number, other text; Plain with no value).
    static OptionState::Kind guessedKind(const OptionState& o);

    // ---- Batch 27B (docs/commands/mcp_ai_modeling.md): options written Name=Value. Typed while a command runs, the
    // command reads it first if it knows that form; otherwise the runner gives it as the prompt's option would be given
    // (a Yes/No option flipped only when it differs, a list option cycled to that value, a number option's name then
    // its value). An option the current prompt does not offer is kept and given at the first later prompt that does;
    // one never used is named in the history when the command ends.
    // "Name=Value" split; nothing when the text is not of that form (a name of letters, digits and _, then a value).
    static std::optional<std::pair<std::string, std::string>> optionAssignment(const std::string& text);
    // Options typed with the next command's name (a command file's or run_command's line): start() takes them and gives
    // them at its first prompt (or later, as above). A command that would run at once on a ready selection waits for
    // them (CommandContext::optionsWaiting).
    void holdOptions(std::vector<std::pair<std::string, std::string>> options) { m_nextHeld = std::move(options); }
    // Card CMDFIX2 (7): CommandContext::lineWordsLeft for the inputs given next (the command file player sets it as it
    // gives a line's words; -1 afterwards).
    void setLineWordsLeft(int n) { m_ctx.lineWordsLeft = n; }
    // Options kept for a later prompt (tests).
    const std::vector<std::pair<std::string, std::string>>& heldOptions() const { return m_held; }

    // Runs the last command started (with the same options) again; false if there is none or one runs.
    // Undo and Redo are not repeated.
    bool repeatLast();
    bool canRepeat() const { return !m_cmd && !m_lastName.empty(); }
    // The command repeatLast would run (empty: none yet); batch 28A tells an MCP client its name.
    const std::string& lastName() const { return m_lastName; }
    // Where Ortho measures from: the point the prompt names, otherwise the last point given in the running
    // command; none before the command's first point.
    std::optional<ON_3dPoint> orthoBase() const
    {
        if (m_cmd && m_prompt.orthoFrom) return m_prompt.orthoFrom;
        return m_cmd && m_pointGiven ? m_ctx.lastPoint : std::nullopt;
    }
    bool active() const { return bool(m_cmd); }
    // The running command's own code is on the stack (a window it asks with, a progress bar that lets events through):
    // input arriving then is dropped, so the command is not finished or replaced under itself (the user, 2026-11-18:
    // QuadRemesh crashed after Enter reached it while its preview ran).
    bool busy() const { return m_inCommand > 0; }
    std::string runningName() const { return m_cmd ? m_cmd->name() : std::string(); }
    // ---- card osnap_more (docs/commands/osnap_more.md): counts commands started, so SmartTrack's remembered points
    // are dropped when another one starts.
    unsigned runCount() const { return m_runs; }
    const Prompt& prompt() const { return m_prompt; }
    std::string promptLine() const;  // "Start of line ( BothSides=No Vertical=No ):"
    Preview preview(const ON_3dPoint& cursor) const;
    // The running command's background work (Command::poll): true when the preview should be drawn again; its line, if
    // any, goes to the history.
    bool poll();
    std::vector<PreviewPolyline> snapTargets() const { return m_cmd ? m_cmd->snapTargets() : std::vector<PreviewPolyline>{}; }
    std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const
    {
        return m_cmd ? m_cmd->snapCurves() : std::vector<std::shared_ptr<const ON_Curve>>{};
    }

    void setCPlane(const ON_Plane& p) { m_ctx.cplane = p; }
    void setFaceUnderCursor(std::optional<std::pair<std::uint64_t, int>> f) { m_ctx.faceUnderCursor = f; }
    void setCurveUnderCursor(std::optional<std::pair<std::uint64_t, int>> c) { m_ctx.curveUnderCursor = c; }
    // Batch 31C: whether the command is driven by an AI client or played lines (CommandContext::scripted).
    void setScriptedCheck(std::function<bool()> check) { m_ctx.scripted = std::move(check); }
    // Callout (card 39I): the active viewport's camera (CommandContext::cameraNow).
    void setCameraNow(std::function<void(ON_3dPoint&, ON_3dPoint&)> f) { m_ctx.cameraNow = std::move(f); }
    // Card 36B: told each input as it reaches the command, or is dropped (busy, nothing running), and each start (the
    // window's MCP input log).
    void setInputObserver(std::function<void(const std::string&)> f) { m_inputObserver = std::move(f); }
    // Card PAUSEAI (core/PausedDomains.h): asked with the command's own name before it starts; a non-empty answer is
    // said instead and the command is not started (start() answers false). The window refuses domains paused for AI
    // clients this way while an AI client works it.
    void setStartGuard(std::function<std::string(const std::string& name)> f) { m_startGuard = std::move(f); }
    // ---- Card 71D (docs/commands/batch71_blender_unreal.md, core/ActionLog.h): the "All actions" recorder's tap: each
    // command started (its name, the options typed with it), each input that reaches it (with the prompt it answers), and
    // how it ended (after its undo step closed). Apart from the MCP input log above.
    struct ActionTap {
        std::function<void(const std::string& name, const std::string& args, const std::vector<std::pair<std::string, std::string>>& held)> started;
        std::function<void(const Input&, const Prompt&)> input;
        std::function<void(const std::string& name, bool finished)> ended;
    };
    void setActionTap(ActionTap tap) { m_actionTap = std::move(tap); }
    // How TextObject asks for its text (the window's dialog; tests give their own).
    void setTextAsker(std::function<std::optional<TextRequest>()> ask) { m_ctx.askText = std::move(ask); }
    void setTextMaker(std::function<std::optional<TextRequest>(const TextGiven&)> make) { m_ctx.makeText = std::move(make); }  // card 39M2c
    void setCPlaneSetter(std::function<void(const ON_Plane&)> set, std::function<bool(int)> step)
    {
        m_ctx.setCPlane = std::move(set);
        m_ctx.stepCPlane = std::move(step);
    }
    void setViewActions(std::function<bool(const std::string&, double)> f) { m_ctx.viewAction = std::move(f); }
    void setZoomTo(std::function<void(const ON_BoundingBox&)> f) { m_ctx.zoomTo = std::move(f); }
    void setTextWindow(std::function<void(const std::string&, const std::string&)> f) { m_ctx.showText = std::move(f); }
    // Batch 23, bricks card: BricksParts' table window (CommandContext::showTable).
    void setTableWindow(decltype(CommandContext::showTable) f) { m_ctx.showTable = std::move(f); }
    // Batch 29B: a panel shown by a command (CommandContext::showPanel).
    void setPanelShower(decltype(CommandContext::showPanel) f) { m_ctx.showPanel = std::move(f); }
    // Card 48B: a diagram sheet shown or written by a command (CommandContext::diagramOut).
    void setDiagramOut(decltype(CommandContext::diagramOut) f) { m_ctx.diagramOut = std::move(f); }
    // Card 47F: a tracery plate shown with its replay slider or written (CommandContext::plateOut).
    void setPlateOut(decltype(CommandContext::plateOut) f) { m_ctx.plateOut = std::move(f); }
    void setViewCapture(std::function<std::pair<int, int>()> size, std::function<std::string(const ViewCaptureRequest&)> capture,
                        std::function<std::optional<std::string>(const std::string&)> askFile)
    {
        m_ctx.viewSize = std::move(size);
        m_ctx.viewCapture = std::move(capture);
        m_ctx.askImageFile = std::move(askFile);
    }
    void setViewLookup(std::function<std::optional<Make2DView>(const std::string&)> f) { m_ctx.viewNamed = std::move(f); }
    // Area selections (docs/commands/area_select.md): whether the key that takes picks out of the selection (Cmd) is held.
    void setDeselectHeld(std::function<bool()> f) { m_ctx.deselectHeld = std::move(f); }
    // SketchPushPull (docs/commands/sketch_push_pull.md): whether Ctrl (or Option) is held, keeping the start face.
    void setKeepHeld(std::function<bool()> f) { m_ctx.keepHeld = std::move(f); }
    // Sketch drawing (docs/commands/sketch_draw_infer.md): the mouse ray and pixel size, and Shift held.
    void setCursorRay(std::optional<ON_Line> ray, std::function<double(const ON_3dPoint&)> pixelSize)
    {
        m_ctx.cursorRay = ray;
        m_ctx.pixelSize = std::move(pixelSize);
        m_ctx.cursorLook.reset();
        m_ctx.cursorSnapped = m_ctx.cursorLoose = false;
    }
    // After setCursorRay: the way the cursor's viewport looks, and whether its point is an object snap's.
    void setCursorView(const ON_3dVector& look, bool snapped, bool parallel = false, bool loose = false)
    {
        m_ctx.cursorLook = look;
        m_ctx.cursorSnapped = snapped;
        m_ctx.cursorParallel = parallel;
        m_ctx.cursorLoose = snapped && loose;
    }
    void setLockHeld(std::function<bool()> f) { m_ctx.lockHeld = std::move(f); }
    void setHeldKeys(std::function<unsigned()> f) { m_ctx.heldKeys = std::move(f); }
    void setNamedViewHooks(std::function<bool(const std::string&, ON_3dmView&, std::vector<unsigned char>&)> current,
                           std::function<bool(const ON_3dmView&, bool)> restore)
    {
        m_ctx.currentView = std::move(current);
        m_ctx.restoreView = std::move(restore);
    }
    void setModelFileAsker(std::function<std::optional<std::string>()> ask) { m_ctx.askModelFile = std::move(ask); }
    void setAnnotationAsker(std::function<std::optional<AnnotationRequest>(const AnnotationRequest&)> ask)
    {
        m_ctx.askAnnotation = std::move(ask);
    }
    // Smooth's window (docs/commands/smooth_softmove.md).
    void setSmoothAsker(std::function<std::optional<SmoothSettings>(const SmoothSettings&, std::function<void(const SmoothSettings&)>)> ask)
    {
        m_ctx.askSmooth = std::move(ask);
    }
    // SubDRelax's window (docs/commands/subd_stitch_relax.md).
    void setRelaxAsker(std::function<std::optional<RelaxOptions>(const RelaxOptions&, std::function<void(const RelaxOptions&)>)> ask)
    {
        m_ctx.askRelax = std::move(ask);
    }
    // Which viewport is active (docs/commands/clipping_planes.md): its index in Document::viewportIds().
    void setActiveViewport(std::function<int()> f) { m_ctx.activeViewport = std::move(f); }
    // ReduceMesh's window (docs/commands/mesh_reduce_trim.md).
    void setReduceAsker(std::function<std::optional<ReduceRequest>(const ReduceRequest&, long, std::function<void(const ReduceRequest&)>)> ask)
    {
        m_ctx.askReduce = std::move(ask);
    }
    // The selection filter (docs/commands/select_more.md): read, set, and its panel shown.
    void setSelectionFilterHooks(std::function<unsigned()> get, std::function<void(unsigned)> set, std::function<void()> show)
    {
        m_ctx.selectionFilter = std::move(get);
        m_ctx.setSelectionFilter = std::move(set);
        m_ctx.showSelectionFilter = std::move(show);
    }
    // QuadRemesh's window and the progress of long work (docs/commands/remesh_ngons.md).
    void setQuadRemeshAsker(std::function<std::optional<QuadRemeshSettings>(const QuadRemeshSettings&, long,
                                                                            std::function<void(const QuadRemeshSettings&)>)> ask)
    {
        m_ctx.askQuadRemesh = std::move(ask);
    }
    void setProgress(std::function<bool(const std::string&, double)> f) { m_ctx.progress = std::move(f); }
    // Cameras (docs/commands/camera_views.md): the active viewport's camera.
    void setLayerToolHooks(std::function<int()> panelLayer, std::function<void(const std::vector<int>&)> highlight,
                           std::function<void()> showStates)
    {
        m_ctx.panelLayer = std::move(panelLayer);
        m_ctx.highlightLayers = std::move(highlight);
        m_ctx.showLayerStates = std::move(showStates);
    }
    // Card grid_snap (docs/commands/grid_snap.md): the grid and the snapping switches.
    void setGridSnapHooks(std::function<std::optional<GridSnapState>()> get, std::function<void(const GridSnapState&, bool)> set)
    {
        m_ctx.gridSnapState = std::move(get);
        m_ctx.setGridSnapState = std::move(set);
    }
    void setCameraInfo(std::function<std::optional<CommandContext::CameraInfo>()> f) { m_ctx.cameraInfo = std::move(f); }
    // Heightfield's picture (docs/commands/surface_patch_drape.md): the window that asks for it, and the reader.
    void setImageReader(std::function<std::optional<std::string>()> ask, std::function<std::optional<GrayImage>(const std::string&)> read)
    {
        m_ctx.askImageToOpen = std::move(ask);
        m_ctx.readImage = std::move(read);
    }
    // Batch 18, voxel card (docs/commands/voxel.md): VoxelFromImage's picture read in colour.
    void setColourImageReader(std::function<std::optional<RgbaImage>(const std::string&)> read) { m_ctx.readColourImage = std::move(read); }
    // Batch 19 (docs/commands/solid_split_transform.md): RemapCPlane's viewports, Gumball's state, MPlane.
    void setTransformCPlaneHooks(std::function<std::vector<std::string>()> names,
                                 std::function<std::optional<ON_Plane>(const std::string&)> cplaneOf,
                                 std::function<CommandContext::GumballState()> gumball,
                                 std::function<void(const CommandContext::GumballState&)> setGumball,
                                 std::function<std::string(const std::string&, std::uint64_t)> mplane)
    {
        m_ctx.viewportNames = std::move(names);
        m_ctx.viewportCPlane = std::move(cplaneOf);
        m_ctx.gumballState = std::move(gumball);
        m_ctx.setGumballState = std::move(setGumball);
        m_ctx.mplane = std::move(mplane);
    }
    // Batch 19, views_windows card (docs/commands/views_windows.md): the active viewport's background bitmap and its
    // screen positions (BackgroundBitmap, PerspectiveMatch).
    void setViewBitmapHooks(std::function<std::optional<ViewBitmap>()> get, std::function<bool(const std::optional<ViewBitmap>&)> set,
                            std::function<std::optional<ON_2dPoint>(const ON_3dPoint&)> toScreen)
    {
        m_ctx.viewBitmap = std::move(get);
        m_ctx.setViewBitmap = std::move(set);
        m_ctx.toScreen = std::move(toScreen);
    }
    // Batch 20 (docs/commands/scripting_extensions.md): Hyperlink's Open.
    void setOpenUrl(std::function<bool(const std::string&)> open) { m_ctx.openUrl = std::move(open); }
    // Batch 22 (docs/commands/nodes.md): NodePlayer's Browse.
    void setFileOpenAsker(std::function<std::optional<std::string>(const std::string&, const std::string&)> ask)
    {
        m_ctx.askFileToOpen = std::move(ask);
    }
    // Batch 23, card F (docs/commands/subd_nodes_tiles.md): TileFaces' tile picker.
    void setTileAsker(std::function<std::optional<std::string>(const std::string&)> ask) { m_ctx.askTile = std::move(ask); }
    // The last point the running command received (for snaps such as Perp).
    const std::optional<ON_3dPoint>& lastPoint() const { return m_ctx.lastPoint; }
    const ON_Plane& cplane() const { return m_ctx.cplane; }

    // Called with each line for the command history, and whenever the prompt changes.
    void onMessage(std::function<void(const std::string&)> f) { m_message = std::move(f); }
    void onPromptChanged(std::function<void()> f) { m_promptChanged = std::move(f); }
    // Called after a command finishes successfully (used to close an undo step).
    void onFinished(std::function<void(const std::string& name)> f) { m_finished = std::move(f); }
    void onCancelled(std::function<void(const std::string& name)> f) { m_cancelled = std::move(f); }
    void onStarted(std::function<void(const std::string& name)> f) { m_started = std::move(f); }
    // Batch 27C (docs/commands/mcp_ai_modeling.md): how the last command ended: its name, whether it was cancelled (by
    // Esc, or by the command itself when it could not go on), and the line it said as it ended (its reason, if any).
    struct Ended {
        std::string name;
        bool cancelled = false;
        std::string message;
        std::string wordsAfterEnd;  // batch 29A: Command::wordsAfterEnd
    };
    const Ended& lastEnded() const { return m_lastEnded; }
    // What was done lately (Markup saves it, docs/commands/markup.md): for each of the last kLogCommands commands, a
    // line for it and one for each input and message, oldest first.
    static constexpr int kLogCommands = 50;
    std::vector<std::string> recentLog() const { return {m_log.begin(), m_log.end()}; }

    // ---- Card tools_files (docs/commands/tools_files.md). Repeat: while on, a command that ends after taking some input
    // starts again by itself (Esc, or another command, ends it). Off at each launch. Held off while a command file plays.
    bool autoRepeat() const { return m_autoRepeat; }
    void setAutoRepeat(bool on) { m_autoRepeat = on; }
    void setRepeatHeld(bool held) { m_repeatHeld = held; }

    // ---- Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): a listener told of each run, of each
    // input given to it from outside (typed, picked, Enter; not the steps the runner types itself for Name=Value or held
    // options), and of its end once its undo step is closed. core/AdjustLast.h keeps the last run to run it again.
    struct RunTap {
        virtual ~RunTap() = default;
        virtual void runStarted(const std::string& name, const std::string& args,
                                const std::vector<std::pair<std::string, std::string>>& held, const ON_Plane& cplane) = 0;
        virtual void runInput(const Input& in, const Prompt& before) = 0;
        virtual void runEnded(const std::string& name, bool done) = 0;
        // Card 71F: the options a run that is done used (Command::valuesUsed), told just before runEnded; most commands
        // tell none.
        virtual void runValues(const std::vector<OptionState>&) {}
    };
    void setRunTap(RunTap* tap) { m_tap = tap; }
    RunTap* runTap() const { return m_tap; }

private:
    RunTap* m_tap = nullptr;  // card 71C
    int m_tapDepth = 0;       // card 71C: input() and start() calls under way (only the outermost input is told)
    bool m_autoRepeat = false, m_repeatHeld = false, m_tookInput = false;  // Repeat (card tools_files)
    std::string m_runArgs;                                                 // the running command's options, to repeat
    // Batch 32C (docs/commands/ai_native_features.md): what the running command took, for its results' MadeBy.
    std::vector<std::uint64_t> m_runPicked;
    std::vector<std::pair<std::string, std::string>> m_runOptions;
    std::vector<std::string> m_seenOptions;  // card 39G3: every option a prompt of this run offered (for "not used")
    void notePicked(const std::vector<std::uint64_t>& ids);
    // How many of these objects are broken (docs/commands/open_broken_objects.md).
    size_t brokenAmong(const std::vector<ObjectId>& ids) const;
    void log(std::string line, bool newCommand = false);
    std::deque<std::string> m_log;
    std::deque<std::size_t> m_logStarts;  // where each logged command begins in m_log
    void apply(const Step& given);
    // Card 39M2a: a command that stopped with nothing said, not by Escape: what it was waiting for and how to give it.
    std::string cancelReason() const;
    bool m_lastWasEscape = false;  // card 39M2a: the last input given to the command was Escape
    void say(const std::string& s);

    CommandContext m_ctx;
    // Batch 27B: options written Name=Value (see optionAssignment).
    std::vector<std::pair<std::string, std::string>> m_held, m_nextHeld, m_lastHeld;
    bool m_applyingHeld = false, m_starting = false;
    int m_quietLog = 0;       // batch 33C: giveOption's own steps are not logged again (the input of MadeBy)
    std::string m_lastTyped;  // batch 33C: the text of the last input given to the command
    void assignOption(const std::string& text, const std::string& name, const std::string& value);
    void giveOption(const std::string& name, const std::string& value, const std::string& refused);
    std::size_t m_saidCount = 0;  // lines said, to tell whether a command answered
    void applyHeld(bool firstPrompt);
    std::string m_lastName, m_lastArgs;  // the command to repeat
    bool m_pointGiven = false;            // the running command has had a point
    std::unique_ptr<Command> m_cmd;
    int m_inCommand = 0;  // busy(): calls into m_cmd under way
    std::function<void(const std::string&)> m_inputObserver;  // card 36B
    std::function<std::string(const std::string&)> m_startGuard;  // card PAUSEAI
    ActionTap m_actionTap;  // card 71D
    int m_quietTap = 0;     // card 71D: inputs the runner gives itself
    bool pickWordTaken(const Input& in);  // card 71D: "#3+#5", "#3@x,y,z" ... (core/ActionLog.h)
    // Card 77G: a brush or drag typed (Stroke=x,y,z;x,y,z;... where the prompt asks for drags, Prompt::brushDrag): given
    // as a press, moves and a release with the mouse ray looking down the construction plane's Z (StrokeView=dx,dy,dz
    // looks along another way), so an AI client or a command file can sketch, sculpt a terrain, paint, edit voxels.
    // True when the text was such a word (taken).
    bool typedStroke(const std::string& text);
    std::optional<ON_3dVector> m_strokeView;  // StrokeView= of this run
    unsigned m_runs = 0;  // card osnap_more: commands started (runCount)
    // CheckNewObjects: each object's geometry when the command started, to find what it made or changed.
    std::optional<std::map<ObjectId, const ON_Geometry*>> m_before;
    void checkNew();
    Prompt m_prompt;
    // Card OPT-CLICK: the option whose value is being asked; `back` is the command's prompt, shown again after.
    struct ValueAsk {
        std::string name, old;
        OptionState::Kind kind = OptionState::Kind::Text;
        std::vector<std::string> choices;
        Prompt back;
    };
    std::optional<ValueAsk> m_ask;
    // docs/commands/membrane.md: a command that would reshape a membrane, waiting for the answer (GenRecord.h).
    struct AfterAsk {
        std::string name, args;
        std::vector<std::pair<std::string, std::string>> held;
    };
    std::optional<AfterAsk> m_afterAsk;
    // A command another one interrupted, to be started again (Command::comesBack).
    struct Back {
        std::string name;
        std::function<std::string(const Document&)> ask;
    };
    std::optional<Back> m_back;
    int m_ending = 0;  // > 0: start() is ending the command that ran before
    void endRunning(const std::string& by);
    bool comeBack();  // true when it was started
    bool askValue(const OptionState& o);  // true when it was taken (a value asked for, or a Yes/No flipped)
    bool answerAsk(const Input& in);      // true when the open ask took the input
    void giveValue(const std::string& name, const std::string& value);
    std::function<void(const std::string&)> m_message;
    std::function<void()> m_promptChanged;
    std::function<void(const std::string&)> m_finished, m_cancelled, m_started;
    Ended m_lastEnded;  // batch 27C
};

}  // namespace dn

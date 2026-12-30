// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "ViewportLayout.h"
#include <map>
#include <memory>
#include <optional>

#include <QDateTime>
#include <QElapsedTimer>
#include <QPointer>
#include <QSet>
// The interface skeleton. Every menu, toolbar and sidebar button comes from the registry;
// commands that are not implemented yet report so in the command history.

#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>
#include <QVector>

#include "Registry.h"
#include "WhereIs.h"
#include "core/UndoEditMore.h"
#include "core/SketchMode.h"
#include "core/Picking.h"
#include "core/CommandRunner.h"
#include "core/AdjustLast.h"  // card 71C
#include "core/Document.h"
namespace dn {
struct FindQuery;  // batch 32C (core/ObjectDesign.h)
struct AnalysisSetup;  // card 41F (core/AnalysisSetup.h)
struct AnalysisExtras;  // card 42A
}
namespace dn::render {
struct SheetOptions;  // card SHOW-BOARD
}
namespace dn::nodes {
class Graph;  // card 72A (core/nodes/NodeGraph.h)
}
#include "core/Gumball.h"
#include "core/DirectEdit.h"
#include "core/SketchInfer.h"
#include "core/History.h"
#include "core/Snap.h"
#include "core/OneShotSnap.h"  // card osnap_oneshot
#include "core/GridSettings.h"  // card grid_snap
#include "core/ToolsFiles.h"
#include "core/SubDPicking.h"
#include "core/SubDModes.h"  // card 77R
#include "core/Sculpt.h"  // batch 18, sculpt card
#include "core/Storyboard.h"  // card 39X2
#include "core/Diagram.h"     // card 41C
#include "core/DiagramViews.h"  // card 51D
#include "core/ActionLog.h"     // card 71D
#include "GeneratorSliders.h"  // card GENSLIDER

class QAction;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QSplitter;
class QStackedWidget;
class QTabBar;
class ViewportWidget;
class CommandButton;
class QFrame;
class QToolButton;
class QProgressDialog;
class WhereRing;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const Registry& registry, QWidget* parent = nullptr);
    ~MainWindow() override;
    // Every open window (docs/commands/multi_window.md), oldest first.
    static const QList<MainWindow*>& windows();
    // The open window whose document a viewport shows (its own, floating, detail or picture viewports), or null. The
    // viewports' painters are static, one for every window: each finds its window through this, never by a window
    // captured when it was installed (that window may be closed: crash 2026-12-06 in the pattern painter).
    static MainWindow* showing(const ViewportWidget* vp);
    // Card document_settings: at start, models autosaved by a DNURBS that did not close are offered back.
    static void offerRecovery();
    // Feeds lines to the command line as if typed (for --run).
    void typeInputs(const QStringList& inputs);
    // Turns the Perspective viewport as a right-drag of (dx, dy) pixels would (for --orbit).
    void orbitPerspective(double dx, double dy);
    // Turns the Perspective viewport `frames` times, painting each, and prints the average time per
    // frame and per stage (for --bench-orbit).
    void benchOrbit(int frames);
    // Card SCULPT-AI-P (--bench-sculpt): a ball of about `faces` triangles made, Sculpt entered and a set stroke dragged
    // over it as a hand does; prints the time of each move (its handling, its painting, by view and stage) and the memory.
    void benchSculpt(int faces);
    // The same, as text; turnBack: the view turned back where it was afterwards (for the control channel).
    QString benchOrbitText(int frames, bool turnBack);
    // Moves a simulated cursor to a world point in the named viewport (for --hover screenshots).
    void hoverAt(const QString& viewport, const ON_3dPoint& world, const QPointF& pixelOffset);
    // Moves a simulated cursor onto the flyout corner of the first button whose left action is this (for screenshots).
    void hoverButtonCorner(const QString& actionId);
    // For screenshots: press a gumball handle ("MoveX", "RotateZ", "Center" ...) in a viewport and drag it
    // by a pixel offset, without letting go.
    void dragGumballForCheck(const QString& viewport, const QString& part, const QPointF& offset);
    // ZoomExtents and its All variant; false for other actions.
    bool runZoom(const QString& id);
    void zoomToSelection(bool all);
    // Opens a flyout toolbar as its button would (also for screenshots); the one open, if any.
    void openFlyoutForCheck(const QString& toolbarId) { showFlyout(toolbarId); }
    QWidget* openFlyout() const { return m_flyout; }
    // The list of matches under the command line while it shows (for screenshots), else null.
    QWidget* matchList() const;
    // A left click at a world point in the named viewport (for screenshots and checks).
    void clickAt(const QString& viewport, const ON_3dPoint& world);
    // A left-button drag between two world points in the named viewport (for screenshots and checks).
    void dragAt(const QString& viewport, const ON_3dPoint& from, const ON_3dPoint& to, bool hold = false);
    // File commands. Each returns false if the user cancelled or the file could not be used.
    bool openFile(const QString& path);
    // Card DWG-A (docs/commands/dwg_import.md): a .dxf, or a .dwg through the converter the user installed, opened as a new
    // untitled model named after it (Save asks where to put the .3dm). No converter: the dialog below.
    bool openDrawing(const QString& path);
    // The dialog saying a DWG needs a free converter, with a button to ODA's download page.
    void showNoDwgConverter();
    bool saveTo(const QString& path);
    // Markup (docs/commands/markup.md): a still of the viewports to mark up, saved with the model and what was done.
    void startMarkup();
    // Puts each viewport's view back as a Markup's 说明.json saved it (for --views-from); false if it cannot be read.
    bool restoreViews(const QString& jsonPath);
    // Allow AI Control (docs/commands/control_channel.md): a local socket file through which an AI client on this
    // computer can see and work this window. Off by default, not remembered.
    void setAiControl(bool on);
    bool aiControl() const;
    void setControlSocketPath(const QString& path) { m_controlPath = path; }  // for my own test instances
    // The window as shown, with an open flyout and the command line's match list drawn in.
    QPixmap grabWindow() const;
    // Card 60D (docs/commands/batch60_ai_reliability.md, MainWindowHeadless.cpp): `--headless`, a Sophicfire with no window
    // on screen and nobody at it, worked only through the control channel. Unsaved changes go to a recovery file on quit
    // (no save question); files are written without asking only in `files` folders.
    struct HeadlessSetup {
        QString recoveryDir;     // where the recovery file goes (made when needed)
        QStringList files;       // folders (and single files) save_as may write without asking
        bool filesGiven = false; // --files was given: reading (Import, Open ...) is kept to these folders too
        QStringList readFiles;   // --read-files: folders (and files) that may be read, never written
        qint64 parentPid = 0;    // quit (keeping a recovery file) when this process is gone: the `--mcp --headless` bridge
    };
    void setHeadless(const HeadlessSetup& setup);
    static bool headless();
    QString headlessRecoveryPath() const;   // where unsaved changes would go now
    QString headlessKeepChanges();          // writes them there if there are any: the path, or empty (nothing unsaved / failed)
    // 2026-12-25: a headless Sophicfire started again after one that was stopped for its memory or crashed: the copy that
    // one kept (headlessCheckpoint) opened, going on as the model's own file `as` (empty: untitled), with unsaved changes.
    bool headlessRecover(const QString& file, const QString& as);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void alignAiBadge();  // the AI mark's left edge under the WhereIs button's
    void closeEvent(QCloseEvent* event) override;
    // Files dragged in from Finder (MainWindowDrop.cpp): a .3dm asks Open / Insert / Import, other models import,
    // a .dnnodes opens in the node editor.
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void runAction(const QString& actionId);
    void runTypedCommand();
    bool runTypedLine(const QString& text);  // card 58F: "Box 0,0,0 40,30,0 20" as a command file's line
    void updateMatches(const QString& text);
    std::vector<std::string> matchCandidates() const;
    void showFlyout(const QString& toolbarId);
    void activateViewport(ViewportWidget* vp);
    void toggleMaximize(ViewportWidget* vp);

private:
    // Long work's progress (QuadRemesh, ShrinkWrap; MainWindowProgress.cpp): false when Cancel was pressed.
    bool showProgress(const std::string& what, double fraction);
    QProgressDialog* m_progress = nullptr;
    // 2026-12-30 (MainWindowBackground.cpp): `work` done on a thread of its own while the windows go on answering (this
    // one behind a busy window once it has taken half a second); returns when it is done. `work` reads only what it is
    // given: a copy of the document, not m_doc.
    void workInBackground(const QString& what, const std::function<void()>& work);
    std::shared_ptr<const dn::Document> documentCopy() const;  // for it (what the node editor still holds back put in first)
    bool m_workingInBackground = false;
    // Roadmap 15, item 2 (docs/commands/long_commands.md): a request of an AI client that comes while a command
    // computes is read inside the progress window's own turn of the event loop. computingNow() is then what the work
    // is at (command, what, percent, seconds), else empty; computingWords() the same as a sentence's
    // start. m_stopComputing: the client asked to stop it (send_input key=Escape), as the window's Cancel does.
    QJsonObject computingNow() const;
    bool isProgressWindow(const QObject* w) const;
    static QString computingWords(const QJsonObject& computing);
    int m_inProgressEvents = 0;
    bool m_stopComputing = false;
    QElapsedTimer m_computeTimer;
    QString m_computeWhat;
    double m_computeFraction = 0;
    void buildMenus();
    void fillMenu(QMenu* menu, const Menu& def, QMenu* appRoleHost);
    QWidget* buildToolbarArea();
    QWidget* buildToolbarRow(const Toolbar& tb);
    QWidget* buildSidebar();
    QWidget* buildViewports();
    QWidget* buildLayersPanel();
    void updateLayerStatus();
    void exportSelected();
    void exportObjects(const std::vector<dn::ObjectId>& ids, const QString& title);  // Export, ExportAll
    QWidget* buildCommandArea();
    QWidget* buildOsnapBar();
    void loadSnapSettings();
    void saveSnapSettings() const;
    void buildStatusBar();
    void installStatusFit();  // card 77S: what gives way when the window is narrow (StatusBarFit.h)
    class StatusBarFit* m_statusFit = nullptr;
    void say(const QString& line);
    // Clicking again on overlapping objects steps through them (docs/commands/pick_overlapping.md).
    dn::PickCycle m_pickCycle;
    // Option-click on overlapping objects: a list of them to pick from.
    void pickFromList(ViewportWidget* vp, const QPointF& screen, const std::vector<dn::ObjectId>& under, Qt::KeyboardModifiers mods);

    void updatePrompt();
    // The prompt's text on one line while it fits beside the typing box; wrapped onto more lines when it does not (the
    // user, 2026-11-17: Sculpt's long prompt made the window wider than the screen, its panel's edge out of reach).
    void fitPromptLabel();
    void updatePromptText();
    void updateRunningButtons();  // highlight the buttons of the running command
    // Selection by click or box in a viewport; mods: Shift adds, Cmd removes.
    void selectByClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods);
    std::vector<dn::BoxSample> boxSamples(ViewportWidget* vp, const QRectF& rect) const;
    void selectByBox(ViewportWidget* vp, const QRectF& rect, bool crossing, Qt::KeyboardModifiers mods);
    void applySelection(const std::vector<dn::ObjectId>& ids, Qt::KeyboardModifiers mods);
    // The object snap under the cursor, if a command is waiting for a point.
    // While a command asks for a point on one face (Prompt::hoverFace): the cursor's point on it.
    std::optional<ON_3dPoint> hoverHit(ViewportWidget* vp, const QPointF& screen) const;
    // The cursor's point on the command's face (Prompt::hoverFace), with Ortho applied when it is on and there is a
    // point to measure from: along the construction plane's axis (laid onto a flat face) nearest the cursor's way.
    std::optional<ON_3dPoint> facePoint(ViewportWidget* vp, const QPointF& screen) const;
    // The curve, edge or face under the cursor for a prompt asking for them (curveUnderCursor / faceUnderCursor), told to
    // the runner; `p` becomes the cursor's point on it.
    dn::SubRef underCursor(ViewportWidget* vp, const QPointF& screen, bool wantCurve, bool wantFace, ON_3dPoint& p,
                           const dn::SnapResult& snap);
    // Whether a snap point is not hidden behind the face under the cursor (its point `face.at`) in this view.
    bool snapInFront(ViewportWidget* vp, const dn::SubRef& face, const ON_3dPoint& snapped) const;
    // The curve or edge under the cursor (Prompt::curveUnderCursor), passing over the prompt's notUnderCursor objects.
    dn::SubRef curveUnder(ViewportWidget* vp, const QPointF& screen) const;
    // Whether p lies on that curve or edge (a snap point to use with it; not a centre off it).
    bool onCurveOf(const dn::SubRef& c, const ON_3dPoint& p) const;
    // The face under the cursor (Prompt::faceUnderCursor) and the cursor's point on it; none off every face.
    dn::SubRef faceUnder(ViewportWidget* vp, const QPointF& screen) const;
    // Card CALL-SUBD: the same for a prompt with Prompt::subdMeshParts: a polysurface's, a SubD's or a mesh's face, the
    // nearest the viewer (index: the brep face's, the SubD face's component id, the mesh face's); without the flag,
    // faceUnder. And an edge for such a prompt (pickEdges): a polysurface's, a SubD's (component id) or a mesh's
    // (topology edge), the nearest on screen.
    dn::SubRef promptFaceUnder(ViewportWidget* vp, const QPointF& screen) const;
    dn::SubRef promptEdgeUnder(ViewportWidget* vp, const QPointF& screen) const;
    dn::SnapResult snapAt(const ViewportWidget* vp, const QPointF& screen) const;
    // Card B-A: the persistent OnCrv / OnSrf / OnPolysrf point under the cursor (nothing when none of them is ticked).
    dn::SnapResult onObjectAt(const ViewportWidget* vp, const QPointF& screen, const dn::SnapSettings& settings) const;
    // Mesh edges and vertices picked by commands (docs/commands/mesh_edge_edits.md): the one under the cursor, and its
    // highlight added to the preview (mesh faces too, when the prompt asks for them).
    dn::SubRef meshPartUnder(ViewportWidget* vp, const QPointF& screen) const;
    void addMeshPartHover(ViewportWidget* vp, const QPointF& screen, dn::Preview& preview) const;
    // SubD parts (docs/commands/subd_select.md, MainWindowSubD.cpp): the kinds a click picks now (SubDPick bits; 0 when
    // none: no Cmd+Shift and no command asking for them), the one under the cursor, a click / box / double click on
    // them (true when taken), and the highlight of the one under the cursor.
    unsigned subdPartKinds(Qt::KeyboardModifiers mods) const;
    dn::SubDPartPick subdPartUnder(ViewportWidget* vp, const QPointF& screen, unsigned kinds) const;
    bool subdPartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods);
    bool subdPartBox(ViewportWidget* vp, const QRectF& rect, bool crossing, Qt::KeyboardModifiers mods);
    bool subdPartDoubleClick(ViewportWidget* vp, const QPointF& screen);
    void addSubDPartHover(ViewportWidget* vp, const QPointF& screen, dn::Preview& preview) const;
    dn::SubDPart m_subdClicks[2];  // the parts the last two clicks took (none: {}), for a double click's edge loop
    // Sketch objects (docs/commands/sketch_groups_paint.md, sketch_edit_tools.md; MainWindowSketch.cpp): single, double
    // and triple clicks pick their faces and edges (true when taken); a double click opens a group or component; Esc and
    // Delete with parts picked; the eraser's sweep while dragging; SketchPaint's colour column.
    bool sketchPartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods);
    bool sketchDoubleClick(ViewportWidget* vp, const QPointF& screen);
    bool sketchEscape();
    bool sketchDelete();
    bool sketchStroke(ViewportWidget* vp, const QPolygonF& path, bool done);
    void updateSketchPalette();
    int m_sketchClicks = 0;
    qint64 m_sketchClickAt = 0;
    QPointF m_sketchClickPos;
    class QFrame* m_sketchPalette = nullptr;
    // SubD modelling (docs/commands/subd_keys_modes.md, docs/commands/subd_panel_display.md; MainWindowSubD.cpp): the
    // single keys (true when one was taken), the mode shown, the gumball's handle set, the DONG SubD toolbar, the SubD
    // panel, the status bar's mode and rotation snap, and Help's table of keys.
    bool subdKeyPressed(QObject* watched, class QKeyEvent* e);
    void subdModeChanged();
    void setGumballHandles(unsigned handles);
    void setRotateSnap(double degrees, bool save = true);
    void runSubDCommand(const QString& name, const QString& args = {});
    bool runSubDPanelCommand(const QString& name);
    void addSubDPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void addSubDStatus(class QStatusBar* sb);
    void addDongSubDRow(class WrapRow* bar);
    void addSubDHelp();
    void showSubDShortcuts();
    void subdZoomSelected();
    void subdToOrigin(bool world);
    QString subdStats() const;
    void loadSubDView();
    void subdViewChanged();
    class SubDPanel* m_subdPanel = nullptr;
    class PickModeSwitch* m_pickMode = nullptr;  // card 77R: Object / Point / Edge / Face, always shown (PickModeSwitch.h)
    void addPickModeSwitch(class QStatusBar* sb);
    // What a SubD letter key does now: nothing (it is typed) unless a SubD or its parts are picked (core/PickMode.h).
    dn::SubDKeyAction subdKeyActionNow(char key, bool shift) const;
    class QToolButton* m_rotateSnapButton = nullptr;
    double m_rotateSnap = 0;           // degrees; 0 free
    unsigned m_gumballHandles = 7;     // dn::GumballAllHandles
    bool m_subdBoxMode = false;        // B: a drag is always a box
    // Ortho (status bar), turned the other way while Shift is held.
    bool orthoActive() const;
    void replayHover();  // a mouse move at the cursor's place, so previews follow a Shift press
    // p (the cursor at `screen`), constrained by Ortho if it applies.
    ON_3dPoint orthoed(ViewportWidget* vp, const QPointF& screen, const ON_3dPoint& p) const;
    // The cursor on the plane the prompt's dragThrough asks for (p unchanged without one, or looking along the plane).
    ON_3dPoint dragged(ViewportWidget* vp, const QPointF& screen, const ON_3dPoint& p) const;
    bool m_ortho = false;
    bool m_gumballOn = true;
    dn::GumballAlign m_gumballAlign = dn::GumballAlign::Object;
    std::optional<dn::GumballPin> m_gumballPin;  // where the last gumball drag left the gumball
    void pinGumballAfter(const ON_3dPoint& from, const ON_Xform& xf);
    class QToolButton* m_gumballButton = nullptr;
    void setGumballAlign(dn::GumballAlign a, bool save = true);  // save: remember it on this Mac
    // ---- Batch 19 (docs/commands/solid_split_transform.md, MainWindowTransformCPlane.cpp): the Gumball command's state,
    // RemapCPlane's viewports, AutoAlignCPlane (the plane follows a selected planar object, put back when it is let go
    // unless Sticky) and MPlane (a viewport's plane kept in an object's frame, following it).
    void setupTransformCPlane();
    void transformCPlaneDocChanged();  // after each document change
    void setGumballOn(bool on);
    void autoAlignStatusButton(class QToolButton* b);  // the status bar's Auto CPlane: AutoAlignCPlane's switch
    class QToolButton* m_autoAlignButton = nullptr;
    std::string mplaneAction(const std::string& op, std::uint64_t id);
    struct MPlaneLink {
        std::uint64_t object = 0;
        ON_Plane local;  // in the object's frame
    };
    std::map<ViewportWidget*, MPlaneLink> m_mplanes;
    std::vector<std::uint64_t> m_autoAlignSelection;  // the selection last aligned to (or not)
    QPointer<ViewportWidget> m_autoAlignViewport;      // the viewport aligned, and its plane before
    ON_Plane m_autoAlignBefore = ON_Plane::UnsetPlane;
    bool m_autoAligned = false;
    // The cursor's point on the running command's constraint line (Prompt::constrainTo).
    ON_3dPoint constrained(ViewportWidget* vp, const QPointF& screen, const dn::SnapResult& snap) const;
    void applyPointSelection(const std::vector<dn::PointRef>& refs, Qt::KeyboardModifiers mods);
    void dragPoints(ViewportWidget* vp, const QPointF& start, const QPointF& screen, bool done);
    // Gumball (docs/commands/gumball.md).
    void updateGumball();
    void updateGumballSoon();
    bool m_gumballSoon = false;  // card USD-IN: one update of the gumball is waiting for the event loop
    void dragGumball(ViewportWidget* vp, dn::GumballPart part, const QPointF& start, const QPointF& screen, int phase);
    void typeGumball(ViewportWidget* vp, dn::GumballPart part);
    bool m_dragging = false;  // control points being dragged
    ON_3dPoint m_dragFrom;
    bool runDisplayCommand(const QString& id);  // Wireframe, Shaded; false if not a display command
    // ---- batch 14 card display_modes_more (docs/commands/display_modes_more.md), src/MainWindowDisplayMore.cpp
    bool runDisplayMoreCommand(const QString& id);  // Technical, Artistic, Rendered, Raytraced, Shade..., the Display panel
    void addDisplayPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    class DisplayPanel* m_displayPanel = nullptr;
    class QAction* m_displayPanelAction = nullptr;
    // ---- end display_modes_more
    ViewportWidget* activeViewport() const;
    bool runFileCommand(const QString& name);  // New, Open, Save, SaveAs; false if not a file command
    // Card N-D: Open (or -Open) typed with the file's path, as a command file or MCP's run_command gives it: no file window.
    bool runOpenTyped(const QString& name, const QString& rest);
    bool runSaveTyped(const QString& name, const QString& rest);  // card 39K-bug: Save / SaveAs /path, no window
    bool runMoreFileCommands(const QString& lowerName);  // Import, Insert, RevertToSaved, SaveSmall, ExportAll, Close, CloseAll
    // A new window beside this one (staggered), shown; for New and for Open into a new window.
    MainWindow* newWindow();
    // Empty and untouched: no objects, no file, no unsaved changes (Open then uses this window).
    bool isBlank() const;
    // The window list at the bottom of the Window menu, made fresh when the menu opens.
    void fillWindowList();
    QMenu* m_windowMenu = nullptr;
    QList<QAction*> m_windowActions;
    int m_untitledNumber = 1;  // "Untitled", "Untitled 2", ... for a window without a file
    // Cut, CopyToClipboard, Paste (docs/commands/clipboard_and_display.md); false if not one of them.
    bool runClipboardCommand(const QString& name);
    bool maybeSave();                          // asks about unsaved changes; false = stop
    void setCurrentFile(const QString& path);

    // Markup: the panel while it is open, and the viewports it covers with their places in its picture.
    void saveMarkup(const QString& dir = {});
    void closeMarkup();
    bool markupInput(const QString& text);  // "mark:..." lines of --run (for checks)
    QPointer<class MarkupPanel> m_markup;
    QVector<QPair<ViewportWidget*, QRect>> m_markupViews;

    const Registry& m_reg;
    dn::Document m_doc;
    dn::SnapSettings m_snap;
    // ---- card osnap_oneshot (docs/commands/osnap_oneshot.md): End, Mid, Between, From ... typed at a point prompt, from the
    // snap buttons, the Osnap row's right-click menu or Shift + right click in a viewport (MainWindowOneShot.cpp).
    dn::OneShotSnaps m_oneShot;
    bool oneShotLive() const;           // a command asks for a point and a one-shot is active
    dn::OneShotQuery oneShotQuery(const ViewportWidget* v, const QPointF& screen, const ON_3dPoint& plain) const;
    std::optional<dn::OneShotPoint> oneShotAt(const ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onPlane);
    bool oneShotClick(ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onPlane);
    void oneShotGive(const std::vector<ON_3dPoint>& points, const std::string& message);
    bool oneShotTyped(const QString& text);
    dn::OneShot firstPointKind(dn::OneShot k) const;  // Tan / Perp at a first point: TanFrom / PerpFrom       // a one-shot's name typed (or picked from a menu)
    bool oneShotTypedPoint(const QString& text);  // a point typed while one gathers (From's @x,y)
    bool oneShotAction(const QString& actionId, const QString& name);  // its toolbar button (right: persistent)
    bool oneShotEscape();                         // Esc drops the one-shots first, the command goes on
    void oneShotPromptChanged();
    QString oneShotSuffix() const;  // " [End]" for the prompt
    void showOneShotMenu(const QPoint& global);
    // ---- docs/commands/osnap_more.md (card osnap_more): DisableOsnap, ShowOsnap, ProjectOsnap, SmartTrack, SnapTo*.
    dn::SnapSettings snapSettings(const ViewportWidget* vp) const;  // m_snap with the switches and the view's CPlane
    dn::TrackResult trackAt(const ViewportWidget* vp, const QPointF& screen) const;  // SmartTrack's guides there
    void smartTrackHover(ViewportWidget* vp, const QPointF& screen, const ON_3dPoint& onPlane, const dn::SnapResult& snap);
    bool runSnapToggleTyped(const QString& text);  // one of the seven typed or picked (also while a command runs)
    void updateSnapStatus();                       // status bar, the Project box and the osnap row as the switches are
    dn::SmartTracker m_tracker;
    unsigned m_trackRun = 0;  // the run (CommandRunner::runCount) the remembered points belong to
    class QTimer* m_trackTimer = nullptr;  // fires when the cursor has rested on a snap point long enough
    QElapsedTimer m_trackClock;
    std::optional<dn::TrackPoint> m_trackPending;
    ViewportWidget* m_trackView = nullptr;  // the four views live as long as the window
    QPointF m_trackScreen;
    ON_3dPoint m_trackOnPlane = ON_3dPoint::UnsetPoint;
    QWidget* m_osnapBar = nullptr;
    class QCheckBox* m_projectBox = nullptr;
    class QToolButton* m_osnapButton = nullptr;
    class QToolButton* m_smartTrackButton = nullptr;
    QString m_path;          // empty for an untitled model
    bool m_loading = false;  // suppresses the modified flag while a file is read
    bool m_loadRefreshDue = false;  // the layer and block panels wait for the end of a file read
    void flushLoadRefresh();
    dn::CommandRunner m_runner{m_doc};
    QLabel* m_promptLabel = nullptr;
    class QHBoxLayout* m_promptRow = nullptr;
    QPlainTextEdit* m_history = nullptr;
    QLineEdit* m_prompt = nullptr;
    // Matching what is typed: the list above the command line, the names it offers, and the text as the user typed
    // it (the rest of the line may be a filled-in completion).
    class QCompleter* m_matcher = nullptr;
    class QStringListModel* m_matches = nullptr;
    QString m_typed;
    class LayersPanel* m_layersPanel = nullptr;
    class LayerStatesDialog* m_layerStates = nullptr;  // LayerStateManager's window (docs/commands/layer_tools.md)
    class PropertiesPanel* m_propertiesPanel = nullptr;  // docs/commands/properties_panel.md
    class QStackedWidget* m_panels = nullptr;            // Layers, Properties
    class QActionGroup* m_panelActions = nullptr;        // their buttons in the strip
    void showPanel(int index);                           // 0 Layers, 1 Properties, 2 Named Views, 3 Named CPlanes
    // docs/commands/named_views.md: the Named Views and Named CPlanes panels; a small picture of a viewport (PNG).
    class NamedViewsPanel* m_namedViewsPanel = nullptr;
    class NamedViewsPanel* m_namedCPlanesPanel = nullptr;
    std::vector<unsigned char> viewThumbnail(class ViewportWidget* vp);
    // docs/commands/blocks.md: the Blocks panel (BlockManager, stack index 4) and the bar shown while BlockEdit is open.
    class BlocksPanel* m_blocksPanel = nullptr;
    class AnnotationStylesPanel* m_stylesPanel = nullptr;  // docs/commands/annotation_styles.md: stack index 5
    QWidget* m_blockEditBar = nullptr;
    class QLabel* m_blockEditLabel = nullptr;
    QWidget* buildBlockEditBar();
    void refreshBlocks();  // panel list and the BlockEdit bar, after any change
    // docs/commands/select_more.md: the selection filter (SelectKind bits clicks and boxes may take), remembered in the
    // app's settings; the status bar's Filter button (highlighted while it is on) and its panel; a hint once when a
    // click is filtered out.
    unsigned m_selFilter = ~0u;
    class QToolButton* m_filterButton = nullptr;
    QPointer<class SelectionFilterPanel> m_filterPanel;
    bool m_filterHintShown = false;
    void installBlockAndFilterHooks();
    // docs/commands/subd_symmetry_edit.md, subd_stitch_relax.md (MainWindowSymmetry.cpp): the status bar's symmetry
    // button and SubDRelax's window.
    class QToolButton* m_symmetryButton = nullptr;
    void installSymmetryHooks();
    // docs/commands/soft_transform.md, select_lasso_brush.md (MainWindowSoftLasso.cpp): the status bar's Soft switch,
    // Ctrl+wheel for its reach, the reach drawn in the viewports; lasso and brush strokes (Option+drag, Lasso, SelBrush).
    class QToolButton* m_softButton = nullptr;
    void installSoftLassoHooks();
    // docs/commands/sketch_menu_mode.md, sketch_draw_infer.md (MainWindowSketch.cpp): the status bar's Sketch switch and
    // its single keys (true when an event was taken), the views it switched to the Sketch display, the arrow keys and
    // Shift while drawing, the mouse ray and pixel size for the drawing tools' inference, Sketch > Sketch Shortcuts.
    class QToolButton* m_sketchButton = nullptr;
    class QAction* m_sketchAction = nullptr;
    bool m_sketchMode = false;
    bool m_sketchTyping = false;  // Tab or a click took the command line: letters are typed until it is run
    dn::SketchModeViews m_sketchViews;
    void installSketchHooks();
    // Shadows (docs/commands/shadows.md): settings remembered, viewports redrawn, the settings window.
    void installShadowHooks();
    // MoveUVN's floating window and NudgeUVN's Option+arrow keys (MainWindowUVN.cpp, docs/commands/transform_uvn_more.md).
    void installUVNHooks();
    void showUVNWindow();
    void refreshUVNPreview();
    QDialog* m_uvnWindow = nullptr;
    class QDoubleSpinBox* m_uvnStep = nullptr;
    bool m_uvnClosing = false;
    // Construction history (MainWindowHistory.cpp, docs/commands/history.md): the Record History button, history's
    // messages, children following a control point drag live.
    void installHistoryHooks();
    // ---- batch 14, layouts_details card (MainWindowLayouts.cpp, docs/commands/layouts_details.md): page layouts in the
    // viewport area (a page view beside the four viewports, its details as viewports on it), the tabs under them, and
    // the Layouts panel.
    void installLayoutHooks();
    void syncLayouts();                            // after a document change: tabs, the page shown, its details
    bool runLayoutsCommand(const QString& name);   // Layouts: its panel
    void wireLayoutViewport(ViewportWidget* vp);   // a page's or detail's viewport works as the others do
    void placeDetails();                           // the details laid over the page as it is framed now
    void applyDetailView(ViewportWidget* vp, const ON_DetailView& d);
    void captureActiveDetail();                    // the detail worked in: its view kept on it
    void refreshLayoutsPanel();
    struct DetailViewport {
        ViewportWidget* vp = nullptr;
        dn::ObjectId id = 0;
        const ON_Geometry* applied = nullptr;
    };
    std::vector<DetailViewport> m_detailViews;
    class QStackedWidget* m_viewStack = nullptr;
    class QTabBar* m_pageTabs = nullptr;
    ViewportWidget* m_pageView = nullptr;
    QWidget* m_pageObjects = nullptr;  // the page's objects drawn over its details
    ViewportWidget* m_modelActive = nullptr;
    QWidget* m_layoutsPanel = nullptr;
    class QListWidget* m_layoutsList = nullptr;
    class QTimer* m_detailCapture = nullptr;
    ON_UUID m_shownPage = ON_nil_uuid;
    double m_placedPagePx = 0;  // the page's pixels per mm when the details were last laid over it
    bool m_syncingLayouts = false;
    void syncHistoryButton();
    void toggleHistoryAlways();  // Record History on for good, or off: its right click
    void showHistoryFollowing(const std::map<dn::ObjectId, std::shared_ptr<const ON_Geometry>>& moved, dn::Preview& pv);
    class QToolButton* m_historyButton = nullptr;
    dn::HistoryThrottle m_historyThrottle;
    std::vector<std::shared_ptr<const ON_Geometry>> m_historyLive;
    void showShadowDialog();
    QDialog* m_shadowDialog = nullptr;
    std::function<void()> m_shadowSync;
    void setSketchMode(bool on);
    bool sketchEvent(QObject* watched, QEvent* event);
    std::optional<bool> sketchViewAction(const QString& op, double value);
    void sketchCursor(ViewportWidget* vp, const QPointF& screen);
    // Prompt::wantsRay: the way the viewport looks and whether `p` is a snap's, for the command; and with
    // Prompt::rayEnough a point on the ray where `p` is none.
    void cursorView(ViewportWidget* vp, const QPointF& screen, bool snapped, ON_3dPoint& p, bool loose = false);
    void showSketchShortcuts();
    void refreshSoftMarks();
    void updateStrokeTool();
    void selectByStroke(class ViewportWidget* vp, const QPolygonF& path, int tool, Qt::KeyboardModifiers mods);
    void setSelectionFilter(unsigned filter);
    void showSelectionFilterPanel();
    void updateFilterButton();
    // The kinds a click or box may take now: the running step's (when it asks for objects) and the filter's.
    unsigned pickKinds() const;
    // A click or box took nothing of `id`, left out by the selection filter: says so once; in a pick mode (Point, Edge,
    // Face) each time, with what to use instead (core/PickMode.h).
    void filterHint(dn::ObjectId id = 0);
    bool controlPointsTaken() const;  // the filter lets shown control points be picked (card 77R: in Point mode too)
    bool runPanelCommand(const QString& name);           // Properties, Layer: the panel shown
    bool viewAction(const QString& op, double value);    // docs/commands/view_navigation.md
    QToolButton* m_layerStatus = nullptr;
    QLabel* m_coords = nullptr;
    class ElidedLabel* m_readout = nullptr;
    QVector<ViewportWidget*> m_viewports;
    QSplitter* m_rows = nullptr;
    ViewportWidget* m_maximized = nullptr;
    ViewportLayout m_layout;  // which viewports show: maximized, closed (OneView, CloseViewport)
    void applyLayout();       // shows and hides the viewports (and empty rows) as m_layout says
    // ViewCapture (docs/commands/iso_views_capture.md): the active viewport drawn again, saved or copied; empty or why not.
    std::string captureView(const dn::ViewCaptureRequest& r);
    QPointer<QWidget> m_flyout;

    // WhereIs (docs/commands/where_is.md): a command's places listed, the way to a button opened and the button ringed.
    void startWhereIs(const QString& name);
    void whereInput(const QString& text);
    void endWhereIs();
    void showWherePlace(int index);
    void showWhereMenu();
    void closeWhereFlyouts();
    // The flyout toolbar's buttons laid out in `host` (8 to a row), wired as in a flyout.
    QVector<CommandButton*> fillFlyout(QWidget* host, const Toolbar& tb);
    // The short place of a command for the command line's list ("Analyze ▸ Mass Properties"); empty when none.
    QString briefPlace(const QString& name);
    struct WhereState {
        bool active = false, asking = false;
        QString name;
        QVector<WherePlace> places;
        int shown = -1;  // the place shown now
    } m_where;
    QVector<QPointer<QFrame>> m_whereFrames;
    WhereRing* m_whereRing = nullptr;
    QTabBar* m_toolTabs = nullptr;
    QVector<QToolButton*> m_sideTabs;
    QHash<QString, QVector<CommandButton*>> m_rootButtons;  // the buttons of the top tabs' and the left toolbar's rows
    QHash<QString, QMenu*> m_menus;                         // menu id -> the menu made for it
    QHash<QString, QString> m_briefs;

    // The control channel (MainWindowControl.cpp).
    QJsonObject handleControl(const QJsonObject& request);
    QJsonObject handleControlRequest(const QJsonObject& request);  // card 60C: handleControl without the revision added
    // Card 39O1 (MainWindowRealInput.cpp): keys, clicks, drags, wheel and hover through the window system (`real`).
    bool realInputWanted(const QJsonObject& req, const QString& cmd) const;
    QJsonObject realInputRequest(const QJsonObject& req, const QString& cmd);
    // Card 36B (MainWindowMcpInputLog.cpp): the requests reaching a command logged (mcp_input.log in the settings folder).
    QJsonObject handleControlLogged(const QJsonObject& request);
    void mcpInputLog(const QString& line);
    void mcpInputObserved(const std::string& what);
    // The control channel's other windows (docs/commands/control_channel.md): whether a top-level widget is one of
    // DNURBS's own windows (a dialog or tool window, not a menu, tooltip or popup), and the one in front (a modal one,
    // else the active one other than this; nullptr: this window).
    static bool controlWindowKind(const QWidget* w);
    QWidget* frontWindow() const;
    class ControlServer* m_control = nullptr;
    QAction* m_aiAction = nullptr;    // Tools > Allow AI Control
    QToolButton* m_aiBarButton = nullptr;
    QToolButton* m_unitsButton = nullptr;  // the model's units in the status bar
    void updateUnitsStatus();
    void chooseUnits();  // the same, in the own-tools bar under the viewports
    QWidget* m_aiBadgeSlot = nullptr;       // room kept in the status bar's layout under the AI mark (StatusBarFit)
    QToolButton* m_whereButton = nullptr;  // WhereIs at the end of the command line; the AI mark lines up under it
    QToolButton* m_aiBadge = nullptr;  // "AI" in the status bar while it is on; a click turns it off
    bool m_aiOwns = false;             // the running command was started through the channel
    bool m_runByAi = false;            // card 77K: the running command was started by an AI client (aiOrigin() at its start)
    QString m_controlPath;
    // The MCP service (docs/commands/mcp.md, MainWindowMcp.cpp): the permission an MCP client has (0 read only,
    // 1 modeling, 2 full; chosen here, kept in the settings), the gate its requests pass, the clients connected.
    int mcpTier() const;
    void setMcpTier(int tier);
    void addMcpMenu(class QMenu* tools);
    void copyMcpSetup();
    void updateAiBadgeMcp();
    bool isFileCommand(const QString& typedLine) const;
    std::optional<QJsonObject> mcpGate(const QJsonObject& req, const QString& cmd);
    QJsonObject mcpRequest(const QJsonObject& req, const QString& cmd);  // hello, commands, markup, select
    QJsonObject mcpPartsRequest(const QJsonObject& req, const QString& cmd);  // batch 27A: parts, part, push_face
    void clearPickedParts();  // card 39B2: every picked face, edge, vertex and control point (select_parts none, Escape)
    // Card 39I (docs/commands/callout.md, MainWindowCallouts.cpp): callouts through MCP (callouts list / add / update /
    // reply / delete / select), in the viewports (hover, badge, bubble, region handles, right-click menu), the View menu.
    QJsonObject mcpCalloutsRequest(const QJsonObject& req);
    bool calloutMouse(ViewportWidget* vp, class QMouseEvent* e, int phase);
    bool calloutKey(class QKeyEvent* e);
    void setupCallouts(class QMenu* viewMenu);
    void showCalloutMenu(ViewportWidget* vp, int number, const QPoint& global);
    void editCalloutText(ViewportWidget* vp, int number);
    void updateCalloutStatus();
    void calloutCommandPrompt();  // the Callout command's text step: a field in the view where the bubble goes
    // Card 39I2 (callout.md §9): the Callouts panel, a page of the right-hand panels: made with its strip button, shown
    // (when Callout runs or a badge is clicked), kept in step with the command, the selection and the document.
    void addCalloutsPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void showCalloutsPanel();
    void syncCalloutsPanel();
    void selectCallout(int number, bool turnView);
    void turnViewToCallout(int number);
    void deleteDoneCallouts();
    class CalloutsPanel* m_calloutsPanel = nullptr;
    // Card 39X2 (MainWindowStoryboard.cpp): the modeling-strategy storyboard, kept as document text; its window; MCP's
    // storyboard (cmd storyboard) and the tests' storyboard_ui (the user's actions, control socket only).
    dn::board::Board storyboard() const;
    // Card 39X3: with `step`, the change is one undo step of that name (Ctrl+Z takes it back, in time order with the model's).
    void keepStoryboard(const dn::board::Board& b, const std::string& step = {});
    // Card 39X3 / 39X4: the model after each built frame (-1: before the first; objects, layer table, named views), to put
    // the model back before frames are built again. Kept in the document (dn::board::keepCheckpoint): part of the open undo
    // step, and saved in the 3dm file.
    void storyboardCheckpoint(int frame);
    bool storyboardRewind(dn::board::Board& b, int target);  // true when the model was put back (b says to where)
    bool storyboardMenuEdit(const QString& actionId);         // Cmd+Z in the storyboard's text field: its own undo
    void setupStoryboard(class QMenu* viewMenu);
    void showStoryboard();
    void showStoryboardLater();
    void ensureStoryboard();
    void storyboardDocChanged();
    QJsonObject mcpStoryboardRequest(const QJsonObject& req);
    QJsonObject storyboardUiRequest(const QJsonObject& req);
    // Card 72B (MainWindowLoops.cpp): nodes op=loop_storyboard, a Loop End's kept rounds as storyboard frames.
    QJsonObject loopStoryboardRequest(const QJsonObject& req);
    QJsonObject loopRoundRequest(const QJsonObject& req);  // card 77J: nodes op=loop_round
    class StrategyBoard* m_storyboard = nullptr;
    std::string m_storyboardText;
    QElapsedTimer m_storyboardWaitSeen;
    int storyboardAiConnection() const;  // 0 no MCP client, 1 only clients older than the storyboard, 2 a current one
    QString storyboardLastPath() const;   // the storyboard kept over a restart (the settings folder's storyboards/last.sfboard)
    void storyboardAutosave(const dn::board::Board& b);
    bool storyboardOpenFile(const QString& path);  // the last storyboard op=wait poll (an AI client waiting on the board)
    class QAction* m_calloutsPanelAction = nullptr;
    // Batch 32C (docs/commands/ai_native_features.md, MainWindowMcpDesign.cpp): find_objects, relations, name_object,
    // history_value; and the query select's name= / tag= use.
    QJsonObject mcpDesignRequest(const QJsonObject& req, const QString& cmd);
    QJsonObject mcpBuildingRequest(const QJsonObject& req);  // card 35C: read_building (MainWindowMcpBuilding.cpp)
    // Card 51B (MainWindowSchedule.cpp): the Schedule panel (live area schedule), a page of the right-hand panels with its
    // strip button and an item in Window > Panels; worked out again after each change; MCP's schedule (cmd schedule).
    void addSchedulePanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void addScheduleMenu();
    void showSchedulePanel();
    void scheduleDocChanged();
    QJsonObject mcpScheduleRequest(const QJsonObject& req);
    // Batch 57 (MainWindowDrawings.cpp): sheets painted as pictures and pictures read for sheets (the core's hooks);
    // MCP's drawings tool (cmd "drawings").
    void installDrawingHooks();
    QJsonObject mcpDrawingsRequest(const QJsonObject& req);
    QJsonObject scheduleUiRequest(const QJsonObject& req);  // tests and pictures (control socket only)
    // Card 52C (MainWindowStructure.cpp): StructureLayout's structures follow their form: after a second with no changes
    // (and no command running) the runs whose form changed are drawn again, joined to the latest undo step.
    void structureDocChanged();
    void structureIdle();
    QJsonObject mcpStructSystemRequest(const QJsonObject& req);  // card 52E: MCP's structure tool (cmd struct_system)
    class QTimer* m_structureIdle = nullptr;
    class SchedulePanel* m_schedulePanel = nullptr;
    // Card 51C (MainWindowDesignOptions.cpp, core/DesignOptions.h): the Design Options panel, its comparison window,
    // MCP's design_options (cmd options) and options_ui (tests and pictures, control socket only).
    void addDesignOptionsPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void addDesignOptionsMenu();
    void showDesignOptionsPanel();
    void designOptionsDocChanged();
    void optionsEdit(const std::string& step, const std::function<void(dn::Document&)>& f);  // one undo step
    QImage optionsSideBySide(const QString& group, int tileWidth, QString* why);
    dn::DiagramRequest optionsSheetRequest(const QString& group, const QString& style, int view);
    void showOptionsCompare(const QString& group, int mode, bool show = true);
    QJsonObject mcpOptionsRequest(const QJsonObject& req);
    // Card 62A (MainWindowModifiers.cpp, core/Modifiers.h): MCP's modifiers tool (cmd modifiers).
    QJsonObject mcpModifiersRequest(const QJsonObject& req);
    // Card 63A (MainWindowCloth.cpp, core/Pattern.h): MCP's cloth tool (cmd cloth), the pattern view beside the 3D view
    // (PatternView) and its overlay.
    QJsonObject mcpClothRequest(const QJsonObject& req);
    bool togglePatternView(std::optional<bool> on = std::nullopt);
    void installPatternPainter();
    void paintPatterns(const ViewportWidget* vp, QPainter& p) const;
    bool m_patternView = false;
    // Card 64A (MainWindowMusic.cpp, core/Music.h): MCP's read_music (cmd read_music) and its file gate.
    QJsonObject mcpMusicRequest(const QJsonObject& req);
    std::optional<QJsonObject> mcpMusicGate(const QJsonObject& req, int tier);
    // Card 62C (MainWindowParams.cpp, core/LiveParams.h): MCP's params tool (cmd params) and relations' kept relations
    // (cmd constraints); the node graph's sliders set through the open editor.
    QJsonObject mcpParamsRequest(const QJsonObject& req);
    QJsonObject mcpConstraintsRequest(const QJsonObject& req);
    void installLiveParamHooks();
    // Card 62D (MainWindowFields.cpp, core/Fields.h): MCP's fields tool (cmd fields), the field handles in the viewports and
    // the control channel's fields_ui (tests and pictures only).
    QJsonObject mcpFieldsRequest(const QJsonObject& req);
    // Card 62E (MainWindowCloners.cpp, core/Cloner.h): MCP's cloners tool (cmd cloners), and the modifiers tool on a cloner
    // (its effectors).
    QJsonObject mcpClonersRequest(const QJsonObject& req);
    // Card 71A (MainWindowExport.cpp, core/SceneExport.h): MCP's export tool (cmd export): Full, the user asked once.
    QJsonObject mcpExportRequest(const QJsonObject& req);
    std::optional<QJsonObject> mcpExportGate(const QJsonObject& req, int tier);
    std::vector<dn::ObjectId> mcpExportIds(const QJsonObject& req, QString* why) const;
    // Card 71B (MainWindowExport.cpp, core/LiveExport.h): the live sync folder's status line and Stop button beside the
    // command line, and the timer that writes each round; export op=live | live_status | live_off.
    void installLiveExport();
    QJsonObject mcpLiveExportRequest(const QJsonObject& req);
    QJsonObject mcpClonerEffectorsRequest(const QJsonObject& req);
    // ---- Card 71D (MainWindowActions.cpp, core/ActionLog.h): every action as a command line: the CommandHistory window's
    // "All actions" page, Save as Macro / Save as Python, the control channel's history kind=actions.
    void installActionLog();
    void actionsDocChanged();                                       // a change: looked at once it is complete
    void actionsFileOpened(const QString& path);
    void actionsWindowMade();                                       // the CommandHistory window made: its page filled
    // A window command from a button, a menu or the command line: made at the start, recorded when it goes (if no runner
    // command started).
    struct ActionsWindowLine {
        ActionsWindowLine(MainWindow* w, QString line, bool asNote = false);
        ~ActionsWindowLine();
        ActionsWindowLine(const ActionsWindowLine&) = delete;
        ActionsWindowLine& operator=(const ActionsWindowLine&) = delete;
        MainWindow* m_w;
        QString m_line;
        bool m_asNote = false;
        bool m_outer = false;
        unsigned m_runs = 0;
    };
    int m_actionsWindowDepth = 0;
    bool actionsGumball(const ON_Plane& frame, const ON_Xform& xf, bool copy, bool extrude);  // before the drag applies
    void actionsGumballDone();                                      // after it
    void actionsNodeEdit(const QString& step);                      // the node editor changed (with an undo step)
    void actionsNodeLook(bool record, const QString& step);
    bool runActionsCommand(const QString& name, const QString& rest);  // NodeSet; false: not one of these
    bool runNodeSet(const QString& node, const QString& input, const QString& value, QString* why);  // MainWindowNodes.cpp
    // Card 77J (71D): NodeSet Add <kind> <x>,<y> [Id=<id>] | Link <from> <output> <to> <input> | Unlink (the same) |
    // Remove <node>: -1 not one of these forms, else 1 done / 0 refused (`why`).
    int runNodeSetEdit(const std::vector<std::string>& words, QString* why);
    bool actionsSave(const QStringList& macroLines, bool python, QString path);  // empty path: asked for
    QJsonObject actionsHistory(const QJsonObject& req);
    std::unique_ptr<dn::ActionRecorder> m_actions;
    bool m_actionsFlushQueued = false;
    std::map<std::uint64_t, std::pair<std::string, std::map<std::string, std::string>>> m_nodeValuesSeen;
    std::vector<std::string> m_nodeLinksSeen;  // card 77J: the links last seen, as "from out to in" (NodeSet Link / Unlink lines)
    QJsonObject fieldsUiRequest(const QJsonObject& req);
    void installFieldHandles();
    void fieldHandlesDocChanged();
    class FieldHandleController* m_fieldHandles = nullptr;
    // Card 71C (MainWindowAdjustLast.cpp, core/AdjustLast.h): the panel beside the command line that adjusts the step just
    // done, MCP's adjust_last (cmd adjust_last) and the control channel's adjust_last_ui (tests and pictures only).
    void installAdjustLastHooks();
    QJsonObject mcpAdjustLastRequest(const QJsonObject& req);
    QJsonObject adjustLastUiRequest(const QJsonObject& req);
    std::unique_ptr<dn::AdjustLast> m_adjustLast;  // after m_runner: let go of first
    class AdjustLastPanel* m_adjustLastPanel = nullptr;
    QJsonObject optionsUiRequest(const QJsonObject& req);
    class DesignOptionsPanel* m_optionsPanel = nullptr;
    class QAction* m_optionsPanelAction = nullptr;
    QPointer<class DesignOptionsCompare> m_optionsCompare;
    class QAction* m_schedulePanelAction = nullptr;
    // Card DCUT-3 (MainWindowDrawCutPanel.cpp, CommandOptionsPanel.h): the DrawCut panel in the right panel column and the
    // control channel's drawcut_ui (tests and pictures only).
    void addDrawCutPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void showDrawCutPanel();
    void refreshDrawCutPanel();
    void updateDrawCutPanel();
    void drawCutPanelDocChanged();
    void drawCutPanelSet(const QString& option, const QString& value);
    void drawCutPanelAction(const QString& action);
    std::vector<dn::ObjectId> drawCutPanelCutters() const;
    QJsonObject drawCutUiRequest(const QJsonObject& req);
    class CommandOptionsPanel* m_drawCutPanel = nullptr;
    class QAction* m_drawCutPanelAction = nullptr;
    int m_drawCutPanelBefore = 0;
    bool m_drawCutPanelAuto = false;
    // Card DCUT-LIST (CutterList.h): the page in the panel column (the panel above, the Cutters list below, a splitter
    // between) and the list.
    class QWidget* m_drawCutPage = nullptr;
    class CutterListWidget* m_cutterList = nullptr;
    void cutterListPick(const std::vector<dn::ObjectId>& cutters);
    // Cards 35L-0 / 35L-A (MainWindowMcpReference.cpp): view_proportions (cmd proportions), reference_image (reference, overlay).
    QJsonObject mcpReferenceRequest(const QJsonObject& req, const QString& cmd);
    // Card 37D (MainWindowMcpReference.cpp): a view named by MCP that the layout hides (one view maximized or alone)
    // shows the four views again (the answer's note, else empty); fit (true: all shown objects, or a list of ids) frames
    // them in the view as ZoomExtents does; a note when a view shows nothing of the model.
    QString mcpShowViewport(ViewportWidget* vp);
    QString mcpFitView(ViewportWidget* vp, const QJsonValue& fit);
    QString mcpViewEmptyNote(ViewportWidget* vp) const;
    QJsonObject mcpArchRequest(const QJsonObject& req);  // card 35B: the architecture intents (MainWindowMcpArch.cpp)
    static dn::FindQuery findQueryOf(const QJsonObject& req);
    // Batch 31A (docs/commands/ai_native_plan_check.md, MainWindowMcpPlan.cpp): MCP's plan tool. begin keeps a copy of
    // the document; end merges the calls' undo steps into one, or puts the copy back (a preview, a failed run).
    struct McpPlan;
    struct McpPlanHolder {
        std::unique_ptr<McpPlan> p;
        McpPlanHolder();
        ~McpPlanHolder();
    };
    McpPlanHolder m_mcpPlan;
    QJsonObject mcpPlanRequest(const QJsonObject& req);
    // Batch 33A (docs/commands/ai_native_intents.md, MainWindowMcpIntent.cpp): what an intent comes to (read only).
    QJsonObject mcpIntentRequest(const QJsonObject& req);
    // Card 37F (docs/commands/batch37_plan.md, MainWindowMcpCode.cpp): run_code, JavaScript run on the model (cmd code).
    QJsonObject mcpCodeRequest(const QJsonObject& req);
    bool m_codeRunning = false;
    // Card CODEGEN (docs/commands/code_generators.md, MainWindowGenerators.cpp): code generators kept in the model.
    void installGenerators();
    QJsonObject mcpGeneratorRequest(const QJsonObject& req);  // run_code generator=NAME (save, show, run)
    std::optional<QJsonObject> generatorHistoryValue(const QJsonObject& req);  // set_history_value on a generator's object
    std::optional<QJsonObject> generatorGate(const QJsonObject& req, const QString& cmd, int tier);  // RunGenerator lines' tiers
    QJsonObject runGeneratorLine(const QString& line, bool viaMcp);  // through the window's runner; {ok, text}
    bool runGeneratorsCommand(const QString& name);  // RunGenerator alone: the Generators window
    void showGeneratorsWindow();
    QString saveEditorGenerator(const QString& text, bool& failed);  // the Script Editor's Save as Generator
    QWidget* m_generatorsWindow = nullptr;
    // Card GENSLIDER (docs/commands/code_generators.md §10): the Generator Sliders panel in the panel column (it follows the
    // selection), the hooks it and the Properties panel's generator rows share, and the command history's length when a
    // drag began (the lines a taken-back preview said are dropped again).
    void addGeneratorSlidersPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void showGeneratorSlidersPanel();
    void generatorSlidersDocChanged();
    QJsonObject genSliderUiRequest(const QJsonObject& req);  // control cmd genslider_ui: tests and pictures only
    GeneratorSliders::Hooks generatorSliderHooks();
    GeneratorSliders* m_genSlidersPanel = nullptr;
    QWidget* m_genSlidersPage = nullptr;  // its page in the panel column (a scroll area)
    QAction* m_genSlidersAction = nullptr;
    bool m_genSlidersQueued = false;
    int m_genDragHistoryBlocks = -1, m_genDragHistoryLines = -1;
    // Card 34C (docs/commands/ai_freeform.md, MainWindowMcpSubD.cpp): a SubD's (or mesh's) parts by a condition
    // (select_parts and list_* where=, group=, mirror=), and the SubD intents (cmd subd: thicken, smooth, crease,
    // subd_from_blocks, grow, bridge). kind: 0 faces, 1 edges, 2 vertices.
    QJsonObject mcpSubDRequest(const QJsonObject& req);
    std::optional<QJsonObject> mcpPartsWhere(const QJsonObject& req, QString& why, QString& said);
    std::optional<std::vector<int>> mcpWhereIndices(const dn::Object& o, int kind, const QJsonValue& where, QString& why);
    bool mcpPlanActive() const;
    void mcpPlanFinish(bool keep, const QString& note);
    // While a preview runs: a request that needs the user (file commands, scripts ...) answered "needs the user", not run.
    std::optional<QJsonObject> mcpPlanNeedsUser(const QJsonObject& req, const QString& cmd) const;
    QString markupFolder() const;
    int m_mcpClients = 0;
    bool m_renderAnswering = false;  // card SHOW-BOARD: render_window op=show opens the render window itself and answers when done
    bool m_mcpAsking = false;  // the gate's "allow this file command?" is open
    bool m_controlViaMcp = false;  // card 45H: the control request being answered came through the MCP service
    // ---- card PAUSEAI (MainWindowPausedAi.cpp, data/mcp/paused_domains.json): domains paused for AI clients
    // (core/PausedDomains.h). Whether what happens now is an AI client's: a request through MCP (run_code's included), a
    // plan of one, command lines it started playing (a command file it read among them), or a request on the control
    // channel while run_script's Python runs.
    bool aiOrigin() const;
    // The refusal when an AI client starts a paused command now (its name or registry id); empty otherwise.
    QString pausedForAi(const QString& command) const;
    // Through MCP (or an AI client's script): a node request that would add, change or compute a node of a paused kind.
    std::optional<QJsonObject> pausedNodesRefusal(const QJsonObject& req, const QString& cmd);
    // Through MCP: set_history_value / adjust_last on what a paused command made.
    std::optional<QJsonObject> pausedHistoryRefusal(const QJsonObject& req, const QString& cmd);
    void installPausedForAi();  // the runner's start guard
    // Any request of an AI client (MCP's gate; the control channel while run_script's Python runs): the cloth tool,
    // reference_image op=vehicle, lines that start a paused command, and the two above.
    std::optional<QJsonObject> pausedRequestRefusal(const QJsonObject& req, const QString& cmd);
    bool m_aiLines = false;  // the command lines playing were started by an AI client
    // Card N-A (docs/commands/node_editor_gh.md): the last question was closed unanswered after ai/askSeconds (a test
    // instance, where nobody can answer); the refusal then says the user must confirm it in DNURBS.
    int m_mcpAskTimedOut = 0;
    QString mcpRefused(const QString& usual) const;
    // Card 60D (MainWindowHeadless.cpp): what a headless Sophicfire answers for the window-only requests, the question
    // it cannot ask (nobody there), and its quit.
    std::optional<QJsonObject> headlessRefusal(const QJsonObject& req, const QString& cmd);
    bool headlessAllows(const QString& said, const QString& detail, bool reading = false);
    // The whole paths a question is about: the one in `detail` (save_as's path), and any in the command line `said`.
    static QStringList askedPaths(const QString& said, const QString& detail);
    static QString canonicalFile(const QString& path);  // as the file system has it, for a file that need not be there yet
    // 2026-12-24 (docs/commands/feedback_0_4_0.md): the question before an AI client writes a file. It offers a third
    // answer, "Yes, and new files in this folder": until Sophicfire quits (or the MCP permission is changed), a new file
    // in that folder or under it is then written without the question, and so is a file an AI client itself wrote in
    // this session; a file that was there before is still asked about. `paths`: the files (none given: askedPaths).
    bool mcpAskWrite(const QString& title, const QString& question, const QString& detail, const QString& said, QStringList paths = {});
    // Whether mcpAskWrite would write these without asking (every one a new file, or the AI's own, in an allowed folder).
    bool mcpWriteFree(const QStringList& paths) const;
    int mcpAskBox(const QString& title, const QString& question, const QString& detail, const QString& said, const QString& thirdButton);  // 0 no, 1 yes, 2 the third
    QStringList m_mcpWriteFolders;       // the folders allowed so, canonical
    QSet<QString> m_mcpWrittenFiles;     // files an AI client was allowed to write in this session, canonical
    QString m_mcpWriteNote;              // what the last write question came to, for the client's answer (write_note)
    QString headlessReadRefusedText() const;
    QString headlessRefusedText() const;
    void headlessQuit(const QString& why);
    HeadlessSetup m_headlessSetup;
    // 2026-12-25 (MainWindowHeadless.cpp): the copy of the model a headless Sophicfire keeps as it goes, for the one
    // started after it was stopped or crashed; and the requests under way, for the memory watch.
    void headlessCheckpoint();
    QString headlessCheckpointInfoPath() const;
    void headlessRequestBegan();
    void headlessRequestEnded(QJsonObject& answer);
    qint64 m_checkpointRevision = -1;  // the document's revision the copy holds
    qint64 m_checkpointTookMs = 0;     // how long the last one took to write
    QElapsedTimer m_checkpointClock;   // since the last one
    QString m_recoveredFrom;           // the copy this one was started from: removed once it has kept its own
    bool m_headlessRefused = false;  // the last question was not asked: headless
    QString m_mcpFileAsk;      // batch 31C: the last file command asked about: waiting, allowed or not (state's file_command)
    QString m_mcpClientName;
    QList<QAction*> m_mcpTierActions;
    // AI render (docs/commands/ai_render.md, MainWindowAiRender.cpp): the panel, and the picture and prompt sent to the AI.
    void startAiRender();
    void buildAiRenderPanel();
    QJsonObject renderRequest();  // MCP's get_render_request
    QString aiRenderStyleMaterials() const;  // card 65D: the buildings' styles' materials.prompt (AI Render's Materials blank)
    QString aiRenderTemplatesFolder() const;
    QString aiRenderOutputRoot() const;
    QWidget* m_aiRenderPanel = nullptr;
    int m_aiRenderBefore = 0;
    std::function<void()> m_aiRenderRefresh;
    std::shared_ptr<struct AiRenderJobData> m_aiRenderJob;

    // Cameras (docs/commands/camera_views.md, MainWindowCamera.cpp).
    std::optional<bool> cameraAction(const QString& op, double value);  // nothing: not a camera op
    std::optional<dn::CommandContext::CameraInfo> cameraInfo() const;
    ViewportWidget* perspectiveViewport() const;  // the active one when it is a Perspective view, else the first shown
    void connectCameraSignals(ViewportWidget* vp);
    void updateCameraGlyphs();
    void syncParallelViews(ViewportWidget* from);
    bool walkEvent(QObject* o, QEvent* e);
    double walkStep(ViewportWidget* vp) const;  // card B-A: a WalkAbout step as the Step Size buttons set it
    void restoreViewportCameras();  // after Open: each viewport's lock, and the Perspective camera, from the file
    // The control channel's camera (MainWindowControl.cpp): a viewport's camera as JSON; set from a request's "lens",
    // "angle", "eye", "target", "twopoint", "roll", "locked" (an error, or empty); whether a request sets any of them; the
    // named views with their cameras.
    QJsonObject cameraJson(ViewportWidget* vp) const;
    QJsonObject mcpLook() const;  // card 39M2a: the control channel's `look` (MainWindowMcpLook.cpp)
    QString setCameraFromRequest(ViewportWidget* vp, const QJsonObject& req);
    static bool cameraRequestSets(const QJsonObject& req);
    QJsonArray namedViewsJson() const;
    bool m_showCamera = false, m_linkedViews = false, m_syncing = false;
    class QTimer* m_turntable = nullptr;
    ViewportWidget* m_turning = nullptr;
    ViewportWidget* m_walking = nullptr;
    QObject* m_walkFilter = nullptr;
    // Card B-A (docs/commands/buttons_finish.md): Turntable, One cycle's turns left (-1: round and round); WalkAbout's
    // step, a share of the distance to the target or (m_walkLength > 0) a length.
    int m_turnLeft = -1;
    double m_walkShare = 0.01, m_walkLength = 0;

    // ---- Card tools_files (docs/commands/tools_files.md, MainWindowToolsFiles.cpp): CommandHistory, ReadCommandFile,
    // SaveACopy, Rescue3dmFile's dialog, Reset, Repeat's mark in the status bar.
    void installToolsFileHooks();
    bool runToolsFileCommand(const QString& text);  // false: not one of these
    // Card 77G: a window command typed with its words (NamedPosition Save Start, Print PDF=...) played as a line (run_command,
    // a macro, a command file): run by its typed form's handler; false when the command takes no words.
    bool runWindowCommandWithWords(const QString& text);
    QString commandFilePath(const QString& typed) const;  // card 77G: ReadCommandFile's path, relative ones resolved
    void toolsFileCommandEnded(bool finished);      // the runner's command ended: a playing command file goes on
    void updateRepeatBadge();
    void addHistoryLine(const QString& line);       // every line said, for CommandHistory
    void saveCommandHistory(QString path);          // empty: asked for
    void resetAndReopen();
    QStringList m_historyLines;
    class CommandHistoryWindow* m_historyWindow = nullptr;
    std::unique_ptr<dn::CommandFilePlayer> m_player;
    QJsonObject lastRunOutcome() const;  // batch 27C: how the last control-channel `run` ended (MainWindowControl.cpp)
    QToolButton* m_repeatBadge = nullptr;
    bool m_resetClosing = false;  // closed by Reset: its place and size are not saved over the defaults

    // ---- Card undo_edit_more (docs/commands/undo_edit_more.md, MainWindowUndoEdit.cpp): PasteChangeToCurrentLayer and
    // SaveGeometryOnly's file window, SetRedrawOff's stopped viewports, DragMode's button in the status bar.
    void installUndoEditHooks();
    bool runUndoEditWindowCommand(const QString& n);  // false: not one of these
    void undoEditCommandEnded(const std::string& name);
    // Card MEM1 (docs/commands/batch59_curved_architecture.md, MEM1 内存不释放; MainWindowUndoEdit.cpp): a moment after
    // the model changes, the caches of objects no longer in it let go (display meshes, wires, picking meshes, the
    // views' copies on the card, hidden views' too). memoryReport: the control channel's `memory`.
    void memoryDocChanged();
    void releaseGoneMemory();
    QJsonObject memoryReport(bool release);
    class QTimer* m_memoryTimer = nullptr;
    size_t m_memoryObjects = 0;  // objects in the model when the caches were last swept
    // Card UNDO1 (UNDO1 撤销内存上限): the oldest undo steps dropped for the memory cap are told once on the command line
    // and the status bar.
    void undoDropCheck();
    unsigned long m_undoDropSeen = 0;
    void updateDragModeButton();
    QToolButton* m_dragModeButton = nullptr;
    class QLabel* m_redrawOffLabel = nullptr;
    std::optional<dn::DragConstraint> m_dragConstraint;  // a point drag's plane or line (DragMode), set as it starts

    // ---- Batch 18, voxel card (docs/commands/voxel.md, MainWindowVoxel.cpp): VoxelEdit's right click removes a block (the
    // press's place kept, the click that comes back as Enter turned into a "right" drag); VoxelFromImage's colour reader.
    bool voxelEvent(QObject* watched, QEvent* event);
    bool voxelRightClick();
    void setUpVoxelPictures();
    void setUpBricksTable();  // batch 23, bricks card: BricksParts' table window (MainWindowBricks.cpp)
    void setUpProportionsDiagram();  // card 48B: Proportions' diagram window and files (MainWindowProportions.cpp)
    void setUpTraceryPlate();  // card 47F: the tracery plate window with its replay slider, and files (MainWindowTraceryPlate.cpp)
    std::string showTraceryPlate(const std::vector<std::string>& frames, const std::vector<std::string>& captions, int at, const std::string& title,
                                 const std::string& path);  // card 47F
    QJsonObject traceryPlateUi(const QJsonObject& req);     // card 47F: control tracery_plate_ui (tests)
    QPointer<ViewportWidget> m_voxelRightViewport;
    QPointF m_voxelRightAt;
    // The Voxel panel (fix 2026-11-17, the user: "a panel like Sculpt's"): shown in the right-hand panel stack while
    // VoxelEdit edits; its buttons type VoxelEdit's options.
    void updateVoxelPanel();
    void buildVoxelPanel();
    QWidget* m_voxelPanel = nullptr;
    int m_voxelPanelBefore = 0;
    std::function<void()> m_voxelRefresh;

    // ---- Batch 15, terrain card (docs/commands/terrain.md, MainWindowTerrain.cpp): TerrainSculpt and TerrainPaint's brush
    // dragged in a viewport (Input::Kind::Drag), the mouse ray for the brush's circle, [ and ] for its size.
    bool terrainEvent(QObject* watched, QEvent* event);
    // Batch 18 (docs/commands/differential_growth.md): Space with an empty command line types Prompt::spaceTyped.
    bool spaceTypedEvent(QObject* watched, QEvent* event);
    // The DiffGrowth panel in the right-hand panel stack while DiffGrowth runs (GrowthPanel.h; 修正 2026-11-17).
    void updateGrowthPanel();
    class GrowthPanel* m_growthPanel = nullptr;
    int m_growthPanelBefore = 0;
    void terrainCursor(ViewportWidget* vp, const QPointF& screen);
    void terrainDrag(ViewportWidget* vp, const QPointF& screen, int phase);
    bool m_terrainDragging = false;
    // ---- Batch 18, sculpt card (docs/commands/sculpt.md, MainWindowSculpt.cpp): Option and right-button strokes, the
    // number keys for brushes, Shift + scroll for the radius, and the Sculpt panel (its own button in the panel column).
    bool sculptEvent(QObject* watched, QEvent* event);
    void sculptCursor(ViewportWidget* vp, const QPointF& screen);
    ON_Line sculptRay(ViewportWidget* vp, const QPointF& screen) const;  // a parallel view's from far behind it
    void updateSculptPanel();
    // Card SCULPT-AI-P (the user, 2026-12-24: nobody sculpts in four small views): as the sculpting begins the view worked
    // in fills the area (the active one when it shows faces, else the Perspective view). It stays so when Sculpt ends
    // (the user, the same day: put back each time, the views would keep changing; four views again are the user's to ask for).
    void updateSculptView();
    // While a stroke is dragged only the view it is in is painted at each move; the others when the button comes up.
    bool paintHeld(const ViewportWidget* v) const { return m_sculptDragging && m_sculptView && v != m_sculptView; }
    ViewportWidget* m_sculptView = nullptr;       // the view the stroke under way is in
    bool m_sculptViewDone = false;                // decided once for this run of Sculpt
    void buildSculptPanel();
    void addSculptPanel();
    int m_sculptDragging = 0;  // 1: Option + left drag, 3: a plain left drag (the right button turns the view)
    QWidget* m_sculptPanel = nullptr;
    QAction* m_sculptPanelAction = nullptr;
    int m_sculptPanelBefore = 0;
    bool m_sculptPanelAuto = false;   // it came by itself as Sculpt began: the panel before it back at the end
    bool m_sculptPanelShown = false;  // already shown for the Sculpt under way
    std::function<void(const dn::SculptSettings&)> m_sculptRefresh;
    // ---- Batch 18, balloon card, 修正 2026-11-17 (docs/commands/balloon.md, MainWindowBalloon.cpp): the Balloon panel,
    // shown while a balloon command runs, and kept (BalloonPanel, or a button of it used) until closed.
    bool runBalloonPanelCommand(const QString& name);
    void updateBalloonPanel();
    void balloonPanelDocChanged();  // the start button follows the selection
    void buildBalloonPanel();
    QWidget* m_balloonPanel = nullptr;
    int m_balloonPanelBefore = 0;
    bool m_balloonPanelPinned = false;
    std::function<void()> m_balloonRefresh;
    // BalloonLab (修正 2026-11-17): its presses, drags and single keys; Undo, Redo, Delete and SelAll go to it.
    bool balloonLabEvent(QObject* watched, QEvent* event);
    bool balloonLabAction(const QString& commandName);
    void balloonLabReturned();                                    // Convert undone: the lab again (修正 2026-12-29)
    bool panelFieldUndoKey(QObject* watched, QEvent* event);  // Undo with a panel's number field holding the keys
    void balloonLabRay(class ViewportWidget* vp, const QPointF& screen);
    bool m_labDragging = false;
    QPointF m_labPress;
    // ---- Batch 18, folded_shell card (docs/commands/folded_shell.md, 修正 2026-11-17; MainWindowFoldedShell.cpp): FoldedShell's
    // panel in the right-hand panel stack while it runs (Prompt::foldedShell).
    void updateFoldedShellPanel();
    class FoldedShellPanel* m_foldedShellPanel = nullptr;
    int m_foldedShellPanelBefore = 0;
    // ---- The Generative commands' shared panel (Prompt::panel, docs/commands/equal_distance.md; MainWindowGenerative.cpp),
    // and a double click on what one made, which opens it again (GenRecord).
    void updateGenerativePanel();
    bool generativeDoubleClick(std::uint64_t id);
    class GenerativePanel* m_generativePanel = nullptr;
    int m_generativePanelBefore = 0;
    // ---- Batch 23, sdf card (docs/commands/sdf.md, MainWindowSdf.cpp): the SDF panel while SDFEdit runs; the gumball on
    // the chosen part (its drags typed into SDFEdit as Transform=).
    void updateSdfPanel();
    void buildSdfPanel();
    QString sdfPanelReason() const;                                          // card SDFR-2
    void buildSdfPanelSections(QWidget* panel, class QVBoxLayout* box);  // card SDFR-2
    bool sdfGumball();
    bool sdfGumballDrag(const dn::GumballDrag& d, int phase);
    QWidget* m_sdfPanel = nullptr;
    int m_sdfPanelBefore = 0;
    std::function<void()> m_sdfRefresh;
    // Card SDFR-2: the panel also comes forward for an SDF object made or selected and while any SDF command runs; its
    // sections other than SDFEdit's (the selected object, SDFRegion's options) refreshed here; why it came forward last.
    std::function<void()> m_sdfSectionsRefresh;
    QString m_sdfPanelReason;
    // ---- Batch 16, fillet_drag card (docs/commands/fillet_drag.md, MainWindowFilletDrag.cpp): FilletEdge's arrow dragged,
    // Tab, Ctrl+Shift edge picks and the command's background work.
    bool filletDragEvent(QObject* watched, QEvent* event);
    bool onDragHandle(const ViewportWidget* vp, const QPointF& screen) const;
    void handleDrag(ViewportWidget* vp, const QPointF& screen, int phase);
    bool edgePartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods);
    void pollCommand();
    bool m_handleDragging = false;
    // ---- Batch 25, direct_pick_drag card (docs/commands/direct_pick_drag.md, MainWindowDirectEdit.cpp): faces and edges
    // of solids picked directly (Ctrl+Shift click, or the status bar's Edge and Face modes) and dragged with the gumball or
    // FilletEdge's arrow, no command first. Kinds: SubDPickEdges, SubDPickFaces bits.
    unsigned directPartKinds(Qt::KeyboardModifiers mods) const;
    dn::SubRef directPartUnder(ViewportWidget* vp, const QPointF& screen, unsigned kinds, bool& isEdge) const;
    // Card 77R: another object's face is nearer the viewer there than `at` on object `id` (the click is for that one).
    bool partHidden(ViewportWidget* vp, const QPointF& screen, dn::ObjectId id, const ON_3dPoint& at) const;
    bool directPartBox(ViewportWidget* vp, const QRectF& r, bool crossing, Qt::KeyboardModifiers mods);
    bool directPartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods);
    // Batch 30C (docs/commands/ai_native_schema.md): Ctrl+Shift on a mesh's face, no command running: picked on its own.
    bool meshFacePartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods);
    void addDirectHover(ViewportWidget* vp, const QPointF& screen, dn::Preview& preview) const;
    std::optional<dn::Preview::Handle> directEdgeHandle(const ViewportWidget* vp) const;
    bool directEdgeArrowEvent(QObject* watched, QEvent* event);
    bool directGumball();
    bool directGumballDrag(ViewportWidget* vp, dn::GumballPart part, const dn::GumballDrag& d, int phase);
    bool directGumballTyped(ViewportWidget* vp, dn::GumballPart part);
    void applyDirectDrag(const dn::FaceDrag& fd);
    void setDirectBoolean(dn::PushBoolean b);
    void loadDirectBoolean();
    void directBooleanMenu(const QPoint& global);  // a right click on the status bar's Face button
    bool m_directFillet = false;   // FilletEdge started from the arrow on a picked edge: made when the drag ends
    double m_directFrameMs = 0;    // the last drag frame's time (DNURBS_DIRECT_TIMING shows it)
    // Batch 25D (docs/commands/fillet_variable.md): which of Prompt::moreHandles is pressed (-1: none of them).
    int onMoreHandle(const ViewportWidget* vp, const QPointF& screen) const;
    int m_handleArrow = -1;
    // ---- Batch 17, grid_snap card (docs/commands/grid_snap.md, MainWindowGridSnap.cpp): Grid Snap (F9) and Ortho (F8)
    // with its angle step, the grid commands' hooks, the arrow keys' turn of a Perspective view, Viewport Properties.
    void setupGridSnap();                                        // keys, hooks, the switches read back
    void gridSnapStatusButton(QToolButton* b, bool ortho);       // the status bar's Grid Snap / Ortho
    dn::GridSnapState gridSnapState() const;
    void setGridSnapState(const dn::GridSnapState& s, bool allViewports);
    void setGridSnap(bool on);
    void setOrtho(bool on);
    double gridSnapStep(const ViewportWidget* vp) const;         // 0 while Grid Snap is off
    // `p` (the cursor's point, Ortho applied from `base` when set) to the grid while Grid Snap is on.
    ON_3dPoint gridSnapped(ViewportWidget* vp, const ON_3dPoint& p, const std::optional<ON_3dPoint>& base, bool square) const;
    bool gridSnapEvent(QObject* watched, QEvent* event);         // the arrow keys in a viewport
    std::optional<bool> gridViewAction(const QString& op);       // "viewportproperties..."
    void showViewportProperties(ViewportWidget* vp);
    bool m_gridSnap = false;
    double m_orthoAngle = 90, m_rotateIncrement = 15, m_pageSnap = 1;
    QToolButton* m_gridSnapButton = nullptr;
    QToolButton* m_orthoButton = nullptr;
    QPointer<class ViewportPropertiesWindow> m_viewportProps;

    // ---- Card panels_named (docs/commands/panels_named.md, MainWindowNamedPanels.cpp): the Named Selections, Named
    // Positions, Snapshots, Notes, Linetypes, Document Text and Notifications panels (after SubD in the panel bar),
    // SaveWindowLayout / WindowLayout, ShowObjectSnapsUnderCursor, notifications (a file changed outside DNURBS ...).
    void installNamedPanelHooks();
    bool runNamedPanelCommand(const QString& text);  // false: not one of these
    void refreshNamedPanels();
    void namedPanelsFileOpened(const QString& path);  // Notes shown when the file asks; the file watched
    void watchModelFile(const QString& path);
    void notifyUser(const QString& text);
    void captureSnapshotWindow(dn::Snapshot& s);
    void applySnapshotWindow(const dn::Snapshot& s);
    QList<class QSplitter*> layoutSplitters() const;
    void saveWindowLayout(QString name);   // empty: asked for
    bool applyWindowLayout(QString name);  // empty: picked from a list
    class NamedItemsPanel* m_namedPanels[3] = {};
    class NotesPanel* m_notesPanel = nullptr;
    class LinetypesPanel* m_linetypesPanel = nullptr;
    class DocumentTextPanel* m_docTextPanel = nullptr;
    class NotificationsPanel* m_notificationsPanel = nullptr;
    class QFileSystemWatcher* m_fileWatcher = nullptr;
    QDateTime m_watchedSince;  // the file's time when DNURBS last read or wrote it

    // ---- Card document_settings (docs/commands/document_settings.md, MainWindowSettings.cpp): DocumentProperties and the
    // pages MeshDocumentProperties / DocumentPropertiesPageLinetypes open, Options and AlerterSettings, OptionsExport /
    // OptionsImport, alerts (command line, popped up when chosen), autosave and the recovery after a crash.
    void installSettingsHooks();
    bool runSettingsCommand(const QString& text);  // false: not one of these
    void setUniversalCPlanes(bool on);  // card B-A: Options > Modeling Aids' construction planes, saved and said
    void showDocumentProperties(const QString& page);
    bool applyDocumentSettings(const dn::DocSettings& s);  // false: the units question was cancelled
    void documentSettingsChanged();                         // the document changed: mesh precision, autosave due
    void locationToShadows();
    void settingsImported();
    void alert(const QString& id, const QString& text);
    void autosaveTick();
    void autosaveNow();  // written on a thread of its own; the last autosave stays until the new one is whole
    void autosaveWritten(const struct AutosaveJob& job, const QString& title);
    void finishAutosave();  // the model saved or closed: its autosave removed
    QPointer<class DocumentPropertiesDialog> m_docProps;
    QPointer<class SettingsDialog> m_settingsDialog;
    class QTimer* m_autosaveTimer = nullptr;
    QString m_autosavePath;
    std::shared_ptr<struct AutosaveJob> m_autosaveJob;  // the one being written
    QDateTime m_autosaveSince;  // when the changes not yet autosaved began
    bool m_autosaveDue = false;
    int m_autosaveNumber = 0;
    // ---- Batch 17, files_print card (docs/commands/files_print.md, MainWindowFilesPrint.cpp): Duplicate, Rename, MoveTo,
    // SaveAsTemplate, New Using Template, ExportWithOrigin's file window, Print (Cmd+P) and PrintDisplay.
    void installFilesPrintHooks();
    bool runFilesPrintCommand(const QString& text);  // false: not one of these
    bool ensureSavedFirst();                         // an untitled model saved first (Rename, MoveTo); false: not saved
    void setFileKeepingChanges(const QString& path); // the file moved or renamed: the title follows, unsaved changes stay
    void exportWithOriginFinished();
    void startPrint(const QString& args, bool typed);
    std::function<bool(const ON_Viewport&, const std::string&, int, int, std::vector<std::uint8_t>&)> shadedPictureMaker();
    QString m_suggestedName;  // Duplicate's "<name> copy": what Save offers for an untitled copy
    // ---- Batch 19, views_windows card (docs/commands/views_windows.md, MainWindowViewsWindows.cpp): the background
    // bitmap's hooks, NewFloatingViewport, ExportBitmaps, Zoom1To1Calibrate, SystemInfo, Toolbar / ShowToolbar,
    // Containers, and the panels Commands, CommandHelp (Help), Macros, MacroEditor, FileExplorer, BoxEdit, MeshRepair.
    void installViewsWindowsHooks();
    bool runViewsWindowsCommand(const QString& text);  // false: not one of these
    void newFloatingViewport(const QString& projection);
    void showViewsWindowsPanel(QWidget* panel, bool toggle);
    void viewsWindowsTick();  // while one of the panels shows: it follows the running command and the selection
    void showChecklist(const QString& title, const QStringList& names, QList<bool> shown, const std::function<void(int, bool)>& set);
    class CommandsPanel* m_commandsPanel = nullptr;
    class CommandHelpPanel* m_helpPanel = nullptr;
    class MacrosPanel* m_macrosPanel = nullptr;
    class MacroEditorPanel* m_macroEditor = nullptr;
    class FileExplorerPanel* m_fileExplorer = nullptr;
    class BoxEditPanel* m_boxEditPanel = nullptr;
    class MeshRepairPanel* m_meshRepairPanel = nullptr;
    class QTimer* m_viewsWindowsTimer = nullptr;
    std::vector<dn::ObjectId> m_boxEditSelection;
    bool m_meshRepairPending = false;
    QList<QWidget*> m_floatingViews;
    // ---- Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md, MainWindowScripting.cpp):
    // ScriptEditor / EditPythonScript (a window of its own, card 39Q; Python runs outside, through the control channel), PlugIns /
    // PlugInManager / PackageManager, ExportRuiFile, Hyperlink's Open, Support, Tutorials.
public:
    void playScriptLines(const QString& text, const QString& name);  // lines of commands, as a macro
    bool scriptLinesPlaying() const;
    // Card 39M2c: an AI client (the control channel, MCP) or played lines drive the command now, as CommandContext's
    // `scripted`: a window that would wait for an answer (exec) is not opened; what it shows or asks goes on the
    // command line instead (MainWindowScripting.cpp, MainWindowViewsWindows.cpp ...).
    bool scriptDriven() const;

private:
    void installScriptingHooks();
    bool runScriptingCommand(const QString& text);  // false: not one of these
    void interfaceImported();                       // OptionsImport read an ExportRuiFile file
    void runPythonScript(const QString& path, const QString& text);
    void stopScript();
    QString runEditorJavaScript(const QString& text, bool& failed, int& line);  // card 39E: Script Editor > JavaScript (MainWindowCreative.cpp)
    void scriptFinished(const QString& how);
    QString scriptsFolder() const;
    QString pythonExecutable() const;
    QString supportReport() const;
    void showPlugIns(int page);
    void showScriptEditor(bool python, const QString& file);
    class ScriptEditorWindow* scriptEditor();  // made the first time it is wanted (card 39Q)
    class ScriptEditorWindow* m_scriptEditor = nullptr;
    class QProcess* m_scriptProcess = nullptr;
    class QTemporaryDir* m_scriptTemp = nullptr;
    bool m_scriptTurnedOnControl = false;
    bool m_scriptStopped = false;
    // ---- Batch 21, nodes card (docs/commands/nodes.md, MainWindowNodes.cpp): NodeEditor, the graph kept in the document,
    // its results drawn in the viewports, Bake, and the control channel's `nodes` request.
public:
    class NodeEditorWindow* nodeEditor(bool create);

private:
    void installNodesHooks();
    void installNodeInputsHooks();  // batch 24 card N: pictures, fonts, viewports for the model-access nodes
    bool runNodesCommand(const QString& text);  // false: not one of these
    // Card 41B (docs/commands/diagram.md): Diagram, its preview window (MainWindowDiagram.cpp).
    bool runDiagramCommand(const QString& text);  // false: not Diagram
    // Card 41C: the request for a source (0 selection ... 5 the storyboard) and view; MCP's diagram tool.
    dn::DiagramRequest diagramRequestFor(int source, int view, const QString& title, const QString& caption,
                                         std::vector<std::string>* notes = nullptr);
    bool diagramStoryboardReady() const;
    QJsonObject mcpDiagramRequest(const QJsonObject& req);
    QPointer<class DiagramWindow> m_diagramWindow;
    QString m_diagramScore, m_diagramMusicWhy;  // card 77J: Diagram Source=Music's score (empty: the only one) and why none was drawn
    // Card 51D (docs/commands/batch51_light_bim.md): live diagram views, the Diagram Views window, the DiagramViews
    // command and MCP's diagram op=view (MainWindowDiagramViews.cpp).
    bool runDiagramViewsCommand(const QString& text);  // false: not DiagramViews
    void openDiagramViews(const QString& select = {});
    void diagramViewsDocChanged();
    dn::dviews::Sources diagramViewSources();
    QJsonObject mcpDiagramViewRequest(const QJsonObject& req);
    QJsonObject diagramViewsUiRequest(const QJsonObject& req);  // tests and pictures: open, select, grab, redraws
    QPointer<class DiagramViewsWindow> m_diagramViews;
    // Card 41D (docs/commands/diagram.md, section 10): Diagram Source=Analysis, the node graph's analysis layers drawn in the
    // diagram grammar, redrawn when the graph has computed again (MainWindowDiagramAnalysis.cpp).
    bool runDiagramAnalysis(const QStringList& words);
    // The analysis sheets (view -1: each kind's own, 0 axonometric, 1 plan); also MCP's diagram source=analysis.
    dn::DiagramSheet diagramAnalysisSheet(int view, bool heatMap, QString* why, dn::DiagramCheck* check = nullptr);
    QPointer<QWidget> m_analysisWindow;
    // Card 41F (docs/commands/diagram.md, section 11): the Analysis command, its window, a hidden graph run on a worker
    // thread, Open in Node Editor, and MCP's diagram op=analysis (MainWindowAnalysis.cpp).
    bool runAnalysisCommand(const QString& text);  // false: not Analysis
    bool runRecipeCommand(const QString& text);    // card 45F: ExplodedAssembly (MainWindowRecipes.cpp); false: not it
    void showAnalysisWindow();
    // Card 46B: ground "" (the window's last choice, auto at first), "auto" (the largest terrain or open mesh under the
    // buildings), "none" (flat), or an object's id.
    dn::AnalysisSetup analysisSetupFor(const std::vector<dn::ObjectId>& buildings, const std::vector<dn::ObjectId>& context,
                                       std::vector<dn::DiagramObject>* masses, const QString& ground = QString());
    dn::ObjectId analysisTerrainFor(const std::vector<dn::ObjectId>& buildings) const;
    std::vector<dn::ObjectId> analysisContextFor(int choice, const std::vector<dn::ObjectId>& buildings) const;
    void keepAnalysisSettings(const dn::AnalysisSetup& setup);
    dn::DiagramSheet analysisRunNow(const dn::AnalysisSetup& setup, const std::vector<dn::DiagramObject>& masses, double limitSeconds, QString* why,
                                    dn::DiagramCheck* check = nullptr, double* seconds = nullptr,
                                    std::shared_ptr<dn::AnalysisExtras>* extras = nullptr);  // 42A: the sunlight table and such
    bool openAnalysisInNodeEditor(const dn::AnalysisSetup& setup);
    QJsonObject mcpAnalysisRequest(const QJsonObject& req);
    QPointer<QWidget> m_analysisRunWindow;
    // Card 45H (MainWindowArchitecture.cpp): the ArchitectureTools command and its window of batch 45's tools.
    bool runArchitectureToolsCommand(const QString& text);  // false: not ArchitectureTools
    void showArchitectureLauncher();
    void openArchCard(const struct ArchCard& card);
    QPointer<class ArchitectureLauncher> m_archLauncher;
    // Card I3D (MainWindowImageTo3D.cpp): the ImageTo3D command and its window (image-to-3D platforms opened in the
    // browser; the generated mesh imported back as an oriented reference on the layer "Image to 3D").
    bool runImageTo3DCommand(const QString& text);  // false: not ImageTo3D
    void showImageTo3D();
    QString importImageTo3D(const QString& path, double height);  // the window's one line
    QPointer<class ImageTo3DDialog> m_imageTo3D;
    // Card THREE-RENDER (MainWindowRenderWindow.cpp): the RenderWindow command, its window (three.js in the system web
    // view, the model by its own LiveExport) and MCP's render_window tool.
    bool runRenderWindowCommand(const QString& text);  // false: not RenderWindow
    class RenderWindow* showRenderWindow();
    // Card SHOW-BOARD (MainWindowPresentationBoard.cpp): the PresentationBoard command and its window, and the presentation
    // as storyboard sheets. renderWindowUp: the render window, opened behind the board when it is not up.
    bool runPresentationBoardCommand(const QString& text);  // false: not PresentationBoard
    void showPresentationBoard();
    class RenderWindow* renderWindowUp();
    bool exportShowSheets(const QString& path, const dn::render::SheetOptions& options, const std::function<bool(int done, int total)>& progress,
                          QJsonObject* info, QString* said, QString* why);
    QPointer<class PresentationBoard> m_presentationBoard;
    // The document's scene (a built-in name or code; `from`: the built-in scene the code was made from), one undo step.
    // The document's own scene shown before is kept (core/RenderScene.h, changeScene).
    void setRenderScene(const QString& scene, const QString& from = {});
    // Card THREE-SHOW: a named view made from the render window's camera (page metres, Y up), one undo step; its name
    // (`name`, or the next free "View NN"), or empty.
    QString addNamedViewFromPage(const QJsonObject& camera, const QString& name = {});
    QString bakeRenderPhysics(const QJsonArray& moved, const QString& layer, bool hideOriginals, QString* why);  // card THREE-PHYS
    QJsonArray moveRenderObjects(const QJsonArray& ids, const QJsonArray& matrix, const QString& name, QString* why);  // card ENV
    QString addRenderSceneForms(const QJsonArray& forms, const QString& tag, QString* why);  // card SCENE-GEOM
    // Card THREE-TEX: the environment image line in the document's scene code (empty path: taken out), one undo step;
    // the 3dm's folder (empty when not saved), where relative image paths are found.
    QString setRenderEnvironment(const QString& path, double intensity, double rotation, bool background);
    QString documentFolder() const;
    QJsonObject mcpRenderWindowRequest(const QJsonObject& req);
    // dn.render: what a script asked of the render window (RunResult::render), done in order after the run; each
    // answer as a line. An MCP client's run is held to its permission as the render_window tool is.
    QStringList runScriptRenderRequests(const QJsonArray& requests);
    std::optional<QJsonObject> mcpRenderWindowGate(const QJsonObject& req, int tier);
    QPointer<class RenderWindow> m_renderWindow;
    // Card THREE-MAT2 (MainWindowMaterials.cpp): the Materials panel (a page of the right-hand panels).
    void addMaterialsPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    void addMaterialsMenu();
    void showMaterialsPanel();
    void materialsDocChanged();
    void materialsEdit(const QString& step, const std::function<void(dn::Document&)>& f);
    class MaterialsPanel* m_materialsPanel = nullptr;
    class QAction* m_materialsPanelAction = nullptr;
    std::vector<dn::ObjectId> m_materialsChosenIds;  // the selection the render window was last asked about
    QString m_materialsChosen;                      // and its answer ("Glass, Dark metal")
    QStringList* m_sayCapture = nullptr;  // while set, what say() writes is kept there too
    // Card 49F (MainWindowStyles.cpp): the user's and the document's own architectural styles, the styles requests
    // (styles, style_write, style_image, style_sheet) and the ArchStyleSheet command.
    void archStylesStartup();
    void archStylesDocChanged();
    QJsonObject mcpStylesRequest(const QJsonObject& req, const QString& cmd);
    QJsonObject styleWriteRequest(const QJsonObject& req);
    QJsonObject designMoveRequest(const QJsonObject& req);  // card 74B: apply_move (core/arch/DesignMovesApply.h)
    QJsonObject formStyleRequest(const QJsonObject& req);  // card 61A: intent op=form_style
    // Card 61D (MainWindowFormStyles.cpp): own form languages, write_style / compare_styles kind=form, reference_image
    // op=form_style, the Form language window and FormStyle typed alone or with Sheet=.
    void formStylesStartup();
    void formStylesDocChanged();
    std::shared_ptr<const ON_Geometry> formShapeOf(const QJsonObject& req, int shapeIndex, double& tol, QString& what);
    QJsonObject formWriteRequest(const QJsonObject& req);
    QJsonObject formSheetRequest(const QJsonObject& req);
    QJsonObject formImageRequest(const QJsonObject& req);
    void showFormStyleWindow(const std::vector<std::string>& ids = {}, int shape = -1);
    QPointer<class FormStyleWindow> m_formStyleWindow;
    bool runFormStyleCommand(const QString& text);  // false: not FormStyle alone or FormStyle Sheet=
    // Card 66A (MainWindowJewelry.cpp): the Jewelry window (JewelryStyleWindow.h): JewelryStyle typed alone, the jewelry
    // toolbar's button and the Jewelry menu's item open it; with options the command runs as typed.
    void showJewelryWindow(const std::vector<std::string>& ids = {});
    QPointer<class JewelryStyleWindow> m_jewelryWindow;
    bool runJewelryStyleCommand(const QString& text);  // false: not JewelryStyle alone
    // Card 67E (MainWindowVehicle.cpp): the Vehicle window (VehicleWindow.h): VehicleDesign, the Vehicle tab's button and
    // Tools > Vehicle Design... open it; reference_image op=vehicle (cmd vehicle_image) reads a side view into a package.
    void showVehicleWindow();
    QPointer<class VehicleWindow> m_vehicleWindow;
    bool runVehicleDesignCommand(const QString& text);  // false: not VehicleDesign
    QJsonObject vehicleImageRequest(const QJsonObject& req);
    // Card 71E (MainWindowAssets.cpp, core/Assets.h): the Asset Library window (AssetLibrary), assets dropped on a viewport,
    // SaveAsAsset, MCP's assets tool (cmd assets) and the control channel's assets_ui (tests and pictures).
    bool runAssetsCommand(const QString& name);
    void showAssetLibrary(bool show = true);  // false: made (or refreshed), not shown
    void saveSelectionAsAsset(const QString& typed = {});  // card 77N: typed, "Name [Category=...]": no window
    // Card 77K: Shift + right click on an object in a viewport: a small menu (Save as Asset); while a command runs it is
    // Enter, as a right click. Returns the menu's entries (for tests; `show` false: not shown).
    QStringList viewportObjectMenu(ViewportWidget* v, const QPointF& screen, bool show = true);
    bool assetDragEnter(class QDragEnterEvent* e);
    bool assetDrop(class QDropEvent* e);
    QJsonObject placeAssetAt(const QString& key, const ON_3dPoint& p, const ON_3dVector& n, dn::ObjectId host, bool ai);
    QJsonObject mcpAssetsRequest(const QJsonObject& req);
    QJsonObject assetsUiRequest(const QJsonObject& req);
    QPointer<QWidget> m_assetWindow;
    // Card 72C (MainWindowExplore.cpp, ExploreUi.h): MCP's explore tool (cmd explore) and the hook saving a solution as an asset.
    QJsonObject exploreControl(const QJsonObject& req);
    // Batch 55 (MainWindowMcpDesignLoop.cpp, core/DesignLoop.h): MCP's design_loop (cmd design_loop): a variant measured and
    // drawn while it stands in a sweep's copy, the contact sheet, the record kept in the document.
    QJsonObject designLoopControl(const QJsonObject& req);
    void installExploreHooks();
    class AssetLibraryPanel* m_assetPanel = nullptr;
    // Card 71F (MainWindowNodeTools.cpp, core/NodeTools.h): node graphs saved as tools. The tools kept in the settings
    // folder read at start and listed in their menus and on the Node Tools toolbar tab; the node editor's Save as Tool...
    // (MakeNodeTool); MCP's nodes op=save_tool; the control channel's node_tool_ui (tests and pictures only).
    void installNodeTools();
    void rebuildNodeToolUi();
    bool runNodeToolsCommand(const QString& name);
    void makeNodeToolDialog();
    class QDialog* buildNodeToolDialog(const QJsonObject& fill);
    QJsonObject saveNodeTool(const QJsonObject& req, bool ai);
    QJsonObject nodeToolInputsRequest(const QJsonObject& req);  // card TOOL-IF
    QJsonObject nodeToolUiRequest(const QJsonObject& req);
    // Card 72A (MainWindowNodeUi.cpp, core/NodeUi.h): a node graph's own window. NodeUI [path], ToolPanel <tool>, the node
    // editor's Window..., a tool with a window opened from its menu item or button; MCP's nodes op=ui and the control
    // channel's node_ui (`ai` false: also grabs the window).
    bool runNodeUiCommand(const QString& text);
    bool startNodeTool(const QString& command);  // false: the tool has no window (run it as a command)
    class NodeUiWindow* openNodeUi(const dn::nodes::Graph& graph, const QString& file, const QString& tool, bool show = true);
    QJsonObject nodeUiRequest(const QJsonObject& req, bool ai);
    QPointer<class NodeUiWindow> m_nodeUi;
    QString m_nodeUiSource;  // "editor", "file:<path>" or "tool:<command>"
    QList<QPointer<QAction>> m_nodeToolActions;
    class QToolBar* m_nodeToolBar = nullptr;
    int m_nodeToolTab = -1;
    class QStackedWidget* m_toolRows = nullptr;
    QJsonObject styleImageRequest(const QJsonObject& req);
    QJsonObject styleSheetRequest(const QJsonObject& req);
    void showStyleSheetWindow();
    // The Architectural style window (ArchStyleWindow.h): these styles ticked (empty: the last ones).
    void showArchStyleWindow(const std::vector<std::string>& styles = {});
    QPointer<class ArchStyleWindow> m_archStyleWindow;
    bool runStyleSheetCommand(const QString& text);  // false: not ArchStyleSheet
    // Card 44G (MainWindowPointPick.cpp): points picked in a view for another window (the Analysis window's viewpoints and
    // targets): each click in a viewport a point (snaps, else the face under the cursor, else the construction plane),
    // x,y,z typed one too; Enter or a right click hands them back, Esc cancels (done(points, false)).
    struct PointPick {
        bool active = false;
        QString what;
        std::vector<ON_3dPoint> points;
        std::function<void(const std::vector<ON_3dPoint>&, bool)> done;
    } m_pointPick;
    void startPointPick(const QString& what, std::function<void(const std::vector<ON_3dPoint>&, bool)> done);
    bool pointPickClick(ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onCPlane);  // false: not picking
    bool pointPickTyped(const QString& text);                                                  // false: not picking
    void pointPickAdd(const ON_3dPoint& p);
    void endPointPick(bool keep);
    void nodesFileOpened();
    void nodesDocChanged();
    // Card 37A: nodes op=reference / op=pick (MainWindowNodes.cpp).
    std::optional<QJsonObject> referenceRequest(const QJsonObject& req, bool create, QString* why);
    void nodesPreviewChanged();
    QJsonObject nodesControl(const QJsonObject& req);
    class NodeEditorWindow* m_nodeEditor = nullptr;
    // Card 44D (docs/commands/nodes_handles.md, MainWindowNodeHandles.cpp): node handles in the viewports; nodes op=handles
    // and op=handledrag.
    void installNodeHandles();
    QJsonObject nodeHandlesControl(const QJsonObject& req);
    class NodeHandleController* m_nodeHandles = nullptr;
    // Card NPICK (docs/commands/node_point_pick.md, MainWindowNodePointPick.cpp): a Pick Points node's pick mode in the
    // viewports; nodes op=pickpoints (set or read its picks), and the control channel's op=pickclick (a click in a viewport).
    void installNodePointPick();
    QJsonObject nodePointPickControl(const QJsonObject& req);
    class NodePointPickController* m_nodePointPick = nullptr;
    // Card 47B (docs/commands/tracery.md section 13, MainWindowTraceryHandles.cpp): a tracery arc's grips in the viewports,
    // and the control channel's tracery_ui (tests: drag a grip with synthetic mouse events).
    void installTraceryHandles();
    QJsonObject traceryUiRequest(const QJsonObject& req);
    class TraceryHandleController* m_traceryHandles = nullptr;
    // The Tracery panel (docs/commands/tracery.md section 19, MainWindowTraceryPanel.cpp).
    void addTraceryPanel(class QStackedWidget* stack, class QToolBar* strip, class QActionGroup* group);
    bool runTraceryPanelCommand(const QString& name);
    void traceryPanelDocChanged();
    QJsonObject traceryPanelUi(const QJsonObject& req);
    class TraceryPanel* m_traceryPanel = nullptr;
    // ---- Batch 27D (docs/commands/mcp_ai_modeling.md, MainWindowMcpNodes.cpp): the node editor and Python scripts for
    // MCP clients: the gate for `nodes`, `nodes_kinds`, `describe_node` and `script`, compact node answers, and a script
    // run whose output the client reads back.
    std::optional<QJsonObject> mcpNodesGate(const QJsonObject& req, const QString& cmd, int tier, bool& mine);
    QJsonObject mcpNodesRequest(const QJsonObject& req, const QString& cmd);
    QJsonObject mcpNodesBuild(const QJsonObject& req, const QString& op);  // card 34E: build, template, params
    bool mcpAsk(const QString& title, const QString& question, const QString& detail, const QString& said);
    class QProcess* m_mcpScript = nullptr;
    QString m_mcpScriptOut;
    QString m_mcpScriptEnd;  // how it ended ("" while it runs)
    int m_mcpScriptRun = 0;
    // ---- Batch 23, plugins card (docs/commands/plugins.md, MainWindowPlugins.cpp): plugins people install (Python, run
    // out of process), the Plugins toolbar tab and menu, the Plugin Manager (PlugInManager).
private:
    void installPluginsHooks();
    bool runPluginsCommand(const QString& text);  // false: not one of these
    QString pluginsFolder() const;
    void reloadPlugins(bool report);
    void buildPluginsUi();
    void runPluginCommand(const QString& name);
    bool installPluginFrom(const QString& path, bool ask, QString* error);
    bool removePlugin(const QString& id, bool ask);
    void setPluginEnabled(const QString& id, bool on);
    void showPluginManager();
    class QMenu* m_pluginsMenu = nullptr;
    QWidget* m_pluginsRow = nullptr;
};

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-RENDER (docs/commands/render_window.md): the render window. A window of its own (not modal, one at a time)
// with a toolbar (scene, Follow viewport, Reload, Save Image..., Record Video..., a status line) over the system web view
// running three.js (RenderWebView.h). The model reaches the page through the window's own LiveExport (core/LiveExport.h,
// glTF, every shown object, in a temporary folder removed when the window closes); the scene is the document's
// (core/RenderScene.h), changed as an undo step by the main window (Hooks::setScene).
//
// The functions that wait (status, scene, picture, record, ...) are for MCP's render_window tool: they run a local event
// loop until the page answers.

#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QSet>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include <cstdint>

#include "core/RenderScene.h"
#include "core/RenderShow.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QTemporaryDir;
class QTimer;
class QToolButton;
class QMenu;
class RenderWebView;
class RenderShowPanel;

namespace dn {
class Document;
class LiveExport;
}

class RenderWindow : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<std::optional<dn::render::Camera>()> camera;  // the active viewport's camera (metres, Y up)
        std::function<void(const QString& scene)> setScene;         // the document's scene changed, one undo step
        std::function<void()> removeScene;                          // the document's own scene shown is taken out, one undo step
        std::function<void(const QString& line)> say;               // a line on the command history
        // Card THREE-TEX: the 3dm's folder (empty: not saved), where relative image paths are found.
        std::function<QString()> docFolder;
        // The environment image chosen in the window (empty path: none), written into the document's scene code.
        std::function<void(const QString& path, double intensity, double rotation, bool background)> setEnvironment;
        // Card THREE-SHOW: the presentation changed in the window's list (one undo step); a named view made from the
        // render window's camera (page metres, {eye, target, up, fov, parallel, height}), its name or empty.
        std::function<void(const dn::render::Show& show, const QString& undoName)> setShow;
        std::function<QString(const QJsonObject& camera)> addView;
        std::function<void()> openBoard;            // card SHOW-BOARD: the Presentation Board window
        std::function<void(int stop)> stopChosen;   // a stop chosen in the Presentation list
        // Card THREE-PHYS: the objects selected in the model (they stay fixed when the menu says so); the result kept:
        // each moved object (id, page matrix 16 numbers column-major) copied, moved, on a layer (one undo step); the
        // answer is a line for the user, `why` when nothing was kept.
        std::function<std::vector<std::uint64_t>()> selected;
        std::function<QString(const QJsonArray& moved, const QString& layer, bool hideOriginals, QString* why)> bakePhysics;
        // Card ENV: one group dragged with the Site tools' Building tool: these objects moved by the page matrix (one undo
        // step). The answer is the ids that moved; `why` says what did not.
        std::function<QJsonArray(const QJsonArray& ids, const QJsonArray& matrix, const QString& name, QString* why)> moveObjects;
        // Card SCENE-GEOM: the scene's forms the model lacks ({key, name, colour, material, p (metres, Y up), i}) added
        // to the model with the scene's tag (one undo step); the answer is a line for the user, `why` when none was.
        std::function<QString(const QJsonArray& forms, const QString& tag, QString* why)> addSceneForms;
    };
    RenderWindow(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    ~RenderWindow() override;

    // three.js and the page's own files: the source folders when run from a build (development, tests), else
    // Sophicfire.app/Contents/Resources/render/{three,render_window}.
    static QString threeRoot();
    static QString rapierRoot();  // card THREE-PHYS: third_party/rapier
    static QString tidewaterRoot();  // card ENV: third_party/tidewater (the environment's engine)
    static QString pageRoot();
    // A built-in scene's code (data/render_window/scenes/<name>.js); empty when there is none.
    static QString builtinSceneCode(const QString& name);

    bool available() const;
    bool pageReady() const { return m_ready; }
    // Waits (up to `ms`) until the page is up and has loaded the model once.
    bool waitLoaded(int ms);
    // The page's numbers: fps, objects, triangles, draw calls, the scene and its error, the log ...
    QJsonObject status(int waitMs = 3000);
    // Card THREE-MAT: the page's materials: {auto, overrides, groups: [{rule, why, objects, triangles, names, layers,
    // material, ids}], layers: [{path, objects, triangles, color}], presets, drawCalls}; empty when the page cannot say.
    QJsonObject materials(int waitMs = 5000);
    // Card THREE-MAT2: what the page chose for these objects ("glass", "concrete" ... most triangles first), answered
    // later (never waits: the Materials panel asks on every selection change); not called when the page is not up.
    void chosenFor(const std::vector<std::uint64_t>& ids, std::function<void(const QStringList& chosen)> done);
    // The scene the page runs now: its name (a built-in one) or empty, and its code.
    QString sceneName() const;
    // What the scene list calls the scene shown: "Night", "Document scene", "Document scene 2 (Coast)".
    static QString shownSceneLabel(const dn::Document& doc, bool withFrom = true);
    QString sceneCode() const;
    // Loads the document's scene again and waits for it: {"ok", "error": {"text","line","column"}}.
    QJsonObject reloadScene(int waitMs = 15000);
    bool follow() const;
    void setFollow(bool on);
    bool showView(const QString& name, QString* why);
    // One picture of the current moment at width x height (0: the window's size).
    QImage picture(int width, int height, QString* why);
    // A video: `seconds` (0: the scene's duration) at `fps`, frame by frame; false and `why` when it fails or is cancelled.
    bool record(const QString& path, double seconds, int fps, int width, int height, QString* why, QJsonObject* info);
    QSize viewSize() const;
    // Card THREE-PLAY: the interactive mode. `options`: {mode: "walk" | "scene", at: [x, y, z] page metres (an eye
    // point), yaw: degrees, view: a named view}. The answer is the page's play state ({on, mode, eye, feet, yaw,
    // onFloor, triangles, octreeMs ...}); empty and `why` when the page cannot.
    QJsonObject startPlay(const QJsonObject& options, QString* why);
    QJsonObject stopPlay(QString* why);
    QJsonObject playState(QString* why);
    // The walker moved for `seconds` with `keys` held ("forward", "back", "left", "right", "run", "jump"), `turn`
    // degrees to the left first: fixed steps, the same every time.
    QJsonObject walkFor(double seconds, const QStringList& keys, double turn, QString* why);
    bool playing() const;
    // Card THREE-SHOW: the presentation (core/RenderShow.h). startShow: from stop `from` (0-based), full screen or in the
    // window; gotoStop: that stop (the show starts in the window when it is not on); endShow: the window as it was (its
    // scene, sun, layers, size). recordShow: the whole show as a video, each stop's way there and its time;
    // showPictures: a PNG of each stop as it looks once there, with its caption, into `folder`.
    bool startShow(int from, bool fullScreen, QString* why);
    bool gotoStop(int i, QString* why);
    void endShow(bool quiet = false);
    bool showing() const { return m_showAt >= 0; }
    int showAt() const { return m_showAt; }
    QJsonObject showState(QString* why);
    bool recordShow(const QString& path, int fps, int width, int height, QString* why, QJsonObject* info);
    QStringList showPictures(const QString& folder, int width, int height, QString* why);
    // Card SHOW-BOARD: pictures of these stops of `show` as they look once there, without title and caption, each given
    // to `each` (false: stop there). The window is put back as it was: its camera, Follow viewport, scene, sun, layers,
    // the stop it stood at. Refused (`why`) while a presentation plays, a walk, physics or a recording runs.
    bool stopPictures(const dn::render::Show& show, const std::vector<int>& stops, int width, int height,
                      const std::function<bool(int stop, const QImage& picture)>& each, QString* why);
    void selectStop(int i);  // in the Presentation list, when it is open
    // The page's camera now (metres, Y up).
    QJsonObject cameraNow(QString* why);
    void refreshShowPanel();
    void setShowPanelOpen(bool on);
    static QStringList builtinScenes();
    // Card THREE-PHYS: the model as rigid bodies (data/render_window/physics.js, Rapier). `req`: {action: start | pause |
    // resume | run | reset | tool | quake | wind | state | bake | stop, ...} as render_window op=physics takes it (points
    // and directions in model units, Z up); the answer is the page's physics state, empty and `why` when it cannot.
    QJsonObject physics(const QJsonObject& req, QString* why);
    bool physicsOn() const { return m_physOn; }
    // Card SCENE-GEOM: the forms the scene's code adds that the model does not have: {count, added, names ["Tree ×10",
    // ...], objects [{name, size [x, y, z] m]}}; empty and `why` when the page cannot say. addSceneGeometry: them added
    // to the model (on layer Render Scene; the scene's own copies hidden), {made, said}. keepSceneGeometry: the bar
    // asks no more for this scene's code. sceneGeometryText: the line for AI (empty: nothing to say).
    QJsonObject sceneGeometry(QString* why);
    QJsonObject addSceneGeometry(QString* why);
    void keepSceneGeometry();
    static QString sceneGeometryText(const QJsonObject& g);

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    struct Waiter;
    void startLive();
    void tick();
    void slowTick();
    void onMessage(const QString& json);
    void pageUp();
    void sendCamera(bool force);
    void sendState(bool force);
    void loadScene();
    void pushLive();
    void updateStatus(const QJsonObject& s);
    void fillScenes();
    void saveImageDialog();
    void recordDialog();
    void showLog();
    void reloadPage();
    // Card WEBGPU: the page drawing with WebGPU (page.html?renderer=webgpu) or WebGL; a scene asks for the one it needs.
    void setPageRenderer(const QString& want);
    QString pagePath() const;
    // Runs `body` (an async JavaScript function's body) and waits up to `ms` for its JSON answer.
    bool callSync(const QString& body, QString* json, QString* why, int ms);
    QString docScene() const;
    QString docFolder() const { return m_hooks.docFolder ? m_hooks.docFolder() : QString(); }
    void environmentDialog();
    void setPlayButton(bool on);
    void buildPhysicsMenu();
    void setPhysicsButton(bool on);
    QJsonObject physicsCall(const QString& body, QString* why, int ms = 20000);
    double applyStop(int i, bool instant, bool still, bool recording, QString* why, const dn::render::Show* of = nullptr);
    void showMessage(const QString& event, const QString& cause);
    void say(const QString& line) { if (m_hooks.say) m_hooks.say(line); }
    QString playHelp(const QString& mode) const;

    dn::Document& m_doc;
    Hooks m_hooks;
    RenderWebView* m_view = nullptr;
    std::unique_ptr<dn::LiveExport> m_live;
    std::unique_ptr<QTemporaryDir> m_folder;
    dn::render::LiveVersions m_versions;
    QTimer* m_timer = nullptr;
    QComboBox* m_scene = nullptr;
    QCheckBox* m_follow = nullptr;
    QToolButton* m_reload = nullptr;
    QToolButton* m_save = nullptr;
    QToolButton* m_record = nullptr;
    QToolButton* m_environment = nullptr;
    QToolButton* m_play = nullptr;
    QToolButton* m_showButton = nullptr;
    QToolButton* m_physButton = nullptr;  // card THREE-PHYS
    QMenu* m_physMenu = nullptr;
    bool m_physOn = false;
    QJsonObject m_physStart;              // what it was started with (Start Again)
    QString m_physTool;
    QWidget* m_bar = nullptr;
    QWidget* m_geomBar = nullptr;         // card SCENE-GEOM: "Scene adds N objects not in the model"
    QLabel* m_geomText = nullptr;
    QSet<QString> m_geomKept;             // scene tags the user keeps the forms in the scene for
    int m_geomCount = 0;
    void updateGeomBar(int count, const QStringList& names);
    QString sceneTagNow() const;
    RenderShowPanel* m_showPanel = nullptr;
    int m_showAt = -1;            // the presentation's stop shown (-1: none)
    bool m_showFull = false, m_showWasMaximized = false, m_showSceneChanged = false;
    QByteArray m_showGeometry;
    bool m_showAuto = true, m_showAutoNext = true;  // goes on by itself (played), or stays (a stop looked at)
    QString m_lastShow;           // the show's text the list was last filled from
    QToolButton* m_status = nullptr;
    QProgressBar* m_progress = nullptr;
    QToolButton* m_cancel = nullptr;

    bool m_ready = false;         // the page said ready
    bool m_loadedOnce = false;    // the model loaded once
    int m_pageRound = 0;          // counts the pages: an answer from an earlier one is not this one's
    bool m_liveCall = false, m_liveAgain = false, m_statusCall = false;
    bool m_cancelRecord = false, m_recording = false;
    int m_slow = 0;
    QString m_lastCamera, m_lastState;
    QString m_sceneText;          // the document's scene as last loaded
    QString m_served;             // the code /scene/current.js gives
    int m_sceneVersion = 0;
    QJsonObject m_lastStatus;
    QJsonObject m_sceneResult;
    QString m_pageRenderer = QStringLiteral("webgl");  // card WEBGPU: webgl or webgpu
    QStringList m_log;            // the page's errors and warnings, as lines
    qint64 m_openedMs = 0;
    QString m_firstPicture;       // "first picture after N ms" once known
    QElapsedTimer m_lastWrite;    // since LiveExport last wrote a round
};

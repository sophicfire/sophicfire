// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): the render window (RenderWindow.h).
#include "RenderWindow.h"
#include <array>

#include "FloatAboveMain.h"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QActionGroup>
#include <QMenu>
#include <QRegularExpression>
#include <QPushButton>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "Language.h"
#include "RenderShowPanel.h"
#include "RenderWebView.h"
#include "core/MaterialLibrary.h"
#include "core/Document.h"
#include "core/LiveExport.h"
#include "core/NamedItems.h"
#include "core/NamedViews.h"
#include "core/RenderSceneGeom.h"
#include "core/Shadows.h"

namespace {

QString mimeOf(const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == u"js" || ext == u"mjs") return QStringLiteral("text/javascript; charset=utf-8");
    if (ext == u"html") return QStringLiteral("text/html; charset=utf-8");
    if (ext == u"json") return QStringLiteral("application/json; charset=utf-8");
    if (ext == u"glb") return QStringLiteral("model/gltf-binary");
    if (ext == u"css") return QStringLiteral("text/css; charset=utf-8");
    if (ext == u"png") return QStringLiteral("image/png");
    if (ext == u"jpg" || ext == u"jpeg") return QStringLiteral("image/jpeg");
    if (ext == u"webp") return QStringLiteral("image/webp");
    if (ext == u"wasm") return QStringLiteral("application/wasm");
    return QStringLiteral("application/octet-stream");
}

// `rest` under `root`, or empty when it would leave it.
QString inside(const QString& root, const QString& rest)
{
    if (root.isEmpty()) return {};
    const QString base = QDir::cleanPath(root);
    const QString p = QDir::cleanPath(base + u'/' + rest);
    if (!p.startsWith(base + u'/')) return {};
    return QFileInfo(p).isFile() ? p : QString();
}

QString resourceRoot(const QString& sub)
{
#ifdef DNURBS_SOURCE_DIR
    const QString src = sub == u"three"       ? QStringLiteral(DNURBS_SOURCE_DIR "/third_party/three")
                        : sub == u"rapier"    ? QStringLiteral(DNURBS_SOURCE_DIR "/third_party/rapier")
                        : sub == u"tidewater" ? QStringLiteral(DNURBS_SOURCE_DIR "/third_party/tidewater")
                                              : QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window");
    if (QFileInfo(src).isDir()) return src;
#endif
    const QString bundled = QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/render/") + sub);
    if (QFileInfo(bundled).isDir()) return bundled;
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/render/") + sub);  // beside the program (Windows, later)
}

QString js(const QString& s) { return QString::fromUtf8(QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact)).mid(1).chopped(1); }

}  // namespace

QString RenderWindow::threeRoot() { return resourceRoot(QStringLiteral("three")); }
QString RenderWindow::rapierRoot() { return resourceRoot(QStringLiteral("rapier")); }
QString RenderWindow::tidewaterRoot() { return resourceRoot(QStringLiteral("tidewater")); }
QString RenderWindow::pageRoot() { return resourceRoot(QStringLiteral("render_window")); }

QString RenderWindow::builtinSceneCode(const QString& name)
{
    const QString n = QString::fromStdString(dn::render::builtinScene(name.toStdString()));
    if (n.isEmpty()) return {};
    QFile f(pageRoot() + QStringLiteral("/scenes/") + n + QStringLiteral(".js"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll());
}

namespace {
constexpr int kRemoveSceneRole = Qt::UserRole + 1;  // the list's last line: takes the scene shown out of the document
}  // namespace

RenderWindow::RenderWindow(dn::Document& doc, Hooks hooks, QWidget* parent)
    : QWidget(parent, kFloatAboveMain), m_doc(doc), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window as the node editor does (FloatAboveMain.h; the user, 2026-12-16)
    setObjectName(QStringLiteral("renderWindow"));
    setWindowTitle(qtr("Render Window"));
    setAttribute(Qt::WA_DeleteOnClose);
    m_openedMs = QDateTime::currentMSecsSinceEpoch();

    m_view = new RenderWebView([this](const QString& path) {
        RenderWebView::Resource r;
        auto file = [&](const QString& f) {
            if (f.isEmpty()) return;
            r.found = true;
            r.file = f;
            r.mime = mimeOf(f);
        };
        if (path.startsWith(QStringLiteral("/app/three/"))) file(inside(threeRoot(), path.mid(11)));
        else if (path.startsWith(QStringLiteral("/app/rapier/"))) file(inside(rapierRoot(), path.mid(12)));  // card THREE-PHYS
        else if (path.startsWith(QStringLiteral("/app/tidewater/"))) file(inside(tidewaterRoot(), path.mid(15)));  // card ENV
        else if (path.startsWith(QStringLiteral("/app/render_window/"))) file(inside(pageRoot(), path.mid(19)));
        else if (path == u"/live/state.json") {
            r.found = true;
            r.mime = mimeOf(path);
            r.data = m_live && m_live->on() ? QByteArray::fromStdString(m_versions.stateJson(m_doc, *m_live)) : QByteArrayLiteral("{\"objects\":[]}");
        } else if (path.startsWith(QStringLiteral("/live/")) && m_live && m_live->on()) {
            file(inside(QString::fromStdString(m_live->settings().folder), path.mid(6)));
        } else if (path.startsWith(QStringLiteral("/user/"))) {
            // Card THREE-TEX: one of the user's own images, the path written base64url; only a file a material or
            // the scene code names (core/MaterialLibrary servedImage).
            QString name = path.mid(6);
            name = name.left(name.lastIndexOf(u'.') < 0 ? name.size() : name.lastIndexOf(u'.'));
            const QByteArray raw = QByteArray::fromBase64(name.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            file(QString::fromStdString(dn::matlib::servedImage(m_doc, docFolder().toStdString(), m_served.toStdString(), raw.toStdString())));
        } else if (path.startsWith(QStringLiteral("/scene/"))) {
            r.found = true;
            r.mime = mimeOf(QStringLiteral("x.js"));
            r.data = m_served.toUtf8();
        }
        return r;
    }, this);
    connect(m_view, &RenderWebView::message, this, &RenderWindow::onMessage);
    // Undo, Redo and Save pressed in the page (Windows): the main window's own commands.
    connect(m_view, &RenderWebView::shortcut, this, [this](const QKeySequence& keys) {
        if (!parentWidget()) return;
        const auto all = parentWidget()->window()->findChildren<QAction*>();
        for (QAction* a : all) {
            const bool ctrlShiftZ = keys == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z) && a->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_Y));
            if (!a->shortcuts().contains(keys) && !ctrlShiftZ) continue;
            if (a->isEnabled()) a->trigger();
            return;
        }
    });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* bar = new QWidget(this);
    m_bar = bar;
    bar->setObjectName(QStringLiteral("renderWindowBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(8, 4, 8, 4);
    h->setSpacing(8);
    h->addWidget(new QLabel(qtr("Scene"), bar));
    m_scene = new QComboBox(bar);
    m_scene->setObjectName(QStringLiteral("renderScene"));
    m_scene->setSizeAdjustPolicy(QComboBox::AdjustToContents);  // "Document scene 2 (Coast)" whole
    m_scene->setToolTip(qtr("The scene the model is shown in: a built-in one, or one of the document's own (written by AI, or changed here). All are kept in the document."));
    h->addWidget(m_scene);
    m_follow = new QCheckBox(qtr("Follow viewport"), bar);
    m_follow->setObjectName(QStringLiteral("renderFollow"));
    m_follow->setChecked(true);
    m_follow->setToolTip(qtr("The window's camera follows the active viewport. A drag in the window turns it off."));
    h->addWidget(m_follow);
    auto button = [&](const char* name, const QString& text, const QString& tip) {
        auto* b = new QToolButton(bar);
        b->setObjectName(QString::fromLatin1(name));
        b->setText(text);
        b->setToolTip(tip);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        h->addWidget(b);
        return b;
    };
    m_reload = button("renderReload", qtr("Reload"), qtr("Load the page, the model and the scene again"));
    m_save = button("renderSaveImage", qtr("Save Image..."), qtr("Render one picture at a size you choose and save it as PNG"));
    m_record = button("renderRecord", qtr("Record Video..."), qtr("Render the scene's animation frame by frame into an H.264 video (.mp4)"));
    m_environment = button("renderEnvironment", qtr("Environment..."),
                           qtr("Light the scene with one of your own environment images (.hdr, .exr, or a .jpg / .png panorama)"));
    // Card THREE-PLAY: the interactive mode: walk through the model (or the scene's own game); Esc leaves it.
    m_play = button("renderPlay", qtr("Walk"),
                    qtr("Walk through the model in the first person: W A S D or the arrows, the mouse to look, Space to jump, Shift to run; Esc leaves. "
                        "A scene's own keys and mouse (sf.onKey, a small game) work too."));
    m_play->setCheckable(true);
    // Card THREE-SHOW: the Presentation list beside the picture.
    m_showButton = button("renderShow", qtr("Presentation"),
                          qtr("Stops (named views with a scene, the sun, a caption, a time) played full screen like slides that move"));
    m_showButton->setCheckable(true);
    // Card THREE-PHYS: the model as rigid bodies; the arrow beside it gives the tools.
    m_physButton = button("renderPhysics", qtr("Physics"),
                          qtr("The model as solid bodies under gravity: take a column away, swing a wrecking ball, shake the ground. Objects that "
                              "touch are glued and come apart when strained; the ground and what is named like it stay fixed. The arrow gives the tools."));
    m_physButton->setCheckable(true);
    m_physButton->setPopupMode(QToolButton::MenuButtonPopup);
    m_progress = new QProgressBar(bar);
    m_progress->setObjectName(QStringLiteral("renderProgress"));
    m_progress->setMaximumWidth(180);
    m_progress->hide();
    h->addWidget(m_progress);
    m_cancel = button("renderCancel", qtr("Cancel"), qtr("Stop recording; the video is not kept"));
    m_cancel->hide();
    h->addStretch(1);
    m_status = new QToolButton(bar);
    m_status->setObjectName(QStringLiteral("renderStatus"));
    m_status->setAutoRaise(true);
    m_status->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_status->setToolTip(qtr("Frames per second, triangles, objects and the page's last error; click for all of the page's messages"));
    m_status->setText(qtr("Starting..."));
    h->addWidget(m_status);
    v->addWidget(bar);
    // Card SCENE-GEOM: a slim bar when the scene's code adds forms the model does not have.
    m_geomBar = new QWidget(this);
    m_geomBar->setObjectName(QStringLiteral("renderSceneGeometry"));
    m_geomBar->setAttribute(Qt::WA_StyledBackground, true);
    m_geomBar->setStyleSheet(QStringLiteral("#renderSceneGeometry { background: palette(alternate-base); }"));
    auto* gh = new QHBoxLayout(m_geomBar);
    gh->setContentsMargins(8, 2, 8, 2);
    gh->setSpacing(8);
    m_geomText = new QLabel(m_geomBar);
    m_geomText->setObjectName(QStringLiteral("renderSceneGeometryText"));
    gh->addWidget(m_geomText, 1);
    auto* geomAdd = new QToolButton(m_geomBar);
    geomAdd->setObjectName(QStringLiteral("renderSceneGeometryAdd"));
    geomAdd->setText(qtr("Add to Model"));
    geomAdd->setToolTip(qtr("Add these objects to the model as meshes on layer Render Scene (one undo step); the scene stops showing its own copies"));
    gh->addWidget(geomAdd);
    auto* geomKeep = new QToolButton(m_geomBar);
    geomKeep->setObjectName(QStringLiteral("renderSceneGeometryKeep"));
    geomKeep->setText(qtr("Keep in Scene"));
    geomKeep->setToolTip(qtr("They stay in the render window only; not asked again until the scene changes"));
    gh->addWidget(geomKeep);
    connect(geomAdd, &QToolButton::clicked, this, [this] {
        QString why;
        const QJsonObject r = addSceneGeometry(&why);
        if (r.isEmpty()) say(why);
    });
    connect(geomKeep, &QToolButton::clicked, this, [this] { keepSceneGeometry(); });
    m_geomBar->hide();
    v->addWidget(m_geomBar);
    QWidget* web = m_view->widget(this);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(web, 1);
    RenderShowPanel::Hooks sh;
    sh.setShow = [this](const dn::render::Show& s, const QString& undo) { if (m_hooks.setShow) m_hooks.setShow(s, undo); };
    sh.addView = [this]() -> QString {
        QString why;
        const QJsonObject cam = cameraNow(&why);
        if (cam.isEmpty() || !m_hooks.addView) return {};
        return m_hooks.addView(cam);
    };
    sh.play = [this](int from) {
        QString why;
        if (!startShow(from, true, &why)) say(why);
    };
    sh.preview = [this](int i) {
        QString why;
        if (!gotoStop(i, &why)) say(why);
    };
    sh.scenes = [] { return builtinScenes(); };
    sh.openBoard = [this] { if (m_hooks.openBoard) m_hooks.openBoard(); };
    sh.chosen = [this](int i) { if (m_hooks.stopChosen) m_hooks.stopChosen(i); };
    m_showPanel = new RenderShowPanel(m_doc, sh, this);
    m_showPanel->hide();
    body->addWidget(m_showPanel);
    v->addLayout(body, 1);
    resize(1280, 800);

    fillScenes();
    connect(m_scene, &QComboBox::activated, this, [this](int i) {
        if (m_scene->itemData(i, kRemoveSceneRole).toBool()) {
            if (m_hooks.removeScene) m_hooks.removeScene();
            fillScenes();
            slowTick();
            return;
        }
        const QString name = m_scene->itemData(i).toString();
        if (name.isEmpty() || name == m_sceneText) return;
        if (m_hooks.setScene) m_hooks.setScene(name);
        slowTick();
    });
    connect(m_follow, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_ready) return;
        m_view->call(QStringLiteral("return sfHost.follow(%1);").arg(on ? QStringLiteral("true") : QStringLiteral("false")), [](const QString&, const QString&) {});
        if (on) sendCamera(true);
    });
    connect(m_reload, &QToolButton::clicked, this, &RenderWindow::reloadPage);
    connect(m_save, &QToolButton::clicked, this, &RenderWindow::saveImageDialog);
    connect(m_record, &QToolButton::clicked, this, &RenderWindow::recordDialog);
    connect(m_environment, &QToolButton::clicked, this, &RenderWindow::environmentDialog);
    connect(m_play, &QToolButton::toggled, this, [this](bool on) {
        if (!m_ready) { setPlayButton(false); return; }
        QString why;
        if (on) {
            // The walk; a scene's own keys and mouse handlers (sf.onKey ...) get them too.
            startPlay(QJsonObject{{"mode", QStringLiteral("walk")}}, &why);
        } else {
            stopPlay(&why);
        }
    });
    connect(m_showButton, &QToolButton::toggled, this, [this](bool on) { setShowPanelOpen(on); });
    buildPhysicsMenu();
    connect(m_physButton, &QToolButton::toggled, this, [this](bool on) {
        QString why;
        const QJsonObject st = physics(QJsonObject{{"action", on ? QStringLiteral("start") : QStringLiteral("stop")}}, &why);
        if (st.isEmpty() && on) {
            setPhysicsButton(false);
            say(why);
        } else if (on && st.value(QStringLiteral("fast")).toBool()) {
            // card PHYS-FAST: say why it moves in pieces and what stays put
            say(qtr("Physics: a big model, so %1 objects move as %2 chunks; what stands on the lowest level is fixed.")
                    .arg(st.value(QStringLiteral("objects")).toInt())
                    .arg(st.value(QStringLiteral("bodies")).toInt()));
        }
    });
    connect(m_cancel, &QToolButton::clicked, this, [this] { m_cancelRecord = true; });
    connect(m_status, &QToolButton::clicked, this, &RenderWindow::showLog);

    if (!RenderWebView::available()) {
        for (QWidget* w : {static_cast<QWidget*>(m_scene), static_cast<QWidget*>(m_follow), static_cast<QWidget*>(m_reload),
                           static_cast<QWidget*>(m_save), static_cast<QWidget*>(m_record), static_cast<QWidget*>(m_environment),
                           static_cast<QWidget*>(m_play), static_cast<QWidget*>(m_showButton), static_cast<QWidget*>(m_physButton)})
            w->setEnabled(false);
        m_status->setText(RenderWebView::unavailableText());
        return;
    }
    m_timer = new QTimer(this);
    m_timer->setInterval(100);
    connect(m_timer, &QTimer::timeout, this, &RenderWindow::tick);
    // The model's files are written after the window shows (a big model takes a while), then the page loads.
    QTimer::singleShot(0, this, [this] {
        startLive();
        m_view->load(pagePath());
        m_timer->start();
    });
}

RenderWindow::~RenderWindow()
{
    if (m_live) m_live->stop();
    m_live.reset();
    m_folder.reset();  // the temporary folder and the model's files in it go
}

bool RenderWindow::available() const { return RenderWebView::available(); }

void RenderWindow::closeEvent(QCloseEvent* e)
{
    m_cancelRecord = true;
    if (m_timer) m_timer->stop();
    QWidget::closeEvent(e);
}

QString RenderWindow::docScene() const { return QString::fromStdString(dn::render::documentScene(m_doc)); }

namespace {
QString ownSceneLabel(const dn::render::OwnScene& s, bool withFrom = true)
{
    QString t = qtr("Document scene");
    if (s.id > 1) t += QStringLiteral(" %1").arg(s.id);
    if (withFrom && !s.from.empty()) t += QStringLiteral(" (%1)").arg(qtr(s.from.c_str()));
    return t;
}
}  // namespace

QString RenderWindow::shownSceneLabel(const dn::Document& doc, bool withFrom)
{
    for (const dn::render::OwnScene& s : dn::render::ownScenes(doc))
        if (s.shown) return ownSceneLabel(s, withFrom);
    return qtr(dn::render::builtinScene(dn::render::documentScene(doc)).c_str());
}

void RenderWindow::fillScenes()
{
    const QString builtin = QString::fromStdString(dn::render::builtinScene(docScene().toStdString()));
    m_scene->blockSignals(true);
    m_scene->clear();
    for (const std::string& n : dn::render::builtinScenes()) m_scene->addItem(qtr(n.c_str()), QString::fromStdString(n));
    // The document's own scenes, those not shown now too: a built-in one chosen does not lose them.
    int shown = m_scene->findData(builtin);
    const auto own = dn::render::ownScenes(m_doc);
    if (!own.empty()) m_scene->insertSeparator(m_scene->count());
    for (const dn::render::OwnScene& s : own) {
        if (s.shown) shown = m_scene->count();
        m_scene->addItem(ownSceneLabel(s), QString::fromStdString(s.code));
    }
    if (builtin.isEmpty()) {
        m_scene->insertSeparator(m_scene->count());
        m_scene->addItem(qtr("Remove This Scene"));
        m_scene->setItemData(m_scene->count() - 1, true, kRemoveSceneRole);
    }
    m_scene->setCurrentIndex(shown);
    m_scene->blockSignals(false);
}

void RenderWindow::startLive()
{
    m_folder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/sophicfire-render-XXXXXX"));
    m_live = std::make_unique<dn::LiveExport>();
    if (!m_folder->isValid()) {
        m_status->setText(qtr("No temporary folder for the model."));
        return;
    }
    m_status->setText(qtr("Writing the model for the page..."));
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    dn::LiveExportSettings s;
    s.folder = (m_folder->path() + QStringLiteral("/live")).toStdString();
    s.usd = false;
    s.scope = dn::LiveScope::All;
    QElapsedTimer t;
    t.start();
    std::string why;
    if (!m_live->start(m_doc, s, why)) {
        m_status->setText(qtr("The model could not be written: %1").arg(QString::fromStdString(why)));
        return;
    }
    m_versions.noteWritten(m_live->lastRound().files);
    m_log << QStringLiteral("model written for the page: %1 objects in %2 ms").arg(m_live->objects()).arg(t.elapsed());
}

void RenderWindow::reloadPage()
{
    m_ready = false;
    m_lastCamera.clear();
    m_lastState.clear();
    m_sceneText.clear();
    m_sceneResult = {};
    m_view->load(pagePath());
}

QString RenderWindow::pagePath() const
{
    if (m_pageRenderer == u"environment") return QStringLiteral("/app/render_window/env/env.html");  // card ENV
    if (m_pageRenderer != u"webgpu") return QStringLiteral("/app/render_window/page.html");
    // DNURBS_RENDER_WEBGL2=1 (tests): a WebGPU scene drawn as on a system without WebGPU.
    return qEnvironmentVariableIsSet("DNURBS_RENDER_WEBGL2") ? QStringLiteral("/app/render_window/page.html?renderer=webgpu&webgl2")
                                                             : QStringLiteral("/app/render_window/page.html?renderer=webgpu");
}

void RenderWindow::setPageRenderer(const QString& want)
{
    const QString w = want == u"webgpu" || want == u"environment" ? want : QStringLiteral("webgl");
    if (w == m_pageRenderer) return;
    m_pageRenderer = w;
    m_log << (w == u"webgpu"        ? QStringLiteral("the scene draws with WebGPU: the page is loaded again for it")
              : w == u"environment" ? QStringLiteral("the scene is an environment: its page is loaded for it")
                                    : QStringLiteral("the scene draws with WebGL: the page is loaded again for it"));
    reloadPage();
}

void RenderWindow::tick()
{
    if (m_live && m_live->on() && !m_recording && m_live->tick(m_doc)) {
        // only the files this round wrote: the page loads again just those objects
        m_versions.noteWritten(m_live->latestRound().files);
        m_lastWrite.start();
        pushLive();
    }
    if (m_ready && !m_recording) sendCamera(false);
    if (++m_slow >= 5) {
        m_slow = 0;
        slowTick();
    }
}

void RenderWindow::slowTick()
{
    // the Presentation list follows the document (an undo, a change through MCP)
    if (m_showPanel && m_showPanel->isVisible()) {
        const QString j = QString::fromStdString(dn::documentTextValue(m_doc, dn::render::kShowKey));
        if (j != m_lastShow) {
            m_lastShow = j;
            m_showPanel->refresh();
        }
        m_showPanel->refreshSunNote();
    }
    if (!m_ready) return;
    if (docScene() != m_sceneText && !m_recording) loadScene();
    sendState(false);
    if (!m_statusCall && !m_recording) {
        m_statusCall = true;
        QPointer<RenderWindow> self(this);
        m_view->call(QStringLiteral("return sfHost.status();"), [self, round = m_pageRound](const QString& json, const QString&) {
            if (!self || round != self->m_pageRound) return;
            self->m_statusCall = false;
            const QJsonObject s = QJsonDocument::fromJson(json.toUtf8()).object();
            if (!s.isEmpty()) self->updateStatus(s);
        });
    }
}

void RenderWindow::onMessage(const QString& json)
{
    const QJsonObject m = QJsonDocument::fromJson(json.toUtf8()).object();
    const QString type = m.value(QStringLiteral("type")).toString();
    if (type == u"ready") {
        m_physOn = false;
        setPhysicsButton(false);
        pageUp();
    } else if (type == u"physics") {
        m_physOn = m.value(QStringLiteral("on")).toBool();
        setPhysicsButton(m_physOn);
    } else if (type == u"physics_tool") {
        const QJsonObject r = m.value(QStringLiteral("result")).toObject();
        if (!r.value(QStringLiteral("done")).toBool() && r.contains(QStringLiteral("why")))
            say(qtr("Physics: %1").arg(r.value(QStringLiteral("why")).toString()));
    } else if (type == u"user_camera") {
        m_follow->blockSignals(true);
        m_follow->setChecked(false);
        m_follow->blockSignals(false);
    } else if (type == u"log") {
        const QJsonObject e = m.value(QStringLiteral("entry")).toObject();
        const QString src = e.value(QStringLiteral("source")).toString();
        const int line = e.value(QStringLiteral("line")).toInt();
        QString where = src.isEmpty() ? QString() : line > 0 ? QStringLiteral(" (%1, line %2)").arg(src).arg(line) : QStringLiteral(" (%1)").arg(src);
        m_log << QStringLiteral("%1: %2%3").arg(e.value(QStringLiteral("level")).toString(), e.value(QStringLiteral("text")).toString(), where);
        while (m_log.size() > 300) m_log.removeFirst();
    } else if (type == u"loaded") {
        m_loadedOnce = true;
        if (m_lastWrite.isValid() && m.value(QStringLiteral("changed")).toInt() + m.value(QStringLiteral("removed")).toInt() > 0) {
            m_log << QStringLiteral("model change shown: %1 objects loaded again, %2 removed, %3 ms after the files were written")
                         .arg(m.value(QStringLiteral("changed")).toInt())
                         .arg(m.value(QStringLiteral("removed")).toInt())
                         .arg(m_lastWrite.elapsed());
            m_lastWrite.invalidate();
        }
    } else if (type == u"first_frame" && m_firstPicture.isEmpty()) {
        m_firstPicture = QStringLiteral("first picture with the model %1 ms after the page started (%2 objects, %3 triangles); the window opened %4 ms before")
                             .arg(m.value(QStringLiteral("ms")).toInt())
                             .arg(m.value(QStringLiteral("objects")).toInt())
                             .arg(qint64(m.value(QStringLiteral("triangles")).toDouble()))
                             .arg(QDateTime::currentMSecsSinceEpoch() - m_openedMs);
        m_log << m_firstPicture;
    } else if (type == u"environment_edit") {
        // Card ENV: the environment panel's choices, written into the scene's code by the page (one undo step); the
        // scene is loaded again (time and weather change in place, the site and the plants are built again).
        const QString code = m.value(QStringLiteral("code")).toString();
        if (code.contains(QStringLiteral("'environment'")) && code.size() < 400000 && m_hooks.setScene) {
            m_hooks.setScene(code);
            slowTick();
        }
    } else if (type == u"move_objects") {
        // Card ENV: one group dragged with the Building tool; the page is told which objects moved, so it shows the
        // others where they are.
        QString why;
        QJsonArray moved;
        if (m_hooks.moveObjects)
            moved = m_hooks.moveObjects(m.value(QStringLiteral("ids")).toArray(), m.value(QStringLiteral("matrix")).toArray(),
                                        m.value(QStringLiteral("name")).toString(), &why);
        const QJsonObject answer{{"moved", moved}, {"why", why}};
        m_view->call(QStringLiteral("return sfHost.movedObjects(%1);").arg(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact))),
                     [](const QString&, const QString&) {});
    } else if (type == u"renderer") {
        setPageRenderer(m.value(QStringLiteral("want")).toString());
    } else if (type == u"scene") {
        m_sceneResult = m;
        if (!m.value(QStringLiteral("ok")).toBool()) updateGeomBar(0, {});
    } else if (type == u"scene_geom") {
        QStringList names;
        for (const auto& x : m.value(QStringLiteral("names")).toArray()) names << x.toString();
        updateGeomBar(m.value(QStringLiteral("count")).toInt(), names);
    } else if (type == u"show") {
        // Card THREE-SHOW: the page asks for the next stop (its time is up, a key, a click), the one before, or the end.
        showMessage(m.value(QStringLiteral("event")).toString(), m.value(QStringLiteral("why")).toString());
    } else if (type == u"play") {
        // Card THREE-PLAY: started or ended in the page (Esc, sf.play): the button says so; the camera stays the
        // page's own after a walk (Follow viewport off).
        const bool on = m.value(QStringLiteral("on")).toBool();
        setPlayButton(on);
        m_follow->blockSignals(true);
        m_follow->setChecked(false);
        m_follow->blockSignals(false);
        if (on) m_view->focusPage();
        m_log << (on ? QStringLiteral("interactive mode on (%1)").arg(m.value(QStringLiteral("mode")).toString())
                     : QStringLiteral("interactive mode off (%1)").arg(m.value(QStringLiteral("why")).toString()));
    }
}

void RenderWindow::setPlayButton(bool on)
{
    m_play->blockSignals(true);
    m_play->setChecked(on);
    m_play->blockSignals(false);
}

bool RenderWindow::playing() const { return m_play && m_play->isChecked(); }

QString RenderWindow::playHelp(const QString& mode) const
{
    return mode == u"scene" ? qtr("Interactive: the scene has the keyboard and the mouse. Esc leaves.")
                            : qtr("Walk: W A S D or the arrows to move, drag the mouse (or click, then move it) to look, Space to jump, Shift to run. Esc leaves.");
}

namespace {
QJsonObject parsedObject(const QString& json) { return QJsonDocument::fromJson(json.toUtf8()).object(); }
}  // namespace

QJsonObject RenderWindow::startPlay(const QJsonObject& options, QString* why)
{
    if (!m_ready) {
        if (why) *why = qtr("The render window's page is not up yet.");
        return {};
    }
    QJsonObject o = options;
    if (!o.contains(QStringLiteral("help"))) o[QStringLiteral("help")] = playHelp(o.value(QStringLiteral("mode")).toString());
    QString json;
    // Building the walker's octree can take a while on a big model.
    if (!callSync(QStringLiteral("return sfHost.play(%1);").arg(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))), &json, why, 60000))
        return {};
    const QJsonObject st = parsedObject(json);
    setPlayButton(st.value(QStringLiteral("on")).toBool());
    m_follow->blockSignals(true);
    m_follow->setChecked(false);
    m_follow->blockSignals(false);
    show();
    raise();
    m_view->focusPage();
    return st;
}

QJsonObject RenderWindow::stopPlay(QString* why)
{
    QString json;
    if (!m_ready || !callSync(QStringLiteral("return sfHost.stop();"), &json, why, 5000)) return {};
    setPlayButton(false);
    return parsedObject(json);
}

QJsonObject RenderWindow::playState(QString* why)
{
    QString json;
    if (!m_ready || !callSync(QStringLiteral("return sfHost.playState();"), &json, why, 5000)) return {};
    return parsedObject(json);
}

QJsonObject RenderWindow::walkFor(double seconds, const QStringList& keys, double turn, QString* why)
{
    QString json;
    if (!m_ready || !callSync(QStringLiteral("return sfHost.walkFor(%1, %2, %3);")
                                  .arg(seconds)
                                  .arg(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(keys)).toJson(QJsonDocument::Compact)))
                                  .arg(turn),
                              &json, why, 60000))
        return {};
    return parsedObject(json);
}

void RenderWindow::pageUp()
{
    m_ready = true;
    // what the page going away was asked may never be answered: the new page is asked afresh (a model change made
    // after it would otherwise wait for that answer for good)
    ++m_pageRound;
    m_liveCall = m_liveAgain = m_statusCall = false;
    m_lastCamera.clear();
    m_lastState.clear();
    if (!m_follow->isChecked()) {
        m_view->call(QStringLiteral("return sfHost.follow(false);"), [](const QString&, const QString&) {});
        // `first`: a page that comes up with Follow viewport off starts from the camera the page before it had, or from
        // the viewport's: the page's own first camera has nothing to do with this model's size or place.
        if (const auto c = m_hooks.camera ? m_hooks.camera() : std::nullopt) {
            QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(dn::render::cameraJson(*c))).object();
            o[QStringLiteral("first")] = true;
            m_view->call(QStringLiteral("return sfHost.camera(%1);").arg(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))),
                         [](const QString&, const QString&) {});
        }
    }
    sendState(true);
    sendCamera(true);
    pushLive();
    loadScene();
}

void RenderWindow::sendCamera(bool force)
{
    if (!m_follow->isChecked() || !m_hooks.camera) return;
    const auto c = m_hooks.camera();
    if (!c) return;
    const QString j = QString::fromStdString(dn::render::cameraJson(*c));
    if (!force && j == m_lastCamera) return;
    m_lastCamera = j;
    m_view->call(QStringLiteral("return sfHost.camera(%1);").arg(j), [](const QString&, const QString&) {});
}

void RenderWindow::sendState(bool force)
{
    const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    QJsonArray views;
    for (const dn::NamedView& nv : m_doc.namedViews()) {
        QJsonObject v = QJsonDocument::fromJson(QByteArray::fromStdString(dn::render::cameraJson(dn::render::pageCamera(nv.view, s)))).object();
        v[QStringLiteral("name")] = QString::fromStdString(nv.name);
        views.append(v);
    }
    const auto sun = dn::render::pageSun();
    // Card SCENE-GEOM: the scene's forms the model has now (the page hides its own copies of them).
    QJsonArray added;
    for (const std::string& k : dn::render::sceneFormKeys(m_doc, sceneTagNow().toStdString())) added.append(QString::fromStdString(k));
    const QJsonObject st{{"sun", QJsonArray{sun[0], sun[1], sun[2]}}, {"views", views}, {"sceneAdded", added}};
    const QString j = QString::fromUtf8(QJsonDocument(st).toJson(QJsonDocument::Compact));
    if (!force && j == m_lastState) return;
    m_lastState = j;
    m_view->call(QStringLiteral("return sfHost.state(%1);").arg(j), [](const QString&, const QString&) {});
}

void RenderWindow::loadScene()
{
    m_sceneText = docScene();
    const QString builtin = QString::fromStdString(dn::render::builtinScene(m_sceneText.toStdString()));
    m_served = builtin.isEmpty() ? m_sceneText : builtinSceneCode(builtin);
    fillScenes();
    sendState(false);   // card SCENE-GEOM: the forms this scene's code added to the model, before it runs
    const int version = ++m_sceneVersion;
    m_sceneResult = {};
    m_view->call(QStringLiteral("return await sfHost.scene(%1);").arg(version), [](const QString&, const QString&) {});
}

void RenderWindow::pushLive()
{
    if (!m_ready) return;
    if (m_liveCall) {
        m_liveAgain = true;
        return;
    }
    m_liveCall = true;
    QPointer<RenderWindow> self(this);
    m_view->call(QStringLiteral("return await sfHost.live();"), [self, round = m_pageRound](const QString&, const QString&) {
        if (!self || round != self->m_pageRound) return;
        self->m_liveCall = false;
        if (self->m_liveAgain) {
            self->m_liveAgain = false;
            self->pushLive();
        }
    });
}

void RenderWindow::updateStatus(const QJsonObject& s)
{
    m_lastStatus = s;
    QStringList parts;
    parts << shownSceneLabel(m_doc, false);  // short: the list beside it says the rest
    const QJsonObject loading = s.value(QStringLiteral("loading")).toObject();
    if (!loading.isEmpty())
        parts << qtr("loading %1 of %2 objects").arg(loading.value(QStringLiteral("done")).toInt()).arg(loading.value(QStringLiteral("total")).toInt());
    const QJsonObject building = s.value(QStringLiteral("physicsBuilding")).toObject();
    if (!building.isEmpty())
        parts << qtr("preparing physics: %1 of %2 objects").arg(building.value(QStringLiteral("done")).toInt()).arg(building.value(QStringLiteral("total")).toInt());
    if (s.value(QStringLiteral("hidden")).toBool()) parts << qtr("paused off screen");
    else parts << qtr("%1 fps").arg(s.value(QStringLiteral("fps")).toDouble(), 0, 'f', 0);
    parts << qtr("%1 triangles").arg(QLocale().toString(qint64(s.value(QStringLiteral("triangles")).toDouble())));
    parts << qtr("%1 objects").arg(s.value(QStringLiteral("objects")).toInt());
    const QJsonObject err = s.value(QStringLiteral("sceneError")).toObject();
    const QJsonObject last = s.value(QStringLiteral("lastError")).toObject();
    if (!err.isEmpty()) {
        const int line = err.value(QStringLiteral("line")).toInt();
        parts << (line > 0 ? qtr("scene error, line %1: %2").arg(line).arg(err.value(QStringLiteral("text")).toString())
                           : qtr("scene error: %1").arg(err.value(QStringLiteral("text")).toString()));
    } else if (!last.isEmpty()) {
        parts << qtr("last error: %1").arg(last.value(QStringLiteral("text")).toString().left(90));
    }
    m_status->setText(parts.join(QStringLiteral("  ·  ")));
}

void RenderWindow::showLog()
{
    QDialog d(this);
    d.setWindowTitle(qtr("Render Window: the page's messages"));
    auto* v = new QVBoxLayout(&d);
    auto* text = new QPlainTextEdit(&d);
    text->setReadOnly(true);
    text->setPlainText(m_log.isEmpty() ? qtr("No messages.") : m_log.join(u'\n'));
    v->addWidget(text);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, &d);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(box);
    d.resize(720, 420);
    d.exec();
}

QString RenderWindow::sceneName() const { return QString::fromStdString(dn::render::builtinScene(m_sceneText.toStdString())); }

QString RenderWindow::sceneCode() const { return m_served; }

bool RenderWindow::follow() const { return m_follow->isChecked(); }

void RenderWindow::setFollow(bool on) { m_follow->setChecked(on); }

QSize RenderWindow::viewSize() const
{
    const QSize s = m_view->widget(const_cast<RenderWindow*>(this))->size();
    return s * devicePixelRatioF();
}

// ---------------------------------------------------------------- waiting for the page (MCP)
bool RenderWindow::callSync(const QString& body, QString* json, QString* why, int ms)
{
    struct State {
        bool done = false;
        QString json, why;
    };
    auto st = std::make_shared<State>();
    QEventLoop loop;
    QPointer<QEventLoop> lp(&loop);
    m_view->call(body, [st, lp](const QString& j, const QString& e) {
        st->done = true;
        st->json = j;
        st->why = e;
        if (lp) lp->quit();
    });
    if (!st->done) {
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (!st->done) {
        if (why) *why = qtr("The render window's page did not answer within %1 s.").arg(ms / 1000.0, 0, 'f', 0);
        return false;
    }
    if (json) *json = st->json;
    if (why) *why = st->why;
    return st->why.isEmpty();
}

bool RenderWindow::waitLoaded(int ms)
{
    QElapsedTimer t;
    t.start();
    while (!(m_ready && m_loadedOnce) && t.elapsed() < ms && available()) QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
    return m_ready && m_loadedOnce;
}

QJsonObject RenderWindow::materials(int waitMs)
{
    QString json, why;
    if (!m_ready || !callSync(QStringLiteral("return sfHost.materials();"), &json, &why, waitMs)) return {};
    return QJsonDocument::fromJson(json.toUtf8()).object();
}

void RenderWindow::chosenFor(const std::vector<std::uint64_t>& ids, std::function<void(const QStringList& chosen)> done)
{
    if (!m_ready || !m_view) return;
    QStringList list;
    for (auto id : ids) list << QString::number(qulonglong(id));
    m_view->call(QStringLiteral("return sfHost.chosenFor([%1]);").arg(list.join(QLatin1Char(','))),
                 [done = std::move(done)](const QString& json, const QString& error) {
                     if (!error.isEmpty()) return;
                     QStringList out;
                     for (const auto& v : QJsonDocument::fromJson(json.toUtf8()).array()) out << v.toString();
                     done(out);
                 });
}

QJsonObject RenderWindow::status(int waitMs)
{
    QString json, why;
    if (m_ready && callSync(QStringLiteral("return sfHost.status();"), &json, &why, waitMs)) {
        const QJsonObject s = QJsonDocument::fromJson(json.toUtf8()).object();
        if (!s.isEmpty()) updateStatus(s);
    }
    QJsonObject s = m_lastStatus;
    s[QStringLiteral("page_ready")] = m_ready;
    s[QStringLiteral("scene_name")] = sceneName();
    s[QStringLiteral("messages")] = QJsonArray::fromStringList(m_log.mid(std::max<qsizetype>(0, m_log.size() - 40)));
    if (!m_firstPicture.isEmpty()) s[QStringLiteral("first_picture")] = m_firstPicture;
    if (m_live) s[QStringLiteral("live")] = QString::fromStdString(m_live->status());
    return s;
}

QJsonObject RenderWindow::reloadScene(int waitMs)
{
    if (!m_ready) waitLoaded(waitMs);
    if (!m_ready) return {{"ok", false}, {"error", QJsonObject{{"text", qtr("The page is not up.")}}}};
    m_sceneText = docScene();
    const QString builtin = QString::fromStdString(dn::render::builtinScene(m_sceneText.toStdString()));
    m_served = builtin.isEmpty() ? m_sceneText : builtinSceneCode(builtin);
    fillScenes();
    sendState(false);   // card SCENE-GEOM: the forms this scene's code added to the model, before it runs
    const int version = ++m_sceneVersion;
    QString json, why;
    if (!callSync(QStringLiteral("return await sfHost.scene(%1);").arg(version), &json, &why, waitMs))
        return {{"ok", false}, {"error", QJsonObject{{"text", why}}}};
    const QJsonObject r = QJsonDocument::fromJson(json.toUtf8()).object();
    if (!r.contains(QStringLiteral("reloading"))) return r;
    // Card WEBGPU: the scene needs the other renderer: the page comes up again for it and runs the scene; its outcome.
    setPageRenderer(r.value(QStringLiteral("reloading")).toString());
    QElapsedTimer t;
    t.start();
    while (!(m_ready && !m_sceneResult.isEmpty()) && t.elapsed() < waitMs && available())
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
    if (m_sceneResult.isEmpty())
        return {{"ok", false}, {"error", QJsonObject{{"text", qtr("The page did not come up again for the scene's renderer.")}}}};
    return m_sceneResult;
}

bool RenderWindow::showView(const QString& name, QString* why)
{
    QString json;
    if (!callSync(QStringLiteral("return sfHost.view(%1);").arg(js(name)), &json, why, 5000)) return false;
    if (json.trimmed() != u"true") {
        if (why) *why = qtr("There is no named view %1.").arg(name);
        return false;
    }
    m_follow->blockSignals(true);
    m_follow->setChecked(false);
    m_follow->blockSignals(false);
    m_view->call(QStringLiteral("return sfHost.follow(false);"), [](const QString&, const QString&) {});
    return true;
}

namespace {
QImage imageFromDataUrl(const QString& json)
{
    // The answer is a JSON string: "data:image/png;base64,....".
    QString s = json.trimmed();
    if (s.startsWith(u'"')) s = s.mid(1, s.size() - 2);
    const int comma = s.indexOf(u',');
    if (comma < 0) return {};
    QImage img;
    img.loadFromData(QByteArray::fromBase64(s.mid(comma + 1).toLatin1()));
    return img;
}
}  // namespace

QImage RenderWindow::picture(int width, int height, QString* why)
{
    if (!available()) {
        if (why) *why = RenderWebView::unavailableText();
        return {};
    }
    if (!m_ready && !waitLoaded(60000)) {
        if (why) *why = qtr("The render window's page is not up.");
        return {};
    }
    const QSize s = viewSize();
    const int w = width > 0 ? width : s.width(), h = height > 0 ? height : s.height();
    if (w < 16 || h < 16 || w > 8192 || h > 8192) {
        if (why) *why = qtr("A picture is 16 to 8192 pixels each way, not %1 x %2.").arg(w).arg(h);
        return {};
    }
    QString json;
    if (!callSync(QStringLiteral("return await sfHost.picture(%1, %2);").arg(w).arg(h), &json, why, 120000)) return {};
    QImage img = imageFromDataUrl(json);
    if (img.isNull() && why) *why = qtr("No picture came back from the page.");
    return img;
}

bool RenderWindow::record(const QString& path, double seconds, int fps, int width, int height, QString* why, QJsonObject* info)
{
    if (!available()) {
        if (why) *why = RenderWebView::unavailableText();
        return false;
    }
    if (!m_ready && !waitLoaded(60000)) {
        if (why) *why = qtr("The render window's page is not up.");
        return false;
    }
    if (m_recording) {
        if (why) *why = qtr("A video is being recorded already.");
        return false;
    }
    fps = std::clamp(fps > 0 ? fps : 30, 1, 120);
    width = width > 0 ? width : 1920;
    height = height > 0 ? height : 1080;
    if (width < 16 || height < 16 || width > 7680 || height > 4320) {
        if (why) *why = qtr("A video is 16 x 16 to 7680 x 4320 pixels, not %1 x %2.").arg(width).arg(height);
        return false;
    }
    QString json;
    if (seconds > 0) callSync(QStringLiteral("return sfHost.setDuration(%1);").arg(seconds), &json, nullptr, 5000);
    else if (callSync(QStringLiteral("return sfHost.duration();"), &json, nullptr, 5000)) seconds = json.toDouble();
    if (!(seconds > 0)) seconds = 10;
    const int frames = std::max(1, int(std::lround(seconds * fps)));
    RenderVideoWriter writer;
    if (!writer.open(path, width, height, fps, why)) return false;
    m_recording = true;
    m_cancelRecord = false;
    m_progress->setRange(0, frames);
    m_progress->setValue(0);
    m_progress->show();
    m_cancel->show();
    m_record->setEnabled(false);
    QElapsedTimer t;
    t.start();
    bool ok = callSync(QStringLiteral("return await sfHost.begin(%1, %2);").arg(width & ~1).arg(height & ~1), &json, why, 600000);
    for (int i = 0; ok && i < frames; ++i) {
        if (m_cancelRecord) {
            if (why) *why = qtr("Recording was cancelled.");
            ok = false;
            break;
        }
        const double tt = double(i) / fps;
        ok = callSync(QStringLiteral("return sfHost.frame(%1, %2, 'image/jpeg', 0.95);").arg(tt, 0, 'g', 12).arg(1.0 / fps, 0, 'g', 12), &json, why, 60000);
        if (!ok) break;
        const QImage img = imageFromDataUrl(json);
        if (img.isNull()) {
            if (why) *why = qtr("Frame %1 did not come back from the page.").arg(i);
            ok = false;
            break;
        }
        ok = writer.add(img, why);
        m_progress->setValue(i + 1);
    }
    callSync(QStringLiteral("return sfHost.end();"), &json, nullptr, 10000);
    if (ok) ok = writer.finish(why);
    else writer.cancel();
    m_recording = false;
    m_progress->hide();
    m_cancel->hide();
    m_record->setEnabled(true);
    if (ok && info) {
        *info = QJsonObject{{"path", path},
                            {"frames", writer.frames()},
                            {"fps", fps},
                            {"seconds", double(writer.frames()) / fps},
                            {"width", width & ~1},
                            {"height", height & ~1},
                            {"bytes", double(QFileInfo(path).size())},
                            {"render_seconds", t.elapsed() / 1000.0}};
    }
    return ok;
}

// ---------------------------------------------------------------- the window's own dialogs
void RenderWindow::saveImageDialog()
{
    const QSize s = viewSize();
    QDialog d(this);
    d.setWindowTitle(qtr("Save Image"));
    auto* f = new QFormLayout(&d);
    auto* w = new QSpinBox(&d);
    auto* h = new QSpinBox(&d);
    w->setRange(16, 8192);
    h->setRange(16, 8192);
    w->setValue(std::min(8192, s.width() * 2 / std::max(1, int(devicePixelRatioF()))));
    h->setValue(std::min(8192, s.height() * 2 / std::max(1, int(devicePixelRatioF()))));
    f->addRow(qtr("Width"), w);
    f->addRow(qtr("Height"), h);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(box);
    if (d.exec() != QDialog::Accepted) return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    QString path = QFileDialog::getSaveFileName(this, qtr("Save Image"), dir + QStringLiteral("/render.png"), qtr("PNG image (*.png)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".png");
    QString why;
    const QImage img = picture(w->value(), h->value(), &why);
    if (img.isNull() || !img.save(path, "PNG")) {
        m_status->setText(why.isEmpty() ? qtr("The picture could not be saved.") : why);
        return;
    }
    if (m_hooks.say) m_hooks.say(qtr("Render Window: saved %1 x %2 to %3").arg(img.width()).arg(img.height()).arg(path));
}

// Card THREE-TEX: one of the user's own environment images; written into the document's scene code as an
// sf.environment line (in the block of materials chosen in Sophicfire), so it is saved, undone and seen by AI.
void RenderWindow::environmentDialog()
{
    QDialog d(this);
    d.setObjectName(QStringLiteral("renderEnvironmentDialog"));
    d.setWindowTitle(qtr("Environment Image"));
    auto* f = new QFormLayout(&d);
    auto* row = new QWidget(&d);
    auto* rh = new QHBoxLayout(row);
    rh->setContentsMargins(0, 0, 0, 0);
    auto* path = new QLineEdit(row);
    path->setObjectName(QStringLiteral("environmentPath"));
    path->setMinimumWidth(320);
    auto* browse = new QToolButton(row);
    browse->setText(qtr("Choose..."));
    rh->addWidget(path, 1);
    rh->addWidget(browse);
    auto* intensity = new QDoubleSpinBox(&d);
    intensity->setObjectName(QStringLiteral("environmentIntensity"));
    intensity->setRange(0, 20);
    intensity->setSingleStep(0.1);
    intensity->setValue(1);
    auto* rotation = new QDoubleSpinBox(&d);
    rotation->setObjectName(QStringLiteral("environmentRotation"));
    rotation->setRange(-360, 360);
    rotation->setSuffix(QStringLiteral("\u00b0"));
    auto* background = new QCheckBox(qtr("Show it as the background"), &d);
    background->setObjectName(QStringLiteral("environmentBackground"));
    // What the scene code says now.
    static const QRegularExpression line(QStringLiteral(R"(sf\.environment\('((?:[^'\\]|\\.)*)',\s*\{\s*intensity:\s*([-\d.e]+),\s*rotation:\s*([-\d.e]+),\s*background:\s*(true|false))"));
    const auto m = line.match(docScene());
    if (m.hasMatch()) {
        QString p = m.captured(1);
        p.replace(QStringLiteral("\\\\"), QStringLiteral("\\")).replace(QStringLiteral("\\'"), QStringLiteral("'"));
        path->setText(p);
        intensity->setValue(m.captured(2).toDouble());
        rotation->setValue(m.captured(3).toDouble());
        background->setChecked(m.captured(4) == u"true");
    }
    f->addRow(qtr("Image"), row);
    f->addRow(qtr("Intensity"), intensity);
    f->addRow(qtr("Rotation"), rotation);
    f->addRow(QString(), background);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    QPushButton* none = box->addButton(qtr("No Environment Image"), QDialogButtonBox::ResetRole);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(none, &QPushButton::clicked, &d, [&] { path->clear(); d.accept(); });
    connect(browse, &QToolButton::clicked, &d, [&] {
        const QString start = path->text().isEmpty() ? docFolder() : QFileInfo(path->text()).absolutePath();
        const QString p = QFileDialog::getOpenFileName(&d, qtr("Environment Image"), start,
                                                       qtr("Environment images (*.hdr *.exr *.jpg *.jpeg *.png *.webp)"));
        if (!p.isEmpty()) path->setText(p);
    });
    f->addRow(box);
    if (d.exec() != QDialog::Accepted) return;
    if (m_hooks.setEnvironment) m_hooks.setEnvironment(path->text().trimmed(), intensity->value(), rotation->value(), background->isChecked());
}

void RenderWindow::recordDialog()
{
    QString json;
    double duration = 10;
    if (m_ready && callSync(QStringLiteral("return sfHost.duration();"), &json, nullptr, 3000)) duration = std::max(0.1, json.toDouble());
    QDialog d(this);
    d.setWindowTitle(qtr("Record Video"));
    auto* f = new QFormLayout(&d);
    auto* secs = new QDoubleSpinBox(&d);
    secs->setRange(0.1, 600);
    secs->setDecimals(1);
    secs->setValue(duration);
    auto* fps = new QSpinBox(&d);
    fps->setRange(1, 120);
    fps->setValue(30);
    auto* w = new QSpinBox(&d);
    auto* h = new QSpinBox(&d);
    w->setRange(16, 7680);
    h->setRange(16, 4320);
    w->setValue(1920);
    h->setValue(1080);
    f->addRow(qtr("Seconds"), secs);
    f->addRow(qtr("Frames per second"), fps);
    f->addRow(qtr("Width"), w);
    f->addRow(qtr("Height"), h);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(box);
    if (d.exec() != QDialog::Accepted) return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    QString path = QFileDialog::getSaveFileName(this, qtr("Record Video"), dir + QStringLiteral("/render.mp4"), qtr("MPEG-4 video (*.mp4)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".mp4");
    QString why;
    QJsonObject info;
    if (!record(path, secs->value(), fps->value(), w->value(), h->value(), &why, &info)) {
        m_status->setText(why);
        return;
    }
    if (m_hooks.say)
        m_hooks.say(qtr("Render Window: recorded %1 frames (%2 s at %3 fps) to %4")
                        .arg(info.value(QStringLiteral("frames")).toInt())
                        .arg(info.value(QStringLiteral("seconds")).toDouble(), 0, 'f', 1)
                        .arg(info.value(QStringLiteral("fps")).toInt())
                        .arg(path));
}

// ---------------------------------------------------------------- card THREE-SHOW: the presentation
namespace {
QJsonArray triple(const std::array<double, 3>& a) { return QJsonArray{a[0], a[1], a[2]}; }
}  // namespace

QStringList RenderWindow::builtinScenes()
{
    QStringList out;
    for (const char* n : {"Studio", "Daylight", "Waterfront", "Night"}) out << QString::fromLatin1(n);
    return out;
}

void RenderWindow::setShowPanelOpen(bool on)
{
    if (!m_showPanel) return;
    m_showPanel->setVisible(on);
    if (on) m_showPanel->refresh();
    m_showButton->blockSignals(true);
    m_showButton->setChecked(on);
    m_showButton->blockSignals(false);
}

void RenderWindow::refreshShowPanel()
{
    if (m_showPanel && m_showPanel->isVisible()) m_showPanel->refresh();
}

QJsonObject RenderWindow::cameraNow(QString* why)
{
    QString json;
    if (!callSync(QStringLiteral("return sfHost.cameraNow();"), &json, why, 5000)) return {};
    return QJsonDocument::fromJson(json.toUtf8()).object();
}

// One stop put on: the scene it wants, the sun, the layers it hides, its materials, then the camera's way there.
// `instant`: a cut whatever its transition; `still`: as it looks once there with its caption (pictures);
// `recording`: no autoplay and no walking. Its length in seconds (the way there and the time it stays).
// `of`: the show it is a stop of (stopPictures: as it was when asked, without its texts); none: the document's.
double RenderWindow::applyStop(int i, bool instant, bool still, bool recording, QString* why, const dn::render::Show* of)
{
    const dn::render::Show show = of ? *of : dn::render::documentShow(m_doc);
    if (i < 0 || i >= int(show.stops.size())) {
        if (why) *why = qtr("The presentation has no stop %1 (it has %2).").arg(i + 1).arg(show.stops.size());
        return -1;
    }
    const dn::render::ShowStop& st = show.stops[size_t(i)];
    QString json;
    // the scene: a built-in one for this stop, or the document's own
    const QString builtin = QString::fromStdString(dn::render::builtinScene(m_sceneText.toStdString()));
    const QString wanted = !st.scene.empty() ? builtinSceneCode(QString::fromStdString(st.scene))
                                             : (builtin.isEmpty() ? m_sceneText : builtinSceneCode(builtin));
    if (!wanted.isEmpty() && wanted != m_served) {
        m_served = wanted;
        m_showSceneChanged = true;
        const int version = ++m_sceneVersion;
        callSync(QStringLiteral("return await sfHost.scene(%1);").arg(version), &json, nullptr, 30000);
    }
    // the sun: its way while the stop is on; without one the page shows the document's (or the environment's own hour)
    QJsonObject go;
    QJsonArray sunPath;
    for (const auto& d : dn::render::stopSun(st, dn::shadowSettings()).path) sunPath.append(triple(d));
    if (!sunPath.isEmpty()) go["sunPath"] = sunPath;
    if (const QString note = RenderShowPanel::sunNote(m_doc, st); !note.isEmpty())
        m_log << QStringLiteral("presentation stop %1: %2").arg(i + 1).arg(note);
    // the layers its layer state turns off, hidden in the page only
    QJsonArray hidden;
    if (!st.layerState.empty()) {
        bool found = false;
        for (const std::string& l : dn::render::layersHiddenBy(m_doc, st.layerState, &found)) hidden.append(QString::fromStdString(l));
        if (!found) m_log << QStringLiteral("presentation stop %1: no layer state %2").arg(i + 1).arg(QString::fromStdString(st.layerState));
    }
    callSync(QStringLiteral("return sfHost.showLayers(%1);").arg(QString::fromUtf8(QJsonDocument(hidden).toJson(QJsonDocument::Compact))), &json, nullptr, 60000);
    QJsonArray mats;
    for (const auto& [what, material] : st.materials) mats.append(QJsonArray{QString::fromStdString(what), QString::fromStdString(material)});
    callSync(QStringLiteral("return sfHost.showMaterials(%1);").arg(QString::fromUtf8(QJsonDocument(mats).toJson(QJsonDocument::Compact))), &json, nullptr, 60000);
    // the camera
    const int v = dn::namedViewIndex(m_doc.namedViews(), st.view);
    const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    if (v >= 0)
        go["camera"] = QJsonDocument::fromJson(QByteArray::fromStdString(
                                                   dn::render::cameraJson(dn::render::pageCamera(m_doc.namedViews()[size_t(v)].view, s))))
                           .object();
    else m_log << QStringLiteral("presentation stop %1: no named view %2; the camera stays").arg(i + 1).arg(QString::fromStdString(st.view));
    go["transition"] = QString::fromStdString(st.transition);
    go["glide"] = st.glide;
    go["hold"] = st.hold;
    go["title"] = QString::fromStdString(st.title);
    go["caption"] = QString::fromStdString(st.caption);
    go["number"] = i + 1;
    go["total"] = of ? 1 : int(show.stops.size());  // 1: no "2 / 5" in the picture
    go["animate"] = QString::fromStdString(st.animate);
    go["auto"] = show.autoplay && m_showAuto && !recording && !still;
    go["walk"] = st.walk && !recording && !still;
    go["instant"] = instant;
    go["still"] = still;
    if (!callSync(QStringLiteral("return sfHost.showGo(%1);").arg(QString::fromUtf8(QJsonDocument(go).toJson(QJsonDocument::Compact))), &json, why, 10000))
        return -1;
    m_showAt = i;
    m_follow->blockSignals(true);
    m_follow->setChecked(false);
    m_follow->blockSignals(false);
    if (m_showPanel && !of) m_showPanel->setCurrent(i);
    return (st.transition == "cut" || instant ? 0.0 : st.glide) + st.hold;
}

bool RenderWindow::startShow(int from, bool fullScreen, QString* why)
{
    if (!m_ready && !waitLoaded(60000)) {
        if (why) *why = qtr("The render window's page is not up yet.");
        return false;
    }
    const dn::render::Show show = dn::render::documentShow(m_doc);
    if (show.stops.empty()) {
        if (why) *why = qtr("The presentation has no stops yet (Add View in the Presentation list, or render_window op=show action=add).");
        return false;
    }
    if (playing()) stopPlay(nullptr);
    // played (full screen or not) goes on by itself when the show says so; a stop looked at (goto) stays
    m_showAuto = m_showAutoNext;
    if (fullScreen && !m_showFull) {
        m_showFull = true;
        m_showWasMaximized = isMaximized();
        m_showGeometry = saveGeometry();
        m_bar->hide();
        if (m_showPanel) m_showPanel->hide();
        showFullScreen();
        raise();
        activateWindow();
    }
    const double len = applyStop(std::clamp(from, 0, int(show.stops.size()) - 1), true, false, false, why);
    if (len < 0) {
        endShow();
        return false;
    }
    m_view->focusPage();
    say(qtr("Presentation: stop %1 of %2%3.").arg(m_showAt + 1).arg(show.stops.size())
            .arg(fullScreen ? qtr(" (full screen: → Space or a click: next, ←: back, Esc: end)") : QString()));
    if (const QString note = RenderShowPanel::sunNote(m_doc, show.stops[size_t(m_showAt)]); !note.isEmpty()) say(note);
    return true;
}

bool RenderWindow::gotoStop(int i, QString* why)
{
    if (m_showAt < 0) {
        m_showAutoNext = false;
        const bool ok = startShow(i, false, why);
        m_showAutoNext = true;
        return ok;
    }
    return applyStop(i, false, false, false, why) >= 0;
}

void RenderWindow::endShow(bool quiet)
{
    const bool was = m_showAt >= 0 || m_showFull;
    m_showAt = -1;
    if (!m_ready) return;
    QString json;
    callSync(QStringLiteral("return sfHost.showEnd();"), &json, nullptr, 60000);
    if (m_showSceneChanged) {
        m_showSceneChanged = false;
        loadScene();
    }
    if (m_showFull) {
        m_showFull = false;
        showNormal();
        if (!m_showGeometry.isEmpty()) restoreGeometry(m_showGeometry);
        if (m_showWasMaximized) showMaximized();
        m_bar->show();
        if (m_showButton && m_showButton->isChecked() && m_showPanel) m_showPanel->show();
    }
    if (was && !quiet) say(qtr("Presentation ended."));
}

void RenderWindow::showMessage(const QString& event, const QString& cause)
{
    if (m_showAt < 0 || m_recording) return;
    const dn::render::Show show = dn::render::documentShow(m_doc);
    const int n = int(show.stops.size());
    if (event == u"exit" || n == 0) return endShow();
    int to = m_showAt;
    if (event == u"next") to = m_showAt + 1;
    else if (event == u"prev") to = m_showAt - 1;
    else if (event == u"first") to = 0;
    else if (event == u"last") to = n - 1;
    if (to >= n) {
        if (show.loop) to = 0;
        else if (cause == u"time") return;  // the last stop stays until the user leaves
        else return endShow();
    }
    if (to < 0) return;
    QString why;
    if (applyStop(to, false, false, false, &why) < 0) m_log << why;
}

QJsonObject RenderWindow::showState(QString* why)
{
    QString json;
    if (!callSync(QStringLiteral("return sfHost.showState();"), &json, why, 5000)) return {};
    QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
    o["full_screen"] = m_showFull;
    o["stop"] = m_showAt + 1;
    return o;
}

bool RenderWindow::recordShow(const QString& path, int fps, int width, int height, QString* why, QJsonObject* info)
{
    if (!m_ready && !waitLoaded(60000)) {
        if (why) *why = qtr("The render window's page is not up.");
        return false;
    }
    if (m_recording) {
        if (why) *why = qtr("A video is being recorded already.");
        return false;
    }
    const dn::render::Show show = dn::render::documentShow(m_doc);
    if (show.stops.empty()) {
        if (why) *why = qtr("The presentation has no stops yet.");
        return false;
    }
    if (playing()) stopPlay(nullptr);
    fps = std::clamp(fps > 0 ? fps : 30, 1, 120);
    width = (width > 0 ? width : 1920) & ~1;
    height = (height > 0 ? height : 1080) & ~1;
    RenderVideoWriter writer;
    if (!writer.open(path, width, height, fps, why)) return false;
    m_recording = true;
    m_cancelRecord = false;
    m_progress->setRange(0, int(show.stops.size()));
    m_progress->setValue(0);
    m_progress->show();
    m_cancel->show();
    m_record->setEnabled(false);
    QElapsedTimer t;
    t.start();
    QString json;
    bool ok = callSync(QStringLiteral("return await sfHost.begin(%1, %2);").arg(width).arg(height), &json, why, 600000);
    double total = 0;
    for (int i = 0; ok && i < int(show.stops.size()); ++i) {
        const double len = applyStop(i, i == 0, false, true, why);
        if (len < 0) { ok = false; break; }
        // a stop that does not stay (0 s) still shows a moment
        const int frames = std::max(1, int(std::lround(std::max(len, 0.5) * fps)));
        for (int k = 0; ok && k < frames; ++k) {
            if (m_cancelRecord) {
                if (why) *why = qtr("Recording was cancelled.");
                ok = false;
                break;
            }
            total += 1.0 / fps;
            ok = callSync(QStringLiteral("return sfHost.frame(%1, %2, 'image/jpeg', 0.95);").arg(total, 0, 'g', 12).arg(1.0 / fps, 0, 'g', 12), &json, why, 60000);
            if (!ok) break;
            const QImage img = imageFromDataUrl(json);
            if (img.isNull()) {
                if (why) *why = qtr("A frame did not come back from the page.");
                ok = false;
                break;
            }
            ok = writer.add(img, why);
        }
        m_progress->setValue(i + 1);
    }
    callSync(QStringLiteral("return sfHost.end();"), &json, nullptr, 10000);
    if (ok) ok = writer.finish(why);
    else writer.cancel();
    m_recording = false;
    endShow();
    m_progress->hide();
    m_cancel->hide();
    m_record->setEnabled(true);
    if (ok && info)
        *info = QJsonObject{{"path", path}, {"frames", writer.frames()}, {"fps", fps}, {"seconds", double(writer.frames()) / fps},
                            {"width", width}, {"height", height}, {"stops", int(show.stops.size())},
                            {"bytes", double(QFileInfo(path).size())}, {"render_seconds", t.elapsed() / 1000.0}};
    return ok;
}

QStringList RenderWindow::showPictures(const QString& folder, int width, int height, QString* why)
{
    QStringList out;
    const dn::render::Show show = dn::render::documentShow(m_doc);
    if (show.stops.empty()) {
        if (why) *why = qtr("The presentation has no stops yet.");
        return out;
    }
    if (!QDir().mkpath(folder)) {
        if (why) *why = qtr("Cannot make the folder %1.").arg(folder);
        return out;
    }
    if (playing()) stopPlay(nullptr);
    for (int i = 0; i < int(show.stops.size()); ++i) {
        if (applyStop(i, true, true, true, why) < 0) break;
        const QImage img = picture(width, height, why);
        if (img.isNull()) break;
        QString name = QString::fromStdString(show.stops[size_t(i)].title.empty() ? show.stops[size_t(i)].view : show.stops[size_t(i)].title);
        name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\s]+")), QStringLiteral("_"));
        const QString path = QDir(folder).filePath(QStringLiteral("%1_%2.png").arg(i + 1, 2, 10, QLatin1Char('0')).arg(name.left(60)));
        if (!img.save(path, "PNG")) {
            if (why) *why = qtr("Cannot write %1.").arg(path);
            break;
        }
        out << path;
    }
    endShow();
    return out;
}

void RenderWindow::selectStop(int i)
{
    if (m_showPanel && m_showPanel->isVisible() && m_showPanel->current() != i) m_showPanel->setCurrent(i);
}

bool RenderWindow::stopPictures(const dn::render::Show& show, const std::vector<int>& stops, int width, int height,
                                const std::function<bool(int stop, const QImage& picture)>& each, QString* why)
{
    auto no = [&](const QString& text) {
        if (why) *why = text;
        return false;
    };
    if (!available()) return no(RenderWebView::unavailableText());
    if (!waitLoaded(60000)) return no(qtr("The render window's page is not up."));
    if (m_recording) return no(qtr("The render window is busy with a video or other pictures."));
    if (playing()) return no(qtr("Someone is walking in the render window: end the walk (Esc) first."));
    if (m_physOn) return no(qtr("Physics is on in the render window: end it first."));
    if (m_showAt >= 0 && (m_showFull || m_showAuto)) return no(qtr("The presentation is playing: end it (Esc) first."));
    const QPointer<RenderWindow> self(this);
    // the model's last changes reach the page first
    QElapsedTimer t;
    t.start();
    while (self && (t.elapsed() < 500 || (m_liveCall && t.elapsed() < 60000))) QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
    if (!self) return false;
    dn::render::Show plain = show;
    for (auto& s : plain.stops) {
        s.title.clear();
        s.caption.clear();
    }
    const int stoodAt = m_showAt;
    const bool followed = m_follow->isChecked();
    const QJsonObject camera = cameraNow(nullptr);
    if (!self) return false;
    m_recording = true;  // no model, camera, scene or status sent meanwhile
    m_cancelRecord = false;
    m_record->setEnabled(false);
    m_save->setEnabled(false);
    m_play->setEnabled(false);
    m_showButton->setEnabled(false);
    if (m_showPanel) m_showPanel->setEnabled(false);
    bool ok = true;
    for (const int i : stops) {
        if (applyStop(i, true, true, true, why, &plain) < 0) ok = false;
        if (!self) return false;
        const QImage img = ok ? picture(width, height, why) : QImage();
        if (!self) return false;
        ok = ok && !img.isNull();
        if (ok && m_cancelRecord) ok = no(qtr("Cancelled."));
        if (ok && !each(i, img)) ok = no(qtr("Cancelled."));
        if (!self) return false;
        if (!ok) break;
    }
    // everything back: the scene waited for, so that the camera set after it stays
    const bool scene = m_showSceneChanged;
    m_showSceneChanged = false;
    m_recording = false;
    endShow(true);
    if (self && scene) reloadScene(30000);
    if (!self) return false;
    if (stoodAt >= 0 && stoodAt < int(dn::render::documentShow(m_doc).stops.size())) {
        m_showAuto = false;
        applyStop(stoodAt, true, false, false, nullptr);
    } else if (followed) {
        setFollow(true);
    } else if (!camera.isEmpty()) {
        QJsonObject c = camera;
        c["force"] = true;
        callSync(QStringLiteral("return sfHost.camera(%1);").arg(QString::fromUtf8(QJsonDocument(c).toJson(QJsonDocument::Compact))), nullptr, nullptr, 5000);
    }
    if (!self) return false;
    m_record->setEnabled(true);
    m_save->setEnabled(true);
    m_play->setEnabled(true);
    m_showButton->setEnabled(true);
    if (m_showPanel) m_showPanel->setEnabled(true);
    return ok;
}

// ---------------------------------------------------------------- physics (card THREE-PHYS)
void RenderWindow::setPhysicsButton(bool on)
{
    if (!m_physButton) return;
    m_physButton->blockSignals(true);
    m_physButton->setChecked(on);
    m_physButton->blockSignals(false);
    if (m_physMenu)
        for (QAction* a : m_physMenu->actions())
            if (a->property("needsOn").toBool()) a->setEnabled(on);
}

void RenderWindow::buildPhysicsMenu()
{
    m_physMenu = new QMenu(m_physButton);
    auto act = [&](const QString& text, const QString& tip, bool needsOn, auto fn) {
        QAction* a = m_physMenu->addAction(text);
        a->setToolTip(tip);
        a->setProperty("needsOn", needsOn);
        connect(a, &QAction::triggered, this, fn);
        return a;
    };
    auto run = [this](const QJsonObject& req) {
        QString why;
        if (physics(req, &why).isEmpty() && !why.isEmpty()) say(why);
    };
    QAction* keepSel = m_physMenu->addAction(qtr("Selected Objects Stay Fixed"));
    keepSel->setCheckable(true);
    keepSel->setObjectName(QStringLiteral("renderPhysicsKeepSelected"));
    keepSel->setToolTip(qtr("When physics starts, the objects selected in the model stay where they are (with the ground)"));
    act(qtr("Start Again"), qtr("Everything back where it was, the bodies made again"), true, [run] { run(QJsonObject{{"action", "reset"}}); });
    QAction* pause = act(qtr("Pause"), qtr("Time stops; the tools still work once it goes on"), true, [] {});
    pause->setCheckable(true);
    connect(pause, &QAction::toggled, this, [run](bool on) { run(QJsonObject{{"action", on ? "pause" : "resume"}}); });
    m_physMenu->addSeparator();
    auto* tools = new QActionGroup(this);
    tools->setExclusive(true);
    const std::array<std::pair<const char*, QString>, 5> list{{{"", qtr("Click Turns the View")},
                                                               {"remove", qtr("Click Takes an Object Away")},
                                                               {"push", qtr("Click Pushes")},
                                                               {"ball", qtr("Click Swings a Wrecking Ball")},
                                                               {"blast", qtr("Click Sets Off a Blast")}}};
    for (const auto& [tool, text] : list) {
        QAction* a = m_physMenu->addAction(text);
        a->setCheckable(true);
        a->setChecked(!*tool);
        a->setProperty("needsOn", true);
        tools->addAction(a);
        const QString t = QString::fromLatin1(tool);
        connect(a, &QAction::triggered, this, [this, t, run] {
            m_physTool = t;
            run(QJsonObject{{"action", "tool"}, {"tool", t}});
        });
    }
    m_physMenu->addSeparator();
    act(qtr("Earthquake"), qtr("The ground shakes for eight seconds"), true, [run] { run(QJsonObject{{"action", "quake"}}); });
    act(qtr("Wind"), qtr("A storm (30 m/s) from the camera's left"), true, [run] { run(QJsonObject{{"action", "wind"}, {"speed", 30}}); });
    act(qtr("Wind Stops"), QString(), true, [run] { run(QJsonObject{{"action", "wind"}, {"speed", 0}}); });
    m_physMenu->addSeparator();
    act(qtr("Keep the Result"), qtr("A copy of each object that moved, where it is now, on a new layer (the originals hidden); one undo step"), true,
        [this] {
            QString why;
            const QJsonObject r = physics(QJsonObject{{"action", "bake"}}, &why);
            say(r.isEmpty() ? why : r.value(QStringLiteral("said")).toString());
        });
    connect(keepSel, &QAction::toggled, this, [this](bool on) { m_physStart[QStringLiteral("keepSelected")] = on; });
    m_physButton->setMenu(m_physMenu);
    setPhysicsButton(false);
}

QJsonObject RenderWindow::physicsCall(const QString& body, QString* why, int ms)
{
    QString json;
    if (!m_ready) {
        if (why) *why = qtr("The render window's page is not up yet.");
        return {};
    }
    if (!callSync(body, &json, why, ms)) return {};
    return parsedObject(json);
}

namespace {
QString jsonText(const QJsonValue& v)
{
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}
}  // namespace

QJsonObject RenderWindow::physics(const QJsonObject& req, QString* why)
{
    const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("state")).toLower();
    const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    auto toPage = [&](const QJsonValue& v, std::array<double, 3>* out) {
        const QJsonArray a = v.toArray();
        if (a.size() != 3) return false;
        *out = dn::render::pointToPage(ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()), s);
        return true;
    };
    auto arr = [](const std::array<double, 3>& p) { return QJsonArray{p[0], p[1], p[2]}; };
    auto ids = [](const QJsonValue& v) {
        QJsonArray out;
        if (v.isArray()) out = v.toArray();
        else if (v.isDouble()) out.append(v);
        return out;
    };
    auto need = [&]() {
        if (m_physOn) return true;
        if (why) *why = qtr("Physics is not on in the render window (action=start first).");
        return false;
    };

    if (action == u"start" || action == u"reset") {
        QJsonObject o = action == u"reset" ? m_physStart : QJsonObject{};
        if (action == u"start") {
            // what the window's menu says (the selection stays fixed) and the request's own
            o[QStringLiteral("keepSelected")] = m_physStart.value(QStringLiteral("keepSelected"));
            for (auto it = req.begin(); it != req.end(); ++it)
                if (it.key() != u"action") o[it.key()] = it.value();
        }
        QJsonObject page;
        for (const char* k : {"glue", "gravity", "only", "ignore", "density", "iterations", "friction", "fast", "bodies", "merge"})
            if (o.contains(QLatin1String(k))) page[QLatin1String(k)] = o.value(QLatin1String(k));
        // fixed: ids, or match objects / strings as sf.material takes them; the selection when asked
        QJsonArray fixed;
        if (o.contains(QStringLiteral("fixed"))) {
            const QJsonValue f = o.value(QStringLiteral("fixed"));
            if (f.isArray()) fixed = f.toArray(); else fixed.append(f);
        }
        if (o.value(QStringLiteral("keepSelected")).toBool() && m_hooks.selected) {
            QJsonArray sel;
            for (std::uint64_t id : m_hooks.selected()) sel.append(double(id));
            if (!sel.isEmpty()) fixed.append(QJsonObject{{"ids", sel}});
        }
        if (!fixed.isEmpty() || o.contains(QStringLiteral("fixed"))) page[QStringLiteral("fixed")] = fixed;
        // paused: nothing moves until action=run (or resume): what an AI does then is the same every time
        if (o.value(QStringLiteral("paused")).toBool()) page[QStringLiteral("run")] = false;
        if (o.contains(QStringLiteral("tool")) || !m_physTool.isEmpty()) page[QStringLiteral("tool")] = o.value(QStringLiteral("tool")).toString(m_physTool);
        if (playing()) stopPlay(nullptr);
        if (showing()) endShow();
        QJsonObject st = physicsCall(QStringLiteral("return await sfHost.physicsStart(%1);").arg(jsonText(page)), why, 120000);
        if (st.isEmpty()) return {};
        m_physStart = o;
        m_physOn = st.value(QStringLiteral("on")).toBool();
        setPhysicsButton(m_physOn);
        m_follow->blockSignals(true);
        m_follow->setChecked(false);
        m_follow->blockSignals(false);
        if (req.contains(QStringLiteral("seconds"))) {
            QJsonObject r = physicsCall(QStringLiteral("return sfHost.physicsRun(%1);").arg(req.value(QStringLiteral("seconds")).toDouble()), why, 590000);
            if (!r.isEmpty()) st = r;
        }
        show();
        raise();
        return st;
    }
    if (action == u"state") return physicsCall(QStringLiteral("return sfHost.physicsState(%1);").arg(req.value(QStringLiteral("check")).toBool() ? "true" : "false"), why);
    if (action == u"stop") {
        QJsonObject st = physicsCall(QStringLiteral("return sfHost.physicsEnd();"), why);
        m_physOn = false;
        setPhysicsButton(false);
        return st;
    }
    if (!need()) return {};
    if (action == u"pause" || action == u"resume")
        return physicsCall(QStringLiteral("return sfHost.physicsSet({running: %1});").arg(action == u"resume" ? "true" : "false"), why);
    if (action == u"run") {
        const double sec = req.value(QStringLiteral("seconds")).toDouble(1);
        return physicsCall(QStringLiteral("return sfHost.physicsRun(%1);").arg(sec), why, 590000);
    }
    if (action == u"quake") {
        const QJsonObject q{{"amplitude", req.value(QStringLiteral("amplitude")).toDouble(0.15)},
                            {"frequency", req.value(QStringLiteral("frequency")).toDouble(1.5)},
                            {"seconds", req.value(QStringLiteral("seconds")).toDouble(8)}};
        return physicsCall(QStringLiteral("return sfHost.physicsSet({running: true, quake: %1});").arg(jsonText(q)), why);
    }
    if (action == u"wind") {
        QJsonArray dir;
        if (req.contains(QStringLiteral("direction"))) {
            const QJsonArray d = req.value(QStringLiteral("direction")).toArray();
            if (d.size() == 3) dir = arr(dn::render::vectorToPage(ON_3dVector(d[0].toDouble(), d[1].toDouble(), d[2].toDouble())));
        }
        if (dir.isEmpty()) {
            // from the camera's left: the camera's right in the page
            QString w;
            const QJsonObject cam = cameraNow(&w);
            const QJsonArray e = cam.value(QStringLiteral("eye")).toArray(), t = cam.value(QStringLiteral("target")).toArray();
            if (e.size() == 3 && t.size() == 3) {
                const double fx = t[0].toDouble() - e[0].toDouble(), fz = t[2].toDouble() - e[2].toDouble();
                dir = QJsonArray{-fz, 0, fx};
            } else dir = QJsonArray{1, 0, 0};
        }
        const QJsonObject wo{{"direction", dir}, {"speed", req.value(QStringLiteral("speed")).toDouble(25)}};
        return physicsCall(QStringLiteral("return sfHost.physicsSet({running: true, wind: %1});").arg(jsonText(wo)), why);
    }
    if (action == u"tool") {
        // the click's tool, and its strengths
        QJsonObject set;
        if (req.contains(QStringLiteral("tool"))) set[QStringLiteral("tool")] = req.value(QStringLiteral("tool")).toString();
        static const std::array<std::pair<const char*, const char*>, 4> keys{
            {{"ball_radius", "ballRadius"}, {"ball_speed", "ballSpeed"}, {"blast_radius", "blastRadius"}, {"blast_speed", "blastSpeed"}}};
        for (const auto& [from, to] : keys)
            if (req.contains(QLatin1String(from))) set[QLatin1String(to)] = req.value(QLatin1String(from)).toDouble() * (QLatin1String(from).endsWith(u"radius") ? s : 1);
        if (req.contains(QStringLiteral("tool"))) m_physTool = req.value(QStringLiteral("tool")).toString();
        const QJsonObject st = physicsCall(QStringLiteral("return sfHost.physicsSet(%1);").arg(jsonText(set)), why);
        // with an aim (objects or a point) it is used at once
        if (st.isEmpty() || (!req.contains(QStringLiteral("objects")) && !req.contains(QStringLiteral("at")))) return st;
        const QString tool = req.value(QStringLiteral("tool")).toString(m_physTool);
        if (tool.isEmpty()) {
            if (why) *why = qtr("Say which tool: remove, push, ball or blast.");
            return {};
        }
        QJsonArray along;
        if (req.contains(QStringLiteral("direction"))) {
            const QJsonArray d = req.value(QStringLiteral("direction")).toArray();
            if (d.size() == 3) along = arr(dn::render::vectorToPage(ON_3dVector(d[0].toDouble(), d[1].toDouble(), d[2].toDouble())));
        }
        const QString alongText = along.isEmpty() ? QStringLiteral("undefined") : jsonText(along);
        QJsonObject last = st;
        QJsonArray results;
        if (req.contains(QStringLiteral("at"))) {
            std::array<double, 3> p{};
            if (!toPage(req.value(QStringLiteral("at")), &p)) {
                if (why) *why = qtr("at= is a point x, y, z in the model's units.");
                return {};
            }
            const QJsonArray objs = ids(req.value(QStringLiteral("objects")));
            const QString id = objs.isEmpty() ? QStringLiteral("null") : QString::number(qint64(objs[0].toDouble()));
            last = physicsCall(QStringLiteral("return sfHost.physicsTool(%1, %2, %3, %4);").arg(jsonText(tool), jsonText(arr(p)), id, alongText), why);
            results.append(last.value(QStringLiteral("result")));
        } else {
            for (const QJsonValue& v : ids(req.value(QStringLiteral("objects")))) {
                const qint64 id = qint64(v.toDouble());
                last = physicsCall(QStringLiteral("const c = sfHost.physicsCentre(%1); return c ? sfHost.physicsTool(%2, c, %1, %3) : "
                                                  "Object.assign(sfHost.physicsState(), {result: {done: false, why: 'object %1 is not a moving body'}});")
                                       .arg(id)
                                       .arg(jsonText(tool), alongText),
                                   why);
                if (last.isEmpty()) return {};
                results.append(last.value(QStringLiteral("result")));
            }
        }
        if (!last.isEmpty()) last[QStringLiteral("results")] = results;
        if (!last.isEmpty() && req.contains(QStringLiteral("seconds"))) {
            const QJsonObject r = physicsCall(QStringLiteral("return sfHost.physicsRun(%1);").arg(req.value(QStringLiteral("seconds")).toDouble()), why, 590000);
            if (!r.isEmpty()) { const QJsonArray keep = last.value(QStringLiteral("results")).toArray(); last = r; last[QStringLiteral("results")] = keep; }
        }
        return last;
    }
    if (action == u"bake") {
        const double min = req.value(QStringLiteral("min_move")).toDouble(0.001 / s) * s;
        const QJsonObject r = physicsCall(QStringLiteral("return {moved: sfHost.physicsMoved(%1)};").arg(min), why, 60000);
        if (r.isEmpty()) return {};
        const QJsonArray moved = r.value(QStringLiteral("moved")).toArray();
        if (moved.isEmpty()) {
            if (why) *why = qtr("Nothing has moved yet.");
            return {};
        }
        if (!m_hooks.bakePhysics) {
            if (why) *why = qtr("The result cannot be kept here.");
            return {};
        }
        QString w;
        const QString said = m_hooks.bakePhysics(moved, req.value(QStringLiteral("layer")).toString(), req.value(QStringLiteral("hide_originals")).toBool(true), &w);
        if (said.isEmpty()) {
            if (why) *why = w;
            return {};
        }
        QJsonObject st = physicsCall(QStringLiteral("return sfHost.physicsState();"), why);
        st[QStringLiteral("said")] = said;
        st[QStringLiteral("kept")] = moved.size();
        return st;
    }
    if (why) *why = qtr("No physics action %1: start, pause, resume, run, reset, tool, quake, wind, state, bake or stop.").arg(action);
    return {};
}

// ---------------------------------------------------------------- card SCENE-GEOM
QString RenderWindow::sceneTagNow() const { return QString::fromStdString(dn::render::sceneTag(m_served.toStdString())); }

void RenderWindow::updateGeomBar(int count, const QStringList& names)
{
    m_geomCount = count;
    if (count <= 0 || m_geomKept.contains(sceneTagNow())) {
        m_geomBar->hide();
        return;
    }
    QStringList shown = names.mid(0, 4);
    if (names.size() > 4) shown << QStringLiteral("...");
    m_geomText->setText(qtr("Scene adds %1 objects not in the model (%2)").arg(count).arg(shown.join(QStringLiteral(", "))));
    m_geomBar->show();
}

QString RenderWindow::sceneGeometryText(const QJsonObject& g)
{
    const int n = g.value(QStringLiteral("count")).toInt();
    if (n <= 0) return {};
    QStringList names;
    for (const auto& x : g.value(QStringLiteral("names")).toArray()) names << x.toString();
    return QStringLiteral("The scene code adds %1 object%2 that %3 not in the model (%4). Ask the user whether to build them in Sophicfire: the "
                          "same THREE code runs in run_code and dn.addThree lands it (exact NURBS where possible); or render_window "
                          "op=scene_geometry action=add adds them as meshes, action=keep keeps them in the scene only.")
        .arg(n)
        .arg(n == 1 ? QString() : QStringLiteral("s"), n == 1 ? QStringLiteral("is") : QStringLiteral("are"), names.mid(0, 12).join(QStringLiteral(", ")));
}

QJsonObject RenderWindow::sceneGeometry(QString* why)
{
    QJsonObject g = physicsCall(QStringLiteral("return sfHost.sceneGeometry();"), why, 10000);
    if (!g.isEmpty()) g.insert(QStringLiteral("kept"), m_geomKept.contains(sceneTagNow()));
    return g;
}

QJsonObject RenderWindow::addSceneGeometry(QString* why)
{
    const QJsonObject r = physicsCall(QStringLiteral("return sfHost.sceneGeometryExport();"), why, 60000);
    if (r.isEmpty()) return {};
    const QJsonArray forms = r.value(QStringLiteral("forms")).toArray();
    if (forms.isEmpty()) {
        if (why) *why = qtr("The scene adds nothing the model does not have.");
        return {};
    }
    if (!m_hooks.addSceneForms) {
        if (why) *why = qtr("The objects cannot be added here.");
        return {};
    }
    QString w;
    const QString said = m_hooks.addSceneForms(forms, sceneTagNow(), &w);
    if (said.isEmpty()) {
        if (why) *why = w;
        return {};
    }
    say(said);
    sendState(true);   // the page hides its own copies now
    m_geomBar->hide();
    return {{"made", forms.size()}, {"said", said}};
}

void RenderWindow::keepSceneGeometry()
{
    m_geomKept.insert(sceneTagNow());
    m_geomBar->hide();
    if (m_geomCount > 0) say(qtr("Render window: the scene's %1 objects stay in the scene only.").arg(m_geomCount));
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md): the window's side. The background bitmap's hooks
// (BackgroundBitmap and PerspectiveMatch are core commands), NewFloatingViewport, ExportBitmaps, Zoom1To1Calibrate,
// SystemInfo, Toolbar / ShowToolbar, Containers, and the panels Commands, CommandHelp (Help), Macros, MacroEditor,
// FileExplorer, BoxEdit, MeshRepair (RepairTools). The panels sit in the right-hand panel stack without buttons of their
// own on the strip (too many); the menus and the command line show them.

#include "MainWindow.h"
#include "Language.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QStackedWidget>
#include <QSysInfo>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

#include "ViewportWidget.h"
#include "ViewsWindowsPanels.h"
#include "core/Containers.h"
#include "core/SolidKernel.h"
#include "core/ViewImages.h"

namespace {
QString unquoted(QString s)
{
    s = s.trimmed();
    if (s.size() > 1 && s.startsWith(u'"') && s.endsWith(u'"')) s = s.mid(1, s.size() - 2);
    return s;
}

// A window closing: tells its owner before its children go.
class CloseWatcher : public QObject {
public:
    CloseWatcher(QObject* parent, std::function<void()> f) : QObject(parent), m_f(std::move(f)) {}
    bool eventFilter(QObject*, QEvent* e) override
    {
        if (e->type() == QEvent::Close && m_f) m_f();
        return false;
    }

private:
    std::function<void()> m_f;
};

// Zoom1To1Calibrate's ruler: a line `mm` long by the system's own pixels per millimetre.
class RulerLine : public QWidget {
public:
    RulerLine(double pixels, QWidget* parent) : QWidget(parent), m_pixels(pixels) { setMinimumSize(int(pixels) + 40, 60); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(Qt::black, 1));
        const double x0 = 20, y = height() / 2.0;
        p.drawLine(QPointF(x0, y), QPointF(x0 + m_pixels, y));
        p.drawLine(QPointF(x0, y - 12), QPointF(x0, y + 12));
        p.drawLine(QPointF(x0 + m_pixels, y - 12), QPointF(x0 + m_pixels, y + 12));
    }

private:
    double m_pixels;
};

QString settingsKeyForScreen(const QScreen* s)
{
    QString n = s ? s->name() : QStringLiteral("screen");
    n.replace(u'/', u'_');
    return QStringLiteral("view/pixelsPerMm/") + n;
}
}  // namespace

void MainWindow::installViewsWindowsHooks()
{
    // The active viewport's background bitmap (BackgroundBitmap, PerspectiveMatch), and where it shows a point.
    m_runner.setViewBitmapHooks(
        [this] {
            ViewportWidget* vp = activeViewport();
            return vp ? vp->viewBitmap() : std::optional<dn::ViewBitmap>{};
        },
        [this](const std::optional<dn::ViewBitmap>& b) {
            ViewportWidget* vp = activeViewport();
            if (!vp) return false;
            vp->setViewBitmap(b);
            if (!m_loading) setWindowModified(true);  // kept in the file's view
            return true;
        },
        [this](const ON_3dPoint& p) -> std::optional<ON_2dPoint> {
            ViewportWidget* vp = activeViewport();
            if (!vp) return std::nullopt;
            const QPointF s = vp->worldToScreen(p);
            if (!std::isfinite(s.x()) || !std::isfinite(s.y())) return std::nullopt;
            return ON_2dPoint(s.x(), s.y());
        });
    // Zoom1To1's calibrated scale, each screen its own.
    {
        QSettings settings;
        for (const QScreen* s : QGuiApplication::screens()) {
            const double v = settings.value(settingsKeyForScreen(s), 0.0).toDouble();
            if (v > 0) ViewportWidget::setCalibratedPixelsPerMm(s->name(), v);
        }
    }
    if (!m_panels) return;
    auto add = [this](QWidget* panel, const char* objectName) {
        panel->setObjectName(QString::fromLatin1(objectName));
        m_panels->addWidget(panel);
    };
    // Commands: every command of the registry, done ones first in the list's order (by name).
    std::vector<CommandsPanel::Entry> entries;
    for (const QString& n : m_reg.commandNames()) {
        const Command* c = m_reg.commandByName(n);
        if (!c || c->status == CommandStatus::System) continue;
        const QString label = qtr(n);
        entries.push_back({c->name, c->id, label == n ? QString() : label, Registry::statusText(c->status),
                           c->status == CommandStatus::Done || c->status == CommandStatus::Partial});
    }
    auto typeLine = [this](const QString& line) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_prompt->setText(line);
        runTypedCommand();
    };
    m_commandsPanel = new CommandsPanel(std::move(entries), typeLine, m_panels);
    add(m_commandsPanel, "commandsPanel");
    // Macros and the macro editor: run as a command file is (ReadCommandFile's player).
    auto playMacro = [this](const QString& text, const QString& name) {
        if (!m_player) return;
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        if (m_player->playing()) m_player->stop(qtr("stopped: another macro started").toStdString());
        m_player->play(dn::commandFileLines(text.toStdString()), (name.isEmpty() ? qtr("macro") : name).toStdString());
    };
    m_macrosPanel = new MacrosPanel(playMacro,
                                    [](const std::vector<Macro>& list) {
                                        QSettings s;
                                        s.beginWriteArray(QStringLiteral("macros"), int(list.size()));
                                        for (int i = 0; i < int(list.size()); ++i) {
                                            s.setArrayIndex(i);
                                            s.setValue(QStringLiteral("name"), list[size_t(i)].name);
                                            s.setValue(QStringLiteral("text"), list[size_t(i)].text);
                                        }
                                        s.endArray();
                                    },
                                    m_panels);
    {
        QSettings s;
        std::vector<Macro> list;
        const int n = s.beginReadArray(QStringLiteral("macros"));
        for (int i = 0; i < n; ++i) {
            s.setArrayIndex(i);
            list.push_back({s.value(QStringLiteral("name")).toString(), s.value(QStringLiteral("text")).toString()});
        }
        s.endArray();
        m_macrosPanel->setMacros(std::move(list));
    }
    add(m_macrosPanel, "macrosPanel");
    m_macroEditor = new MacroEditorPanel([playMacro](const QString& text) { playMacro(text, QString()); },
                                         [this](const QString& name, const QString& text) {
                                             m_macrosPanel->save(name, text);
                                             showViewsWindowsPanel(m_macrosPanel, false);
                                         },
                                         m_panels);
    add(m_macroEditor, "macroEditorPanel");
    // FileExplorer: a .3dm opens (after asking about unsaved changes), other files are imported.
    m_fileExplorer = new FileExplorerPanel(
        [this](const QString& path) {
            if (QFileInfo(path).suffix().compare(QStringLiteral("3dm"), Qt::CaseInsensitive) == 0) {
                if (maybeSave()) openFile(path);
                return;
            }
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            m_runner.start("Import", "\"" + path.toStdString() + "\"");
        },
        m_panels);
    add(m_fileExplorer, "fileExplorerPanel");
    // BoxEdit: the selection's box; Apply as one undo step.
    m_boxEditPanel = new BoxEditPanel(
        [this]() -> std::optional<ON_BoundingBox> {
            const ON_BoundingBox b = dn::selectionBox(m_doc, m_doc.selected());
            if (!b.IsValid()) return std::nullopt;
            return b;
        },
        [this](const ON_3dPoint& centre, const ON_3dVector& size) {
            if (m_runner.active() || m_doc.recording()) {
                say(qtr("BoxEdit: finish the running command first."));
                return;
            }
            const std::vector<dn::ObjectId> ids = m_doc.selected();
            const int n = dn::applyBoxEdit(m_doc, ids, dn::boxEditTransform(dn::selectionBox(m_doc, ids), centre, size));
            say(qtr("BoxEdit: %1 objects changed.", n));
            for (auto* v : m_viewports) v->update();
        },
        m_panels);
    add(m_boxEditPanel, "boxEditPanel");
    // MeshRepair: the first selected mesh.
    m_meshRepairPanel = new MeshRepairPanel(
        [this]() -> std::optional<std::pair<QString, dn::MeshRepairReport>> {
            for (dn::ObjectId id : m_doc.selected())
                if (const dn::Object* o = m_doc.find(id); o && o->geometry)
                    if (const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get()))
                        return std::make_pair(o->name.empty() ? qtr("Mesh") : QString::fromStdString(o->name), dn::meshRepairReport(*m));
            return std::nullopt;
        },
        [this](const QString& command, const QString& args) {
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            m_runner.start(command.toStdString(), args.toStdString());
            m_meshRepairPending = true;
            m_prompt->setFocus();
        },
        m_panels);
    add(m_meshRepairPanel, "meshRepairPanel");
    m_runner.setPanelShower([this](const std::string& panel) {
        if (panel != "MeshRepair") return;
        m_meshRepairPanel->recheck();
        m_boxEditSelection = m_doc.selected();
        showViewsWindowsPanel(m_meshRepairPanel, false);  // shown, not toggled: each run checks again
    });

    // Toolbars and panel buttons hidden earlier stay hidden.
    {
        QSettings s;
        const QStringList hiddenBars = s.value(QStringLiteral("toolbars/hidden")).toStringList();
        int tab = 0;
        for (const QString& id : m_reg.layout().toolbarTabs) {
            if (!m_reg.toolbar(id)) continue;
            if (m_toolTabs && hiddenBars.contains(id) && tab < m_toolTabs->count()) m_toolTabs->setTabVisible(tab, false);
            ++tab;
        }
        const QStringList hiddenPanels = s.value(QStringLiteral("panels/hiddenButtons")).toStringList();
        if (m_panelActions)
            for (QAction* a : m_panelActions->actions())
                if (hiddenPanels.contains(a->text())) a->setVisible(false);
    }

    m_viewsWindowsTimer = new QTimer(this);
    m_viewsWindowsTimer->setInterval(400);
    connect(m_viewsWindowsTimer, &QTimer::timeout, this, &MainWindow::viewsWindowsTick);
    m_viewsWindowsTimer->start();
}

void MainWindow::viewsWindowsTick()
{
    if (!m_panels) return;
    QWidget* shown = m_panels->currentWidget();
    if (m_helpPanel && shown == m_helpPanel) m_helpPanel->follow(QString::fromStdString(m_runner.runningName()));
    if (m_boxEditPanel && shown == m_boxEditPanel && m_doc.selected() != m_boxEditSelection) {
        m_boxEditSelection = m_doc.selected();
        m_boxEditPanel->refresh();
    }
    if (m_meshRepairPanel && shown == m_meshRepairPanel && !m_runner.active()) {
        if (m_meshRepairPending || m_doc.selected() != m_boxEditSelection) {
            m_meshRepairPending = false;
            m_boxEditSelection = m_doc.selected();
            m_meshRepairPanel->recheck();
        }
    }
    // A background bitmap or picture whose file is gone: said once.
    static QStringList told;
    for (auto* v : m_viewports)
        for (const QString& f : v->missingPictures())
            if (!told.contains(f)) {
                told << f;
                say(qtr("The picture %1 cannot be read: it shows as a crossed-out square.", f));
            }
}

void MainWindow::showViewsWindowsPanel(QWidget* panel, bool toggle)
{
    if (!panel || !m_panels) return;
    if (toggle && m_panels->currentWidget() == panel) {
        showPanel(0);
        return;
    }
    showPanel(int(m_panels->indexOf(panel)));
    // None of the strip's buttons is this panel: none checked.
    if (m_panelActions && m_panelActions->checkedAction()) {
        m_panelActions->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
        m_panelActions->checkedAction()->setChecked(false);
    }
}

void MainWindow::showChecklist(const QString& title, const QStringList& names, QList<bool> shown, const std::function<void(int, bool)>& set)
{
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    auto* v = new QVBoxLayout(&dlg);
    auto* list = new QListWidget(&dlg);
    for (int i = 0; i < names.size(); ++i) {
        auto* it = new QListWidgetItem(names[i], list);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(i < shown.size() && shown[i] ? Qt::Checked : Qt::Unchecked);
    }
    connect(list, &QListWidget::itemChanged, &dlg, [list, set](QListWidgetItem* it) { set(list->row(it), it->checkState() == Qt::Checked); });
    v->addWidget(list);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(box);
    dlg.resize(320, 420);
    dlg.exec();
}

void MainWindow::newFloatingViewport(const QString& projection)
{
    using V = ViewportWidget::View;
    const QString p = projection.trimmed().toLower();
    const V view = p.startsWith(u"t") ? V::Top : p.startsWith(u"f") ? V::Front : p.startsWith(u"r") ? V::Right : V::Perspective;
    const QString name = view == V::Top ? QStringLiteral("Top") : view == V::Front ? QStringLiteral("Front") : view == V::Right ? QStringLiteral("Right")
                                                                                                                                  : QStringLiteral("Perspective");
    if (m_viewports.isEmpty()) return;
    auto* win = new QWidget(this, Qt::Window);
    win->setAttribute(Qt::WA_DeleteOnClose);
    win->setObjectName(QStringLiteral("floatingViewport"));
    win->setWindowTitle(qtr("%1 (floating)", name));
    auto* lay = new QVBoxLayout(win);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* vp = new ViewportWidget(view, name, win);
    vp->setObjectName(QStringLiteral("floatingView"));
    vp->setDocument(&m_doc);
    lay->addWidget(vp);
    // Its signals go where the first model viewport's go (as a detail viewport's do).
    ViewportWidget* model = m_viewports.front();
    vp->installEventFilter(this);
    connectCameraSignals(vp);
    connect(vp, &ViewportWidget::cursorMoved, model, &ViewportWidget::cursorMoved);
    connect(vp, &ViewportWidget::enterPressed, model, &ViewportWidget::enterPressed);
    connect(vp, &ViewportWidget::strokeDragged, model, &ViewportWidget::strokeDragged);
    connect(vp, &ViewportWidget::strokeMoved, model, &ViewportWidget::strokeMoved);
    connect(vp, &ViewportWidget::clicked, model, &ViewportWidget::clicked);
    connect(vp, &ViewportWidget::boxDragged, model, &ViewportWidget::boxDragged);
    connect(vp, &ViewportWidget::doubleClicked, model, &ViewportWidget::doubleClicked);
    connect(vp, &ViewportWidget::activated, this, &MainWindow::activateViewport);
    connect(vp, &ViewportWidget::pointDragged, this, &MainWindow::dragPoints);
    connect(vp, &ViewportWidget::gumballDragged, this, &MainWindow::dragGumball);
    connect(vp, &ViewportWidget::gumballClicked, this, &MainWindow::typeGumball);
    connect(vp, &ViewportWidget::dragToolDone, this, [this](ViewportWidget*) {
        for (auto* v : m_viewports) v->setDragTool(ViewportWidget::DragTool::None);
        if (m_runner.runningName() == "Zoom") m_runner.input(dn::Input::typed("DragDone"));  // Zoom's window dragged: it ends
    });
    vp->setPointDragTest([this](ViewportWidget* v, const QPointF& at) {
        if (m_runner.active() || !m_doc.anyPointsOn() || m_subdBoxMode) return false;
        return bool(dn::pickControlPoint(m_doc, v->projector(), ON_2dPoint(at.x(), at.y()), 6.0));
    });
    // Closed: out of the list before it goes.
    win->installEventFilter(new CloseWatcher(win, [this, vp, win] {
        const bool wasActive = activeViewport() == vp;
        m_viewports.removeAll(vp);
        m_floatingViews.removeAll(win);
        if (wasActive) activateViewport(m_viewports.value(1, m_viewports.value(0)));
    }));
    m_viewports << vp;
    m_floatingViews << win;
    // Beside the main window, where there is room (on the second screen when there is one).
    const QList<QScreen*> screens = QGuiApplication::screens();
    QScreen* other = nullptr;
    for (QScreen* s : screens)
        if (s != screen()) other = s;
    win->resize(640, 480);
    if (other) win->move(other->availableGeometry().center() - QPoint(320, 240));
    else win->move(geometry().topLeft() + QPoint(80, 80));
    win->show();
    activateViewport(vp);
    say(qtr("Floating viewport: %1. Close its window to remove it.", name));
}

bool MainWindow::runViewsWindowsCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed().toLower();
    const QString rest = text.section(u' ', 1).trimmed();
    if (name == u"newfloatingviewport") {
        QString proj = rest;
        if (proj.startsWith(QStringLiteral("Projection="), Qt::CaseInsensitive)) proj = proj.mid(11);
        newFloatingViewport(proj);
        return true;
    }
    if (name == u"exportbitmaps") {
        std::vector<dn::ViewBitmap> views;
        for (auto* v : m_viewports)
            if (v->viewBitmap()) views.push_back(*v->viewBitmap());
        const auto files = dn::documentBitmaps(m_doc, views);
        if (files.empty()) {
            say(qtr("ExportBitmaps: the model uses no pictures."));
            return true;
        }
        QString folder = unquoted(rest);
        if (folder.isEmpty())
            folder = QFileDialog::getExistingDirectory(this, qtr("Export Bitmaps to Folder"), m_path.isEmpty() ? QDir::homePath() : QFileInfo(m_path).path());
        if (folder.isEmpty()) return true;
        std::string why;
        const int n = dn::exportBitmaps(files, folder.toStdString(), &why);
        say(qtr("ExportBitmaps: %1 of %2 pictures copied to %3.", n, int(files.size()), folder));
        if (!why.empty()) say(qtr("Not found: %1", QString::fromStdString(why)));
        return true;
    }
    if (name == u"zoom1to1calibrate") {
        ViewportWidget* vp = activeViewport();
        const QScreen* sc = vp && vp->screen() ? vp->screen() : QGuiApplication::primaryScreen();
        const double system = sc && sc->physicalSize().width() > 0 ? sc->geometry().width() / sc->physicalSize().width() : 0;
        if (!(system > 0)) {
            say(qtr("Zoom1To1Calibrate: the screen does not say its size."));
            return true;
        }
        auto setCalibration = [this, sc](double perMm) {
            QSettings s;
            if (perMm > 0) s.setValue(settingsKeyForScreen(sc), perMm);
            else s.remove(settingsKeyForScreen(sc));
            ViewportWidget::setCalibratedPixelsPerMm(sc->name(), perMm);
            say(perMm > 0 ? qtr("Zoom1To1 calibrated for %1: %2 pixels per mm.", sc->name(), QString::number(perMm, 'f', 4))
                          : qtr("Zoom1To1 uses the system's screen size for %1 again.", sc->name()));
        };
        constexpr double drawn = 100;  // mm, by the system's own measure
        if (rest.compare(QStringLiteral("Reset"), Qt::CaseInsensitive) == 0) {
            setCalibration(0);
            return true;
        }
        bool ok = false;
        const double typed = rest.toDouble(&ok);
        if (ok) {
            setCalibration(dn::calibratedPixelsPerMm(system, drawn, typed));
            return true;
        }
        if (scriptDriven()) {  // card 39M2c: the window would wait for a person with a ruler
            const double now = ViewportWidget::calibratedPixelsPerMm(sc->name());
            say(qtr("Zoom1To1Calibrate: no window opened (it waits for a person to measure a line on the screen). "
                    "Type the measured length of its 100 mm line instead: Zoom1To1Calibrate 98.5, or Zoom1To1Calibrate Reset. "
                    "Now %1: %2.",
                    sc->name(), now > 0 ? qtr("calibrated, %1 pixels per mm", QString::number(now, 'f', 4))
                                        : qtr("the system's size, %1 pixels per mm", QString::number(system, 'f', 4))));
            return true;
        }
        QDialog dlg(this);
        dlg.setWindowTitle(qtr("Zoom 1:1 Calibrate"));
        auto* v = new QVBoxLayout(&dlg);
        v->addWidget(new QLabel(qtr("Measure this line on the screen with a ruler, then type its length."), &dlg));
        v->addWidget(new RulerLine(system * drawn, &dlg));
        auto* form = new QFormLayout;
        auto* measured = new QDoubleSpinBox(&dlg);
        measured->setRange(1, 10000);
        measured->setDecimals(1);
        measured->setSuffix(QStringLiteral(" mm"));
        const double now = ViewportWidget::calibratedPixelsPerMm(sc->name());
        measured->setValue(now > 0 ? drawn * system / now : drawn);
        form->addRow(qtr("Measured length:"), measured);
        v->addLayout(form);
        auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, &dlg);
        connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        connect(box->button(QDialogButtonBox::Reset), &QPushButton::clicked, &dlg, [&] {
            setCalibration(0);
            dlg.reject();
        });
        v->addWidget(box);
        if (dlg.exec() == QDialog::Accepted) setCalibration(dn::calibratedPixelsPerMm(system, drawn, measured->value()));
        return true;
    }
    if (name == u"commands") {
        if (!rest.isEmpty()) m_commandsPanel->setFilter(unquoted(rest));
        showViewsWindowsPanel(m_commandsPanel, rest.isEmpty());
        if (m_panels->currentWidget() == m_commandsPanel) m_commandsPanel->search()->setFocus();
        return true;
    }
    if (name == u"commandhelp" || name == u"help") {
        if (!m_helpPanel) {
            // Our own cards, built into the program (docs/commands/*.md).
            std::vector<dn::HelpCard> cards;
            QDirIterator it(QStringLiteral(":/docs/commands"), {QStringLiteral("*.md")}, QDir::Files);
            while (it.hasNext()) {
                const QString path = it.next();
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly)) continue;
                cards.push_back(dn::helpCardOf(QFileInfo(path).fileName().toStdString(), f.readAll().toStdString()));
            }
            std::sort(cards.begin(), cards.end(), [](const dn::HelpCard& a, const dn::HelpCard& b) { return a.file < b.file; });
            m_helpPanel = new CommandHelpPanel(std::move(cards),
                                               [](const QString& file) {
                                                   QFile f(QStringLiteral(":/docs/commands/") + file);
                                                   return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
                                               },
                                               m_panels);
            m_helpPanel->setObjectName(QStringLiteral("commandHelpPanel"));
            m_panels->addWidget(m_helpPanel);
        }
        const QString running = QString::fromStdString(m_runner.runningName());
        const QString which = !rest.isEmpty() ? unquoted(rest) : running;
        if (!which.isEmpty()) m_helpPanel->showCommand(which);
        else if (name == u"help") m_helpPanel->showIndex();
        showViewsWindowsPanel(m_helpPanel, false);
        return true;
    }
    if (name == u"systeminfo") {
        QStringList lines;
        lines << QStringLiteral("Sophicfire %1").arg(QCoreApplication::applicationVersion());
        lines << QStringLiteral("Qt %1 (built with %2)").arg(QString::fromLatin1(qVersion()), QStringLiteral(QT_VERSION_STR));
        lines << QStringLiteral("openNURBS %1").arg(ON::Version());
        lines << QStringLiteral("OCCT: %1").arg(dn::occtAvailable() ? QStringLiteral("yes") : QStringLiteral("no"));
        lines << QStringLiteral("System: %1 (%2, %3)").arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
        if (ViewportWidget* vp = activeViewport()) {
            vp->makeCurrent();
            if (QOpenGLContext* ctx = QOpenGLContext::currentContext()) {
                QOpenGLFunctions* f = ctx->functions();
                auto str = [f](GLenum e) { return QString::fromLatin1(reinterpret_cast<const char*>(f->glGetString(e))); };
                lines << QStringLiteral("OpenGL: %1, %2 (%3)").arg(str(GL_RENDERER), str(GL_VERSION), str(GL_VENDOR));
            }
            vp->doneCurrent();
        }
        for (const QScreen* s : QGuiApplication::screens()) {
            const double perMm = s->physicalSize().width() > 0 ? s->geometry().width() / s->physicalSize().width() : 0;
            const double cal = ViewportWidget::calibratedPixelsPerMm(s->name());
            lines << QStringLiteral("Screen %1: %2 x %3, scale %4, %5 x %6 mm, %7 px/mm%8")
                         .arg(s->name())
                         .arg(s->geometry().width())
                         .arg(s->geometry().height())
                         .arg(s->devicePixelRatio())
                         .arg(s->physicalSize().width(), 0, 'f', 0)
                         .arg(s->physicalSize().height(), 0, 'f', 0)
                         .arg(perMm, 0, 'f', 3)
                         .arg(cal > 0 ? QStringLiteral(" (calibrated %1)").arg(cal, 0, 'f', 3) : QString());
        }
        lines << QStringLiteral("Commands: %1 done, %2 partly, %3 planned, %4 not made")
                     .arg(m_reg.countWithStatus(CommandStatus::Done))
                     .arg(m_reg.countWithStatus(CommandStatus::Partial))
                     .arg(m_reg.countWithStatus(CommandStatus::Planned))
                     .arg(m_reg.countWithStatus(CommandStatus::Skip));
        lines << QStringLiteral("Model: %1, %2 objects, %3 layers")
                     .arg(m_path.isEmpty() ? QStringLiteral("(untitled)") : m_path)
                     .arg(m_doc.objects().size())
                     .arg(m_doc.layers().size());
        lines << QStringLiteral("Settings: %1").arg(QSettings().fileName());
        QDialog dlg(this);
        dlg.setWindowTitle(qtr("System Info"));
        auto* v = new QVBoxLayout(&dlg);
        auto* edit = new QPlainTextEdit(lines.join(u'\n'), &dlg);
        edit->setReadOnly(true);
        edit->setObjectName(QStringLiteral("systemInfoText"));
        v->addWidget(edit);
        auto* box = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
        auto* copy = box->addButton(qtr("Copy"), QDialogButtonBox::ActionRole);
        connect(copy, &QPushButton::clicked, &dlg, [lines] { QApplication::clipboard()->setText(lines.join(u'\n')); });
        connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        v->addWidget(box);
        dlg.resize(620, 360);
        for (const QString& l : lines) say(l);  // on the command line too, for scripts and the control channel
        // Card 39M2c: an AI client or a script has the lines above; the window would wait for a person.
        if (rest.compare(QStringLiteral("Quiet"), Qt::CaseInsensitive) != 0 && !scriptDriven()) dlg.exec();
        return true;
    }
    if (name == u"toolbar" || name == u"showtoolbar") {
        if (!m_toolTabs) return true;
        QStringList ids, labels;
        for (const QString& id : m_reg.layout().toolbarTabs)
            if (const Toolbar* tb = m_reg.toolbar(id)) ids << id, labels << qtr(tb->label);
        auto save = [this, ids] {
            QStringList hidden;
            for (int i = 0; i < ids.size() && i < m_toolTabs->count(); ++i)
                if (!m_toolTabs->isTabVisible(i)) hidden << ids[i];
            QSettings().setValue(QStringLiteral("toolbars/hidden"), hidden);
        };
        if (name == u"toolbar" && rest.isEmpty() && scriptDriven()) {  // card 39M2c: the checklist would wait for a person
            QStringList rows;
            for (int i = 0; i < ids.size(); ++i)
                rows << qtr("%1 (%2)", labels[i], i < m_toolTabs->count() && m_toolTabs->isTabVisible(i) ? qtr("shown") : qtr("hidden"));
            say(qtr("Toolbar: no window opened. Toolbars: %1. Show or hide one with Toolbar <name> Show|Hide|Toggle.", rows.join(QStringLiteral(", "))));
            return true;
        }
        if (name == u"toolbar" && rest.isEmpty()) {
            QList<bool> shown;
            for (int i = 0; i < ids.size(); ++i) shown << (i < m_toolTabs->count() && m_toolTabs->isTabVisible(i));
            showChecklist(qtr("Toolbars"), labels, shown, [this, save](int i, bool on) {
                if (i < m_toolTabs->count()) m_toolTabs->setTabVisible(i, on);
                save();
            });
            return true;
        }
        // ShowToolbar <name> [Show|Hide|Toggle] (Toolbar <name> too): the tab found by its name, shown and brought up.
        QString wanted = unquoted(rest), mode = QStringLiteral("show");
        for (const char* m : {"show", "hide", "toggle"})
            if (wanted.endsWith(QStringLiteral(" ") + QString::fromLatin1(m), Qt::CaseInsensitive)) {
                mode = QString::fromLatin1(m);
                wanted = wanted.left(wanted.size() - mode.size() - 1).trimmed();
            }
        auto plain = [](QString s) { return s.remove(u' ').remove(u'_').toLower(); };
        int found = -1;
        for (int i = 0; i < ids.size(); ++i)
            if (plain(ids[i]) == plain(wanted) || plain(ids[i]) == QStringLiteral("tb.") + plain(wanted) || plain(labels[i]) == plain(wanted) ||
                plain(m_reg.toolbar(ids[i])->label) == plain(wanted))
                found = i;
        if (found < 0 || found >= m_toolTabs->count()) {
            say(qtr("No toolbar \"%1\". Toolbars: %2", wanted, labels.join(QStringLiteral(", "))));
            return true;
        }
        const bool on = mode == u"show" || (mode == u"toggle" && !m_toolTabs->isTabVisible(found));
        m_toolTabs->setTabVisible(found, on);
        if (on) m_toolTabs->setCurrentIndex(found);
        save();
        say(on ? qtr("Toolbar %1 shown.", labels[found]) : qtr("Toolbar %1 hidden.", labels[found]));
        return true;
    }
    if (name == u"containers" && !rest.isEmpty()) {  // card 39A: one container by its name (Window > Containers)
        const auto t = dn::containerTarget(unquoted(rest).toStdString());
        if (!t) {
            QStringList names;
            for (const std::string& n : dn::containerNames()) names << QString::fromStdString(n);
            say(qtr("No container \"%1\". Containers: %2", unquoted(rest), names.join(QStringLiteral(", "))));
            return true;
        }
        const QString target = QString::fromStdString(t->target);
        QString shown;
        switch (t->kind) {
        case dn::ContainerTarget::Kind::Panel:
            if (target == u"commandhistory") runToolsFileCommand(QStringLiteral("CommandHistory")), shown = qtr("the Command History window");
            else if (target == u"help") runViewsWindowsCommand(QStringLiteral("Help")), shown = qtr("the Help panel");
            else if (target == u"namedviews") showPanel(2), shown = qtr("the Named Views panel");
            else if (target == u"selectionfilters") showSelectionFilterPanel(), shown = qtr("the Selection Filter panel");
            else showPanel(0), shown = qtr("the panels on the right (Layers)");
            break;
        case dn::ContainerTarget::Kind::Tab: {
            const int i = int(m_reg.layout().toolbarTabs.indexOf(target));
            if (i < 0 || !m_toolTabs || i >= m_toolTabs->count()) return true;
            m_toolTabs->setTabVisible(i, true);
            m_toolTabs->setCurrentIndex(i);
            const Toolbar* tb = m_reg.toolbar(target);
            shown = qtr("the %1 toolbar tab", tb ? qtrTab(tb->label) : target);
            break;
        }
        case dn::ContainerTarget::Kind::Sidebar: {
            const auto& tabs = m_reg.layout().sidebarTabs;
            for (int i = 0; i < tabs.size() && i < m_sideTabs.size(); ++i)
                if (tabs[i].toolbar == target) {
                    m_sideTabs[i]->click();
                    shown = qtr("the sidebar's %1 page", qtr(tabs[i].label));
                }
            break;
        }
        case dn::ContainerTarget::Kind::Flyout: {
            showFlyout(target);
            const Toolbar* tb = m_reg.toolbar(target);
            shown = qtr("the %1 toolbar", tb ? qtr(tb->label) : target);
            break;
        }
        }
        if (!shown.isEmpty())
            say(t->closest ? qtr("Containers, %1: Sophicfire has no such container; %2 shown, the closest it has.", unquoted(rest), shown)
                           : qtr("Containers, %1: %2 shown.", unquoted(rest), shown));
        return true;
    }
    if (name == u"containers") {
        if (!m_panelActions) return true;
        const QList<QAction*> actions = m_panelActions->actions();
        if (scriptDriven()) {  // card 39M2c: the checklist would wait for a person
            QStringList names, buttons;
            for (const std::string& n : dn::containerNames()) names << QString::fromStdString(n);
            for (QAction* a : actions) buttons << qtr("%1 (%2)", a->text().remove(u'&'), a->isVisible() ? qtr("shown") : qtr("hidden"));
            say(qtr("Containers: no window opened. Show one with Containers <name>: %1.", names.join(QStringLiteral(", "))));
            say(qtr("Panel buttons: %1.", buttons.join(QStringLiteral(", "))));
            return true;
        }
        QStringList labels;
        QList<bool> shown;
        for (QAction* a : actions) labels << a->text(), shown << a->isVisible();
        showChecklist(qtr("Panel Buttons"), labels, shown, [actions](int i, bool on) {
            if (i >= actions.size()) return;
            actions[i]->setVisible(on);
            QStringList hidden;
            for (QAction* a : actions)
                if (!a->isVisible()) hidden << a->text();
            QSettings().setValue(QStringLiteral("panels/hiddenButtons"), hidden);
        });
        return true;
    }
    if (name == u"macros") {
        if (!rest.isEmpty() && m_macrosPanel->run(unquoted(rest))) return true;  // "Macros <name>": runs it
        showViewsWindowsPanel(m_macrosPanel, true);
        return true;
    }
    if (name == u"macroeditor") {
        showViewsWindowsPanel(m_macroEditor, true);
        if (m_panels->currentWidget() == m_macroEditor) m_macroEditor->editor()->setFocus();
        return true;
    }
    if (name == u"fileexplorer") {
        if (!rest.isEmpty()) m_fileExplorer->setFolder(unquoted(rest));
        else if (!m_path.isEmpty() && m_panels->currentWidget() != m_fileExplorer) m_fileExplorer->setFolder(QFileInfo(m_path).path());
        showViewsWindowsPanel(m_fileExplorer, rest.isEmpty());
        return true;
    }
    if (name == u"boxedit") {
        m_boxEditSelection = m_doc.selected();
        m_boxEditPanel->refresh();
        showViewsWindowsPanel(m_boxEditPanel, true);
        return true;
    }
    // Batch 29B (docs/commands/mcp_ai_round3.md): MeshRepair is a command of its own (it reports on the command line,
    // for MCP too, and shows this panel through CommandContext::showPanel); RepairTools still opens the panel here.
    if (name == u"repairtools") {
        m_meshRepairPanel->recheck();
        m_boxEditSelection = m_doc.selected();
        showViewsWindowsPanel(m_meshRepairPanel, true);
        return true;
    }
    return false;
}

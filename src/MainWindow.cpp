// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MainWindow.h"
#include "RenderWindow.h"

#include "core/DimPoints.h"
#include "core/MaterialLibrary.h"
#include "StartupTrace.h"  // card 56D
#include "AboutDialog.h"  // card PROV
#ifdef DNURBS_HAS_SPARKLE
#include "UpdateCheck.h"  // card RELEASE
#endif
#include "core/Provenance.h"
#include "core/arch/OpeningAlign.h"  // card ALIGN
#include "core/Pattern.h"  // card 63A
#include "TraceryHandlesUi.h"  // card 47B
#include "core/TraceryDoc.h"   // card 47B: no gumball on a tracery curve
#include "TilePicker.h"  // batch 23 card F
#include "Language.h"
#include "SettingsDialog.h"
#include "ProgramOptions.h"  // card document_settings
#include "ControlServer.h"

#include "core/LayerNames.h"
#include "core/GridSnap.h"
#include "core/commands/FilletEdgeCommand.h"
#include "core/Cage.h"
#include "core/ClippingPlane.h"

#include "BlocksPanel.h"
#include "AnnotationStylesPanel.h"
#include "LayersPanel.h"
#include "LayerStatesDialog.h"
#include "core/SelectionFilter.h"
#include "core/SoftTransform.h"
#include "core/SubDMirrorEdit.h"
#include "MarkupPanel.h"
#include "NamedViewsPanel.h"
#include "NodeEditor.h"  // menu-bar Undo and clipboard keys while it is in front
#include "AnnotationTextDialog.h"
#include "SmoothDialog.h"
#include "ReduceDialog.h"
#include "QuadRemeshDialog.h"
#include "PropertiesPanel.h"
#include "SubDPanel.h"
#include "core/Annotation.h"
#include "TextObjectDialog.h"
#include "core/CommandMatch.h"
#include "core/Markup.h"
#include "core/Export.h"
#include "core/SceneExport.h"  // card 71A
#include "core/Import.h"
#include "core/DwgConvert.h"  // card DWG-A
#include "core/FileOps.h"
#include "DwgConverter.h"
#include "core/Skp.h"
#include <QPointer>
#include <thread>
#include <QDesktopServices>
#include <QPushButton>
#include <QScreen>
#include <QUrl>

#include "core/Clipboard.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <cstdio>

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCompleter>
#include <QAbstractItemView>
#include <QStringListModel>
#include <QCursor>
#include <QFileDialog>
#include <QImage>
#include <QBuffer>
#include <QFileInfo>
#include <QMessageBox>
#include <QFrame>
#include <QGuiApplication>
#include <QGridLayout>
#include <QHash>
#include <QActionGroup>
#include <QMenu>
#include <QVariant>
#include <QTimer>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QPainter>
#include <QPlainTextEdit>
#include <QFontDatabase>
#include <QDialog>
#include <QPushButton>
#include <QCheckBox>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QMimeData>
#include <QClipboard>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QToolBar>
#include "WrapToolRow.h"
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QStyledItemDelegate>

#include "CommandButton.h"
#include "core/Framing.h"
#include "PlaceholderIcon.h"
#include "core/TransformCPlane.h"
#include "core/Units.h"
#include "NodePointPickUi.h"
#include "StatusBarFit.h"
#include "ToolTabBar.h"
#include "ViewportWidget.h"
#include "DisplayPanel.h"  // docs/commands/display_modes_more.md
#include "core/commands/ViewCaptureCommand.h"
#include <QFileDialog>
#include <QImageWriter>
#include "core/Command.h"
#include "core/File3dm.h"
#include "core/ControlPoints.h"
#include "core/Sdf.h"
#include "core/commands/AxisNudgeCommands.h"
#include "core/Picking.h"
#include "core/SubDPicking.h"
#include "core/Callouts.h"
#include "core/CurveMath.h"
#include "core/SameGeometry.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/PointInput.h"
#include "core/Snap.h"

// WhereIs: a blinking red ring round a button, over everything in the window; gone after a few seconds or at a click.
class WhereRing : public QWidget {
public:
    explicit WhereRing(QWidget* window) : QWidget(window)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        hide();
        m_blink.setInterval(300);
        QObject::connect(&m_blink, &QTimer::timeout, this, [this] {
            m_on = !m_on;
            update();
        });
        m_end.setSingleShot(true);
        QObject::connect(&m_end, &QTimer::timeout, this, [this] { stop(); });
    }
    void ring(const QRect& target, bool right)
    {
        m_target = target;
        m_right = right;
        setGeometry(parentWidget()->rect());
        raise();
        show();
        m_on = true;
        m_blink.start();
        m_end.start(4000);
        qApp->installEventFilter(this);
        update();
    }
    void stop()
    {
        m_blink.stop();
        m_end.stop();
        qApp->removeEventFilter(this);
        hide();
    }

protected:
    bool eventFilter(QObject*, QEvent* e) override
    {
        if (e->type() == QEvent::MouseButtonPress) stop();
        return false;
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF c = QRectF(m_target).center();
        const double r = 0.5 * std::hypot(m_target.width(), m_target.height()) + 5;
        QColor red(220, 30, 30, m_on ? 255 : 110);
        p.setPen(QPen(QColor(255, 255, 255, m_on ? 200 : 80), 6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, r, r);
        p.setPen(QPen(red, 3));
        p.drawEllipse(c, r, r);
        if (m_right) {  // the command is the button's right click
            QFont f = font();
            f.setBold(true);
            p.setFont(f);
            const QString t = qtr("Right click");
            // Above the ring, clear of the buttons beside it.
            const double w = QFontMetricsF(f).horizontalAdvance(t) + 12;
            QRectF box(c.x() - w / 2, c.y() - r - 26, w, 22);
            if (box.top() < 2) box.moveTop(c.y() + r + 4);
            box.moveLeft(std::clamp(box.left(), 2.0, width() - w - 2));
            p.setPen(Qt::NoPen);
            p.setBrush(red);
            p.drawRoundedRect(box, 5, 5);
            p.setPen(Qt::white);
            p.drawText(box, Qt::AlignCenter, t);
        }
    }

private:
    QRect m_target;
    bool m_right = false, m_on = true;
    QTimer m_blink, m_end;
};

namespace {

// The command line's list: after each name, where its button or menu item is, small and grey.
class BriefDelegate : public QStyledItemDelegate {
public:
    BriefDelegate(std::function<QString(const QString&)> brief, QObject* parent) : QStyledItemDelegate(parent), m_brief(std::move(brief)) {}
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::paint(p, option, index);
        const QString b = m_brief(index.data().toString());
        if (b.isEmpty()) return;
        QFont f = option.font;
        f.setPointSizeF(f.pointSizeF() * 0.85);
        const int x = option.rect.left() + 8 + option.fontMetrics.horizontalAdvance(index.data().toString()) + 16;
        p->save();
        p->setFont(f);
        p->setPen(option.state & QStyle::State_Selected ? option.palette.highlightedText().color() : QColor(140, 140, 140));
        p->drawText(QRect(x, option.rect.top(), option.rect.right() - x, option.rect.height()), Qt::AlignVCenter | Qt::AlignLeft,
                    QFontMetrics(f).elidedText(b, Qt::ElideMiddle, option.rect.right() - x - 4));
        p->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QSize s = QStyledItemDelegate::sizeHint(option, index);
        const QString b = m_brief(index.data().toString());
        if (!b.isEmpty()) s.setWidth(s.width() + 24 + int(0.9 * option.fontMetrics.horizontalAdvance(b)));
        return s;
    }

private:
    std::function<QString(const QString&)> m_brief;
};

}  // namespace

namespace {

QIcon swatch(const QColor& c)
{
    QPixmap pm(12, 12);
    pm.fill(c);
    QPainter p(&pm);
    p.setPen(QColor(60, 60, 60));
    p.drawRect(0, 0, 11, 11);
    return QIcon(pm);
}

// The cursor's place for the status bar, whole in the label's fixed width: fewer decimals when the numbers are long.
QString coordsText(const ON_3dPoint& p, const QLabel* label)
{
    QString s;
    for (const auto& [format, digits] : std::initializer_list<std::pair<char, int>>{{'f', 2}, {'f', 0}, {'g', 4}}) {
        s = QStringLiteral("x %1  y %2  z %3").arg(p.x, 0, format, digits).arg(p.y, 0, format, digits).arg(p.z, 0, format, digits);
        if (label->fontMetrics().horizontalAdvance(s) <= label->width()) break;
    }
    return s;
}

QWidget* hline(QWidget* parent)
{
    auto* f = new QFrame(parent);
    f->setFrameShape(QFrame::HLine);
    f->setFrameShadow(QFrame::Sunken);
    return f;
}

dn::Projector projectorFor(const ViewportWidget* vp)
{
    // For picking and snapping: a point behind the Perspective camera has no place on screen (its
    // projection would land somewhere unrelated and make far-off clicks hit it).
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        if (vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);  // cut away by a clipping plane
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

}  // namespace

namespace {
QList<MainWindow*>& allWindows()
{
    static QList<MainWindow*> list;
    return list;
}
}  // namespace

const QList<MainWindow*>& MainWindow::windows() { return allWindows(); }

MainWindow* MainWindow::showing(const ViewportWidget* vp)
{
    const dn::Document* doc = vp ? vp->document() : nullptr;
    if (!doc) return nullptr;
    for (MainWindow* w : allWindows())
        if (&w->m_doc == doc) return w;
    return nullptr;
}

MainWindow::~MainWindow() { allWindows().removeAll(this); }

MainWindow::MainWindow(const Registry& registry, QWidget* parent) : QMainWindow(parent), m_reg(registry)
{
    dn::setDimensionStyleLookup([this](const ON_Annotation& a) { return &m_doc.effectiveDimStyle(a); });  // PointsOn's number
    setAcceptDrops(true);  // files dragged in from Finder (MainWindowDrop.cpp)
    // The lowest "Untitled" number no other window without a file uses.
    for (bool taken = true; taken; ++m_untitledNumber) {
        taken = false;
        for (const MainWindow* w : allWindows())
            if (w->m_path.isEmpty() && w->m_untitledNumber == m_untitledNumber) taken = true;
        if (!taken) break;
    }
    allWindows().append(this);
    setAttribute(Qt::WA_DeleteOnClose);
    setCurrentFile(QString());
    // The size and place the window had when last closed (the user, 2026-11-14: it always opened at one fixed size); the
    // first window only, so a new one does not land exactly on top of it. 1400 × 980 the first time.
    resize(1400, 980);
    if (allWindows().size() == 1) {
        const QByteArray g = QSettings().value(QStringLiteral("window/geometry")).toByteArray();
        if (!g.isEmpty()) restoreGeometry(g);
    }
    // Never taller or wider than the screen: its edges could not be reached.
    if (const QScreen* s = screen(); s && !isFullScreen()) {
        const QRect free = s->availableGeometry();
        const QSize most(free.width(), free.height() - 28);  // the title bar
        if (width() > most.width() || height() > most.height()) {
            resize(size().boundedTo(most));
            move(std::max(free.left(), std::min(x(), free.right() - width())), free.top());
        }
    }
    const QSize wanted = size();  // the set-up below must not leave the window larger (its end puts it back)
    loadSubDView();  // the SubD display and the SubD panel's options (docs/commands/subd_panel_display.md)

    auto* central = new QWidget(this);
    auto* outer = new QVBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    dn::startupMark("window: settings read");
    outer->addWidget(buildToolbarArea());
    dn::startupMark("window: toolbars");

    auto* middle = new QSplitter(Qt::Horizontal, central);
    middle->addWidget(buildSidebar());
    dn::startupMark("window: sidebar");
    middle->addWidget(buildViewports());
    dn::startupMark("window: viewports");
    middle->addWidget(buildLayersPanel());
    dn::startupMark("window: panels");
    middle->setStretchFactor(0, 0);
    middle->setStretchFactor(1, 1);
    middle->setStretchFactor(2, 0);
    middle->setSizes({middle->widget(0)->minimumWidth() + 6, 1010, 314});
    loadSnapSettings();
    outer->addWidget(middle, 1);
    outer->addWidget(buildOsnapBar());
    outer->addWidget(buildCommandArea());
    setCentralWidget(central);
    dn::startupMark("window: snaps, command line");

    buildMenus();
    dn::startupMark("window: menus");
    buildStatusBar();
    dn::startupMark("window: status bar");
    installBlockAndFilterHooks();  // blocks and the selection filter (docs/commands/blocks.md, select_more.md)
    subdModeChanged();  // the pick mode the saved filter means (docs/commands/subd_keys_modes.md)
    addSubDHelp();      // Help > SubD Shortcuts
    installSymmetryHooks();  // symmetry editing and SubDRelax (docs/commands/subd_symmetry_edit.md)
    installSoftLassoHooks();  // the Soft switch, lasso and brush (docs/commands/soft_transform.md, select_lasso_brush.md)
    installShadowHooks();     // sun shadows (docs/commands/shadows.md)
    installSketchHooks();     // the Sketch switch, its keys, drawing's inference (docs/commands/sketch_menu_mode.md)
    installUVNHooks();        // MoveUVN's window, NudgeUVN's keys (docs/commands/transform_uvn_more.md)
    installToolsFileHooks();  // CommandHistory, ReadCommandFile, Reset, Repeat's mark (docs/commands/tools_files.md)
    installPausedForAi();     // card PAUSEAI: the runner's start guard (MainWindowPausedAi.cpp)
    installActionLog();       // card 71D: every action as a command line (MainWindowActions.cpp)
    installNamedPanelHooks();  // Named Selections ... Notifications panels, window layouts (docs/commands/panels_named.md)
    installHistoryHooks();    // Record History, history's messages and live updates (docs/commands/history.md)
    installLayoutHooks();     // page layouts: page view, details, tabs, Layouts panel (docs/commands/layouts_details.md)
    installUndoEditHooks();   // SetRedrawOff, DragMode's button, PasteChangeToCurrentLayer (docs/commands/undo_edit_more.md)
    installSettingsHooks();   // DocumentProperties, Options, autosave (docs/commands/document_settings.md)
    installFilesPrintHooks(); // templates' folder (docs/commands/files_print.md)
    installDrawingHooks();    // batch 57: sheets as pictures (ExportSheets .png), pictures on sheets
    dn::startupMark("window: hooks (blocks ... files)");
    addSculptPanel();  // after every other panel with a button, before the hidden ones are hidden (docs/commands/sculpt.md)
    installViewsWindowsHooks();  // background bitmaps, help, macros, BoxEdit, MeshRepair ... (docs/commands/views_windows.md)
    dn::startupMark("window: views and windows hooks");
    installScriptingHooks();  // Script Editor, Hyperlink's Open ... (docs/commands/scripting_extensions.md)
    dn::startupMark("window: scripting hooks");
    installNodesHooks();      // NodeEditor's command nodes (docs/commands/nodes.md)
    dn::startupMark("window: node hooks");
    installPluginsHooks();    // plugins people install (docs/commands/plugins.md)
    dn::startupMark("window: plugins");
    installAdjustLastHooks();  // card 71C: the panel that adjusts the step just done (MainWindowAdjustLast.cpp)
    installLiveExport();       // card 71B: the live sync folder's status line and timer (MainWindowExport.cpp)
    installGenerators();       // card CODEGEN: code generators kept in the model (MainWindowGenerators.cpp)
    installNodeTools();        // card 71F: node graphs saved as tools, read from the settings folder (MainWindowNodeTools.cpp)
    installStatusFit();        // card 77S: the status bar in a narrower window (StatusBarFit.h), once all of it is there
    dn::startupMark("window: adjust panel, live export, node tools");

    m_runner.onMessage([this](const std::string& line) { say(QString::fromStdString(line)); });
    m_runner.onFinished([this](const std::string& name) {
        if (name == "ZoomSelected") zoomToSelection(false);
        if (name == "ZoomAllSelected") zoomToSelection(true);
        if (name == "Export") exportSelected();
        if (name == "ExportWithOrigin") exportWithOriginFinished();  // its file window (docs/commands/files_print.md)
        if (name == "SubDApplyLevel" || name == "SubDDisplayToggle") subdViewChanged();  // the level is Auto again (docs/commands/subd_panel_display.md)
        toolsFileCommandEnded(true);  // a command file playing goes on (docs/commands/tools_files.md)
        undoEditCommandEnded(name);   // SetRedrawOff comes back on (docs/commands/undo_edit_more.md)
        balloonLabReturned();         // BalloonLab's Convert undone: the lab opens again (docs/commands/balloon.md)
    });
    m_runner.onPromptChanged([this] {
        // A Sculpt stroke under way: its prompt stays the same from press to release, and what follows the prompt (its line
        // laid out, every toolbar button looked at, the panels, the gumball) took most of each mouse move (the user,
        // 2026-12-22: sculpting stuttered). All of it runs at the release.
        if (m_sculptDragging && m_runner.active() && m_runner.prompt().sculpt) return;
        oneShotPromptChanged();  // card osnap_oneshot
        calloutCommandPrompt();  // card 39I: Callout's text typed where its bubble goes
        syncCalloutsPanel();     // card 39I2: the Callouts panel follows the command (kind, scope, step)
        updatePrompt();
        updateStrokeTool();  // Lasso, SelBrush: the next drag draws a stroke (docs/commands/select_lasso_brush.md)
        updateSketchPalette();  // SketchPaint's colours (docs/commands/sketch_groups_paint.md)
        updateRunningButtons();
        updateRepeatBadge();  // Repeat on or off (docs/commands/tools_files.md)
        updateSculptPanel();  // batch 18, sculpt card: the Sculpt panel follows the command
        updateSculptView();   // card SCULPT-AI-P: one view fills the area while sculpting
        updateVoxelPanel();   // batch 18, voxel card: the Voxel panel while VoxelEdit edits (docs/commands/voxel.md)
        updateBalloonPanel();  // batch 18, balloon card: the Balloon panel while a balloon command runs
        updateDrawCutPanel();  // card DCUT-3: the DrawCut panel while DrawCut runs
        updateGrowthPanel();  // batch 18, differential_growth card: DiffGrowth's panel while it runs
        updateFoldedShellPanel();  // batch 18, folded_shell card: its panel while FoldedShell runs
        updateGenerativePanel();  // Prompt::panel: a Generative command's sliders (EqualDistance ...)
        updateSdfPanel();  // batch 23, sdf card: the SDF panel while SDFEdit (card SDFR-2: any SDF command) runs (docs/commands/sdf.md)
        updateGumball();
        updateGumballSoon();  // and again once the command has settled
        if (!m_runner.active()) {
            transformCPlaneDocChanged();  // batch 19: a selection made by a command (AutoAlignCPlane)
            m_readout->setText(QString());
            for (auto* v : m_viewports) {
                v->setPreview({});
                v->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
            }
        } else if (const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint); !pv.empty()) {
            // A preview that needs no cursor (e.g. Loft's surface) shows at once, without moving the mouse.
            for (auto* v : m_viewports) v->setPreview(pv);
        }
    });
    // Card 60C: a change counts as an AI client's while a request through MCP is answered, a plan runs, or a command the
    // AI started is still going (what expected_revision's refusal says changed).
    // Card 77K: by the source of the request, not the window's state: a running command counts as whoever started it
    // (an MCP request, a plan or run_script's Python: the AI client; anything else: the user), else the request now.
    m_doc.setChangeByAi([this] { return m_runner.active() ? m_runByAi : aiOrigin(); });
    m_doc.setChangedCallback([this] {
        // Card SCULPT-AI-P: while a Sculpt stroke is dragged only the view it is in follows each move (paintHeld).
        for (auto* v : m_viewports)
            if (!paintHeld(v)) v->update();
        // And nothing else until the button comes up: the panels, the gumball, the layouts and the rest below are brought
        // up to date by the change the stroke's end makes (they asked every view to paint again at each move).
        if (m_sculptDragging && m_runner.active() && m_runner.prompt().sculpt) return;
        // While a file is read every object added is a change: the layer and block panels (block thumbnails are
        // drawn for every block) are refreshed once when the reading ends, not per object (a DWG with many blocks
        // hung for minutes).
        if (m_loading) m_loadRefreshDue = true;
        else if (m_layersPanel) m_layersPanel->refresh();
        if (m_layerStates && m_layerStates->isVisible()) m_layerStates->refresh();
        if (m_propertiesPanel && m_panels && m_panels->currentIndex() == 1) m_propertiesPanel->refresh();
        generatorSlidersDocChanged();  // card GENSLIDER: the Generator Sliders panel follows the selection
        if (m_namedViewsPanel) m_namedViewsPanel->refresh();
        if (m_namedCPlanesPanel) m_namedCPlanesPanel->refresh();
        if (!m_loading) refreshBlocks();
        if (!m_loading) updateSdfPanel();  // card SDFR-2: an SDF object made or selected brings the SDF panel forward
        refreshSoftMarks();  // the soft transform's reach round the picked points (docs/commands/soft_transform.md)
        if (m_stylesPanel && m_panels && m_panels->currentWidget() == m_stylesPanel) m_stylesPanel->refresh();
        if (m_subdPanel && m_panels && m_panels->currentWidget() == m_subdPanel) m_subdPanel->refresh();
        if (!m_loading) traceryPanelDocChanged();  // the Tracery panel, when it is the page shown (once after a burst of changes)
        if (!m_loading) refreshNamedPanels();  // docs/commands/panels_named.md (card PERF-DWG: once after a file is read)
        updateLayerStatus();
        updateUnitsStatus();
        transformCPlaneDocChanged();  // batch 19: MPlane follows its object, AutoAlignCPlane the selection
        updateGumball();
        updateGumballSoon();  // and again after any command settles
        syncLayouts();  // page layouts: tabs, the page shown, its details (docs/commands/layouts_details.md)
        documentSettingsChanged();  // card document_settings: display mesh precision, autosave due
        archStylesDocChanged();  // card 49F: the document's own styles (before the nodes compute)
        nodesDocChanged();  // Pick from Model nodes follow their objects (docs/commands/nodes.md)
        syncCalloutsPanel();  // card 39I2: the Callouts panel (callout.md §9)
        scheduleDocChanged();  // card 51B: the Schedule panel worked out again
        drawCutPanelDocChanged();  // card DCUT-3: the selected cutter's values
        designOptionsDocChanged();  // card 51C: the Design Options panel and the comparison window
        materialsDocChanged();  // card THREE-MAT2: the Materials panel follows the selection
        if (!m_loading) balloonPanelDocChanged();  // the Balloon panel's start button follows the selection
        diagramViewsDocChanged();  // card 51D: live diagram views, drawn again a second after the last change
        structureDocChanged();  // card 52C: structure layouts follow their form (after a second)
        storyboardDocChanged();  // card 39X2: the storyboard window follows the file
        memoryDocChanged();  // card MEM1: the caches of objects gone let go a moment later
        undoDropCheck();  // card UNDO1: old undo steps dropped for the memory cap
        actionsDocChanged();  // card 71D: panel edits recorded as command lines
        if (m_traceryHandles) QMetaObject::invokeMethod(this, [this] { if (m_traceryHandles) m_traceryHandles->refresh(); }, Qt::QueuedConnection);  // card 47B
        if (m_fieldHandles) QMetaObject::invokeMethod(this, [this] { fieldHandlesDocChanged(); }, Qt::QueuedConnection);  // card 62D
        if (!m_loading) setWindowModified(true);
    });
    QTimer::singleShot(0, this, [this] { archStylesStartup(); });  // card 49F: the user's saved styles (settings folder)
    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WindowShortcut);
    connect(esc, &QShortcut::activated, this, [this] {
        // What was typed goes too, whatever Esc then cancels (修正 2026-11-24, the user: the text stayed and went into the
        // next command).
        if (m_prompt && !m_prompt->text().isEmpty()) {
            if (m_matcher) m_matcher->popup()->hide();
            m_prompt->clear();
            m_typed.clear();
        }
        if (m_where.active) {
            endWhereIs();
            return;
        }
        if (m_pointPick.active) {  // card 44G
            endPointPick(false);
            return;
        }
        if (m_markup) {  // Esc while marking up: a text being typed first, then the panel
            if (!m_markup->escape()) closeMarkup();
            return;
        }
        for (auto* v : m_viewports)
            if (v->gumballDragging()) {
                v->cancelGumballDrag();  // Esc during a gumball drag puts things back
                return;
            }
        // A view command waiting for a drag (Zoom Window, Pan ...): given up.
        if (!m_viewports.isEmpty() && m_viewports.front()->dragTool() != ViewportWidget::DragTool::None) {
            for (auto* v : m_viewports) v->setDragTool(ViewportWidget::DragTool::None);
            say(qtr("View command cancelled."));
            return;
        }
        if (oneShotEscape()) return;  // card osnap_oneshot: the one-shot snaps go first, the command goes on
        if (m_runner.active()) m_runner.escapeKey();  // card OPT-CLICK: a value prompt goes back to the command's
        else if (sketchEscape()) return;  // Sketch parts dropped, or the group being edited closed
        else if (m_doc.anyPointsOn()) m_doc.allPointsOff();  // shown control points are turned off first
        else {
            m_doc.clearSelection();  // Esc with no command running drops the selection
            clearPickedParts();      // card 39B2: and the picked SubD parts and control points (the gumball and the dots went on showing)
        }
    });
    // Control points on / off: F10 / F11 (on a Mac keyboard with Fn), and Option-Cmd-P / Option-Shift-Cmd-P
    // (Qt names the Command key Ctrl on macOS).
    for (const auto& [keys, action] : {std::pair{QKeySequence(Qt::Key_F10), "edit.points_on"},
                                       std::pair{QKeySequence(QStringLiteral("Alt+Ctrl+P")), "edit.points_on"},
                                       std::pair{QKeySequence(Qt::Key_F11), "edit.points_off"},
                                       std::pair{QKeySequence(QStringLiteral("Alt+Shift+Ctrl+P")), "edit.points_off"}}) {
        auto* sc = new QShortcut(keys, this);
        sc->setContext(Qt::WindowShortcut);
        const QString id = QString::fromLatin1(action);
        connect(sc, &QShortcut::activated, this, [this, id] { runAction(id); });
    }
    // Delete and Backspace delete the selection when nothing is being typed (see eventFilter).
    for (Qt::Key key : {Qt::Key_Backspace, Qt::Key_Delete}) {
        auto* del = new QShortcut(QKeySequence(key), this);
        del->setContext(Qt::WindowShortcut);
        connect(del, &QShortcut::activated, this, [this] {
            // Knife (docs/commands/knife.md): Backspace takes the last point back.
            if (m_runner.active() && !m_runner.prompt().backspaceTyped.empty()) {
                m_runner.typed(m_runner.prompt().backspaceTyped);
                replayHover();
                return;
            }
            if (m_runner.active() || m_markup) return;
            if (sketchDelete()) return;  // Sketch faces and edges picked on their own
            if (!m_doc.selected().empty() || m_doc.hasSelectedPoints()) m_runner.start("Delete");
        });
    }
    auto* markup = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")), this);  // Cmd-Shift-M on a Mac
    markup->setContext(Qt::WindowShortcut);
    connect(markup, &QShortcut::activated, this, &MainWindow::startMarkup);
    updatePrompt();

    // Some panels stand open for a moment while they are made, and the window grew to hold them (811 high in a window of 700,
    // its command line under the screen's edge). Back to the size it should have, now and once it is laid out on the screen.
    const auto back = [this, wanted] {
        if (!isMaximized() && !isFullScreen() && (width() > wanted.width() || height() > wanted.height())) resize(wanted);
    };
    if (layout()) layout()->activate();
    back();
    QTimer::singleShot(0, this, back);

    // The startup line counting the commands done is gone (the user, 2026-11-24: all done, not needed).
    dn::startupMark("window: the rest of its set-up");
}

// ---------------------------------------------------------------- menus

void MainWindow::buildMenus()
{
    QMenu* appRoleHost = nullptr;  // About / Settings / Quit are moved into the macOS app menu by Qt
    for (const QString& id : m_reg.layout().menubar) {
        const Menu* def = m_reg.menu(id);
        if (!def) continue;
        if (id == u"menu.rhino_8") continue;  // filled below, once the File menu exists
        QMenu* m = menuBar()->addMenu(qtrMenu(def->label));  // card 77G: the Window menu is 窗口, not the building option's 窗型
        if (!appRoleHost) appRoleHost = m;
        fillMenu(m, *def, appRoleHost);
        if (def->label == u"Help") {  // DNURBS's own: where a command's button is (docs/commands/where_is.md)
            m->addSeparator();
            m->addAction(qtr("Where Is a Command..."), this, [this] { startWhereIs(QString()); });
#ifdef DNURBS_HAS_SPARKLE
            if (dn::update::configured()) {  // card RELEASE (docs/commands/release.md, "Sparkle")
                m->addSeparator();
                m->addAction(qtr("Check for Updates..."), this, [] { dn::update::checkNow(); });
                QAction* daily = m->addAction(qtr("Check for Updates Automatically"));
                daily->setCheckable(true);
                connect(daily, &QAction::triggered, this, [](bool on) { dn::update::setAutomaticChecks(on); });
                connect(m, &QMenu::aboutToShow, daily, [daily] { daily->setChecked(dn::update::automaticChecks()); });
            }
#endif
        }
        if (id == u"menu.view") {  // DNURBS's own: AI render (docs/commands/ai_render.md)
            m->addSeparator();
            m->addAction(qtr("AI Render..."), this, [this] { startAiRender(); })->setToolTip(qtr("A clean picture of the view and a prompt, for an AI to render"));
            setupCallouts(m);  // card 39I (docs/commands/callout.md): Callouts shown or hidden, done ones deleted
            setupStoryboard(m);  // card 39X2: the modeling-strategy storyboard window
        }
        if (id == u"menu.tools") {  // DNURBS's own: the control channel (docs/commands/control_channel.md)
            m->addSeparator();
            m_aiAction = m->addAction(qtr("Allow AI Control"));
            m_aiAction->setCheckable(true);
            m_aiAction->setToolTip(qtr("Lets an AI client on this computer (through MCP or tools/dnurbs_ctl.py) see and work this window"));
            connect(m_aiAction, &QAction::toggled, this, &MainWindow::setAiControl);
            addMcpMenu(m);  // docs/commands/mcp.md
        }
    }
    if (const Menu* app = m_reg.menu(QStringLiteral("menu.rhino_8")); app && appRoleHost)
        fillMenu(appRoleHost, *app, appRoleHost);
    addScheduleMenu();  // card 51B: Window > Panels > Schedule
    addDesignOptionsMenu();  // card 51C: Window > Panels > Design Options
    addMaterialsMenu();  // card THREE-MAT2: Window > Panels > Materials
}


// File > Open Recent (2026-11-22, the user: "open recent 没有记录"): the files opened or saved last, newest first.
namespace recent {
constexpr int kMost = 12;
const QString kKey = QStringLiteral("files/recent");
QStringList files()
{
    QStringList out;
    for (const QString& f : QSettings().value(kKey).toStringList())
        if (!f.isEmpty() && !out.contains(f)) out << f;
    return out;
}
void add(const QString& path)
{
    if (path.isEmpty()) return;
    const QString full = QFileInfo(path).absoluteFilePath();
    QStringList l = files();
    l.removeAll(full);
    l.prepend(full);
    while (l.size() > kMost) l.removeLast();
    QSettings().setValue(kKey, l);
}
void clear() { QSettings().remove(kKey); }
}  // namespace recent

void MainWindow::fillMenu(QMenu* menu, const Menu& def, QMenu* appRoleHost)
{
    m_menus.insert(def.id, menu);
    bool pendingSeparator = false;
    auto flushSeparator = [&] {
        if (pendingSeparator && !menu->isEmpty()) menu->addSeparator();
        pendingSeparator = false;
    };
    // A plain '&' in a label ("Pattern & Cloth", "Windows & Doors") is shown as written, not taken as a mnemonic.
    auto label = [](const QString& l) { return qtrMenu(l).replace(QLatin1Char('&'), QStringLiteral("&&")); };  // card 77G: qtrMenu
    for (const MenuItem& item : def.items) {
        switch (item.kind) {
        case MenuItem::Separator:
            pendingSeparator = true;
            break;
        case MenuItem::Submenu: {
            flushSeparator();
            QMenu* sub = menu->addMenu(label(item.label));
            sub->menuAction()->setMenuRole(QAction::NoRole);  // as the command items below: Sketch > Setting Out took Settings' place
            if (item.target == u"menu.file_open_recent") {
                // Filled each time it opens: the recent files (missing ones greyed), then Clear Menu.
                connect(sub, &QMenu::aboutToShow, this, [this, sub] {
                    sub->clear();
                    const QStringList files = recent::files();
                    if (files.isEmpty()) sub->addAction(qtr("No recent files"))->setEnabled(false);
                    for (const QString& f : files) {
                        QAction* a = sub->addAction(QFileInfo(f).fileName(), this, [this, f] {
                            if (m_runner.active()) m_runner.input(dn::Input::escape());
                            if (maybeSave()) openFile(f);
                        });
                        a->setToolTip(f);
                        a->setStatusTip(f);
                        a->setMenuRole(QAction::NoRole);
                        a->setEnabled(QFileInfo::exists(f));
                    }
                    sub->addSeparator();
                    QAction* c = sub->addAction(qtr("Clear Menu"), this, [] { recent::clear(); });
                    c->setMenuRole(QAction::NoRole);
                    c->setEnabled(!files.isEmpty());
                });
                sub->addAction(qtr("No recent files"))->setEnabled(false);  // until it is first opened
            } else if (const Menu* sd = m_reg.menu(item.target); sd && !sd->items.isEmpty()) {
                fillMenu(sub, *sd, appRoleHost);
            } else {
                sub->addAction(qtr("(Not available yet)"))->setEnabled(false);
            }
            break;
        }
        case MenuItem::CommandItem: {
            flushSeparator();
            const QString actionId = item.target;
            // New Using Template... (docs/commands/files_print.md): New's item with the templates to choose from.
            const bool usingTemplate = actionId == u"file.new" && item.label.contains(QStringLiteral("Template"));
            QAction* act = usingTemplate ? menu->addAction(label(item.label), this, [this] { runFilesPrintCommand(QStringLiteral("NewUsingTemplate")); })
                                         : menu->addAction(label(item.label), this, [this, actionId] { runAction(actionId); });
            // No macOS role from its text: Qt otherwise moves an item named like "Settings..." (File > Settings..., the
            // document's) into the DNURBS menu in place of the program's Settings (the user, 2026-11-17: Settings not found;
            // it was Sketch > Setting Out, a submenu, shown in the DNURBS menu as "Settings...").
            act->setMenuRole(QAction::NoRole);
            if (actionId == u"edit.undo") act->setShortcut(QKeySequence::Undo);
            if (actionId == u"file.new" && !usingTemplate) act->setShortcut(QKeySequence::New);
            if (actionId == u"file.print") act->setShortcut(QKeySequence::Print);  // Cmd+P (docs/commands/files_print.md)
            if (actionId == u"file.open") act->setShortcut(QKeySequence::Open);
            if (actionId == u"file.save") act->setShortcut(QKeySequence::Save);
            if (actionId == u"file.save_as") act->setShortcut(QKeySequence::SaveAs);
            // Redo: the Mac's Shift+Cmd+Z, and Cmd+Y as on Windows (what Rhino users often press).
            if (actionId == u"edit.redo") act->setShortcuts({QKeySequence::Redo, QKeySequence(QStringLiteral("Ctrl+Y"))});
            if (actionId == u"edit.cut") act->setShortcut(QKeySequence::Cut);
            if (actionId == u"edit.copy_to_clipboard") act->setShortcut(QKeySequence::Copy);
            if (actionId == u"edit.paste") act->setShortcut(QKeySequence::Paste);
            // Cmd+A: all objects (修正 2026-11-24, the user: Cmd+A selected nothing). With text in the command line,
            // Cmd+A still selects that text (the empty-line rule in eventFilter lets the menu have it).
            if (actionId == u"edit.sel_all") act->setShortcut(QKeySequence::SelectAll);
            break;
        }
        case MenuItem::Dynamic:
            flushSeparator();
            if (item.target == u"window_list") {
                // The open windows, listed when the menu opens.
                m_windowMenu = menu;
                connect(menu, &QMenu::aboutToShow, this, &MainWindow::fillWindowList);
            } else {
                menu->addAction(qtr("(Listed at run time)"))->setEnabled(false);
            }
            break;
        case MenuItem::System: {
            // macOS provides most of these; only the roles Qt can place are created here.
            QAction* a = nullptr;
            if (item.target == u"about") {
                // Card PROV (docs/legal/provenance.md): the About window, from the app menu (macOS's About role) and from
                // Help (an item of its own there, as Qt moves a role's item out of its menu).
                auto showAbout = [this] {
                    auto* d = findChild<AboutDialog*>();
                    if (!d) d = new AboutDialog(this);
                    d->show();
                    d->raise();
                    d->activateWindow();
                };
                if (menu != appRoleHost) {
                    flushSeparator();
                    QAction* h = menu->addAction(qtr("About Sophicfire"), this, showAbout);
                    h->setMenuRole(QAction::NoRole);
                    h->setObjectName(QStringLiteral("helpAbout"));
                    break;
                }
                a = new QAction(qtr("About Sophicfire"), this);
                a->setMenuRole(QAction::AboutRole);
                connect(a, &QAction::triggered, this, showAbout);
            } else if (item.target == u"preferences") {
                a = new QAction(qtr("Settings..."), this);
                a->setMenuRole(QAction::PreferencesRole);
                connect(a, &QAction::triggered, this, [this] { runSettingsCommand(QStringLiteral("Options")); });
            } else if (item.target == u"quit") {
                a = new QAction(qtr("Quit Sophicfire"), this);
                a->setMenuRole(QAction::QuitRole);
                a->setShortcut(QKeySequence::Quit);
                // Every window is asked to close (each asks about its unsaved changes); one saying
                // Cancel stops it, and the program quits when the last window has closed.
                connect(a, &QAction::triggered, qApp, &QApplication::closeAllWindows);
            } else if (item.target == u"minimize") {
                flushSeparator();
                a = menu->addAction(qtr(item.label), this, &QWidget::showMinimized);
                a->setShortcut(QKeySequence(QStringLiteral("Ctrl+M")));
                a = nullptr;
            } else if (item.target == u"zoom_window") {
                flushSeparator();
                menu->addAction(qtr(item.label), this, [this] { isMaximized() ? showNormal() : showMaximized(); });
            }
            if (a && appRoleHost) appRoleHost->addAction(a);
            break;
        }
        }
    }
}

// ---------------------------------------------------------------- toolbars

QWidget* MainWindow::buildToolbarRow(const Toolbar& tb)
{
    // A row that wraps (WrapToolRow.h): buttons that don't fit go on to a second line instead of behind a ">>".
    auto* bar = new WrapRow(qtr(tb.label));
    for (const ToolButtonDef& def : tb.buttons) {
        if (def.separatorBefore && !bar->isEmpty()) bar->addSeparator();
        auto* b = new CommandButton(m_reg, def, bar);
        connect(b, &CommandButton::actionRequested, this, &MainWindow::runAction);
        connect(b, &CommandButton::flyoutRequested, this, &MainWindow::showFlyout);
        bar->addWidget(b);
        m_rootButtons[tb.id].push_back(b);
    }
    // Markup is on the bar of DNURBS's own tools under the viewports (no longer also at the end of Standard; the user,
    // 2026-11-14: not needed there).
    if (tb.id == u"tb.subd_tools") addDongSubDRow(bar);  // DONG SubD (docs/commands/subd_keys_modes.md)
    return bar;
}

QWidget* MainWindow::buildToolbarArea()
{
    auto* area = new QWidget(this);
    auto* v = new QVBoxLayout(area);
    v->setContentsMargins(6, 2, 6, 0);
    v->setSpacing(0);

    auto* tabs = new ToolTabBar(area);  // card 77S: whole names, closer together in a narrower window, then scrolled
    m_toolTabs = tabs;
    tabs->setDrawBase(false);
    tabs->setDocumentMode(true);
    auto* rows = new CurrentPageStack(area);  // as tall as the shown tab's row (one or two lines)
    m_toolRows = rows;  // card 71F: the Node Tools tab is added later
    for (const QString& id : m_reg.layout().toolbarTabs) {
        const Toolbar* tb = m_reg.toolbar(id);
        if (!tb) continue;
        tabs->addTab(qtrTab(tb->label));
        rows->addWidget(buildToolbarRow(*tb));
    }
    connect(tabs, &QTabBar::currentChanged, rows, &QStackedWidget::setCurrentIndex);  // the stack then fits its height

    auto* head = new QHBoxLayout;
    head->addWidget(tabs, 1);
    auto* gear = new QToolButton(area);
    gear->setText(QStringLiteral("⚙"));
    gear->setAutoRaise(true);
    gear->setToolTip(qtr("Customize toolbar container: not done yet"));
    head->addWidget(gear);
    v->addLayout(head);
    v->addWidget(rows);
    v->addWidget(hline(area));
    return area;
}

QWidget* MainWindow::buildSidebar()
{
    auto* side = new QWidget(this);
    // Where the scroll bar takes room of its own (Windows, Linux; on the Mac it lies over the tools), that room is added.
    int more = 0;
#ifndef Q_OS_MACOS
    more = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
#endif
    side->setMinimumWidth(70 + more);
    side->setMaximumWidth(110 + more);
    auto* v = new QVBoxLayout(side);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(2);

    auto* head = new QHBoxLayout;
    head->setSpacing(0);  // the page buttons touch: one switch
    auto* pages = new QStackedWidget(side);
    const auto& tabs = m_reg.layout().sidebarTabs;
    for (int i = 0; i < tabs.size(); ++i) {
        const Toolbar* tb = m_reg.toolbar(tabs[i].toolbar);
        auto* tabButton = new QToolButton(side);
        // The pages as a two-part switch with short words, so they do not read as tools (the user, 2026-11-14/15: the
        // "Ma" / "SDS" letters looked unfinished; pictures looked too much like the tools below them).
        const QString word = tabs[i].toolbar == u"tb.main" ? QStringLiteral("Main")
                             : tabs[i].toolbar.startsWith(u"tb.sub_d") ? QStringLiteral("SubD") : tabs[i].label.section(u' ', 0, 0);
        tabButton->setText(word);
        tabButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
        tabButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        const bool first = i == 0, last = i == tabs.size() - 1;
        tabButton->setStyleSheet(QStringLiteral("QToolButton { border: 1px solid #b8b8b8; background: #f4f4f4; color: #333; padding: 2px 0;"
                                                " border-top-left-radius: %1px; border-bottom-left-radius: %1px;"
                                                " border-top-right-radius: %2px; border-bottom-right-radius: %2px; %3 }"
                                                "QToolButton:hover { background: #e9e9e9; }"
                                                "QToolButton:checked { background: #2f7de1; border-color: #1f63bd; color: white; font-weight: bold; }")
                                     .arg(first ? 4 : 0).arg(last ? 4 : 0).arg(first ? QString() : QStringLiteral("border-left: none;")));
        tabButton->setToolTip(qtr(tabs[i].label));
        tabButton->setCheckable(true);
        tabButton->setChecked(i == 0);
        tabButton->setAutoExclusive(true);
        connect(tabButton, &QToolButton::clicked, pages, [pages, i] { pages->setCurrentIndex(i); });
        head->addWidget(tabButton);
        m_sideTabs.push_back(tabButton);

        auto* page = new QWidget;
        auto* grid = new QGridLayout(page);
        grid->setContentsMargins(0, 4, 0, 0);
        grid->setSpacing(1);
        if (tb) {
            for (int k = 0; k < tb->buttons.size(); ++k) {
                auto* b = new CommandButton(m_reg, tb->buttons[k], page);
                connect(b, &CommandButton::actionRequested, this, &MainWindow::runAction);
                connect(b, &CommandButton::flyoutRequested, this, &MainWindow::showFlyout);
                grid->addWidget(b, k / tabs[i].columns, k % tabs[i].columns);
                m_rootButtons[tb->id].push_back(b);
            }
        }
        grid->setRowStretch(grid->rowCount(), 1);
        auto* scroll = new QScrollArea;
        scroll->setWidget(page);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        pages->addWidget(scroll);
    }
    head->addStretch(1);
    v->addLayout(head);
    v->addWidget(pages, 1);
    return side;
}

void MainWindow::showFlyout(const QString& toolbarId)
{
    const Toolbar* tb = m_reg.toolbar(toolbarId);
    if (!tb) {
        say(qtr("Flyout toolbar %1: its contents are not sorted out yet", toolbarId));
        return;
    }
    auto* pop = new QFrame(this, Qt::Popup);
    pop->setAttribute(Qt::WA_DeleteOnClose);
    pop->setFrameShape(QFrame::StyledPanel);
    for (CommandButton* b : fillFlyout(pop, *tb)) connect(b, &CommandButton::actionRequested, pop, &QWidget::close);
    pop->move(QCursor::pos());
    if (testAttribute(Qt::WA_DontShowOnScreen)) pop->setAttribute(Qt::WA_DontShowOnScreen);  // screenshot runs
    m_flyout = pop;
    pop->show();
}

QVector<CommandButton*> MainWindow::fillFlyout(QWidget* host, const Toolbar& tb)
{
    auto* grid = new QGridLayout(host);
    grid->setContentsMargins(4, 4, 4, 4);
    grid->setSpacing(1);
    QVector<CommandButton*> made;
    for (int k = 0; k < tb.buttons.size(); ++k) {
        auto* b = new CommandButton(m_reg, tb.buttons[k], host);
        connect(b, &CommandButton::actionRequested, this, &MainWindow::runAction);
        // A button here can open a flyout of its own (e.g. Box's variants in the solids flyout).
        connect(b, &CommandButton::flyoutRequested, this, &MainWindow::showFlyout);
        grid->addWidget(b, k / 8, k % 8);
        made.push_back(b);
    }
    return made;
}

// ---------------------------------------------------------------- viewports

QWidget* MainWindow::buildViewports()
{
    auto* area = new QWidget(this);
    auto* v = new QVBoxLayout(area);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    using V = ViewportWidget::View;
    const auto& names = m_reg.layout().viewports;  // Top, Perspective, Front, Right
    auto viewFor = [](const QString& n) {
        return n == u"Top" ? V::Top : n == u"Front" ? V::Front : n == u"Right" ? V::Right : V::Perspective;
    };
    m_rows = new QSplitter(Qt::Vertical, area);
    for (int r = 0; r < 2; ++r) {
        auto* row = new QSplitter(Qt::Horizontal, m_rows);
        for (int c = 0; c < 2; ++c) {
            const int i = r * 2 + c;
            const QString name = i < names.size() ? names[i] : QStringLiteral("Top");
            auto* vp = new ViewportWidget(viewFor(name), name, row);
            vp->setViewportIndex(i);  // its clipping planes (docs/commands/clipping_planes.md)
            connectCameraSignals(vp);  // docs/commands/camera_views.md
            connect(vp, &ViewportWidget::activated, this, &MainWindow::activateViewport);
            connect(vp, &ViewportWidget::maximizeToggled, this, &MainWindow::toggleMaximize);
            // A view command's drag done: no view waits for one any more.
            connect(vp, &ViewportWidget::dragToolDone, this, [this](ViewportWidget*) {
                for (auto* v : m_viewports) v->setDragTool(ViewportWidget::DragTool::None);
                if (m_runner.runningName() == "Zoom") m_runner.input(dn::Input::typed("DragDone"));  // Zoom's window dragged: it ends
            });
            vp->setDocument(&m_doc);
            vp->installEventFilter(this);  // Shift presses there too (see eventFilter)
            vp->setSkyMoves([this] { return m_runner.active(); });
            connect(vp, &ViewportWidget::cursorMoved, this,
                    [this](ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onPlane) {
                        const dn::PatternDrawScope patternScope(m_doc, v->patternRole());  // card 63A: the pattern view picks only pieces
                        // Dragging control points draws its own preview and snap marker (dragPoints).
                        if (m_dragging) return;
                        // While a command waits for a point, the cursor snaps to exact points on curves.
                        const auto oneShot = oneShotAt(v, screen, onPlane);  // card osnap_oneshot: a one-shot decides
                        const dn::SnapResult snap = oneShot ? oneShot->snap : snapAt(v, screen);
                        smartTrackHover(v, screen, onPlane, snap);  // docs/commands/osnap_more.md
                        ON_3dPoint p = snap ? snap.point : onPlane;
                        if (oneShot) p = oneShot->point;
                        else if (m_runner.active() && m_runner.prompt().constrainTo) p = constrained(v, screen, snap);
                        else if (!snap && onPlane.IsValid()) p = orthoed(v, screen, dragged(v, screen, p));
                        for (auto* other : m_viewports)
                            if (!paintHeld(other))
                                other->setSnapMarker(p, other == v && snap ? QString::fromLatin1(dn::snapName(snap.kind))
                                                                           : QString());
                        if (p.IsValid()) m_coords->setText(coordsText(p, m_coords));
                        // The running command's preview follows the (snapped) cursor in every viewport, worked out
                        // in the plane of the viewport the cursor is in (as a click there would be).
                        const bool wantFace = m_runner.active() && m_runner.prompt().faceUnderCursor;
                        const bool wantCurve = m_runner.active() && m_runner.prompt().curveUnderCursor;
                        sketchCursor(v, screen);  // Sketch drawing's inference (docs/commands/sketch_draw_infer.md)
                        cursorView(v, screen, snap || oneShot, p, !oneShot && snap.kind == dn::SnapKind::Near);  // Dim's plane in a Perspective view (docs/commands/dim_linear.md)
                        terrainCursor(v, screen);  // batch 15, terrain card: the brush's circle (docs/commands/terrain.md)
                        sculptCursor(v, screen);   // batch 18, sculpt card: the brush's ray (docs/commands/sculpt.md)
                        if (wantFace || wantCurve) {
                            // A curve or edge under the cursor, or a face (Curvature asks for both: a curve object
                            // first, else the face, else an edge); the cursor's point on it (a snap's point wins).
                            underCursor(v, screen, wantCurve, wantFace, p, snap);
                        } else if (m_runner.active() && m_runner.prompt().hoverFace && !snap) {
                            // The command wants the cursor's point on one face (Split, Isocurve); a snap wins.
                            const auto hit = facePoint(v, screen);
                            p = hit ? *hit : ON_3dPoint::UnsetPoint;
                        }
                        // Over the sky with nothing there: no point; the preview stays as it was.
                        if (!onPlane.IsValid() && !p.IsValid()) return;
                        const ON_Plane keep = m_runner.cplane();
                        m_runner.setCPlane(v->cplane());
                        dn::Preview preview = m_runner.preview(p);
                        m_runner.setCPlane(keep);
                        addMeshPartHover(v, screen, preview);
                        addSubDPartHover(v, screen, preview);  // docs/commands/subd_select.md
                        addDirectHover(v, screen, preview);  // batch 25: face / edge under the cursor (direct_pick_drag.md)
                        if (oneShot) m_oneShot.decorate(preview, p);  // card osnap_oneshot: its guides and label
                        if (dn::snapModes().smartTrack && m_runner.active() && !m_runner.prompt().sketchInfer)
                            dn::addTrackCue(preview, m_tracker.points(),
                                            snap.kind == dn::SnapKind::Track ? trackAt(v, screen) : dn::TrackResult{});
                        m_readout->setText(QString::fromStdString(preview.readout));
                        for (auto* other : m_viewports)
                            if (!paintHeld(other)) other->setPreview(preview);
                    });
            // A double click on a text, leader or dot (no command running) changes its words.
            connect(vp, &ViewportWidget::doubleClicked, this, [this](ViewportWidget* v, const QPointF& screen) {
                if (subdPartDoubleClick(v, screen)) return;  // a SubD edge's loop (docs/commands/subd_select.md)
                if (m_runner.active()) return;
                if (sketchDoubleClick(v, screen)) return;  // a Sketch group or component opened
                const ON_2dPoint at(screen.x(), screen.y());
                const auto project = projectorFor(v);
                const dn::ObjectId id =
                    v->facesHide()
                        ? dn::pickShaded(m_doc, project, [v](const ON_3dPoint& q) { return v->distanceFromViewer(q); }, at, 6.0)
                        : dn::pickNearest(m_doc, project, at, 6.0);
                const dn::Object* o = id ? m_doc.find(id) : nullptr;
                if (o && generativeDoubleClick(id)) return;  // what a Generative command made, opened again
                if (!o || !dn::isTextAnnotation(*o->geometry)) return;
                QTimer::singleShot(0, this, [this, id] { m_runner.start("EditText", std::to_string(id)); });
            });
            connect(vp, &ViewportWidget::clicked, this,
                    [this](ViewportWidget* v, const QPointF& screen, const ON_3dPoint& p, Qt::KeyboardModifiers mods) {
                        const dn::PatternDrawScope patternScope(m_doc, v->patternRole());  // card 63A: the pattern view picks only pieces
                        if (pointPickClick(v, screen, p)) return;  // card 44G: picking points for another window
                        // A command waiting for a point gets the point; otherwise the click selects.
                        // Batch 18, balloon card: the mouse ray where the click is (Prompt::wantsRay), not the last hover's.
                        if (m_runner.active() && m_runner.prompt().wantsRay) sketchCursor(v, screen);
                        if (subdPartClick(v, screen, mods)) return;  // SubD parts (docs/commands/subd_select.md)
                        if (sketchPartClick(v, screen, mods)) return;  // Sketch faces and edges (sketch_groups_paint.md)
                        if (directPartClick(v, screen, mods)) return;  // batch 25: a face or edge (direct_pick_drag.md)
                        if (meshFacePartClick(v, screen, mods)) return;  // batch 30C: a mesh's face (ai_native_schema.md)
                        if (edgePartClick(v, screen, mods)) return;  // batch 16: an edge on its own (fillet_drag.md)
                        if (m_runner.active() && m_runner.prompt().doubleClickEnter && v->inDoubleClick()) {
                            m_runner.input(dn::Input::enter());  // docs/commands/sketch_push_pull.md: the last distance
                            return;
                        }
                        if (m_runner.active() && (m_runner.prompt().faceUnderCursor || m_runner.prompt().curveUnderCursor)) {
                            // A point on the curve, edge or face under the click (a snap's point when one applies).
                            const bool wantCurve = m_runner.prompt().curveUnderCursor, wantFace = m_runner.prompt().faceUnderCursor;
                            const dn::SnapResult snap = snapAt(v, screen);
                            sketchCursor(v, screen);  // docs/commands/sketch_draw_infer.md
                            dn::SubRef c = wantCurve ? curveUnder(v, screen) : dn::SubRef{};
                            dn::SubRef f;
                            if (wantFace && (!c || (wantCurve && c.index >= 0))) {
                                f = promptFaceUnder(v, screen);
                                if (f) c = {};
                            }
                            m_runner.setCPlane(v->cplane());
                            if (c) {
                                m_runner.input(dn::Input::pickedEdge(c.id, c.index, snap && onCurveOf(c, snap.point) ? snap.point : c.at));
                            } else if (f) {
                                m_runner.input(dn::Input::pickedFace(f.id, f.index, snap && snapInFront(v, f, snap.point) ? snap.point : f.at));
                            } else if (m_runner.prompt().pointOffFace) {
                                // Off every face (Sketch drawing, docs/commands/sketch_face_model.md): an ordinary point.
                                const ON_3dPoint pick = snap ? snap.point : orthoed(v, screen, dragged(v, screen, p));
                                if (pick.IsValid()) m_runner.input(dn::Input::picked(pick));
                            }
                            return;
                        }
                        if (m_runner.active() && m_runner.prompt().pickControlPoint) {
                            // The command wants a shown control point (docs/commands/select_keys_more.md): the one under
                            // the click, with its object and index; else the point clicked (a snap's).
                            const dn::PointRef ref = dn::pickControlPoint(m_doc, projectorFor(v), ON_2dPoint(screen.x(), screen.y()), 6.0);
                            m_runner.setCPlane(v->cplane());
                            if (ref) {
                                const auto pts = dn::shownPoints(m_doc, ref.id);  // card undo_edit_more
                                dn::Input in = dn::Input::picked(ref.index < int(pts.size()) ? pts[size_t(ref.index)] : p);
                                in.object = ref.id;
                                in.part = ref.index;
                                m_runner.input(in);
                            } else {
                                const dn::SnapResult snap = snapAt(v, screen);
                                m_runner.input(dn::Input::picked(snap ? snap.point : p));
                            }
                            return;
                        }
                        if (m_runner.active() && (m_runner.prompt().pickMeshEdges || m_runner.prompt().pickMeshVertices)) {
                            // The command wants a mesh's edge or vertex (docs/commands/mesh_edge_edits.md).
                            const dn::SubRef r = meshPartUnder(v, screen);
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::pickedEdge(r.id, r.index, r.at));
                            return;
                        }
                        if (m_runner.active() && (m_runner.prompt().pickEdges || m_runner.prompt().pickFaces)) {
                            // The command wants a surface's edge or face: the one under the click.
                            const auto project = projectorFor(v);
                            const ON_2dPoint at(screen.x(), screen.y());
                            auto distance = [v](const ON_3dPoint& q) { return v->distanceFromViewer(q); };
                            m_runner.setCPlane(v->cplane());
                            if (m_runner.prompt().pickCurve) {
                                // Curves or faces (Trim), curves or edges (Length): a curve near the click first,
                                // else the face or edge under it.
                                // A curve under the cursor before anything else there (a curve lying on a surface's edge,
                            // DimCurveLength, the user 2026-11-14); in a Shaded view only one no face hides.
                            dn::ObjectId id = 0;
                            const auto under = v->facesHide()
                                                   ? dn::pickAllVisible(m_doc, project, [v](const ON_3dPoint& q) { return v->distanceFromViewer(q); }, at, 6)
                                                   : dn::pickAll(m_doc, project, at, 6);
                            for (dn::ObjectId c : under)
                                if (const dn::Object* o = m_doc.find(c); o && ON_Curve::Cast(o->geometry.get())) {
                                    id = c;
                                    break;
                                }
                            if (!id) id = dn::pickNearest(m_doc, project, at, 6);
                                const dn::Object* o = id ? m_doc.find(id) : nullptr;
                                if (o && ON_Curve::Cast(o->geometry.get())) {
                                    m_runner.input(dn::Input::pickedCurve(id, dn::nearestDisplayPoint(*o->geometry, project, at)));
                                    return;
                                }
                            }
                            if (m_runner.prompt().pickEdges) {
                                // A SubD's or a mesh's edge too when the prompt takes them (card CALL-SUBD).
                                const dn::SubRef e = promptEdgeUnder(v, screen);
                                dn::Input in = dn::Input::pickedEdge(e.id, e.index, e.at);
                                // A double click asks for the edge's tangent chain (docs/commands/fillet_drag.md).
                                if (m_runner.prompt().edgeChains && v->inDoubleClick()) in.text = "chain";
                                m_runner.input(in);
                            } else if (m_runner.prompt().pickMeshFaces) {
                                const dn::SubRef f = dn::pickMeshFace(m_doc, project, distance, at);
                                m_runner.input(dn::Input::pickedFace(f.id, f.index, f.at));
                            } else {
                                const dn::SubRef f = dn::pickBrepFace(m_doc, project, distance, at, 6.0, m_runner.prompt().partsOf);  // card 75F
                                m_runner.input(dn::Input::pickedFace(f.id, f.index, f.at));
                            }
                        } else if (m_runner.active() && m_runner.prompt().pickCurve) {
                            // The command wants a curve: pick like a selection click, and pass the point on it.
                            const auto project = projectorFor(v);
                            const ON_2dPoint at(screen.x(), screen.y());
                            // A curve under the cursor before anything else there (a curve lying on a surface's edge,
                            // DimCurveLength, the user 2026-11-14); in a Shaded view only one no face hides.
                            dn::ObjectId id = 0;
                            const auto under = v->facesHide()
                                                   ? dn::pickAllVisible(m_doc, project, [v](const ON_3dPoint& q) { return v->distanceFromViewer(q); }, at, 6)
                                                   : dn::pickAll(m_doc, project, at, 6);
                            for (dn::ObjectId c : under)
                                if (const dn::Object* o = m_doc.find(c); o && ON_Curve::Cast(o->geometry.get())) {
                                    id = c;
                                    break;
                                }
                            if (!id) id = dn::pickNearest(m_doc, project, at, 6);
                            const dn::Object* o = id ? m_doc.find(id) : nullptr;
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::pickedCurve(
                                id, o ? dn::nearestDisplayPoint(*o->geometry, project, at) : ON_3dPoint::UnsetPoint));
                        } else if (m_runner.active() && !m_runner.prompt().selectObjects) {
                            if (oneShotClick(v, screen, p)) return;  // card osnap_oneshot
                            const dn::SnapResult snap = snapAt(v, screen);
                            ON_3dPoint pick = snap ? snap.point : p;
                            if (m_runner.prompt().hoverFace && !snap) {
                                // A point on one face (Split, Isocurve): where the cursor is on it, unless snapped.
                                const auto hit = facePoint(v, screen);
                                if (!hit) return;
                                pick = *hit;
                            } else if (m_runner.prompt().constrainTo) pick = constrained(v, screen, snap);
                            else if (!snap) pick = orthoed(v, screen, dragged(v, screen, pick));
                            cursorView(v, screen, bool(snap), pick, snap.kind == dn::SnapKind::Near);  // docs/commands/dim_linear.md, section 7
                            if (!pick.IsValid()) return;
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::picked(pick));
                        } else {
                            selectByClick(v, screen, mods);
                        }
                    });
            connect(vp, &ViewportWidget::boxDragged, this,
                    [this](ViewportWidget* v, const QRectF& r, bool crossing, Qt::KeyboardModifiers mods) {
                        const dn::PatternDrawScope patternScope(m_doc, v->patternRole());  // card 63A: the pattern view picks only pieces
                        if (subdPartBox(v, r, crossing, mods)) return;  // SubD parts (docs/commands/subd_select.md)
                        if (directPartBox(v, r, crossing, mods)) return;  // card 77R: edges or faces of solids (direct_pick_drag.md)
                        if (m_runner.active() && !m_runner.prompt().boxGroups.empty()) {
                            // The command offers things to box (RemoveKnot's knots).
                            const auto taken = dn::groupsInRect(m_runner.prompt().boxGroups, projectorFor(v), ON_2dPoint(r.left(), r.top()),
                                                                ON_2dPoint(r.right(), r.bottom()), crossing);
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::pickedGroups(taken));
                            return;
                        }
                        if (m_runner.active() && (m_runner.prompt().pickMeshEdges || m_runner.prompt().pickMeshVertices)) {
                            // Mesh edges or vertices (docs/commands/mesh_edge_edits.md): those the box takes in.
                            std::vector<std::pair<std::uint64_t, int>> parts;
                            const ON_2dPoint a(r.left(), r.top()), b(r.right(), r.bottom());
                            for (const auto& e : m_runner.prompt().pickMeshEdges ? dn::meshEdgesInRect(m_doc, projectorFor(v), a, b, crossing)
                                                                                 : dn::meshVerticesInRect(m_doc, projectorFor(v), a, b))
                                parts.emplace_back(e.id, e.index);
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::pickedEdges(std::move(parts)));
                            return;
                        }
                        if (m_runner.active() && m_runner.prompt().pickEdges) {
                            // The command wants edges (FilletEdge, DupEdge): the edges the box takes in.
                            std::vector<std::pair<std::uint64_t, int>> parts;
                            const auto& only = m_runner.prompt().partsOf;  // card 75F: one object's edges only
                            for (const auto& e : dn::edgesInRect(m_doc, projectorFor(v), ON_2dPoint(r.left(), r.top()),
                                                                 ON_2dPoint(r.right(), r.bottom()), crossing))
                                if (only.empty() || std::find(only.begin(), only.end(), e.id) != only.end()) parts.emplace_back(e.id, e.index);
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::pickedEdges(std::move(parts)));
                            if (m_runner.active() && m_runner.prompt().pickCurve)  // curves as well (Length)
                                m_runner.input(dn::Input::box(boxSamples(v, r), crossing));
                            return;
                        }
                        if (m_runner.active() && m_runner.prompt().pickFaces && m_runner.prompt().pickCurve && !m_runner.prompt().pickMeshFaces &&
                            dn::facesInRect(m_doc, projectorFor(v), ON_2dPoint(r.left(), r.top()), ON_2dPoint(r.right(), r.bottom()), crossing)
                                .empty()) {
                            // Curves or faces (Trim's parts to trim away): a box over curves and no faces is given as a
                            // box, as with curves alone (the user, 2026-12-07: Trim could not take a box, faces had it first).
                            std::vector<dn::BoxSample> samples = boxSamples(v, r);
                            if (!samples.empty()) {
                                m_runner.setCPlane(v->cplane());
                                m_runner.input(dn::Input::box(std::move(samples), crossing));
                                return;
                            }
                        }
                        if (m_runner.active() && m_runner.prompt().pickFaces) {
                            // The command wants faces (DeleteFaces): the faces the box takes in.
                            std::vector<std::pair<std::uint64_t, int>> parts;
                            const ON_2dPoint a(r.left(), r.top()), b(r.right(), r.bottom());
                            const auto& only = m_runner.prompt().partsOf;  // card 75F: one object's faces only
                            for (const auto& f : m_runner.prompt().pickMeshFaces ? dn::meshFacesInRect(m_doc, projectorFor(v), a, b, crossing)
                                                                                 : dn::facesInRect(m_doc, projectorFor(v), a, b, crossing))
                                if (only.empty() || std::find(only.begin(), only.end(), f.id) != only.end()) parts.emplace_back(f.id, f.index);
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::pickedFaces(std::move(parts)));
                            return;
                        }
                        if (m_runner.active() && m_runner.prompt().pickCurve) {
                            // The command wants curves (e.g. parts to trim): give it the box.
                            m_runner.setCPlane(v->cplane());
                            m_runner.input(dn::Input::box(boxSamples(v, r), crossing));
                            return;
                        }
                        if (m_runner.active() && !m_runner.prompt().selectObjects) return;
                        selectByBox(v, r, crossing, mods);
                    });
            // Dragging control points (when no command runs).
            vp->setPointDragTest([this](ViewportWidget* v, const QPointF& at) {
                if (m_runner.active() || !m_doc.anyPointsOn() || m_subdBoxMode) return false;  // B: always a box
                return bool(dn::pickControlPoint(m_doc, projectorFor(v), ON_2dPoint(at.x(), at.y()), 6.0));
            });
            connect(vp, &ViewportWidget::pointDragged, this, &MainWindow::dragPoints);
            // Card 39I (docs/commands/callout.md): callouts' badges, bubbles and region handles take the mouse first.
            vp->setCalloutMouse([this](ViewportWidget* v, QMouseEvent* e, int phase) { return calloutMouse(v, e, phase); });
            connect(vp, &ViewportWidget::gumballDragged, this, &MainWindow::dragGumball);
            connect(vp, &ViewportWidget::gumballClicked, this, &MainWindow::typeGumball);
            connect(vp, &ViewportWidget::objectMenuRequested, this,
                    [this](ViewportWidget* v, const QPointF& screen) {
                        // Shift + right click, the button let go without a drag (a drag pans the view): while a command
                        // runs the one-shot snap menu (card osnap_oneshot), otherwise the object's menu (card 77K).
                        if (m_runner.active()) showOneShotMenu(v->mapToGlobal(screen).toPoint());
                        else viewportObjectMenu(v, screen);
                    });
            connect(vp, &ViewportWidget::enterPressed, this, [this] {
                // A right click: Enter while a command runs; otherwise the last command again.
                // Card NPICK-2: a Pick Points node's pick mode: the right click ended it (or ends it), never a repeat.
                if (m_nodePointPick && (m_nodePointPick->takeRightClickEnd() || m_nodePointPick->active())) {
                    if (m_nodePointPick->active()) m_nodePointPick->finish();
                    return;
                }
                if (m_pointPick.active) {  // card 44G: the points picked are done
                    endPointPick(true);
                    return;
                }
                if (voxelRightClick()) return;  // batch 18, voxel card: VoxelEdit's right click removes a block
                if (m_runner.active()) m_runner.input(dn::Input::enter());
                else if (m_runner.repeatLast()) m_prompt->setFocus();
            });
            m_viewports << vp;
        }
    }
    v->addWidget(m_rows, 1);
    activateViewport(m_viewports.value(1));  // Perspective, as Rhino opens

    // Under the viewports, DNURBS's own tools (the user, 2026-11-14: the viewport tabs that were here were of little use;
    // one view and back to four is a double click on a viewport's title, the 4View button or the View menu).
    auto* bar = new QWidget(area);
    bar->setObjectName(QStringLiteral("aiToolRow"));  // the control channel's ui lists its buttons in order (tests)
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(0, 2, 8, 2);  // the first button's left edge level with the viewports' (the user, 2026-11-14)
    h->setSpacing(4);
    auto tool = [&](const QString& icon, const QString& tip) {
        auto* b = new QToolButton(bar);
        b->setIcon(PlaceholderIcon::forCommand(icon, tip, true));
        b->setIconSize(QSize(22, 22));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setProperty("commandId", icon);  // the icon's command id (the control channel's ui)
        h->addWidget(b);
        return b;
    };
    m_aiBarButton = tool(QStringLiteral("tools.ai_control"),
                         qtr("AI control: while on, an AI client on this computer can see and work this window (Tools > Allow AI Control)"));
    m_aiBarButton->setCheckable(true);
    m_aiBarButton->setChecked(aiControl());
    connect(m_aiBarButton, &QToolButton::clicked, this, [this](bool on) { setAiControl(on); });
    // Right after it (2026-11-19, user chose a button of its own): the window that connects an AI client through MCP
    // (docs/commands/mcp.md).
    connect(tool(QStringLiteral("tools.mcp_connect"), qtr("Connect an AI client: add Sophicfire to Claude Desktop, or copy what to tell Claude Code or another AI (MCP)")),
            &QToolButton::clicked, this, [this] { copyMcpSetup(); });
    connect(tool(QStringLiteral("tools.markup"), qtr("Markup: captures the current window to draw marks and write notes on, saved to testfiles/标注")),
            &QToolButton::clicked, this, [this] { startMarkup(); });
    // Card 39I (docs/commands/callout.md): a note label put in the scene, for what to change, keep, or ask about.
    connect(tool(QStringLiteral("tools.callout"), qtr("Callout: a numbered note in the scene on a face, an object or a region: what to change, what to keep, or a question")),
            &QToolButton::clicked, this, [this] { runAction(QStringLiteral("tools.callout")); });
    // Card 39X2 (the user, 2026-11-25: "那个Modeling Strategy放这里一个图标"): the storyboard window, beside Callout.
    connect(tool(QStringLiteral("view.modeling_strategy"), qtr("Modeling Strategy: the storyboard of how to build the model step by step, drafted by the AI or by you, confirmed before anything is built")),
            &QToolButton::clicked, this, [this] { showStoryboard(); });
    // The user, 2026-11-26 ("Diagram 放在AI那排菜单栏一个图标"): diagrams from the model or the storyboard, beside it.
    connect(tool(QStringLiteral("drafting.diagram"), qtr("Diagram: step diagrams from the model or the storyboard in a diagram style, exported as SVG, PDF or PNG (Diagram)")),
            &QToolButton::clicked, this, [this] { runAction(QStringLiteral("drafting.diagram")); });
    // Card 41F (the user, 2026-11-26: "日照等分析功能的图标在哪？" → "Yes, add Analysis"): sun, sun hours or radiation, wind
    // and sight drawn as analysis sheets, right after Diagram.
    {
        QToolButton* b = tool(QStringLiteral("drafting.analysis"),
                              qtr("Analysis: sun and shadows, sun hours or radiation, wind and sight lines of the buildings you pick, drawn as diagrams (Analysis)"));
        b->setObjectName(QStringLiteral("toolRowAnalysis"));  // the control channel presses it by name (tests)
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("drafting.analysis")); });
    }
    // Card 45H (the user, 2026-11-27: batch 45's tools were scattered): one icon right after Analysis, a window of cards
    // for roofs, streets and lots, buildings from masses, terrain, the map import and the recipes (ArchitectureTools).
    {
        QToolButton* b = tool(QStringLiteral("tools.architecture_tools"),
                              qtr("Architecture: roofs, streets and lots, buildings from masses, terrain, map import, canopies, facades and paving in one window (ArchitectureTools)"));
        b->setObjectName(QStringLiteral("toolRowArchitecture"));
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("tools.architecture_tools")); });
    }
    // UI placement card (docs/commands/ui_placement.md): the form languages serve products and sculpture as well as
    // buildings, so they get their own way in beside Architecture: the Form language window (FormStyle typed alone).
    {
        QToolButton* b = tool(QStringLiteral("tools.form_style"),
                              qtr("Form Language: make the selected solid again in a form language (hard surface, organic, sculpture), compared side by side (FormStyle)"));
        b->setObjectName(QStringLiteral("toolRowFormLanguage"));
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("tools.form_style")); });
    }
    // The Asset Library window gathers a whole feature set (objects, blocks, node groups, styles), after Form Language.
    {
        QToolButton* b = tool(QStringLiteral("window.asset_library"),
                              qtr("Asset Library: objects, blocks, node groups and styles to drag onto the model or the node editor (AssetLibrary)"));
        b->setObjectName(QStringLiteral("toolRowAssetLibrary"));
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("window.asset_library")); });
    }
    // Card I3D (docs/commands/image_to_3d_launcher.md): one way in to the image-to-3D platforms (opened in the browser)
    // and back (the generated mesh imported as an oriented reference), after Asset Library.
    {
        QToolButton* b = tool(QStringLiteral("tools.image_to_3d"),
                              qtr("Image to 3D: open an image-to-3D platform in the browser, then bring the generated mesh back as a reference (ImageTo3D)"));
        b->setObjectName(QStringLiteral("toolRowImageTo3D"));
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("tools.image_to_3d")); });
    }
    connect(tool(QStringLiteral("view.view_capture_to_file"), qtr("Capture: the current viewport saved as a picture file (ViewCaptureToFile)")),
            &QToolButton::clicked, this, [this] { runAction(QStringLiteral("view.view_capture_to_file")); });
    connect(tool(QStringLiteral("view.view_capture_to_clipboard"), qtr("Capture to clipboard: the current viewport (ViewCaptureToClipboard)")),
            &QToolButton::clicked, this, [this] { runAction(QStringLiteral("view.view_capture_to_clipboard")); });
    connect(tool(QStringLiteral("view.ai_render"), qtr("AI Render: a clean picture of this view and a prompt from a template, sent to an AI, copied or saved (AIRender)")),
            &QToolButton::clicked, this, [this] { startAiRender(); });
    // Card THREE-RENDER (docs/commands/render_window.md): the model in a three.js scene, after AI Render.
    {
        QToolButton* b = tool(QStringLiteral("render.render_window"),
                              qtr("Render Window: the model in a three.js scene for real-time rendering and animation, the scene written by AI (RenderWindow)"));
        b->setObjectName(QStringLiteral("toolRowRenderWindow"));
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("render.render_window")); });
    }
    // The other way of sending the model out (docs/commands/ui_placement.md): a folder kept in step for Blender or Unreal.
    {
        QToolButton* b = tool(QStringLiteral("file.live_export"),
                              qtr("Live Sync: keep a folder in step with the model for Blender or Unreal, each change written within a second (LiveExport)"));
        b->setObjectName(QStringLiteral("toolRowLiveSync"));
        connect(b, &QToolButton::clicked, this, [this] { runAction(QStringLiteral("file.live_export")); });
    }
    connect(tool(QStringLiteral("view.named_view.save"), qtr("Save view: the current viewport saved as a named view (for renderings)")),
            &QToolButton::clicked, this, [this] { runAction(QStringLiteral("view.named_view.save")); });
    connect(tool(QStringLiteral("tools.where_is"), qtr("Where is a command: type a command name to mark where it is in the menus and toolbars (WhereIs)")),
            &QToolButton::clicked, this, [this] { startWhereIs(QString()); });
    h->addStretch(1);
    v->addWidget(bar);
    return area;
}

void MainWindow::activateViewport(ViewportWidget* vp)
{
    if (vp) m_runner.setCPlane(vp->cplane());
    for (auto* other : m_viewports) {
        other->setActive(other == vp);
        other->setProperty("active", other == vp);
    }
    if (m_displayPanel) m_displayPanel->refresh();  // docs/commands/display_modes_more.md: the active view's settings
}

ViewportWidget* MainWindow::activeViewport() const
{
    for (auto* vp : m_viewports)
        if (vp->property("active").toBool()) return vp;
    return m_viewports.isEmpty() ? nullptr : m_viewports.front();
}

bool MainWindow::runZoom(const QString& id)
{
    // ZoomExtents (all visible objects) in the active view or, for "All", in every view. ZoomSelected
    // goes through its command (which asks for objects when none is selected); see zoomToSelection.
    static const QHash<QString, bool> extents = {
        {QStringLiteral("view.zoom_extents"), false},        {QStringLiteral("view.zoom.zoom_extents"), false},
        {QStringLiteral("view.zoom.all_extents"), true},     {QStringLiteral("view.zoom.zoom_extents_all"), true},
    };
    if (id == u"view.zoom.zoom_selected" || id == u"view.zoom.zoom_selected_all") {  // View > Zoom menu
        m_runner.start(id.endsWith(u"_all") ? "ZoomAllSelected" : "ZoomSelected");
        m_prompt->setFocus();
        return true;
    }
    const auto it = extents.find(id);
    if (it == extents.end()) return false;
    const ON_BoundingBox model = dn::zoomBox(m_doc, false);
    // Card 77I (B13, batch58_scores 24): the node graph's previewed results framed too (a graph's results are not model
    // objects until baked; framed without them, its pictures came out off to one side or cut).
    auto withNodes = [&model](const ViewportWidget* vp) {
        ON_BoundingBox b = model;
        if (const ON_BoundingBox n = vp->nodePreviewBox(); n.IsValid()) b.Union(n);
        return b;
    };
    if (it.value()) {
        for (auto* vp : m_viewports) vp->zoomTo(withNodes(vp));
    } else if (auto* vp = activeViewport()) {
        vp->zoomTo(withNodes(vp));
    }
    return true;
}

void MainWindow::zoomToSelection(bool all)
{
    const ON_BoundingBox box = dn::zoomBox(m_doc, true);
    if (!box.IsValid()) return;
    if (all) {
        for (auto* vp : m_viewports) vp->zoomTo(box);
    } else if (auto* vp = activeViewport()) {
        vp->zoomTo(box);
    }
}

bool MainWindow::runDisplayCommand(const QString& id)
{
    // Display modes belong to the viewports, not the document: they switch at once, no undo.
    if (runDisplayMoreCommand(id)) return true;  // docs/commands/display_modes_more.md (batch 14)
    using Mode = ViewportWidget::DisplayMode;
    static const QHash<QString, std::pair<Mode, bool>> modes = {
        {QStringLiteral("view.wireframe"), {Mode::Wireframe, false}},
        {QStringLiteral("view.wireframeviewportdisplaymode"), {Mode::Wireframe, false}},
        {QStringLiteral("view.shaded"), {Mode::Shaded, false}},
        {QStringLiteral("view.shadedviewportdisplaymode"), {Mode::Shaded, false}},
        {QStringLiteral("display.setallviewportsto_wireframedisplaymode"), {Mode::Wireframe, true}},
        {QStringLiteral("display.setallviewportsto_shadeddisplaymode"), {Mode::Shaded, true}},
        // docs/commands/display_modes.md: left click the active viewport, right click (setallviewportsto_...) all of them.
        {QStringLiteral("view.ghosted"), {Mode::Ghosted, false}},
        {QStringLiteral("display.ghostedviewportdisplaymode"), {Mode::Ghosted, false}},
        {QStringLiteral("display.setallviewportsto_ghosteddisplaymode"), {Mode::Ghosted, true}},
        {QStringLiteral("view.xray"), {Mode::XRay, false}},
        {QStringLiteral("display.x_rayviewportdisplaymode"), {Mode::XRay, false}},
        {QStringLiteral("display.setallviewportsto_x_raydisplaymode"), {Mode::XRay, true}},
        {QStringLiteral("view.arctic"), {Mode::Arctic, false}},
        {QStringLiteral("display.arcticdisplaymode"), {Mode::Arctic, false}},
        {QStringLiteral("display.setallviewportsto_arcticdisplaymode"), {Mode::Arctic, true}},
        {QStringLiteral("view.monochrome"), {Mode::Monochrome, false}},
        {QStringLiteral("display.monochromeviewportdisplaymode"), {Mode::Monochrome, false}},
        {QStringLiteral("display.setallviewportsto_monochromedisplaymode"), {Mode::Monochrome, true}},
        {QStringLiteral("view.pen"), {Mode::Pen, false}},
        {QStringLiteral("display.pendisplaymode"), {Mode::Pen, false}},
        {QStringLiteral("display.setallviewportsto_pendisplaymode"), {Mode::Pen, true}},
        // DNURBS's own (the user, 2026-11-15): light faces, black edges and outline, a sky and a ground.
        {QStringLiteral("display.sketchdisplaymode"), {Mode::Sketch, false}},
        {QStringLiteral("display.setallviewportsto_sketchdisplaymode"), {Mode::Sketch, true}},
    };
    const auto it = modes.find(id);
    if (it == modes.end()) return false;
    const auto [mode, all] = it.value();
    if (all) {
        for (auto* vp : m_viewports) vp->setDisplayMode(mode);
    } else if (auto* vp = activeViewport()) {
        vp->setDisplayMode(mode);
    }
    return true;
}

bool MainWindow::viewAction(const QString& op, double value)
{
    ViewportWidget* vp = activeViewport();
    if (!vp) return false;
    if (const auto camera = cameraAction(op, value)) return *camera;  // docs/commands/camera_views.md
    if (op.startsWith(u"flyout:")) {  // EdgeTools (docs/commands/edge_trim_repair.md): a toolbar's flyout at the cursor
        if (!m_reg.toolbar(op.mid(7))) return false;
        showFlyout(op.mid(7));
        return true;
    }
    if (const auto sketch = sketchViewAction(op, value)) return *sketch;  // docs/commands/sketch_menu_mode.md
    if (const auto grid = gridViewAction(op)) return *grid;  // batch 17: Viewport Properties (docs/commands/grid_snap.md)
    if (op == u"patternview") return togglePatternView();  // card 63A (MainWindowCloth.cpp)
    auto keepCPlane = [&] { m_runner.setCPlane(vp->cplane()); };
    if (op == u"undoview" || op == u"redoview") return vp->stepView(op == u"undoview" ? -1 : 1);
    if (op == u"plan") {
        vp->plan();
        return true;
    }
    if (op == u"resetcplane") {  // the view's own standard construction plane (NamedCPlane Restore, Default)
        vp->setCPlane(vp->standardCPlane());
        keepCPlane();
        return true;
    }
    if (op == u"4view" || op == u"4viewzoom") {
        m_layout.fourView();  // closed ones open again (OneView, CloseViewport)
        m_maximized = nullptr;
        applyLayout();
        for (auto* v : m_viewports) v->resetView();
        if (op == u"4viewzoom") runZoom(QStringLiteral("view.zoom.all_extents"));
        keepCPlane();
        return true;
    }
    if (op == u"maxviewport") {
        toggleMaximize(vp);
        return true;
    }
    // docs/commands/iso_views_capture.md
    if (op.startsWith(u"isometric:")) {
        const bool ok = vp->setIsometric(op.mid(10));
        keepCPlane();
        return ok;
    }
    if (op == u"oneview") {
        m_layout.oneView(int(m_viewports.indexOf(vp)));
        m_maximized = nullptr;
        applyLayout();
        activateViewport(vp);
        return true;
    }
    if (op == u"closeviewport") {
        if (!m_layout.close(int(m_viewports.indexOf(vp)))) return false;
        if (m_maximized == vp) m_maximized = nullptr;
        applyLayout();
        activateViewport(m_viewports.value(m_layout.firstOpen()));
        return true;
    }
    if (op == u"zoom1to1") {
        // One millimetre on the screen for one millimetre of the model, in the model's unit.
        const double perMm = vp->screenPixelsPerMm();
        if (!(perMm > 0)) return false;
        vp->zoomToScale(perMm * ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Millimeters));
        return true;
    }
    if (op == u"calibrate1to1") {  // card 39A: Zoom, One to One Calibration (its window after the command ends)
        QTimer::singleShot(0, this, [this] { runViewsWindowsCommand(QStringLiteral("Zoom1To1Calibrate")); });
        return true;
    }
    if (op.startsWith(u"tool:")) {
        // A drag in any view does it (the first view dragged in); Esc gives it up.
        const QString t = op.mid(5);
        const auto tool = t == u"zoomwindow"    ? ViewportWidget::DragTool::ZoomWindow
                          : t == u"zoomtarget"  ? ViewportWidget::DragTool::ZoomTarget
                          : t == u"zoomdynamic" ? ViewportWidget::DragTool::ZoomDynamic
                          : t == u"rotate"      ? ViewportWidget::DragTool::Rotate
                          : t == u"pan"         ? ViewportWidget::DragTool::Pan
                                                : ViewportWidget::DragTool::None;
        for (auto* v : m_viewports) v->setDragTool(tool);
        return tool != ViewportWidget::DragTool::None;
    }
    if (op == u"zoomfactor") {
        vp->zoomBy(value);
        return true;
    }
    if (op == u"zoomextents" || op == u"zoomextentsall") return runZoom(op == u"zoomextents" ? QStringLiteral("view.zoom_extents") : QStringLiteral("view.zoom.all_extents"));
    if (op == u"zoomselected" || op == u"zoomselectedall") {
        zoomToSelection(op == u"zoomselectedall");
        return true;
    }
    if (op.startsWith(u"setview:") || op.startsWith(u"cplaneview:")) {
        const bool side = op.startsWith(u"cplaneview:");
        const bool ok = vp->setNamedView(op.mid(op.indexOf(u':') + 1), side);
        keepCPlane();
        return ok;
    }
    if (op.startsWith(u"rotatecamera:")) {
        // SetRotateIncrement's degrees a time (15 unless changed, docs/commands/grid_snap.md); a third of it with Shift held.
        const double step = (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) ? m_rotateIncrement / 3 : m_rotateIncrement;
        const QString d = op.mid(13);
        vp->rotateCamera(d == u"left" ? -step : d == u"right" ? step : 0, d == u"up" ? step : d == u"down" ? -step : 0);
        vp->commitView();
        return true;
    }
    return false;
}

void MainWindow::toggleMaximize(ViewportWidget* vp)
{
    m_layout.toggleMaximize(int(m_viewports.indexOf(vp)));
    m_maximized = m_layout.maximized >= 0 ? vp : nullptr;
    applyLayout();
    activateViewport(vp);
}

void MainWindow::applyLayout()
{
    // The four model views only: a page layout's views (past the four) are shown and hidden by their own stack
    // (2026-12-24: one view maximized made the hidden Page view paint at every change, 20 ms each on a dense mesh).
    for (int i = 0; i < m_viewports.size() && i < int(m_layout.closed.size()); ++i) m_viewports[i]->setVisible(m_layout.visible(i));
    // Hide an empty row splitter so the others get the whole area.
    for (int i = 0; i < m_rows->count(); ++i) {
        auto* row = qobject_cast<QSplitter*>(m_rows->widget(i));
        bool any = false;
        for (int k = 0; row && k < row->count(); ++k) any |= row->widget(k)->isVisibleTo(row);
        if (row) row->setVisible(any);
    }
}

std::string MainWindow::captureView(const dn::ViewCaptureRequest& r)
{
    ViewportWidget* vp = activeViewport();
    if (!vp) return qtr("No viewport to capture.").toStdString();
    ViewportWidget::CaptureOptions o;
    o.width = r.width, o.height = r.height, o.scale = r.scale;
    o.transparent = r.transparent, o.grid = r.grid, o.axes = r.axes;
    QString why;
    QImage img = vp->capture(o, &why);
    if (img.isNull()) return why.toStdString();
    if (r.clipboard) {
        QGuiApplication::clipboard()->setMimeData(ViewportWidget::clipboardData(img));
    } else {
        const QString path = QString::fromStdString(r.path);
        const bool jpg = path.endsWith(u".jpg", Qt::CaseInsensitive) || path.endsWith(u".jpeg", Qt::CaseInsensitive);
        if (jpg && img.hasAlphaChannel()) {
            // A JPEG has no see-through: laid on white.
            QImage flat(img.size(), QImage::Format_RGB32);
            flat.fill(Qt::white);
            QPainter p(&flat);
            p.drawImage(0, 0, img);
            p.end();
            img = flat;
        }
        QImageWriter writer(path);
        if (jpg) writer.setQuality(95);
        if (!writer.write(img)) return qtr("The picture could not be saved: %1", writer.errorString()).toStdString();
    }
    // Remembered for next time, and between sessions (written only when changed from what is kept or the default).
    QSettings s;
    auto keep = [&s](const char* key, const QVariant& value, const QVariant& standard) {
        const QString k = QString::fromLatin1(key);
        if (s.value(k, standard) != value) s.setValue(k, value);
    };
    keep("viewcapture/scale", r.scale, 1);
    keep("viewcapture/transparent", r.transparent, false);
    keep("viewcapture/grid", r.grid, false);
    keep("viewcapture/axes", r.axes, false);
    return {};
}

// ---------------------------------------------------------------- right panel

QWidget* MainWindow::buildLayersPanel()
{
    auto* panel = new QWidget(this);
    panel->setMinimumWidth(240);
    auto* outer = new QHBoxLayout(panel);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // The model's layers (docs/commands/layers_panel.md) and the selection's properties (docs/commands/properties_panel.md),
    // one shown at a time, chosen in the strip beside them.
    m_panels = new QStackedWidget(panel);
    m_layersPanel = new LayersPanel(m_doc, [this](const QString& line) { say(line); }, m_panels);
    // Card 36C: its Filter and Columns choices kept on this Mac between sessions.
    m_layersPanel->restoreChoices(QSettings());
    // After Select Objects the keys go back to the command line: Delete then deletes those objects (修正 2026-11-23).
    m_layersPanel->setOnObjectsSelected([this] {
        if (m_prompt) m_prompt->setFocus();
    });
    m_layersPanel->setOnChoicesChanged([panel = m_layersPanel] {
        QSettings s;
        panel->saveChoices(s);
    });
    dn::startupMark("panels: layers");
    m_propertiesPanel = new PropertiesPanel(m_doc, [this](const QString& line) { say(line); }, m_panels);
    // Card MOD-EDGES: the panel's Pick... next to a modifier's Edges (or Shell's Open) picks them in the view.
    m_propertiesPanel->setPartsPicker([this](dn::ObjectId id, const QString& layer, const QString& param) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_runner.start("ModifierParts", QStringLiteral("%1 %2 %3").arg(qulonglong(id)).arg(layer, param).toStdString());
        if (ViewportWidget* v = activeViewport()) v->setFocus();
        return m_runner.active();
    });
    // Card CODEGEN: a generator's value typed in the panel runs it again as a command line (one undo step, recorded).
    // Card GENSLIDER: the same controls (and hooks) as the Generator Sliders panel.
    m_propertiesPanel->setGeneratorHooks(generatorSliderHooks());
    m_panels->addWidget(m_layersPanel);
    m_panels->addWidget(m_propertiesPanel);
    // Named Views and Named CPlanes (docs/commands/named_views.md).
    NamedViewsPanel::Hooks hooks;
    hooks.currentView = [this](const std::string& name, ON_3dmView& v, std::vector<unsigned char>& png) {
        ViewportWidget* vp = activeViewport();
        if (!vp) return false;
        v = vp->namedView(QString::fromStdString(name));
        png = viewThumbnail(vp);
        return true;
    };
    hooks.restoreView = [this](const ON_3dmView& v) {
        if (ViewportWidget* vp = activeViewport()) {
            vp->applyNamedView(v, true);
            m_runner.setCPlane(vp->cplane());
        }
    };
    hooks.currentCPlane = [this] { return activeViewport() ? activeViewport()->cplane() : ON_xy_plane; };
    hooks.restoreCPlane = [this](const ON_Plane& p) {
        if (ViewportWidget* vp = activeViewport()) {
            vp->setCPlane(p);
            m_runner.setCPlane(p);
        }
    };
    hooks.say = [this](const QString& line) { say(line); };
    hooks.save = [this] {
        if (m_runner.active()) return say(qtr("Finish the running command first."));
        m_runner.start("NamedView", "Save");
        m_prompt->setFocus();
    };
    dn::startupMark("panels: properties");
    m_namedViewsPanel = new NamedViewsPanel(m_doc, NamedViewsPanel::Kind::Views, hooks, m_panels);
    hooks.save = [this] {
        if (m_runner.active()) return say(qtr("Finish the running command first."));
        m_runner.start("NamedCPlane", "Save");
        m_prompt->setFocus();
    };
    hooks.import = [this] {
        if (m_runner.active()) return say(qtr("Finish the running command first."));
        m_runner.start("NamedCPlane", "Import");
    };
    m_namedCPlanesPanel = new NamedViewsPanel(m_doc, NamedViewsPanel::Kind::CPlanes, hooks, m_panels);
    m_panels->addWidget(m_namedViewsPanel);
    m_panels->addWidget(m_namedCPlanesPanel);
    {  // Blocks (docs/commands/blocks.md, BlockManager): stack index 4.
        BlocksPanel::Hooks bh;
        bh.run = [this](const QString& command, const QString& args) {
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            m_runner.start(command.toStdString(), args.toStdString());
            m_prompt->setFocus();
        };
        bh.say = [this](const QString& line) { say(line); };
        bh.askName = [this](const QString& current) {
            bool ok = false;
            const QString n = QInputDialog::getText(this, qtr("Rename block"), qtr("New name:"), QLineEdit::Normal, current, &ok);
            return ok ? n : QString();
        };
        bh.confirmDelete = [this](const QString& name, int instances) {
            return QMessageBox::question(this, qtr("Delete block"),
                                         qtr("Delete block \u201C%1\u201D and its %2 instances?", name, instances)) ==
                   QMessageBox::Yes;
        };
        dn::startupMark("panels: named views and planes");
        m_blocksPanel = new BlocksPanel(m_doc, bh, m_panels);
        m_panels->addWidget(m_blocksPanel);
    }
    {  // Annotation Styles (docs/commands/annotation_styles.md): stack index 5.
        AnnotationStylesPanel::Hooks sh;
        sh.say = [this](const QString& line) { say(line); };
        sh.askFile = [this] {
            return QFileDialog::getOpenFileName(this, qtr("Import annotation styles"), QString(), qtr("Rhino 3D models (*.3dm)"));
        };
        sh.run = [this](const QString& command, const QString& args) {
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            m_runner.start(command.toStdString(), args.toStdString());
            m_prompt->setFocus();
        };
        dn::startupMark("panels: blocks");
        m_stylesPanel = new AnnotationStylesPanel(m_doc, sh, m_panels);
        m_panels->addWidget(m_stylesPanel);
    }
    // The tallest page must not decide how low the window can be: it would grow past the screen's bottom (the user, 2026-12-15).
    m_panels->setMinimumHeight(160);
    outer->addWidget(m_panels, 1);

    // Panel icon column: Layers, Properties, Named Views, Named CPlanes, and two panels still to be identified from the
    // interface.
    dn::startupMark("panels: annotation styles");
    auto* strip = new QToolBar(panel);
    strip->setOrientation(Qt::Vertical);
    strip->setIconSize(QSize(20, 20));
    strip->setMovable(false);
    auto* group = new QActionGroup(strip);
    int index = 0;
    const QString shown[] = {qtr("Layers"), qtr("Properties"), qtr("Named Views"), qtr("Named CPlanes"), qtr("Blocks"), qtr("Annotation Styles")};
    for (const char* name : {"Layers", "Properties", "Named Views", "Named CPlanes", "Blocks", "Annotation Styles"}) {
        const bool real = index < 6;
        static const char* const artwork[] = {"panel.layers", "edit.properties", "view.named_viewspanel", "view.named_cplane.select", "edit.block_manager",
                                              "drafting.annotationstyles"};
        const QString art = QString::fromLatin1(artwork[index]);
        const QIcon icon = !art.isEmpty() && PlaceholderIcon::hasArtwork(art)
                               ? PlaceholderIcon::forCommand(art, QString::fromLatin1(name), true)
                               : PlaceholderIcon::make(QString::fromLatin1(name), !real);
        QAction* a = strip->addAction(icon, shown[index]);
        a->setToolTip(real ? shown[index] : qtr("Panel (name to be checked): not done yet"));
        if (real) {
            a->setCheckable(true);
            a->setChecked(index == 0);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [this, index] { showPanel(index); });
        }
        ++index;
    }
    dn::startupMark("panels: the strip of buttons");
    addSubDPanel(m_panels, strip, group);  // the SubD panel (docs/commands/subd_panel_display.md): stack index 6
    dn::startupMark("panels: subd");
    addDisplayPanel(m_panels, strip, group);  // the Display panel (docs/commands/display_modes_more.md)
    dn::startupMark("panels: display");
    addCalloutsPanel(m_panels, strip, group);  // the Callouts panel (card 39I2, docs/commands/callout.md §9)
    dn::startupMark("panels: callouts");
    addSchedulePanel(m_panels, strip, group);  // the Schedule panel (card 51B, docs/commands/batch51_light_bim.md)
    dn::startupMark("panels: schedule");
    addDesignOptionsPanel(m_panels, strip, group);  // the Design Options panel (card 51C)
    dn::startupMark("panels: design options");
    addDrawCutPanel(m_panels, strip, group);  // card DCUT-3: the DrawCut panel (a command's own panel)
    dn::startupMark("panels: drawcut");
    addGeneratorSlidersPanel(m_panels, strip, group);  // card GENSLIDER: a code generator's parameters as sliders
    dn::startupMark("panels: generator sliders");
    addMaterialsPanel(m_panels, strip, group);  // card THREE-MAT2: the Materials panel (render_window.md)
    dn::startupMark("panels: materials");
    addTraceryPanel(m_panels, strip, group);  // the Tracery panel (docs/commands/tracery.md section 19)
    dn::startupMark("panels: tracery");
    m_panelActions = group;
    outer->addWidget(strip);
    return panel;
}

// ---------------------------------------------------------------- command area and status bar

QWidget* MainWindow::buildCommandArea()
{
    auto* area = new QWidget(this);
    auto* h = new QHBoxLayout(area);
    h->setContentsMargins(6, 2, 6, 2);
    auto* tag = new QLabel(qtr("Command"), area);
    tag->setStyleSheet(QStringLiteral("color: #888;"));
    tag->setAlignment(Qt::AlignTop);
    h->addWidget(tag);

    auto* v = new QVBoxLayout;
    m_history = new QPlainTextEdit(area);
    m_history->setReadOnly(true);
    // Text in it can be selected and copied with the keyboard (Cmd+C), not only by the right-click menu.
    m_history->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_history->setFocusPolicy(Qt::ClickFocus);
    m_history->setMaximumBlockCount(500);
    m_history->setFixedHeight(64);
    m_history->setFrameShape(QFrame::NoFrame);
    v->addWidget(m_history);

    auto* row = new QHBoxLayout;
    m_promptRow = row;
    m_promptLabel = new QLabel(qtr("Command:"), area);
    // A long prompt never sets the window's least width (fitPromptLabel wraps it instead).
    m_promptLabel->setMinimumWidth(1);
    area->installEventFilter(this);  // resized: the prompt fitted again
    // Options in the prompt are links: clicking one picks it, as if its name had been typed.
    m_promptLabel->setTextFormat(Qt::RichText);
    m_promptLabel->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
    m_promptLabel->setFocusPolicy(Qt::NoFocus);
    connect(m_promptLabel, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link.startsWith(u'w')) {  // WhereIs's options
            whereInput(link == u"w0" ? QStringLiteral("Next") : QStringLiteral("Menu"));
            m_prompt->setFocus();
            return;
        }
        bool ok = false;
        const int i = link.toInt(&ok);
        if (ok && i >= 0) m_runner.chooseOption(std::size_t(i));
        m_prompt->setFocus();
    });
    row->addWidget(m_promptLabel);
    m_prompt = new QLineEdit(area);
    m_prompt->setFrame(false);
    // Matching what is typed: a list above the line, best first; the first is filled in on the line when the
    // typed text begins it. Enter runs the highlighted one, Tab only fills it in.
    m_matches = new QStringListModel(this);
    m_matcher = new QCompleter(m_matches, this);
    m_matcher->setWidget(m_prompt);
    m_matcher->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    m_matcher->setCaseSensitivity(Qt::CaseInsensitive);
    m_matcher->setMaxVisibleItems(12);
    m_matcher->popup()->installEventFilter(this);  // after the completer's own: sees the keys first
    m_matcher->popup()->setItemDelegate(new BriefDelegate([this](const QString& name) { return briefPlace(name); }, m_matcher->popup()));
    // A name clicked in the list runs (keys are handled in eventFilter).
    connect(m_matcher, qOverload<const QString&>(&QCompleter::activated), this, [this](const QString& name) {
        m_prompt->setText(name);
        m_typed = name;
        runTypedCommand();
    });
    connect(m_prompt, &QLineEdit::textEdited, this, &MainWindow::updateMatches);
    connect(m_prompt, &QLineEdit::returnPressed, this, &MainWindow::runTypedCommand);
    // TextObject asks for its text in a window; the letters' outlines come from the system's fonts.
    m_runner.setTextAsker([this]() -> std::optional<dn::TextRequest> {
        const auto settings = TextObjectDialog::ask(this);
        if (!settings) return std::nullopt;
        dn::TextRequest r;
        r.loops = textOutlines(*settings);
        r.output = settings->output;
        r.thickness = settings->thickness;
        return r;
    });
    // Card 39M2c: TextObject's settings given as options (an AI client, a script): the window's last ones, changed by them.
    m_runner.setTextMaker([](const dn::TextGiven& g) -> std::optional<dn::TextRequest> {
        TextSettings s = TextObjectDialog::last();
        s.text = QString::fromStdString(g.text);
        if (!g.font.empty()) s.family = QString::fromStdString(g.font);
        if (g.bold) s.bold = *g.bold;
        if (g.italic) s.italic = *g.italic;
        if (g.height) s.height = *g.height;
        if (g.thickness) s.thickness = *g.thickness;
        if (g.align) s.align = TextSettings::Align(*g.align);
        if (g.output) s.output = *g.output;
        dn::TextRequest r;
        r.loops = textOutlines(s);
        r.output = s.output;
        r.thickness = s.thickness;
        return r;
    });
    // Text and EditText ask for their words in a window.
    m_runner.setAnnotationAsker([this](const dn::AnnotationRequest& start) { return AnnotationTextDialog::ask(this, start); });
    // Smooth asks for its settings in a window; the viewports show the result as they change.
    m_runner.setActiveViewport([this] { return int(m_viewports.indexOf(activeViewport())); });  // clipping planes
    m_runner.setCameraInfo([this] { return cameraInfo(); });  // docs/commands/camera_views.md
    setupGridSnap();  // batch 17, grid_snap card: F8 / F9, the grid commands' hooks (docs/commands/grid_snap.md)
    installTraceryHandles();  // card 47B: a tracery arc's grips in the viewports
    installFieldHandles();  // card 62D: a field object's handles in the viewports
    installPatternPainter();  // card 63A: pattern pieces' segments and seams in the viewports
    // Layer tools (docs/commands/layer_tools.md): the layer picked in the Layers panel, its rows highlighted, the layer
    // states window; the panel's menu runs DupLayer, OneLayerOn ... on its row's layer.
    m_runner.setLayerToolHooks(
        [this] { return m_layersPanel ? m_layersPanel->selectedLayer() : -1; },
        [this](const std::vector<int>& layers) {
            showPanel(0);
            if (m_layersPanel) m_layersPanel->highlightLayers(layers);
        },
        [this] {
            if (!m_layerStates) m_layerStates = new LayerStatesDialog(m_doc, [this](const QString& line) { say(line); }, this);
            m_layerStates->refresh();
            m_layerStates->show();
            m_layerStates->raise();
            m_layerStates->activateWindow();
        });
    if (m_layersPanel)
        m_layersPanel->setRunCommand([this](const QString& name, const QString& args) {
            m_runner.start(name.toStdString(), args.toStdString());
            m_prompt->setFocus();
        });
    m_runner.setSmoothAsker([this](const dn::SmoothSettings& start, std::function<void(const dn::SmoothSettings&)> changed) {
        return SmoothDialog::ask(this, start, [this, changed](const dn::SmoothSettings& s) {
            changed(s);
            const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
            for (auto* v : m_viewports) v->setPreview(pv);
        });
    });
    // Batch 31C (docs/commands/ai_native_plan_check.md): driven by an AI client's request or by played lines (a macro, a
    // script), commands that ask in a window (ReduceMesh, Smooth, QuadRemesh, a file chooser ...) work from their options
    // and the command line instead; the user's own commands still open their windows.
    m_runner.setScriptedCheck([this] { return scriptDriven(); });
    // ReduceMesh asks for its target in a window; the viewports show the reduced meshes as it changes.
    m_runner.setReduceAsker([this](const dn::ReduceRequest& start, long faces, std::function<void(const dn::ReduceRequest&)> changed) {
        return ReduceDialog::ask(this, start, faces, [this, changed](const dn::ReduceRequest& r) {
            changed(r);
            const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
            for (auto* v : m_viewports) v->setPreview(pv);
        });
    });
    // QuadRemesh asks for its settings in a window; Preview shows the quads in the viewports (docs/commands/remesh_ngons.md).
    m_runner.setQuadRemeshAsker([this](const dn::QuadRemeshSettings& start, long faces,
                                       std::function<void(const dn::QuadRemeshSettings&)> changed) {
        return QuadRemeshDialog::ask(this, start, faces, [this, changed](const dn::QuadRemeshSettings& s) {
            changed(s);
            const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
            for (auto* v : m_viewports) v->setPreview(pv);
        });
    });
    // Long work (QuadRemesh, ShrinkWrap) shows its progress after a moment, with Cancel.
    m_runner.setProgress([this](const std::string& what, double fraction) { return showProgress(what, fraction); });
    // CPlane: the active viewport's construction plane set, or stepped back and forth on its history.
    m_runner.setCPlaneSetter(
        [this](const ON_Plane& p) {
            if (ViewportWidget* v = activeViewport()) {
                v->setCPlane(p);
                m_runner.setCPlane(v->cplane());
            }
        },
        [this](int step) {
            ViewportWidget* v = activeViewport();
            if (!v || !v->stepCPlane(step)) return false;
            m_runner.setCPlane(v->cplane());
            return true;
        });
    setupTransformCPlane();  // batch 19: Gumball, RemapCPlane, AutoAlignCPlane, MPlane (solid_split_transform.md)
    // View commands (docs/commands/view_navigation.md): done to the active viewport.
    m_runner.setViewActions([this](const std::string& op, double value) { return viewAction(QString::fromStdString(op), value); });
    // ViewCapture (docs/commands/iso_views_capture.md): the options last used, from the settings.
    {
        QSettings s;
        dn::ViewCaptureSettings& c = dn::rememberedCaptureSettings();
        c.scale = std::clamp(s.value(QStringLiteral("viewcapture/scale"), 1).toInt(), 1, 4);
        c.transparent = s.value(QStringLiteral("viewcapture/transparent"), false).toBool();
        c.grid = s.value(QStringLiteral("viewcapture/grid"), false).toBool();
        c.axes = s.value(QStringLiteral("viewcapture/axes"), false).toBool();
    }
    m_runner.setViewCapture(
        [this]() -> std::pair<int, int> {
            ViewportWidget* vp = activeViewport();
            if (!vp) return {0, 0};
            // The safe frame shown (docs/commands/render_leftovers.md): its size is the picture's.
            if (vp->safeFrameShown()) return {m_doc.docExtras().safeFrame.width, m_doc.docExtras().safeFrame.height};
            return {vp->QWidget::width(), vp->QWidget::height()};
        },
        [this](const dn::ViewCaptureRequest& r) { return captureView(r); },
        [this](const std::string& suggested) -> std::optional<std::string> {
            QString filter;
            QString path = QFileDialog::getSaveFileName(this, qtr("View Capture To File"), QString::fromStdString(suggested),
                                                        QStringLiteral("PNG (*.png);;JPEG (*.jpg)"), &filter);
            if (path.isEmpty()) return std::nullopt;
            if (!path.endsWith(u".png", Qt::CaseInsensitive) && !path.endsWith(u".jpg", Qt::CaseInsensitive) &&
                !path.endsWith(u".jpeg", Qt::CaseInsensitive))
                path += filter.startsWith(u"JPEG") ? QStringLiteral(".jpg") : QStringLiteral(".png");
            return path.toStdString();
        });
    m_runner.setZoomTo([this](const ON_BoundingBox& box) {
        if (ViewportWidget* vp = activeViewport()) vp->zoomTo(box);
    });
    // What: the description in a window of its own, the words selectable, a Copy button for all of them.
    m_runner.setTextWindow([this](const std::string& title, const std::string& text) {
        auto* dlg = new QDialog(this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->setWindowTitle(QString::fromStdString(title));
        auto* layout = new QVBoxLayout(dlg);
        auto* view = new QPlainTextEdit(QString::fromStdString(text), dlg);
        view->setReadOnly(true);
        view->setLineWrapMode(QPlainTextEdit::NoWrap);
        view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        layout->addWidget(view);
        auto* buttons = new QHBoxLayout;
        auto* copy = new QPushButton(qtr("Copy"), dlg);
        auto* close = new QPushButton(qtr("Close"), dlg);
        close->setDefault(true);
        buttons->addStretch();
        buttons->addWidget(copy);
        buttons->addWidget(close);
        layout->addLayout(buttons);
        connect(copy, &QPushButton::clicked, dlg, [view] { QGuiApplication::clipboard()->setText(view->toPlainText()); });
        connect(close, &QPushButton::clicked, dlg, &QDialog::close);
        dlg->resize(620, 420);
        dlg->show();
    });
    // Make2D: how the active viewport (or the one named so) sees the model.
    m_runner.setViewLookup([this](const std::string& name) -> std::optional<dn::Make2DView> {
        if (name.empty()) {
            if (ViewportWidget* v = activeViewport()) return v->make2DView();
            return std::nullopt;
        }
        for (ViewportWidget* v : m_viewports)
            if (v->title().toStdString() == name) return v->make2DView();
        return std::nullopt;
    });
    // SelBoundary, SelRectangular ... (docs/commands/area_select.md): Cmd (or Control) held takes what they find out of
    // the selection.
    m_runner.setDeselectHeld([] {
        return bool(QGuiApplication::queryKeyboardModifiers() & (Qt::ControlModifier | Qt::MetaModifier));
    });
    // SketchPushPull (docs/commands/sketch_push_pull.md): the Control key (Qt's Meta on the Mac) or Option keeps the start
    // face.
#ifdef Q_OS_MACOS
    constexpr Qt::KeyboardModifier controlKey = Qt::MetaModifier;
#else
    constexpr Qt::KeyboardModifier controlKey = Qt::ControlModifier;  // Meta is the Windows key there
#endif
    m_runner.setKeepHeld([controlKey] { return bool(QGuiApplication::queryKeyboardModifiers() & (controlKey | Qt::AltModifier)); });
    // Sketch tools (docs/commands/sketch_edit_tools.md, sketch_groups_paint.md): Shift, Control (Qt's Meta on the Mac),
    // Option and Cmd held.
    // Batch 16 (docs/commands/fillet_drag.md): FilletEdge's preview computed in the background while its arrow is dragged,
    // looked at every 30 ms.
    dn::FilletEdgeCommand::setBackground(true);
    {
        auto* poll = new QTimer(this);
        poll->setInterval(30);
        connect(poll, &QTimer::timeout, this, [this] { pollCommand(); });
        poll->start();
    }
    m_runner.setHeldKeys([controlKey] {
        const Qt::KeyboardModifiers k = QGuiApplication::queryKeyboardModifiers();
        unsigned h = 0;
        if (k & Qt::ShiftModifier) h |= dn::CommandContext::HeldShift;
        if (k & controlKey) h |= dn::CommandContext::HeldControl;
        if (k & Qt::AltModifier) h |= dn::CommandContext::HeldOption;
        if (k & Qt::ControlModifier) h |= dn::CommandContext::HeldCommand;
        return h;
    });
    // NamedView (docs/commands/named_views.md): the active viewport's view with a small picture; one put back on it.
    m_runner.setNamedViewHooks(
        [this](const std::string& name, ON_3dmView& v, std::vector<unsigned char>& png) {
            ViewportWidget* vp = activeViewport();
            if (!vp) return false;
            v = vp->namedView(QString::fromStdString(name));
            png = viewThumbnail(vp);
            return true;
        },
        [this](const ON_3dmView& v, bool animate) {
            ViewportWidget* vp = activeViewport();
            if (!vp) return false;
            vp->applyNamedView(v, animate);
            m_runner.setCPlane(vp->cplane());
            return true;
        });
    // TileFaces' tile picker (batch 23 card F, docs/commands/subd_nodes_tiles.md).
    m_runner.setTileAsker([this](const std::string& current) { return dn::pickTile(this, current); });
    // NamedCPlane Import: the file asked for in a window.
    m_runner.setModelFileAsker([this]() -> std::optional<std::string> {
        const QString f = QFileDialog::getOpenFileName(this, qtr("Import named CPlanes"), QString(),
                                                       qtr("Rhino models (*.3dm)"));
        if (f.isEmpty()) return std::nullopt;
        return f.toStdString();
    });
    // Heightfield (docs/commands/surface_patch_drape.md): the picture asked for in a window, read as grey values.
    m_runner.setImageReader(
        [this]() -> std::optional<std::string> {
            const QString f = QFileDialog::getOpenFileName(this, qtr("Heightfield picture"), QString(),
                                                           qtr("Pictures (*.png *.jpg *.jpeg *.bmp *.tif *.tiff)"));
            if (f.isEmpty()) return std::nullopt;
            return f.toStdString();
        },
        [](const std::string& path) -> std::optional<dn::GrayImage> {
            QImage img(QString::fromStdString(path));
            if (img.isNull()) return std::nullopt;
            dn::GrayImage g;
            g.width = img.width(), g.height = img.height();
            g.values.reserve(size_t(g.width) * size_t(g.height));
            // Batch 15, terrain card (docs/commands/terrain.md): 16-bit grey pictures (TIFF, PNG) keep their 65536 steps.
            if (img.format() == QImage::Format_Grayscale16 || img.depth() == 64) {
                img = img.convertToFormat(QImage::Format_Grayscale16);
                for (int y = 0; y < g.height; ++y) {
                    const auto* line = reinterpret_cast<const quint16*>(img.constScanLine(y));
                    for (int x = 0; x < g.width; ++x) g.values.push_back(float(line[x]) / 65535.f);
                }
                return g;
            }
            img = img.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < g.height; ++y) {
                const auto* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                for (int x = 0; x < g.width; ++x) g.values.push_back(float(qGray(line[x])) / 255.f);  // brightness
            }
            return g;
        });
    setUpVoxelPictures();  // batch 18, voxel card: VoxelFromImage reads pictures in colour (docs/commands/voxel.md)
    setUpBricksTable();    // batch 23, bricks card: BricksParts' parts list (docs/commands/bricks.md)
    setUpProportionsDiagram();  // card 48B: Proportions' diagram window and files (MainWindowProportions.cpp)
    setUpTraceryPlate();  // card 47F: the tracery plate and its replay (MainWindowTraceryPlate.cpp)
    // Text boxes (for picking) measured with the font the viewports draw words in.
    ViewportWidget::installTextMetrics(font());
    m_prompt->installEventFilter(this);
    row->addWidget(m_prompt, 1);
    {  // WhereIs: where a command's button is (what is typed on the line, else asked)
        auto* find = new QToolButton(area);
        find->setIcon(PlaceholderIcon::forCommand(QStringLiteral("tools.where_is"), QStringLiteral("WhereIs"), true));
        find->setIconSize(QSize(18, 18));
        find->setAutoRaise(true);
        find->setFocusPolicy(Qt::NoFocus);
        find->setToolTip(qtr("WhereIs: circles where this command's button is (type the command name on the command line first, or click and then type it)"));
        connect(find, &QToolButton::clicked, this, [this] {
            const QString typed = m_prompt->text().trimmed();
            m_prompt->clear();
            m_typed.clear();
            if (m_matcher) m_matcher->popup()->hide();
            startWhereIs(typed);
            m_prompt->setFocus();
        });
        row->addWidget(find);
        m_whereButton = find;
        find->installEventFilter(this);  // moved or resized: the AI mark lines up again
    }
    v->addLayout(row);
    h->addLayout(v, 1);
    return area;
}

// ---------------------------------------------------------------- object snaps

void MainWindow::loadSnapSettings()
{
    QSettings s;
    m_snap.enabled = s.value(QStringLiteral("osnap/enabled"), true).toBool();
    m_ortho = s.value(QStringLiteral("ortho/enabled"), false).toBool();
    m_gumballOn = s.value(QStringLiteral("gumball/enabled"), true).toBool();
    {
        const QString a = s.value(QStringLiteral("gumball/align"), QStringLiteral("Object")).toString();
        m_gumballAlign = a == u"CPlane" ? dn::GumballAlign::CPlane
                         : a == u"World" ? dn::GumballAlign::World
                                         : dn::GumballAlign::Object;
    }
    if (s.contains(QStringLiteral("osnap/on"))) {
        m_snap.on.clear();
        const QStringList names = s.value(QStringLiteral("osnap/on")).toStringList();
        for (int k = int(dn::SnapKind::End); k <= int(dn::SnapKind::OnPolysrf); ++k)  // card B-A: OnCrv, OnSrf, OnPolysrf too
            if (dn::SnapKind(k) != dn::SnapKind::Track && names.contains(QString::fromLatin1(dn::snapName(dn::SnapKind(k)))))
                m_snap.on.insert(dn::SnapKind(k));
    }
    // The switches of docs/commands/osnap_more.md, kept on this Mac; saved and shown whenever one changes.
    dn::readSnapModes(s.value(QStringLiteral("osnap/modes")).toString().toStdString(), dn::snapModes());
    // The user, 2026-12-07: locked objects snap by default. Saved switches from before kept SnapToLocked=No (the old
    // default), so it is turned on once; after that the user's choice is kept.
    if (!s.value(QStringLiteral("osnap/lockedOnByDefault")).toBool()) {
        dn::snapModes().locked = true;
        s.setValue(QStringLiteral("osnap/lockedOnByDefault"), true);
        if (s.contains(QStringLiteral("osnap/modes"))) s.setValue(QStringLiteral("osnap/modes"), QString::fromStdString(dn::snapModesText(dn::snapModes())));
    }
    // Every window shows the same switches (they are this Mac's, not the model's).
    dn::onSnapModesChanged() = [] {
        QSettings().setValue(QStringLiteral("osnap/modes"), QString::fromStdString(dn::snapModesText(dn::snapModes())));
        for (QWidget* w : QApplication::topLevelWidgets())
            if (auto* mw = qobject_cast<MainWindow*>(w)) {
                if (!dn::snapModes().smartTrack) mw->m_tracker.clear();
                mw->updateSnapStatus();
            }
    };
    // The nudge steps (StepSize, docs/commands/axis_nudges.md), kept on this Mac.
    dn::nudgeSteps().distance = std::max(1e-9, s.value(QStringLiteral("nudge/distance"), 1.0).toDouble());
    dn::nudgeSteps().percent = std::max(1e-9, s.value(QStringLiteral("nudge/percent"), 10.0).toDouble());
    dn::onNudgeStepsChanged() = [](const dn::NudgeSteps& n) {
        QSettings q;
        q.setValue(QStringLiteral("nudge/distance"), n.distance);
        q.setValue(QStringLiteral("nudge/percent"), n.percent);
    };
}

void MainWindow::saveSnapSettings() const
{
    QSettings s;
    s.setValue(QStringLiteral("osnap/enabled"), m_snap.enabled);
    QStringList names;
    for (dn::SnapKind k : m_snap.on) names << QString::fromLatin1(dn::snapName(k));
    s.setValue(QStringLiteral("osnap/on"), names);
}

QWidget* MainWindow::buildOsnapBar()
{
    auto* bar = new QWidget(this);
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(84, 2, 8, 2);
    h->setSpacing(10);
    // A persistent snap's box: ticked as kept in the settings, written back on every change.
    auto kindBox = [this, bar, h](dn::SnapKind kind, const QString& tip) {
        auto* box = new QCheckBox(QString::fromLatin1(dn::snapName(kind)), bar);
        box->setChecked(m_snap.on.count(kind) != 0);
        if (!tip.isEmpty()) box->setToolTip(tip);
        connect(box, &QCheckBox::toggled, this, [this, kind](bool on) {
            if (on) m_snap.on.insert(kind);
            else m_snap.on.erase(kind);
            saveSnapSettings();
        });
        h->addWidget(box);
    };
    for (int k = int(dn::SnapKind::End); k <= int(dn::SnapKind::Project); ++k) {
        const auto kind = dn::SnapKind(k);
        if (kind == dn::SnapKind::Project) {
            // Card 36C (docs/commands/batch36_gaps.md): the persistent OnCrv and OnSrf in the row too (card B-A made them,
            // switched only from the Object Snap toolbar's right click until now).
            kindBox(dn::SnapKind::OnCrv, qtr("OnCrv: with no other snap found, the point lands on the curve or surface edge under the cursor"));
            kindBox(dn::SnapKind::OnSrf, qtr("OnSrf: with no other snap found, the point lands on the surface under the cursor"));
        }
        auto* box = new QCheckBox(QString::fromLatin1(dn::snapName(kind)), bar);
        box->setChecked(m_snap.on.count(kind) != 0);
        if (kind == dn::SnapKind::Project) {
            // ProjectOsnap (docs/commands/osnap_more.md): snap points moved onto the construction plane.
            m_projectBox = box;
            box->setChecked(dn::snapModes().project);
            box->setToolTip(qtr("Project: snapped points are projected onto the construction plane (ProjectOsnap)"));
            connect(box, &QCheckBox::toggled, this, [](bool on) {
                if (dn::snapModes().project == on) return;
                dn::snapModes().project = on;
                if (dn::onSnapModesChanged()) dn::onSnapModesChanged()();
            });
            h->addWidget(box);
            continue;
        }
        if (!dn::snapImplemented(kind)) {
            box->setEnabled(false);
            box->setChecked(false);
            box->setToolTip(qtr("Not done yet"));
        }
        connect(box, &QCheckBox::toggled, this, [this, kind](bool on) {
            if (on) m_snap.on.insert(kind);
            else m_snap.on.erase(kind);
            saveSnapSettings();
        });
        h->addWidget(box);
    }
    h->addStretch(1);
    m_osnapBar = bar;
    // card osnap_oneshot: a right click on the row pops the one-shot snap menu.
    bar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(bar, &QWidget::customContextMenuRequested, this, [this, bar](const QPoint& at) { showOneShotMenu(bar->mapToGlobal(at)); });
    bar->setVisible(dn::snapModes().showBar);  // ShowOsnap
    return bar;
}

void MainWindow::exportSelected()
{
    // Export (docs/commands/mesh_and_export.md): the chosen objects, to a file picked here.
    exportObjects(m_doc.selected(), QString::fromUtf8(QT_TRANSLATE_NOOP("DNURBS", "Export Selected")));
}

void MainWindow::exportObjects(const std::vector<dn::ObjectId>& ids, const QString& title)
{
    if (ids.empty()) {
        if (title != u"Export Selected") say(qtr("Nothing shown to export."));
        return;
    }
    QString filter;
    const QString path = QFileDialog::getSaveFileName(this, qtr(title), QString(),
                                                      QStringLiteral("STEP (*.step *.stp);;IGES (*.igs *.iges);;IFC (*.ifc);;STL (*.stl);;OBJ (*.obj);;SketchUp (*.skp);;glTF binary (*.glb);;glTF (*.gltf);;USD (*.usda);;USDZ (*.usdz)"),
                                                      &filter);  // i18n: not shown
    if (path.isEmpty()) return;
    QString file = path;
    // Card 71A: glTF and USD through core/SceneExport.h (Quality Medium, SubD as cages, no curves; ExportGltf / ExportUsd
    // take options).
    for (const char* ext : {".glb", ".gltf", ".usda", ".usdz"})
        if (file.endsWith(QLatin1String(ext), Qt::CaseInsensitive) || (!file.contains(u'.') && filter.contains(QLatin1String(ext)))) {
            if (!file.endsWith(QLatin1String(ext), Qt::CaseInsensitive)) file += QLatin1String(ext);
            dn::SceneExportOptions so;
            so.docFolder = documentFolder().toStdString();  // card UVMAT: to find an image stored by its relative path
            say(QString::fromStdString(dn::exportScene(m_doc, ids, file.toStdString(), so).report));
            return;
        }
    // Card STEP-IGES (docs/commands/step_iges.md): exact surfaces through OCCT, read back and compared.
    for (const char* ext : {".step", ".stp", ".igs", ".iges", ".ifc"})  // card IFC: .ifc, its own writer in the core
        if (file.endsWith(QLatin1String(ext), Qt::CaseInsensitive) || (!QFileInfo(file).fileName().contains(u'.') && filter.contains(QLatin1String(ext)))) {
            if (!file.endsWith(QLatin1String(ext), Qt::CaseInsensitive)) file += QLatin1String(ext);
            std::string answer;
            QGuiApplication::setOverrideCursor(Qt::WaitCursor);
            dn::exportFile(m_doc, ids, file.toStdString(), 1, answer);
            QGuiApplication::restoreOverrideCursor();
            say(QString::fromStdString(answer));
            return;
        }
    // docs/commands/skp.md: SketchUp, written in a process of its own (a big model takes a while).
    if (file.endsWith(u".skp", Qt::CaseInsensitive) || (!file.contains(u'.') && filter.contains(u".skp"))) {
        if (!file.endsWith(u".skp", Qt::CaseInsensitive)) file += QStringLiteral(".skp");
        std::string answer;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        dn::exportFile(m_doc, ids, file.toStdString(), 1, answer);
        QGuiApplication::restoreOverrideCursor();
        say(QString::fromStdString(answer));
        return;
    }
    if (!file.endsWith(u".stl", Qt::CaseInsensitive) && !file.endsWith(u".obj", Qt::CaseInsensitive))
        file += filter.startsWith(u"OBJ") ? QStringLiteral(".obj") : QStringLiteral(".stl");
    std::string report;
    dn::exportFile(m_doc, ids, file.toStdString(), 1, report);
    say(QString::fromStdString(report));
}

void MainWindow::installStatusFit()
{
    // Card 77S: after every switch is in the bar. The AI mark goes right under the WhereIs button at the end of the
    // command line, as wide (the user, 2026-11-14), when that place is free.
    m_statusFit = new StatusBarFit(statusBar(), m_pickMode, m_layerStatus, m_readout);
    m_statusFit->setBadge(m_aiBadge, m_aiBadgeSlot, [this] {
        // Through the window: the status bar is not one of the button's parents (修正 2026-11-24, the user: the mark sat
        // off to the right, cut by the window's edge; mapTo straight to the status bar only warned and gave a wrong place).
        const QPoint at = statusBar()->mapFrom(this, m_whereButton->mapTo(this, QPoint(0, 0)));
        return QRect(at, m_whereButton->size());
    });
    // What the right click on these offers, under their lines in the » menu.
    if (m_autoAlignButton)
        m_statusFit->setExtras(m_autoAlignButton, [this](QMenu* menu) {
            QAction* a = menu->addAction(qtr("Auto CPlane: Sticky"));
            a->setCheckable(true);
            a->setChecked(dn::autoAlignCPlane().sticky);
            connect(a, &QAction::toggled, this, [](bool on) {
                dn::autoAlignCPlane().sticky = on;
                if (dn::onAutoAlignCPlaneChanged()) dn::onAutoAlignCPlaneChanged()();
            });
        });
    if (m_historyButton)
        m_statusFit->setExtras(m_historyButton, [this](QMenu* menu) {
            QAction* a = menu->addAction(qtr("Record History: Always"));
            a->setCheckable(true);
            a->setChecked(dn::historySettings().always);
            connect(a, &QAction::triggered, this, [this] { toggleHistoryAlways(); });
        });
}

void MainWindow::updateLayerStatus()
{
    if (!m_layerStatus) return;
    const int i = m_doc.currentLayer();
    if (i < 0 || i >= int(m_doc.layers().size())) return;
    const dn::Layer& l = m_doc.layers()[size_t(i)];
    const QString name = QString::fromStdString(l.name);
    if (m_layerStatus->property("fullText").toString() == QStringLiteral("■ ") + name && m_layerStatus->property("rgb").toUInt() == unsigned(l.color)) return;
    m_layerStatus->setProperty("fullText", QString(QStringLiteral("■ ") + name));
    m_layerStatus->setText(QStringLiteral("■ ") + name);  // StatusBarFit shortens a long one in a narrow window
    m_layerStatus->setProperty("rgb", unsigned(l.color));
    m_layerStatus->setStyleSheet(QStringLiteral("QToolButton { color: rgb(%1,%2,%3); } QToolButton::menu-indicator { width: 0; }")
                                     .arg(l.color.Red()).arg(l.color.Green()).arg(l.color.Blue()));
}

void MainWindow::buildStatusBar()
{
    auto* sb = statusBar();
    sb->setSizeGripEnabled(false);
    auto add = [sb](QWidget* w) { sb->addWidget(w); };
    if (sb->layout()) sb->layout()->setSpacing(2);
    // Compact buttons with a thin frame of their own (the platform's frame ignores padding), so the whole bar fits a
    // narrower window (the user, 2026-11-14: move them left; the bar ran past the window's right edge).
    sb->setStyleSheet(QStringLiteral("QStatusBar QToolButton { border: 1px solid #c4c4c4; border-radius: 3px; padding: 1px 3px;"
                                     " background: #f7f7f7; margin: 0; }"
                                     "QStatusBar QToolButton:pressed { background: #e2e2e2; }"));
    auto* caption = new QLabel(QStringLiteral(" CPlane "));
    caption->setObjectName(QStringLiteral("cplaneCaption"));  // the names: StatusBarFit's order of giving way (card 77S)
    add(caption);
    m_coords = new QLabel(QStringLiteral("x 0.00  y 0.00  z 0.00"));
    m_coords->setObjectName(QStringLiteral("coords"));
    add(m_coords);
    // A fixed width (never squeezed by the buttons after it), measured in the font it has on the status bar.
    m_coords->ensurePolished();
    m_coords->setFixedWidth(m_coords->fontMetrics().horizontalAdvance(QStringLiteral("x -0000.00  y -0000.00  z -0000.00")) + 8);
    // Length, angle or factor of what the running command would do (empty when idle).
    m_readout = new ElidedLabel;
    m_readout->setObjectName(QStringLiteral("readout"));
    // Placed after the buttons (below), taking the room that is left, so it does not push them right while empty (the
    // user, 2026-11-14: move them left).
    // No room while empty; as wide as its text while a command shows one (the placeholder switches before it give way).
    // Takes the room left after the buttons (stretch 1), and StatusBarFit keeps some for it in a narrow window (card 77S).
    m_readout->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    // The model's units: a click lists the others; changing asks whether to scale the model (the user, 2026-11-14: switch
    // between m, cm and mm). It shows the file's own units (it said Millimeters whatever the file was).
    m_unitsButton = new QToolButton;
    m_unitsButton->setObjectName(QStringLiteral("unitsButton"));
    m_unitsButton->setAutoRaise(true);
    m_unitsButton->setFocusPolicy(Qt::NoFocus);
    connect(m_unitsButton, &QToolButton::clicked, this, [this] { chooseUnits(); });
    add(m_unitsButton);
    // The current layer, in its colour; a click lists the layers to make one current.
    m_layerStatus = new QToolButton;
    m_layerStatus->setObjectName(QStringLiteral("layerStatus"));
    m_layerStatus->setAutoRaise(true);
    m_layerStatus->setPopupMode(QToolButton::InstantPopup);
    m_layerStatus->setToolTip(qtr("Current layer (click to change)"));
    auto* layerMenu = new QMenu(m_layerStatus);
    connect(layerMenu, &QMenu::aboutToShow, this, [this, layerMenu] {
        layerMenu->clear();
        for (int i = 0; i < int(m_doc.layers().size()); ++i) {
            QAction* a = layerMenu->addAction(QString::fromStdString(m_doc.layers()[size_t(i)].name),
                                              this, [this, i] { m_layersPanel->clicked(i, LayersPanel::Current); });
            a->setCheckable(true);
            a->setChecked(i == m_doc.currentLayer());
        }
    });
    m_layerStatus->setMenu(layerMenu);
    add(m_layerStatus);
    updateLayerStatus();
    updateUnitsStatus();
    for (const QString& t : m_reg.layout().statusToggles) {
        auto* b = new QToolButton;
        static const QHash<QString, QString> kNames{{QStringLiteral("Ortho"), QStringLiteral("orthoButton")},
                                                    {QStringLiteral("Planar"), QStringLiteral("planarButton")},
                                                    {QStringLiteral("Osnap"), QStringLiteral("osnapButton")},
                                                    {QStringLiteral("SmartTrack"), QStringLiteral("smartTrackButton")},
                                                    {QStringLiteral("Gumball (CPlane)"), QStringLiteral("gumballButton")},
                                                    {QStringLiteral("Auto CPlane (Object)"), QStringLiteral("autoCPlaneButton")},
                                                    {QStringLiteral("Record History"), QStringLiteral("recordHistoryButton")},
                                                    {QStringLiteral("Filter"), QStringLiteral("filterButton")}};
        b->setObjectName(kNames.value(t));
        b->setText(qtr(t));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setChecked(t.startsWith(u"Gumball"));  // Gumball is on in a new document
        b->setStyleSheet(QStringLiteral("QToolButton:checked { font-weight: bold; background: #dcdcdc; }"));
        b->setToolTip(qtr("%1: the switch works, but the feature is not done yet", qtr(t)));
        if (t == u"Ortho") {
            // Ortho: points go straight along the construction plane's x or y from the previous point.
            b->setChecked(m_ortho);
            b->setToolTip(qtr("Ortho: orthogonal (hold Shift to switch it for a moment)"));
            connect(b, &QToolButton::toggled, this, [this](bool on) {
                m_ortho = on;
                QSettings().setValue(QStringLiteral("ortho/enabled"), on);
            });
            gridSnapStatusButton(b, true);  // batch 17, grid_snap card: F8, OrthoAngle in the tip
        }
        if (t == u"Grid Snap") gridSnapStatusButton(b, false);
        if (t.startsWith(u"Auto CPlane")) autoAlignStatusButton(b);  // batch 19: AutoAlignCPlane (solid_split_transform.md)  // batch 17, grid_snap card: snaps to the grid, F9
        if (t.startsWith(u"Gumball")) {
            m_gumballButton = b;
            b->setChecked(m_gumballOn);
            b->setToolTip(qtr("Gumball: shows the gumball on selected objects"));
            connect(b, &QToolButton::toggled, this, [this](bool on) {
                m_gumballOn = on;
                QSettings().setValue(QStringLiteral("gumball/enabled"), on);
                updateGumball();
            });
        }
        if (t == u"SmartTrack") {
            // SmartTrack (docs/commands/osnap_more.md): guides through snap points the cursor rested on.
            m_smartTrackButton = b;
            b->setChecked(dn::snapModes().smartTrack);
            b->setToolTip(qtr("SmartTrack: pause on a snap point to remember it; the cursor then snaps to the horizontal, vertical and extension lines through it"));
            connect(b, &QToolButton::toggled, this, [](bool on) {
                if (dn::snapModes().smartTrack == on) return;
                dn::snapModes().smartTrack = on;
                if (dn::onSnapModesChanged()) dn::onSnapModesChanged()();
            });
        }
        if (t == u"Osnap") {
            // The master switch for object snaps; the snap kinds are chosen in the bar above.
            m_osnapButton = b;
            b->setChecked(m_snap.enabled);
            b->setToolTip(qtr("Osnap: object snaps on or off"));
            connect(b, &QToolButton::toggled, this, [this](bool on) {
                m_snap.enabled = on;
                saveSnapSettings();
            });
        }
        add(b);
    }
    updateSnapStatus();  // DisableOsnap's grey Osnap (docs/commands/osnap_more.md)
    addSubDStatus(sb);  // the gumball's rotation snap (docs/commands/subd_keys_modes.md)
    addPickModeSwitch(sb);  // card 77R: Object, Point, Edge, Face (docs/commands/direct_pick_drag.md)
    sb->addWidget(m_readout, 1);
    setGumballAlign(m_gumballAlign, false);  // the button shows the alignment
    // The done/to-make count at the right end is gone (the user, 2026-11-24: all commands done).
    // While AI control is on: a blue "AI" mark; a click turns control off.
    m_aiBadge = new QToolButton(sb);
    m_aiBadge->setObjectName(QStringLiteral("aiBadge"));
    m_aiBadge->setText(QStringLiteral("AI"));
    m_aiBadge->setAutoRaise(true);
    m_aiBadge->setToolTip(qtr("AI control is on: an AI client on this computer can see and work this window. Click to turn it off."));
    // The same frame and height as the status bar's other buttons, filled blue (the user, 2026-11-14: as tall as the
    // buttons on the left), and right under the WhereIs button at the end of the command line, as wide (the user: its left
    // edge level with WhereIs's). Placed by hand (StatusBarFit), not by the status bar's layout; an empty slot in the
    // layout keeps its room so nothing runs under it.
    m_aiBadge->setStyleSheet(QStringLiteral("QToolButton { color: white; background: #2f7de1; border: 1px solid #1f63bd; border-radius: 3px;"
                                            " padding: 1px 0; margin: 0; font-weight: bold; }"
                                            "QToolButton:hover { background: #2a70cb; }"));
    m_aiBadge->setVisible(false);
    m_aiBadgeSlot = new QWidget(sb);
    m_aiBadgeSlot->setObjectName(QStringLiteral("aiBadgeSlot"));
    m_aiBadgeSlot->setVisible(false);
    sb->addPermanentWidget(m_aiBadgeSlot);
    connect(m_aiBadge, &QToolButton::clicked, this, [this] { setAiControl(false); });
}

// ---------------------------------------------------------------- commands

std::vector<unsigned char> MainWindow::viewThumbnail(ViewportWidget* vp)
{
    // About 192 pixels across, the viewport's shape; drawn as ViewCaptureToFile draws (its own display mode).
    const double aspect = double(std::max(vp->height(), 1)) / std::max(vp->width(), 1);
    ViewportWidget::CaptureOptions o;
    o.width = 192;
    o.height = std::clamp(int(std::lround(192 * aspect)), 32, 256);
    const QImage img = vp->capture(o);
    if (img.isNull()) return {};
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "PNG");
    return std::vector<unsigned char>(png.begin(), png.end());
}

void MainWindow::showPanel(int index)
{
    if (!m_panels) return;
    m_panels->setCurrentIndex(index);
    if (m_balloonPanel && m_panels->currentWidget() != m_balloonPanel) m_balloonPanelPinned = false;  // closed (docs/commands/balloon.md)
    if (m_panelActions && index < int(m_panelActions->actions().size())) m_panelActions->actions()[index]->setChecked(true);
    if (index == 1 && m_propertiesPanel) m_propertiesPanel->refresh();
    if (index == 5 && m_stylesPanel) m_stylesPanel->refresh();
}

bool MainWindow::runPanelCommand(const QString& name)
{
    // ShadowSettings alone (docs/commands/shadows.md): its window; with options it runs on the command line.
    if (name.trimmed().compare(QStringLiteral("ShadowSettings"), Qt::CaseInsensitive) == 0) {
        showShadowDialog();
        return true;
    }
    if (runSubDPanelCommand(name)) return true;  // SubDPanel (docs/commands/subd_panel_display.md)
    if (runTraceryPanelCommand(name)) return true;  // TraceryPanel (docs/commands/tracery.md section 19)
    if (runBalloonPanelCommand(name)) return true;  // BalloonPanel (docs/commands/balloon.md, 修正 2026-11-17)
    if (runLayoutsCommand(name)) return true;    // Layouts (docs/commands/layouts_details.md)
    if (runNamedPanelCommand(name)) return true;  // docs/commands/panels_named.md
    if (runViewsWindowsCommand(name)) return true;  // docs/commands/views_windows.md
    if (runScriptingCommand(name)) return true;  // docs/commands/scripting_extensions.md
    if (runNodesCommand(name)) return true;  // docs/commands/nodes.md
    if (runDiagramCommand(name)) return true;  // docs/commands/diagram.md (card 41B)
    if (runDiagramViewsCommand(name)) return true;  // card 51D: DiagramViews
    if (runAnalysisCommand(name)) return true;  // docs/commands/diagram.md, section 11 (card 41F)
    if (runRecipeCommand(name)) return true;    // card 45F: ExplodedAssembly
    if (runArchitectureToolsCommand(name)) return true;  // card 45H: the Architecture window
    if (runImageTo3DCommand(name)) return true;  // card I3D: the Image to 3D window
    if (runRenderWindowCommand(name)) return true;  // card THREE-RENDER: the render window
    if (runPresentationBoardCommand(name)) return true;  // card SHOW-BOARD: the Presentation Board window
    if (runStyleSheetCommand(name)) return true;  // card 49F: ArchStyleSheet
    if (runFormStyleCommand(name)) return true;  // card 61D: FormStyle alone opens the Form language window
    if (runJewelryStyleCommand(name)) return true;  // card 66A: JewelryStyle alone opens the Jewelry window
    if (runVehicleDesignCommand(name)) return true;  // card 67E: VehicleDesign opens the Vehicle window
    if (runGeneratorsCommand(name)) return true;  // card CODEGEN: RunGenerator alone opens the model's generators
    if (runAssetsCommand(name)) return true;  // card 71E: AssetLibrary, SaveAsAsset
    if (runNodeToolsCommand(name)) return true;  // card 71F: MakeNodeTool
    if (runNodeUiCommand(name)) return true;  // card 72A: NodeUI, ToolPanel
    if (runPluginsCommand(name)) return true;  // docs/commands/plugins.md
    // The Named Views panel's button (docs/commands/named_views.md): shown, or back to Layers when it already is.
    if (name.compare(QStringLiteral("NamedViewspanel"), Qt::CaseInsensitive) == 0 ||
        name.compare(QStringLiteral("NamedViews"), Qt::CaseInsensitive) == 0) {
        showPanel(m_panels && m_panels->currentWidget() == m_namedViewsPanel ? 0 : 2);
        return true;
    }
    // BlockManager (docs/commands/blocks.md): the Blocks panel, or back to Layers when it already shows.
    if (name.compare(QStringLiteral("BlockManager"), Qt::CaseInsensitive) == 0) {
        showPanel(m_panels && m_panels->currentWidget() == m_blocksPanel ? 0 : 4);
        return true;
    }
    // Annotationstyles / EditAnnotationStyles (docs/commands/annotation_styles.md): the Annotation Styles panel.
    if (name.compare(QStringLiteral("Annotationstyles"), Qt::CaseInsensitive) == 0 ||
        name.compare(QStringLiteral("EditAnnotationStyles"), Qt::CaseInsensitive) == 0) {
        showPanel(5);
        return true;
    }
    // Layer (docs/commands/layer_tools.md): the Layers panel shown, brought to the front.
    if (name.trimmed().compare(QStringLiteral("Layer"), Qt::CaseInsensitive) == 0) {
        showPanel(0);
        // Batch 30C (docs/commands/ai_native_schema.md): the layers listed too, as the command does without a window, so
        // a script or an MCP client reads them.
        say(QString::fromStdString(dn::layerListing(m_doc)));
        return true;
    }
    if (name.compare(QStringLiteral("Properties"), Qt::CaseInsensitive) == 0 ||
        name.compare(QStringLiteral("PropertiesPage"), Qt::CaseInsensitive) == 0) {
        showPanel(1);
        return true;
    }
    // Card 62A: EditModifiers alone shows the Properties panel's modifier list (with options it runs on the command line).
    if (name.trimmed().compare(QStringLiteral("EditModifiers"), Qt::CaseInsensitive) == 0 && !headless()) {
        showPanel(1);
        if (m_propertiesPanel) m_propertiesPanel->showModifiers();
        return true;
    }
    return false;
}

void MainWindow::say(const QString& line)
{
    // Card 77G: shown in the interface's language ("Command: Box" is 命令：Box); kept as said, since MCP and the tools read
    // the kept lines back.
    m_history->appendPlainText(qtrShownLines(line));
    addHistoryLine(line);  // CommandHistory keeps all of it (docs/commands/tools_files.md)
    if (m_sayCapture) m_sayCapture->append(line);  // card I3D: the Image to 3D window reads Import's answer
}

void MainWindow::runAction(const QString& actionId)
{
    // The node editor in front: Cmd+Z, Shift+Cmd+Z, Cmd+X/C/V reach this menu bar first on the Mac (the user, 2026-11-19:
    // no Cmd+Z in the node editor; the model was undone instead).
    if (m_nodeEditor) {
        static const QHash<QString, QString> kEdit{{QStringLiteral("edit.undo"), QStringLiteral("Undo")},
                                                   {QStringLiteral("edit.redo"), QStringLiteral("Redo")},
                                                   {QStringLiteral("edit.cut"), QStringLiteral("Cut")},
                                                   {QStringLiteral("edit.copy_to_clipboard"), QStringLiteral("Copy")},
                                                   {QStringLiteral("edit.paste"), QStringLiteral("Paste")}};
        if (const auto it = kEdit.constFind(actionId); it != kEdit.cend() && m_nodeEditor->menuEdit(*it)) return;
    }
    if (storyboardMenuEdit(actionId)) return;  // card 39X3: Cmd+Z in the storyboard's text field is the text's
    const Command* c = m_reg.commandForAction(actionId);
    // Card PAUSEAI (MainWindowPausedAi.cpp): an AI client (a button pressed through the control channel, a line it plays)
    // does not start a paused command; the user's own clicks are not touched.
    if (c)
        if (const QString why = pausedForAi(c->name); !why.isEmpty()) {
            say(QStringLiteral("[AI] ") + why);  // i18n: as is (the channel's own lines are English)
            return;
        }
    if (m_markup) {  // the model stays as it is while marking up; Undo takes back a mark
        if (c && c->name == u"Undo") m_markup->undoMark();
        return;
    }
    if (!c) {
        say(qtr("%1: no such action in the registry", actionId));
        return;
    }
    const Action* a71 = m_reg.action(actionId);
    const bool args71 = a71 && !a71->args.isEmpty();
    const ActionsWindowLine line71(this, args71 ? c->name + u' ' + a71->args : c->name, args71);  // card 71D
    if (balloonLabAction(c->name)) return;  // BalloonLab: its own Undo, Redo, Delete, SelAll (docs/commands/balloon.md)
    // Sculpt: Undo and Redo take back or make again its strokes and Sculpt goes on (docs/commands/sculpt.md).
    if (m_runner.active() && m_runner.prompt().sculpt && (c->name == u"Undo" || c->name == u"Redo")) {
        m_runner.typed(c->name.toStdString());
        replayHover();
        return;
    }
    // The Sculpt toolbar's mask buttons and Subdivide Patch act inside Sculpt as its panel's buttons do, without ending it
    // (the user, 2026-11-18).
    if (m_runner.active() && m_runner.prompt().sculpt &&
        (c->name == u"MaskClear" || c->name == u"MaskInvert" || c->name == u"MaskByCavity" || c->name == u"SculptSubdividePatch")) {
        m_runner.typed(c->name == u"SculptSubdividePatch" ? std::string("Subdivide") : c->name.toStdString());
        replayHover();
        return;
    }
    // While a command runs, Undo takes back its last step when it has steps; else it only cancels the command. It never
    // takes the model's step before it too (the user, 2026-12-13: Cmd+Z in Membrane went back to the plane it began with).
    if (m_runner.active() && (c->name == u"Undo" || c->name == u"Redo")) {
        const dn::Prompt& p = m_runner.prompt();
        const std::string word = c->name.toStdString();
        const bool own = std::any_of(p.options.begin(), p.options.end(), [&](const dn::OptionState& o) { return o.name == word; });
        if (own || p.backspaceTyped == "Undo") m_runner.typed(word);
        else if (c->name == u"Undo") m_runner.end();
        replayHover();
        return;
    }
    if (runZoom(actionId) || runZoom(c->id)) return;
    // Card B-A (docs/commands/buttons_finish.md): the button's option goes with the name from here on.
    const Action* withArgs = m_reg.action(actionId);
    const QString args = withArgs ? withArgs->args : QString();
    const QString named = args.isEmpty() ? c->name : c->name + u' ' + args;
    // WalkAbout's buttons while WalkAbout runs: the step (or step size) taken in it, the walk goes on.
    if (!args.isEmpty() && c->name == u"WalkAbout" && m_runner.active() && m_runner.runningName() == "WalkAbout") {
        m_runner.typed(args.toStdString());
        return;
    }
    // SmartTrack, Options: Options at its Modeling Aids page (SmartTrack is there).
    if (c->name == u"SmartTrack" && args.compare(QStringLiteral("Options"), Qt::CaseInsensitive) == 0) {
        runSettingsCommand(QStringLiteral("Options Modeling Aids"));
        return;
    }
    if (runSnapToggleTyped(named)) return;  // docs/commands/osnap_more.md: a running command goes on (ShowOsnap Hide ...)
    if (oneShotAction(actionId, c->name)) return;  // card osnap_oneshot
    // NewFloatingViewport, Perspective: the projection given; Layer with an option (Current, On All) is the command's.
    if (!args.isEmpty() && c->name == u"NewFloatingViewport" && runViewsWindowsCommand(named)) return;
    // Containers with a container's name (card 39A): that panel, toolbar or sidebar page shown.
    if (!args.isEmpty() && c->name == u"Containers" && runViewsWindowsCommand(named)) return;
    // Card 77G: Tools > Script > Run... (ScriptEditor, Run): a script picked and run, not only the editor opened.
    if (!args.isEmpty() && c->name == u"ScriptEditor" && runScriptingCommand(named)) return;
    if (!(c->name == u"Layer" && !args.isEmpty()) && runPanelCommand(c->name)) return;
    const Action* a = withArgs;
    // NamedView and NamedCPlane from their buttons (no option given): their panel shows too (docs/commands/named_views.md).
    if (!a || a->args.isEmpty()) {
        if (c->id == u"view.named_view") showPanel(2);
        else if (c->id == u"view.named_cplane") showPanel(3);
    }
    // A way of running a command that was checked and is not done yet (e.g. Circle, AroundCurve).
    if (a && !a->args.isEmpty() && a->status && (*a->status == CommandStatus::Planned || *a->status == CommandStatus::Skip)) {
        say(qtr("%1, %2: %3").arg(c->name, a->args, Registry::statusText(*a->status)));
        return;
    }
    if (runSettingsCommand(named)) return;  // docs/commands/document_settings.md (Options View, Options Modeling Aids ...)
    if (runToolsFileCommand(a && !a->args.isEmpty() ? c->name + u' ' + a->args : c->name)) return;  // tools_files.md
    if (runFileCommand(c->name)) return;
    if (runClipboardCommand(c->name)) return;
    // Shade, All (docs/commands/display_modes_more.md): every viewport, as Shadeallviewports.
    if (actionId == u"view.shade.all" && runDisplayMoreCommand(QStringLiteral("view.shadeallviewports"))) return;
    if (runDisplayCommand(c->id)) return;
    if (dn::createCommand(c->name.toStdString())) {
        m_runner.start(c->name.toStdString(), a ? a->args.toStdString() : std::string());
        m_prompt->setFocus();
        return;
    }
    const QString opts = (a && !a->args.isEmpty()) ? qtr(" (options: %1)", a->args) : QString();
    switch (c->status) {
    case CommandStatus::Done:
    case CommandStatus::Partial:
        // No command is implemented yet; this is where the command system will dispatch.
        say(qtr("%1%2: not yet connected to the command system").arg(c->name, opts));
        break;
    default: {
        // These renderer commands are not made: pictures come from the Render Window, or from AI from a view set up here.
        const QString why = c->status == CommandStatus::Skip &&
                                    (c->id.startsWith(QStringLiteral("render.")) || c->id == QStringLiteral("view.render_settings"))
                                ? qtr(" (not made: use the Render Window, or set up a view here and make the picture with AI)")
                                : QString();
        say(qtr("%1%2: %3%4").arg(c->name, opts, Registry::statusText(c->status), why));
        break;
    }
    }
}

QWidget* MainWindow::matchList() const
{
    return m_matcher && m_matcher->popup()->isVisible() ? m_matcher->popup() : nullptr;
}

std::vector<std::string> MainWindow::matchCandidates() const
{
    std::vector<std::string> names;
    if (m_where.active) {  // WhereIs: any command's name (done or not), or its options
        if (!m_where.asking) return {"Next", "Menu"};
        for (const QString& n : m_reg.commandNames()) names.push_back(n.toStdString());
        return names;
    }
    if (m_runner.active()) {  // a command runs: its options
        for (const auto& o : m_runner.prompt().options) names.push_back(o.name);
        // card osnap_oneshot: at a point prompt the one-shot snaps too, so "Perp" stays Perp (not Perpendicular).
        if (dn::promptWantsPoint(m_runner.prompt()))
            for (dn::OneShot k : dn::oneShotMenu()) names.push_back(dn::oneShotName(k));
        return names;
    }
    for (const QString& n : m_reg.workingCommandNames()) names.push_back(n.toStdString());
    for (const std::string& n : dn::implementedCommands())
        if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
    names.push_back("Markup");
    names.push_back("AIRender");
    names.push_back("WhereIs");
    // card osnap_oneshot: "End" typed is End (it says it only works while picking points), not EndBulge.
    for (dn::OneShot k : dn::oneShotMenu())
        if (std::find(names.begin(), names.end(), dn::oneShotName(k)) == names.end()) names.push_back(dn::oneShotName(k));
    return names;
}

void MainWindow::updateMatches(const QString& text)
{
    // What the user typed: the line up to a filled-in completion (none when they deleted into it).
    const bool grew = text.size() > m_typed.size() && text.startsWith(m_typed, Qt::CaseInsensitive);
    m_typed = text;
    const std::string typed = text.trimmed().toStdString();
    if (typed.empty()) {
        m_matcher->popup()->hide();
        return;
    }
    // Commands used lately come first among equals.
    std::map<std::string, int> uses;
    for (const std::string& line : m_runner.recentLog())
        if (line.rfind("Command: ", 0) == 0) ++uses[line.substr(9, line.find(' ', 9) == std::string::npos ? std::string::npos : line.find(' ', 9) - 9)];
    const std::vector<std::string> found = dn::matchNames(typed, matchCandidates(), uses, 12);
    QStringList list;
    for (const auto& n : found) list << QString::fromStdString(n);
    m_matches->setStringList(list);
    if (list.isEmpty()) {
        m_matcher->popup()->hide();
        return;
    }
    // Filled in on the line, the rest selected so typing on replaces it (commands only: an option's value may be
    // a number or point that merely starts like a name).
    if (grew && !m_runner.active() && dn::beginsName(typed, found.front()) && text.size() < list.front().size()) {
        m_prompt->setText(text + list.front().mid(text.size()));
        m_prompt->setSelection(int(text.size()), int(list.front().size() - text.size()));
    }
    // Above the command line (it sits at the bottom of the window), as wide as the longest name needs.
    QAbstractItemView* view = m_matcher->popup();
    const int rows = std::min(int(list.size()), m_matcher->maxVisibleItems());
    const int rowHeight = std::max(view->sizeHintForRow(0), m_prompt->fontMetrics().height() + 4);
    const int height = rows * rowHeight + 2 * view->frameWidth() + 2;
    const int width = std::max(260, view->sizeHintForColumn(0) + 40);
    const int x = 0;
    m_matcher->complete(QRect(x, -height - 3, width, 1));  // (a rectangle of no height would count as none)
    m_matcher->popup()->setCurrentIndex(m_matches->index(0, 0));
}

void MainWindow::runTypedCommand()
{
    if (m_matcher) m_matcher->popup()->hide();
    QString text = m_prompt->text().trimmed();
    // Batch 32E: a command's whole name typed, with another (working) name filled in after it ("Render" + "ed"): the
    // name typed, so it answers that DNURBS does not make it rather than running Rendered.
    if (m_prompt->hasSelectedText() && m_prompt->selectionStart() + m_prompt->selectedText().size() == m_prompt->text().size() &&
        !m_runner.active() && !m_where.active && m_reg.commandByName(m_typed.trimmed()))
        text = m_typed.trimmed();
    m_prompt->clear();
    m_typed.clear();
    if (pointPickTyped(text)) return;  // card 44G
    const ActionsWindowLine line71(this, text);  // card 71D: a window command typed is recorded as its line
    if (!m_runner.active() && runActionsCommand(text.section(u' ', 0, 0), text.section(u' ', 1).trimmed())) return;  // card 71D: NodeSet
    // Card 46A: "Units=Meters" (written as an option is) is Units with Meters.
    if (!m_runner.active() && text.startsWith(QStringLiteral("Units="), Qt::CaseInsensitive)) text = QStringLiteral("Units ") + text.mid(6);
    if (m_where.active) {
        whereInput(text);
        return;
    }
    if (!m_runner.active() && text.section(u' ', 0, 0).compare(QStringLiteral("WhereIs"), Qt::CaseInsensitive) == 0) {
        startWhereIs(text.section(u' ', 1).trimmed());
        return;
    }
    if (oneShotTyped(text)) return;  // card osnap_oneshot: End, Mid ... (before a name is matched to a command)
    if (!m_runner.active() && runToolsFileCommand(text)) return;  // docs/commands/tools_files.md
    if (!m_runner.active() && runSettingsCommand(text)) return;  // docs/commands/document_settings.md
    if (!m_runner.active() && runNamedPanelCommand(text)) return;  // docs/commands/panels_named.md
    if (!m_runner.active() && runViewsWindowsCommand(text)) return;  // docs/commands/views_windows.md
    if (!m_runner.active() && runScriptingCommand(text)) return;  // docs/commands/scripting_extensions.md
    if (!m_runner.active() && runNodesCommand(text)) return;  // docs/commands/nodes.md
    if (!m_runner.active() && runPluginsCommand(text)) return;  // docs/commands/plugins.md
    // Card 58F: a command's name with its inputs and options after it ("Box 0,0,0 40,30,0 20", "Circle Vertical=Yes
    // 0,0,0 5"): played as a command file's line (and MCP's run_command) is, not matched as a name.
    if (!m_runner.active() && runTypedLine(text)) return;
    // Not a command's name: the best match for it (e.g. "bs" for BooleanSplit).
    if (!m_runner.active() && !text.isEmpty() && !text.startsWith(u'-') && !m_reg.commandByName(text) &&
        text.compare(QStringLiteral("Markup"), Qt::CaseInsensitive) != 0 && text.compare(QStringLiteral("AIRender"), Qt::CaseInsensitive) != 0) {
        const auto found = dn::matchNames(text.toStdString(), matchCandidates(), {}, 1);
        if (!found.empty()) text = QString::fromStdString(found.front());
    }
    if (!m_runner.active() && text.compare(QStringLiteral("WhereIs"), Qt::CaseInsensitive) == 0) {
        startWhereIs(QString());
        return;
    }
    // Card PAUSEAI: typed by an AI client (send_input text=): a paused command is not started, whatever opens it.
    if (!m_runner.active())
        if (const QString why = pausedForAi(text.section(u' ', 0, 0)); !why.isEmpty()) {
            say(QStringLiteral("[AI] ") + why);  // i18n: as is
            return;
        }
    if (runSnapToggleTyped(text)) return;  // docs/commands/osnap_more.md: also while a command runs, which goes on
    if (oneShotTypedPoint(text)) return;   // card osnap_oneshot: a point for Between, From, AlongLine ...
    if (m_runner.active()) {  // the running command gets everything typed, including an empty Enter
        // Card 58F: several inputs typed at one prompt ("0,0,0 40,30,0 20"): given one by one, as a line's words are.
        const std::vector<std::string> words = m_runner.askingValue() ? std::vector<std::string>{}
                                                                       : dn::typedInputWords(text.toStdString(), m_runner.prompt());
        if (words.empty()) {
            m_runner.typed(text.toStdString());
            return;
        }
        for (size_t i = 0; i < words.size() && m_runner.active(); ++i) {
            const QString w = QString::fromStdString(words[i]);
            m_runner.setLineWordsLeft(int(words.size() - 1 - i));
            if (w.compare(QStringLiteral("Enter"), Qt::CaseInsensitive) == 0) m_runner.input(dn::Input::enter());
            else if (w.compare(QStringLiteral("Esc"), Qt::CaseInsensitive) == 0 || w.compare(QStringLiteral("Escape"), Qt::CaseInsensitive) == 0)
                m_runner.input(dn::Input::escape());
            else m_runner.typed(words[i]);
            m_runner.setLineWordsLeft(-1);
        }
        return;
    }
    if (text.isEmpty()) {  // Enter with nothing typed: the last command again
        if (m_nodePointPick && m_nodePointPick->active()) {  // card NPICK-2: ends a Pick Points node's picking instead
            m_nodePointPick->finish();
            return;
        }
        m_runner.repeatLast();
        return;
    }
    if (text.compare(QStringLiteral("Markup"), Qt::CaseInsensitive) == 0) {
        startMarkup();
        return;
    }
    if (text.compare(QStringLiteral("AIRender"), Qt::CaseInsensitive) == 0) {  // docs/commands/ai_render.md
        startAiRender();
        return;
    }
    if (m_markup) return;
    if (runPanelCommand(text)) return;
    if (runFileCommand(text)) return;
    if (runClipboardCommand(text)) return;
    // A command with its own no-dialog form (-Export: the file name typed) runs as typed.
    if (text.startsWith(u'-')) {
        for (const std::string& n : dn::implementedCommands())
            if (QString::fromStdString(n).compare(text, Qt::CaseInsensitive) == 0) {
                m_runner.typed(text.toStdString());
                return;
            }
    }
    if (const Command* c = m_reg.commandByName(text)) {
        runAction(c->id);
    } else if (dn::createCommand(text.section(u' ', 0, 0).toStdString())) {
        // A command of DNURBS's own, not in the registry (BlockEditClose), or one typed with its options after its name
        // ("ShadowSettings Time=15:00"): the name and the rest given apart.
        const QString rest = text.section(u' ', 1).trimmed();
        if (rest.isEmpty()) m_runner.typed(text.toStdString());
        else m_runner.start(text.section(u' ', 0, 0).toStdString(), rest.toStdString());
    } else {
        say(qtr("Unknown command: “%1”", text));
    }
}

bool MainWindow::runTypedLine(const QString& text)
{
    if (!m_player || text.startsWith(u'-') || m_reg.commandByName(text)) return false;  // -Export /path: as before
    const std::vector<std::string> words = dn::macroWords(text.toStdString());
    if (words.size() < 2) return false;
    const QString name = QString::fromStdString(words.front());
    if (!dn::createCommand(words.front()) && !m_reg.commandByName(name)) return false;
    m_aiLines = aiOrigin();  // card PAUSEAI: typed by an AI client (send_input text=)
    m_player->playTyped(text.toStdString());
    return true;
}

// ---------------------------------------------------------------- files

void MainWindow::setCurrentFile(const QString& path)
{
    m_path = path;
    if (!path.isEmpty()) m_suggestedName.clear();  // Duplicate's name offered until saved (docs/commands/files_print.md)
    // "[*]" is where Qt shows the unsaved-changes marker.
    const QString untitled = m_untitledNumber == 1 ? qtr("Untitled") : qtr("Untitled %1", m_untitledNumber);
    setWindowTitle((path.isEmpty() ? untitled : QFileInfo(path).fileName()) + QStringLiteral("[*]"));
    setWindowFilePath(path);
    setWindowModified(false);
}

bool MainWindow::maybeSave()
{
    if (!isWindowModified()) return true;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Sophicfire"),
        qtr("Save changes to %1?").arg(windowTitle().remove(QStringLiteral("[*]"))),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) return false;
    if (answer == QMessageBox::Discard) return true;
    return runFileCommand(QStringLiteral("Save")) && !isWindowModified();
}

bool MainWindow::openFile(const QString& path)
{
    {
        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix == u"dxf" || suffix == u"dwg" || suffix == u"skp") return openDrawing(path);  // card DWG-A
    }
    std::string error;
    int skipped = 0, invalid = 0;
    m_loading = true;
    const bool ok = dn::read3dm(m_doc, path.toStdString(), &error, &skipped, &invalid);
    m_loading = false;
    flushLoadRefresh();
    dn::ioLap("open: window told");
    if (!ok) {
        alert(QStringLiteral("openFailed"), qtr("Could not open %1: %2").arg(path, QString::fromStdString(error)));
        return false;
    }
    finishAutosave();
    m_autosaveDue = false;
    if (!headless()) {  // card 60D: a headless run leaves the user's last file and recent files alone
        dn::options::setLastFile(path);
        recent::add(path);
    }
    dn::setDisplayPrecision(m_doc.docExtras().mesh);  // card document_settings: the file's display mesh
    {
        // 2026-12-16: the shown solids' display meshes made now on every core (the first picture made them one by one).
        std::vector<std::shared_ptr<const ON_Geometry>> shown;
        for (const dn::Object& o : m_doc.objects())
            if (!o.meshPrecision && m_doc.isVisible(o)) shown.push_back(o.geometry);
        dn::prepareDisplayMeshes(shown);
        dn::ioLap("open: display meshes made");
    }
    locationToShadows();
    setCurrentFile(path);
    restoreViewportCameras();  // docs/commands/camera_views.md
    say(qtr("Opened %1: %2 objects").arg(QFileInfo(path).fileName()).arg(m_doc.objects().size()));
    if (skipped) alert(QStringLiteral("openProblems"), qtr("%1 objects of types Sophicfire cannot read were skipped.", skipped));
    if (invalid)
        say(invalid == 1 ? qtr("%1 object is not valid: SelBadObjects selects them, Check tells why.", invalid)
                         : qtr("%1 objects are not valid: SelBadObjects selects them, Check tells why.", invalid));
    if (const std::string kept = dn::notShownSummary(m_doc); !kept.empty()) say(QString::fromStdString(kept));
    namedPanelsFileOpened(path);  // its notes, the file watched (docs/commands/panels_named.md)
    nodesFileOpened();  // its node graph (docs/commands/nodes.md)
    dn::ioLap("open: the rest");
    return true;
}

void MainWindow::showNoDwgConverter()
{
    auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("Sophicfire"), qtr("Opening a DWG needs a free converter"),
                                QMessageBox::Close, this);
    box->setObjectName(QStringLiteral("noDwgConverter"));
    box->setInformativeText(
        qtr("Install the ODA File Converter once (free, from the Open Design Alliance; accept its licence when you install it), "
            "or LibreDWG's dwg2dxf. Sophicfire then runs it in the background each time you open or import a DWG. It looks "
            "where the installer puts it (or where Settings > Files says) and for dwg2dxf on the PATH. DXF files open without any converter."));
    QPushButton* get = box->addButton(qtr("Download ODA File Converter"), QMessageBox::ActionRole);
    connect(get, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QString::fromUtf8(dn::odaDownloadUrl()))); });
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

bool MainWindow::openDrawing(const QString& path)
{
    // The drawing is read into a model of its own (the file's units and layers), then becomes this window's model. The
    // window is untitled, named after the drawing; Save asks where.
    dn::Document drawing;
    std::vector<dn::ObjectId> ids;
    std::string report;
    bool noConverter = false;
    dn::DxfOptions o;
    o.open = true;
    const bool sketchup = path.endsWith(u".skp", Qt::CaseInsensitive);  // docs/commands/skp.md
    if (sketchup) QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = sketchup ? dn::loadSkp(drawing, path.toStdString(), ON::LengthUnitSystem::None, report)
                             : dn::importDrawing(drawing, path.toStdString(), o, ids, report, &noConverter);
    if (sketchup) QGuiApplication::restoreOverrideCursor();
    if (!ok) {
        if (noConverter && !headless()) showNoDwgConverter();
        if (noConverter) say(QString::fromStdString(report));
        else alert(QStringLiteral("openFailed"), qtr("Could not open %1: %2").arg(path, QString::fromStdString(report)));
        return false;
    }
    // Card PERF-DWG: the drawing's model becomes this window's as it is (no .3dm written and read back: that took
    // seconds for a large drawing); the window is told once.
    m_loading = true;
    m_doc.adoptFrom(std::move(drawing));
    m_loading = false;
    flushLoadRefresh();
    finishAutosave();
    m_autosaveDue = false;
    if (!headless()) {
        dn::options::setLastFile(path);
        recent::add(path);
    }
    setCurrentFile(QString());
    m_suggestedName = QFileInfo(path).completeBaseName();
    setWindowTitle(QFileInfo(path).fileName() + QStringLiteral("[*]"));
    restoreViewportCameras();
    runZoom(QStringLiteral("view.zoom.zoom_extents_all"));
    say(QString::fromStdString(report));
    say((sketchup ? qtr("Opened %1 as a new model: Save keeps it as a .3dm; Export writes a .skp (the SketchUp file itself is not changed).")
                  : qtr("Opened %1 as a new model: Save keeps it as a .3dm (the drawing itself is not changed).")).arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::saveTo(const QString& path)
{
    std::string error;
    {
        // The viewports' views go to the file with their ids (clipping planes name them: docs/commands/clipping_planes.md).
        std::vector<ON_3dmView> views;
        for (auto* v : m_viewports) views.push_back(v->namedView(v->title()));
        m_doc.setViewportViews(std::move(views));
    }
    // Card THREE-TEX: the images' paths from the file's folder, so a project moved with its images still finds them.
    dn::matlib::updateRelativePaths(m_doc, QFileInfo(path).absolutePath().toStdString());
    watchModelFile(QString());  // our own write is not a change outside DNURBS; watched again below
    const std::shared_ptr<const dn::Document> copy = documentCopy();
    const unsigned long changes = m_doc.changeCount();
    bool ok = false;
    workInBackground(qtr("Saving %1", QFileInfo(path).fileName()), [&] { ok = dn::write3dm(*copy, path.toStdString(), &error); });
    if (!ok) {
        watchModelFile(m_path);
        alert(QStringLiteral("saveFailed"), qtr("Could not save %1: %2").arg(path, QString::fromStdString(error)));
        return false;
    }
    finishAutosave();  // card document_settings: saved, so its autosave is not needed
    if (!headless()) {  // card 60D
        dn::options::setLastFile(path);
        recent::add(path);
    }
    setCurrentFile(path);
    if (m_doc.changeCount() != changes) setWindowModified(true);  // changed while it was written (a graph still computing): not in the file
    say(qtr("Saved %1").arg(QFileInfo(path).fileName()));
    watchModelFile(path);  // docs/commands/panels_named.md: our own write is not a change outside DNURBS
    return true;
}

bool MainWindow::runClipboardCommand(const QString& name)
{
    const QString n = name.toLower();
    if (n != u"cut" && n != u"copytoclipboard" && n != u"paste") return false;
    static const QString kMime = QStringLiteral("application/x-dnurbs-objects");
    // Text first, where the keyboard is: on the Mac the menu's shortcuts (Cmd+C, Cmd+X, Cmd+V) reach this before any text
    // field sees the key, so the text cases are decided here. Text selected in the command history or the command line
    // is copied (cut, in the command line); text on the clipboard is pasted into the command line when it has the
    // keyboard. Objects otherwise.
    QWidget* focus = QApplication::focusWidget();
    const bool inHistory = m_history && (focus == m_history || focus == m_history->viewport());
    const bool historyText = m_history && m_history->textCursor().hasSelection();
    const bool promptText = m_prompt->hasSelectedText();
    if (n == u"copytoclipboard" || n == u"cut") {
        // Text where the keyboard is; and when no objects are selected, selected text anywhere in the command area (rather
        // than "no objects selected").
        const bool noObjects = m_doc.selected().empty();
        if (historyText && (inHistory || (noObjects && !(focus == m_prompt && promptText)))) {
            m_history->copy();
            return true;
        }
        if (promptText && (focus == m_prompt || noObjects)) {
            if (n == u"cut") m_prompt->cut();
            else m_prompt->copy();
            return true;
        }
    }
    if (n == u"paste") {
        // Text on the clipboard (not DNURBS objects) goes into the command line: nothing else takes text.
        const QMimeData* md = QGuiApplication::clipboard()->mimeData();
        if (md && !md->hasFormat(kMime) && md->hasText()) {
            m_prompt->setFocus();
            m_prompt->paste();
            return true;
        }
    }
    // While a command runs, these work on the command line's text (e.g. pasting coordinates).
    if (m_runner.active()) {
        m_prompt->setFocus();
        if (n == u"cut") m_prompt->cut();
        else if (n == u"paste") m_prompt->paste();
        else m_prompt->copy();
        return true;
    }
    QClipboard* cb = QGuiApplication::clipboard();
    if (n == u"paste") {
        const QMimeData* md = cb->mimeData();
        if (!md || !md->hasFormat(kMime)) {
            say(qtr("No geometry on the clipboard"));
            return true;
        }
        const QByteArray data = md->data(kMime);
        m_doc.beginUndo("Paste");
        const auto ids = dn::objectsFromBytes(m_doc, std::string(data.constData(), size_t(data.size())));
        m_doc.endUndo();
        m_doc.setSelection(ids);
        say(qtr("Pasted %1 objects").arg(ids.size()));
        return true;
    }
    const auto sel = m_doc.selected();
    if (sel.empty()) {
        say(qtr("No objects selected"));
        return true;
    }
    const std::string bytes = dn::objectsToBytes(m_doc, sel);
    if (bytes.empty()) {
        say(qtr("The selected objects cannot be copied"));
        return true;
    }
    auto* md = new QMimeData;
    md->setData(kMime, QByteArray(bytes.data(), qsizetype(bytes.size())));
    cb->setMimeData(md);
    if (n == u"cut") {
        m_doc.beginUndo("Cut");
        for (dn::ObjectId id : sel) m_doc.remove(id);
        m_doc.endUndo();
        say(qtr("Cut %1 objects").arg(sel.size()));
    } else {
        say(qtr("Copied %1 objects to the clipboard").arg(sel.size()));
    }
    return true;
}

bool MainWindow::runOpenTyped(const QString& name, const QString& rest)
{
    QString n = name;
    while (!n.isEmpty() && (n.front() == u'-' || n.front() == u'_')) n.remove(0, 1);
    if (n.compare(QStringLiteral("Open"), Qt::CaseInsensitive) != 0) return false;
    QString path = rest.trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (!QFileInfo::exists(path)) {
        say(qtr("Open: there is no file %1.").arg(path));
        return true;
    }
    // As the file window's choice: already open, that window shows; here if this window is blank, else in a new one.
    const QString canonical = QFileInfo(path).canonicalFilePath();
    for (MainWindow* w : allWindows())
        if (!w->m_path.isEmpty() && QFileInfo(w->m_path).canonicalFilePath() == canonical) {
            w->raise();
            w->activateWindow();
            say(qtr("Open: %1 is open already, in its own window.").arg(path));
            return true;
        }
    dn::ioLap("open: typed");
    if (isBlank()) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        openFile(path);
    } else {
        newWindow()->openFile(path);
        say(qtr("Open: this model is not empty, so %1 opened in a new window.").arg(path));
    }
    return true;
}

bool MainWindow::runFileCommand(const QString& name)
{
    const QString n = name.toLower();
    if (runUndoEditWindowCommand(n)) return true;  // card undo_edit_more: PasteChangeToCurrentLayer, SaveGeometryOnly
    if (runFilesPrintCommand(name)) return true;   // Duplicate, Rename, MoveTo, SaveAsTemplate, Print ... (files_print.md)
    if (runMoreFileCommands(n)) return true;
    if (n != u"new" && n != u"open" && n != u"save" && n != u"saveas") return false;
    // Saving, or opening into this window, ends a command running here; New and opening into another
    // window leave it be (each window has its own).
    auto endCommand = [this] {
        m_runner.end();  // a membrane being shaped is kept as it is
    };
    const QString filter = qtr("3DM Models (*.3dm)");

    if (n == u"new") {
        // A new window with an empty model (this one is kept as it is).
        newWindow()->say(qtr("New model"));
        // Card 77N: said here too (an AI client's commands go on to this window).
        say(qtr("New: an empty model opened in a window of its own. This model stays open as it is, and commands given here go on working on it."));
    } else if (n == u"open") {
        const QString path = QFileDialog::getOpenFileName(  // card document_settings: Settings > Files > Open from
            this, qtr("Open"), m_path.isEmpty() && !dn::options::openFolder().isEmpty() ? dn::options::openFolder() : QFileInfo(m_path).path(),
            qtr("Models and drawings (*.3dm *.skp *.dxf *.dwg);;3DM Models (*.3dm);;SketchUp (*.skp);;DXF and DWG drawings (*.dxf *.dwg)"));  // card DWG-A
        if (path.isEmpty()) return true;
        if (path.endsWith(QStringLiteral(".dwg"), Qt::CaseInsensitive) && !dn::dwg::available()) {  // card DWG-A
            showNoDwgConverter();
            return true;
        }
        // Already open: show that window. Otherwise here if this window is blank, else in a new one.
        const QString canonical = QFileInfo(path).canonicalFilePath();
        for (MainWindow* w : allWindows())
            if (!w->m_path.isEmpty() && QFileInfo(w->m_path).canonicalFilePath() == canonical) {
                w->raise();
                w->activateWindow();
                return true;
            }
        if (isBlank()) {
            endCommand();
            openFile(path);
        } else {
            newWindow()->openFile(path);
        }
    } else if (n == u"save" && !m_path.isEmpty()) {
        endCommand();
        saveTo(m_path);
    } else {  // SaveAs, or Save of an untitled model
        endCommand();
        QString path = QFileDialog::getSaveFileName(
            this, qtr("Save As"),
            m_path.isEmpty() ? QDir(dn::options::saveFolder()).filePath((m_suggestedName.isEmpty() ? QStringLiteral("Untitled") : m_suggestedName) + QStringLiteral(".3dm")) : m_path,
            filter);
        if (path.isEmpty()) return true;
        if (!path.endsWith(QStringLiteral(".3dm"), Qt::CaseInsensitive)) path += QStringLiteral(".3dm");
        saveTo(path);
    }
    return true;
}

bool MainWindow::runMoreFileCommands(const QString& n)
{
    // docs/commands/file_extras.md: Import, Insert, RevertToSaved, SaveSmall, ExportAll, Close, CloseAll. The model-side
    // work is in core/Import (tested there); here are the dialogs and the windows.
    if (n == u"import" || n == u"insert") {
        const bool insert = n == u"insert";
        const QString path = QFileDialog::getOpenFileName(
            this, insert ? qtr("Insert") : qtr("Import"), QFileInfo(m_path).path(),
            insert ? qtr("3DM Models (*.3dm)")
                   : qtr("Models, drawings and meshes (*.3dm *.step *.stp *.igs *.iges *.ifc *.skp *.usd *.usda *.usdc *.usdz *.dxf *.dwg *.stl *.obj *.json);;3DM Models (*.3dm);;STEP and IGES (*.step *.stp *.igs *.iges);;IFC buildings (*.ifc);;SketchUp (*.skp);;USD scenes (*.usd *.usda *.usdc *.usdz);;DXF and DWG drawings (*.dxf *.dwg);;STL (*.stl);;OBJ (*.obj);;DONG VOXEL and DONG BALLOON LAB (*.json)"));  // batch 18: .json (voxel.md, balloon.md); card DWG-A: .dxf, .dwg
        if (path.isEmpty()) return true;
        if (!insert && path.endsWith(QStringLiteral(".dwg"), Qt::CaseInsensitive) && !dn::dwg::available()) {  // card DWG-A
            showNoDwgConverter();
            return true;
        }
        m_runner.start(insert ? "Insert" : "Import", "\"" + path.toStdString() + "\"");
        m_prompt->setFocus();
        return true;
    }
    if (n == u"savesmall") {
        runFileCommand(QStringLiteral("Save"));
        if (!isWindowModified())
            say(qtr("SaveSmall: saved as Save does. Sophicfire files keep no display meshes or preview picture, so "
                               "they are as small as they get already."));
        return true;
    }
    if (n == u"exportall") {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        exportObjects(dn::shownObjects(m_doc), QString::fromUtf8(QT_TRANSLATE_NOOP("DNURBS", "Export All")));
        return true;
    }
    if (n == u"reverttosaved") {
        if (m_runner.active() && !m_path.isEmpty()) m_runner.input(dn::Input::escape());
        m_loading = true;  // reading the file back is no change of its own
        std::string report;
        const bool ok = dn::revertToSaved(
            m_doc, m_path.toStdString(),
            [this] {
                return QMessageBox::question(this, QStringLiteral("Sophicfire"),
                                             qtr("Discard the changes made since %1 was last saved?")
                                                 .arg(QFileInfo(m_path).fileName()),
                                             QMessageBox::Discard | QMessageBox::Cancel,
                                             QMessageBox::Cancel) == QMessageBox::Discard;
            },
            report);
        m_loading = false;
        flushLoadRefresh();
        if (ok) setCurrentFile(m_path);
        say(QString::fromStdString(report));
        return true;
    }
    if (n == u"close") {
        close();  // asks about unsaved changes (closeEvent)
        return true;
    }
    if (n == u"closeall") {
        const QList<MainWindow*> list = allWindows();
        dn::closeInTurn(
            size_t(list.size()), [&](size_t i) { return list[qsizetype(i)]->isWindowModified(); },
            [&](size_t i) {
                MainWindow* w = list[qsizetype(i)];
                w->raise();
                w->activateWindow();
                const auto a = QMessageBox::question(
                    w, QStringLiteral("Sophicfire"),
                    qtr("Save changes to %1?").arg(w->windowTitle().remove(QStringLiteral("[*]"))),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
                return a == QMessageBox::Save ? dn::SaveAnswer::Save : a == QMessageBox::Discard ? dn::SaveAnswer::Discard : dn::SaveAnswer::Cancel;
            },
            [&](size_t i) {
                MainWindow* w = list[qsizetype(i)];
                return w->runFileCommand(QStringLiteral("Save")) && !w->isWindowModified();
            },
            [&](size_t i) {
                MainWindow* w = list[qsizetype(i)];
                w->setWindowModified(false);  // already asked: closing does not ask again
                w->close();
            });
        return true;
    }
    return false;
}

MainWindow* MainWindow::newWindow()
{
    auto* w = new MainWindow(m_reg);
    w->resize(size());
    if (testAttribute(Qt::WA_DontShowOnScreen)) w->setAttribute(Qt::WA_DontShowOnScreen);
    w->show();
    // Stepped from the first window by its place in the list, so no two land on the same spot (placed
    // after showing: before that the window system may put it elsewhere).
    const QPoint base = allWindows().front() == w ? pos() : allWindows().front()->pos();
    w->move(base + QPoint(32, 32) * int(allWindows().indexOf(w)));
    w->raise();
    w->activateWindow();
    return w;
}

bool MainWindow::isBlank() const { return m_path.isEmpty() && !isWindowModified() && m_doc.objects().empty(); }

void MainWindow::fillWindowList()
{
    if (!m_windowMenu) return;
    for (QAction* a : m_windowActions) {
        m_windowMenu->removeAction(a);
        a->deleteLater();
    }
    m_windowActions.clear();
    for (MainWindow* w : allWindows()) {
        QAction* a = m_windowMenu->addAction(w->windowTitle().remove(QStringLiteral("[*]")));
        a->setCheckable(true);
        a->setChecked(w == this);
        connect(a, &QAction::triggered, w, [w] {
            if (w->isMinimized()) w->showNormal();
            w->raise();
            w->activateWindow();
        });
        m_windowActions.append(a);
    }
}

void MainWindow::alignAiBadge()
{
    if (m_statusFit) m_statusFit->showBadge(aiControl());
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (headless()) {  // card 60D: nobody to ask; unsaved changes kept in the recovery file
        headlessQuit(QStringLiteral("its window closed"));
        event->accept();
        return;
    }
    if (m_workingInBackground) {  // its file is being written, or a check still reads it
        event->ignore();
        return;
    }
    if (!maybeSave()) {
        event->ignore();
        return;
    }
    if (!m_resetClosing) QSettings().setValue(QStringLiteral("window/geometry"), saveGeometry());  // opened again at this size and place
    finishAutosave();  // card document_settings: closed as asked, so no recovery is offered
    // 修正 2026-11-19: AI control held by this window goes on in another one still open (the AI client keeps working
    // on the same socket), instead of ending with this window.
    if (aiControl()) {
        MainWindow* next = nullptr;
        for (MainWindow* w : allWindows())
            if (w != this && w->isVisible()) {
                next = w;
                break;
            }
        const QString path = m_controlPath;
        setAiControl(false);
        if (next)
            QTimer::singleShot(0, next, [next, path] {
                if (next->aiControl() || !next->isVisible()) return;  // closed too (Quit closes them all)
                next->m_controlPath = path;
                next->setAiControl(true);
            });
    }
    event->accept();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    // A window opened by an AI client's action (a command's settings window, Layer States): the client's request is
    // answered now, so a modal window waiting for the user does not leave the client waiting (the user, 2026-11-16: the
    // AI could not press the buttons of DNURBS's own windows).
    // Not the MCP gate's own question (docs/commands/mcp.md): its client waits for the user's answer.
    if (event->type() == QEvent::Show && m_control && m_control->answering() && !m_mcpAsking)
        // Nor the progress window of long work (roadmap 15, item 2): the request is answered when the work is done, and
        // other requests meanwhile are told what it is at (computingNow).
        if (auto* w = qobject_cast<QWidget*>(watched); w && w->isWindow() && w != this && !isProgressWindow(w) && controlWindowKind(w) &&
            !(m_renderAnswering && w == m_renderWindow.data())) {
            m_aiOwns = m_runner.active();  // the command that opened it is the AI's: its window may be worked
            m_control->answerNow(QJsonObject{{"ok", true},
                                             {"opened", w->windowTitle().isEmpty() ? w->objectName() : w->windowTitle()},
                                             {"modal", w->isModal() || w->windowModality() != Qt::NonModal},
                                             {"running", m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString()},
                                             {"prompt", QString::fromStdString(m_runner.promptLine())}});
        }
    // A click in a view while a panel's list (Layers ...) has the keys: the keys go back to the command line, so Delete
    // then deletes the objects picked in the view, not the layer picked in the list (修正 2026-11-23: a view never takes
    // the keys, so after using the Layers list, Delete did nothing until a command was run).
    if (event->type() == QEvent::MouseButtonPress && m_prompt && qobject_cast<ViewportWidget*>(watched))
        if (qobject_cast<QAbstractItemView*>(QApplication::focusWidget())) m_prompt->setFocus();
    if (m_promptLabel && watched == m_promptLabel->parentWidget() && event->type() == QEvent::Resize) fitPromptLabel();
    if (watched == m_whereButton && (event->type() == QEvent::Move || event->type() == QEvent::Resize))
        QTimer::singleShot(0, this, [this] { alignAiBadge(); });
    // Choosing from the match list by key: Enter runs the highlighted name, Tab only fills it in. Handled here, before
    // the list's own handling, so the line does not also take the Enter.
    if (m_matcher && watched == m_matcher->popup() && event->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(event)->key();
        if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Tab) {
            const QModelIndex at = m_matcher->popup()->currentIndex();
            m_matcher->popup()->hide();
            // Batch 32E: a command's whole name typed runs that command, though the list (commands that work) offers
            // another: "Render" answers that DNURBS does not make it, rather than running Rendered.
            const bool exact = k != Qt::Key_Tab && at.row() <= 0 && !m_runner.active() && !m_where.active && m_reg.commandByName(m_typed.trimmed());
            if (exact) {
                m_prompt->setText(m_typed.trimmed());
            } else if (at.isValid()) {
                m_prompt->setText(at.data().toString());
                m_typed = m_prompt->text();
            }
            if (k != Qt::Key_Tab) runTypedCommand();
            return true;
        }
    }
    // Sketch mode's single keys and the arrow keys while drawing (docs/commands/sketch_menu_mode.md).
    if (sketchEvent(watched, event)) return true;
    if (panelFieldUndoKey(watched, event)) return true;
    if (balloonLabEvent(watched, event)) return true;  // batch 18, balloon card: BalloonLab's mouse and keys (balloon.md)
    if (sculptEvent(watched, event)) return true;  // batch 18, sculpt card (before the terrain brushes' left drag)
    if (terrainEvent(watched, event)) return true;
    if (voxelEvent(watched, event)) return true;  // batch 18, voxel card: where VoxelEdit's right click is (docs/commands/voxel.md)
    if (spaceTypedEvent(watched, event)) return true;  // batch 18: Space pauses DiffGrowth (differential_growth.md)
    // Space with an empty command line and no command running: as Enter, the last command again (修正 2026-11-24, the
    // user: Space typed a space instead). In the command line or with a view holding the keys; text typed keeps its spaces.
    if (event->type() == QEvent::KeyPress && m_prompt && (watched == m_prompt || qobject_cast<ViewportWidget*>(watched))) {
        auto* e = static_cast<QKeyEvent*>(event);
        if (e->key() == Qt::Key_Space && e->modifiers() == Qt::NoModifier && !e->isAutoRepeat() && m_prompt->text().isEmpty() &&
            !m_runner.active() && !m_where.active && !m_markup) {
            if (m_nodePointPick && m_nodePointPick->active()) {  // card NPICK-2: Space ends picking, never a repeat
                m_nodePointPick->finish();
                return true;
            }
            runTypedCommand();
            return true;
        }
    }
    if (directEdgeArrowEvent(watched, event)) return true;  // batch 25: the arrow on a picked edge (direct_pick_drag.md)
    if (filletDragEvent(watched, event)) return true;
    if (gridSnapEvent(watched, event)) return true;  // batch 17: arrow keys turn a Perspective view (grid_snap.md)  // batch 16: FilletEdge's arrow and Tab (docs/commands/fillet_drag.md)  // batch 15, terrain card: the brush's drags and [ ] (docs/commands/terrain.md)
    // SubD single keys (docs/commands/subd_keys_modes.md): 0-3 modes, and G R S E C L P J B O F X in a part mode.
    if (event->type() == QEvent::KeyPress && subdKeyPressed(watched, static_cast<QKeyEvent*>(event))) return true;
    // Tab with an empty command line and no command running: SubD objects between box and smooth (SubDDisplayToggle),
    // as in other modelers (the user, 2026-11-14: switching polygon and smooth).
    if (watched == m_prompt && event->type() == QEvent::KeyPress && m_prompt->text().isEmpty() && !m_runner.active() &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Tab && static_cast<QKeyEvent*>(event)->modifiers() == Qt::NoModifier) {
        m_runner.typed("SubDDisplayToggle");
        return true;
    }
    // The command history: text selected there is copied with Cmd+C (and Cmd+A selects it all), not the objects.
    if (event->type() == QEvent::ShortcutOverride && m_history && (watched == m_history || watched == m_history->viewport())) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if ((ke->matches(QKeySequence::Copy) && m_history->textCursor().hasSelection()) || ke->matches(QKeySequence::SelectAll)) {
            event->accept();
            return true;
        }
    }
    // With an empty command line, Cmd+Z / Cmd+Shift+Z / Cmd+Y mean the document's Undo / Redo, and
    // Delete / Backspace delete the selection, instead of acting on the text field.
    if (watched == m_prompt && event->type() == QEvent::ShortcutOverride && m_prompt->text().isEmpty()) {
        auto* ke = static_cast<QKeyEvent*>(event);
        const bool deleteKey = (ke->key() == Qt::Key_Backspace || ke->key() == Qt::Key_Delete) &&
                               ke->modifiers() == Qt::NoModifier;
        // Copy, Cut and Paste too, but only with no command running (then they work on the text); Paste only when the
        // clipboard holds DNURBS objects: text on it is pasted into the command line.
        const QMimeData* md = QGuiApplication::clipboard()->mimeData();
        const bool objectsOnClipboard = md && md->hasFormat(QStringLiteral("application/x-dnurbs-objects"));
        const bool clipboard = !m_runner.active() && (ke->matches(QKeySequence::Copy) || ke->matches(QKeySequence::Cut) ||
                                                      (ke->matches(QKeySequence::Paste) && objectsOnClipboard));
        const bool redoY = ke->key() == Qt::Key_Y && ke->modifiers() == Qt::ControlModifier;
        const bool selectAll = !m_runner.active() && ke->matches(QKeySequence::SelectAll);  // Cmd+A: all objects
        if (ke->matches(QKeySequence::Undo) || ke->matches(QKeySequence::Redo) || redoY || deleteKey || clipboard || selectAll) {
            event->ignore();
            return true;
        }
    }
    // Shift turns Ortho the other way while held: show the change at once, without waiting for the mouse.
    if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) &&
        (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Shift ||
         // Knife's other keys held (card 77P, docs/commands/knife.md): Option a point inside a face, Ctrl angle steps.
         (m_runner.active() && m_runner.prompt().wantsRay && !m_runner.prompt().backspaceTyped.empty() &&
          (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Alt || static_cast<QKeyEvent*>(event)->key() == Qt::Key_Meta))))
        replayHover();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::replayHover()
{
    const QPoint global = QCursor::pos();
    for (auto* vp : m_viewports) {
        const QPointF local = vp->mapFromGlobal(QPointF(global));
        if (!vp->rect().contains(local.toPoint())) continue;
        QMouseEvent move(QEvent::MouseMove, local, QPointF(global), Qt::NoButton, QGuiApplication::mouseButtons(),
                         QGuiApplication::keyboardModifiers());
        QApplication::sendEvent(vp, &move);
    }
}


dn::SubRef MainWindow::faceUnder(ViewportWidget* vp, const QPointF& screen) const
{
    auto distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    const ON_2dPoint at(screen.x(), screen.y());
    dn::SubRef f = dn::pickBrepFace(m_doc, projectorFor(vp), distance, at, 0.0);
    if (!f) return f;
    // The point on the face itself (the pick found it on the face's display mesh).
    if (const dn::Object* o = m_doc.find(f.id))
        if (const auto* b = ON_Brep::Cast(o->geometry.get()))
            f.at = dn::ontoSurfaceAlong(*b->m_F[f.index].SurfaceOf(), vp->viewRay(screen), f.at);
    return f;
}

dn::SubRef MainWindow::promptFaceUnder(ViewportWidget* vp, const QPointF& screen) const
{
    dn::SubRef f = faceUnder(vp, screen);
    if (!m_runner.active() || !m_runner.prompt().subdMeshParts) return f;
    // Card CALL-SUBD: a SubD's face (where its patch of the surface shows) or a mesh's, when nearer the viewer.
    auto distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    const ON_2dPoint at(screen.x(), screen.y());
    const auto project = projectorFor(vp);
    double best = f ? distance(f.at) : 1e300;
    if (const dn::SubDPartPick s = dn::pickSubDPart(m_doc, project, distance, at, dn::SubDPickFaces, 7.0, 18.0, true);
        s && distance(s.at) < best) {
        best = distance(s.at);
        f = {s.part.id, int(s.part.comp), s.at};
    }
    if (const dn::SubRef m = dn::pickMeshFace(m_doc, project, distance, at); m && distance(m.at) < best) f = m;
    return f;
}

dn::SubRef MainWindow::promptEdgeUnder(ViewportWidget* vp, const QPointF& screen) const
{
    const auto project = projectorFor(vp);
    const ON_2dPoint at(screen.x(), screen.y());
    std::function<double(const ON_3dPoint&)> distance;
    if (vp->facesHide()) distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    // Card 75F: a prompt that takes one object's edges (ModifierParts) passes over the others'.
    dn::SubRef e = dn::pickEdge(m_doc, project, at, 6.0, distance, m_runner.active() ? m_runner.prompt().partsOf : std::vector<std::uint64_t>{});
    if (!m_runner.active() || !m_runner.prompt().subdMeshParts) return e;
    // Card CALL-SUBD: a SubD's edge or a mesh's, when nearer on screen.
    auto gap = [&](const ON_3dPoint& q) {
        const ON_2dPoint s = project(q);
        return std::isfinite(s.x) && std::isfinite(s.y) ? s.DistanceTo(at) : 1e300;
    };
    double best = e ? gap(e.at) : 1e300;
    const std::function<double(const ON_3dPoint&)> depth = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    if (const dn::SubDPartPick s = dn::pickSubDPart(m_doc, project, depth, at, dn::SubDPickEdges, 7.0, 18.0, vp->facesHide());
        s && gap(s.at) < best) {
        best = gap(s.at);
        e = {s.part.id, int(s.part.comp), s.at};
    }
    if (const dn::SubRef m = dn::pickMeshEdge(m_doc, project, at, 6.0, distance); m && gap(m.at) < best) e = m;
    return e;
}

dn::SubRef MainWindow::underCursor(ViewportWidget* vp, const QPointF& screen, bool wantCurve, bool wantFace, ON_3dPoint& p,
                                   const dn::SnapResult& snap)
{
    dn::SubRef c = wantCurve ? curveUnder(vp, screen) : dn::SubRef{};
    dn::SubRef f;
    // Both asked for: a curve object wins, an edge only where there is no face.
    if (wantFace && (!c || (wantCurve && c.index >= 0))) {
        f = promptFaceUnder(vp, screen);
        if (f) c = {};
    }
    m_runner.setCurveUnderCursor(c ? std::optional(std::make_pair(std::uint64_t(c.id), c.index)) : std::nullopt);
    m_runner.setFaceUnderCursor(f ? std::optional(std::make_pair(std::uint64_t(f.id), f.index)) : std::nullopt);
    if (c) {
        // A snap only where it lies on that curve (its end, middle, a crossing), not a centre.
        if (!snap || !onCurveOf(c, p)) p = c.at;
    } else if (wantFace) {
        // A snap hidden behind the face under the cursor (the far side's wires lie under it in a view along them) is not
        // the point meant: the face's own point instead.
        // Off every face a command drawing on faces or the ground (Prompt::pointOffFace) keeps the ordinary point.
        if (!snap || (f && !snapInFront(vp, f, p))) p = f ? f.at : m_runner.prompt().pointOffFace ? p : ON_3dPoint::UnsetPoint;
    } else {
        p = ON_3dPoint::UnsetPoint;
    }
    return c ? c : f;
}

bool MainWindow::snapInFront(ViewportWidget* vp, const dn::SubRef& face, const ON_3dPoint& snapped) const
{
    if (!face || !snapped.IsValid() || !face.at.IsValid()) return true;
    const double here = vp->distanceFromViewer(face.at), there = vp->distanceFromViewer(snapped);
    const double tol = std::max(10 * m_doc.absoluteTolerance(), 1e-6 * std::max(std::abs(here), 1.0));
    return there <= here + tol;
}

dn::SubRef MainWindow::curveUnder(ViewportWidget* vp, const QPointF& screen) const
{
    auto distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    const bool shaded = vp->facesHide();
    return dn::pickCurveOrEdge(m_doc, projectorFor(vp), ON_2dPoint(screen.x(), screen.y()), 6.0, m_runner.prompt().notUnderCursor,
                               shaded ? std::function<double(const ON_3dPoint&)>(distance) : std::function<double(const ON_3dPoint&)>());
}

bool MainWindow::onCurveOf(const dn::SubRef& c, const ON_3dPoint& p) const
{
    const dn::Object* o = m_doc.find(c.id);
    if (!o || !p.IsValid()) return false;
    const ON_Curve* curve = nullptr;
    if (c.index < 0) curve = ON_Curve::Cast(o->geometry.get());
    else if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && c.index < b->m_E.Count()) curve = &b->m_E[c.index];
    if (!curve) return false;
    const double tol = std::max(10 * m_doc.absoluteTolerance(), 1e-6 * curve->BoundingBox().Diagonal().Length());
    return curve->PointAt(dn::closestParameter(*curve, p)).DistanceTo(p) <= tol;
}

std::optional<ON_3dPoint> MainWindow::hoverHit(ViewportWidget* vp, const QPointF& screen) const
{
    if (!m_runner.active() || !m_runner.prompt().hoverFace) return std::nullopt;
    const auto [id, face] = *m_runner.prompt().hoverFace;
    const dn::Object* o = m_doc.find(dn::ObjectId(id));
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b) return std::nullopt;
    auto distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    const auto hit = dn::hitOnFace(o->geometry, face, projectorFor(vp), distance, ON_2dPoint(screen.x(), screen.y()));
    if (!hit || face < 0 || face >= b->m_F.Count()) return hit;
    return dn::ontoSurfaceAlong(*b->m_F[face].SurfaceOf(), vp->viewRay(screen), *hit);
}

std::optional<ON_3dPoint> MainWindow::facePoint(ViewportWidget* vp, const QPointF& screen) const
{
    // Only from a point the command names (SplitFace's first point), not from whatever was entered last.
    const auto base = m_runner.prompt().orthoFrom;
    if (!orthoActive() || !base || !m_runner.prompt().hoverFace) return hoverHit(vp, screen);
    const auto [id, face] = *m_runner.prompt().hoverFace;
    const dn::Object* o = m_doc.find(dn::ObjectId(id));
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    ON_Plane pl;
    if (!b || face < 0 || face >= b->m_F.Count() || !b->m_F[face].SurfaceOf()->IsPlanar(&pl, m_doc.absoluteTolerance()))
        return hoverHit(vp, screen);
    // The cursor on the face's plane (it may run a little off the face), then along the nearest axis.
    double t = 0;
    const ON_Line ray = vp->viewRay(screen);
    if (!ON_Intersect(ray, pl, &t)) return hoverHit(vp, screen);
    const ON_3dPoint q = ray.PointAt(t);
    const ON_3dPoint from = pl.ClosestPointTo(*base);
    const ON_3dVector way = q - from;
    const ON_Plane cp = vp->cplane();
    ON_3dVector best = ON_3dVector::ZeroVector;
    double bestDot = -1;
    for (ON_3dVector axis : {cp.xaxis, cp.yaxis, cp.zaxis}) {
        axis -= (axis * pl.zaxis) * pl.zaxis;  // laid onto the face
        if (!axis.Unitize()) continue;
        const double d = std::abs(axis * way);
        if (d > bestDot) bestDot = d, best = axis;
    }
    if (best.IsZero()) return hoverHit(vp, screen);
    return from + (way * best) * best;
}

dn::SubRef MainWindow::meshPartUnder(ViewportWidget* vp, const QPointF& screen) const
{
    // The mesh edge or vertex under the cursor (docs/commands/mesh_edge_edits.md); in a Shaded view not one behind a face.
    const auto project = projectorFor(vp);
    const ON_2dPoint at(screen.x(), screen.y());
    std::function<double(const ON_3dPoint&)> distance;
    if (vp->facesHide())
        distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    return m_runner.prompt().pickMeshEdges ? dn::pickMeshEdge(m_doc, project, at, 6.0, distance)
                                           : dn::pickMeshVertex(m_doc, project, at, 8.0, distance);
}

void MainWindow::addMeshPartHover(ViewportWidget* vp, const QPointF& screen, dn::Preview& preview) const
{
    // The mesh edge, vertex or face a click would take, highlighted under the cursor.
    if (!m_runner.active()) return;
    const dn::Prompt& pr = m_runner.prompt();
    dn::PreviewMarks hover;
    hover.color = ON_Color(90, 160, 255);
    hover.width = 2.4f;
    if (pr.pickMeshEdges || pr.pickMeshVertices) {
        const dn::SubRef r = meshPartUnder(vp, screen);
        const dn::Object* o = r ? m_doc.find(r.id) : nullptr;
        const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (!m) return;
        const ON_MeshTopology& top = m->Topology();
        if (pr.pickMeshEdges && r.index < top.m_tope.Count()) {
            const ON_MeshTopologyEdge& e = top.m_tope[r.index];
            hover.curves.push_back(std::make_shared<ON_LineCurve>(m->Vertex(top.m_topv[e.m_topvi[0]].m_vi[0]),
                                                                  m->Vertex(top.m_topv[e.m_topvi[1]].m_vi[0])));
        } else if (pr.pickMeshVertices && r.index < top.m_topv.Count()) {
            hover.dots.push_back(r.at);
        }
    } else if (pr.pickFaces && pr.pickMeshFaces) {
        const dn::SubRef r = dn::pickMeshFace(m_doc, projectorFor(vp), [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); },
                                              ON_2dPoint(screen.x(), screen.y()));
        const dn::Object* o = r ? m_doc.find(r.id) : nullptr;
        const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (!m || r.index >= m->m_F.Count()) return;
        const ON_MeshFace& f = m->m_F[r.index];
        ON_Polyline pl;
        for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) pl.Append(m->Vertex(f.vi[k]));
        pl.Append(pl[0]);
        hover.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
    } else if (pr.hoverParts && (pr.pickEdges || pr.pickFaces)) {
        // Card MOD-EDGES: the polysurface edge (or face's outline) a click would take; card 75F (F06): only on the objects
        // the prompt takes them from (another object's edge lit up under the cursor, and a click on it did nothing).
        const auto project = projectorFor(vp);
        const ON_2dPoint at(screen.x(), screen.y());
        std::function<double(const ON_3dPoint&)> distance;
        if (vp->facesHide()) distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
        const dn::SubRef r = pr.pickEdges ? dn::pickEdge(m_doc, project, at, 6.0, distance, pr.partsOf)
                                          : dn::pickBrepFace(m_doc, project, [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); }, at, 6.0,
                                                             pr.partsOf);
        const dn::Object* o = r ? m_doc.find(r.id) : nullptr;
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) return;
        if (pr.pickEdges && r.index >= 0 && r.index < b->m_E.Count()) {
            if (ON_Curve* c = b->m_E[r.index].DuplicateCurve()) hover.curves.emplace_back(c);
        } else if (pr.pickFaces && r.index >= 0 && r.index < b->m_F.Count()) {
            const ON_BrepFace& f = b->m_F[r.index];
            for (int l = 0; l < f.LoopCount(); ++l)
                for (int t = 0; t < f.Loop(l)->TrimCount(); ++t)
                    if (const ON_BrepEdge* e = f.Loop(l)->Trim(t)->Edge())
                        if (ON_Curve* c = e->DuplicateCurve()) hover.curves.emplace_back(c);
        }
    } else if (pr.subdMeshParts && (pr.pickEdges || pr.faceUnderCursor)) {
        // Card CALL-SUBD: the polysurface's, SubD's or mesh's face (or edge) a click would take, outlined.
        const bool edge = pr.pickEdges;
        const dn::SubRef r = edge ? promptEdgeUnder(vp, screen) : promptFaceUnder(vp, screen);
        if (!r) return;
        const dn::CalloutScope scope = edge ? dn::CalloutScope::Edges : dn::CalloutScope::Faces;
        dn::CalloutPartShape shape;
        dn::calloutPartShape(m_doc, r.id, scope, dn::calloutPartIndexFromPick(m_doc, r.id, scope, r.index), shape);
        for (const auto& l : shape.lines) {
            ON_Polyline pl;
            for (const auto& q : l) pl.Append(q);
            if (pl.Count() >= 2) hover.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
        }
    } else {
        return;
    }
    if (!hover.curves.empty() || !hover.dots.empty()) preview.marks.push_back(std::move(hover));
}

dn::SnapResult MainWindow::snapAt(const ViewportWidget* vp, const QPointF& screen) const
{
    if (!m_runner.active() || m_runner.prompt().selectObjects || m_runner.prompt().pickCurve ||
        m_runner.prompt().pickEdges || m_runner.prompt().pickFaces || m_runner.prompt().noSnap ||
        m_runner.prompt().pickMeshEdges || m_runner.prompt().pickMeshVertices)
        return {};
    const auto curves = m_runner.snapCurves();  // kept alive for the call
    std::vector<const ON_Curve*> extra;
    for (const auto& c : curves) extra.push_back(c.get());
    const dn::SnapSettings settings = snapSettings(vp);
    const dn::SnapResult r = dn::findSnap(m_doc, projectorFor(vp), ON_2dPoint(screen.x(), screen.y()), settings,
                                          m_runner.lastPoint(), m_runner.snapTargets(), extra);
    if (r) return r;
    // SmartTrack (docs/commands/osnap_more.md): on a guide through a point rested on, or where two cross.
    if (const dn::TrackResult t = trackAt(vp, screen))
        return {dn::SnapKind::Track, settings.project ? settings.plane.ClosestPointTo(t.point) : t.point};
    return onObjectAt(vp, screen, settings);
}

dn::SnapResult MainWindow::onObjectAt(const ViewportWidget* vp, const QPointF& screen, const dn::SnapSettings& settings) const
{
    // Card B-A (docs/commands/buttons_finish.md): the persistent OnCrv, OnSrf and OnPolysrf, with nothing else found.
    if (!vp || !settings.enabled || settings.suspended) return {};
    auto on = [&](dn::SnapKind k) { return settings.on.count(k) != 0; };
    if (!on(dn::SnapKind::OnCrv) && !on(dn::SnapKind::OnSrf) && !on(dn::SnapKind::OnPolysrf)) return {};
    const dn::Projector project = projectorFor(vp);
    const ON_2dPoint cursor(screen.x(), screen.y());
    std::function<double(const ON_3dPoint&)> depth;
    if (vp->facesHide()) depth = [vp](const ON_3dPoint& p) { return vp->distanceFromViewer(p); };
    auto finish = [&](dn::SnapKind k, const ON_3dPoint& p) {
        return dn::SnapResult{k, settings.project ? settings.plane.ClosestPointTo(p) : p};
    };
    if (on(dn::SnapKind::OnCrv))
        if (const dn::SubRef c = dn::pickCurveOrEdge(m_doc, project, cursor, settings.tolerance, {}, depth))
            return finish(dn::SnapKind::OnCrv, c.at);
    if (on(dn::SnapKind::OnSrf) || on(dn::SnapKind::OnPolysrf)) {
        const auto noDepth = depth ? depth : [](const ON_3dPoint&) { return 0.0; };
        if (const dn::SubRef f = dn::pickBrepFace(m_doc, project, noDepth, cursor, 0)) {
            const dn::Object* o = m_doc.find(f.id);
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            const bool single = b && b->m_F.Count() == 1;
            if (b && f.at.IsValid() && (single ? on(dn::SnapKind::OnSrf) : on(dn::SnapKind::OnPolysrf)))
                return finish(single ? dn::SnapKind::OnSrf : dn::SnapKind::OnPolysrf, f.at);
        }
    }
    return {};
}

// ---------------------------------------------------------------- docs/commands/osnap_more.md

dn::SnapSettings MainWindow::snapSettings(const ViewportWidget* vp) const
{
    dn::SnapSettings s = m_snap;
    dn::applySnapModes(s);
    if (vp) s.plane = vp->cplane();
    return s;
}

dn::TrackResult MainWindow::trackAt(const ViewportWidget* vp, const QPointF& screen) const
{
    const dn::SnapModes& modes = dn::snapModes();
    if (!vp || !modes.smartTrack || modes.suspended || !m_snap.enabled || m_tracker.points().empty() ||
        !m_runner.active() || m_runner.prompt().sketchInfer || m_runner.runCount() != m_trackRun)
        return {};
    dn::TrackQuery q;
    q.plane = vp->cplane();
    const ON_Line ray = vp->viewRay(screen);
    q.ray = ray;
    q.cursor = dn::ontoPlane(q.plane, ray.from, ray);
    q.pixelSize = [vp, ray](const ON_3dPoint& p) {
        ON_3dVector u;
        if (!u.PerpendicularTo(ray.Direction()) || !u.Unitize()) return 0.0;
        const double eps = std::max(1e-6, 1e-3 * std::max(1.0, (p - ray.from).Length()));
        const QPointF a = vp->worldToScreen(p), b = vp->worldToScreen(p + eps * u);
        const double px = std::hypot(b.x() - a.x(), b.y() - a.y());
        return std::isfinite(px) && px > 1e-12 ? eps / px : 0.0;
    };
    return dn::smartTrack(m_tracker.points(), q);
}

void MainWindow::smartTrackHover(ViewportWidget* vp, const QPointF& screen, const ON_3dPoint& onPlane,
                                 const dn::SnapResult& snap)
{
    if (!m_trackTimer) {
        m_trackTimer = new QTimer(this);
        m_trackTimer->setSingleShot(true);
        m_trackClock.start();
        connect(m_trackTimer, &QTimer::timeout, this, [this] {
            // Rested long enough: remembered (or forgotten), and the cursor's cue drawn again.
            if (!m_trackPending || !m_trackView) return;
            if (m_tracker.hover(m_trackPending, double(m_trackClock.elapsed()), m_doc.absoluteTolerance()))
                emit m_trackView->cursorMoved(m_trackView, m_trackScreen, m_trackOnPlane);
        });
    }
    if (!m_runner.active() || m_runner.runCount() != m_trackRun) {  // the points are kept for one command
        m_tracker.clear();
        m_trackPending.reset();
        m_trackRun = m_runner.runCount();
    }
    const bool resting = snap && snap.kind != dn::SnapKind::Near && snap.kind != dn::SnapKind::Track;
    if (!dn::snapModes().smartTrack || !m_runner.active() || m_runner.prompt().sketchInfer || !resting) {
        m_trackPending.reset();
        m_tracker.hover(std::nullopt, double(m_trackClock.elapsed()));
        m_trackTimer->stop();
        return;
    }
    const dn::TrackPoint p{snap.point, dn::curveDirectionsAt(m_doc, snap.point)};
    const bool same = m_trackPending && m_trackPending->at.DistanceTo(p.at) <= m_doc.absoluteTolerance();
    m_trackPending = p;
    m_trackView = vp;
    m_trackScreen = screen;
    m_trackOnPlane = onPlane;
    m_tracker.hover(p, double(m_trackClock.elapsed()), m_doc.absoluteTolerance());
    if (!same) m_trackTimer->start(int(dn::SmartTracker::kDwellMs) + 20);
}

bool MainWindow::runSnapToggleTyped(const QString& text)
{
    const QString name = text.section(u' ', 0, 0);
    if (!dn::isSnapToggle(name.toStdString())) return false;
    std::string message;
    dn::runSnapToggle(name.toStdString(), text.section(u' ', 1).trimmed().toStdString(), message);
    say(QString::fromStdString(message));
    return true;
}

void MainWindow::updateSnapStatus()
{
    const dn::SnapModes& m = dn::snapModes();
    if (m_osnapButton) {
        // DisableOsnap: greyed and struck through, its tick kept.
        m_osnapButton->setStyleSheet(m.suspended ? QStringLiteral("QToolButton { color: #9a9a9a; text-decoration: line-through; }"
                                                                  "QToolButton:checked { background: #e8e8e8; }")
                                                 : QStringLiteral("QToolButton:checked { font-weight: bold; background: #dcdcdc; }"));
        m_osnapButton->setToolTip(m.suspended ? qtr("Osnap: paused (DisableOsnap turns it back on)")
                                              : qtr("Osnap: object snaps on or off"));
    }
    if (m_smartTrackButton && m_smartTrackButton->isChecked() != m.smartTrack) {
        const QSignalBlocker block(m_smartTrackButton);
        m_smartTrackButton->setChecked(m.smartTrack);
    }
    if (m_projectBox && m_projectBox->isChecked() != m.project) {
        const QSignalBlocker block(m_projectBox);
        m_projectBox->setChecked(m.project);
    }
    if (m_osnapBar) m_osnapBar->setVisible(m.showBar);
}

void MainWindow::applySelection(const std::vector<dn::ObjectId>& ids, Qt::KeyboardModifiers mods)
{
    if (mods & Qt::MetaModifier) mods |= Qt::ControlModifier;  // the Control key removes too, like Cmd
    // On macOS Qt reports the Command key as ControlModifier.
    // While a command asks for objects, picks add to the selection (as with Shift).
    // Cmd + Shift: just the object picked, apart from its group. Otherwise picking a group member picks
    // the whole group (docs/commands/group.md).
    if ((mods & Qt::ShiftModifier) && (mods & Qt::ControlModifier)) {
        for (dn::ObjectId id : ids) m_doc.select(id, true);
        return;
    }
    std::vector<dn::ObjectId> picked = m_doc.withGroups(ids);
    // The command's step and the selection filter (docs/commands/select_more.md) take only some kinds: the others are
    // passed over.
    if (const unsigned kinds = pickKinds(); kinds != dn::SelectAnyKind) {
        const size_t before = picked.size();
        const dn::ObjectId passed = before ? picked.front() : 0;
        std::erase_if(picked, [&](dn::ObjectId id) {
            const dn::Object* o = m_doc.find(id);
            return !o || !dn::selectKindAllows(kinds, *o->geometry);
        });
        if (picked.empty() && before) filterHint(passed);
    }
    if (picked.empty() && !(mods & Qt::ControlModifier) && m_runner.active() && m_runner.prompt().selectObjects) return;
    const bool adding = (mods & Qt::ShiftModifier) ||
                        (m_runner.active() && m_runner.prompt().selectObjects && !(mods & Qt::ControlModifier));
    if (adding) {
        if (picked.size() == 1) m_doc.select(picked[0], true);
        else m_doc.selectBatch(picked);
    } else if (mods & Qt::ControlModifier) {
        for (dn::ObjectId id : picked) m_doc.select(id, false);
    } else {
        m_doc.setSelection(picked);
    }
}

void MainWindow::selectByClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods)
{
    if (mods & Qt::MetaModifier) mods |= Qt::ControlModifier;  // Control (Qt's Meta on macOS) works like Cmd
    const ON_2dPoint at(screen.x(), screen.y());
    if (m_doc.anyPointsOn() && (!m_runner.active() || m_runner.prompt().pickPoints) && controlPointsTaken()) {
        // Control points shown: a click on one picks it before any curve.
        if (const dn::PointRef ref = dn::pickControlPoint(m_doc, projectorFor(vp), at, 6.0)) {
            applyPointSelection({ref}, mods);
            return;
        }
    }
    const auto project = projectorFor(vp);
    // Everything under the cursor, in the order clicks take it (docs/commands/pick_overlapping.md). Shaded: faces can be
    // picked and edges behind another object's face cannot, so only what lies exactly on the object hit is with it.
    std::vector<dn::ObjectId> under;
    const unsigned kinds = pickKinds();  // the step's kinds and the selection filter's
    dn::ObjectId passed = 0;             // something there that the filter passes over
    auto takes = [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        return o && dn::selectKindAllows(kinds, *o->geometry);
    };
    if (kinds != dn::SelectAnyKind) {
        // The step takes only some kinds: everything of those kinds under the cursor, the nearest shaded one first
        // (a curve lying on a surface is picked, not the surface).
        under = dn::pickAll(m_doc, project, at, 6.0);
        if (!under.empty()) passed = under.front();
        std::erase_if(under, [&](dn::ObjectId id) { return !takes(id); });
        if (vp->facesShown()) {  // a face's inside, when its kind is wanted
            const dn::ObjectId hit = dn::pickShaded(m_doc, project, [vp](const ON_3dPoint& p) { return vp->distanceFromViewer(p); }, at, 6.0);
            if (hit && takes(hit) && std::find(under.begin(), under.end(), hit) == under.end()) under.insert(under.begin(), hit);
        }
    } else if (vp->facesHide()) {
        const dn::ObjectId hit = dn::pickShaded(m_doc, project, [vp](const ON_3dPoint& p) { return vp->distanceFromViewer(p); }, at, 6.0);
        if (hit) {
            under.push_back(hit);
            const dn::Object* h = m_doc.find(hit);
            for (dn::ObjectId id : dn::pickAll(m_doc, project, at, 6.0))
                if (id != hit && h && dn::sameGeometry(*h->geometry, *m_doc.find(id)->geometry, m_doc.absoluteTolerance())) under.push_back(id);
            // Curves and edges drawn there that no face hides (a curve lying on a surface's edge, the user 2026-11-14);
            // the curves before a surface, so the first click takes the curve and the next the surface.
            for (dn::ObjectId id : dn::pickAllVisible(m_doc, project, [vp](const ON_3dPoint& p) { return vp->distanceFromViewer(p); }, at, 6.0))
                if (std::find(under.begin(), under.end(), id) == under.end()) under.push_back(id);
            std::stable_partition(under.begin(), under.end(), [&](dn::ObjectId id) {
                const dn::Object* o = m_doc.find(id);
                return o && (ON_Curve::Cast(o->geometry.get()) || ON_Point::Cast(o->geometry.get()));
            });
        }
    } else {
        under = dn::pickAll(m_doc, project, at, 6.0);
    }
    if (under.empty()) {
        m_pickCycle.reset();
        // Card 77R: a click inside a face in a pick mode that takes nothing there is answered too.
        if (!passed && dn::subdModeOf(m_selFilter) != dn::SubDMode::Object && !m_runner.active())
            passed = dn::pickFace(m_doc, project, [vp](const ON_3dPoint& p) { return vp->distanceFromViewer(p); }, at);
        if (passed && dn::filterActive(m_selFilter)) filterHint(passed);
        if (!(mods & (Qt::ShiftModifier | Qt::ControlModifier)) &&
            !(m_runner.active() && m_runner.prompt().selectObjects)) {  // a miss mid-command keeps the picks
            m_doc.clearSelection();
            m_doc.clearPointSelection();
        }
        return;
    }
    if ((mods & Qt::AltModifier) && under.size() > 1) {
        pickFromList(vp, screen, under, mods & ~Qt::AltModifier);
        return;
    }
    using Mode = dn::PickCycle::Mode;
    const bool adding = (mods & Qt::ShiftModifier) || (m_runner.active() && m_runner.prompt().selectObjects && !(mods & Qt::ControlModifier));
    const Mode mode = adding ? Mode::Add : (mods & Qt::ControlModifier) ? Mode::Remove : Mode::Replace;
    size_t k = 0;
    const dn::ObjectId id = m_pickCycle.next(m_doc, under, at, mode, &k);
    if (!(mods & (Qt::ShiftModifier | Qt::ControlModifier))) m_doc.clearPointSelection();
    applySelection({id}, mods);
    if (under.size() > 1)
        say(qtr("%1 objects overlap here (%2/%1: %3). Click again for the next one; Option-click for a list.")
                .arg(under.size())
                .arg(k + 1)
                .arg(QString::fromStdString(dn::objectLabel(m_doc, id))));
}

void MainWindow::pickFromList(ViewportWidget* vp, const QPointF& screen, const std::vector<dn::ObjectId>& under, Qt::KeyboardModifiers mods)
{
    QMenu menu(this);
    for (size_t i = 0; i < under.size(); ++i) {
        QAction* a = menu.addAction(QStringLiteral("%1. %2").arg(i + 1).arg(QString::fromStdString(dn::objectLabel(m_doc, under[i]))));
        a->setData(QVariant::fromValue<qulonglong>(under[i]));
    }
    // The one the mouse is over is highlighted in the viewports.
    connect(&menu, &QMenu::hovered, this, [this](QAction* a) {
        dn::Preview pv;
        pv.highlight = true;
        if (const dn::Object* o = m_doc.find(dn::ObjectId(a->data().toULongLong())))
            for (auto& piece : dn::wireframe(*o->geometry)) pv.shapes.push_back(std::move(piece));
        for (auto* v : m_viewports) v->setPreview(pv);
    });
    QAction* chosen = menu.exec(vp->mapToGlobal(screen.toPoint()));
    for (auto* v : m_viewports) v->setPreview({});
    if (!chosen) return;
    if (!(mods & (Qt::ShiftModifier | Qt::ControlModifier))) m_doc.clearPointSelection();
    m_pickCycle.reset();
    applySelection({dn::ObjectId(chosen->data().toULongLong())}, mods);
}

bool MainWindow::orthoActive() const
{
    // Holding Shift turns Ortho the other way for as long as it is held.
    return m_ortho != bool(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier);
}

ON_3dPoint MainWindow::dragged(ViewportWidget* vp, const QPointF& screen, const ON_3dPoint& p) const
{
    if (!m_runner.active() || !m_runner.prompt().dragThrough) return p;
    ON_Plane level = vp->cplane();
    level.SetOrigin(*m_runner.prompt().dragThrough);
    const ON_Line ray = vp->viewRay(screen);
    if (std::abs(ray.Direction().UnitVector() * level.zaxis) < 1e-3) return p;  // looking along the plane: as it was
    double t = 0;
    if (!ON_Intersect(ray, level, &t)) return p;
    const ON_3dPoint hit = ray.PointAt(t);
    return hit.IsValid() && vp->inFrontOfCamera(hit) ? hit : p;
}

ON_3dPoint MainWindow::orthoed(ViewportWidget* vp, const QPointF& screen, const ON_3dPoint& p) const
{
    const auto base = m_runner.orthoBase();
    // Sketch drawing infers its own axes; Shift locks the inference there (docs/commands/sketch_draw_infer.md).
    if (m_runner.active() && m_runner.prompt().sketchInfer) return p;
    if (!p.IsValid() || m_runner.prompt().selectObjects || m_runner.prompt().pickCurve || m_runner.prompt().pickEdges ||
        m_runner.prompt().pickFaces || m_runner.prompt().pickMeshEdges || m_runner.prompt().pickMeshVertices)
        return p;
    // Grid Snap without Ortho (docs/commands/grid_snap.md): the nearest grid point.
    if (!orthoActive() || !base) return gridSnapped(vp, p, std::nullopt, false);
    // The cursor taken at the base point's height (on the plane through it, parallel to the construction
    // plane): from a base off the plane, the cursor's point on the plane itself can lie far away and send
    // Ortho the wrong way.
    ON_Plane level = vp->cplane();
    level.SetOrigin(*base);
    ON_3dPoint q = p;
    double t = 0;
    const ON_Line ray = vp->viewRay(screen);
    if (ON_Intersect(ray, level, &t)) {
        const ON_3dPoint hit = ray.PointAt(t);
        if (hit.IsValid() && vp->inFrontOfCamera(hit)) q = hit;
    }
    if (m_runner.prompt().orthoSquare) return gridSnapped(vp, dn::squarePoint(*base, q, vp->cplane()), base, true);
    // OrthoAngle's steps (90 unless changed); Grid Snap then steps along that direction.
    return gridSnapped(vp, dn::orthoAnglePoint(*base, q, vp->cplane(), m_orthoAngle), base, false);
}

ON_3dPoint MainWindow::constrained(ViewportWidget* vp, const QPointF& screen, const dn::SnapResult& snap) const
{
    ON_Line line = *m_runner.prompt().constrainTo;
    if (const auto& more = m_runner.prompt().constrainOr; !more.empty()) {
        double best = -1;
        auto tryLine = [&](const ON_Line& l) {
            if (vp->endOn(l, screen)) return;
            // Which way it runs on screen from its start: a step along it as long as a few pixels or so.
            const QPointF a = vp->worldToScreen(l.from);
            ON_3dVector d = l.Direction();
            if (!d.Unitize()) return;
            const QPointF b = vp->worldToScreen(l.from + 1e-3 * std::max(1e-3, vp->viewRay(a).from.DistanceTo(l.from)) * d);
            const QPointF along = b - a, to = screen - a;
            const double la = std::hypot(along.x(), along.y()), lt = std::hypot(to.x(), to.y());
            if (!(la > 0) || !(lt > 0)) return;
            const double c = (along.x() * to.x() + along.y() * to.y()) / (la * lt);
            if (const double fit = c > 0 ? c : -0.8 * c; fit > best) best = fit, line = l;  // ahead before behind
        };
        const ON_Line first = line;
        tryLine(first);
        for (const ON_Line& l : more) tryLine(l);
    }
    if (snap && vp->endOn(line, screen))  // looking down the line: the snap counts as where the cursor is
        return vp->screenToLine(line, vp->worldToScreen(snap.point));
    if (snap) {  // a snap is moved onto the line
        double t = 0;
        line.ClosestPointTo(snap.point, &t);
        return line.PointAt(t);
    }
    return vp->screenToLine(line, screen);
}

void MainWindow::applyPointSelection(const std::vector<dn::PointRef>& refs, Qt::KeyboardModifiers mods)
{
    if (mods & Qt::MetaModifier) mods |= Qt::ControlModifier;  // the Control key removes too, like Cmd
    if (mods & Qt::ShiftModifier) {
        for (const auto& r : refs) m_doc.selectPoint(r.id, r.index, true);
    } else if (mods & Qt::ControlModifier) {
        for (const auto& r : refs) m_doc.selectPoint(r.id, r.index, false);
    } else {
        m_doc.clearSelection();
        m_doc.clearPointSelection();
        for (const auto& r : refs) m_doc.selectPoint(r.id, r.index, true);
    }
}

// Card USD-IN: asked for once however many changes came before the event loop runs again (each change asked for its
// own; a command that made thousands of changes left thousands of these, each going through the whole selection).
void MainWindow::updateGumballSoon()
{
    if (m_gumballSoon) return;
    m_gumballSoon = true;
    QTimer::singleShot(0, this, [this] {
        m_gumballSoon = false;
        updateGumball();
    });
}

void MainWindow::updateGumball()
{
    if (sdfGumball()) return;  // batch 23: on the part SDFEdit has chosen (docs/commands/sdf.md)
    if (directGumball()) return;  // batch 25: on the faces picked (docs/commands/direct_pick_drag.md)
    // Shown on the selection when no command runs and nothing else is being dragged.
    ON_3dPoint c = ON_3dPoint::UnsetPoint;
    if (m_gumballOn && !m_runner.active() && !m_dragging) c = dn::gumballCenter(m_doc, m_gumballPin);
    // Card 47B: a tracery curve shows its own grips instead (it is moved by its rules, never as a free curve)
    if (const auto sel = m_doc.selected(); sel.size() == 1 && !dn::tracery::productOf(m_doc, sel[0]).first.empty()) c = ON_3dPoint::UnsetPoint;
    const bool extrudable = dn::canGumballExtrude(m_doc);
    for (auto* v : m_viewports)
        if (!v->gumballDragging()) v->setGumball(c, extrudable, dn::gumballAxes(m_doc, m_gumballAlign, v->cplane()));
}

void MainWindow::setGumballAlign(dn::GumballAlign a, bool save)
{
    m_gumballAlign = a;
    const QString name = a == dn::GumballAlign::CPlane ? QStringLiteral("CPlane")
                         : a == dn::GumballAlign::World ? QStringLiteral("World")
                                                         : QStringLiteral("Object");
    if (save) QSettings().setValue(QStringLiteral("gumball/align"), name);
    if (m_gumballButton) m_gumballButton->setText(qtr("Gumball (%1)", a == dn::GumballAlign::CPlane ? qtr("CPlane")
                                                           : a == dn::GumballAlign::World ? qtr("World")
                                                                                          : qtr("Object")));
    updateGumball();
}

void MainWindow::dragGumball(ViewportWidget* vp, dn::GumballPart part, const QPointF& start, const QPointF& screen,
                             int phase)
{
    const bool copy = QGuiApplication::keyboardModifiers() & Qt::AltModifier;  // Option: leave the original
    const dn::GumballShape g = vp->gumballShape();
    // Snaps for moves and scales, projected onto the axis or plane by the drag.
    std::optional<ON_3dPoint> snapPoint;
    dn::SnapResult snap;
    if (phase != 2 && !dn::isRotatePart(part)) {
        // Not onto what is being moved (it would drag itself along); a copy may snap to its original.
        std::vector<dn::ObjectId> moving = copy ? std::vector<dn::ObjectId>{} : dn::transformTargets(m_doc);
        // 修正 2026-11-19 (user: SDFEdit moves sprang back or went only to some places): an SDF object's mesh is tens of
        // thousands of small triangles, so End / Near / Int found a point under the cursor almost everywhere and the
        // move jumped there. The gumball does not snap to SDF objects (docs/commands/sdf.md).
        for (const dn::Object& o : m_doc.objects())
            if (o.geometry && dn::isSdf(*o.geometry)) moving.push_back(o.id);
        for (const auto& [id, f] : m_doc.faceParts()) moving.push_back(id);  // batch 25: not onto the faces' own solid
        snap = dn::findSnap(m_doc, projectorFor(vp), ON_2dPoint(screen.x(), screen.y()), snapSettings(vp), std::nullopt, {}, {},
                            moving);
        if (snap) snapPoint = snap.point;
    }
    // DragStrength (docs/commands/soft_transform.md): the drag goes only that share of the way (not onto a snap).
    dn::GumballDrag raw = dn::gumballDrag(g, part, vp->viewRay(start), vp->viewRay(screen), vp->cplane(), snapPoint, orthoActive(),
                                          m_rotateSnap);
    // Grid Snap on: moves in steps of its spacing (batch 17, docs/commands/grid_snap.md, decision 7); a snap wins.
    if (!snapPoint) raw = dn::steppedGumballDrag(g, part, vp->cplane(), raw, gridSnapStep(vp));
    dn::GumballDrag d = dn::strengthenedDrag(g, part, raw, snapPoint ? 1.0 : dn::dragStrength());
    // Card ALIGN (the user, 2026-12-07): one placed window or door dragged stays in its wall (a door slides only along
    // it) and lines up with the openings there within a few pixels; the lines and distances are shown.
    std::optional<dn::place::DragAligned> aligned;
    if (d.ok && (dn::isMovePart(part) || dn::isPlanePart(part) || part == dn::GumballPart::Center) && !copy && m_doc.selected().size() == 1) {
        const ON_3dPoint at = g.frame.origin;
        const QPointF a = vp->worldToScreen(at);
        const ON_3dVector sight = vp->viewRay(a).Direction();
        ON_3dVector across;
        across.PerpendicularTo(sight);
        across.Unitize();
        const double eps = std::max(1e-6, 1e-3 * std::max(1.0, at.DistanceTo(vp->viewRay(a).from)));
        const QPointF b = vp->worldToScreen(at + eps * across);
        const double px = std::hypot(b.x() - a.x(), b.y() - a.y());
        const double tol = px > 1e-12 ? 8 * eps / px : 0;
        aligned = dn::place::dragOpening(m_doc, m_doc.selected().front(), d.xf, tol);
        if (aligned) d.xf = aligned->xf;
    }
    if (sdfGumballDrag(d, phase)) return;  // batch 23: SDFEdit's part moves (docs/commands/sdf.md)
    if (directGumballDrag(vp, part, d, phase)) return;  // batch 25: picked faces (docs/commands/direct_pick_drag.md)
    if (phase == 0) {
        dn::Preview pv;
        ViewportWidget::LiveDrag live;
        if (d.ok) {
            if (dn::isExtrudePart(part)) {
                pv = dn::gumballExtrudePreview(m_doc, d.move);
            } else {
                // Objects moved whole are drawn live where they are going, the gumball with them;
                // moved control points still show as a preview (their curves change shape).
                pv = dn::gumballPreview(m_doc, d.xf, copy, true);
                live.active = true;
                live.xf = d.xf;
                live.copy = copy;
                live.ids = dn::gumballLiveObjects(m_doc, copy);
                if (!copy) live.ids = dn::withCaptives(m_doc, live.ids);  // a cage moved whole takes its captives along
                if (dn::isRotatePart(part)) {
                    // The angle swept: from where the drag began, round the gumball's axis.
                    const ON_3dVector axis = g.axis(dn::gumballAxis(part));
                    const ON_Plane plane(g.frame.origin, axis);
                    const ON_Line ray = vp->viewRay(start);
                    double t = 0;
                    if (ON_Intersect(ray, plane, &t)) {
                        ON_3dVector from = ray.PointAt(t) - g.frame.origin;
                        from -= (from * axis) * axis;
                        if (from.Unitize()) {
                            ON_3dVector to = from;
                            to.Transform(d.xf);
                            live.wedgeFrom = from;
                            live.wedgeAxis = axis;
                            live.wedgeAngle = std::atan2(ON_CrossProduct(from, to) * axis, from * to);
                        }
                    }
                }
            }
            m_readout->setText(QString::fromStdString(dn::gumballReadout(m_doc, part, d.value)));
            if (aligned) {  // card ALIGN: the lines it lines up with, the distances to its neighbours and its sill
                for (const ON_Line& l : aligned->guides) pv.guides.push_back({l.from, l.to});
                for (const auto& lab : aligned->labels) pv.labels.push_back(lab);
            }
        }
        for (auto* v : m_viewports) {
            v->setLiveDrag(live);
            v->setPreview(pv);
            v->setSnapMarker(snap ? snap.point : ON_3dPoint::UnsetPoint,
                             v == vp && snap ? QString::fromLatin1(dn::snapName(snap.kind)) : QString());
        }
        return;
    }
    for (auto* v : m_viewports) {
        v->setLiveDrag({});
        v->setPreview({});
        v->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
    }
    m_readout->setText(QString());
    if (phase == 1 && d.ok && !d.xf.IsIdentity(1e-12)) {
        const bool recorded = actionsGumball(g.frame, d.xf, copy, dn::isExtrudePart(part));  // card 71D
        if (dn::isExtrudePart(part)) {
            dn::applyGumballExtrude(m_doc, d.move);
        } else {
            // Picked points that could not move (a solid's corners the faces cannot follow ...): say why, and the
            // gumball stays where the points are (the user, 2026-12-03: "只操作轴动了").
            if (dn::applyGumball(m_doc, d.xf, copy) == 0 && !copy && !m_doc.selectedPoints().empty())
                say(QString::fromStdString(dn::pointsNotMovedWhy()));
            else
                pinGumballAfter(g.frame.origin, d.xf);
        }
        if (recorded) actionsGumballDone();
    }
    updateGumball();
}

void MainWindow::typeGumball(ViewportWidget* vp, dn::GumballPart part)
{
    if (directGumballTyped(vp, part)) return;  // batch 25: picked faces (docs/commands/direct_pick_drag.md)
    QString label;
    double initial = 0;
    if (dn::isMovePart(part)) label = qtr("Distance (mm)");
    else if (dn::isExtrudePart(part)) label = qtr("Extrusion distance (mm)");
    else if (dn::isRotatePart(part)) label = qtr("Angle (degrees)");
    else if (dn::isScalePart(part)) {
        label = qtr("Scale factor");
        initial = 1;
    } else if (part == dn::GumballPart::Center) {
        // A click on the centre ball: which way the gumball's axes point.
        QMenu menu(this);
        auto* group = new QActionGroup(&menu);
        for (const auto& [align, text] : {std::pair{dn::GumballAlign::Object, qtr("Align to Object")},
                                          std::pair{dn::GumballAlign::CPlane, qtr("Align to CPlane")},
                                          std::pair{dn::GumballAlign::World, qtr("Align to World")}}) {
            QAction* a = menu.addAction(text, this, [this, align] { setGumballAlign(align); });
            a->setCheckable(true);
            a->setChecked(m_gumballAlign == align);
            group->addAction(a);
        }
        menu.exec(QCursor::pos());
        return;
    } else {
        return;  // patches are for dragging only
    }
    bool ok = false;
    const double value = QInputDialog::getDouble(this, QStringLiteral("Gumball"), label, initial, -1e9, 1e9, 4, &ok);
    if (!ok) return;
    const dn::GumballShape g = vp->gumballShape();
    if (dn::isExtrudePart(part)) {
        if (std::abs(value) > m_doc.absoluteTolerance()) {
            const bool recorded = actionsGumball(g.frame, ON_Xform::TranslationTransformation(value * g.axis(dn::gumballAxis(part))), false, true);  // card 71D
            dn::applyGumballExtrude(m_doc, value * g.axis(dn::gumballAxis(part)));
            if (recorded) actionsGumballDone();
        }
        return;
    }
    if (const auto xf = dn::gumballTyped(g.frame, part, value)) {
        const bool recorded = actionsGumball(g.frame, *xf, false, false);  // card 71D
        const size_t moved = dn::applyGumball(m_doc, *xf, false);
        if (recorded) actionsGumballDone();
        if (moved == 0 && !m_doc.selectedPoints().empty()) say(QString::fromStdString(dn::pointsNotMovedWhy()));
        else pinGumballAfter(g.frame.origin, *xf);
        updateGumball();
    }
}

void MainWindow::pinGumballAfter(const ON_3dPoint& from, const ON_Xform& xf)
{
    // The gumball goes where the drag took it and stays there (a turn is round the same point next time).
    ON_3dPoint at = from;
    at.Transform(xf);
    m_gumballPin = dn::pinGumball(m_doc, at);
}

void MainWindow::dragPoints(ViewportWidget* vp, const QPointF& start, const QPointF& screen, bool done)
{
    const auto project = projectorFor(vp);
    if (!m_dragging) {
        // Starting: drag the selected points if the pressed one is among them, otherwise just it.
        const dn::PointRef ref = dn::pickControlPoint(m_doc, project, ON_2dPoint(start.x(), start.y()), 6.0);
        if (!ref) return;
        if (!m_doc.isPointSelected(ref.id, ref.index)) applyPointSelection({ref}, Qt::NoModifier);
        m_dragFrom = dn::shownPoints(m_doc, ref.id)[size_t(ref.index)];  // edit points too (card undo_edit_more)
        // DragMode (card undo_edit_more): the plane or line the point keeps to.
        m_dragConstraint = dn::dragMode() == dn::DragMode::CPlane
                               ? std::nullopt
                               : std::optional(dn::dragConstraint(m_doc, ref.id, ref.index, m_dragFrom, dn::dragMode(), vp->cplane(),
                                                                  vp->viewPlane()));
        // A dimension's points move in its own plane (docs/commands/dim_linear.md, section 8): one standing on a wall could
        // not be pulled up over the ground. Not where that plane is seen edge on.
        if (const dn::Object* o = m_doc.find(ref.id); o && dn::dragMode() == dn::DragMode::CPlane)
            if (const auto* a = ON_Annotation::Cast(o->geometry.get())) {
                ON_3dVector look = vp->viewRay(start).Direction();
                if (look.Unitize() && std::abs(look * a->Plane().zaxis) > 0.05) {
                    dn::DragConstraint c;
                    c.plane = ON_Plane(m_dragFrom, a->Plane().xaxis, a->Plane().yaxis);
                    m_dragConstraint = c;
                }
            }
        m_dragging = true;
        m_historyThrottle.reset();  // docs/commands/history.md
    }
    // Where the point goes: a snap if there is one (not onto where it started), otherwise the
    // cursor's movement across the construction plane.
    ON_3dVector d = vp->screenToCPlane(screen) - vp->screenToCPlane(start);
    if (m_dragConstraint) d = dn::dragMove(*m_dragConstraint, vp->viewRay(start), vp->viewRay(screen));  // DragMode
    // Not onto the lines of the cage or clipping plane whose points are dragged: they would hold the point on the frame it
    // is pulled from.
    std::vector<dn::ObjectId> own;
    for (const auto& [id, idx] : m_doc.selectedPoints())
        if (const dn::Object* o = m_doc.find(id); o && o->geometry && (dn::isCage(*o->geometry) || dn::isClippingPlane(*o->geometry) || ON_Annotation::Cast(o->geometry.get()))) own.push_back(id);
    dn::SnapResult snap = dn::findSnap(m_doc, project, ON_2dPoint(screen.x(), screen.y()), snapSettings(vp), std::nullopt, {}, {}, own);
    if (snap && snap.point.DistanceTo(m_dragFrom) > m_doc.absoluteTolerance()) d = snap.point - m_dragFrom;
    else if (orthoActive() && !m_dragConstraint)
        d = gridSnapped(vp, dn::orthoPoint(m_dragFrom, m_dragFrom + d, vp->cplane()), m_dragFrom, false) - m_dragFrom;
    else if (!m_dragConstraint && gridSnapStep(vp) > 0)  // Grid Snap (batch 17, docs/commands/grid_snap.md): moves in whole steps
        d = dn::steppedFrom(m_dragFrom, m_dragFrom + d, vp->cplane(), gridSnapStep(vp)) - m_dragFrom;
    if (!(snap && snap.point.DistanceTo(m_dragFrom) > m_doc.absoluteTolerance())) d *= dn::dragStrength();  // DragStrength
    for (auto* other : m_viewports)
        other->setSnapMarker(m_dragFrom + d, other == vp && snap ? QString::fromLatin1(dn::snapName(snap.kind)) : QString());
    const ON_Xform xf = ON_Xform::TranslationTransformation(d);
    if (!done) {
        dn::Preview pv;
        pv.highlight = true;  // the reshaped curve stands out from the curve as it was
        // Symmetry editing (docs/commands/subd_symmetry_edit.md): SubDs whose points follow across the mirror.
        auto dragged = m_doc.selectedPoints();
        for (dn::ObjectId id : dn::mirrorTransformTargets(m_doc)) dragged.emplace(id, std::vector<int>{});
        std::map<dn::ObjectId, std::shared_ptr<const ON_Geometry>> reshaped;  // for history's children (history.md)
        for (const auto& [id, idx] : dragged)
            if (auto g = [&] {
                    auto m = dn::mirrorTransformed(m_doc, id, xf);
                    // The soft transform's neighbours follow when it is on (docs/commands/soft_transform.md); edit
                    // points (EditPtOn) move the curve through them (card undo_edit_more).
                    return m ? std::move(m) : dn::shownPointsTransformed(m_doc, id, idx, xf);
                }()) {
                for (auto& piece : dn::wireframe(*g)) pv.shapes.push_back(std::move(piece));  // a surface: its lines
                for (auto& line : dn::controlPolygons(*g)) pv.guides.push_back(std::move(line));  // the net follows too
                const auto shown = m_doc.editPointsOn(id) ? dn::editPoints(*g) : dn::controlPoints(*g);  // undo_edit_more
                for (int i : idx)
                    if (size_t(i) < shown.size()) pv.markers.push_back(shown[size_t(i)]);
                // A cage's (or a control curve's) captives follow live (docs/commands/cage_edit.md).
                for (const auto& [cid, cg] : dn::captivesFollowing(m_doc, id, *g)) {
                    const auto* mesh = ON_Mesh::Cast(cg.get());
                    for (auto& piece : mesh && mesh->FaceCount() > 20000 ? dn::meshEdgeRuns(*mesh, true) : dn::wireframe(*cg))
                        pv.shapes.push_back(std::move(piece));
                }
                reshaped[id] = std::shared_ptr<const ON_Geometry>(std::move(g));
            }
        showHistoryFollowing(reshaped, pv);  // children made with history follow live (docs/commands/history.md)
        std::string told = dn::lengthText(m_doc, d.Length());
        // One dimension: what it now measures (docs/commands/dim_linear.md, section 8).
        if (reshaped.size() == 1)
            if (const auto* a = ON_Dimension::Cast(reshaped.begin()->second.get())) told = dn::anyDimensionDrawing(*a, m_doc.effectiveDimStyle(*a)).text;
        m_readout->setText(QString::fromStdString(told));
        for (auto* v : m_viewports) v->setPreview(pv);
        return;
    }
    m_dragging = false;
    for (auto* v : m_viewports) v->setPreview({});
    m_readout->setText(QString());
    if (d.Length() <= m_doc.absoluteTolerance()) return;
    m_doc.beginUndo("Drag control points");
    bool failed = false;
    auto dragged = m_doc.selectedPoints();
    for (dn::ObjectId id : dn::mirrorTransformTargets(m_doc)) dragged.emplace(id, std::vector<int>{});
    std::vector<std::pair<dn::ObjectId, std::unique_ptr<ON_Geometry>>> moved;  // worked out before any is replaced
    for (const auto& [id, idx] : dragged) {
        auto g = dn::mirrorTransformed(m_doc, id, xf);
        if (!g) g = dn::shownPointsTransformed(m_doc, id, idx, xf);  // edit points too (card undo_edit_more)
        if (g) moved.emplace_back(id, std::move(g));
        else failed = true;
    }
    for (const auto& [id, g] : moved) m_doc.replace(id, *g);
    m_doc.endUndo();
    if (failed) say(QString::fromStdString(dn::pointsNotMovedWhy()));
}

std::vector<dn::BoxSample> MainWindow::boxSamples(ViewportWidget* vp, const QRectF& rect) const
{
    // Every selectable curve the box reaches, drawn about every 4 pixels, each point marked inside or not.
    std::vector<dn::BoxSample> out;
    const auto project = projectorFor(vp);
    for (const dn::Object& o : m_doc.objects()) {
        if (!m_doc.isSelectable(o) || !ON_Curve::Cast(o.geometry.get())) continue;
        const std::vector<ON_3dPoint> pts = dn::displayPoints(*o.geometry);
        std::vector<dn::BoxSample> mine;
        bool reached = false;
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const ON_2dPoint a = project(pts[i]), b = project(pts[i + 1]);
            const int n = std::max(1, int(std::ceil(a.DistanceTo(b) / 4.0)));
            for (int k = 0; k < n; ++k) {
                const double t = double(k) / n;
                const ON_2dPoint q = (1 - t) * a + t * b;
                const bool inside = rect.contains(QPointF(q.x, q.y));
                reached = reached || inside;
                mine.push_back({o.id, (1 - t) * pts[i] + t * pts[i + 1], inside});
            }
        }
        if (!pts.empty()) {
            const ON_2dPoint q = project(pts.back());
            mine.push_back({o.id, pts.back(), rect.contains(QPointF(q.x, q.y))});
            reached = reached || mine.back().inside;
        }
        if (reached) out.insert(out.end(), mine.begin(), mine.end());
    }
    return out;
}

void MainWindow::selectByBox(ViewportWidget* vp, const QRectF& rect, bool crossing, Qt::KeyboardModifiers mods)
{
    if (m_doc.anyPointsOn() && (!m_runner.active() || m_runner.prompt().pickPoints) &&
        controlPointsTaken()) {  // control points shown: a box picks points only
        applyPointSelection(dn::pickControlPointsInRect(m_doc, projectorFor(vp), ON_2dPoint(rect.left(), rect.top()),
                                                        ON_2dPoint(rect.right(), rect.bottom())),
                            mods);
        return;
    }
    applySelection(dn::pickInRect(m_doc, projectorFor(vp), ON_2dPoint(rect.left(), rect.top()),
                                  ON_2dPoint(rect.right(), rect.bottom()), crossing),
                   mods);
}

void MainWindow::dragGumballForCheck(const QString& viewport, const QString& part, const QPointF& offset)
{
    for (auto* vp : m_viewports) {
        if (vp->title().compare(viewport, Qt::CaseInsensitive) != 0 || !vp->gumballShown()) continue;
        const dn::GumballShape g = vp->gumballShape();
        const char a = part.isEmpty() ? 'X' : part.back().toLatin1();
        const int axis = a == 'Y' ? 1 : a == 'Z' ? 2 : 0;
        ON_3dPoint handle = g.frame.origin;
        if (part.startsWith(QStringLiteral("Move"))) handle = g.frame.origin + 0.8 * g.size * g.axis(axis);
        else if (part.startsWith(QStringLiteral("Rotate"))) handle = g.arc(axis)[12];
        else if (part.startsWith(QStringLiteral("Scale"))) handle = g.scaleBox(axis);
        const QPointF at = vp->worldToScreen(handle);
        auto send = [vp](QEvent::Type type, const QPointF& pos, Qt::MouseButtons buttons) {
            QMouseEvent e(type, pos, vp->mapToGlobal(pos), Qt::LeftButton, buttons, Qt::NoModifier);
            QApplication::sendEvent(vp, &e);
        };
        send(QEvent::MouseButtonPress, at, Qt::LeftButton);
        for (int i = 1; i <= 8; ++i) send(QEvent::MouseMove, at + offset * (i / 8.0), Qt::LeftButton);
        return;
    }
}

void MainWindow::hoverButtonCorner(const QString& actionId)
{
    for (CommandButton* b : findChildren<CommandButton*>()) {
        if (b->def().left != actionId || b->def().flyout.isEmpty()) continue;
        const QPointF at(b->width() - 3, b->height() - 3);
        QEnterEvent enter(at, b->mapTo(this, at), b->mapToGlobal(at));
        QApplication::sendEvent(b, &enter);
        QMouseEvent move(QEvent::MouseMove, at, b->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(b, &move);
        return;
    }
}

void MainWindow::hoverAt(const QString& viewport, const ON_3dPoint& world, const QPointF& pixelOffset)
{
    for (auto* vp : m_viewports) {
        if (vp->title().compare(viewport, Qt::CaseInsensitive) != 0) continue;
        const QPointF pos = vp->worldToScreen(world) + pixelOffset;
        QMouseEvent move(QEvent::MouseMove, pos, vp->mapToGlobal(pos), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &move);
    }
}

void MainWindow::clickAt(const QString& viewport, const ON_3dPoint& world)
{
    for (auto* vp : m_viewports) {
        if (vp->title().compare(viewport, Qt::CaseInsensitive) != 0) continue;
        const QPointF pos = vp->worldToScreen(world);
        const QPointF global = vp->mapToGlobal(pos);
        QMouseEvent move(QEvent::MouseMove, pos, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &move);
        QApplication::sendEvent(vp, &press);
        QApplication::sendEvent(vp, &release);
    }
}

void MainWindow::dragAt(const QString& viewport, const ON_3dPoint& from, const ON_3dPoint& to, bool hold)
{
    for (auto* vp : m_viewports) {
        if (vp->title().compare(viewport, Qt::CaseInsensitive) != 0) continue;
        const QPointF a = vp->worldToScreen(from), b = vp->worldToScreen(to);
        auto send = [vp](QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent ev(type, pos, vp->mapToGlobal(pos), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(vp, &ev);
        };
        send(QEvent::MouseMove, a, Qt::NoButton, Qt::NoButton);
        send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
        for (int i = 1; i <= 10; ++i) send(QEvent::MouseMove, a + (b - a) * (i / 10.0), Qt::NoButton, Qt::LeftButton);
        if (!hold) send(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
    }
}

void MainWindow::orbitPerspective(double dx, double dy)
{
    for (auto* vp : m_viewports)
        if (vp->view() == ViewportWidget::View::Perspective) vp->orbit(dx, dy);
}

void MainWindow::benchOrbit(int frames)
{
    std::printf("%s\n", qPrintable(benchOrbitText(frames, false)));
    std::fflush(stdout);
}

QString MainWindow::benchOrbitText(int frames, bool turnBack)
{
    QString out;
    if (qEnvironmentVariableIsSet("DNURBS_BENCH_MOUSE")) {
        // A right-button drag in the Perspective view as a hand makes it: mouse events, the event loop between them, and
        // every viewport's paints counted (what turning the view costs in a four-view layout, not only the one view).
        for (auto* vp : m_viewports) {
            if (vp->view() != ViewportWidget::View::Perspective) continue;
            for (auto* v : m_viewports) v->grabFramebuffer();  // warm up
            QCoreApplication::processEvents();
            std::vector<int> before;
            for (auto* v : m_viewports) before.push_back(v->m_frames);
            const QPointF c(vp->width() * 0.5, vp->height() * 0.5);
            auto send = [&](QEvent::Type type, const QPointF& at, Qt::MouseButton b, Qt::MouseButtons bs) {
                QMouseEvent ev(type, at, vp->mapToGlobal(at), b, bs, Qt::NoModifier);
                QApplication::sendEvent(vp, &ev);
            };
            QElapsedTimer clock;
            clock.start();
            send(QEvent::MouseButtonPress, c, Qt::RightButton, Qt::RightButton);
            for (int i = 1; i <= frames; ++i) {
                send(QEvent::MouseMove, c + QPointF(4.0 * i, 0), Qt::NoButton, Qt::RightButton);
                QCoreApplication::processEvents();  // the paints the move asked for
            }
            send(QEvent::MouseButtonRelease, c + QPointF(4.0 * frames, 0), Qt::RightButton, Qt::NoButton);
            const double total = clock.nsecsElapsed() * 1e-6;
            out += QString::asprintf("mouse drag: %d moves, %.1f ms a move; paints:", frames, total / frames);
            for (size_t k = 0; k < m_viewports.size(); ++k)
                out += QString::asprintf(" %s %d", qPrintable(m_viewports[k]->title()), m_viewports[k]->m_frames - before[k]);
            out += QStringLiteral("\n");
        }
    }
    for (auto* vp : m_viewports) {
        if (vp->view() != ViewportWidget::View::Perspective) continue;
        vp->grabFramebuffer();  // warm up (meshes and wireframes are made on the first paint); paints now
        vp->m_stageTimes = {};
        vp->m_frames = 0;
        QElapsedTimer clock;
        clock.start();
        for (int i = 0; i < frames; ++i) {
            vp->orbit(3, 0);
            vp->grabFramebuffer();  // paints at once (and reads the picture back, not counted in the stages)
        }
        const double total = clock.nsecsElapsed() * 1e-6;
        const auto& t = vp->m_stageTimes;
        size_t mv = 0, mf = 0, wp = 0;
        for (const dn::Object& o : m_doc.objects()) {
            if (auto m = dn::objectDisplayMesh(o)) mv += m->vertices.size(), mf += m->faces.size();
            for (const auto& w : *dn::cachedWire(o.geometry)) wp += w.pts.size();
        }
        out += QString::asprintf("[%zu mesh vertices, %zu faces, %zu wire points] ", mv, mf, wp);
        out += QString::asprintf("%d frames, %.1f ms a frame (painted %d): grid %.1f, mesh build %.1f, mesh draw %.1f, lines build %.1f, lines draw %.1f, rest %.1f",
                                 frames, total / frames, vp->m_frames, t[0] / frames, t[1] / frames, t[2] / frames, t[3] / frames, t[4] / frames, t[5] / frames);
        // Card 77K: how the shaded faces were drawn (instanced batches: a cloner's clones in one draw).
        const auto& st = vp->m_shadedStats;
        out += QString::asprintf("; shaded draw calls %d (%d instanced in %d batches, %d merged in %d)", st.calls, st.instanced, st.batches, st.mergedItems, st.merged);
        if (turnBack) {  // the view as it was (the control channel's "bench" leaves the user's view alone)
            vp->orbit(-3.0 * frames, 0);
            vp->update();
        }
    }
    return out;
}

void MainWindow::typeInputs(const QStringList& inputs)
{
    for (const QString& in : inputs) {
        // Let anything queued by the previous input run first, as it would between a person's actions.
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        const QString t = in.trimmed();
        if (t.startsWith(QStringLiteral("drag:"))) {
            // "drag:Top,x0,y0,z0,x1,y1,z1": a left-button drag; ",hold" at the end keeps the button down
            // (to see what is shown during the drag).
            const QStringList c = t.mid(5).split(u',');
            if (c.size() == 7 || c.size() == 8)
                dragAt(c[0], ON_3dPoint(c[1].toDouble(), c[2].toDouble(), c[3].toDouble()),
                       ON_3dPoint(c[4].toDouble(), c[5].toDouble(), c[6].toDouble()), c.size() == 8);
            continue;
        }
        if (t.startsWith(QStringLiteral("click:"))) {  // "click:Top,x,y,z": a left click in that viewport
            const QStringList c = t.mid(6).split(u',');
            if (c.size() == 4) clickAt(c[0], ON_3dPoint(c[1].toDouble(), c[2].toDouble(), c[3].toDouble()));
            continue;
        }
        if (t == u"ortho:on" || t == u"ortho:off") {  // Ortho for this run only (the saved setting is left alone)
            m_ortho = t == u"ortho:on";
            continue;
        }
        if (t.startsWith(QStringLiteral("mark:"))) {  // Markup marks and actions (see markupInput)
            markupInput(t.mid(5));
            continue;
        }
        if (t.startsWith(QStringLiteral("keys:"))) {  // "keys:bs": typed into the command line key by key (no Enter)
            m_prompt->setFocus();
            for (const QChar ch : t.mid(5)) {
                QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
                QApplication::sendEvent(m_prompt, &press);
                QCoreApplication::processEvents();
            }
            continue;
        }
        if (t.startsWith(QStringLiteral("key:"))) {  // "key:Return" / "key:Tab" / "key:Down": one key, where a person's would go
            const QString k = t.mid(4);
            const int code = k == u"Return" ? Qt::Key_Return : k == u"Tab" ? Qt::Key_Tab : k == u"Down" ? Qt::Key_Down
                           : k == u"Escape" ? Qt::Key_Escape : 0;
            QWidget* to = m_matcher && m_matcher->popup()->isVisible() ? static_cast<QWidget*>(m_matcher->popup()) : m_prompt;
            QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
            QApplication::sendEvent(to, &press);
            QCoreApplication::processEvents();
            continue;
        }
        if (t.startsWith(QStringLiteral("action:"))) {  // "action:solid.extrude_srf.face_to_boundary": a button pressed (its arguments too)
            runAction(t.mid(7));
            QCoreApplication::processEvents();
            continue;
        }
        if (t.startsWith(u'@')) {  // "@Vertical": click that option in the prompt
            const QString name = t.mid(1);
            const auto& opts = m_runner.prompt().options;
            for (std::size_t i = 0; i < opts.size(); ++i)
                if (QString::fromStdString(opts[i].name).compare(name, Qt::CaseInsensitive) == 0) {
                    emit m_promptLabel->linkActivated(QString::number(i));
                    break;
                }
            continue;
        }
        m_prompt->setText(t);
        runTypedCommand();
    }
}

void MainWindow::updateRunningButtons()
{
    const QString running = QString::fromStdString(m_runner.runningName());
    for (CommandButton* b : findChildren<CommandButton*>())
        b->setRunning((!running.isEmpty() && b->commandNames().contains(running, Qt::CaseInsensitive)) ||
                      (m_markup && b->commandNames().contains(QStringLiteral("Markup"))));
}

void MainWindow::fitPromptLabel()
{
    if (!m_promptLabel || !m_prompt || !m_promptRow) return;
    QWidget* area = m_promptLabel->parentWidget();
    if (!area) return;
    constexpr int kTypingWidth = 160;  // the typing box keeps at least this
    int others = kTypingWidth + m_promptRow->spacing() * (m_promptRow->count() - 1);
    if (m_whereButton) others += m_whereButton->sizeHint().width();
    const QMargins mm = m_promptRow->contentsMargins();
    // The row's own width: the area less what sits beside the row (the area's layout puts a label column left of it).
    const int rowWidth = m_promptRow->geometry().width() > 0 ? m_promptRow->geometry().width() : area->width();
    const int room = std::max(120, rowWidth - mm.left() - mm.right() - others);
    m_promptLabel->setWordWrap(false);
    m_promptLabel->setMaximumWidth(QWIDGETSIZE_MAX);
    const int natural = m_promptLabel->sizeHint().width();
    const bool wrap = natural > room;
    m_promptLabel->setWordWrap(wrap);
    m_promptLabel->setMinimumWidth(1);
    if (wrap) m_promptLabel->setMaximumWidth(room);
    m_promptRow->setStretchFactor(m_promptLabel, wrap ? 1000 : 0);
}

void MainWindow::updatePrompt()
{
    // The same line again needs no new layout (a rich text of many options takes milliseconds; the width's own changes
    // come with the row's resize).
    const QString before = m_promptLabel->text();
    updatePromptText();
    if (m_promptLabel->text() != before) fitPromptLabel();
}

void MainWindow::updatePromptText()
{
    if (m_where.active) {
        if (m_where.asking) {
            m_promptLabel->setText(qtr("Command to find:"));
        } else {
            const QString link = QStringLiteral("<a href=\"%1\" style=\"color:#1F6FEB;\">%2</a>");
            m_promptLabel->setText(qtr("Press Enter when done ( %1 %2 ):", link.arg(QStringLiteral("w0"), QStringLiteral("Next")),
                                       link.arg(QStringLiteral("w1"), QStringLiteral("Menu"))));
        }
        return;
    }
    const dn::Prompt& p = m_runner.prompt();
    if (!m_runner.active() || p.options.empty()) {
        m_promptLabel->setText(QString::fromStdString(m_runner.promptLine()).toHtmlEscaped() + oneShotSuffix() + QStringLiteral(":"));
        return;
    }
    // Each option (name and value) is a link whose target is the option's index.
    const auto link = [](std::size_t i, const std::string& text) {
        return QStringLiteral("<a href=\"%1\" style=\"color:#1F6FEB;\">%2</a>")
            .arg(i)
            .arg(QString::fromStdString(text).toHtmlEscaped());
    };
    QString html = QString::fromStdString(p.text).toHtmlEscaped() + QStringLiteral(" (");
    for (std::size_t i = 0; i < p.options.size(); ++i) {
        const dn::OptionState& o = p.options[i];
        html += QStringLiteral(" ") + link(i, o.name);
        if (!o.value.empty()) html += QStringLiteral("=") + link(i, o.value);
    }
    html += QStringLiteral(" )") + oneShotSuffix() + QStringLiteral(":");  // card osnap_oneshot: " [End]"
    m_promptLabel->setText(html);
}

// ---------------------------------------------------------------- markup (docs/commands/markup.md)

namespace {

// Where marked-up problems go: the source tree's testfiles/标注 while developing, otherwise the user's Documents.
QString markupRoot()
{
#ifdef DNURBS_SOURCE_DIR  // not in a Release build
    const QDir testfiles(QStringLiteral(DNURBS_SOURCE_DIR "/testfiles"));
    if (testfiles.exists()) return testfiles.filePath(QStringLiteral("标注"));  // i18n: not shown
#endif
    return QDir::home().filePath(QStringLiteral("Documents/Sophicfire 标注"));  // i18n: not shown
}

QString buildVersion()
{
#ifndef DNURBS_SOURCE_DIR
    return QString::fromUtf8(dn::provenance::version()) + QLatin1Char(' ') + QString::fromUtf8(dn::provenance::buildId());
#else
    QProcess git;
    git.start(QStringLiteral("git"), {QStringLiteral("-C"), QStringLiteral(DNURBS_SOURCE_DIR), QStringLiteral("describe"),
                                      QStringLiteral("--always"), QStringLiteral("--dirty")});
    if (!git.waitForFinished(2000)) return QStringLiteral("unknown");
    const QString v = QString::fromUtf8(git.readAllStandardOutput()).trimmed();
    return v.isEmpty() ? QStringLiteral("unknown") : v;
#endif
}

QString jsonNumber(double v) { return QString::number(v, 'g', 12); }
QString jsonPoint(const ON_3dPoint& p) { return QStringLiteral("[%1, %2, %3]").arg(jsonNumber(p.x), jsonNumber(p.y), jsonNumber(p.z)); }

}  // namespace

QString MainWindow::markupFolder() const { return markupRoot(); }

void MainWindow::startMarkup()
{
    if (m_markup) return;
    // A still of the viewports as they are (each drawn by itself: OpenGL views do not show up in a plain grab).
    const qreal dpr = devicePixelRatioF();
    QImage picture(m_rows->size() * dpr, QImage::Format_ARGB32_Premultiplied);
    picture.setDevicePixelRatio(dpr);
    picture.fill(palette().window().color());
    m_markupViews.clear();
    {
        QPainter p(&picture);
        // What is shown in the viewport area: the model's viewports, or a page (修正 2026-11-19, user: a small extra
        // picture came out in the capture: the page view, not shown, was drawn too, at a wrong place).
        QWidget* shown = m_viewStack ? m_viewStack->currentWidget() : m_rows;
        if (!shown) shown = m_rows;
        p.drawPixmap(0, 0, shown->grab());
        for (ViewportWidget* vp : m_viewports) {
            if (!vp->isVisible() || vp->width() <= 0 || (vp != shown && !shown->isAncestorOf(vp))) continue;
            const QRect r(vp->mapTo(shown, QPoint(0, 0)), vp->size());
            p.drawImage(r, vp->grabFramebuffer());
            m_markupViews.push_back({vp, r});
        }
    }
    m_markup = new MarkupPanel(picture, m_rows->parentWidget());
    m_markup->setGeometry(m_rows->geometry());
    m_markup->show();
    m_markup->raise();
    m_markup->setFocus();
    connect(m_markup, &MarkupPanel::saveRequested, this, [this] { saveMarkup(); });
    connect(m_markup, &MarkupPanel::cancelRequested, this, &MainWindow::closeMarkup);
    updateRunningButtons();  // the Markup button shows it is open
    say(qtr("Markup: circle the problems on the picture and write notes; Enter or “Save” keeps them, Esc gives up."));
}

void MainWindow::closeMarkup()
{
    if (!m_markup) return;
    m_markup->deleteLater();
    m_markup = nullptr;
    m_markupViews.clear();
    updateRunningButtons();
}

void MainWindow::saveMarkup(const QString& dirIn)
{
    if (!m_markup) return;
    const QDateTime now = QDateTime::currentDateTime();
    const QString dir = dirIn.isEmpty() ? QDir(markupRoot()).filePath(now.toString(QStringLiteral("yyyyMMdd-HHmmss"))) : dirIn;

    dn::MarkupRecord r;
    r.note = m_markup->note().toStdString();
    r.created = now.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")).toStdString();
    r.version = buildVersion().toStdString();
    r.modelPath = m_path.toStdString();
    r.log = m_runner.recentLog();
    if (m_runner.active()) r.running = m_runner.runningName() + " — " + m_runner.promptLine();
    for (const auto& [vp, rect] : m_markupViews) {
        dn::MarkupView v;
        v.name = vp->title().toStdString();
        v.x = rect.x(), v.y = rect.y(), v.width = rect.width(), v.height = rect.height();
        v.project = vp->projector();
        v.distance = [vp](const ON_3dPoint& p) { return vp->distanceFromViewer(p); };
        v.ray = [vp](const ON_2dPoint& s) { return vp->viewRay(QPointF(s.x, s.y)); };
        v.cplane = vp->cplane();
        v.shaded = vp->facesHide();
        const auto st = vp->viewState();
        v.camera.push_back({"state", QStringLiteral("{\"scale\": %1, \"pan\": [%2, %3], \"target\": %4, \"distance\": %5, \"yaw\": %6, "
                                                    "\"pitch\": %7}")
                                         .arg(jsonNumber(st.scale), jsonNumber(st.pan.x()), jsonNumber(st.pan.y()), jsonPoint(st.target),
                                              jsonNumber(st.distance), jsonNumber(st.yaw), jsonNumber(st.pitch))
                                         .toStdString()});
        if (vp->view() == ViewportWidget::View::Perspective) {
            ON_3dPoint eye;
            ON_3dVector fwd, up;
            double focal = 0;
            vp->cameraFrame(eye, fwd, up, focal);
            v.camera.push_back({"eye", jsonPoint(eye).toStdString()});
            v.camera.push_back({"forward", jsonPoint(ON_3dPoint(fwd)).toStdString()});
            v.camera.push_back({"up", jsonPoint(ON_3dPoint(up)).toStdString()});
            v.camera.push_back({"focalPixels", jsonNumber(focal).toStdString()});
        }
        r.views.push_back(std::move(v));
    }
    // Each mark belongs to the viewport it is drawn on: a pen's start, an arrow's tip, a text's place.
    for (const MarkupPanel::Mark& m : m_markup->marks()) {
        dn::MarkupStroke s;
        s.kind = m.tool == MarkupPanel::Tool::Arrow  ? dn::MarkupStroke::Kind::Arrow
                 : m.tool == MarkupPanel::Tool::Text ? dn::MarkupStroke::Kind::Text
                                                     : dn::MarkupStroke::Kind::Pen;
        s.shape = m.tool == MarkupPanel::Tool::Ellipse ? "ellipse" : m.tool == MarkupPanel::Tool::Rect ? "rect" : "";
        s.number = m.number;
        s.color = m.color.name().toStdString();
        s.text = m.text.toStdString();
        const QPointF key = m.tool == MarkupPanel::Tool::Arrow ? m.points.last() : m.points.first();
        QPoint origin;
        for (int i = 0; i < m_markupViews.size(); ++i)
            if (m_markupViews[i].second.contains(key.toPoint())) s.view = i;
        if (s.view < 0) {  // started outside every view: the one most of it is on
            int most = 0;
            for (int i = 0; i < m_markupViews.size(); ++i) {
                int n = 0;
                for (const QPointF& q : m.points) n += m_markupViews[i].second.contains(q.toPoint());
                if (n > most) most = n, s.view = i;
            }
        }
        if (s.view >= 0) origin = m_markupViews[s.view].second.topLeft();
        QVector<QPointF> pts = m.points;
        if (m.tool == MarkupPanel::Tool::Text && !m.textBox.isEmpty()) pts << m.textBox.topLeft() << m.textBox.bottomRight();
        for (const QPointF& q : pts) s.points.push_back(ON_2dPoint(q.x() - origin.x(), q.y() - origin.y()));
        r.strokes.push_back(std::move(s));
    }
    // 2026-12-15 (the user: Markup still slow): the notes and pictures first, then the model written off the main thread
    // from a copy of the document (its geometry shared, never changed once added), so the window is free at once; a
    // large model took seconds. Written to a temporary name and renamed when whole.
    const std::string problem = dn::writeMarkup(m_doc, r, dir.toStdString(), false);
    if (!problem.empty()) {
        say(qtr("Markup: not saved: %1", QString::fromStdString(problem)));
        return;
    }
    m_markup->picture().save(QDir(dir).filePath(QStringLiteral("原图.png")));  // i18n: not shown
    m_markup->annotated().save(QDir(dir).filePath(QStringLiteral("标注.png")));  // i18n: not shown
    const QString model = QDir(dir).filePath(QStringLiteral("模型.3dm"));  // i18n: not shown
    const bool ask = dirIn.isEmpty();
    auto copy = std::make_shared<const dn::Document>(m_doc);
    QPointer<MainWindow> self(this);
    std::thread([copy, model, ask, self] {
        const QString part = model + QStringLiteral(".part");
        std::string error;
        bool ok = dn::write3dm(*copy, part.toStdString(), &error);
        ok = ok && (QFile::remove(model), QFile::rename(part, model));
        if (!ok) QFile::remove(part);
        QMetaObject::invokeMethod(qApp, [self, model, ok, ask, error] {
            if (!self) return;
            if (!ok) {
                self->say(qtr("Markup: the model could not be saved with it: %1", QString::fromStdString(error)));
                return;
            }
            // A very large model: kept only if wanted.
            const qint64 mb = QFileInfo(model).size() / (1024 * 1024);
            if (mb > 200 && ask &&
                QMessageBox::question(self, QStringLiteral("Markup"), qtr("The model file is %1 MB; keep it with the markup?", mb)) != QMessageBox::Yes) {
                QFile::remove(model);
                self->say(qtr("Markup: the model file was not kept (%1 MB).", mb));
                return;
            }
            self->say(qtr("Markup: the model saved with it (%1 MB).", mb));
        });
    }).detach();
    say(qtr("Markup: saved to %1", QDir::toNativeSeparators(dir)));
    closeMarkup();
}

bool MainWindow::markupInput(const QString& text)
{
    // "pen:Top:x,y,z:x,y,z:...", "circle:Top:x,y,z:radius-pixels", "ellipse:Top:corner:corner", "rect:Top:corner:corner", "arrow:Top:x,y,z(tail):x,y,z(tip)", "text:Top:x,y,z:words",
    // "note:words", "save[:dir]", "undo", "clear", "cancel", "tool:pen|arrow|text". Points are world points in that view.
    if (text.compare(QStringLiteral("start"), Qt::CaseInsensitive) == 0) {
        startMarkup();
        return true;
    }
    if (!m_markup) return false;
    const QStringList f = text.split(u':');
    const QString kind = f.value(0).toLower();
    if (kind == u"note") {
        m_markup->setNote(text.section(u':', 1));
        return true;
    }
    if (kind == u"save") {
        saveMarkup(text.section(u':', 1));
        return true;
    }
    if (kind == u"undo") return m_markup->undoMark(), true;
    if (kind == u"clear") return m_markup->clearMarks(), true;
    if (kind == u"cancel") return closeMarkup(), true;
    QRect rect;
    ViewportWidget* vp = nullptr;
    for (const auto& [v, r] : m_markupViews)
        if (v->title().compare(f.value(1), Qt::CaseInsensitive) == 0) vp = v, rect = r;
    if (!vp) return false;
    auto px = [&](const QString& xy) {  // pixels in the view
        const QStringList c = xy.split(u',');
        return QPointF(c.value(0).toDouble(), c.value(1).toDouble()) + rect.topLeft();
    };
    auto at = [&](const QString& xyz) {
        const QStringList c = xyz.split(u',');
        return vp->worldToScreen(ON_3dPoint(c.value(0).toDouble(), c.value(1).toDouble(), c.value(2).toDouble())) + rect.topLeft();
    };
    MarkupPanel::Mark m;
    m.color = QColor(0xE0, 0x35, 0x2B);
    if (kind == u"penpx" || kind == u"arrowpx") {  // the same with pixel positions in the view: "penpx:Top:x,y:x,y:..."
        m.tool = kind == u"penpx" ? MarkupPanel::Tool::Pen : MarkupPanel::Tool::Arrow;
        for (int i = 2; i < f.size(); ++i) m.points.push_back(px(f[i]));
    } else if (kind == u"textpx") {
        m.tool = MarkupPanel::Tool::Text;
        m.points.push_back(px(f.value(2)));
        m.text = text.section(u':', 3);
    } else if (kind == u"ellipse" || kind == u"rect") {
        m.tool = kind == u"ellipse" ? MarkupPanel::Tool::Ellipse : MarkupPanel::Tool::Rect;
        m.points = MarkupPanel::outline(m.tool, at(f.value(2)), at(f.value(3)));
    } else if (kind == u"pen" || kind == u"arrow") {
        m.tool = kind == u"pen" ? MarkupPanel::Tool::Pen : MarkupPanel::Tool::Arrow;
        for (int i = 2; i < f.size(); ++i) m.points.push_back(at(f[i]));
    } else if (kind == u"circle") {
        const QPointF c = at(f.value(2));
        const double radius = f.value(3).toDouble();
        for (int i = 0; i <= 48; ++i)
            m.points.push_back(c + QPointF(radius * std::cos(i * 2 * M_PI / 48), radius * std::sin(i * 2 * M_PI / 48)));
    } else if (kind == u"text") {
        m.tool = MarkupPanel::Tool::Text;
        m.points.push_back(at(f.value(2)));
        m.text = text.section(u':', 3);
    } else {
        return false;
    }
    m_markup->addMark(m);
    return true;
}

bool MainWindow::restoreViews(const QString& jsonPath)
{
    QFile file(jsonPath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QJsonArray views = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("views")).toArray();
    // One view saved: it was maximized.
    if (views.size() == 1 && !m_maximized)
        for (ViewportWidget* vp : m_viewports)
            if (vp->title() == views[0].toObject().value(QStringLiteral("name")).toString()) toggleMaximize(vp);
    // The viewport area as big as it was (a Perspective view's picture depends on its size): the window grows or shrinks
    // by the difference.
    QRect area;
    for (const QJsonValue& v : views) {
        const QJsonArray r = v.toObject().value(QStringLiteral("rect")).toArray();
        area = area.united(QRect(r.at(0).toInt(), r.at(1).toInt(), r.at(2).toInt(), r.at(3).toInt()));
    }
    if (!area.isEmpty()) {
        resize(width() + area.width() - m_rows->width(), height() + area.height() - m_rows->height());
        QCoreApplication::processEvents();
    }
    for (const QJsonValue& v : views) {
        const QJsonObject o = v.toObject();
        const QJsonObject st = o.value(QStringLiteral("camera")).toObject().value(QStringLiteral("state")).toObject();
        for (ViewportWidget* vp : m_viewports) {
            if (vp->title() != o.value(QStringLiteral("name")).toString()) continue;
            ViewportWidget::ViewState s;
            s.scale = st.value(QStringLiteral("scale")).toDouble(s.scale);
            const QJsonArray pan = st.value(QStringLiteral("pan")).toArray(), target = st.value(QStringLiteral("target")).toArray();
            s.pan = QPointF(pan.at(0).toDouble(), pan.at(1).toDouble());
            s.target = ON_3dPoint(target.at(0).toDouble(), target.at(1).toDouble(), target.at(2).toDouble());
            s.distance = st.value(QStringLiteral("distance")).toDouble(s.distance);
            s.yaw = st.value(QStringLiteral("yaw")).toDouble(s.yaw);
            s.pitch = st.value(QStringLiteral("pitch")).toDouble(s.pitch);
            s.mode = o.value(QStringLiteral("shaded")).toBool() ? ViewportWidget::DisplayMode::Shaded : ViewportWidget::DisplayMode::Wireframe;
            vp->setViewState(s);
        }
    }
    return true;
}

// ---------------------------------------------------------------- WhereIs (docs/commands/where_is.md)

QString MainWindow::briefPlace(const QString& name)
{
    if (m_runner.active() || (m_where.active && !m_where.asking)) return {};  // options, not commands
    if (auto it = m_briefs.constFind(name); it != m_briefs.constEnd()) return *it;
    QString b;
    if (const Command* c = m_reg.commandByName(name)) {
        const QVector<WherePlace> ps = wherePlaces(m_reg, c->id);
        if (!ps.isEmpty()) b = ps.front().brief;
    }
    m_briefs.insert(name, b);
    return b;
}

void MainWindow::startWhereIs(const QString& name)
{
    if (m_runner.active() || m_markup) {
        say(qtr("WhereIs: finish the command first."));
        return;
    }
    endWhereIs();
    m_where.active = true;
    m_where.asking = true;
    say(QStringLiteral("Command: WhereIs"));  // i18n: not shown
    if (name.isEmpty()) {
        updatePrompt();
        m_prompt->setFocus();
        return;
    }
    whereInput(name);
}

void MainWindow::whereInput(const QString& typed)
{
    const QString text = typed.trimmed();
    if (text.isEmpty()) {  // Enter: done
        endWhereIs();
        return;
    }
    if (!m_where.asking) {
        if (QStringLiteral("next").startsWith(text, Qt::CaseInsensitive)) {
            QVector<int> buttons;
            for (int i = 0; i < m_where.places.size(); ++i)
                if (m_where.places[i].kind == WherePlace::Kind::Button) buttons.push_back(i);
            if (buttons.isEmpty()) {
                say(qtr("No button for %1: Menu shows its menu item.", m_where.name));
                return;
            }
            const int at = buttons.indexOf(m_where.shown);
            showWherePlace(buttons[(at + 1) % buttons.size()]);
            return;
        }
        if (QStringLiteral("menu").startsWith(text, Qt::CaseInsensitive)) {
            showWhereMenu();
            return;
        }
    }
    // A command's name (or the best match for it), done or not.
    const Command* c = m_reg.commandByName(text);
    if (!c) {
        std::vector<std::string> names;
        for (const QString& n : m_reg.commandNames()) names.push_back(n.toStdString());
        const auto found = dn::matchNames(text.toStdString(), names, {}, 1);
        if (!found.empty()) c = m_reg.commandByName(QString::fromStdString(found.front()));
    }
    if (!c) {
        say(qtr("No command called “%1”.", text));
        m_where.asking = true;
        updatePrompt();
        return;
    }
    closeWhereFlyouts();
    if (m_whereRing) m_whereRing->stop();
    m_where.name = c->name;
    m_where.places = wherePlaces(m_reg, c->id);
    m_where.shown = -1;
    const QString notDone = c->status == CommandStatus::Done || c->status == CommandStatus::Partial ? QString() : qtr(" (not done yet)");
    if (m_where.places.isEmpty()) {
        // Batch 32E: a command DNURBS does not make has its buttons and menu items left out of the interface.
        if (c->status == CommandStatus::Skip) say(qtr("%1 is not planned in Sophicfire: it has no button or menu item.").arg(c->name));
        else say(qtr("%1 is only typed: it has no button or menu item.%2").arg(c->name, notDone));
        endWhereIs();
        return;
    }
    say(m_where.places.size() == 1 ? qtr("%1 is in 1 place:%2").arg(c->name, notDone)
                                    : qtr("%1 is in %2 places:%3").arg(c->name).arg(m_where.places.size()).arg(notDone));
    for (int i = 0; i < m_where.places.size(); ++i) say(QStringLiteral("  %1  %2").arg(i + 1).arg(m_where.places[i].text));
    m_where.asking = false;
    updatePrompt();
    for (int i = 0; i < m_where.places.size(); ++i)
        if (m_where.places[i].kind == WherePlace::Kind::Button) {
            showWherePlace(i);
            return;
        }
    showWhereMenu();  // only menu items
}

void MainWindow::closeWhereFlyouts()
{
    for (const auto& f : m_whereFrames)
        if (f) f->deleteLater();
    m_whereFrames.clear();
}

void MainWindow::endWhereIs()
{
    const bool was = m_where.active;
    closeWhereFlyouts();
    if (m_whereRing) m_whereRing->stop();
    m_where = WhereState{};
    if (was) updatePrompt();
}

void MainWindow::showWherePlace(int index)
{
    if (index < 0 || index >= m_where.places.size()) return;
    const WherePlace place = m_where.places[index];
    m_where.shown = index;
    closeWhereFlyouts();
    if (m_whereRing) m_whereRing->stop();
    if (place.root == WherePlace::Root::Tab && m_toolTabs) m_toolTabs->setCurrentIndex(place.rootIndex);
    if (place.root == WherePlace::Root::Side && place.rootIndex < m_sideTabs.size()) m_sideTabs[place.rootIndex]->click();
    say(qtr("Showing %1: %2").arg(index + 1).arg(place.text));
    // Once the tab shows (its buttons laid out): each flyout on the way opened beside its button, the last button ringed.
    QTimer::singleShot(0, this, [this, place] {
        const auto& roots = m_rootButtons.value(place.steps.front().first);
        if (place.steps.front().second >= roots.size()) return;
        QWidget* button = roots[place.steps.front().second];
        for (QWidget* w = button->parentWidget(); w; w = w->parentWidget())
            if (auto* scroll = qobject_cast<QScrollArea*>(w)) {
                scroll->ensureWidgetVisible(button);
                break;
            }
        for (int s = 1; s < place.steps.size(); ++s) {
            const Toolbar* tb = m_reg.toolbar(place.steps[s].first);
            if (!tb) return;
            auto* frame = new QFrame(this);
            frame->setFrameShape(QFrame::StyledPanel);
            frame->setAutoFillBackground(true);
            const QVector<CommandButton*> buttons = fillFlyout(frame, *tb);
            for (CommandButton* b : buttons)
                connect(b, &CommandButton::actionRequested, this, [this] { QTimer::singleShot(0, this, [this] { endWhereIs(); }); });
            frame->adjustSize();
            // Beside the button that opens it (to its right, or below one on the tab row), kept in the window.
            const QRect at(button->mapTo(this, QPoint(0, 0)), button->size());
            const bool onTabRow = s == 1 && place.root == WherePlace::Root::Tab;
            QPoint pos = onTabRow ? at.bottomLeft() + QPoint(0, 4) : at.topRight() + QPoint(6, 0);
            if (pos.x() + frame->width() > width() - 4) pos.setX(std::max(4, at.left() - frame->width() - 6));
            pos.setY(std::clamp(pos.y(), 4, std::max(4, height() - frame->height() - 4)));
            frame->move(pos);
            frame->show();
            frame->raise();
            m_whereFrames.push_back(frame);
            if (place.steps[s].second >= buttons.size()) return;
            button = buttons[place.steps[s].second];
        }
        if (!m_whereRing) m_whereRing = new WhereRing(this);
        m_whereRing->ring(QRect(button->mapTo(this, QPoint(0, 0)), button->size()), place.right);
    });
}

void MainWindow::showWhereMenu()
{
    for (const WherePlace& p : m_where.places) {
        if (p.kind != WherePlace::Kind::Menu) continue;
        QMenu* menu = m_menus.value(p.menus.back());
        if (!menu) break;
        QAction* item = nullptr;
        for (QAction* a : menu->actions())
            if (a->text() == p.item) item = a;
        say(qtr("%1 (shown here; Esc closes it)", p.text));
        if (testAttribute(Qt::WA_DontShowOnScreen)) return;  // screenshot runs: no menu on the real screen
        closeWhereFlyouts();
        menu->popup(mapToGlobal(QPoint(120, 140)), item);
        if (item) menu->setActiveAction(item);
        return;
    }
    say(qtr("%1 has no menu item.", m_where.name));
}

void MainWindow::updateUnitsStatus()
{
    if (!m_unitsButton) return;
    // The short form (room on the status bar); the whole name in the tip and the menu.
    m_unitsButton->setText(QString::fromStdString(dn::unitsShort(m_doc.units())));
    m_unitsButton->setToolTip(qtr("Model units: %1. Click to change (mm, cm, m, in, ft)").arg(QString::fromStdString(dn::unitsName(m_doc.units()))));
}

void MainWindow::chooseUnits()
{
    if (m_runner.active()) {
        say(qtr("Finish or cancel the running command first."));
        return;
    }
    QMenu menu(this);
    for (ON::LengthUnitSystem u : dn::offeredUnits()) {
        QAction* a = menu.addAction(QString::fromStdString(dn::unitsName(u)));
        a->setCheckable(true);
        a->setChecked(u == m_doc.units());
        a->setData(int(static_cast<unsigned char>(u)));
    }
    QAction* picked = menu.exec(m_unitsButton->mapToGlobal(QPoint(0, 0)) - QPoint(0, menu.sizeHint().height()));
    if (!picked) return;
    const auto to = ON::LengthUnitSystemFromUnsigned(unsigned(picked->data().toInt()));
    const auto from = m_doc.units();
    if (to == from) return;
    const QString a = QString::fromStdString(dn::unitsName(from)), b = QString::fromStdString(dn::unitsName(to));
    QMessageBox box(this);
    box.setWindowTitle(qtr("Units"));
    box.setText(qtr("Change the units from %1 to %2.").arg(a, b));
    box.setInformativeText(qtr("Scale model: the objects keep their real size, their numbers are converted (×%1).\nDon't scale: the numbers stay, the objects are read in the new units.")
                               .arg(ON::UnitScale(from, to), 0, 'g', 6));
    QPushButton* scale = box.addButton(qtr("Scale model"), QMessageBox::AcceptRole);
    QPushButton* keep = box.addButton(qtr("Don't scale"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(scale);
    box.exec();
    if (box.clickedButton() != scale && box.clickedButton() != keep) return;
    const int n = dn::changeModelUnits(m_doc, to, box.clickedButton() == scale);
    updateUnitsStatus();
    if (box.clickedButton() == scale) {
        for (auto* vp : m_viewports) vp->zoomTo(dn::zoomBox(m_doc, false));
        say(n == 1 ? qtr("Units: %1 (1 object scaled).", b) : qtr("Units: %1 (%2 objects scaled).", b, n));
    } else {
        say(qtr("Units: %1 (nothing scaled).", b));
    }
}

void MainWindow::flushLoadRefresh()
{
    if (!m_loadRefreshDue) return;
    m_loadRefreshDue = false;
    if (m_layersPanel) m_layersPanel->refresh();
    refreshBlocks();
    refreshNamedPanels();
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 21, nodes card (docs/commands/nodes.md): the NodeEditor window.
#include "FloatAboveMain.h"
#include "NodeEditor.h"
#include "NodeImageExport.h"  // card NODEIMG
#include "NodeAttributeTable.h"  // card 43A
#include "NodePhysicsUi.h"  // batch 23 card B
#include "core/PausedDomains.h"
#include "core/nodes/Lengths.h"     // card 46A
#include "core/nodes/ScriptNode.h"  // batch 22
#include "core/nodes/Subnet.h"      // batch 23
#include "core/nodes/LoopPair.h"    // card 77J
#include "core/NodeUiPicked.h"     // card 66N-2
#include "core/NamedItems.h"        // card 50C
#include "core/arch/ComponentType.h"  // card 50C

#include <algorithm>
#include <map>
#include <unordered_set>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QShowEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QActionGroup>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTranslator>
#include <QStatusBar>
#include <QHBoxLayout>
#include <QFocusEvent>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QRegularExpression>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <algorithm>
#include <tuple>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeExtras.h"
#include "NodeLibrary.h"
#include "core/Interrupt.h"
#include "core/nodes/Bake.h"
#include "core/nodes/GraphBuild.h"  // card 37A: templates
#include "core/nodes/ModelContent.h"  // card 38B: layer names
#include "core/nodes/ModelRefs.h"   // card 37A
#include "core/Provenance.h"  // card PROV

using namespace dn::nodes;

namespace {

// The words of the basic nodes, their ports, categories and value types, written out here so the translation tools find
// them (the core keeps them in English; command and option names stay English everywhere).
const QHash<QString, QString>& nodeWords()
{
    static const QHash<QString, QString> w = {
        {QStringLiteral("Number"), qtr("Number")},           {QStringLiteral("Slider"), qtr("Slider")},
        {QStringLiteral("Integer"), qtr("Integer")},         {QStringLiteral("Boolean"), qtr("Boolean")},
        {QStringLiteral("Text"), qtr("Text")},               {QStringLiteral("Point"), qtr("Point")},
        {QStringLiteral("Vector"), qtr("Vector")},           {QStringLiteral("Plane"), qtr("Plane")},
        {QStringLiteral("List"), qtr("List")},               {QStringLiteral("List Item"), qtr("List Item")},
        {QStringLiteral("List Length"), qtr("List Length")}, {QStringLiteral("Range"), qtr("Range")},
        {QStringLiteral("Series"), qtr("Series")},           {QStringLiteral("Expression"), qtr("Expression")},
        {QStringLiteral("Pick from Model"), qtr("Pick from Model")},
        {QStringLiteral("Value"), qtr("Value")},             {QStringLiteral("Min"), qtr("Min")},
        {QStringLiteral("Max"), qtr("Max")},                 {QStringLiteral("Origin"), qtr("Origin")},
        {QStringLiteral("X Axis"), qtr("X Axis")},           {QStringLiteral("Y Axis"), qtr("Y Axis")},
        {QStringLiteral("Index"), qtr("Index")},             {QStringLiteral("Item"), qtr("Item")},
        {QStringLiteral("Length"), qtr("Length")},           {QStringLiteral("Start"), qtr("Start")},
        {QStringLiteral("End"), qtr("End")},                 {QStringLiteral("Count"), qtr("Count")},
        {QStringLiteral("Step"), qtr("Step")},               {QStringLiteral("Result"), qtr("Result")},
        {QStringLiteral("Geometry"), qtr("Geometry")},       {QStringLiteral("Message"), qtr("Message")},
        {QStringLiteral("Options"), qtr("Options")},         {QStringLiteral("Steps"), qtr("Steps")},
        {QStringLiteral("Center"), qtrAs("node input", "Center")},           {QStringLiteral("Radius"), qtr("Radius")},
        {QStringLiteral("Corner"), qtr("Corner")},           {QStringLiteral("Other Corner"), qtr("Other Corner")},
        {QStringLiteral("Height"), qtr("Height")},           {QStringLiteral("Curve"), qtr("Curve")},
        {QStringLiteral("Curves"), qtr("Curves")},           {QStringLiteral("Distance"), qtr("Distance")},
        {QStringLiteral("Solid"), qtr("Solid")},             {QStringLiteral("Both Sides"), qtr("Both Sides")},
        {QStringLiteral("Motion"), qtr("Motion")},           {QStringLiteral("Angle"), qtr("Angle")},
        {QStringLiteral("Factor"), qtr("Factor")},           {QStringLiteral("Side Point"), qtr("Side Point")},
        {QStringLiteral("Params"), qtr("Params")},           {QStringLiteral("Math"), qtr("Math")},
        {QStringLiteral("Model"), qtr("Model")},             {QStringLiteral("Command"), qtr("Command")},
        {QStringLiteral("Any"), qtr("Any")},
        // Batch 22 card A: words whose usual translation means something else on a node.
        {QStringLiteral("Circle"), qtrAs("node input", "Circle")},
        {QStringLiteral("Area"), qtrAs("node input", "Area")},
        {QStringLiteral("Box"), qtrAs("node input", "Box")},
        {QStringLiteral("Upper"), qtrAs("node input", "Upper")},
        {QStringLiteral("Lower"), qtrAs("node input", "Lower")},
        {QStringLiteral("Dot"), qtrAs("node input", "Dot")},
        {QStringLiteral("Scale"), qtrAs("node input", "Scale")},
        {QStringLiteral("Pattern"), qtrAs("node input", "Pattern")},
        {QStringLiteral("Fill"), qtrAs("node input", "Fill")},
        {QStringLiteral("Reroute"), qtr("Reroute")},         {QStringLiteral("In"), qtrAs("node input", "In")},
        {QStringLiteral("Out"), qtrAs("node output", "Out")},
        // Batch 23: subnets.
        {QStringLiteral("Subnet"), qtr("Subnet")},           {QStringLiteral("Subnet Input"), qtr("Subnet Input")},
        {QStringLiteral("Subnet Output"), qtr("Subnet Output")},
        // Batch 24 card K: words whose usual translation means something else on a node (Grid is not Mesh, Field is not
        // only a distance field ...).
        {QStringLiteral("Grid"), qtrAs("node input", "Grid")},
        {QStringLiteral("Field"), qtrAs("node input", "Field")},
        {QStringLiteral("Region"), qtrAs("node input", "Region")},
        {QStringLiteral("Target"), qtrAs("node input", "Target")},
        {QStringLiteral("Elevation"), qtrAs("node input", "Elevation")},
        // Card 58F: Keys on a node are a list's or a dictionary's keys (Sort List, user text), not keyboard keys (按键); Share
        // is a part of a whole (Note Statistics), not File > Share (共享).
        {QStringLiteral("Keys"), qtrAs("node input", "Keys")},
        {QStringLiteral("Share"), qtrAs("node input", "Share")},
    };
    return w;
}

QString word(const std::string& english) { return NodeEditorWindow::nodeWord(english); }

// Batch 23: every editor window (node kinds replaced: each stops computing first).
std::set<NodeEditorWindow*>& editorList()
{
    static std::set<NodeEditorWindow*> s;
    return s;
}

// Chinese names are searchable whatever the interface's language (section 4 item 12): the registry's names of menus and
// buttons (registry/i18n/zh_CN.json, from data/i18n/names_zh_CN.json) and our own words (the zh_CN translations).
QString chinese(const QString& english, bool ownFirst = false)
{
    static const QHash<QString, QString> names = [] {
        QHash<QString, QString> h;
        QFile f(QStringLiteral(":/registry/i18n/zh_CN.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            for (auto it = o.begin(); it != o.end(); ++it) h.insert(it.key(), it.value().toString());
        }
        return h;
    }();
    static QTranslator* zh = [] {
        auto* t = new QTranslator(QCoreApplication::instance());
        if (!t->load(QStringLiteral(":/i18n/dnurbs_zh_CN.qm"))) {
            delete t;
            return static_cast<QTranslator*>(nullptr);
        }
        return t;
    }();
    // Our own words first for the basic nodes ("Boolean" is a switch here, not the solid Boolean of the registry).
    if (ownFirst && zh)
        if (QString t = zh->translate("DNURBS", english.toUtf8().constData()); !t.isEmpty()) return t;
    if (const auto it = names.constFind(english); it != names.cend()) return *it;
    return zh ? zh->translate("DNURBS", english.toUtf8().constData()) : QString();
}

}  // namespace

QString NodeEditorWindow::nodeWord(const std::string& english)
{
    const QString e = QString::fromStdString(english);
    const auto it = nodeWords().constFind(e);
    return it != nodeWords().cend() ? *it : qtr(e);
}

QString NodeEditorWindow::portWord(const dn::nodes::NodeKind& kind, const std::string& port)
{
    // "Bars" are a window's bars in the tracery nodes and the bars of a score in the music nodes.
    if (port == "Bars" && kind.key.rfind("music.", 0) == 0) {
        const QString t = qtr("Music Bars");
        return t == QLatin1String("Music Bars") ? QString::fromStdString(port) : t;
    }
    return nodeWord(port);
}

NodeEditorWindow::NodeEditorWindow(Hooks hooks, QWidget* parent) : QMainWindow(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setWindowTitle(qtr("Node Editor"));
    setObjectName(QStringLiteral("nodeEditor"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(1180, 720);
    m_ctx.model = &m_hooks.model();
    m_ctx.progress = [this](const std::string&, double) {
        // Long work inside a command run on this thread: the window stays alive and Stop can be pressed.
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return !m_stopRequested && !m_cancel && !dn::interrupted();
    };
    m_ctx.cancel = &m_cancel;  // card N-A: long geometry work gives up at Stop
    loadRunLimits();
    m_workDoc = std::make_unique<dn::Document>();
    editorList().insert(this);

    auto* bar = addToolBar(qtr("Node Editor"));
    bar->setMovable(false);
    bar->setObjectName(QStringLiteral("nodeToolbar"));
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("nodeSearch"));
    m_search->setPlaceholderText(qtr("Add a node: type its name (English or Chinese)"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(300);
    m_search->installEventFilter(this);
    bar->addWidget(m_search);
    bar->addSeparator();
    m_undoAct = bar->addAction(qtr("Undo"), this, [this] { undo(); });
    m_undoAct->setShortcut(QKeySequence::Undo);
    m_undoAct->setShortcutContext(Qt::WindowShortcut);
    m_redoAct = bar->addAction(qtr("Redo"), this, [this] { redo(); });
    m_redoAct->setShortcut(QKeySequence::Redo);
    m_redoAct->setShortcutContext(Qt::WindowShortcut);
    bar->addSeparator();
    // Card 37A: the model's selected objects into the graph in one click (R on the canvas: at the mouse).
    QAction* ref = bar->addAction(qtr("Reference Selected"), this, [this] { referenceSelected(); });
    ref->setObjectName(QStringLiteral("nodeReferenceSelected"));
    ref->setToolTip(qtr("The objects selected in the model (curves, surfaces, polysurfaces, meshes, SubD, points) become a node that "
                        "follows them as they change (R on the canvas puts it at the mouse)"));
    // Card 37A: the templates MCP's nodes op=template loads, here too (the same build).
    auto* templates = new QToolButton(this);
    templates->setObjectName(QStringLiteral("nodeTemplates"));
    templates->setText(qtr("Templates"));
    templates->setPopupMode(QToolButton::InstantPopup);
    templates->setToolTip(qtr("Load a ready-made graph with its parameters as sliders"));
    auto* tmenu = new QMenu(templates);
    for (const auto& t : graphTemplates()) {
        QAction* a = tmenu->addAction(QString::fromStdString(t.name), this, [this, name = QString::fromStdString(t.name)] {
            QString error;
            if (!loadTemplate(name, &error)) say(qtr("Could not load template %1: %2", name, error));
        });
        a->setToolTip(QString::fromStdString(t.what));
    }
    tmenu->setToolTipsVisible(true);
    templates->setMenu(tmenu);
    bar->addWidget(templates);
    bar->addAction(qtr("Bake"), this, [this] { bake(); })->setToolTip(qtr("Put the selected nodes' results (all previewed ones when none is selected) into the model"));
    m_previewAct = bar->addAction(qtr("Preview"));
    m_previewAct->setCheckable(true);
    m_previewAct->setChecked(true);
    m_previewAct->setToolTip(qtr("Show the results in the viewports"));
    connect(m_previewAct, &QAction::toggled, this, [this] {
        if (m_hooks.previewChanged) m_hooks.previewChanged();
    });
    // Card 43A: the attribute table of the selected node's geometry.
    bar->addAction(qtr("Attribute Table"), this, [this] { showAttributeTable(); })
        ->setToolTip(qtr("Each point, face, corner or edge of the selected node's geometry with its attributes and groups"));
    // Card 40L: only the selected nodes' results in the viewports (remembered; each node's own preview kept).
    m_previewSelectedAct = bar->addAction(qtr("Selected Only"));
    m_previewSelectedAct->setObjectName(QStringLiteral("nodePreviewSelectedOnly"));
    m_previewSelectedAct->setCheckable(true);
    m_previewSelectedAct->setChecked(QSettings().value(QStringLiteral("nodeEditor/previewSelectedOnly"), false).toBool());
    m_previewSelectedAct->setToolTip(qtr("Show only the selected nodes' results in the viewports (each node's own preview stays as it is)"));
    connect(m_previewSelectedAct, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("nodeEditor/previewSelectedOnly"), on);
        if (m_hooks.previewChanged) m_hooks.previewChanged();
    });
    m_stopAct = bar->addAction(qtr("Stop"), this, [this] { stopComputing(); });
    m_stopAct->setToolTip(qtr("Stop computing; what is not done stays to do"));
    bar->addAction(qtr("Recompute"), this, [this] {
        edit(qtr("Recompute"), [this] { m_graph.markAllDirty(); });
    })->setToolTip(qtr("Compute every node again"));
    bar->addAction(qtr("Limits..."), this, [this] { showRunLimits(); })
        ->setToolTip(qtr("How much one node and one recompute may make before they stop (results, objects, memory, time)"));
    // Card 40I: the Timing switch (a band on each node coloured by its share of the time, its time at the top right) and,
    // beside it, the slowest nodes to jump to.
    {
        QSettings s;
        m_timing = s.value(QStringLiteral("nodeEditor/timing"), false).toBool();
        m_timingThreshold = std::max(0.0, s.value(QStringLiteral("nodeEditor/timingThreshold"), 1.0).toDouble());
    }
    m_timingButton = new QToolButton(this);
    m_timingButton->setObjectName(QStringLiteral("nodeTiming"));
    m_timingButton->setPopupMode(QToolButton::MenuButtonPopup);
    QAction* timingAct = new QAction(qtr("Timing"), m_timingButton);
    timingAct->setCheckable(true);
    timingAct->setChecked(m_timing);
    timingAct->setToolTip(qtr("Show how long each node took: a band coloured by its share of the graph's time and its time at "
                              "the top right (a subnet: everything inside it). Faded: from an earlier pass. The arrow lists the "
                              "slowest nodes"));
    connect(timingAct, &QAction::toggled, this, [this](bool on) { setTimingShown(on); });
    m_timingButton->setDefaultAction(timingAct);
    m_timingMenu = new QMenu(m_timingButton);
    m_timingMenu->setObjectName(QStringLiteral("nodeTimingMenu"));
    connect(m_timingMenu, &QMenu::aboutToShow, this, &NodeEditorWindow::fillTimingMenu);
    m_timingButton->setMenu(m_timingMenu);
    bar->addWidget(m_timingButton);
    // Card 40J: the Problems button: how many nodes failed (red) and warn (orange); its list goes to each (F8, Shift+F8).
    m_problemsButton = new QToolButton(this);
    m_problemsButton->setObjectName(QStringLiteral("nodeProblems"));
    // Split and text only, like Timing, so macOS draws the same small arrow at the same place (an icon on the button made it
    // draw a bigger arrow, further off): the button goes to the next problem (as F8), the arrow lists them all. The badges
    // are a label of their own in front of it.
    m_problemsBadge = new QLabel(this);
    m_problemsBadge->setObjectName(QStringLiteral("nodeProblemsBadge"));
    m_problemsBadge->setContentsMargins(10, 0, 0, 0);
    bar->addWidget(m_problemsBadge);
    m_problemsButton->setPopupMode(QToolButton::MenuButtonPopup);
    QAction* problemsAct = new QAction(qtr("Problems"), m_problemsButton);
    problemsAct->setObjectName(QStringLiteral("nodeProblemsNext"));
    connect(problemsAct, &QAction::triggered, this, [this] { stepProblem(false); });
    m_problemsButton->setDefaultAction(problemsAct);
    m_problemsMenu = new QMenu(m_problemsButton);
    m_problemsMenu->setObjectName(QStringLiteral("nodeProblemsMenu"));
    connect(m_problemsMenu, &QMenu::aboutToShow, this, &NodeEditorWindow::fillProblemsMenu);
    m_problemsButton->setMenu(m_problemsMenu);
    bar->addWidget(m_problemsButton);
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1000);
    m_progress->setFixedWidth(120);
    m_progress->setTextVisible(false);
    bar->addWidget(m_progress);
    bar->addSeparator();
    bar->addAction(qtr("Open..."), this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, qtr("Open Node Graph"), QDir::homePath(), qtr("Node graphs (*.dnnodes)"));
        QString error;
        if (!path.isEmpty() && !loadFrom(path, &error)) say(qtr("Could not open %1: %2", path, error));
    });
    // Card 71F: the graph saved as a tool (a command of its own, with its inputs as prompts and options).
    if (m_hooks.saveAsTool) {
        QAction* tool = bar->addAction(qtr("Save as Tool..."), this, [this] { m_hooks.saveAsTool(); });
        tool->setObjectName(QStringLiteral("nodeSaveAsTool"));
        tool->setToolTip(qtr("Make this graph a command: its Pick from Model nodes ask for objects, its numbers, switches and choices are options"));
    }
    if (m_hooks.openUi) {  // card 72A: the graph's own window
        QAction* w = bar->addAction(qtr("Window..."), this, [this] { m_hooks.openUi(); });
        w->setObjectName(QStringLiteral("nodeOpenUi"));
        w->setToolTip(qtr("The graph's own window: its inputs as controls and its results, to use it without the node editor"));
        // Card 66N-2: a parameter panel of only the picked nodes' inputs (kept as the graph's window, one undo step).
        QAction* p = bar->addAction(qtr("Panel from Selection"), this, [this] {
            const auto layout = dn::nodeui::pickedLayout(m_graph, selectedNodes());
            if (layout.root.items.empty()) return say(qtr("Select the nodes whose inputs go on the panel (sliders, numbers, switches, lists) first."));
            edit(qtr("Parameter Panel"), [&] { m_graph.setUi(dn::nodeui::layoutText(layout)); });
            m_hooks.openUi();
        });
        p->setObjectName(QStringLiteral("nodePanelFromSelection"));
        p->setToolTip(qtr("A small window of only the selected nodes' inputs, floating over the view (it becomes the graph's window)"));
    }
    bar->addAction(qtr("Save As..."), this, [this] {
        QString path = QFileDialog::getSaveFileName(this, qtr("Save Node Graph"), QDir::home().filePath(QStringLiteral("graph.dnnodes")),
                                                    qtr("Node graphs (*.dnnodes)"));
        if (path.isEmpty()) return;
        if (!path.endsWith(QStringLiteral(".dnnodes"), Qt::CaseInsensitive)) path += QStringLiteral(".dnnodes");
        QString error;
        if (saveTo(path, &error)) say(qtr("Node graph saved to %1", path));
        else say(qtr("Could not save %1: %2", path, error));
    });
    // Card NODEIMG (docs/commands/node_image_export.md): the graph as a PNG, SVG or PDF picture, drawn in full detail.
    QAction* image = bar->addAction(qtr("Export Image..."), this, [this] {
        NodeCanvas::ImageScope scope;
        if (!m_canvas->selectedNodes().empty()) scope.kind = NodeCanvas::ImageScope::Selected;
        nodeimg::exportDialog(this, scope);
    });
    image->setObjectName(QStringLiteral("nodeExportImage"));
    image->setToolTip(qtr("Save a picture of the graph (PNG, SVG or PDF) in full detail whatever the zoom: every port's name and value, "
                          "slider values, frame notes"));

    m_canvas = new NodeCanvas(this);
    m_inspector = new NodeInspector(this);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(m_inspector);
    scroll->setWidgetResizable(true);
    scroll->setMinimumWidth(270);
    auto* split = new QSplitter(this);
    // Batch 23: the path bar above the canvas (the top graph, then each subnet the editor is in; click one to go there).
    auto* centre = new QWidget(this);
    auto* cv = new QVBoxLayout(centre);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(0);
    m_crumbs = new QWidget(centre);
    m_crumbs->setObjectName(QStringLiteral("nodeCrumbs"));
    m_crumbs->setAutoFillBackground(true);
    auto* cl = new QHBoxLayout(m_crumbs);
    cl->setContentsMargins(8, 3, 8, 3);
    cl->setSpacing(2);
    cv->addWidget(m_crumbs);
    cv->addWidget(m_canvas, 1);
    split->addWidget(centre);
    // Card 40K: the watched values listed under the side panel.
    auto* side = new QSplitter(Qt::Vertical, this);
    side->addWidget(scroll);
    side->addWidget(makeWatchPanel());
    side->setStretchFactor(0, 3);
    side->setStretchFactor(1, 1);
    split->addWidget(side);
    split->setStretchFactor(0, 1);
    split->setSizes({880, 300});
    setCentralWidget(split);

    // Canvas switches (batch 22): snapping to the dot grid, the minimap, and the keys and wire colours.
    bar->addSeparator();
    QAction* snap = bar->addAction(qtr("Snap"));
    snap->setObjectName(QStringLiteral("nodeSnap"));
    snap->setCheckable(true);
    snap->setChecked(m_canvas->snap());
    snap->setToolTip(qtr("Snap moved nodes to the dot grid"));
    connect(snap, &QAction::toggled, m_canvas, &NodeCanvas::setSnap);
    QAction* mini = bar->addAction(qtr("Minimap"));
    mini->setObjectName(QStringLiteral("nodeMinimap"));
    mini->setCheckable(true);
    mini->setChecked(m_canvas->minimapShown());
    mini->setToolTip(qtr("Show the whole graph in a corner of the canvas; click or drag in it to go there (M)"));
    connect(mini, &QAction::toggled, m_canvas, &NodeCanvas::setMinimapShown);
    // Card 40M: how the wires are drawn on the whole canvas (kept in the settings: nodeEditor/wireMode); each input's own
    // setting is on its right-click menu.
    auto* wires = new QToolButton(this);
    wires->setObjectName(QStringLiteral("nodeWires"));
    wires->setText(qtr("Wires"));
    wires->setPopupMode(QToolButton::InstantPopup);
    wires->setToolTip(qtr("How wires are drawn: each input as set (right-click an input), all faint but the selected nodes', or long "
                          "wires faded in the middle"));
    auto* wireMenu = new QMenu(wires);
    wireMenu->setObjectName(QStringLiteral("nodeWiresMenu"));
    auto* wireGroup = new QActionGroup(wireMenu);
    const std::vector<std::tuple<NodeCanvas::WireMode, QString, const char*, QString>> wireModes = {
        {NodeCanvas::WireMode::AsSet, qtr("Each as Set"), "nodeWireModeAsSet", qtr("Each input's wire as set on its right-click menu")},
        {NodeCanvas::WireMode::AllFaint, qtr("All Faint"), "nodeWireModeAllFaint",
         qtr("Every wire faint but those of the selected nodes (hidden ones stay hidden)")},
        {NodeCanvas::WireMode::FadeLong, qtr("Long Wires Faded"), "nodeWireModeFadeLong",
         qtr("A wire longer than half the view fades in its middle (whole near its two ends)")},
    };
    for (const auto& [mode, text, name, tip] : wireModes) {
        QAction* a = wireMenu->addAction(text);
        a->setObjectName(QLatin1String(name));
        a->setCheckable(true);
        a->setActionGroup(wireGroup);
        a->setData(int(mode));
        a->setChecked(m_canvas->wireMode() == mode);
        a->setToolTip(tip);
        connect(a, &QAction::triggered, this, [this, m = mode] { m_canvas->setWireMode(m); });
    }
    wireMenu->setToolTipsVisible(true);
    wires->setMenu(wireMenu);
    bar->addWidget(wires);
    connect(m_canvas, &NodeCanvas::optionsChanged, this, [this, snap, mini, wireMenu] {
        const QSignalBlocker a(snap), b(mini);
        snap->setChecked(m_canvas->snap());
        mini->setChecked(m_canvas->minimapShown());
        for (QAction* w : wireMenu->actions()) w->setChecked(w->data().toInt() == int(m_canvas->wireMode()));  // card 40M
    });
    QAction* keys = bar->addAction(qtr("Keys"));
    keys->setObjectName(QStringLiteral("nodeKeys"));
    keys->setToolTip(NodeCanvas::legendHtml());
    connect(keys, &QAction::triggered, this, [this] {
        auto* box = new QMessageBox(QMessageBox::NoIcon, qtr("Node Editor: keys and wire colours"), NodeCanvas::legendHtml(), QMessageBox::Close, this);
        box->setTextFormat(Qt::RichText);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setModal(false);
        box->show();
    });

    // The node library on the left (修正 2026-11-18): every kind of node to browse, drag or double-click.
    m_library = new NodeLibrary(this);
    m_libraryDock = new QDockWidget(qtr("Node Library"), this);
    m_libraryDock->setObjectName(QStringLiteral("nodeLibraryDock"));
    m_libraryDock->setWidget(m_library);
    m_libraryDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    m_libraryDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    m_libraryDock->setMinimumWidth(220);
    addDockWidget(Qt::LeftDockWidgetArea, m_libraryDock);
    resizeDocks({m_libraryDock}, {270}, Qt::Horizontal);
    QAction* libAct = m_libraryDock->toggleViewAction();
    libAct->setText(qtr("Library"));
    libAct->setToolTip(qtr("Show or hide the node library"));
    bar->insertAction(m_undoAct, libAct);
    bar->insertSeparator(m_undoAct);

    m_matches = new QListWidget(this);
    m_matches->setObjectName(QStringLiteral("nodeMatches"));
    m_matches->setFrameShape(QFrame::Box);  // a list over the canvas, a child of this window (not a window of its own)
    m_matches->setFocusPolicy(Qt::NoFocus);
    m_matches->hide();
    connect(m_search, &QLineEdit::textChanged, this, &NodeEditorWindow::searchTextChanged);
    connect(m_search, &QLineEdit::returnPressed, this, &NodeEditorWindow::searchAccept);
    connect(m_matches, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        m_matches->setCurrentItem(it);
        searchAccept();
    });

    m_status = new QLabel(this);
    statusBar()->addWidget(m_status, 1);
    // Card 40I: the pass's time and its slowest node; a click goes to that node.
    m_timingStatus = new QPushButton(this);
    m_timingStatus->setObjectName(QStringLiteral("nodeTimingStatus"));
    m_timingStatus->setFlat(true);
    m_timingStatus->setCursor(Qt::PointingHandCursor);
    m_timingStatus->setToolTip(qtr("Select and show the slowest node"));
    m_timingStatus->hide();
    connect(m_timingStatus, &QPushButton::clicked, this, [this] { goToSlowest(); });
    statusBar()->addPermanentWidget(m_timingStatus);
    // Card 40J: Cmd+F finds nodes (a box at the top of the canvas); F8 / Shift+F8 go to the next / previous problem.
    m_findBar = new QFrame(m_canvas->viewport());
    m_findBar->setObjectName(QStringLiteral("nodeFindBar"));
    m_findBar->setFrameShape(QFrame::StyledPanel);
    m_findBar->setAutoFillBackground(true);
    {
        auto* fl = new QHBoxLayout(m_findBar);
        fl->setContentsMargins(6, 4, 4, 4);
        fl->setSpacing(4);
        m_findEdit = new QLineEdit(m_findBar);
        m_findEdit->setObjectName(QStringLiteral("nodeFindEdit"));
        m_findEdit->setPlaceholderText(qtr("Find nodes: name, kind, value, id (English or Chinese)"));
        m_findEdit->setClearButtonEnabled(true);
        m_findEdit->setMinimumWidth(300);
        m_findEdit->installEventFilter(this);
        fl->addWidget(m_findEdit);
        m_findCount = new QLabel(m_findBar);
        m_findCount->setObjectName(QStringLiteral("nodeFindCount"));
        m_findCount->setMinimumWidth(60);
        fl->addWidget(m_findCount);
        auto addButton = [&](const QString& text, const QString& tip, const char* name, std::function<void()> f) {
            auto* b = new QToolButton(m_findBar);
            b->setText(text);
            b->setToolTip(tip);
            b->setAutoRaise(true);
            b->setObjectName(QLatin1String(name));
            connect(b, &QToolButton::clicked, this, f);
            fl->addWidget(b);
        };
        addButton(QStringLiteral("\u2191"), qtr("Previous match (Shift+Enter)"), "nodeFindPrev", [this] { findStep(true); });
        addButton(QStringLiteral("\u2193"), qtr("Next match (Enter)"), "nodeFindNext", [this] { findStep(false); });
        addButton(QStringLiteral("\u2715"), qtr("Close and go back to the view before (Esc)"), "nodeFindClose", [this] { closeFind(true); });
    }
    m_findBar->hide();
    m_canvas->viewport()->installEventFilter(this);
    connect(m_findEdit, &QLineEdit::textChanged, this, [this] { runFind(); });
    auto* findKey = new QShortcut(QKeySequence::Find, this);
    findKey->setContext(Qt::WindowShortcut);
    connect(findKey, &QShortcut::activated, this, [this] { showFind(); });
    auto* f8 = new QShortcut(QKeySequence(Qt::Key_F8), this);
    f8->setContext(Qt::WindowShortcut);
    connect(f8, &QShortcut::activated, this, [this] { stepProblem(false); });
    auto* shiftF8 = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F8), this);
    shiftF8->setContext(Qt::WindowShortcut);
    connect(shiftF8, &QShortcut::activated, this, [this] { stepProblem(true); });
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &NodeEditorWindow::tick);
    m_uiTimer = new QTimer(this);
    m_uiTimer->setSingleShot(true);
    connect(m_uiTimer, &QTimer::timeout, this, &NodeEditorWindow::refreshUi);
    // Card NODEDRAG: while a value is dragged the document's text waits; this long after the last tick it is written.
    m_textTimer = new QTimer(this);
    m_textTimer->setSingleShot(true);
    m_textTimer->setInterval(300);
    connect(m_textTimer, &QTimer::timeout, this, &NodeEditorWindow::flushDocumentText);
    rebuildCrumbs();
    refreshProblemsButton();  // card 40J

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("nodeEditor/geometry")).toByteArray());
    restoreState(s.value(QStringLiteral("nodeEditor/state")).toByteArray());
    m_canvas->sync();
    refreshActions();
}

NodeEditorWindow::~NodeEditorWindow()
{
    shutdownWorker();
    editorList().erase(this);
}

void NodeEditorWindow::closeEvent(QCloseEvent* e)
{
    QSettings().setValue(QStringLiteral("nodeEditor/geometry"), saveGeometry());
    QSettings().setValue(QStringLiteral("nodeEditor/state"), saveState());
    m_matches->hide();
    QMainWindow::closeEvent(e);
    if (e->isAccepted() && !m_closedByUser) {  // the results leave the views with the window (previewShown)
        m_closedByUser = true;
        if (m_hooks.previewChanged) m_hooks.previewChanged();
    }
}

void NodeEditorWindow::showEvent(QShowEvent* e)
{
    QMainWindow::showEvent(e);
    if (m_closedByUser) {
        m_closedByUser = false;
        if (m_hooks.previewChanged) m_hooks.previewChanged();
    }
}

QString NodeEditorWindow::kindTitle(const NodeKind& k) const
{
    if (k.category == "User") return QString::fromStdString(k.name);  // a saved node's own name, as its author wrote it
    if (k.category == "Command") return QString::fromStdString(k.name);  // command names stay English
    return word(k.name);
}

QString NodeEditorWindow::kindSearchText(const NodeKind& k) const
{
    QString s = QString::fromStdString(k.name + " " + k.key + " " + k.group) + u' ' + kindTitle(k);
    if (k.category == "Command") {
        const QString label = m_hooks.commandLabel ? m_hooks.commandLabel(k.key.substr(4)) : QString();
        if (!label.isEmpty()) s += u' ' + label + u' ' + chinese(label);
        s += u' ' + chinese(QString::fromStdString(k.name));
        // The menus it is under ("Extrude Curve" for ExtrudeCrv, whose own item says only "Straight"), both languages.
        for (const QString& m : commandMenuPath(k.key.substr(4))) s += u' ' + m + u' ' + chinese(m);
    } else s += u' ' + chinese(QString::fromStdString(k.name), true);
    return s;
}

void NodeEditorWindow::say(const QString& s) const
{
    if (m_hooks.say) m_hooks.say(qtr("Node Editor: %1", s));
    m_status->setText(s);
}

// ---------------------------------------------------------------- search

void NodeEditorWindow::showSearchAt(const QPointF& scenePos)
{
    raise();
    activateWindow();
    m_canvas->showQuickAdd(scenePos);
}

std::vector<NodeEditorWindow::KindHit> NodeEditorWindow::searchKinds(const QString& text, const std::function<bool(const NodeKind&)>& keep,
                                                                     size_t limit) const
{
    const QString t = text.trimmed();
    struct Hit {
        int rank;
        QString title, key;
    };
    std::vector<Hit> hits;
    for (const NodeKind& k : nodeKinds()) {
        if (kindPrivate(k.key) || kindHidden(k.key)) continue;  // batch 22: a script node's own kind, a pack turned off
        if (dn::paused::nodeKindHiddenInUi(k.key)) continue;  // card 58E: a dropped domain's node (vehicles, clothing)
        if (k.category == "Canvas") continue;  // reroute points: made on a link, not added from a list
        if (keep && !keep(k)) continue;
        if (t.isEmpty() && !keep && k.category == "Command") continue;
        if (!t.isEmpty() && kindSearchText(k).indexOf(t, 0, Qt::CaseInsensitive) < 0) continue;
        const QString title = kindTitle(k);
        // Names that start with the text first, then basic nodes, then the rest in order.
        int rank = !t.isEmpty() && title.startsWith(t, Qt::CaseInsensitive) ? 0 : 2;
        if (k.category != "Command") rank -= 1;
        QString shown = title;
        if (k.category == "Command") {
            // The words a menu shows for it (else its name) and their Chinese.
            QString label = m_hooks.commandLabel ? m_hooks.commandLabel(k.key.substr(4)) : QString();
            QString zh = chinese(label);
            if (zh.isEmpty()) zh = chinese(title);
            if (label == title) label.clear();
            QStringList parts;
            for (const QString& p : {label, zh})
                if (!p.isEmpty()) parts << p;
            shown += QStringLiteral("  %1  —  %2").arg(parts.join(QStringLiteral(" · ")), QString::fromStdString(k.group));
        } else if (const QString zh = chinese(QString::fromStdString(k.name), true); !zh.isEmpty() && zh != title)
            shown += QStringLiteral("  %1  —  %2").arg(zh, word(k.category));
        else shown += QStringLiteral("  —  %1").arg(word(k.category));
        hits.push_back({rank, shown, QString::fromStdString(k.key)});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.rank < b.rank; });
    std::vector<KindHit> out;
    for (size_t i = 0; i < hits.size() && i < limit; ++i) out.push_back({hits[i].title, hits[i].key});
    return out;
}

void NodeEditorWindow::searchTextChanged(const QString& text)
{
    m_matches->clear();
    if (text.trimmed().isEmpty()) {
        m_matches->hide();
        return;
    }
    for (const KindHit& h : searchKinds(text)) {
        auto* it = new QListWidgetItem(h.shown, m_matches);
        it->setData(Qt::UserRole, h.key);
    }
    if (m_matches->count() == 0) {
        m_matches->hide();
        return;
    }
    m_matches->setCurrentRow(0);
    const QPoint below = m_search->mapTo(this, QPoint(0, m_search->height() + 2));
    const int row = std::max(18, m_matches->sizeHintForRow(0));
    m_matches->setGeometry(below.x(), below.y(), std::max(380, m_search->width()), std::min(row * m_matches->count() + 8, 420));
    m_matches->show();
    m_matches->raise();
}

void NodeEditorWindow::searchAccept()
{
    QListWidgetItem* it = m_matches->currentItem();
    if (!it || !m_matches->isVisible()) return;
    const std::string key = it->data(Qt::UserRole).toString().toStdString();
    m_matches->hide();
    m_search->clear();
    placeNode(key, nullptr);
}

NodeId NodeEditorWindow::placeNode(const std::string& kind, const QPointF* at)
{
    const NodeId id = addNode(kind, at);
    if (!id) return 0;
    m_library->noteUsed(kind);
    m_canvas->selectNodes({id});
    selectionChanged();
    m_canvas->setFocus();
    return id;
}

QString NodeEditorWindow::commandLabel(const std::string& registryId) const
{
    return m_hooks.commandLabel ? m_hooks.commandLabel(registryId) : QString();
}

QStringList NodeEditorWindow::commandMenuPath(const std::string& registryId) const
{
    return m_hooks.commandMenuPath ? m_hooks.commandMenuPath(registryId) : QStringList();
}

QIcon NodeEditorWindow::commandIcon(const std::string& registryId) const
{
    return m_hooks.commandIcon ? m_hooks.commandIcon(registryId) : QIcon();
}

QString NodeEditorWindow::chineseOf(const QString& english, bool ownWordsFirst)
{
    return english.isEmpty() ? QString() : chinese(english, ownWordsFirst);
}

bool NodeEditorWindow::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_search && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (m_matches->isVisible() && (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up)) {
            const int r = m_matches->currentRow() + (k->key() == Qt::Key_Down ? 1 : -1);
            m_matches->setCurrentRow(std::clamp(r, 0, m_matches->count() - 1));
            return true;
        }
        if (k->key() == Qt::Key_Escape) {
            m_matches->hide();
            m_search->clear();
            m_canvas->setFocus();
            return true;
        }
    }
    // Card 40J: the find box: Enter / Shift+Enter step through the matches, Esc closes it and goes back; it stays at the
    // top of the canvas as the canvas is resized.
    if (o == m_findEdit && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            findStep(k->modifiers() & Qt::ShiftModifier);
            return true;
        }
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up) {
            findStep(k->key() == Qt::Key_Up);
            return true;
        }
        if (k->key() == Qt::Key_Escape) {
            closeFind(true);
            return true;
        }
    }
    if (m_findBar && o == m_canvas->viewport() && e->type() == QEvent::Resize && m_findBar->isVisible()) {
        m_findBar->adjustSize();
        m_findBar->move(std::max(8, (m_canvas->viewport()->width() - m_findBar->width()) / 2), 8);
    }
    // Clicking elsewhere in this window closes the list; another window taking the focus leaves it.
    if (o == m_search && e->type() == QEvent::FocusOut && static_cast<QFocusEvent*>(e)->reason() != Qt::ActiveWindowFocusReason)
        QTimer::singleShot(150, m_matches, &QWidget::hide);
    return QMainWindow::eventFilter(o, e);
}

// ---------------------------------------------------------------- editing

bool NodeEditorWindow::edit(const QString& name, const std::function<void()>& change)
{
    if (viewReadOnly()) {
        say(qtr("This is the inside of a saved node (My Nodes): go up and Unlock it to change it here."));
        m_canvas->sync();  // a node dragged here goes back where it was
        return false;
    }
    const unsigned before = m_graph.revision() + graph().revision();
    const bool live = name.isEmpty();  // card NODEDRAG: a tick of a drag (no undo step of its own)
    const unsigned levelBefore = graph().revision();
    const std::uint64_t shapeBefore = graph().shapeRevision();
    graph().clearTouched();
    if (!name.isEmpty()) m_undo.record(m_graph, name.toStdString());
    change();
    commitLevels();
    m_stopped = false;
    m_stopRequested = false;
    // Batch 23: a change that matters to computing drops what the computing thread is doing; it starts again after.
    // Card NODEDRAG: not a drag's tick: the pass under way ends and shows its results (the nodes the tick changed stay to
    // do), then one pass computes the latest value; cancelling at every tick left a pass longer than a tick nothing.
    if (m_busy && m_graph.dataRevision() != m_workStamp && !live) m_cancel = true;
    // Card NODEDRAG: only values changed (each change to the level's graph was a value): the canvas lays out those nodes.
    std::vector<NodeId> only;
    const std::vector<NodeId>& touched = graph().touched();
    if (graph().shapeRevision() == shapeBefore && !touched.empty() && graph().revision() - levelBefore == touched.size()) {
        only = touched;
        std::sort(only.begin(), only.end());
        only.erase(std::unique(only.begin(), only.end()), only.end());
    }
    afterChange(m_graph.revision() + graph().revision() != before, only.empty() ? nullptr : &only, live);
    if (!name.isEmpty() && m_hooks.edited) m_hooks.edited(name);  // card 71D
    return true;
}

void NodeEditorWindow::afterChange(bool structural, const std::vector<NodeId>* only, bool live)
{
    if (only) m_canvas->syncNodes(*only);  // card NODEDRAG
    else m_canvas->sync();
    const std::vector<NodeId> sel = selectedNodes();
    m_inspector->show(sel.size() == 1 ? sel[0] : 0, structural);
    refreshWatchList();  // card 40K
    refreshAttributeTable();  // card 43A
    if (m_graph.revision() != m_savedRevision) {
        // Card NODEDRAG: a drag's tick: the graph's text (the whole graph written out) waits for the drag to end or pause;
        // the document is told it waits, and whoever reads its text first has it brought up to date.
        if (live) {
            m_textTimer->start();
            if (!m_textPending) {
                m_textPending = true;
                if (m_hooks.graphTextPending)
                    m_hooks.graphTextPending([p = QPointer<NodeEditorWindow>(this)] {
                        if (p) p->flushDocumentText();
                    });
            }
        } else flushDocumentText();
    }
    refreshActions();
    if (m_hooks.previewChanged) m_hooks.previewChanged();
    schedule();
}

void NodeEditorWindow::flushDocumentText()
{
    if (m_textTimer) m_textTimer->stop();
    const bool wasPending = m_textPending;
    m_textPending = false;
    if (wasPending && m_hooks.graphTextPending) m_hooks.graphTextPending(nullptr);
    if (m_graph.revision() == m_savedRevision) return;
    m_savedRevision = m_graph.revision();
    if (m_hooks.graphChanged) m_hooks.graphChanged(m_graph.nodes().empty() ? std::string() : graphText(0));  // card 40M: with the bookmarks
}

void NodeEditorWindow::liveEditDone()
{
    flushDocumentText();
    // A pass begun on an older value gives way: what it finished is kept (checked node by node), the rest computes now.
    if (m_busy && m_graph.dataRevision() != m_workStamp) m_cancel = true;
    schedule();
}

void NodeEditorWindow::dropPassesBefore()
{
    // The graph was replaced: nothing computed for the one before it is taken, whatever its nodes' stamps say.
    m_acceptFrom = m_graph.dataRevision();
    if (m_busy) m_cancel = true;
}

bool NodeEditorWindow::menuEdit(const QString& what)
{
    if (!toolWindowInFront(this)) return false;
    // A text field of this window (the search box, a value being typed, a script): its own text editing.
    QWidget* f = QApplication::focusWidget();
    if (f && f->window() == this && f != m_canvas && !f->isAncestorOf(m_canvas)) {
        const QByteArray slot = what.toLower().toLatin1();
        if (QMetaObject::invokeMethod(f, slot.constData())) return true;
    }
    if (what == u"Undo") return undo(), true;
    if (what == u"Redo") return redo(), true;
    // Cut, Copy, Paste: as the keys on the canvas (the selected nodes, the clipboard's nodes).
    const QKeySequence::StandardKey key = what == u"Cut" ? QKeySequence::Cut : what == u"Copy" ? QKeySequence::Copy : QKeySequence::Paste;
    const QKeyCombination combo = QKeySequence(key)[0];
    QKeyEvent press(QEvent::KeyPress, combo.key(), combo.keyboardModifiers());
    QCoreApplication::sendEvent(m_canvas, &press);
    return true;
}

bool NodeEditorWindow::undo()
{
    if (!m_undo.canUndo()) return false;
    const QString name = QString::fromStdString(m_undo.undoName());
    const std::vector<NodeId> sel = selectedNodes();
    m_undo.undo(m_graph);
    dropPassesBefore();  // card NODEDRAG
    m_stopped = false;
    reloadLevels();
    afterChange(true);
    selectNodes(sel);
    say(qtr("Undone: %1", name));
    return true;
}

bool NodeEditorWindow::redo()
{
    if (!m_undo.canRedo()) return false;
    const QString name = QString::fromStdString(m_undo.redoName());
    m_undo.redo(m_graph);
    dropPassesBefore();  // card NODEDRAG
    m_stopped = false;
    reloadLevels();
    afterChange(true);
    say(qtr("Redone: %1", name));
    return true;
}

NodeId NodeEditorWindow::addNode(const std::string& kind, const QPointF* at, const std::string& name)
{
    const NodeKind* k = findKind(kind);
    if (!k) return 0;
    const QPointF p = freeSpot(at);
    NodeId id = 0;
    edit(qtr("Add %1", kindTitle(*k)), [&] {
        id = graph().add(kind, std::round(p.x()), std::round(p.y()));
        // Batch 23: a Subnet Input or Output added inside gets a name of its own (the subnet's new port).
        if (id && (kind == kSubnetInput || kind == kSubnetOutput)) {
            const bool in = kind == kSubnetInput;
            std::set<std::string> names;
            for (const Node& n : graph().nodes())
                if (n.kind == kind && n.id != id) names.insert(n.prop("name"));
            std::string name = in ? "Input" : "Output";
            for (int i = 2; names.count(name); ++i) name = (in ? "Input " : "Output ") + std::to_string(i);
            graph().setProp(id, "name", name, false);
            graph().setProp(id, "type", "Any", false);
        }
        if (id && !name.empty()) graph().setProp(id, "name", name, false);  // card NODEAI
    });
    return id;
}

// Card 71E: a node group asset as a subnet node holding its graph.
NodeId NodeEditorWindow::addAssetNode(const dn::assets::Asset& asset, const QPointF* at, QString* why)
{
    const QPointF p = freeSpot(at);
    NodeId id = 0;
    std::string w;
    edit(qtr("Add %1", QString::fromStdString(asset.shownName(false))), [&] { id = dn::assets::addNodeGroup(graph(), asset, std::round(p.x()), std::round(p.y()), &w); });
    if (!id && why) *why = QString::fromStdString(w);
    return id;
}

std::function<std::optional<dn::assets::Asset>(const QString& key)>& NodeEditorWindow::assetLookup()
{
    static std::function<std::optional<dn::assets::Asset>(const QString&)> f;
    return f;
}

void NodeEditorWindow::useModelSelection(NodeId id)
{
    const dn::Document& doc = m_hooks.model();
    const std::vector<std::string> uuids = uuidsOf(doc, m_hooks.modelSelection ? m_hooks.modelSelection() : std::vector<dn::ObjectId>{});
    if (uuids.empty()) {
        say(qtr("Select objects in the model first."));
        return;
    }
    edit(qtr("Pick from Model"), [&] {
        // Card 37A: picking takes the node back from by name / layer to by pick.
        for (const char* key : {kRefName, kRefLayer, kRefType}) graph().setProp(id, key, {}, false);
        graph().setRefs(id, uuids);
    });
    graph().modelChanged(doc);
    say(qtr("%1 objects picked.", int(uuids.size())));
}

// ---------------------------------------------------------------- card 37A: model objects into the graph

namespace {
QString kindWords(const std::string& kind, int n)
{
    static const std::map<std::string, std::pair<const char*, const char*>> words = {
        {"Curve", {QT_TRANSLATE_NOOP("DNURBS", "curve"), QT_TRANSLATE_NOOP("DNURBS", "curves")}},
        {"Surface", {QT_TRANSLATE_NOOP("DNURBS", "surface"), QT_TRANSLATE_NOOP("DNURBS", "surfaces")}},
        {"Polysurface", {QT_TRANSLATE_NOOP("DNURBS", "polysurface"), QT_TRANSLATE_NOOP("DNURBS", "polysurfaces")}},
        {"Mesh", {QT_TRANSLATE_NOOP("DNURBS", "mesh"), QT_TRANSLATE_NOOP("DNURBS", "meshes")}},
        {"SubD", {QT_TRANSLATE_NOOP("DNURBS", "SubD"), QT_TRANSLATE_NOOP("DNURBS", "SubDs")}},
        {"Point", {QT_TRANSLATE_NOOP("DNURBS", "point"), QT_TRANSLATE_NOOP("DNURBS", "points")}},
        {"Point Cloud", {QT_TRANSLATE_NOOP("DNURBS", "point cloud"), QT_TRANSLATE_NOOP("DNURBS", "point clouds")}},
        {"Annotation", {QT_TRANSLATE_NOOP("DNURBS", "annotation"), QT_TRANSLATE_NOOP("DNURBS", "annotations")}},
    };
    const auto it = words.find(kind);
    if (it == words.end()) return qtr("%1 other", n);
    return QStringLiteral("%1 %2").arg(n).arg(qtr(n == 1 ? it->second.first : it->second.second));
}
}  // namespace

QString NodeEditorWindow::referenceSummary(NodeId id) const
{
    const Node* n = graph().node(id);
    if (!n || n->kind != kPickKind || !m_hooks.model) return {};
    const RefSummary s = summarizeRefs(*n, m_hooks.model());
    QStringList kinds;
    for (const auto& [k, c] : s.kinds) kinds << kindWords(k, c);
    QString text;
    if (s.count == 0) text = s.missing ? qtr("Nothing left") : refsByQuery(*n) ? qtr("No objects match") : qtr("Nothing referenced yet");
    else text = qtr("%1 objects: %2", s.count, kinds.join(QStringLiteral(", ")));
    if (refsByQuery(*n)) text = qtr("By %1 · %2", QString::fromStdString(s.by), text);
    if (s.missing) text += QStringLiteral(" · ") + qtr("%1 deleted", s.missing);
    return text;
}

void NodeEditorWindow::addModelSelection(NodeId id)
{
    const dn::Document& doc = m_hooks.model();
    const std::vector<std::string> uuids = uuidsOf(doc, m_hooks.modelSelection ? m_hooks.modelSelection() : std::vector<dn::ObjectId>{});
    const Node* n = graph().node(id);
    if (!n) return;
    if (uuids.empty()) return say(qtr("Select objects in the model first."));
    const auto refs = editRefs(refsByQuery(*n) ? std::vector<std::string>{} : n->refs, uuids, RefEdit::Add);
    edit(qtr("Add Selected"), [&] {
        for (const char* key : {kRefName, kRefLayer, kRefType}) graph().setProp(id, key, {}, false);
        graph().setRefs(id, refs);
    });
    graph().modelChanged(doc);
    say(qtr("The node now holds %1 objects.", int(refs.size())));
}

void NodeEditorWindow::removeModelSelection(NodeId id)
{
    const dn::Document& doc = m_hooks.model();
    const std::vector<std::string> uuids = uuidsOf(doc, m_hooks.modelSelection ? m_hooks.modelSelection() : std::vector<dn::ObjectId>{});
    const Node* n = graph().node(id);
    if (!n) return;
    if (uuids.empty()) return say(qtr("Select objects in the model first."));
    const auto refs = editRefs(n->refs, uuids, RefEdit::Remove);
    if (refs.size() == n->refs.size()) return say(qtr("None of the selected objects is in this node."));
    edit(qtr("Remove Selected"), [&] { graph().setRefs(id, refs); });
    graph().modelChanged(doc);
    say(qtr("The node now holds %1 objects.", int(refs.size())));
}

int NodeEditorWindow::removeDeletedRefs(NodeId id)
{
    const Node* n = graph().node(id);
    if (!n) return 0;
    const auto refs = presentRefs(n->refs, m_hooks.model());
    const int gone = int(n->refs.size() - refs.size());
    if (gone == 0) return 0;
    edit(qtr("Remove Deleted"), [&] { graph().setRefs(id, refs); });
    graph().modelChanged(m_hooks.model());
    say(qtr("%1 deleted objects taken off the node.", gone));
    return gone;
}

int NodeEditorWindow::selectReferencedInModel(NodeId id)
{
    const Node* n = graph().node(id);
    if (!n || !m_hooks.selectInModel) return 0;
    std::vector<dn::ObjectId> ids;
    summarizeRefs(*n, m_hooks.model(), &ids);
    m_hooks.selectInModel(ids);
    say(ids.empty() ? qtr("The node holds no objects of the model.") : qtr("%1 objects selected in the model.", int(ids.size())));
    return int(ids.size());
}

void NodeEditorWindow::setReferenceQuery(NodeId id, const QString& name, const QString& layer, const QString& type)
{
    const Node* n = graph().node(id);
    if (!n) return;
    const std::string nm = name.trimmed().toStdString(), ly = layer.trimmed().toStdString(), ty = type.trimmed().toStdString();
    if (n->prop(kRefName) == nm && n->prop(kRefLayer) == ly && n->prop(kRefType) == ty) return;
    edit(qtr("Reference by Name or Layer"), [&] {
        graph().setProp(id, kRefName, nm, false);
        graph().setProp(id, kRefLayer, ly, false);
        graph().setProp(id, kRefType, ty, false);
        if (!nm.empty() || !ly.empty() || !ty.empty()) graph().setRefs(id, {});
        else graph().markDirty(id);
    });
    graph().modelChanged(m_hooks.model());
}

NodeId NodeEditorWindow::referenceSelected(const QPointF* at)
{
    const dn::Document& doc = m_hooks.model();
    const std::vector<std::string> uuids = uuidsOf(doc, m_hooks.modelSelection ? m_hooks.modelSelection() : std::vector<dn::ObjectId>{});
    if (uuids.empty()) {
        say(qtr("Select objects in the model first (curves, surfaces, polysurfaces, meshes, SubD, points), then Reference Selected (R on the canvas)."));
        return 0;
    }
    if (viewReadOnly()) return 0;
    const QPointF p = freeSpot(at);
    NodeId id = 0;
    edit(qtr("Reference Selected"), [&] {
        id = graph().add(kPickKind, std::round(p.x()), std::round(p.y()));
        if (id) graph().setRefs(id, uuids);
    });
    if (!id) return 0;
    graph().modelChanged(doc);
    m_library->noteUsed(kPickKind);
    m_canvas->selectNodes({id});
    selectionChanged();
    say(qtr("Referenced %1: the node follows them when they change in the model.", referenceSummary(id)));
    return id;
}

bool NodeEditorWindow::loadTemplate(const QString& name, QString* error)
{
    const GraphTemplate* t = findGraphTemplate(name.toStdString());
    std::string why;
    const auto req = t ? templateRequest(*t, nullptr, &why) : std::nullopt;
    if (!req) {
        if (error) *error = t ? QString::fromStdString(why) : qtr("No template %1.", name);
        return false;
    }
    // As MCP's op=template places it (MainWindowMcpNodes.cpp): right of the graph.
    BuildOptions opts;
    double right = 0;
    bool any = false;
    for (const Node& n : graph().nodes()) right = any ? std::max(right, n.x) : n.x, any = true;
    opts.x = any ? right + 320 : 0;
    BuildResult trial;
    {
        Graph copy = graph();
        trial = buildGraph(copy, *req, opts);
    }
    if (!trial.ok) {
        if (error) *error = QString::fromStdString(trial.error);
        return false;
    }
    BuildResult done;
    edit(qtr("Template %1", QString::fromStdString(t->name)), [&] { done = buildGraph(graph(), *req, opts); });
    if (done.ok) {
        m_canvas->selectNodes(done.added);
        selectionChanged();
        QTimer::singleShot(0, m_canvas, [c = m_canvas] { c->fitAll(); });
        say(qtr("Template %1 loaded: its parameters are the sliders on the left; Bake puts its result in the model.", QString::fromStdString(t->name)));
    }
    return done.ok;
}

QPointF NodeEditorWindow::freeSpot(const QPointF* at) const
{
    QPointF p = at ? *at : m_canvas->viewCentre() - QPointF(NodeItem::kWidth / 2, 40);
    if (m_canvas->snap()) p = m_canvas->snapped(p);
    // Not right on top of another node.
    for (int tries = 0; tries < 20; ++tries) {
        bool taken = false;
        for (const Node& n : graph().nodes()) taken = taken || (std::abs(n.x - p.x()) < 20 && std::abs(n.y - p.y()) < 20);
        if (!taken) break;
        p += QPointF(24, 24);  // one grid step: still on the grid when snapping
    }
    return p;
}

void NodeEditorWindow::bakeToLayer()
{
    if (!m_hooks.bakeTo) return;
    if (m_graph.anyDirty()) {
        say(qtr("Still computing: bake again when it is done."));
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle(qtr("Bake to Layer"));
    auto* form = new QFormLayout(&dlg);
    auto* layer = new QComboBox(&dlg);
    layer->setEditable(true);
    if (m_hooks.model) {
        const dn::Document& doc = m_hooks.model();
        for (int i = 0; i < int(doc.layers().size()); ++i) layer->addItem(QString::fromStdString(dn::nodes::model::layerPath(doc, i)));
        layer->setCurrentIndex(doc.currentLayer());
    }
    layer->setToolTip(qtr("A layer's full name (Parent::Child); a new name makes the layer"));
    form->addRow(qtr("Layer"), layer);
    auto* byLayer = new QCheckBox(qtr("By layer"), &dlg);
    byLayer->setChecked(true);
    auto* pick = new QPushButton(&dlg);
    QColor colour(200, 100, 50);
    auto show = [pick, &colour] { pick->setText(colour.name()); pick->setStyleSheet(QStringLiteral("background:%1").arg(colour.name())); };
    show();
    pick->setEnabled(false);
    connect(byLayer, &QCheckBox::toggled, pick, [pick](bool on) { pick->setEnabled(!on); });
    connect(pick, &QPushButton::clicked, &dlg, [&] {
        const QColor c = QColorDialog::getColor(colour, &dlg, qtr("Colour"));
        if (c.isValid()) colour = c, show();
    });
    auto* row = new QHBoxLayout;
    row->addWidget(byLayer);
    row->addWidget(pick);
    form->addRow(qtr("Colour"), row);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted) return;
    std::optional<ON_Color> c;
    if (!byLayer->isChecked()) c = ON_Color(colour.red(), colour.green(), colour.blue());
    const QString name = layer->currentText().trimmed();
    const int n = m_hooks.bakeTo(bakeNodes(graph(), selectedNodes()), name.toStdString(), c);
    say(n ? qtr("Baked %1 objects onto layer %2 (one undo step).", n, name) : qtr("Nothing to bake: no geometry in those nodes."));
}

void NodeEditorWindow::bake()
{
    if (!m_hooks.bake) return;
    if (m_graph.anyDirty()) {
        say(qtr("Still computing: bake again when it is done."));
        return;
    }
    const int n = m_hooks.bake(bakeNodes(graph(), selectedNodes()));
    say(n ? qtr("Baked %1 objects into the model (one undo step).", n) : qtr("Nothing to bake: no geometry in those nodes."));
}

// ---------------------------------------------------------------- card N-A: run limits (docs/commands/node_editor_gh.md)

void NodeEditorWindow::loadRunLimits()
{
    QSettings s;
    dn::nodes::RunLimits l;
    l.runs = s.value(QStringLiteral("nodeEditor/limitRuns"), qlonglong(l.runs)).toLongLong();
    l.objects = s.value(QStringLiteral("nodeEditor/limitObjects"), qlonglong(l.objects)).toLongLong();
    l.memoryMB = s.value(QStringLiteral("nodeEditor/limitMemoryMB"), l.memoryMB).toDouble();
    l.seconds = s.value(QStringLiteral("nodeEditor/limitSeconds"), l.seconds).toDouble();
    dn::nodes::setRunLimits(l);
}

dn::nodes::RunLimits NodeEditorWindow::storeRunLimits(const dn::nodes::RunLimits& limits)
{
    const dn::nodes::RunLimits l = dn::nodes::setRunLimits(limits);
    QSettings s;
    s.setValue(QStringLiteral("nodeEditor/limitRuns"), qlonglong(l.runs));
    s.setValue(QStringLiteral("nodeEditor/limitObjects"), qlonglong(l.objects));
    s.setValue(QStringLiteral("nodeEditor/limitMemoryMB"), l.memoryMB);
    s.setValue(QStringLiteral("nodeEditor/limitSeconds"), l.seconds);
    return l;
}

void NodeEditorWindow::showRunLimits()
{
    const dn::nodes::RunLimits now = dn::nodes::runLimits();
    QDialog d(this);
    d.setWindowTitle(qtr("Node Limits"));
    d.setObjectName(QStringLiteral("nodeLimits"));
    auto* form = new QFormLayout(&d);
    auto* note = new QLabel(qtr("A node that would go over one of these stops before it does, turns red and says what it would have made."), &d);
    note->setWordWrap(true);
    form->addRow(note);
    auto spin = [&](double value, double lo, double hi, int decimals, const QString& suffix) {
        auto* b = new QDoubleSpinBox(&d);
        b->setRange(lo, hi);
        b->setDecimals(decimals);
        b->setValue(value);
        b->setSuffix(suffix);
        b->setGroupSeparatorShown(true);
        return b;
    };
    QDoubleSpinBox* runs = spin(double(now.runs), 1, 1e9, 0, QString());
    QDoubleSpinBox* objects = spin(double(now.objects), 1, 1e9, 0, QString());
    QDoubleSpinBox* memory = spin(now.memoryMB, 64, 1e6, 0, QStringLiteral(" MB"));
    QDoubleSpinBox* seconds = spin(now.seconds, 1, 86400, 0, QStringLiteral(" s"));
    form->addRow(qtr("Results one node may make:"), runs);
    form->addRow(qtr("Objects one recompute may hold:"), objects);
    form->addRow(qtr("Stop above this memory:"), memory);
    form->addRow(qtr("Time one node may take:"), seconds);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, &d);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &d, [=] {
        const dn::nodes::RunLimits def;
        runs->setValue(double(def.runs)), objects->setValue(double(def.objects)), memory->setValue(def.memoryMB), seconds->setValue(def.seconds);
    });
    form->addRow(buttons);
    if (d.exec() != QDialog::Accepted) return;
    dn::nodes::RunLimits l;
    l.runs = (long long)runs->value(), l.objects = (long long)objects->value(), l.memoryMB = memory->value(), l.seconds = seconds->value();
    const dn::nodes::RunLimits used = storeRunLimits(l);
    say(qtr("Node limits: %1 results per node, %2 objects per recompute, %3 MB, %4 s per node.", qlonglong(used.runs), qlonglong(used.objects),
            int(used.memoryMB), int(used.seconds)));
    // Nodes that failed (a limit stopped them) get another try under the new ones.
    bool again = false;
    for (const Node& n : m_graph.nodes())
        if (const NodeState* st = m_graph.state(n.id); st && !st->dirty && !st->error.empty()) m_graph.markDirty(n.id), again = true;
    if (again) schedule();
}

void NodeEditorWindow::stopComputing()
{
    if (m_busy) {
        // The computing thread stops at its next step (a long node checks often); what is left is marked when it has.
        m_stopRequested = true;
        m_cancel = true;
    } else {
        for (const Node& n : m_graph.nodes())
            if (NodeState* s = m_graph.state(n.id); s && s->dirty) s->stopped = true;
        m_stopped = true;
    }
    refreshActions();
    m_canvas->refreshNodes();
    say(qtr("Stopped. Change something, or press Recompute, to go on."));
}

std::vector<NodeId> NodeEditorWindow::selectedNodes() const { return m_canvas->selectedNodes(); }

void NodeEditorWindow::selectNodes(const std::vector<NodeId>& ids)
{
    m_canvas->selectNodes(ids);
    selectionChanged();
}

NodeAttributeTable* NodeEditorWindow::attributeTable(bool create)
{
    if (!m_attrTable && create) {
        m_attrTable = new NodeAttributeTable(this);
        connect(m_attrTable, &NodeAttributeTable::highlightChanged, this, [this] {
            if (m_hooks.previewChanged) m_hooks.previewChanged();
        });
    }
    return m_attrTable;
}

void NodeEditorWindow::showAttributeTable()
{
    NodeAttributeTable* t = attributeTable(true);
    t->show();
    t->raise();
    refreshAttributeTable();
}

void NodeEditorWindow::refreshAttributeTable()
{
    if (!m_attrTable || !m_attrTable->isVisible()) return;
    const std::vector<NodeId> sel = selectedNodes();
    m_attrTable->showNode(graph(), sel.size() == 1 ? sel[0] : (graph().node(m_attrTable->node()) ? m_attrTable->node() : 0));
}

void NodeEditorWindow::selectionChanged()
{
    const std::vector<NodeId> sel = selectedNodes();
    m_inspector->show(sel.size() == 1 ? sel[0] : 0, false);
    refreshAttributeTable();  // card 43A
    if (m_hooks.previewChanged) m_hooks.previewChanged();
}

bool NodeEditorWindow::computing() const { return m_busy || (!m_stopped && m_graph.anyDirty()); }
double NodeEditorWindow::computeProgress() const { return m_busy ? m_workProgress.load() : 1.0; }

void NodeEditorWindow::loadDocumentGraph(const std::string& json)
{
    if (m_busy) m_cancel = true;
    readBookmarks(json);  // card 40M
    Graph fresh;
    std::string why;
    if (!json.empty() && !readGraph(json, fresh, &why)) say(qtr("The model's node graph cannot be read: %1", QString::fromStdString(why)));
    fresh.continueRevisionFrom(m_graph.revision());
    m_graph = std::move(fresh);
    m_graph.markAllDirty();
    dropPassesBefore();  // card NODEDRAG
    if (m_textTimer) m_textTimer->stop();  // a text still waiting was the graph this one replaces
    if (m_textPending && m_hooks.graphTextPending) m_hooks.graphTextPending(nullptr);
    m_textPending = false;
    m_undo.clear();
    m_levels.clear();
    viewChanged();
    m_savedRevision = m_graph.revision();  // it came from the document: nothing new to keep there
    m_graph.modelChanged(m_hooks.model());
    m_stopped = false;
    afterChange(true);
    QTimer::singleShot(0, m_canvas, [c = m_canvas] { c->fitAll(); });
    offerAssetUpdates();  // card 44F
}

void NodeEditorWindow::modelChanged()
{
    m_graph.modelChanged(m_hooks.model());
    // Batch 23: a subnet with Pick from Model inside computes again too (its inside is not watched one by one).
    for (const Node& n : m_graph.nodes())
        if (isSubnetNode(n) && n.prop(kSubnetGraphProp).find("model.pick") != std::string::npos)
            if (const NodeState* s = m_graph.state(n.id); s && !s->dirty) m_graph.markDirty(n.id);
    if (m_busy && m_graph.dataRevision() != m_workStamp) m_cancel = true;
    if (m_graph.anyDirty() && !m_stopped) schedule();
}

bool NodeEditorWindow::saveTo(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(QByteArray::fromStdString(dn::provenance::stampJson(graphText())));  // card 40M: with the bookmarks; card PROV: the writer stamp
    return true;
}

bool NodeEditorWindow::loadFrom(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    const std::string text = f.readAll().toStdString();
    Graph probe;
    std::string why;
    if (!readGraph(text, probe, &why)) {
        if (error) *error = QString::fromStdString(why);
        return false;
    }
    exitSubnet(1 << 20);
    readBookmarks(text);  // card 40M: the file's (none: cleared)
    edit(qtr("Open %1", QFileInfo(path).fileName()), [&] {
        readGraph(text, m_graph);
        // Card 46A: a node example's lengths are written in metres (props "metres"): in the model's units here.
        convertMetreValues(m_graph, ON::UnitScale(ON::LengthUnitSystem::Meters, model().units()));
    });
    m_graph.modelChanged(m_hooks.model());
    m_canvas->fitAll();
    say(qtr("Opened %1: %2 nodes", QFileInfo(path).fileName(), int(m_graph.nodes().size())));
    offerAssetUpdates();  // card 44F
    return true;
}

// ---------------------------------------------------------------- card 44F: saved node versions, template display

int NodeEditorWindow::updateAssetNodes(const std::vector<NodeId>& ids)
{
    std::vector<NodeId> stale;
    for (const StaleAsset& s : staleAssetNodes(graph()))
        if (std::find(ids.begin(), ids.end(), s.id) != ids.end()) stale.push_back(s.id);
    if (stale.empty() || viewReadOnly()) return 0;
    int done = 0;
    edit(qtr("Update Saved Node"), [&] {
        for (NodeId id : stale) done += updateAssetNode(graph(), id) ? 1 : 0;
    });
    say(qtr("%1 saved node(s) updated to the latest version (Undo goes back).", done));
    return done;
}

void NodeEditorWindow::offerAssetUpdates()
{
    const auto stale = staleAssetNodes(graph());
    if (stale.empty()) return;
    std::set<std::string> kinds;
    for (const StaleAsset& s : stale) kinds.insert(s.base);
    QStringList names;
    for (const std::string& k : kinds)
        if (const auto a = assetOf(k)) names << QString::fromStdString(a->name);
    say(qtr("%1 saved node(s) here are on an earlier version of %2 and open as they were saved. Right-click one (or its side panel) to "
            "update it to the latest version.",
            int(stale.size()), names.join(QStringLiteral(", "))));
}

void NodeEditorWindow::setTemplateDisplay(const std::vector<NodeId>& given, std::optional<bool> on)
{
    const std::vector<NodeId> ids = given.empty() ? selectedNodes() : given;
    if (ids.empty() || viewReadOnly()) return;
    if (!on) {
        bool all = true;
        for (NodeId id : ids)
            if (const Node* n = graph().node(id)) all = all && n->prop("display.template") == "1";
        on = !all;
    }
    edit(*on ? qtr("Template Display On") : qtr("Template Display Off"), [&] {
        for (NodeId id : ids) graph().setProp(id, "display.template", *on ? "1" : "", false);
    });
}

// ---------------------------------------------------------------- computing (batch 23: on a thread of its own)

void NodeEditorWindow::schedule()
{
    if (!m_timer->isActive()) m_timer->start(0);
}

void NodeEditorWindow::tick()
{
    if (!m_busy && !m_stopped && m_graph.anyDirty()) startWorker();
    refreshUi();
}

void NodeEditorWindow::startWorker()
{
    if (m_busy || m_stopped || m_pausing || m_threadRunning || !m_graph.anyDirty()) return;
    if (m_worker.joinable()) m_worker.join();
    prepareInnerKinds(m_graph);  // kinds the subnets' insides need, made here (not on the other thread)
    const dn::Document& model = m_hooks.model();
    m_workDoc->setUnits(model.units());
    m_workDoc->setAbsoluteTolerance(model.absoluteTolerance());
    // Card 50C: the document's own component types reach the nodes (Building Rules' Window, Place Components).
    {
        const std::string prefix = dn::component::kTextPrefix;
        std::vector<std::string> gone;
        for (const auto& [k, v] : m_workDoc->named().documentText)
            if (bool found = false; k.rfind(prefix, 0) == 0 && (dn::documentTextValue(model, k, &found), !found)) gone.push_back(k);
        for (const auto& k : gone) dn::setDocumentText(*m_workDoc, k, "");
        for (const auto& [k, v] : model.named().documentText)
            if (k.rfind(prefix, 0) == 0) dn::setDocumentText(*m_workDoc, k, v);
    }
    auto work = std::make_shared<Graph>(m_graph);
    const std::uint64_t stamp = m_graph.dataRevision();
    m_workStamp = stamp;
    // Card NODEOPT: the nodes previewed now (of the top level, the one computed): what the preview needs of their
    // results is made on the computing thread (Hooks::warmPreview), not on this one when the results come in. A node
    // whose preview is switched on during the pass is done here as before.
    auto shown = std::make_shared<std::unordered_set<NodeId>>();
    if (m_hooks.warmPreview && &graph() == &m_graph)
        for (NodeId id : previewedNodes()) shown->insert(id);
    // Card 40I: a pass begins: which nodes it computes shows by their state revisions going up.
    m_passRevisions.clear();
    for (const Node& n : m_graph.nodes())
        if (const NodeState* s = m_graph.state(n.id)) m_passRevisions[n.id] = s->revision;
    m_passStart = std::chrono::steady_clock::now();
    m_passEnded = false;
    ++m_passCount;
    m_cancel = false;
    m_busy = true;
    m_threadRunning = true;
    m_workProgress = 0;
    m_worker = std::thread([this, work, stamp, shown] {
        Evaluator ev(*work);
        EvalContext ctx;
        ctx.model = m_workDoc.get();
        ctx.progress = [this, &ev](const std::string&, double f) {
            m_workProgress = ev.progressWithin(f);
            m_workNode = ev.current();
            return !m_cancel.load() && !dn::interrupted();
        };
        ctx.cancel = &m_cancel;  // card N-A: Stop and Esc reach long geometry work inside a node
        // Nodes that need the model (command nodes, Pick from Model) run on the window's thread; this one waits.
        ctx.runOnMain = [this](const NodeKind& k, RunArgs& a, std::string& error) {
            bool ok = false;
            if (m_cancel) return error = qtr("Stopped.").toStdString(), false;
            QMetaObject::invokeMethod(
                this,
                [&] {
                    if (m_cancel) {
                        error = qtr("Stopped.").toStdString();
                        return;
                    }
                    m_inMainRun = true;
                    EvalContext here = m_ctx;
                    here.subnetInputs = a.ctx.subnetInputs;
                    here.depth = a.ctx.depth;
                    here.deadline = a.ctx.deadline;
                    // Card N-A: the node's time limit and Stop on this thread too (a command node's long work).
                    dn::InterruptScope scope(a.ctx.deadline, &m_cancel, dn::nodes::runLimits().memoryMB);
                    RunArgs b{a.node, a.in, a.out, a.warnings, here, a.item, a.items, a.inTrees, a.outTrees, a.inner};
                    ok = k.run(b, error);
                    m_inMainRun = false;
                },
                Qt::BlockingQueuedConnection);
            return ok;
        };
        ev.finished = [this, stamp, work, shown](NodeId id, const NodeState& s) {
            // Stopped part way: that node stays to do. Card 77J: except a Loop End stopped by Stop, which keeps the
            // rounds it finished (LoopPair.h).
            if (m_cancel) {
                const Node* n = work->node(id);
                if (!(m_stopRequested && s.error.empty() && n && dn::nodes::isLoopEndKey(n->kind))) return;
            }
            // Card NODEOPT: a previewed node's geometry (as Graph::geometryOf lists it, but points): its display
            // meshes made here. They were made on the window's thread when the result came in, which held the window
            // for as long as that took (2.3 s for one mesh of 2.4 million triangles).
            if (shown->count(id) && m_hooks.warmPreview) {
                std::vector<std::shared_ptr<const ON_Geometry>> results;
                const NodeKind* k = work->kindOf(id);
                for (size_t o = 0; o < s.trees.size(); ++o) {
                    if (k && o < k->outputs.size() && k->outputs[o].aside) continue;
                    for (const dn::nodes::Branch& b : s.trees[o].branches)
                        for (const dn::nodes::Value& v : b.items)
                            if (const auto* g = v.asGeometry(); g && *g) results.push_back(*g);
                }
                if (!results.empty()) m_hooks.warmPreview(results);
            }
            QMetaObject::invokeMethod(this, [this, id, s, stamp] { takeResult(id, s, stamp); }, Qt::QueuedConnection);
        };
        while (!m_cancel && ev.step(ctx)) {
            m_workProgress = ev.progress();
            m_workNode = ev.current();
        }
        m_workNode = 0;
        QMetaObject::invokeMethod(this, [this] { workerDone(); }, Qt::QueuedConnection);
        m_threadRunning = false;
    });
    refreshActions();
    if (!m_uiTimer->isActive()) m_uiTimer->start(50);
}

void NodeEditorWindow::takeResult(NodeId id, const NodeState& state, std::uint64_t stamp)
{
    // Card NODEDRAG: was: only for the graph it was computed from (any edit since dropped every result of the pass). Now
    // node by node: a node not marked dirty since the pass began takes its result; one marked since (a value dragged
    // on) shows it all the same, as the last it has, and stays dirty for the next pass. A replaced graph takes nothing.
    if (stamp < m_acceptFrom) return;
    NodeState* s = m_graph.state(id);
    if (!s || s->createdAt > stamp) return;
    if (s->dirtiedAt > stamp) {
        const std::uint64_t dirtiedAt = s->dirtiedAt;
        const bool stopped = s->stopped;
        *s = state;
        s->dirty = true;
        s->stopped = stopped;
        s->dirtiedAt = dirtiedAt;
    } else *s = state;
    ++m_resultsTaken;  // card 40I
    if (!m_uiTimer->isActive()) m_uiTimer->start(30);
}

void NodeEditorWindow::workerDone()
{
    if (m_threadRunning) {  // a late message: the thread is still on its way out
        QTimer::singleShot(5, this, [this] { workerDone(); });
        return;
    }
    if (m_worker.joinable()) m_worker.join();
    if (!m_busy) return;
    m_busy = false;
    const bool ranToEnd = !m_cancel;  // card NODEDRAG
    // Card 40I: the pass's time by the clock (the nodes' own times are in their states).
    m_passWallMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_passStart).count();
    m_passEnded = true;
    ++m_resultsTaken;
    if (m_timing) m_canvas->refreshNodes();
    if (m_stopRequested) {
        m_stopRequested = false;
        m_stopped = true;
        for (const Node& n : m_graph.nodes())
            if (NodeState* s = m_graph.state(n.id); s && s->dirty) s->stopped = true;
    } else if (!m_stopped && m_graph.anyDirty())
        startWorker();  // the graph changed while it was computing: what is dirty now
    refreshUi();
    if (ranToEnd) emit passFinished();  // card NODEDRAG
    if (!m_busy) emit passDone();  // card 41D
}

bool NodeEditorWindow::pauseComputing()
{
    if (m_inMainRun) return false;
    if (!m_busy && !m_threadRunning) return true;
    m_cancel = true;
    m_pausing = true;
    while (m_threadRunning) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
    if (m_worker.joinable()) m_worker.join();
    m_pausing = false;
    m_busy = false;
    schedule();  // what is still dirty starts again on the next turn
    return true;
}

void NodeEditorWindow::pauseAllComputing()
{
    for (NodeEditorWindow* e : editorList()) e->pauseComputing();
}

void NodeEditorWindow::shutdownWorker()
{
    m_cancel = true;
    m_pausing = true;
    while (m_threadRunning) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
    if (m_worker.joinable()) m_worker.join();
    m_busy = false;
}

void NodeEditorWindow::refreshUi()
{
    m_progress->setValue(m_busy ? std::max(1, int(1000 * m_workProgress.load())) : 0);
    unsigned states = 0;
    for (const Node& n : m_graph.nodes())
        if (const NodeState* s = m_graph.state(n.id)) states += s->revision;
    if (states != m_shownStates || computingNode() != m_shownWorkNode) {
        m_shownStates = states;
        m_shownWorkNode = computingNode();
        refreshInnerStates();
        m_canvas->refreshNodes();
        const std::vector<NodeId> sel = selectedNodes();
        m_inspector->show(sel.size() == 1 ? sel[0] : 0, false);
        refreshAttributeTable();  // card 43A
        if (m_hooks.previewChanged) m_hooks.previewChanged();
    }
    refreshActions();
    if (m_busy) {
        if (!m_uiTimer->isActive()) m_uiTimer->start(50);  // the progress bar moves while it computes
        m_status->setText(qtr("Computing… %1%", int(100 * m_workProgress.load())));
    } else if (m_stopped) {
        int left = 0;
        for (const Node& n : m_graph.nodes())
            if (const NodeState* s = m_graph.state(n.id); s && s->dirty) ++left;
        m_status->setText(qtr("Stopped: %1 nodes not computed. Change something, or press Recompute, to go on.", left));
    } else if (!m_graph.anyDirty()) {
        physicsAfterCompute(this);  // batch 23 card B: a playing Live Solver steps again next frame
        int failed = 0;
        for (const Node& n : m_graph.nodes())
            if (const NodeState* s = m_graph.state(n.id); s && !s->error.empty()) ++failed;
        m_status->setText(failed ? qtr("%1 nodes, %2 failed", int(m_graph.nodes().size()), failed)
                                 : qtr("%1 nodes, all computed", int(m_graph.nodes().size())));
    }
    refreshTimingStatus();
    refreshProblemsButton();  // card 40J
    if (findShown()) runFind();
}

void NodeEditorWindow::refreshActions()
{
    m_undoAct->setEnabled(m_undo.canUndo());
    m_undoAct->setToolTip(m_undo.canUndo() ? qtr("Undo %1", QString::fromStdString(m_undo.undoName())) : qtr("Undo"));
    m_redoAct->setEnabled(m_undo.canRedo());
    m_stopAct->setEnabled(computing());
}

bool NodeEditorWindow::previewShown() const { return m_previewAct->isChecked() && !m_closedByUser; }

bool NodeEditorWindow::previewSelectedOnly() const { return m_previewSelectedAct && m_previewSelectedAct->isChecked(); }

void NodeEditorWindow::setPreviewSelectedOnly(bool on)
{
    if (m_previewSelectedAct) m_previewSelectedAct->setChecked(on);  // toggled: kept and the viewports drawn again
}

std::vector<NodeId> NodeEditorWindow::previewedNodes() const
{
    std::vector<NodeId> out;
    if (!previewShown()) return out;
    const Graph& g = graph();
    std::vector<NodeId> sel;
    if (previewSelectedOnly()) {
        sel = selectedNodes();
        std::sort(sel.begin(), sel.end());
    }
    for (const Node& n : g.nodes()) {
        if (!n.preview || !g.state(n.id)) continue;
        if (previewSelectedOnly() && !std::binary_search(sel.begin(), sel.end(), n.id)) continue;
        out.push_back(n.id);
    }
    return out;
}

// ---------------------------------------------------------------- card 40I: timing

QString NodeEditorWindow::timeText(double ms)
{
    if (ms >= 1000) return qtr("%1 s", QString::number(ms / 1000, 'f', ms >= 10000 ? 1 : 2));
    return qtr("%1 ms", QString::number(ms, 'f', ms >= 10 ? 0 : ms >= 1 ? 1 : 2));
}

void NodeEditorWindow::setTimingShown(bool on)
{
    m_timing = on;
    QSettings().setValue(QStringLiteral("nodeEditor/timing"), on);
    if (m_timingButton && m_timingButton->defaultAction()) {
        const QSignalBlocker b(m_timingButton->defaultAction());
        m_timingButton->defaultAction()->setChecked(on);
    }
    m_canvas->refreshNodes();
    refreshTimingStatus();
}

void NodeEditorWindow::setTimingThreshold(double ms)
{
    m_timingThreshold = std::max(0.0, ms);
    QSettings().setValue(QStringLiteral("nodeEditor/timingThreshold"), m_timingThreshold);
    m_canvas->refreshNodes();
}

bool NodeEditorWindow::freshTop(NodeId id) const
{
    const NodeState* s = m_graph.state(id);
    if (!s || s->dirty || s->revision == 0) return false;
    const auto it = m_passRevisions.find(id);
    return it == m_passRevisions.end() || it->second != s->revision;  // a node added since the pass began was computed after
}

double NodeEditorWindow::graphMs() const
{
    TimingCache& c = m_timingCache;
    if (c.valid && c.revision == m_graph.revision() && c.data == m_graph.dataRevision() && c.pass == m_passCount && c.results == m_resultsTaken)
        return c.graphMs;
    c = TimingCache{};
    c.valid = true;
    c.revision = m_graph.revision();
    c.data = m_graph.dataRevision();
    c.pass = m_passCount;
    c.results = m_resultsTaken;
    for (const Node& n : m_graph.nodes())
        if (const NodeState* s = m_graph.state(n.id); s && s->revision) c.graphMs += std::max(0.0, s->ms);
    return c.graphMs;
}

NodeEditorWindow::NodeTiming NodeEditorWindow::nodeTiming(NodeId id) const
{
    NodeTiming t;
    const NodeState* s = graph().state(id);
    if (!s || (s->revision == 0 && s->ms <= 0)) return t;
    t.known = true;
    t.ms = std::max(0.0, s->ms);  // a subnet's: the time of everything inside it (all its runs)
    t.container = s->inner != nullptr;
    t.fresh = !s->dirty && (m_levels.empty() ? freshTop(id) : freshTop(m_levels.front().node));
    const double total = graphMs();
    t.share = total > 0 ? std::clamp(t.ms / total, 0.0, 1.0) : 0;
    return t;
}

NodeEditorWindow::Profile NodeEditorWindow::profile(size_t top) const
{
    Profile p;
    p.graphMs = graphMs();
    p.computing = m_busy;
    p.wallMs = m_passEnded ? m_passWallMs
                           : std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_passStart).count();
    if (m_passCount == 0) p.wallMs = 0;
    std::vector<NodeId> path;
    QStringList where;
    std::function<void(const Graph&, bool, bool)> visit = [&](const Graph& g, bool topLevel, bool freshAbove) {
        for (const Node& n : g.nodes()) {
            const NodeState* s = g.state(n.id);
            if (!s || (s->revision == 0 && s->ms <= 0)) continue;
            const bool fresh = topLevel ? freshTop(n.id) : freshAbove;
            if (topLevel && fresh) p.passMs += std::max(0.0, s->ms);
            const NodeKind* k = g.kindOf(n.id);
            const std::string own = subnetTitle(n);
            if (s->inner && !s->inner->nodes().empty()) {  // a subnet: its inside is listed, not itself
                path.push_back(n.id);
                where << (own.empty() ? (k ? kindTitle(*k) : QString::fromStdString(n.kind)) : QString::fromStdString(own));
                visit(*s->inner, false, fresh);
                path.pop_back();
                where.removeLast();
                continue;
            }
            ProfileRow r;
            r.path = path;
            r.id = n.id;
            r.kind = n.kind;
            r.name = !own.empty() ? QString::fromStdString(own) : k ? QString::fromStdString(k->name) : QString::fromStdString(n.kind);
            r.shown = !own.empty() ? QString::fromStdString(own) : k ? kindTitle(*k) : QString::fromStdString(n.kind);
            r.where = where.join(QStringLiteral(" / "));
            r.ms = std::max(0.0, s->ms);
            r.share = p.graphMs > 0 ? std::clamp(r.ms / p.graphMs, 0.0, 1.0) : 0;
            for (const Data& d : s->outputs) r.items = std::max(r.items, d.size());
            for (const Tree& t : s->trees) r.items = std::max(r.items, t.count());
            r.fresh = fresh;
            ++p.nodes;
            if (fresh) ++p.passNodes;
            p.rows.push_back(std::move(r));
        }
    };
    visit(m_graph, true, false);
    p.any = !p.rows.empty();
    std::stable_sort(p.rows.begin(), p.rows.end(), [](const ProfileRow& a, const ProfileRow& b) { return a.ms > b.ms; });
    if (top && p.rows.size() > top) p.rows.resize(top);
    return p;
}

QString NodeEditorWindow::timingSummary() const
{
    const Profile p = profile(0);
    if (!p.any) return {};
    if (p.computing) return qtr("Computing… so far %1 nodes took %2", p.passNodes, timeText(p.passMs));
    const ProfileRow* slow = nullptr;
    for (const ProfileRow& r : p.rows)
        if (r.fresh) {
            slow = &r;
            break;
        }
    if (!slow) return qtr("This pass: no node computed (times from earlier passes)");
    return qtr("This pass: %1 nodes took %2, slowest %3 (%4)", p.passNodes, timeText(p.passMs), slow->shown, timeText(slow->ms));
}

void NodeEditorWindow::refreshTimingStatus()
{
    if (!m_timingStatus) return;
    const QString text = m_timing ? timingSummary() : QString();
    m_timingStatus->setVisible(!text.isEmpty());
    if (text.isEmpty()) return;
    m_timingStatus->setText(text);
    const Profile p = profile(1);
    m_timingStatus->setToolTip(qtr("Select and show the slowest node. Nodes %1, by the clock %2: a big difference is time spent "
                                   "between nodes (the evaluator), not in them",
                                   timeText(p.passMs), timeText(p.wallMs)));
}

bool NodeEditorWindow::goToNode(const std::vector<NodeId>& path, NodeId id)
{
    // The levels the editor is in already are kept when they lead there.
    size_t keep = 0;
    while (keep < m_levels.size() && keep < path.size() && m_levels[keep].node == path[keep]) ++keep;
    if (keep < m_levels.size()) exitSubnet(int(m_levels.size() - keep));
    for (size_t i = keep; i < path.size(); ++i)
        if (!enterSubnet(path[i])) return false;
    if (!graph().node(id)) return false;
    m_canvas->selectNodes({id});
    m_canvas->frameSelection();
    selectionChanged();
    return true;
}

bool NodeEditorWindow::goToSlowest()
{
    const Profile p = profile(0);
    for (const ProfileRow& r : p.rows)
        if (r.fresh) return goToNode(r.path, r.id);
    return !p.rows.empty() && goToNode(p.rows.front().path, p.rows.front().id);
}

void NodeEditorWindow::fillTimingMenu()
{
    m_timingMenu->clear();
    const Profile p = profile(20);
    if (p.rows.empty()) m_timingMenu->addAction(qtr("No times yet: nothing computed"))->setEnabled(false);
    else {
        m_timingMenu->addSection(qtr("Slowest nodes (time · share · results)"));
        for (const ProfileRow& r : p.rows) {
            QString text = qtr("%1 — %2 · %3% · %4", r.shown, timeText(r.ms),
                               QString::number(100 * r.share, 'f', r.share < 0.1 ? 1 : 0), int(r.items));
            if (!r.where.isEmpty()) text += qtr(" — in %1", r.where);
            if (!r.fresh) text += qtr(" (earlier pass)");
            QAction* a = m_timingMenu->addAction(text, this, [this, path = r.path, id = r.id] { goToNode(path, id); });
            a->setData(qint64(r.id));
        }
    }
    m_timingMenu->addSeparator();
    QMenu* from = m_timingMenu->addMenu(qtr("Mark nodes from"));
    from->setObjectName(QStringLiteral("nodeTimingThreshold"));
    for (double ms : {0.0, 0.1, 1.0, 10.0, 100.0, 1000.0}) {
        QAction* a = from->addAction(ms == 0 ? qtr("Every node") : timeText(ms), this, [this, ms] { setTimingThreshold(ms); });
        a->setCheckable(true);
        a->setChecked(std::abs(ms - m_timingThreshold) < 1e-9);
    }
}

// ---------------------------------------------------------------- card 40J: find, problems

QString NodeEditorWindow::nodeShown(const Graph& g, const Node& n) const
{
    const std::string own = nodeOwnTitle(n, g.kindOf(n.id));  // card 77H: its own title first
    if (!own.empty()) return QString::fromStdString(own);
    if (const std::string name = n.prop("name"); !name.empty()) return QString::fromStdString(name);
    const NodeKind* k = g.kindOf(n.id);
    return k ? kindTitle(*k) : QString::fromStdString(n.kind);
}

void NodeEditorWindow::visitGraphs(bool parse, const std::function<void(const Graph&, const std::vector<NodeId>&, const QStringList&)>& f) const
{
    std::vector<NodeId> path;
    QStringList where;
    std::function<void(const Graph&)> rec = [&](const Graph& g) {
        f(g, path, where);
        for (const Node& n : g.nodes()) {
            if (!(isSubnetNode(n) || isAssetKey(n.kind))) continue;
            std::shared_ptr<const Graph> inner;
            if (const NodeState* s = g.state(n.id); s && s->inner && !s->inner->nodes().empty()) inner = s->inner;
            else if (parse) {
                auto read = std::make_shared<Graph>();
                if (innerGraphOf(g, n.id, *read)) inner = read;
            }
            if (!inner || path.size() > 32) continue;
            path.push_back(n.id);
            where << nodeShown(g, n);
            rec(*inner);
            path.pop_back();
            where.removeLast();
        }
    };
    rec(m_graph);
}

std::shared_ptr<const Graph> NodeEditorWindow::graphAt(const std::vector<NodeId>& path) const
{
    std::shared_ptr<const Graph> g(std::shared_ptr<const Graph>{}, &m_graph);  // the top graph: not owned
    for (NodeId id : path) {
        const Node* n = g->node(id);
        if (!n || !(isSubnetNode(*n) || isAssetKey(n->kind))) return nullptr;
        if (const NodeState* s = g->state(id); s && s->inner && !s->inner->nodes().empty()) {
            g = s->inner;
            continue;
        }
        auto read = std::make_shared<Graph>();
        if (!innerGraphOf(*g, id, *read)) return nullptr;
        g = read;
    }
    return g;
}

std::vector<NodeEditorWindow::FoundNode> NodeEditorWindow::findNodes(const QString& query, size_t limit) const
{
    std::vector<FoundNode> out;
    const QStringList words = query.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty()) return out;
    std::unordered_map<const NodeKind*, QString> kindText;  // the kind's names and key, both languages (asked once a kind)
    bool full = false;
    visitGraphs(true, [&](const Graph& g, const std::vector<NodeId>& path, const QStringList& where) {
        for (const Node& n : g.nodes()) {
            if (full) return;
            const NodeKind* k = g.kindOf(n.id);
            QString text = QString::number(qint64(n.id)) + QStringLiteral(" #") + QString::number(qint64(n.id)) + u' ' +
                           QString::fromStdString(n.kind) + u' ' + nodeShown(g, n);
            if (k) {
                auto it = kindText.find(k);
                if (it == kindText.end()) it = kindText.emplace(k, kindSearchText(*k)).first;
                text += u' ' + it->second;
            }
            if (const std::string name = n.prop("name"); !name.empty()) text += u' ' + QString::fromStdString(name);
            for (const auto& [port, data] : n.values) text += u' ' + inputText(data);
            bool all = true;
            for (const QString& w : words)
                if (!text.contains(w, Qt::CaseInsensitive)) {
                    all = false;
                    break;
                }
            if (!all) continue;
            FoundNode f;
            f.path = path;
            f.id = n.id;
            f.kind = n.kind;
            const std::string own = subnetTitle(n).empty() ? n.prop("name") : subnetTitle(n);
            f.name = !own.empty() ? QString::fromStdString(own) : k ? QString::fromStdString(k->name) : QString::fromStdString(n.kind);
            f.shown = nodeShown(g, n);
            f.where = where.join(QStringLiteral(" / "));
            out.push_back(std::move(f));
            if (limit && out.size() >= limit) full = true;
        }
    });
    return out;
}

std::vector<NodeEditorWindow::Problem> NodeEditorWindow::problems(bool notes) const
{
    std::vector<Problem> out;
    std::vector<NodeId> path;
    QStringList where;
    auto troubled = [](const NodeState* s) { return s && (!s->error.empty() || !s->warnings.empty()); };
    std::function<void(const Graph&)> rec = [&](const Graph& g) {
        for (const NodeId id : g.order()) {
            const Node* n = g.node(id);
            const NodeState* s = g.state(id);
            if (!n || !s) continue;
            if (s->inner && !s->inner->nodes().empty() && path.size() < 32) {  // the inside first: the subnet's trouble is from it
                path.push_back(id);
                where << nodeShown(g, *n);
                rec(*s->inner);
                path.pop_back();
                where.removeLast();
            }
            const int level = !s->error.empty() ? 2 : !s->warnings.empty() ? 1 : notes && !s->notes.empty() ? 0 : -1;
            if (level < 0) continue;
            Problem p;
            p.level = level;
            p.node.path = path;
            p.node.id = id;
            p.node.kind = n->kind;
            const NodeKind* k = g.kindOf(id);
            const std::string own = subnetTitle(*n).empty() ? n->prop("name") : subnetTitle(*n);
            p.node.name = !own.empty() ? QString::fromStdString(own) : k ? QString::fromStdString(k->name) : QString::fromStdString(n->kind);
            p.node.shown = nodeShown(g, *n);
            p.node.where = where.join(QStringLiteral(" / "));
            if (!s->error.empty()) p.reasons << QString::fromStdString(s->error);
            for (const std::string& w : s->warnings) p.reasons << QString::fromStdString(w);
            if (level == 0)
                for (const std::string& w : s->notes) p.reasons << QString::fromStdString(w);
            std::set<NodeId> seen;
            for (const Link& l : g.linksIntoNode(id))
                if (seen.insert(l.from).second) p.upstream.push_back(l.from);
            // Everything upstream, for the nodes with trouble of their own (the ones to fix first).
            std::vector<NodeId> todo = p.upstream;
            std::set<NodeId> visited(todo.begin(), todo.end());
            while (!todo.empty()) {
                const NodeId u = todo.back();
                todo.pop_back();
                if (troubled(g.state(u))) p.upstreamProblems.push_back(u);
                for (const Link& l : g.linksIntoNode(u))
                    if (visited.insert(l.from).second) todo.push_back(l.from);
            }
            std::sort(p.upstreamProblems.begin(), p.upstreamProblems.end());
            out.push_back(std::move(p));
        }
    };
    rec(m_graph);
    return out;
}

NodeEditorWindow::ProblemCount NodeEditorWindow::problemCount() const
{
    ProblemCount c;
    std::function<void(const Graph&, int)> rec = [&](const Graph& g, int depth) {
        for (const Node& n : g.nodes()) {
            const NodeState* s = g.state(n.id);
            if (!s) continue;
            if (!s->error.empty()) ++c.errors;
            else if (!s->warnings.empty()) ++c.warnings;
            else if (!s->notes.empty()) ++c.notes;
            if (s->inner && depth < 32) rec(*s->inner, depth + 1);
        }
    };
    rec(m_graph, 0);
    return c;
}

std::vector<NodeId> NodeEditorWindow::levelPath() const
{
    std::vector<NodeId> p;
    for (const Level& l : m_levels) p.push_back(l.node);
    return p;
}

bool NodeEditorWindow::goToLevel(const std::vector<NodeId>& path)
{
    size_t keep = 0;
    while (keep < m_levels.size() && keep < path.size() && m_levels[keep].node == path[keep]) ++keep;
    if (keep < m_levels.size()) exitSubnet(int(m_levels.size() - keep));
    for (size_t i = keep; i < path.size(); ++i)
        if (!enterSubnet(path[i])) return false;
    return true;
}

bool NodeEditorWindow::goToFound(const FoundNode& f, bool frame)
{
    if (!goToLevel(f.path) || !graph().node(f.id)) return false;
    m_canvas->selectNodes({f.id});
    if (frame) m_canvas->frameSelection();
    else {
        // Centred, at a zoom where it can be read (a view zoomed far out comes in to 80 %).
        if (m_canvas->transform().m11() < 0.5) {
            m_canvas->resetTransform();
            m_canvas->scale(0.8, 0.8);
        }
        if (NodeItem* it = m_canvas->item(f.id)) m_canvas->centerOn(it);
    }
    selectionChanged();
    return true;
}

bool NodeEditorWindow::findShown() const { return m_findBar && !m_findBar->isHidden(); }

void NodeEditorWindow::placeFindBar()
{
    m_findBar->adjustSize();
    m_findBar->move(std::max(8, (m_canvas->viewport()->width() - m_findBar->width()) / 2), 8);
}

void NodeEditorWindow::showFind(const QString& text)
{
    raise();
    activateWindow();
    if (!findShown()) {
        m_findFrom.valid = true;
        m_findFrom.path = levelPath();
        m_findFrom.transform = m_canvas->transform();
        m_findFrom.centre = m_canvas->viewCentre();
        m_findFrom.selection = selectedNodes();
        m_findBar->show();
        m_findBar->raise();
        placeFindBar();
        m_findQuery.clear();
        m_findRevision = ~0u;
    }
    if (!text.isNull()) m_findEdit->setText(text);
    m_findEdit->setFocus();
    m_findEdit->selectAll();
    runFind();
}

void NodeEditorWindow::closeFind(bool restoreView)
{
    if (!m_findBar) return;
    m_findBar->hide();
    m_found.clear();
    m_foundAt = -1;
    m_findQuery.clear();
    m_canvas->setFindHits(std::nullopt);
    if (restoreView && m_findFrom.valid) {
        goToLevel(m_findFrom.path);
        m_canvas->setTransform(m_findFrom.transform);
        m_canvas->centerOn(m_findFrom.centre);
        m_canvas->selectNodes(m_findFrom.selection);
        selectionChanged();
    }
    m_findFrom.valid = false;
    m_canvas->setFocus();
}

void NodeEditorWindow::runFind()
{
    if (!findShown()) return;
    const QString q = m_findEdit->text().trimmed();
    // Looked for again only when the words or the graph changed (results coming in do not change what matches).
    if (q == m_findQuery && m_graph.revision() == m_findRevision) return showFindHits();
    const FoundNode was = m_foundAt >= 0 && m_foundAt < int(m_found.size()) ? m_found[size_t(m_foundAt)] : FoundNode{};
    m_findQuery = q;
    m_findRevision = m_graph.revision();
    m_found = q.isEmpty() ? std::vector<FoundNode>{} : findNodes(q, 5000);
    m_foundAt = -1;
    for (size_t i = 0; i < m_found.size(); ++i)
        if (was.id && m_found[i].id == was.id && m_found[i].path == was.path) m_foundAt = int(i);
    showFindHits();
}

void NodeEditorWindow::showFindHits()
{
    if (m_findQuery.isEmpty()) {
        m_findCount->clear();
        m_findCount->setToolTip({});
        m_canvas->setFindHits(std::nullopt);
        return;
    }
    const std::vector<NodeId> here = levelPath();
    std::unordered_set<NodeId> hits;
    for (const FoundNode& f : m_found) {
        if (f.path.size() < here.size() || !std::equal(here.begin(), here.end(), f.path.begin())) continue;
        hits.insert(f.path.size() == here.size() ? f.id : f.path[here.size()]);  // a subnet with a match inside stands out too
    }
    NodeId current = 0;
    QString text;
    if (m_foundAt >= 0 && m_foundAt < int(m_found.size())) {
        const FoundNode& f = m_found[size_t(m_foundAt)];
        if (f.path == here) current = f.id;
        text = qtr("%1 of %2", m_foundAt + 1, int(m_found.size()));
        if (!f.where.isEmpty()) text += qtr(" — in %1", f.where);
    } else text = m_found.empty() ? qtr("Not found") : qtr("%1 found", int(m_found.size()));
    int inside = 0;
    for (const FoundNode& f : m_found)
        if (f.path != here) ++inside;
    m_findCount->setText(text);
    m_findCount->setToolTip(inside ? qtr("%1 of them in other subnets (Enter goes there)", inside) : QString());
    placeFindBar();
    m_canvas->setFindHits(std::move(hits), current);
}

bool NodeEditorWindow::findStep(bool back)
{
    if (!findShown()) return false;
    runFind();
    const int n = int(m_found.size());
    if (!n) return false;
    if (m_foundAt < 0) m_foundAt = back ? n - 1 : 0;
    else m_foundAt = (m_foundAt + (back ? n - 1 : 1)) % n;
    const bool ok = goToFound(m_found[size_t(m_foundAt)], false);
    showFindHits();
    m_findEdit->setFocus();
    return ok;
}

bool NodeEditorWindow::stepProblem(bool back)
{
    const std::vector<Problem> list = problems(false);
    if (list.empty()) {
        m_status->setText(qtr("No errors or warnings"));
        return false;
    }
    const int n = int(list.size());
    int at = -1;
    for (int i = 0; i < n; ++i)
        if (list[size_t(i)].node.id == m_problemId && list[size_t(i)].node.path == m_problemPath) at = i;
    at = at < 0 ? (back ? n - 1 : 0) : (at + (back ? n - 1 : 1)) % n;
    const Problem& p = list[size_t(at)];
    m_problemPath = p.node.path;
    m_problemId = p.node.id;
    const bool ok = goToFound(p.node, false);
    m_status->setText(qtr("Problem %1 of %2: %3: %4", at + 1, n, p.node.shown, p.reasons.value(0)));
    return ok;
}

namespace {

// The Problems button's picture: a red badge with the errors and an orange one with the warnings (grey 0: none).
QIcon problemBadges(int errors, int warnings)
{
    const qreal dpr = 2;
    QPixmap pm(QSize(46, 18) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(11);
    p.setFont(f);
    auto badge = [&](double x, int count, const QColor& c) {
        const QString t = count > 99 ? QStringLiteral("99+") : QString::number(count);
        const double w = std::max(18.0, QFontMetricsF(f).horizontalAdvance(t) + 9);
        const QRectF r(x, 1, w, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(r, 8, 8);
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, t);
        return x + w + 3;
    };
    double end = 0;  // where the last badge ends (+3): the picture is cut there, so it sits right against the button's text
    if (!errors && !warnings) end = badge(0, 0, QColor(150, 156, 166));
    else {
        if (errors) end = badge(end, errors, NodeEditorWindow::nodeProblemColour(2));
        if (warnings) end = badge(end, warnings, NodeEditorWindow::nodeProblemColour(1));
    }
    p.end();
    const int used = std::min(pm.width(), int(std::ceil((end - 3) * dpr)));
    QPixmap cut = pm.copy(0, 0, used, pm.height());
    cut.setDevicePixelRatio(dpr);
    return QIcon(cut);
}

}  // namespace

QColor NodeEditorWindow::nodeProblemColour(int level)
{
    return level >= 2 ? QColor(206, 52, 46) : level == 1 ? QColor(232, 132, 24) : QColor(120, 140, 170);
}

void NodeEditorWindow::refreshProblemsButton()
{
    if (!m_problemsButton) return;
    const ProblemCount c = problemCount();
    const QString key = QStringLiteral("%1/%2/%3").arg(c.errors).arg(c.warnings).arg(c.notes);
    if (m_problemsButton->property("dnCounts").toString() == key) return;
    m_problemsButton->setProperty("dnCounts", key);
    m_problemsButton->setProperty("dnErrors", c.errors);
    m_problemsButton->setProperty("dnWarnings", c.warnings);
    m_problemsButton->setProperty("dnNotes", c.notes);
    m_problemsBadge->setPixmap(problemBadges(c.errors, c.warnings).pixmap(QSize(46, 18), devicePixelRatioF()));
    QAction* act = m_problemsButton->defaultAction();
    act->setToolTip(qtr("%1 failed, %2 with warnings, %3 with notes (inside subnets too). Click: the next error or warning "
                        "(F8; Shift+F8 the previous), upstream first. The arrow lists them all",
                        c.errors, c.warnings, c.notes));
    m_problemsBadge->setToolTip(act->toolTip());
}

void NodeEditorWindow::fillProblemsMenu()
{
    m_problemsMenu->clear();
    const std::vector<Problem> list = problems(true);
    if (list.empty()) {
        m_problemsMenu->addAction(qtr("No problems"))->setEnabled(false);
        return;
    }
    m_problemsMenu->addSection(qtr("Upstream first: fix the first one first (F8 / Shift+F8 step through them)"));
    int shown = 0;
    for (const Problem& p : list) {
        if (++shown > 200) {
            m_problemsMenu->addAction(qtr("… and %1 more", int(list.size()) - 200))->setEnabled(false);
            break;
        }
        QString reason = p.reasons.value(0);
        if (reason.size() > 90) reason = reason.left(88) + QStringLiteral("…");
        if (p.reasons.size() > 1) reason += qtr(" (+%1 more)", int(p.reasons.size()) - 1);
        QString text = QStringLiteral("%1 — %2").arg(p.node.shown, reason);
        if (!p.node.where.isEmpty()) text += qtr(" — in %1", p.node.where);
        QPixmap dot(12, 12);
        dot.fill(Qt::transparent);
        {
            QPainter dp(&dot);
            dp.setRenderHint(QPainter::Antialiasing);
            dp.setPen(Qt::NoPen);
            dp.setBrush(nodeProblemColour(p.level));
            dp.drawEllipse(QRectF(1, 1, 10, 10));
        }
        QAction* a = m_problemsMenu->addAction(QIcon(dot), text, this, [this, f = p.node] {
            m_problemPath = f.path;
            m_problemId = f.id;
            goToFound(f, false);
        });
        a->setData(qint64(p.node.id));
        a->setToolTip(p.reasons.join(QStringLiteral("\n")));
    }
    m_problemsMenu->setToolTipsVisible(true);
}

// ---------------------------------------------------------------- subnets (batch 23)

void NodeEditorWindow::commitLevels()
{
    for (size_t i = m_levels.size(); i-- > 0;) {
        Level& l = m_levels[i];
        if (l.readOnly) continue;
        const bool data = l.graph->dataRevision() != l.committed;
        setInnerGraph(levelParent(i), l.node, *l.graph, data);
        l.committed = l.graph->dataRevision();
    }
}

void NodeEditorWindow::reloadLevels()
{
    std::vector<NodeId> path;
    for (const Level& l : m_levels) path.push_back(l.node);
    m_levels.clear();
    for (NodeId id : path) {
        Graph& parent = graph();
        const Node* n = parent.node(id);
        if (!n || !(isSubnetNode(*n) || isAssetKey(n->kind))) break;
        Level l;
        l.node = id;
        l.readOnly = !isSubnetNode(*n) || viewReadOnly();
        l.graph = std::make_unique<Graph>();
        if (!innerGraphOf(parent, id, *l.graph)) break;
        l.committed = l.graph->dataRevision();
        m_levels.push_back(std::move(l));
    }
    refreshInnerStates();
    viewChanged(m_levels.size() != path.size());
}

void NodeEditorWindow::refreshInnerStates()
{
    for (size_t i = 0; i < m_levels.size(); ++i) {
        const NodeState* s = levelParent(i).state(m_levels[i].node);
        if (s && s->inner && !s->dirty) m_levels[i].graph->adoptStates(*s->inner);
    }
}

bool NodeEditorWindow::enterSubnet(NodeId id)
{
    Graph& parent = graph();
    const Node* n = parent.node(id);
    if (!n || !(isSubnetNode(*n) || isAssetKey(n->kind))) return false;
    Level l;
    l.node = id;
    l.readOnly = !isSubnetNode(*n) || viewReadOnly();
    l.graph = std::make_unique<Graph>();
    std::string why;
    if (!innerGraphOf(parent, id, *l.graph, &why)) {
        say(qtr("Cannot go inside: %1", QString::fromStdString(why)));
        return false;
    }
    l.committed = l.graph->dataRevision();
    m_levels.push_back(std::move(l));
    refreshInnerStates();
    viewChanged();
    say(m_levels.back().readOnly ? qtr("Inside %1 (a saved node: read only; Unlock it to change it). U goes up.", subnetPath().last())
                                 : qtr("Inside %1. U, or the bar above, goes up.", subnetPath().last()));
    return true;
}

void NodeEditorWindow::exitSubnet(int levels)
{
    if (m_levels.empty() || levels <= 0) return;
    const NodeId back = m_levels[size_t(std::max(0, int(m_levels.size()) - levels))].node;
    commitLevels();
    while (levels-- > 0 && !m_levels.empty()) m_levels.pop_back();
    viewChanged();
    m_canvas->selectNodes({back});
    selectionChanged();
}

QStringList NodeEditorWindow::subnetPath() const
{
    QStringList out{qtr("Graph")};
    const Graph* g = &m_graph;
    for (const Level& l : m_levels) {
        const Node* n = g->node(l.node);
        const NodeKind* k = n ? findKind(n->kind) : nullptr;
        QString t = n ? QString::fromStdString(subnetTitle(*n)) : QString();
        if (t.isEmpty() && k) t = kindTitle(*k);
        out << t;
        g = l.graph.get();
    }
    return out;
}

void NodeEditorWindow::viewChanged(bool fit)
{
    m_canvas->resetItems();
    m_canvas->sync();
    if (fit) m_canvas->fitAll();
    rebuildCrumbs();
    m_inspector->show(0, true);
    if (m_hooks.previewChanged) m_hooks.previewChanged();
}

void NodeEditorWindow::rebuildCrumbs()
{
    auto* layout = static_cast<QHBoxLayout*>(m_crumbs->layout());
    while (QLayoutItem* it = layout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    const QStringList path = subnetPath();
    for (int i = 0; i < path.size(); ++i) {
        if (i > 0) layout->addWidget(new QLabel(QStringLiteral("›"), m_crumbs));
        auto* b = new QToolButton(m_crumbs);
        b->setText(path[i]);
        b->setAutoRaise(true);
        b->setObjectName(QStringLiteral("crumb%1").arg(i));
        b->setEnabled(i < path.size() - 1);
        QFont f = b->font();
        f.setBold(i == path.size() - 1);
        b->setFont(f);
        const int up = int(path.size()) - 1 - i;
        connect(b, &QToolButton::clicked, this, [this, up] { exitSubnet(up); });
        layout->addWidget(b);
    }
    if (viewReadOnly()) {
        auto* ro = new QLabel(qtr("read only: a saved node"), m_crumbs);
        ro->setStyleSheet(QStringLiteral("color: #a06000;"));
        layout->addWidget(ro);
    }
    layout->addStretch();
    if (!m_levels.empty()) {
        auto* up = new QToolButton(m_crumbs);
        up->setText(qtr("Up"));
        up->setObjectName(QStringLiteral("crumbUp"));
        up->setToolTip(qtr("Back to the graph around this subnet (U)"));
        connect(up, &QToolButton::clicked, this, [this] { exitSubnet(1); });
        layout->addWidget(up);
    }
}

NodeId NodeEditorWindow::makeSubnet(std::vector<NodeId> ids, const QString& name)
{
    if (ids.empty()) ids = selectedNodes();
    if (ids.empty()) {
        say(qtr("Select the nodes to put in a subnet."));
        return 0;
    }
    NodeId id = 0;
    std::string why;
    edit(qtr("Make Subnet"), [&] { id = dn::nodes::makeSubnet(graph(), ids, (name.isEmpty() ? qtr("Subnet") : name).toStdString(), &why); });
    if (!id) {
        say(QString::fromStdString(why));
        return 0;
    }
    const NodeKind* k = graph().kindOf(id);
    selectNodes({id});
    say(qtr("Made a subnet of %1 nodes, %2 inputs and %3 outputs. Double-click it to go inside.", int(ids.size()),
            k ? int(k->inputs.size()) : 0, k ? int(k->outputs.size()) : 0));
    return id;
}

std::vector<NodeId> NodeEditorWindow::explodeSubnet(NodeId id)
{
    if (!id) {
        const std::vector<NodeId> sel = selectedNodes();
        for (NodeId s : sel)
            if (const Node* n = graph().node(s); n && (isSubnetNode(*n) || isAssetKey(n->kind))) id = s;
    }
    std::vector<NodeId> added;
    std::string why;
    const Node* n = graph().node(id);
    if (!n || !isSubnetNode(*n)) {
        say(n && isAssetKey(n->kind) ? qtr("This is a saved node: unlock it first, then explode it.") : qtr("Select a subnet to explode."));
        return added;
    }
    edit(qtr("Explode Subnet"), [&] { added = dn::nodes::explodeSubnet(graph(), id, &why); });
    if (!why.empty()) say(QString::fromStdString(why));
    selectNodes(added);
    return added;
}

bool NodeEditorWindow::renameSubnetPort(NodeId id, bool output, const QString& from, const QString& to)
{
    Graph trial = graph();
    std::string why;
    if (!dn::nodes::renameSubnetPort(trial, id, output, from.toStdString(), to.toStdString(), &why)) {
        say(QString::fromStdString(why));
        return false;
    }
    return edit(qtr("Rename Port"), [&] { dn::nodes::renameSubnetPort(graph(), id, output, from.toStdString(), to.toStdString()); });
}

bool NodeEditorWindow::renameSubnet(NodeId id, const QString& name)
{
    const Node* n = graph().node(id);
    if (!n || !isSubnetNode(*n) || name.trimmed().isEmpty()) return false;
    if (n->prop("name") == name.trimmed().toStdString()) return true;
    const bool ok = edit(qtr("Rename Subnet"), [&] { graph().setProp(id, "name", name.trimmed().toStdString(), false); });
    rebuildCrumbs();
    return ok;
}

bool NodeEditorWindow::renameNode(NodeId id, const QString& title)
{
    const Node* n = graph().node(id);
    if (!n) return false;
    if (isSubnetNode(*n)) return renameSubnet(id, title);
    if (isSubnetIo(*n)) return renameSubnetIo(id, title);
    const std::string t = title.trimmed().toStdString();
    if (n->prop("title") == t) return true;
    return edit(qtr("Rename Node"), [&] { graph().setProp(id, "title", t, false); });
}

bool NodeEditorWindow::renameSubnetIo(NodeId id, const QString& name)
{
    const Node* n = graph().node(id);
    const std::string to = name.trimmed().toStdString();
    if (!n || !isSubnetIo(*n) || to.empty()) return false;
    const std::string from = n->prop("name");
    if (from == to) return true;
    for (const Node& o : graph().nodes())
        if (o.id != id && o.kind == n->kind && o.prop("name") == to) {
            say(qtr("There is already a port called \"%1\".", name.trimmed()));
            return false;
        }
    const bool output = n->kind == kSubnetOutput;
    return edit(qtr("Rename Port"), [&] {
        graph().setProp(id, "name", to, false);
        if (!m_levels.empty()) levelParent(m_levels.size() - 1).renamePort(m_levels.back().node, output, from, to);
    });
}

bool NodeEditorWindow::setSubnetIoType(NodeId id, Type type)
{
    const Node* n = graph().node(id);
    if (!n || !isSubnetIo(*n)) return false;
    return edit(qtr("Port Type"), [&] { graph().setProp(id, "type", typeName(type), true); });
}

QString NodeEditorWindow::saveAsAsset(NodeId id, const AssetInfo& info, bool useHere, QString* error)
{
    std::string why;
    auto asset = assetFromSubnet(graph(), id, &why);
    if (!asset) {
        if (error) *error = QString::fromStdString(why);
        return {};
    }
    if (!info.name.trimmed().isEmpty()) asset->name = info.name.trimmed().toStdString();
    asset->category = info.category.trimmed().toStdString();
    asset->description = info.description.trimmed().toStdString();
    asset->colour = info.colour;
    asset->version = std::max(1, info.version);
    {  // card 44F: the parameters, checked against the inside
        Graph inner;
        readGraph(asset->graph, inner);
        std::vector<AssetParam> params = info.params;
        if (!info.paramsGiven) {
            params = asset->params;  // a saved node saved again keeps its own
            const Node* n = graph().node(id);
            if (const std::string origin = n ? n->prop("asset.from") : std::string(); params.empty() && !origin.empty())
                if (const auto from = assetOf(origin.substr(0, origin.rfind(" v"))))  // unlocked: the ones it had, while their nodes are inside
                    for (const AssetParam& p : from->params)
                        if (const NodeKind* k = inner.kindOf(p.node); k && k->input(p.port) && inner.linksInto(p.node, p.port).empty()) params.push_back(p);
        }
        if (!resolveAssetParams(inner, asset->ports, params, &why)) {
            if (error) *error = QString::fromStdString(why);
            return {};
        }
        asset->params = std::move(params);
    }
    if (!pauseComputing()) {
        if (error) *error = qtr("A node is computing: wait, or press Stop.");
        return {};
    }
    pauseAllComputing();
    const std::string key = saveAsset(userNodesFolder().toStdString(), *asset, &why);
    if (key.empty()) {
        if (error) *error = QString::fromStdString(why);
        return {};
    }
    reloadNodePacks();  // the library and NodePluginList list it; every editor's nodes of the kind follow
    if (useHere) edit(qtr("Save as My Node"), [&] { useAsset(graph(), id, key); });
    if (m_library) m_library->refresh();
    const auto saved = assetOf(key);
    say(qtr("Saved %1 (version %2) in My Nodes: %3", QString::fromStdString(asset->name), saved ? saved->version : 1, userNodesFolder()));
    return QString::fromStdString(key);
}

bool NodeEditorWindow::unlockAsset(NodeId id)
{
    Graph trial = graph();
    std::string why;
    if (!dn::nodes::unlockAsset(trial, id, &why)) {
        say(QString::fromStdString(why));
        return false;
    }
    const bool ok = edit(qtr("Unlock"), [&] { dn::nodes::unlockAsset(graph(), id); });
    if (ok) say(qtr("Unlocked: this node is now a subnet of its own; changing it does not change the saved node or its other uses."));
    return ok;
}

void NodeEditorWindow::userKindsChanged()
{
    std::vector<std::string> keys;
    for (const NodePack& p : nodePacks())
        for (const std::string& k : p.kinds) keys.push_back(k);
    for (const std::string& k : keys) refreshKindUsers(m_graph, k);
    for (Level& l : m_levels)
        for (const std::string& k : keys) refreshKindUsers(*l.graph, k);
    if (m_busy && m_graph.dataRevision() != m_workStamp) m_cancel = true;
    m_canvas->sync();
    m_canvas->refreshNodes();
    schedule();
}

void NodeEditorWindow::userKindsChangedEverywhere()
{
    for (NodeEditorWindow* e : editorList()) e->userKindsChanged();
}

// ---------------------------------------------------------------- card 40M: view bookmarks

const NodeEditorWindow::Bookmark& NodeEditorWindow::bookmark(int slot) const
{
    static const Bookmark none;
    return slot >= 1 && slot <= kBookmarks ? m_bookmarks[size_t(slot - 1)] : none;
}

bool NodeEditorWindow::setBookmark(int slot)
{
    if (slot < 1 || slot > kBookmarks) return false;
    Bookmark& b = m_bookmarks[size_t(slot - 1)];
    b.set = true;
    b.path = levelPath();
    b.centre = m_canvas->viewCentre();
    b.zoom = m_canvas->transform().m11();
    // Kept with the graph in the document (not a step of the undo).
    if (m_hooks.graphChanged && !m_graph.nodes().empty()) m_hooks.graphChanged(graphText(0));
    say(qtr("View %1 kept (press %1 to come back to it)", slot));
    return true;
}

bool NodeEditorWindow::goToBookmark(int slot)
{
    const Bookmark& b = bookmark(slot);
    if (!b.set) {
        say(qtr("No view kept under %1 (Cmd+%1 keeps the view)", slot));
        return false;
    }
    const std::vector<NodeId> path = b.path;
    const QPointF centre = b.centre;
    const double zoom = b.zoom;
    if (!goToLevel(path)) {
        say(qtr("View %1 was inside a subnet that is no longer there", slot));
        return false;
    }
    m_canvas->resetTransform();
    m_canvas->scale(zoom, zoom);
    m_canvas->centerOn(centre);
    say(qtr("View %1", slot));
    return true;
}

std::string NodeEditorWindow::graphText(int indent) const
{
    std::string text = writeGraph(m_graph, indent);
    QJsonArray marks;
    for (int i = 0; i < kBookmarks; ++i) {
        const Bookmark& b = m_bookmarks[size_t(i)];
        if (!b.set) continue;
        QJsonArray path;
        for (NodeId id : b.path) path.append(qint64(id));
        marks.append(QJsonObject{{"slot", i + 1}, {"path", path}, {"x", b.centre.x()}, {"y", b.centre.y()}, {"zoom", b.zoom}});
    }
    if (marks.isEmpty()) return text;  // nothing written when there are none
    // A field of the graph's own text beside "nodes" and "links" (the reader passes over fields it does not know).
    const size_t end = text.rfind('}');
    if (end == std::string::npos) return text;
    const std::string field = ",\"bookmarks\":" + QJsonDocument(marks).toJson(QJsonDocument::Compact).toStdString();
    text.insert(end, indent > 0 ? field + "\n" : field);
    return text;
}

void NodeEditorWindow::readBookmarks(const std::string& json)
{
    m_bookmarks = {};
    if (json.find("\"bookmarks\"") == std::string::npos) return;
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString(json));
    for (const QJsonValue& v : d.object().value(QStringLiteral("bookmarks")).toArray()) {
        const QJsonObject o = v.toObject();
        const int slot = o.value(QStringLiteral("slot")).toInt();
        if (slot < 1 || slot > kBookmarks) continue;
        Bookmark& b = m_bookmarks[size_t(slot - 1)];
        b.set = true;
        b.path.clear();
        for (const QJsonValue& id : o.value(QStringLiteral("path")).toArray()) b.path.push_back(NodeId(id.toInteger()));
        b.centre = QPointF(o.value(QStringLiteral("x")).toDouble(), o.value(QStringLiteral("y")).toDouble());
        b.zoom = std::clamp(o.value(QStringLiteral("zoom")).toDouble(1), 0.02, 20.0);
    }
}

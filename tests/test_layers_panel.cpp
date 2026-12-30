// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Layers panel (docs/commands/layers_panel.md, section 5): what clicking does, shown in the list.
#include <QApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QTimer>
#include <QLineEdit>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <execinfo.h>
#include <unistd.h>
#include <string>

#include "AnnotationStylesPanel.h"
#include "BlocksPanel.h"
#include "core/AnnotationStyles.h"
#include "core/Dimension.h"
#include "LayersPanel.h"
#include "core/LayerNames.h"
#include <QMenu>
#include "LayerStatesDialog.h"
#include "SelectionFilterPanel.h"
#include "core/Blocks.h"
#include "core/SelectionFilter.h"
#include "NamedViewsPanel.h"
#include <QListWidget>
#include "PropertiesPanel.h"
#include <QComboBox>
#include <QToolButton>
#include <QAbstractButton>
#include <QShortcut>
#include <QVBoxLayout>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <QCheckBox>
#include <QSlider>
#include "SubDPanel.h"
#include "CommandHistoryWindow.h"
#include "core/CommandRunner.h"
#include <QClipboard>
#include <QFile>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QPushButton>
#include "DisplayPanel.h"
#include "core/Gumball.h"
#include "core/SubDModes.h"
#include "core/SubDView.h"
#include "NamedPanels.h"     // card panels_named
#include "WindowLayouts.h"   // card panels_named
#include <QDoubleSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include "core/NamedItems.h"
#include "timing.h"  // card 56A: ownTempFolder

void settingsPagesChecks(int& checks, int& failed);  // card document_settings
void viewsWindowsPanelsChecks(int& checks, int& failed);  // batch 19, views_windows card
void scriptingPanelsChecks(int& checks, int& failed);  // batch 20, scripting_extensions card
void pluginManagerChecks(int& checks, int& failed);  // batch 23, plugins card
void mcpConfigChecks(int& checks, int& failed);
void aboutProvChecks(int& checks, int& failed);  // card PROV: Help > About Sophicfire
void statusBarFitChecks(int& checks, int& failed);  // card 77S: the status bar in a narrower window
void pickModeChecks(int& checks, int& failed);  // card 77R: the status bar's pick mode switch
void aiRenderChecks(int& checks, int& failed);  // docs/commands/ai_render.md: templates and prompts  // docs/commands/mcp.md: adding DNURBS to a client's settings
void analysisWindowChecks(int& checks, int& failed);  // card 41F: the Analysis window
void archLauncherChecks(int& checks, int& failed);  // card 45H: the Architecture window
void formStyleWindowChecks(int& checks, int& failed);  // card 61D: the Form language window
void archStyleWindowChecks(int& checks, int& failed);  // card 65A: the Architectural style window
void jewelryStyleWindowChecks(int& checks, int& failed);  // card 66A: the Jewelry window
void vehicleWindowChecks(int& checks, int& failed);  // card 67E: the Vehicle window
void imageTo3DWindowChecks(int& checks, int& failed);  // card I3D: the Image to 3D window
void archStyleWindow65cChecks(int& checks, int& failed);  // card 65C: its "Mass: Keep / Regroup by style"
void archStyleWindow65fChecks(int& checks, int& failed);  // card 65F: its Mix, Work, Strength and Save as my style
void nodeWedgeChecks(int& checks, int& failed);  // card 44E, the Wedge window
void nodeEditorChecks(int& checks, int& failed);       // batch 21, nodes card
void nodeCanvasLodChecks(int& checks, int& failed);  // card 40H
void nodeImageChecks(int& checks, int& failed);  // card NODEIMG
void nodeTimingChecks(int& checks, int& failed);  // card 40I
void nodeDragChecks(int& checks, int& failed);  // card NODEDRAG
void nodePreviewWarmChecks(int& checks, int& failed);  // card NODEOPT
void nodeAiChecks(int& checks, int& failed);  // card NODEAI
void nodeFindChecks(int& checks, int& failed);  // card 40J
void nodeExplainChecks(int& checks, int& failed);  // card 40E
void nodeWatchChecks(int& checks, int& failed);  // card 40K
void nodeAttributeTableChecks(int& checks, int& failed);  // card 43A
void nodePreviewFreezeChecks(int& checks, int& failed);  // card 40L
void nodeChoicesChecks(int& checks, int& failed);  // 2026-11-29: inputs with choices; closing hides results
void nodeWiresChecks(int& checks, int& failed);  // card 40M
void nodeHandlesChecks(int& checks, int& failed);  // card 44D
void nodePointPickChecks(int& checks, int& failed);  // card NPICK
void nodeParams44fChecks(int& checks, int& failed);  // card 44F
int nodeCanvasBench(const char* file);  // card 40B: DNURBS_CANVAS_BENCH (tests/panel/test_node_canvas_bench_40b.cpp)
void gemPropertiesChecks(int& checks, int& failed);  // batch 18, jewelry card
void modifiersPanelChecks(int& checks, int& failed);  // card 62A
void patternPanelChecks(int& checks, int& failed);  // card 63A
void adjustLastPanelChecks(int& checks, int& failed);  // card 71C
void genSliderPanelChecks(int& checks, int& failed);  // card GENSLIDER
void drawCutPanelChecks(int& checks, int& failed);  // card DCUT-3
void cutterListChecks(int& checks, int& failed);  // card DCUT-LIST
void tilePickerChecks(int& checks, int& failed);  // card TILE-LIB
void historyActionsChecks(int& checks, int& failed);  // card 71D
void growthPanelChecks(int& checks, int& failed);  // batch 18, differential_growth card
void materialsPanelChecks(int& checks, int& failed);  // card THREE-MAT2
void traceryPanelChecks(int& checks, int& failed);  // the Tracery panel (tracery.md section 19)
void renderShowPanelChecks(int& checks, int& failed);  // card THREE-SHOW
void presentationBoardChecks(int& checks, int& failed);  // card SHOW-BOARD
void sdfRegionPanelChecks(int& checks, int& failed);  // card SDFR-2
void foldedShellPanelChecks(int& checks, int& failed);  // batch 18, folded_shell card
void generativePanelChecks(int& checks, int& failed);  // docs/commands/equal_distance.md (tests/panel/test_generative_panel.cpp)
void assetLibraryPanelChecks(int& checks, int& failed);  // card 71E
void nodeUiWindowChecks(int& checks, int& failed);  // card 72A
void uiPlacementChecks(int& checks, int& failed);  // UI placement card (docs/commands/ui_placement.md)
void exploreWindowChecks(int& checks, int& failed);  // card 72C

namespace {
int failed = 0, checks = 0;
void check(bool ok, const char* what, int line)
{
    ++checks;
    if (!ok) {
        ++failed;
        std::printf("  FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

// The row showing layer `i` (searching sublayers too).
QTreeWidgetItem* row(QTreeWidget* t, int i)
{
    QTreeWidgetItemIterator it(t);
    for (; *it; ++it)
        if ((*it)->data(LayersPanel::Name, Qt::UserRole).toInt() == i) return *it;
    return nullptr;
}
}  // namespace

// Card 41A: this process's own scratch folder (removed at exit). Several worktrees run these tests on one machine at
// once; a fixed file in the shared temp folder (the layers panel's choices, the history, the layouts) and the shared
// QSettings domain let one run change what another was in the middle of checking (seen: a third panel reading the
// columns another process had just hidden). Each run now has its own files and its own settings.
static QString testScratch(const QString& name)
{
    static QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("dnurbs_panel_tests_XXXXXX")));
    return dir.filePath(name);
}

// Card 41A: a crash says where it was (a rare one under load left only "Segmentation fault"), then dies as before.
static void crashed(int sig)
{
    void* frames[64];
    const int n = backtrace(frames, 64);
    const char head[] = "\n---- dnurbs_panel_tests crashed; backtrace:\n";
    (void)!write(2, head, sizeof(head) - 1);
    backtrace_symbols_fd(frames, n, 2);
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

int main(int argc, char** argv)
{
    std::signal(SIGSEGV, crashed);
    std::signal(SIGBUS, crashed);
    std::signal(SIGABRT, crashed);
    // Card 56A: a temporary folder of this run's own (two runs side by side cleared each other's fixed folders).
    struct OwnTmp {
        std::filesystem::path p = testing::ownTempFolder();
        ~OwnTmp() { testing::removeOwnTempFolder(p); }
    } ownTmp;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    // Card 41A: settings of this run only (an ini in its scratch folder), not the shared native domain.
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, testScratch(QStringLiteral("settings")));
    if (const char* bench = std::getenv("DNURBS_CANVAS_BENCH"); bench && *bench) return nodeCanvasBench(bench);  // card 40B
    if (const char* only = std::getenv("DNURBS_PANEL_GENSLIDER"); only && *only) {  // card GENSLIDER: the generator sliders alone
        int checks = 0, failed = 0;
        genSliderPanelChecks(checks, failed);
        std::printf("%s genslider (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_NODEOPT"); only && *only) {  // card NODEOPT: the editor's computing and previews alone
        int checks = 0, failed = 0;
        nodeDragChecks(checks, failed);
        nodePreviewWarmChecks(checks, failed);
        nodePreviewFreezeChecks(checks, failed);
        std::printf("%s node_computing (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_77R"); only && *only) {  // card 77R: the pick mode switch alone
        int checks = 0, failed = 0;
        pickModeChecks(checks, failed);
        std::printf("%s pick_mode (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_77S"); only && *only) {  // card 77S: the status bar's fitting alone
        int checks = 0, failed = 0;
        statusBarFitChecks(checks, failed);
        std::printf("%s status_bar_fit (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_PROV"); only && *only) {  // card PROV: the About window alone
        int checks = 0, failed = 0;
        aboutProvChecks(checks, failed);
        std::printf("%s about_prov (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_41F"); only && *only) {  // card 41F: the Analysis window alone
        int checks = 0, failed = 0;
        analysisWindowChecks(checks, failed);
        std::printf("%s analysis_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_45H"); only && *only) {  // card 45H: the Architecture window alone
        int checks = 0, failed = 0;
        archLauncherChecks(checks, failed);
        std::printf("%s arch_launcher (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_72A"); only && *only) {  // card 72A: a node graph's own window alone
        int checks = 0, failed = 0;
        nodeUiWindowChecks(checks, failed);
        std::printf("%s node_ui_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_UI_PLACEMENT"); only && *only) {  // the UI placement card alone
        int checks = 0, failed = 0;
        uiPlacementChecks(checks, failed);
        std::printf("%s ui_placement (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_71E"); only && *only) {  // card 71E: the Asset Library alone
        int checks = 0, failed = 0;
        assetLibraryPanelChecks(checks, failed);
        std::printf("%s asset_library (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_72C"); only && *only) {  // card 72C: the Explore window alone
        int checks = 0, failed = 0;
        exploreWindowChecks(checks, failed);
        std::printf("%s explore_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_65F"); only && *only) {  // card 65F: the window's tuning alone
        int checks = 0, failed = 0;
        archStyleWindow65fChecks(checks, failed);
        std::printf("%s arch_style_window_65f (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_65C"); only && *only) {  // card 65C: the window's Keep / Regroup alone
        int checks = 0, failed = 0;
        archStyleWindow65cChecks(checks, failed);
        std::printf("%s arch_style_window_65c (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_I3D"); only && *only) {  // card I3D: the Image to 3D window alone
        int checks = 0, failed = 0;
        imageTo3DWindowChecks(checks, failed);
        std::printf("%s image_to_3d_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_67E"); only && *only) {  // card 67E: the Vehicle window alone
        int checks = 0, failed = 0;
        vehicleWindowChecks(checks, failed);
        std::printf("%s vehicle_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_66A"); only && *only) {  // card 66A: the Jewelry window alone
        int checks = 0, failed = 0;
        jewelryStyleWindowChecks(checks, failed);
        std::printf("%s jewelry_style_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_65A"); only && *only) {  // card 65A: the Architectural style window alone
        int checks = 0, failed = 0;
        archStyleWindowChecks(checks, failed);
        std::printf("%s arch_style_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_61D"); only && *only) {  // card 61D: the Form language window alone
        int checks = 0, failed = 0;
        formStyleWindowChecks(checks, failed);
        std::printf("%s form_style_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_43A"); only && *only) {  // card 43A: the attribute table alone
        int checks = 0, failed = 0;
        nodeAttributeTableChecks(checks, failed);
        std::printf("%s attribute_table (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_44F"); only && *only) {  // card 44F: saved node parameters, template, dots alone
        int checks = 0, failed = 0;
        nodeParams44fChecks(checks, failed);
        std::printf("%s node_params_44f (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_NPICK"); only && *only) {  // card NPICK: the Pick Points pick mode alone
        int checks = 0, failed = 0;
        nodePointPickChecks(checks, failed);
        std::printf("%s node_point_pick (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_44D"); only && *only) {  // card 44D: the node handles alone
        int checks = 0, failed = 0;
        nodeHandlesChecks(checks, failed);
        std::printf("%s node_handles (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    if (const char* only = std::getenv("DNURBS_PANEL_44E"); only && *only) {  // card 44E: the Wedge window alone
        int checks = 0, failed = 0;
        nodeWedgeChecks(checks, failed);
        std::printf("%s wedge_window (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
        return failed ? 1 : 0;
    }
    dn::Document doc;
    QString said;
    LayersPanel panel(doc, [&](const QString& s) { said += s + "\n"; });
    doc.setChangedCallback([&] { panel.refresh(); });
    QTreeWidget* t = panel.tree();

    // The model's layers, the current one ticked.
    CHECK(t->topLevelItemCount() == 6);
    CHECK(row(t, 0)->text(LayersPanel::Name) == "Default" && row(t, 0)->text(LayersPanel::Current) == "✓");

    // Off and on again; the current layer cannot be turned off.
    panel.clicked(2, LayersPanel::On);
    CHECK(!doc.layers()[2].visible && !row(t, 2)->data(LayersPanel::On, Qt::UserRole).toBool());
    panel.clicked(0, LayersPanel::On);
    CHECK(doc.layers()[0].visible && said.contains("current"));
    doc.undo();
    CHECK(doc.layers()[2].visible && row(t, 2)->data(LayersPanel::On, Qt::UserRole).toBool());

    // Locked; made current (in bold, ticked, and the old one not).
    panel.clicked(3, LayersPanel::Lock);
    CHECK(doc.layers()[3].locked && row(t, 3)->data(LayersPanel::Lock, Qt::UserRole).toBool());
    panel.clicked(4, LayersPanel::Current);
    CHECK(doc.currentLayer() == 4 && row(t, 4)->text(LayersPanel::Current) == "✓" && row(t, 0)->text(LayersPanel::Current).isEmpty());

    // Renamed in the list; a name another layer has is refused and the old one shown again.
    row(t, 1)->setText(LayersPanel::Name, "Walls");
    CHECK(doc.layers()[1].name == "Walls");
    said.clear();
    row(t, 1)->setText(LayersPanel::Name, "Layer 02");
    CHECK(doc.layers()[1].name == "Walls" && row(t, 1)->text(LayersPanel::Name) == "Walls" && said.contains("name"));
    doc.undo();
    CHECK(doc.layers()[1].name == "Layer 01" && row(t, 1)->text(LayersPanel::Name) == "Layer 01");

    // New layer: at the end, current. Deleting it (not current any more) and a layer with objects.
    panel.newLayer();
    CHECK(t->topLevelItemCount() == 7 && row(t, 6)->text(LayersPanel::Name) == "Layer 06" && doc.currentLayer() == 6);
    panel.clicked(0, LayersPanel::Current);
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), 5);
    said.clear();
    panel.deleteLayer(5);
    CHECK(doc.layers().size() == 7 && said.contains("1 object"));
    panel.deleteLayer(6);
    CHECK(doc.layers().size() == 6 && t->topLevelItemCount() == 6);

    // Sublayers sit under their parent; a parent off greys its sublayers.
    dn::Layer parent{"Building", ON_Color(90, 90, 90)}, child{"Glass", ON_Color(0, 150, 160)};
    const int p = doc.addLayer(parent);
    child.parent = p;
    const int c = doc.addLayer(child);
    CHECK(row(t, c)->parent() == row(t, p));
    panel.clicked(p, LayersPanel::On);
    CHECK(!doc.layerShown(c) && row(t, c)->foreground(LayersPanel::Name).color() == QColor(150, 150, 150));

    // Search: matching rows (and the parents of matching rows) only.
    panel.findChild<QLineEdit*>()->setText("glass");
    CHECK(!row(t, c)->isHidden() && !row(t, p)->isHidden() && row(t, 0)->isHidden());
    panel.findChild<QLineEdit*>()->setText("");
    CHECK(!row(t, 0)->isHidden());

    // The linetype column (docs/commands/linetypes.md): its menu shows each linetype at full size, with its name;
    // choosing Dashed gives the layer Dashed.
    {
        bool shown = false;
        QTimer::singleShot(0, [&] {
            QWidget* menu = QApplication::activePopupWidget();
            shown = menu != nullptr;
            if (!menu) return;
            if (const char* png = std::getenv("DN_MENU_PNG")) menu->grab().save(QString::fromUtf8(png));
            for (QLabel* l : menu->findChildren<QLabel*>())
                if (l->text() == "Dashed") {
                    QMouseEvent up(QEvent::MouseButtonRelease, QPointF(2, 2), QPointF(2, 2), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(l->parentWidget(), &up);
                    return;
                }
            menu->close();
        });
        panel.clicked(0, LayersPanel::Linetype);
        CHECK(shown);
        const int lt = doc.layers()[0].linetype;
        CHECK(lt >= 0 && doc.linetypes()[size_t(lt)].Name() == ON_wString(L"Dashed"));
        CHECK(row(t, 0)->toolTip(LayersPanel::Linetype).startsWith("Dashed"));
    }

    // The Properties panel (docs/commands/properties_panel.md).
    {
        PropertiesPanel props(doc, [&](const QString& s) { said += s + "\n"; });
        doc.setChangedCallback([&] {
            panel.refresh();
            props.refresh();
        });
        // 8: nothing selected.
        doc.clearSelection();
        CHECK(props.typeText() == "No objects selected" && !props.nameField()->isEnabled());
        // 1: a line: a curve on Default, ByLayer, its length.
        const auto line = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(30, 40, 0)), 0);
        doc.setSelection({line});
        CHECK(props.typeText() == "Curve" && props.colorButton()->text() == "ByLayer" && props.linetypeButton()->text() == "ByLayer");
        CHECK(props.geometryText().contains("Length: 50.000"));
        CHECK(props.layerBox()->currentData().toInt() == 0);
        // 2: a box: a solid of six faces.
        ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),   ON_3dPoint(10, 0, 0),  ON_3dPoint(10, 10, 0),  ON_3dPoint(0, 10, 0),
                           ON_3dPoint(0, 0, 10),  ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        const auto box = doc.add(*b, 0);
        doc.setSelection({box});
        CHECK(props.typeText() == "Solid" && props.geometryText().contains("Faces: 6"));
        // 3, 4, 5, 6: name, layer, colour, linetype; each one undo step.
        doc.setSelection({line});
        props.setName("door-01");
        CHECK(doc.find(line)->name == "door-01" && props.nameField()->text() == "door-01");
        props.setLayer(2);
        CHECK(doc.find(line)->layer == 2);
        props.setColor(ON_Color(255, 0, 0));
        CHECK(doc.find(line)->color == ON_Color(255, 0, 0) && props.colorButton()->text() == "255, 0, 0");
        props.setLinetype(doc.linetypeIndex(L"Dashed"));
        CHECK(props.linetypeButton()->text() == "Dashed");
        doc.undo();
        CHECK(doc.find(line)->linetype == -1);
        doc.undo();
        CHECK(doc.find(line)->color == ON_Color::UnsetColor);
        // 7: two objects on different layers: "(varies)"; choosing a layer moves both.
        doc.setSelection({line, box});
        CHECK(props.layerBox()->currentText() == "(varies)" && props.typeText().startsWith("2 objects"));
        props.setLayer(1);
        CHECK(doc.find(line)->layer == 1 && doc.find(box)->layer == 1 && props.layerBox()->currentData().toInt() == 1);
        // Card 58F: each kind counted in its own words, singular or plural ("4 objects (4 other object)" before).
        CHECK(props.typeText() == "2 objects (1 curve, 1 solid)");
        CHECK(kindCount("Block instance", 4) == "4 block instances" && kindCount("Block instance", 1) == "1 block instance");
        CHECK(kindCount("Mesh", 2) == "2 meshes" && kindCount("Other object", 3) == "3 other objects");
    }

    {
        // docs/commands/named_views.md, rows 4 and 5: the Named Views panel (double click, Update, Rename, Delete) and
        // the Named CPlanes panel (double click, Import), with a stand-in for the active viewport.
        dn::Document nd;
        ON_3dmView now;
        now.m_vp.SetProjection(ON::perspective_view);
        now.m_vp.SetCameraLocation(ON_3dPoint(10, 0, 0));
        now.m_vp.SetCameraDirection(-ON_3dVector::XAxis);
        now.m_vp.SetCameraUp(ON_3dVector::ZAxis);
        now.m_vp.SetFrustum(-1, 1, -1, 1, 1, 100);
        ON_3dmView restored;
        ON_Plane plane = ON_xy_plane;
        int imports = 0;
        NamedViewsPanel::Hooks h;
        h.currentView = [&](const std::string&, ON_3dmView& v, std::vector<unsigned char>& png) {
            v = now;
            png = {1, 2, 3};
            return true;
        };
        h.restoreView = [&](const ON_3dmView& v) { restored = v; };
        h.currentCPlane = [&] { return plane; };
        h.restoreCPlane = [&](const ON_Plane& p) { plane = p; };
        h.import = [&] { ++imports; };
        NamedViewsPanel views(nd, NamedViewsPanel::Kind::Views, h), planes(nd, NamedViewsPanel::Kind::CPlanes, h);
        nd.setChangedCallback([&] {
            views.refresh();
            planes.refresh();
        });
        dn::NamedView a;
        a.name = "A";
        a.view = now;
        a.view.m_vp.ChangeViewportId(ON_CreateId());
        dn::NamedView b = a;
        b.name = "B";
        b.view.m_vp.SetCameraLocation(ON_3dPoint(0, 10, 0));
        b.view.m_vp.SetCameraDirection(-ON_3dVector::YAxis);
        nd.setNamedViews({a, b});
        CHECK(views.list()->count() == 2 && views.list()->item(1)->text() == "B" && !views.list()->item(0)->icon().isNull());
        // Double click: restored in the viewport.
        emit views.list()->itemDoubleClicked(views.list()->item(1));
        CHECK(restored.m_vp.CameraLocation().DistanceTo(ON_3dPoint(0, 10, 0)) < 1e-9);
        // Update: B takes the viewport's view (and its id stays); one undo step.
        now.m_vp.SetCameraLocation(ON_3dPoint(0, 0, 50));
        now.m_vp.SetCameraDirection(-ON_3dVector::ZAxis);
        now.m_vp.SetCameraUp(ON_3dVector::YAxis);
        views.update(1);
        CHECK(nd.namedViews()[1].name == "B" && nd.namedViews()[1].view.m_vp.CameraLocation().DistanceTo(ON_3dPoint(0, 0, 50)) < 1e-9 &&
              nd.namedViews()[1].view.m_vp.ViewportId() == b.view.m_vp.ViewportId() && nd.namedViews()[1].thumbnail.size() == 3);
        CHECK(nd.undo() && nd.namedViews()[1].view.m_vp.CameraLocation().DistanceTo(ON_3dPoint(0, 10, 0)) < 1e-9);
        // Rename (typed into the row), refusing a name in use; Delete.
        views.list()->item(1)->setText("Garden");
        CHECK(nd.namedViews()[1].name == "Garden" && views.list()->item(1)->text() == "Garden");
        views.list()->item(1)->setText("a");
        CHECK(nd.namedViews()[1].name == "Garden" && views.list()->item(1)->text() == "Garden");
        views.remove(0);
        CHECK(nd.namedViews().size() == 1 && views.list()->count() == 1 && views.list()->item(0)->text() == "Garden");
        CHECK(nd.undo() && views.list()->count() == 2);
        // Named CPlanes: double click restores; Import asks the window (the command).
        nd.saveCPlane("wall", ON_Plane(ON_3dPoint(1, 2, 3), ON_3dVector::XAxis));
        planes.refresh();
        CHECK(planes.list()->count() == 1 && planes.list()->item(0)->text() == "wall");
        emit planes.list()->itemDoubleClicked(planes.list()->item(0));
        CHECK(plane.origin.DistanceTo(ON_3dPoint(1, 2, 3)) < 1e-9 && (plane.zaxis - ON_3dVector::XAxis).Length() < 1e-9);
        plane = ON_xy_plane;
        planes.update(0);
        CHECK((nd.namedCPlanes()[0].second.zaxis - ON_3dVector::ZAxis).Length() < 1e-9);
        CHECK(planes.rename(0, "floor") && nd.namedCPlanes()[0].first == "floor");
        QToolButton* import = nullptr;
        for (QToolButton* b2 : planes.findChildren<QToolButton*>())
            if (b2->text() == "Import") import = b2;
        CHECK(import);
        if (import) import->click();
        CHECK(imports == 1);
        nd.setChangedCallback({});
    }

    // The Blocks panel (docs/commands/blocks.md, BlockManager): names, counts, rename, delete, insert, select.
    {
        dn::Document bd;
        dn::BlockDefinition b;
        b.id = ON_CreateId();
        b.name = "Chair";
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 1, 1));
        b.members = {m};
        bd.setBlock(b);
        for (int i = 0; i < 3; ++i) dn::addInstance(bd, b.id, ON_Xform::TranslationTransformation(i, 0, 0));
        QStringList ran;
        QString told;
        BlocksPanel::Hooks h;
        h.run = [&](const QString& c, const QString& a) { ran << (c + " " + a); };
        h.say = [&](const QString& s) { told += s; };
        h.askName = [](const QString&) { return QStringLiteral("Stool"); };
        h.confirmDelete = [](const QString&, int n) { return n == 3; };
        BlocksPanel bp(bd, h);
        CHECK(bp.rowCount() == 1 && bp.rowName(0) == "Chair" && bp.rowCountText(0) == "3");
        CHECK(!BlocksPanel::thumbnail(bd, b.id, 40).isNull());
        bp.selectRow(0);
        bp.insertChosen();
        bp.selectInstances();
        bp.editChosen();
        CHECK(ran.size() == 3 && ran[0] == "Insert Chair" && ran[1] == "BlockInstances \"Chair\"" && ran[2].startsWith("BlockEdit"));
        bp.renameChosen();
        CHECK(bd.blocks()[0].name == "Stool" && bp.rowName(0) == "Stool" && bd.canUndo());
        bp.deleteChosen();
        CHECK(bd.blocks().empty() && bd.objects().empty() && bp.rowCount() == 0 && told.contains("deleted"));
        CHECK(bd.undo() && bd.blocks().size() == 1 && bd.objects().size() == 3);
    }
    // The selection filter's panel (docs/commands/select_more.md): ticks follow the filter, a click changes it.
    {
        unsigned filter = dn::kFilterAll;
        SelectionFilterPanel fp([&] { return filter; }, [&](unsigned f) { filter = f; });
        CHECK(fp.isOn("Curves") && fp.isOn("Blocks") && fp.isOn("ClippingPlanes"));
        CHECK(fp.toggle("Curves") && !(filter & dn::SelectCurves) && !fp.isOn("Curves"));
        filter = dn::kFilterAll;
        fp.refresh();
        CHECK(fp.isOn("Curves"));
    }

    // The Annotation Styles panel (docs/commands/annotation_styles.md).
    {
        dn::Document doc;
        QStringList said;
        AnnotationStylesPanel::Hooks hooks;
        hooks.say = [&](const QString& l) { said << l; };
        AnnotationStylesPanel panel(doc, hooks);
        CHECK(panel.rowCount() == 3 && panel.rowText(0).startsWith(QStringLiteral("✓")) && panel.rowText(0).contains(QStringLiteral("Millimeters Decimal")));
        // A copy, chosen, made current: the tick moves.
        panel.duplicateChosen();
        doc.setChangedCallback([&] { panel.refresh(); });
        panel.refresh();
        CHECK(panel.rowCount() == 4 && panel.rowText(panel.chosenRow()).contains(QStringLiteral("Millimeters Decimal 2")));
        panel.makeChosenCurrent();
        CHECK(panel.rowText(panel.chosenRow()).startsWith(QStringLiteral("✓")) && !panel.rowText(0).startsWith(QStringLiteral("✓")));
        // Row 1: text height 5 and one decimal place in the panel; a dimension made then shows them.
        CHECK(panel.setField(QStringLiteral("textHeight"), 5.0) && panel.setField(QStringLiteral("decimals"), 1));
        auto dim = dn::makeLinearDimension(dn::DimKind::Horizontal, ON_xy_plane, ON_3dPoint(0, 0, 0), ON_3dPoint(12.34, 0, 0), ON_3dPoint(5, 4, 0));
        const dn::ObjectId id = doc.add(*dim);
        const auto* d = ON_DimLinear::Cast(doc.find(id)->geometry.get());
        dn::DimDrawing dr = dn::anyDimensionDrawing(*d, doc.effectiveDimStyle(*d));
        CHECK(std::abs(dr.textHeight - 5) < 1e-12 && dr.text == "12.3");
        // Row 2: arrows made dots in the panel: the dimension follows; one undo each change.
        CHECK(panel.setField(QStringLiteral("arrow1"), QStringLiteral("Dot")));
        dr = dn::anyDimensionDrawing(*d, doc.effectiveDimStyle(*d));
        CHECK(!dr.arrowKinds.empty() && dr.arrowKinds[0] == int(ON_Arrowhead::arrow_type::Dot));
        CHECK(doc.undo());
        dr = dn::anyDimensionDrawing(*d, doc.effectiveDimStyle(*d));
        CHECK(!dr.arrowKinds.empty() && dr.arrowKinds[0] == int(ON_Arrowhead::arrow_type::SolidTriangle));
        CHECK(panel.field(QStringLiteral("arrow1")).toString() == QStringLiteral("Solid triangle"));
        // Prefix and suffix.
        CHECK(panel.setField(QStringLiteral("suffix"), QStringLiteral(" mm")));
        dr = dn::anyDimensionDrawing(*d, doc.effectiveDimStyle(*d));
        CHECK(dr.text == "12.3 mm");
        // A dimension's own settings: counted for the selection, put back by Reset.
        std::unique_ptr<ON_Geometry> g(static_cast<ON_Geometry*>(d->Duplicate()));
        ON_Annotation::Cast(g.get())->SetTextHeight(&doc.dimStyle(d->DimensionStyleId()), 9);
        doc.replace(id, *g);
        doc.setSelection({id});
        panel.refresh();
        CHECK(panel.ownSettingsCount() == 1);
        panel.resetSelected();
        CHECK(panel.ownSettingsCount() == 0);
        d = ON_DimLinear::Cast(doc.find(id)->geometry.get());
        CHECK(std::abs(doc.effectiveDimStyle(*d).TextHeight() - 5) < 1e-12);
        // A style in use is not deleted; an unused one is.
        panel.deleteChosen();
        CHECK(panel.rowCount() == 4 && !said.isEmpty());
        panel.chooseRow(2);
        panel.deleteChosen();
        CHECK(panel.rowCount() == 3);
        doc.setChangedCallback({});
    }

    {
        // The SubD panel (docs/commands/subd_panel_display.md): its buttons run commands by name, its display controls
        // set the SubD display, its values are the commands' remembered options.
        dn::setSubDView(dn::SubDView{});
        QStringList ran;
        int mode = 0;
        unsigned handles = dn::GumballAllHandles;
        double snap = 0;
        int viewChanges = 0;
        SubDPanel::Hooks h;
        h.run = [&](const QString& c, const QString& a) {
            ran << (a.isEmpty() ? c : c + u' ' + a);
            if (c == u"SubDModeVertex") mode = 1;
        };
        h.mode = [&] { return mode; };
        h.handles = [&] { return handles; };
        h.setHandles = [&](unsigned b) { handles = b; };
        h.rotateSnap = [&] { return snap; };
        h.setRotateSnap = [&](double d) { snap = d; };
        h.setView = [&](const dn::SubDView&) { ++viewChanges; };
        h.stats = [] { return QStringLiteral("1 SubD"); };
        SubDPanel panel(h);
        CHECK(panel.modeButton(0)->isChecked());
        // Acceptance 5: vertex mode from the panel runs the same command as the key 1.
        panel.modeButton(1)->click();
        CHECK(ran.last() == QStringLiteral("SubDModeVertex") && panel.modeButton(1)->isChecked());
        // Level: Auto at first; the slider sets 0 to 4 (Auto off); Auto back on.
        CHECK(panel.autoLevel()->isChecked() && dn::subdView().level == -1);
        panel.levelSlider()->setValue(0);
        CHECK(dn::subdView().level == 0 && !panel.autoLevel()->isChecked() && viewChanges > 0);
        panel.levelSlider()->setValue(4);
        CHECK(dn::subdView().level == 4);
        panel.autoLevel()->setChecked(true);
        CHECK(dn::subdView().level == -1);
        // Acceptance 3 and 4: the control net off / on, the smooth surface's opacity, its lines.
        panel.showNet()->setChecked(true);
        CHECK(dn::subdView().showNet);
        panel.showSmooth()->setChecked(false);
        CHECK(!dn::subdView().showSmooth);
        panel.opacity()->setValue(50);
        CHECK(std::abs(dn::subdView().opacity - 0.5) < 1e-9);
        CHECK(panel.gridButton(1)->isChecked());  // black at first
        panel.gridButton(2)->click();
        CHECK(dn::subdView().gridLines == 2);
        // Apply level runs SubDApplyLevel; G / R / S buttons set the gumball's handles (again: all).
        panel.button(QStringLiteral("ApplyLevel"))->click();
        CHECK(ran.last() == QStringLiteral("SubDApplyLevel"));
        panel.button(QStringLiteral("Handles1"))->click();
        CHECK(handles == dn::GumballRotateHandles && panel.button(QStringLiteral("Handles1"))->isChecked());
        panel.button(QStringLiteral("Handles1"))->click();
        CHECK(handles == dn::GumballAllHandles);
        panel.button(QStringLiteral("Snap15"))->click();
        CHECK(snap == 15);
        // The cut direction is remembered for SubDSplit and SubDLoopCut and passed when they run from here.
        panel.button(QStringLiteral("DirectionVertical"))->click();
        CHECK(dn::rememberedOption("SubDLoopCut", "Direction") == "Vertical");
        panel.button(QStringLiteral("LoopCut"))->click();
        CHECK(ran.last() == QStringLiteral("SubDLoopCut Direction=Vertical"));
        panel.button(QStringLiteral("SymmetryX"))->click();
        CHECK(ran.last() == QStringLiteral("Symmetry Axis=X") && dn::rememberedOption("Symmetry", "Axis") == "X");
        panel.button(QStringLiteral("RelaxWhole"))->click();
        CHECK(ran.last() == QStringLiteral("SubDRelax Whole"));
        // Knife (docs/commands/knife.md): the Operations button runs it; K starts it in the part modes, not in object mode.
        CHECK(panel.button(QStringLiteral("Knife")) && panel.button(QStringLiteral("Knife"))->text().endsWith(u'K'));
        panel.button(QStringLiteral("Knife"))->click();
        CHECK(ran.last() == QStringLiteral("Knife"));
        for (const dn::SubDMode m : {dn::SubDMode::Vertex, dn::SubDMode::Edge, dn::SubDMode::Face}) {
            const dn::SubDKeyAction k = dn::subdKeyAction('K', false, m);
            CHECK(k.kind == dn::SubDKeyAction::Kind::Command && k.command == "Knife");
            CHECK(dn::subdKeyAction('K', true, m).kind == dn::SubDKeyAction::Kind::None);
        }
        CHECK(dn::subdKeyAction('K', false, dn::SubDMode::Object).kind == dn::SubDKeyAction::Kind::None);
        CHECK(std::any_of(dn::subdShortcuts().begin(), dn::subdShortcuts().end(), [](const dn::SubDShortcut& r) { return r.keys == "K"; }));
        // Inset (docs/commands/inset.md, card 77P): the same for I.
        CHECK(panel.button(QStringLiteral("Inset")) && panel.button(QStringLiteral("Inset"))->text().endsWith(u'I'));
        panel.button(QStringLiteral("Inset"))->click();
        CHECK(ran.last() == QStringLiteral("Inset"));
        for (const dn::SubDMode m : {dn::SubDMode::Vertex, dn::SubDMode::Edge, dn::SubDMode::Face}) {
            const dn::SubDKeyAction k = dn::subdKeyAction('I', false, m);
            CHECK(k.kind == dn::SubDKeyAction::Kind::Command && k.command == "Inset");
            CHECK(dn::subdKeyAction('I', true, m).kind == dn::SubDKeyAction::Kind::None);
        }
        CHECK(dn::subdKeyAction('I', false, dn::SubDMode::Object).kind == dn::SubDKeyAction::Kind::None);
        CHECK(std::any_of(dn::subdShortcuts().begin(), dn::subdShortcuts().end(), [](const dn::SubDShortcut& r) { return r.keys == "I"; }));
        CHECK(panel.statsLabel()->text() == QStringLiteral("1 SubD"));
        dn::setSubDView(dn::SubDView{});
    }

    {
        // docs/commands/layer_tools.md, row 7: HighlightObjectLayers picks the objects' layers' rows, opens the layers they
        // sit in and scrolls to them; a search that hides one is cleared.
        dn::Document d;
        LayersPanel p(d, [](const QString&) {});
        d.setChangedCallback([&] { p.refresh(); });
        dn::Layer parent;
        parent.name = "Walls";
        const int walls = d.addLayer(parent);
        dn::Layer child;
        child.name = "Inner";
        child.parent = walls;
        const int inner = d.addLayer(child);
        dn::Layer other;
        other.name = "Roof";
        const int roof = d.addLayer(other);
        p.refresh();
        QTreeWidget* tr = p.tree();
        row(tr, walls)->setExpanded(false);  // folded away
        p.findChild<QLineEdit*>()->setText(QStringLiteral("Roof"));
        CHECK(row(tr, inner)->isHidden() || !row(tr, walls)->isExpanded());
        p.highlightLayers({inner, roof});
        CHECK(row(tr, inner)->isSelected() && row(tr, roof)->isSelected() && !row(tr, walls)->isSelected());
        CHECK(row(tr, walls)->isExpanded() && !row(tr, inner)->isHidden());
        CHECK(p.findChild<QLineEdit*>()->text().isEmpty());
        CHECK(tr->selectedItems().size() == 2 && p.selectedLayer() == inner);
        // The menu's commands go to the runner with the row's full name; the Duplicate button too.
        QStringList ran;
        p.setRunCommand([&](const QString& n, const QString& a) { ran << n + " " + a; });
        for (QToolButton* b : p.findChildren<QToolButton*>())
            if (b->toolTip().startsWith(QStringLiteral("Duplicate layer"))) {
                CHECK(b->isEnabled());
                b->click();
            }
        CHECK(ran.size() == 1 && ran.last() == QStringLiteral("DupLayer Walls::Inner"));
    }
    {
        // Card B-B (docs/commands/buttons_finish.md): the seven buttons that were grey placeholders all work and have
        // DNURBS's own icons; the moves done here (no command runner) are one undo step each and keep the row picked.
        dn::Document d;
        QString said;
        LayersPanel p(d, [&](const QString& s) { said = s; });
        CHECK(p.buttonCount() == 10 && p.buttonsNotWorking() == 0);
        for (QToolButton* b : p.findChildren<QToolButton*>()) CHECK(b->isEnabled() && !b->icon().isNull());
        QTreeWidget* tr = p.tree();
        auto pick = [&](const char* name) {
            const int i = dn::findLayer(d, name);
            tr->setCurrentItem(row(tr, i));
            return i;
        };
        auto names = [&](int parent) {
            QStringList out;
            for (const auto& l : d.layers())
                if (l.parent == parent) out << QString::fromStdString(l.name);
            return out;
        };
        const auto table = d.layers();
        const QStringList top = names(-1);
        // Move Up on Layer 03: before Layer 02; still picked.
        pick("Layer 03");
        p.findChild<QToolButton*>(QStringLiteral("MoveUp"))->click();
        QStringList want = top;
        want.swapItemsAt(want.indexOf(QStringLiteral("Layer 02")), want.indexOf(QStringLiteral("Layer 03")));
        CHECK(names(-1) == want && d.undoName() == "Layer");
        CHECK(p.selectedLayer() == dn::findLayer(d, "Layer 03"));
        // Move Down twice brings it past Layer 02 and Layer 04.
        p.moveSelected(1);
        p.moveSelected(1);
        CHECK(names(-1).indexOf(QStringLiteral("Layer 03")) == top.indexOf(QStringLiteral("Layer 04")));
        d.undo();
        d.undo();
        d.undo();
        p.refresh();
        CHECK(d.layers() == table);
        // New Sublayer under Layer 01: current, picked, inside it; Move To Parent brings it out right after Layer 01.
        pick("Layer 01");
        p.findChild<QToolButton*>(QStringLiteral("NewSublayer"))->click();
        const int l01 = dn::findLayer(d, "Layer 01");
        CHECK(names(l01).size() == 1 && d.currentLayer() == dn::findLayer(d, names(l01)[0].toStdString()));
        const QString made = names(l01)[0];
        CHECK(p.selectedLayer() == d.currentLayer() && row(tr, d.currentLayer())->parent() == row(tr, l01));
        p.findChild<QToolButton*>(QStringLiteral("MoveToParent"))->click();
        CHECK(names(l01).isEmpty() && names(-1).indexOf(made) == names(-1).indexOf(QStringLiteral("Layer 01")) + 1);
        CHECK(p.selectedLayer() == dn::findLayer(d, made.toStdString()));
        // At the top level already: said, nothing changed.
        p.moveSelectedToParent();
        CHECK(said.contains(QStringLiteral("top level")));
        // Filter: only the layers that are off (Layer 02 turned off), then those with objects, then all again.
        dn::Layer l2 = d.layers()[size_t(dn::findLayer(d, "Layer 02"))];
        l2.visible = false;
        d.setLayer(dn::findLayer(d, "Layer 02"), l2);
        p.refresh();
        p.setFilter(LayersPanel::Filter::Off);
        int shown = 0;
        for (QTreeWidgetItemIterator it(tr); *it; ++it) shown += (*it)->isHidden() ? 0 : 1;
        CHECK(shown == 1 && !row(tr, dn::findLayer(d, "Layer 02"))->isHidden());
        CHECK(p.findChild<QToolButton*>(QStringLiteral("Filter"))->isChecked());
        d.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), dn::findLayer(d, "Layer 04"));
        p.setFilter(LayersPanel::Filter::WithObjects);
        CHECK(!row(tr, dn::findLayer(d, "Layer 04"))->isHidden() && row(tr, dn::findLayer(d, "Layer 05"))->isHidden());
        p.setFilter(LayersPanel::Filter::Current);
        CHECK(!row(tr, d.currentLayer())->isHidden() && row(tr, dn::findLayer(d, "Layer 04"))->isHidden());
        p.setFilter(LayersPanel::Filter::All);
        for (QTreeWidgetItemIterator it(tr); *it; ++it) CHECK(!(*it)->isHidden());
        CHECK(!p.findChild<QToolButton*>(QStringLiteral("Filter"))->isChecked());
        // Columns: hide the linetype and lock columns, the name stays.
        p.setColumnShown(LayersPanel::Linetype, false);
        p.setColumnShown(LayersPanel::Lock, false);
        p.setColumnShown(LayersPanel::Name, false);
        CHECK(!p.columnShown(LayersPanel::Linetype) && !p.columnShown(LayersPanel::Lock) && p.columnShown(LayersPanel::Name));
        CHECK(tr->isColumnHidden(LayersPanel::Linetype) && !tr->isColumnHidden(LayersPanel::On));
        {
            // Card 36C: the Filter and Columns choices kept between sessions (written on every change, read by a new
            // panel as the next session's window does).
            const QString ini = testScratch(QStringLiteral("dnurbs_layers_choices_test.ini"));
            QFile::remove(ini);
            int writes = 0;
            p.setOnChoicesChanged([&] {
                ++writes;
                QSettings s(ini, QSettings::IniFormat);
                p.saveChoices(s);
            });
            p.setFilter(LayersPanel::Filter::Locked);
            p.setColumnShown(LayersPanel::Colour, false);
            CHECK(writes == 2);
            p.setOnChoicesChanged({});
            dn::Document other;
            LayersPanel next(other, [](const QString&) {});
            CHECK(next.currentFilter() == LayersPanel::Filter::All && next.columnShown(LayersPanel::Colour));
            {
                QSettings s(ini, QSettings::IniFormat);
                next.restoreChoices(s);
            }
            CHECK(next.currentFilter() == LayersPanel::Filter::Locked);
            CHECK(next.findChild<QToolButton*>(QStringLiteral("Filter"))->isChecked());
            CHECK(!next.columnShown(LayersPanel::Colour) && !next.columnShown(LayersPanel::Linetype) &&
                  !next.columnShown(LayersPanel::Lock) && next.columnShown(LayersPanel::On) && next.columnShown(LayersPanel::Current));
            // Shown again and the filter cleared: kept that way too.
            next.setOnChoicesChanged([&] {
                QSettings s(ini, QSettings::IniFormat);
                next.saveChoices(s);
            });
            for (int c = LayersPanel::Current; c <= LayersPanel::Linetype; ++c) next.setColumnShown(c, true);
            next.setFilter(LayersPanel::Filter::All);
            LayersPanel third(other, [](const QString&) {});
            third.setFilter(LayersPanel::Filter::Empty);
            {
                QSettings s(ini, QSettings::IniFormat);
                third.restoreChoices(s);
            }
            CHECK(third.currentFilter() == LayersPanel::Filter::All && third.columnShown(LayersPanel::Colour) &&
                  third.columnShown(LayersPanel::Linetype));
            p.setFilter(LayersPanel::Filter::All);
            p.setColumnShown(LayersPanel::Colour, true);
            QFile::remove(ini);
        }
        // The buttons' menus have their entries.
        for (const char* name : {"Filter", "Columns", "Options"}) {
            QMenu* m = p.findChild<QToolButton*>(QString::fromLatin1(name))->menu();
            CHECK(m != nullptr);
            if (!m) continue;
            emit m->aboutToShow();
            CHECK(m->actions().size() >= 4);
        }
        // Options: fold all stays folded when the list is built again; go to the current layer opens its parents.
        pick("Layer 01");
        p.newSublayer();
        p.expandAllLayers(false);
        CHECK(!row(tr, dn::findLayer(d, "Layer 01"))->isExpanded());
        dn::Layer l5 = d.layers()[size_t(dn::findLayer(d, "Layer 05"))];
        l5.color = ON_Color(1, 2, 3);
        d.setLayer(dn::findLayer(d, "Layer 05"), l5);
        p.refresh();
        CHECK(!row(tr, dn::findLayer(d, "Layer 01"))->isExpanded());
        p.showCurrentLayer();
        CHECK(row(tr, dn::findLayer(d, "Layer 01"))->isExpanded() && p.selectedLayer() == d.currentLayer());
        // With a command runner the buttons run the commands on the picked layer's full name.
        QStringList ran;
        p.setRunCommand([&](const QString& n, const QString& a) { ran << n + " " + a; });
        pick("Layer 03");
        for (const char* name : {"NewSublayer", "MoveUp", "MoveDown", "MoveToParent"})
            p.findChild<QToolButton*>(QString::fromLatin1(name))->click();
        CHECK((ran == QStringList{QStringLiteral("NewSublayer Layer 03"), QStringLiteral("MoveLayerUp Layer 03"),
                                  QStringLiteral("MoveLayerDown Layer 03"), QStringLiteral("MoveLayerToParent Layer 03")}));
    }
    {
        // LayerStateManager's window: save, change, restore (one undo step), rename, delete.
        dn::Document d;
        QString line;
        LayerStatesDialog w(d, [&](const QString& s) { line = s; });
        CHECK(w.list()->count() == 0 && !w.isModal());
        CHECK(w.save(QStringLiteral("方案一")) && w.list()->count() == 1 && w.list()->currentItem()->text() == QStringLiteral("方案一"));
        dn::Layer l = d.layers()[2];
        l.visible = false;
        d.beginUndo("x");
        d.setLayer(2, l);
        d.endUndo();
        CHECK(w.restore(QStringLiteral("方案一")) && d.layers()[2].visible && d.undoName() == "LayerStateManager");
        d.undo();
        CHECK(!d.layers()[2].visible);
        CHECK(!w.save(QString()) && line.contains("name"));
        CHECK(w.rename(QStringLiteral("方案一"), QStringLiteral("Plan B")) && w.list()->item(0)->text() == QStringLiteral("Plan B"));
        CHECK(w.remove(QStringLiteral("Plan B")) && w.list()->count() == 0 && d.layerStates().empty());
    }

    {
        // Card tools_files, row 1 (docs/commands/tools_files.md): 30 commands run, CommandHistory has all their text,
        // kept in step, copied and saved whole.
        dn::Document d;
        dn::CommandRunner run(d);
        CommandHistoryWindow w;
        QStringList lines;  // what the command line shows (MainWindow::say keeps the same list)
        run.onMessage([&](const std::string& m) {
            lines << QString::fromStdString(m);
            w.appendLine(QString::fromStdString(m));
        });
        for (int i = 0; i < 30; ++i) {
            run.typed("Point");
            run.typed(std::to_string(i) + ",0,0");
        }
        CHECK(d.objects().size() == 30);
        const QString all = w.text();
        CHECK(all.count(QStringLiteral("Command: Point")) == 30);
        CHECK(all == lines.join(QLatin1Char('\n')));
        CommandHistoryWindow again;  // opened later: given every line said so far
        again.setLines(lines);
        CHECK(again.text() == all && !again.isModal());
        w.copyText();
        CHECK(QApplication::clipboard()->text() == all);
        CHECK(w.find(QStringLiteral("Command: Point")) && w.view()->textCursor().hasSelection());
        w.copyText();  // a selection: just that
        CHECK(QApplication::clipboard()->text() == QStringLiteral("Command: Point"));
        CHECK(!w.find(QStringLiteral("NoSuchText")));
        const QString file = testScratch(QStringLiteral("dnurbs_history_test.txt"));
        CHECK(w.saveTo(file));
        QFile f(file);
        CHECK(f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()).trimmed() == all.trimmed());
        f.close();
        QFile::remove(file);
    }
    {
        // Card tools_files, row 7: Reset clears every setting (window layout, toolbars, options); the model is not a
        // setting and stays. Settings of a test file of its own, not the app's.
        const QString ini = testScratch(QStringLiteral("dnurbs_reset_test.ini"));
        QFile::remove(ini);
        QSettings s(ini, QSettings::IniFormat);
        s.setValue(QStringLiteral("window/geometry"), QByteArray("xyz"));
        s.setValue(QStringLiteral("ortho/enabled"), true);
        s.setValue(QStringLiteral("osnap/on"), QStringLiteral("End,Mid"));
        s.setValue(QStringLiteral("gumball/align"), QStringLiteral("Object"));
        s.sync();
        dn::Document d;
        d.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
        CHECK(resetSettings(s) == 4);
        CHECK(s.allKeys().isEmpty() && !s.value(QStringLiteral("ortho/enabled")).isValid());
        CHECK(d.objects().size() == 1);
        CHECK(resetExplanation().contains(QStringLiteral("not changed")) && resetExplanation().contains(QStringLiteral("toolbars")));
        QFile::remove(ini);
    }

    {
        // Card display_modes_more (Toggledisplaypanel / DisplayOptions / DisplayProperties): the Display panel shows the
        // active viewport's mode and flat shading, and changes them through its hooks.
        QString mode = QStringLiteral("Shaded"), setTo;
        bool all = false, flat = false;
        int refreshed = 0;
        DisplayPanel::Hooks h;
        h.modes = [] { return QStringList{QStringLiteral("Wireframe"), QStringLiteral("Shaded"), QStringLiteral("Technical")}; };
        h.viewport = [] { return QStringLiteral("Perspective"); };
        h.mode = [&] { return mode; };
        h.setMode = [&](const QString& m, bool every) { setTo = m, all = every; };
        h.flat = [&] { return flat; };
        h.setFlat = [&](bool on) { flat = on; };
        h.refreshShade = [&] { ++refreshed; };
        DisplayPanel panel(h);
        auto* combo = panel.findChild<QComboBox*>(QStringLiteral("displayMode"));
        auto* flatBox = panel.findChild<QCheckBox*>(QStringLiteral("displayFlat"));
        CHECK(combo && combo->count() == 3 && combo->currentText() == QStringLiteral("Shaded") && setTo.isEmpty());
        CHECK(panel.findChild<QLabel*>(QStringLiteral("displayViewport"))->text() == QStringLiteral("Perspective"));
        combo->setCurrentText(QStringLiteral("Technical"));
        CHECK(setTo == QStringLiteral("Technical") && !all);
        panel.findChild<QPushButton*>(QStringLiteral("displayAll"))->click();
        CHECK(all);
        flatBox->setChecked(true);
        CHECK(flat);
        panel.findChild<QPushButton*>(QStringLiteral("displayRefresh"))->click();
        CHECK(refreshed == 1);
        mode = QStringLiteral("Wireframe"), flat = false, setTo.clear();
        panel.refresh();  // shown again from the viewport, changing nothing
        CHECK(combo->currentText() == QStringLiteral("Wireframe") && !flatBox->isChecked() && setTo.isEmpty());
    }
    {
        // Card panels_named (docs/commands/panels_named.md), the panels' side of rows 1 to 5 (the model's side is in
        // test_panels_named.cpp).
        dn::Document d;
        const dn::ObjectId a = d.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 3)));
        const dn::ObjectId b = d.add(ON_LineCurve(ON_3dPoint(5, 0, 0), ON_3dPoint(5, 0, 3)));
        const dn::ObjectId c = d.add(ON_LineCurve(ON_3dPoint(9, 0, 0), ON_3dPoint(9, 9, 0)));
        QStringList said;
        int changes = 0;
        NamedItemsPanel::Hooks h;
        h.say = [&](const QString& s) { said << s; };
        h.changed = [&] { ++changes; };
        h.askName = [](const QString&, const QString& suggested) { return suggested; };
        // Row 1: "柱子" saved, selection cleared, picked again from the list.
        NamedItemsPanel sel(d, NamedItemsPanel::Kind::Selections, h);
        d.setSelection({a, b});
        CHECK(sel.save(QStringLiteral("柱子")));
        CHECK(sel.list()->count() == 1 && sel.list()->item(0)->text() == QStringLiteral("柱子") && changes == 1);
        d.clearSelection();
        CHECK(sel.restore(0));
        CHECK(d.isSelected(a) && d.isSelected(b) && !d.isSelected(c));
        d.setSelection({c});
        CHECK(sel.save());  // no name given: the suggested one
        CHECK(sel.list()->count() == 2 && sel.list()->item(1)->text() == QStringLiteral("Selection 01"));
        CHECK(sel.restore(0, true) && d.selected().size() == 3);  // Add
        d.remove(b);
        CHECK(sel.restore(0) && said.last().contains(QStringLiteral("1 of its objects are gone")));
        sel.list()->item(1)->setText(QStringLiteral("Road"));  // renamed in place
        CHECK(d.named().selections[1].name == "Road");
        sel.list()->item(1)->setText(QStringLiteral("柱子"));  // a name in use: refused, put back
        CHECK(d.named().selections[1].name == "Road" && sel.list()->item(1)->text() == QStringLiteral("Road"));
        CHECK(sel.remove(1) && sel.list()->count() == 1);
        // Row 2 from the panel: one undo step.
        NamedItemsPanel pos(d, NamedItemsPanel::Kind::Positions, h);
        d.setSelection({c});
        CHECK(pos.save(QStringLiteral("开")));
        ON_Xform xf = ON_Xform::TranslationTransformation(0, 4, 0);
        std::unique_ptr<ON_Geometry> g(d.find(c)->geometry->Duplicate());
        g->Transform(xf);
        d.beginUndo("Move");
        d.replace(c, *g, &xf);
        d.endUndo();
        const size_t steps = d.undoCount();
        CHECK(pos.restore(pos.indexOf(QStringLiteral("开"))));
        CHECK(d.undoCount() == steps + 1 && d.undoName() == "NamedPosition");
        CHECK(ON_Curve::Cast(d.find(c)->geometry.get())->PointAtStart().DistanceTo(ON_3dPoint(9, 0, 0)) < 1e-9);
        // Row 3 from the panel: the parts ticked (layers, views, positions, display by default) and the window's views.
        int captured = 0, applied = 0;
        h.captureWindow = [&](dn::Snapshot& s) {
            ++captured;
            s.displayModes = {"Shaded"};
        };
        h.applyWindow = [&](const dn::Snapshot& s) { applied += s.displayModes.size() == 1 && s.displayModes[0] == "Shaded"; };
        NamedItemsPanel snaps(d, NamedItemsPanel::Kind::Snapshots, h);
        const dn::SnapshotParts p = snaps.parts();
        CHECK(p.layers && p.views && p.positions && p.display && !p.selection);
        const int lay = d.addLayer({"Walls", ON_Color::Black});
        CHECK(snaps.save(QStringLiteral("汇报")) && captured == 1);
        dn::Layer off = d.layers()[size_t(lay)];
        off.visible = false;
        d.setLayer(lay, off);
        CHECK(snaps.restore(0) && applied == 1 && d.layers()[size_t(lay)].visible);
        // Notes typed into the panel go into the document; a new document's shown.
        NotesPanel notes(d, [&] { ++changes; });
        notes.editor()->setPlainText(QStringLiteral("说明"));
        notes.showOnOpen()->setChecked(true);
        CHECK(d.named().notes.text == "说明" && d.named().notes.showOnOpen);
        d.named().notes.text = "from a file";
        notes.refresh();
        CHECK(notes.editor()->toPlainText() == QStringLiteral("from a file"));
        // Row 5 from the panel: "虚线 5-2" made; the scale.
        LinetypesPanel::Hooks lh;
        lh.say = [&](const QString& s) { said << s; };
        lh.changed = [&] { ++changes; };
        LinetypesPanel lts(d, lh);
        const int rows = lts.tree()->topLevelItemCount();
        CHECK(rows == int(d.linetypes().size()));
        const int lt = lts.create(QStringLiteral("虚线 5-2"), QStringLiteral("5 2"));
        CHECK(lt == rows && lts.tree()->topLevelItemCount() == rows + 1);
        CHECK(lts.tree()->topLevelItem(lt)->text(1) == QStringLiteral("虚线 5-2") && lts.tree()->topLevelItem(lt)->text(2) == QStringLiteral("5 -2"));
        CHECK(lts.create(QStringLiteral("Bad"), QStringLiteral("x")) < 0);
        d.setObjectLinetype(a, lt);
        lts.refresh();
        CHECK(lts.tree()->topLevelItem(lt)->text(3) == QStringLiteral("1") && !lts.remove(lt));
        lts.scale()->setValue(2.5);
        CHECK(d.named().linetypeScale == 2.5);
        // Document text.
        DocumentTextPanel dt(d, [&] { ++changes; });
        dt.addRow(QStringLiteral("Project"), QStringLiteral("Tower A"));
        CHECK(dn::documentTextValue(d, "Project") == "Tower A");
        dt.table()->item(0, 1)->setText(QStringLiteral("Tower B"));
        CHECK(dn::documentTextValue(d, "Project") == "Tower B");
        dt.removeRow(0);
        CHECK(d.named().documentText.empty());
        // Notifications: newest first.
        NotificationsPanel np;
        np.add(QStringLiteral("first"));
        np.add(QStringLiteral("second"));
        CHECK(np.count() == 2 && np.textAt(0) == QStringLiteral("second"));
        np.clear();
        CHECK(np.count() == 0);
    }
    {
        // Card panels_named, row 6: SaveWindowLayout "出图", the panels changed, WindowLayout "出图" puts them back. In a
        // settings file of the test's own.
        const QString ini = testScratch(QStringLiteral("dnurbs_window_layouts_test.ini"));
        QFile::remove(ini);
        QSettings s(ini, QSettings::IniFormat);
        QWidget window;
        window.resize(900, 600);
        auto* outer = new QSplitter(Qt::Horizontal, &window);
        outer->resize(900, 600);
        for (int i = 0; i < 3; ++i) outer->addWidget(new QWidget);
        auto* stack = new QStackedWidget;
        for (int i = 0; i < 4; ++i) stack->addWidget(new QWidget);
        outer->addWidget(stack);
        window.show();
        outer->setSizes({100, 500, 200, 100});
        stack->setCurrentIndex(2);
        const QList<int> saved = outer->sizes();
        WindowLayouts::save(s, QStringLiteral("出图"), WindowLayouts::capture(&window, {outer}, stack->currentIndex(), 1));
        CHECK(WindowLayouts::names(s) == QStringList{QStringLiteral("出图")});
        outer->setSizes({300, 300, 100, 200});
        stack->setCurrentIndex(0);
        CHECK(outer->sizes() != saved);
        WindowLayoutState st;
        CHECK(WindowLayouts::load(s, QStringLiteral("出图"), st));
        WindowLayouts::apply(st, &window, {outer});
        stack->setCurrentIndex(st.panel);
        CHECK(outer->sizes() == saved && stack->currentIndex() == 2 && st.toolTab == 1);
        // Another name, the same name again (replaced), read back by a fresh settings object, removed.
        WindowLayouts::save(s, QStringLiteral("Modeling"), WindowLayouts::capture(&window, {outer}, 0, 0));
        WindowLayouts::save(s, QStringLiteral("出图"), st);
        QSettings again(ini, QSettings::IniFormat);
        CHECK(WindowLayouts::names(again).size() == 2);
        WindowLayoutState back;
        CHECK(WindowLayouts::load(again, QStringLiteral("modeling"), back) && back.panel == 0);
        CHECK(!WindowLayouts::load(again, QStringLiteral("Nope"), back));
        CHECK(WindowLayouts::remove(again, QStringLiteral("Modeling")) && WindowLayouts::names(again).size() == 1);
        QFile::remove(ini);
    }

    // 修正 2026-11-23: Delete after the row menu's Select Objects deleted nothing. The list's Delete was a shortcut beside
    // the window's own Delete shortcut, so the key was ambiguous and Qt ran neither. Now the list takes the key itself
    // while it has it, and Select Objects hands the keys back to the window (the command line), where Delete deletes.
    {
        dn::Document d2;
        QString heard;
        QWidget window;
        auto* lay = new QVBoxLayout(&window);
        // The command line stands in as a plain widget that takes the keys: the real one lets Delete through to the
        // window when it is empty (MainWindow::eventFilter); a plain QLineEdit would keep it for its text.
        auto* prompt = new QWidget(&window);
        prompt->setFocusPolicy(Qt::StrongFocus);
        auto* lp = new LayersPanel(d2, [&](const QString& s) { heard += s + "\n"; }, &window);
        lay->addWidget(prompt);
        lay->addWidget(lp);
        int windowDeletes = 0, ambiguous = 0;
        auto* del = new QShortcut(QKeySequence(Qt::Key_Delete), &window);
        del->setContext(Qt::WindowShortcut);
        QObject::connect(del, &QShortcut::activated, [&] { ++windowDeletes; });
        QObject::connect(del, &QShortcut::activatedAmbiguously, [&] { ++ambiguous; });
        lp->setOnObjectsSelected([prompt] { prompt->setFocus(); });
        d2.setChangedCallback([&] { lp->refresh(); });
        window.show();
        window.activateWindow();
        QApplication::processEvents();
        auto press = [&] {
            // As the Mac's window system does: the shortcut map first (ShortcutOverride, then a shortcut), then the key.
            if (QWindowSystemInterface::handleShortcutEvent(window.windowHandle(), 0, Qt::Key_Delete, Qt::NoModifier, 0, 0, 0))
                return QApplication::processEvents();
            QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(
                window.windowHandle(), QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
            QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(
                window.windowHandle(), QEvent::KeyRelease, Qt::Key_Delete, Qt::NoModifier);
            QApplication::processEvents();
        };
        // The list has the keys, an empty layer picked: Delete deletes that layer, the window's shortcut stays out.
        const size_t layersBefore = d2.layers().size();
        QTreeWidget* lt = lp->tree();
        lt->setFocus();
        QApplication::processEvents();
        QTreeWidgetItem* last = nullptr;
        for (QTreeWidgetItemIterator it(lt); *it; ++it)
            if ((*it)->data(LayersPanel::Name, Qt::UserRole).toInt() == int(layersBefore) - 1) last = *it;
        CHECK(last != nullptr);
        if (last) {
            lt->setCurrentItem(last);
            last->setSelected(true);
        }
        press();
        CHECK(d2.layers().size() == layersBefore - 1);
        CHECK(windowDeletes == 0 && ambiguous == 0);
        // Select Objects on a layer: the keys go to the command line, and Delete is the window's (the objects).
        lt->setFocus();
        QApplication::processEvents();
        lp->selectObjectsOn(0);
        QApplication::processEvents();
        CHECK(prompt->hasFocus());
        press();
        if (windowDeletes != 1) std::printf("  windowDeletes %d ambiguous %d active %d focus %s\n", windowDeletes, ambiguous, int(window.isActiveWindow()), QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "none");
        CHECK(windowDeletes == 1 && ambiguous == 0);
        CHECK(d2.layers().size() == layersBefore - 1);
    }

    mcpConfigChecks(checks, failed);
    aboutProvChecks(checks, failed);  // card PROV, the About window (tests/panel/test_about_prov.cpp)
    statusBarFitChecks(checks, failed);  // card 77S (tests/panel/test_status_bar_77s.cpp)
    pickModeChecks(checks, failed);  // card 77R (tests/panel/test_pick_mode_77r.cpp)
    aiRenderChecks(checks, failed);  // docs/commands/ai_render.md (tests/panel/test_ai_render.cpp)  // docs/commands/mcp.md (tests/panel/test_mcp_config.cpp)
    gemPropertiesChecks(checks, failed);  // batch 18, jewelry card (tests/panel/test_gem_properties.cpp)
    modifiersPanelChecks(checks, failed);  // card 62A (tests/panel/test_modifiers_panel_62a.cpp)
    patternPanelChecks(checks, failed);  // card 63A (tests/panel/test_pattern_panel_63a.cpp)
    adjustLastPanelChecks(checks, failed);  // card 71C (tests/panel/test_adjust_last_panel_71c.cpp)
    genSliderPanelChecks(checks, failed);  // card GENSLIDER (tests/panel/test_genslider_panel.cpp)
    drawCutPanelChecks(checks, failed);  // card DCUT-3 (tests/panel/test_draw_cut_panel_dcut3.cpp)
    cutterListChecks(checks, failed);  // card DCUT-LIST (tests/panel/test_cutter_list.cpp)
    tilePickerChecks(checks, failed);  // card TILE-LIB (tests/panel/test_tile_picker.cpp)
    historyActionsChecks(checks, failed);  // card 71D (tests/panel/test_history_actions_71d.cpp)
    growthPanelChecks(checks, failed);  // batch 18, differential_growth card (tests/panel/test_growth_panel.cpp)
    materialsPanelChecks(checks, failed);  // card THREE-MAT2 (tests/panel/test_materials_panel.cpp)
    traceryPanelChecks(checks, failed);  // the Tracery panel (tests/panel/test_tracery_panel.cpp)
    renderShowPanelChecks(checks, failed);  // card THREE-SHOW (tests/panel/test_render_show_panel.cpp)
    presentationBoardChecks(checks, failed);  // card SHOW-BOARD (tests/panel/test_presentation_board.cpp)
    sdfRegionPanelChecks(checks, failed);  // card SDFR-2 (tests/panel/test_sdf_region_panel_sdfr2.cpp)
    foldedShellPanelChecks(checks, failed);  // batch 18, folded_shell card (tests/panel/test_folded_shell_panel.cpp)
    generativePanelChecks(checks, failed);  // docs/commands/equal_distance.md (tests/panel/test_generative_panel.cpp)
    settingsPagesChecks(checks, failed);  // card document_settings (tests/panel/test_settings_pages.cpp)
    viewsWindowsPanelsChecks(checks, failed);  // batch 19, views_windows card (tests/panel/test_views_windows_panels.cpp)
    scriptingPanelsChecks(checks, failed);  // batch 20, scripting_extensions card (tests/panel/test_scripting_panels.cpp)
    pluginManagerChecks(checks, failed);  // batch 23, plugins card (tests/panel/test_plugin_manager.cpp)
    nodeEditorChecks(checks, failed);  // batch 21, nodes card (tests/panel/test_node_editor.cpp)
    nodeCanvasLodChecks(checks, failed);  // card 40H, detail by zoom (tests/panel/test_node_canvas_lod_40h.cpp)
    nodeImageChecks(checks, failed);  // card NODEIMG, the graph as a picture (tests/panel/test_node_image_nodeimg.cpp)
    nodeTimingChecks(checks, failed);  // card 40I, the timing heat map (tests/panel/test_node_timing_40i.cpp)
    nodeDragChecks(checks, failed);  // card NODEDRAG, a value dragged (tests/panel/test_node_drag_nodedrag.cpp)
    nodePreviewWarmChecks(checks, failed);  // card NODEOPT, a previewed node's display meshes (tests/panel/test_node_preview_nodeopt.cpp)
    nodeAiChecks(checks, failed);  // card NODEAI, a node added with a name (tests/panel/test_node_ai_nodeai.cpp)
    nodeFindChecks(checks, failed);  // card 40J, find nodes and the problems list (tests/panel/test_node_find_40j.cpp)
    nodeWatchChecks(checks, failed);  // card 40K, watched values (tests/panel/test_node_watch_40k.cpp)
    nodeAttributeTableChecks(checks, failed);  // card 43A, the attribute table (tests/panel/test_node_attributes_43a.cpp)
    nodePreviewFreezeChecks(checks, failed);  // card 40L, previews at once and frozen nodes (tests/panel/test_node_preview_freeze_40l.cpp)
    nodeChoicesChecks(checks, failed);  // tests/panel/test_node_choices.cpp
    nodeWiresChecks(checks, failed);  // card 40M, wire display and view bookmarks (tests/panel/test_node_wires_40m.cpp)
    nodeHandlesChecks(checks, failed);  // card 44D, node handles in the viewports (tests/panel/test_node_handles_44d.cpp)
    nodePointPickChecks(checks, failed);  // card NPICK, the Pick Points pick mode (tests/panel/test_node_point_pick.cpp)
    nodeParams44fChecks(checks, failed);  // card 44F (tests/panel/test_node_params_44f.cpp)
    nodeExplainChecks(checks, failed);  // card 40E, explain, savekind and the examples window (tests/panel/test_node_explain_40e.cpp)
    analysisWindowChecks(checks, failed);  // card 41F, the Analysis window (tests/panel/test_analysis_window_41f.cpp)
    nodeWedgeChecks(checks, failed);  // card 44E, the Wedge window (tests/panel/test_node_wedge_44e.cpp)
    archLauncherChecks(checks, failed);  // card 45H, the Architecture window (tests/panel/test_arch_launcher_45h.cpp)
    formStyleWindowChecks(checks, failed);  // card 61D, the Form language window (tests/panel/test_form_style_window_61d.cpp)
    archStyleWindowChecks(checks, failed);  // card 65A, the Architectural style window (tests/panel/test_arch_style_window_65a.cpp)
    archStyleWindow65cChecks(checks, failed);  // card 65C, its Mass: Keep / Regroup (tests/panel/test_arch_style_window_65c.cpp)
    archStyleWindow65fChecks(checks, failed);  // card 65F, its Mix, Work, Strength, Save (tests/panel/test_arch_style_window_65f.cpp)
    jewelryStyleWindowChecks(checks, failed);  // card 66A, the Jewelry window (tests/panel/test_jewelry_style_window_66a.cpp)
    vehicleWindowChecks(checks, failed);  // card 67E, the Vehicle window (tests/panel/test_vehicle_window_67e.cpp)
    imageTo3DWindowChecks(checks, failed);  // card I3D, the Image to 3D window (tests/panel/test_image_to_3d_window.cpp)
    assetLibraryPanelChecks(checks, failed);  // card 71E, the Asset Library (tests/panel/test_asset_library_71e.cpp)
    nodeUiWindowChecks(checks, failed);  // card 72A, a node graph's own window (tests/panel/test_node_ui_window_72a.cpp)
    exploreWindowChecks(checks, failed);  // card 72C, the Explore window (tests/panel/test_explore_72c.cpp)
    uiPlacementChecks(checks, failed);  // tabs, menus, WhereIs and icons of the UI placement card (tests/panel/test_ui_placement.cpp)

    std::printf("%s layers_panel (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}

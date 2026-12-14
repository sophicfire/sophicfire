// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT-LIST (docs/commands/draw_cut.md, "DCUT-LIST"): the DrawCut panel's Cutters list (src/CutterList.h): what it
// lists with objects selected and with none, a row clicked (the cutter selected, the list kept), the eye and the switch,
// the right-click entries as command lines, and how long a refresh takes with 200 cutters. Called from the panel tests'
// main (tests/test_layers_panel.cpp).
#include <QApplication>
#include <QTreeWidget>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "CutterList.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/Measure.h"
#include "core/Modifiers.h"
#include "../timing.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_cutter_list.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

double volumeOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    if (!o) return -1;
    std::unique_ptr<ON_Brep> b;
    if (auto* br = ON_Brep::Cast(o->geometry.get())) b = std::make_unique<ON_Brep>(*br);
    else if (auto* e = ON_Extrusion::Cast(o->geometry.get())) b.reset(e->BrepForm());
    return b ? std::abs(dn::brepVolume(*b).value) : -1;
}

bool near(double a, double b, double e = 2e-3) { return std::abs(a - b) <= e * std::max(1.0, std::abs(b)); }
}  // namespace

void cutterListChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    const int failedBefore = failed;
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    auto box = [&](const char* a, const char* b, const char* h) {
        for (const char* t : {"Box", a, b, h}) run.typed(t);
        return doc.objects().back().id;
    };
    auto cut = [&](dn::ObjectId target, const std::string& line) {
        doc.setSelection({target});
        run.start("DrawCut", line);
    };
    const dn::ObjectId a = box("0,0,0", "100,100,0", "50");
    cut(a, "Face=top Center=-25,0 Size=10,10 Depth=5");
    cut(a, "Shape=Circle Face=top Center=0,0 Radius=5 Depth=5");
    cut(a, "Shape=Polygon Face=top Center=25,0 Radius=6 Depth=5");
    const dn::ObjectId b = box("200,0,0", "300,100,0", "50");
    cut(b, "Face=top Center=0,0 Size=20,10 Depth=5");
    doc.clearSelection();
    const auto ca = dn::cuttersOf(doc, a), cb = dn::cuttersOf(doc, b);
    CHECK(ca.size() == 3 && cb.size() == 1);
    if (ca.size() != 3 || cb.size() != 1) return;

    std::vector<dn::ObjectId> picked;
    int runs = 0;
    CutterListWidget::Hooks h;
    h.run = [&](const QString& command, const QString& args) {
        ++runs;
        run.start(command.toStdString(), args.toStdString());
    };
    h.pick = [&](const std::vector<dn::ObjectId>& ids) {
        picked = ids;
        doc.setSelection(ids);
    };
    h.selectObjects = [&](const std::vector<dn::ObjectId>& ids) { doc.setSelection(ids); };
    CutterListWidget list(doc, h);
    list.resize(360, 300);

    // Nothing selected: every cutter, grouped by the object it cuts.
    list.refresh();
    QStringList t = list.rowTexts();
    CHECK(t.size() == 6);  // 2 group rows, 4 cutters
    CHECK(list.rows().size() == 4);
    CHECK(list.titleText().contains(QStringLiteral("4")));
    CHECK(t.size() == 6 && t[0].startsWith(QStringLiteral("# ")) && t[0].contains(QStringLiteral("3")));
    CHECK(t.size() == 6 && t[1].contains(QStringLiteral("Rect · Cut")) && t[1].endsWith(QStringLiteral("shown | on")));
    CHECK(t.size() == 6 && t[2].contains(QStringLiteral("Circle · Cut")));
    // The target's name is not repeated in front of the cutter's.
    CHECK(t.size() == 6 && !t[1].startsWith(QString::fromStdString(doc.find(a)->name.empty() ? std::string("object") : doc.find(a)->name + ".")));

    // The second box selected: its cutter only.
    doc.setSelection({b});
    list.refresh();
    CHECK(list.rows().size() == 1 && list.rows()[0].cutter == cb[0]);
    // A row clicked: that cutter selected; the list stays as it is (no rebuild).
    doc.setSelection({a});
    list.refresh();
    CHECK(list.rows().size() == 3);
    const int rebuilds = list.rebuilds();
    CHECK(list.clickRow(ca[1]));
    CHECK(picked == std::vector<dn::ObjectId>{ca[1]});
    CHECK(doc.selected() == std::vector<dn::ObjectId>{ca[1]});
    list.refresh();
    CHECK(list.rows().size() == 3);
    CHECK(list.rebuilds() == rebuilds);
    CHECK(list.selectedRows() == std::vector<dn::ObjectId>{ca[1]});
    CHECK(list.clickRow(ca[2], true));  // Shift / Cmd: several
    CHECK(picked.size() == 2);
    list.refresh();
    CHECK(list.rows().size() == 3 && list.selectedRows().size() == 2);
    // A group row: the object it cuts selected.
    CHECK(list.clickGroup(a));
    CHECK(doc.selected() == std::vector<dn::ObjectId>{a});
    doc.clearSelection();
    list.refresh();
    CHECK(list.rows().size() == 4);

    // The eye: the cutter hidden, the cut as it was; the row says so.
    const double cutVolume = volumeOf(doc, a);
    CHECK(list.clickEye(ca[0]));
    CHECK(doc.find(ca[0])->hidden);
    CHECK(near(volumeOf(doc, a), cutVolume, 1e-6));
    list.refresh();
    CHECK(list.rowTexts()[1].contains(QStringLiteral("hidden | on")));
    CHECK(list.tree()->topLevelItem(0)->child(0)->foreground(0).color() != list.tree()->topLevelItem(0)->child(1)->foreground(0).color());  // dimmed
    CHECK(list.clickEye(ca[0]));
    CHECK(!doc.find(ca[0])->hidden);
    // The switch: the cut off (the volume back by the pocket), on again.
    list.refresh();
    CHECK(list.clickCut(ca[0]));
    CHECK(near(volumeOf(doc, a) - cutVolume, 500));
    list.refresh();
    CHECK(list.rowTexts()[1].contains(QStringLiteral("shown | off")));
    CHECK(list.tree()->topLevelItem(0)->child(0)->font(0).strikeOut());
    CHECK(list.clickCut(ca[0]));
    CHECK(near(volumeOf(doc, a), cutVolume, 1e-6));
    CHECK(doc.undo());  // each a step of its own
    CHECK(near(volumeOf(doc, a) - cutVolume, 500));
    CHECK(doc.redo());

    // Right click: Rename, Duplicate, Apply this cut, Delete (each a command line).
    list.refresh();
    CHECK(list.menuAction(QStringLiteral("Rename"), {ca[1]}, QStringLiteral("round vent")));
    CHECK(doc.find(ca[1])->name == "round vent");
    list.refresh();
    CHECK(list.rowTexts()[2].startsWith(QStringLiteral("round vent | Circle")));
    if (!list.rowTexts()[2].startsWith(QStringLiteral("round vent"))) std::printf("  rows: %s\n", qPrintable(list.rowTexts().join(QStringLiteral(" / "))));
    CHECK(list.menuAction(QStringLiteral("Duplicate"), {ca[1]}));
    CHECK(dn::cuttersOf(doc, a).size() == 4);
    list.refresh();
    CHECK(list.rows().size() == 5);
    const dn::ObjectId copy = dn::cuttersOf(doc, a).size() == 4 ? dn::cuttersOf(doc, a)[2] : 0;
    CHECK(copy && doc.find(copy)->name == "round vent-2");
    CHECK(list.menuAction(QStringLiteral("Delete"), {copy}));
    CHECK(!doc.find(copy) && dn::cuttersOf(doc, a).size() == 3);
    CHECK(list.menuAction(QStringLiteral("Apply"), {ca[2]}));
    CHECK(dn::cuttersOf(doc, a).size() == 2);
    CHECK(near(volumeOf(doc, a), cutVolume, 1e-6));
    list.refresh();
    CHECK(list.rows().size() == 4 && list.rows().back().cutter == ca[2] && list.rows().back().target == 0);  // kept, cutting nothing
    CHECK(list.menuAction(QStringLiteral("SelectTarget"), {cb[0]}));
    CHECK(doc.selected() == std::vector<dn::ObjectId>{b});
    CHECK(runs == 8);

    // 200 cutters: a stack of 200 Boolean layers (made directly, not worked out) and the list refreshed.
    dn::Document big;
    dn::CommandRunner bigRun{big};
    for (const char* tx : {"Box", "0,0,0", "1000,1000,0", "50"}) bigRun.typed(tx);
    const dn::ObjectId bigBox = big.objects().back().id;
    auto stack = std::make_shared<dn::ModifierStack>();
    stack->base = big.find(bigBox)->geometry;
    for (int i = 0; i < 200; ++i) {
        big.clearSelection();
        bigRun.start("DrawCut", "Mode=Make Size=10,10 Depth=5 Center=" + std::to_string(40 * (i % 20)) + "," + std::to_string(40 * (i / 20)));
        const dn::Object& c = big.objects().back();
        dn::Modifier m = dn::defaultModifier(dn::ModKind::Boolean, *stack->base, ON_Plane::World_xy);
        m.id = "m" + std::to_string(stack->nextId++);
        char u[64];
        ON_UuidToString(c.uuid, u);
        m.param("Cutter")->text = u;
        m.param("Shape")->geometry = c.geometry;
        stack->layers.push_back(m);
    }
    stack->cache.resize(stack->layers.size());
    CHECK(big.setObjectModifiers(bigBox, stack, stack->base));
    big.clearSelection();
    CutterListWidget bigList(big, h);
    bigList.resize(360, 400);
    testing::Stopwatch w;
    bigList.refresh();
    const double firstMs = bigList.lastRefreshMs();
    CHECK(bigList.rows().size() == 200);
    double sameMs = 0, rowsMs = 0;
    for (int i = 0; i < 10; ++i) {
        bigList.refresh();  // nothing changed: no rebuild
        sameMs += bigList.lastRefreshMs() / 10;
    }
    const int bigRebuilds = bigList.rebuilds();
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<dn::CutterRow> rows = dn::cutterRows(big, {});
    rowsMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    big.setSelection({big.objects()[5].id});  // a cutter selected: the same list, a row highlighted
    bigList.refresh();
    const double selectMs = bigList.lastRefreshMs();
    CHECK(bigList.rebuilds() == bigRebuilds);
    CHECK(bigList.rows().size() == 200);
    CHECK(rows.size() == 200);
    CHECK(w.within(2, "200 cutters listed"));
    std::printf("  dcutlist: 200 cutters: first refresh %.1f ms, unchanged %.2f ms, a selection %.2f ms, the rows alone %.2f ms\n", firstMs, sameMs,
                selectMs, rowsMs);
    if (failed != failedBefore) std::printf("%s\n", said.c_str());
}

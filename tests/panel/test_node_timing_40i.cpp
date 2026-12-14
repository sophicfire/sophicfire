// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40I (docs/commands/batch40_plan.md): the node timing heat map and "what's slowest". One slow test node (it sleeps)
// and several fast ones: the band's colours, the pass's total, the slowest list and its jump (into a subnet too), the
// threshold, a time from an earlier pass drawn one shade lighter, the block's colour when zoomed out.
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>

#include <chrono>
#include <cstdio>

#include "../timing.h"  // card 56A
#include <thread>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_timing_40i.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 40) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
    QApplication::processEvents();
}

// A test kind that takes Ms milliseconds (it sleeps) and gives Ms.
void registerSleepKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test40i.sleep";
        k.name = "Sleep Test";
        k.category = "Test";
        k.inputs = {Port{"Ms", Type::Number, {Value::number(0)}}};
        k.outputs = {Port{"Out", Type::Number}};
        k.run = [](RunArgs& a, std::string&) {
            const double ms = a.in[0].empty() || !a.in[0][0].asNumber() ? 0 : *a.in[0][0].asNumber();
            if (ms > 0) std::this_thread::sleep_for(std::chrono::microseconds(long(ms * 1000)));
            a.out[0].push_back(Value::number(ms));
            return true;
        };
        registerKind(k);
        return true;
    }();
    (void)done;
}

// Card 41A: each node's measured time set to the given one (the times a test draws from, not the scheduler's).
void pinTimes(Graph& g, const std::vector<NodeId>& ids, const double* times)
{
    for (size_t i = 0; i < ids.size(); ++i)
        if (NodeState* s = g.state(ids[i])) s->ms = times[i];
}

double lightness(const QColor& c) { return 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF(); }

std::vector<QAction*> rowActions(QMenu* m)
{
    std::vector<QAction*> rows;
    for (QAction* a : m->actions())
        if (a->data().isValid()) rows.push_back(a);
    return rows;
}
}  // namespace

void nodeTimingChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerSleepKind();
    const QVariant hadTiming = QSettings().value(QStringLiteral("nodeEditor/timing"));
    const QVariant hadThreshold = QSettings().value(QStringLiteral("nodeEditor/timingThreshold"));
    QSettings().setValue(QStringLiteral("nodeEditor/timing"), false);
    QSettings().remove(QStringLiteral("nodeEditor/timingThreshold"));

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    NodeCanvas* canvas = ed->canvas();
    canvas->setMinimapShown(false);
    CHECK(!ed->timingShown() && ed->timingThreshold() == 1.0);
    CHECK(ed->timingButton() && ed->timingButton()->defaultAction() && !ed->timingButton()->defaultAction()->isChecked());

    // One slow node (150 ms) and four fast ones (none, 0.2, 0.3, 0.5 ms), side by side.
    Graph& g = ed->graph();
    std::vector<NodeId> ids;
    const double times[] = {150, 0, 0.2, 0.3, 0.5};
    for (int i = 0; i < 5; ++i) {
        const QPointF at(260.0 * i, 0);
        ids.push_back(ed->addNode("test40i.sleep", &at));
    }
    ed->edit(QStringLiteral("Set Values"), [&] {
        for (int i = 0; i < 5; ++i) g.setValue(ids[size_t(i)], "Ms", {Value::number(times[i])});
    });
    settle(*ed);
    const NodeId slow = ids[0];
    CHECK(g.state(slow) && g.state(slow)->ms >= 140);
    // Card 41A: what is measured is the sleeps by the clock, and on a busy machine a sleep of 0.2 ms can take several
    // ms (the thread waits to be scheduled again), so the fast nodes crossed the 1 ms line now and then and the shares
    // and shades moved. The real times are checked above (and the pass by the clock below); what follows is about how
    // given times are drawn and listed, so each node's time is set to what its sleep asks for.
    pinTimes(g, ids, times);
    canvas->refreshNodes();

    // Timing off: nothing marked.
    for (NodeId id : ids) CHECK(canvas->item(id) && !canvas->item(id)->look().timed);
    CHECK(!ed->findChild<QPushButton*>(QStringLiteral("nodeTimingStatus"))->isVisible());

    // On (the toolbar's switch, kept in the settings): the slow node marked, the fast ones below 1 ms not.
    ed->timingButton()->defaultAction()->trigger();
    QApplication::processEvents();
    CHECK(ed->timingShown() && QSettings().value(QStringLiteral("nodeEditor/timing")).toBool());
    NodeItem* si = canvas->item(slow);
    CHECK(si && si->look().timed && si->look().timeFresh && si->look().timeText.endsWith(u"ms"));
    for (size_t i = 1; i < 5; ++i) CHECK(!canvas->item(ids[i])->look().timed);
    // Its colour is of nearly all the graph's time: the dark end of the ramp.
    const NodeEditorWindow::NodeTiming st = ed->nodeTiming(slow);
    CHECK(st.known && st.fresh && st.share > 0.95);
    CHECK(si->look().timeColour == nodeTimingColour(st.share, true));
    CHECK(lightness(si->look().timeColour) < 0.4);
    // Drawn: the band under the title bar in that colour (100 %).
    canvas->resetTransform();
    canvas->centerOn(si->mapToScene(QPointF(NodeItem::kWidth / 2, 40)));
    canvas->viewport()->repaint();
    {
        const QImage img = canvas->viewport()->grab().toImage();
        const QPoint band = canvas->mapFromScene(si->mapToScene(QPointF(NodeItem::kWidth / 2, NodeItem::kHead + 2)));
        CHECK(img.pixelColor(band) == si->look().timeColour);
        // The time's tab above the node's top right corner, in the same colour at its edge.
        const QPoint tab = canvas->mapFromScene(si->mapToScene(QPointF(NodeItem::kWidth - 5, -NodeItem::kTimeLift / 2)));
        CHECK(img.pixelColor(tab) == si->look().timeColour);
    }

    // The threshold: every node marked; the fast ones lighter than the slow one, a longer one darker than a shorter one.
    ed->setTimingThreshold(0);
    CHECK(QSettings().value(QStringLiteral("nodeEditor/timingThreshold")).toDouble() == 0);
    for (NodeId id : ids) CHECK(canvas->item(id)->look().timed);
    CHECK(lightness(canvas->item(ids[1])->look().timeColour) > lightness(si->look().timeColour) + 0.3);
    CHECK(lightness(canvas->item(ids[4])->look().timeColour) <= lightness(canvas->item(ids[2])->look().timeColour));
    ed->setTimingThreshold(1000);  // above the slow one: none marked
    for (NodeId id : ids) CHECK(!canvas->item(id)->look().timed);
    ed->setTimingThreshold(1);

    // The pass: five nodes, the slow one's time nearly all of it; by the clock at least that.
    NodeEditorWindow::Profile p = ed->profile();
    CHECK(p.any && !p.computing && p.passNodes == 5 && p.nodes == 5);
    CHECK(p.passMs >= 150 && p.passMs < testing::loadScaled(0.4) * 1000 && p.wallMs >= p.passMs * 0.9);  // card 56A: the upper end a runaway guard
    CHECK(!p.rows.empty() && p.rows[0].id == slow && p.rows[0].fresh && p.rows[0].share > 0.95 && p.rows[0].items == 1);
    CHECK(p.rows.size() == 5 && p.rows[1].ms >= p.rows[2].ms && p.rows[4].ms <= p.rows[3].ms);
    CHECK(p.rows[0].name == u"Sleep Test" && p.rows[0].where.isEmpty() && p.rows[0].path.empty());

    // The status line: the total and the slowest; a click selects it and shows it.
    auto* status = ed->findChild<QPushButton*>(QStringLiteral("nodeTimingStatus"));
    CHECK(status && status->isVisible() && status->text().contains(u"5") && status->text().contains(u"Sleep Test"));
    CHECK(ed->timingSummary() == status->text());
    canvas->selectNodes({ids[3]});
    canvas->centerOn(QPointF(-3000, -3000));
    status->click();
    QApplication::processEvents();
    CHECK(ed->selectedNodes() == std::vector<NodeId>{slow});
    CHECK(canvas->mapToScene(canvas->viewport()->rect()).boundingRect().contains(si->sceneBoundingRect().center()));

    // Change a fast node: only it is computed again. The slow node keeps its time, one shade lighter (an earlier pass).
    const QColor before = si->look().timeColour;
    ed->edit(QStringLiteral("Set Value"), [&] { g.setValue(ids[4], "Ms", {Value::number(2)}); });
    settle(*ed);
    CHECK(g.state(ids[4])->ms >= 1.5);  // by the clock: at least its sleep (more when the machine is busy)
    g.state(ids[4])->ms = 2;            // card 41A: as above, the time it asks for from here on
    ed->setTimingShown(false);          // (off and on: the marks and the status line read the times again)
    ed->setTimingShown(true);
    p = ed->profile();
    CHECK(p.passNodes == 1 && p.passMs == 2);
    CHECK(p.rows[0].id == slow && !p.rows[0].fresh);
    si = canvas->item(slow);
    CHECK(si->look().timed && !si->look().timeFresh);
    CHECK(si->look().timeColour == nodeTimingColour(ed->nodeTiming(slow).share, false));
    CHECK(lightness(si->look().timeColour) > lightness(before) + 0.1);
    CHECK(canvas->item(ids[4])->look().timed && canvas->item(ids[4])->look().timeFresh);
    CHECK(status->text() == ed->timingSummary() && status->text().contains(NodeEditorWindow::timeText(g.state(ids[4])->ms)));
    // Recompute: fresh again.
    ed->edit(QStringLiteral("Recompute"), [&] { g.markAllDirty(); });
    settle(*ed);
    CHECK(canvas->item(slow)->look().timeFresh && ed->profile().passNodes == 5);

    // The list beside the switch: the slowest first; a row jumps to its node.
    ed->fillTimingMenu();
    std::vector<QAction*> rows = rowActions(ed->timingMenu());
    CHECK(rows.size() == 5);
    CHECK(!rows.empty() && rows[0]->data().toLongLong() == qint64(slow) && rows[0]->text().contains(u"Sleep Test") && rows[0]->text().contains(u"%"));
    canvas->selectNodes({ids[2]});
    if (!rows.empty()) rows[0]->trigger();
    QApplication::processEvents();
    CHECK(ed->selectedNodes() == std::vector<NodeId>{slow});

    // In a subnet: the subnet shows everything inside it (Σ), the list names the subnet, and its row goes inside.
    const NodeId sub = ed->makeSubnet({slow, ids[1]}, QStringLiteral("Slow Part"));
    CHECK(sub != 0);
    settle(*ed);
    p = ed->profile();
    CHECK(!p.rows.empty() && p.rows[0].path == std::vector<NodeId>{sub} && p.rows[0].where == u"Slow Part" && p.rows[0].fresh);
    CHECK(p.rows[0].ms >= 140 && p.passNodes >= 2 && p.nodes == 5);  // the two inside counted, not the subnet itself
    NodeItem* subItem = canvas->item(sub);
    CHECK(subItem && subItem->look().timed && subItem->look().timeText.startsWith(QStringLiteral("Σ ")));
    CHECK(ed->nodeTiming(sub).container && ed->nodeTiming(sub).ms >= p.rows[0].ms);
    const NodeId innerSlow = p.rows.empty() ? 0 : p.rows[0].id;
    ed->fillTimingMenu();
    rows = rowActions(ed->timingMenu());
    CHECK(!rows.empty() && rows[0]->text().contains(u"Slow Part"));
    if (!rows.empty()) rows[0]->trigger();
    QApplication::processEvents();
    CHECK(ed->subnetDepth() == 1 && ed->graph().node(innerSlow) && ed->selectedNodes() == std::vector<NodeId>{innerSlow});
    // Inside, the slow node is marked as on the top graph.
    if (NodeItem* in = canvas->item(innerSlow)) CHECK(in->look().timed && in->look().timeFresh);
    else CHECK(false);
    // From inside, a row on the top graph goes back out.
    p = ed->profile(0);
    const NodeEditorWindow::ProfileRow* top = nullptr;
    for (const auto& r : p.rows)
        if (r.path.empty() && !top) top = &r;
    CHECK(top && ed->goToNode(top->path, top->id) && ed->subnetDepth() == 0 && ed->selectedNodes() == std::vector<NodeId>{top->id});
    ed->exitSubnet(99);
    QApplication::processEvents();

    // Zoomed out to a block: the block is the time's colour; a node below the threshold is greyed.
    canvas->resetTransform();
    canvas->scale(0.25, 0.25);
    subItem = canvas->item(sub);
    canvas->centerOn(subItem->sceneBoundingRect().center());
    canvas->viewport()->repaint();
    {
        const QImage img = canvas->viewport()->grab().toImage();
        const QPoint mid = canvas->mapFromScene(subItem->mapToScene(QPointF(NodeItem::kWidth / 2, subItem->size().height() * 0.15)));
        CHECK(img.pixelColor(mid) == subItem->look().timeColour);
    }

    // Off again: nothing marked, the status line hidden; the switch is remembered off.
    ed->setTimingShown(false);
    CHECK(!canvas->item(sub)->look().timed && !status->isVisible() && !QSettings().value(QStringLiteral("nodeEditor/timing")).toBool());
    ed->close();
    ed.reset();
    // A new window reads the switch back.
    QSettings().setValue(QStringLiteral("nodeEditor/timing"), true);
    {
        NodeEditorWindow again(h);
        CHECK(again.timingShown() && again.timingButton()->defaultAction()->isChecked());
    }
    if (hadTiming.isValid()) QSettings().setValue(QStringLiteral("nodeEditor/timing"), hadTiming);
    else QSettings().remove(QStringLiteral("nodeEditor/timing"));
    if (hadThreshold.isValid()) QSettings().setValue(QStringLiteral("nodeEditor/timingThreshold"), hadThreshold);
    else QSettings().remove(QStringLiteral("nodeEditor/timingThreshold"));
}

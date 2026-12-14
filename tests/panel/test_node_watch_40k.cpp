// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40K (docs/commands/batch40_plan.md): watching a port's value. A test kind that gives Count numbers a run (a list
// output, so several counts make a tree): a watch on its output and on an input; the bubble's text following the
// recompute (items, branches, the first items), the node not computed again for a watch; undo and redo; dragging the
// bubble and its x; the file keeping the watches (same format version); the limit of 12 and the greyed menu row; a dot
// when zoomed out; the list under the side panel (inside a subnet too), a row going to the port.
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>

#include <algorithm>
#include <cstdio>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "NodeWatch.h"
#include "core/Document.h"
#include "core/nodes/NodeFile.h"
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
        std::printf("  FAIL test_node_watch_40k.cpp line %d: %s\n", line, what);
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

void mouse(QWidget* w, QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held)
{
    QMouseEvent e(type, at, w->mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}

// Count numbers 0 .. Count-1 a run.
void registerSeriesKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test40k.series";
        k.name = "Series Watch Test";
        k.category = "Test";
        k.inputs = {Port{"Count", Type::Number, {Value::number(3)}}};
        Port out{"Out", Type::Number};
        out.list = true;
        k.outputs = {out};
        k.run = [](RunArgs& a, std::string&) {
            const int n = a.in[0].empty() || !a.in[0][0].asNumber() ? 0 : int(*a.in[0][0].asNumber());
            for (int i = 0; i < n; ++i) a.out[0].push_back(Value::number(i));
            return true;
        };
        registerKind(k);
        return true;
    }();
    (void)done;
}

std::string fileVersion(const std::string& text)
{
    const size_t at = text.find("\"version\"");
    if (at == std::string::npos) return {};
    const size_t colon = text.find(':', at);
    const size_t end = text.find_first_of(",}", colon);
    QString v = QString::fromStdString(text.substr(colon + 1, end - colon - 1)).trimmed();
    return v.toStdString();
}
}  // namespace

void nodeWatchChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerSeriesKind();

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    std::string kept;
    h.graphChanged = [&](const std::string& json) { kept = json; };
    h.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    NodeCanvas* canvas = ed->canvas();
    canvas->setMinimapShown(false);
    Graph& g = ed->graph();

    const QPointF at0(0, 0);
    const NodeId a = ed->addNode("test40k.series", &at0);
    settle(*ed);
    CHECK(a != 0);
    CHECK(ed->watchCount() == 0);
    CHECK(ed->watchPanel() && ed->watchPanel()->isHidden());
    const std::string versionBefore = fileVersion(writeGraph(g, 0));

    // ---- the port's menu offers it; watching is one undo step and computes nothing.
    {
        QMenu menu;
        canvas->addWatchActions(menu, a, false, 0);
        QAction* on = menu.findChild<QAction*>(QStringLiteral("nodeWatchOn"));
        CHECK(on && on->isEnabled());
        const unsigned rev = g.state(a) ? g.state(a)->revision : 0;
        if (on) on->trigger();
        settle(*ed);
        CHECK(ed->watching(a, false, "Out"));
        CHECK(g.node(a)->props.count("watch.out.Out") == 1);
        CHECK((g.state(a) ? g.state(a)->revision : 0) == rev);  // not computed again
        QMenu again;
        canvas->addWatchActions(again, a, false, 0);
        CHECK(again.findChild<QAction*>(QStringLiteral("nodeWatchOff")) != nullptr);
    }
    WatchItem* w = canvas->watchItem(a, "watch.out.Out");
    CHECK(w != nullptr);
    if (w) {
        CHECK(w->content().computed && w->content().items == 3 && w->content().branches == 1);
        CHECK(w->content().lines.size() == 3 && w->content().lines.value(0) == QStringLiteral("0") && w->content().lines.value(2) == QStringLiteral("2"));
        CHECK(w->content().head.contains(QStringLiteral("Out")) || w->content().head.contains(NodeEditorWindow::nodeWord("Out")));
        // Beside the output port, the card to its right.
        const NodeItem* ni = canvas->item(a);
        CHECK(ni && QLineF(w->pos(), ni->portPos(false, 0)).length() < 0.01);
        CHECK(w->cardRect().left() > 0);
    }
    // The list under the side panel shows it.
    CHECK(ed->watchPanel() && !ed->watchPanel()->isHidden());
    CHECK(ed->watchListWidget() && ed->watchListWidget()->count() == 1);

    // ---- it follows a recompute: more items, then a tree (several counts: a branch a run).
    ed->edit(QStringLiteral("Count"), [&] { g.setValue(a, "Count", {Value::number(7)}); });
    settle(*ed);
    w = canvas->watchItem(a, "watch.out.Out");
    CHECK(w && w->content().items == 7 && w->content().lines.size() == 5);  // 4 items and "... and 3 more"
    ed->edit(QStringLiteral("Counts"), [&] { g.setValue(a, "Count", {Value::number(2), Value::number(5), Value::number(1), Value::number(4)}); });
    settle(*ed);
    w = canvas->watchItem(a, "watch.out.Out");
    CHECK(w && w->content().items == 12 && w->content().branches == 4);
    CHECK(w && w->content().lines.size() == 4);  // 3 branches and "... 1 more branches"
    CHECK(w && w->content().lines.value(1).startsWith(QStringLiteral("{0;1} (5): 0; 1; 2; 3 …")));
    // An input watched: what it receives.
    CHECK(ed->setWatch(a, true, "Count", true));
    WatchItem* wi = canvas->watchItem(a, "watch.in.Count");
    CHECK(wi && wi->content().items == 4 && wi->cardRect().right() < 0);  // the card left of the input
    CHECK(ed->watchCount() == 2 && ed->watchListWidget()->count() == 2);

    // ---- undo and redo
    CHECK(ed->undo());
    CHECK(!ed->watching(a, true, "Count") && !canvas->watchItem(a, "watch.in.Count"));
    CHECK(ed->redo());
    CHECK(ed->watching(a, true, "Count") && canvas->watchItem(a, "watch.in.Count"));
    settle(*ed);

    // ---- dragging the bubble moves it (one step); its x takes the watch off.
    canvas->resetTransform();
    canvas->centerOn(canvas->watchItem(a, "watch.out.Out")->sceneBoundingRect().center());
    QApplication::processEvents();
    w = canvas->watchItem(a, "watch.out.Out");
    if (w) {
        CHECK(!w->dotOnly());
        const QPointF before = w->spec().offset;
        const QPointF grab = canvas->mapFromScene(w->mapToScene(w->cardRect().center() + QPointF(-30, 0)));
        QWidget* vp = canvas->viewport();
        mouse(vp, QEvent::MouseButtonPress, grab, Qt::LeftButton, Qt::LeftButton);
        for (int i = 1; i <= 5; ++i) mouse(vp, QEvent::MouseMove, grab + QPointF(8 * i, 6 * i), Qt::NoButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, grab + QPointF(40, 30), Qt::LeftButton, Qt::NoButton);
        settle(*ed);
        w = canvas->watchItem(a, "watch.out.Out");
        CHECK(w && QLineF(w->spec().offset, before + QPointF(40, 30)).length() < 1.5);
        CHECK(g.node(a)->prop("watch.out.Out") == nodewatch::offsetText(before + QPointF(40, 30)) ||
              QLineF(nodewatch::readOffset(g.node(a)->prop("watch.out.Out"), false), before + QPointF(40, 30)).length() < 1.5);
        CHECK(ed->undo());  // the move undone: back where it was
        w = canvas->watchItem(a, "watch.out.Out");
        CHECK(w && QLineF(w->spec().offset, before).length() < 0.01);
        CHECK(ed->redo());
        settle(*ed);
    }
    {
        WatchItem* x = canvas->watchItem(a, "watch.in.Count");
        CHECK(x != nullptr);
        if (x) {
            canvas->centerOn(x->sceneBoundingRect().center());
            QApplication::processEvents();
            const QPointF close = canvas->mapFromScene(x->mapToScene(x->closeRect().center()));
            mouse(canvas->viewport(), QEvent::MouseButtonPress, close, Qt::LeftButton, Qt::LeftButton);
            mouse(canvas->viewport(), QEvent::MouseButtonRelease, close, Qt::LeftButton, Qt::NoButton);
            settle(*ed);
            CHECK(!ed->watching(a, true, "Count") && !canvas->watchItem(a, "watch.in.Count"));
            CHECK(ed->watchCount() == 1);
        }
    }

    // ---- zoomed out (card 40H's tiers): a dot.
    {
        canvas->resetTransform();
        canvas->scale(0.45, 0.45);
        QApplication::processEvents();
        w = canvas->watchItem(a, "watch.out.Out");
        CHECK(w && w->dotOnly());
        CHECK(w && w->shape().boundingRect().width() < 20);
        canvas->scale(0.25 / 0.45, 0.25 / 0.45);
        CHECK(w && w->dotOnly());
        canvas->resetTransform();
        CHECK(w && !w->dotOnly());
    }

    // ---- saved in the file, the format's version as before; read back with the bubble.
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("watch.dnnodes"));
        CHECK(ed->saveTo(path));
        const std::string text = writeGraph(g, 0);
        CHECK(text.find("watch.out.Out") != std::string::npos);
        CHECK(!versionBefore.empty() && fileVersion(text) == versionBefore);
        CHECK(kept.find("watch.out.Out") != std::string::npos);  // the document keeps it too
        auto ed2 = std::make_unique<NodeEditorWindow>(h);
        ed2->resize(900, 600);
        ed2->show();
        CHECK(ed2->loadFrom(path));
        settle(*ed2);
        CHECK(ed2->watchCount() == 1);
        WatchItem* w2 = ed2->canvas()->watchItem(a, "watch.out.Out");
        CHECK(w2 && w2->content().items == 12);
        CHECK(w2 && w && QLineF(w2->spec().offset, w->spec().offset).length() < 0.01);
        ed2->close();
    }

    // ---- at most 12: a 13th is refused, the menu row greyed.
    std::vector<NodeId> more;
    for (int i = 0; i < 6; ++i) {
        const QPointF at(0, 260.0 * (i + 1));
        more.push_back(ed->addNode("test40k.series", &at));
    }
    settle(*ed);
    for (int i = 0; i < 5; ++i) CHECK(ed->setWatch(more[size_t(i)], false, "Out", true) && ed->setWatch(more[size_t(i)], true, "Count", true));
    CHECK(ed->setWatch(more[5], false, "Out", true));
    CHECK(ed->watchCount() == 12);
    CHECK(canvas->watchItems().size() == 12);
    {
        QString why;
        CHECK(!ed->setWatch(more[5], true, "Count", true, &why));
        CHECK(why.contains(QStringLiteral("12")));
        CHECK(ed->watchCount() == 12);
        QMenu menu;
        canvas->addWatchActions(menu, more[5], true, 0);
        QAction* on = menu.findChild<QAction*>(QStringLiteral("nodeWatchOn"));
        CHECK(on && !on->isEnabled());
        // Unknown ports are refused with the ports there are.
        CHECK(!ed->setWatch(more[5], false, "Nope", true, &why) && why.contains(QStringLiteral("Out")));
    }
    for (int i = 0; i < 6; ++i) {
        ed->setWatch(more[size_t(i)], false, "Out", false);
        ed->setWatch(more[size_t(i)], true, "Count", false);
    }
    CHECK(ed->watchCount() == 1);

    // ---- removing the node removes its bubble.
    {
        const QPointF at(600, 0);
        const NodeId gone = ed->addNode("test40k.series", &at);
        CHECK(ed->setWatch(gone, false, "Out", true));
        CHECK(canvas->watchItem(gone, "watch.out.Out") != nullptr);
        ed->edit(QStringLiteral("Remove"), [&] { g.remove(gone); });
        CHECK(canvas->watchItem(gone, "watch.out.Out") == nullptr);
        CHECK(ed->watchCount() == 1);
    }

    // ---- inside a subnet: listed with its path; the row goes in to it.
    {
        const QPointF at(300, 0);
        const NodeId b = ed->addNode("test40k.series", &at);
        CHECK(ed->setWatch(b, false, "Out", true));
        settle(*ed);
        const NodeId sub = ed->makeSubnet({b}, QStringLiteral("Watched Part"));
        settle(*ed);
        CHECK(sub != 0);
        const auto rows = ed->watchList();
        CHECK(rows.size() == 2);
        const auto inner = std::find_if(rows.begin(), rows.end(), [&](const NodeEditorWindow::WatchRow& r) { return !r.path.empty(); });
        CHECK(inner != rows.end() && inner->path == std::vector<NodeId>{sub} && inner->where == QStringLiteral("Watched Part"));
        CHECK(ed->watchListWidget()->count() == 2);
        // The second row (inside the subnet) is clicked.
        int row = -1;
        for (int i = 0; i < ed->watchListWidget()->count(); ++i)
            if (ed->watchListWidget()->item(i)->text().contains(QStringLiteral("Watched Part"))) row = i;
        CHECK(row >= 0);
        if (row >= 0 && inner != rows.end()) {
            emit ed->watchListWidget()->itemClicked(ed->watchListWidget()->item(row));
            settle(*ed);
            CHECK(ed->subnetDepth() == 1);
            CHECK(ed->selectedNodes() == std::vector<NodeId>{inner->id});
            WatchItem* in = canvas->watchItem(inner->id, "watch.out.Out");
            CHECK(in && in->content().computed && in->content().items == 3);
            // Inside, the limit counts this graph's watches; watching here is kept in the subnet.
            CHECK(ed->watchCount() == 1);
            CHECK(ed->setWatch(inner->id, false, "Out", false));
            ed->exitSubnet();
            CHECK(ed->watchList().size() == 1);
        }
        // Back to the top: a row of the top graph goes to its node.
        if (ed->watchListWidget()->count() == 1) {
            emit ed->watchListWidget()->itemClicked(ed->watchListWidget()->item(0));
            CHECK(ed->subnetDepth() == 0 && ed->selectedNodes() == std::vector<NodeId>{a});
        }
    }

    // ---- what a geometry item says: its kind and box.
    {
        auto line = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 5, 0));
        const QString t = nodewatch::itemText(Value::geometry(line));
        CHECK(t.contains(QStringLiteral("Curve")) && t.contains(QStringLiteral("10")) && t.contains(QStringLiteral("5")));
    }
    ed->close();
}

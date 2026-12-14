// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40L (docs/commands/batch40_plan.md): several nodes' preview at once (P, the canvas's setPreview, the eye dragged
// over nodes), each one undo step; Selected Only (the viewports draw only the selected nodes' results; kept in the
// settings, each node's own preview untouched); freezing (Shift+B): a frozen node keeps its result when what feeds it
// changes, drawn striped with "Frozen" below, saved in the file, undone; thawed it computes again; a pass with a frozen
// node ends.
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsScene>

#include <algorithm>
#include <cstdio>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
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
        std::printf("  FAIL test_node_preview_freeze_40l.cpp line %d: %s\n", line, what);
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

void key(QWidget* w, int k, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QKeyEvent press(QEvent::KeyPress, k, mods);
    QApplication::sendEvent(w, &press);
    QKeyEvent release(QEvent::KeyRelease, k, mods);
    QApplication::sendEvent(w, &release);
}

double numOf(const Graph& g, NodeId id)
{
    const NodeState* s = g.state(id);
    return s && !s->outputs.empty() && !s->outputs[0].empty() && s->outputs[0][0].asNumber() ? *s->outputs[0][0].asNumber() : -1e300;
}
}  // namespace

void nodePreviewFreezeChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    const QVariant hadOnly = QSettings().value(QStringLiteral("nodeEditor/previewSelectedOnly"));
    QSettings().setValue(QStringLiteral("nodeEditor/previewSelectedOnly"), false);

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    std::string kept;
    h.graphChanged = [&](const std::string& json) { kept = json; };
    int previewCalls = 0;
    h.previewChanged = [&] { ++previewCalls; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    NodeCanvas* canvas = ed->canvas();
    canvas->setMinimapShown(false);
    Graph& g = ed->graph();

    // a (number) -> b (x*2) -> c (x+1), side by side.
    const QPointF pa(0, 0), pb(260, 0), pc(520, 0);
    const NodeId a = ed->addNode("number", &pa), b = ed->addNode("expression", &pb), c = ed->addNode("expression", &pc);
    ed->edit(QStringLiteral("Wire"), [&] {
        g.setValue(a, "Value", {Value::number(3)});
        g.setValue(b, "Expression", {Value::text("x*2")});
        g.setValue(c, "Expression", {Value::text("x+1")});
        g.connect(a, "Value", b, "x");
        g.connect(b, "Result", c, "x");
    });
    settle(*ed);
    CHECK(numOf(g, b) == 6 && numOf(g, c) == 7);
    CHECK(ed->previewedNodes().size() == 3);
    CHECK(ed->previewSelectedAction() && !ed->previewSelectedOnly());

    // ---- P: the selected nodes' preview off, one undo step; again: on.
    ed->selectNodes({b, c});
    key(canvas, Qt::Key_P);
    CHECK(g.node(a)->preview && !g.node(b)->preview && !g.node(c)->preview);
    CHECK(ed->previewedNodes() == std::vector<NodeId>{a});
    CHECK(ed->undo());
    CHECK(g.node(b)->preview && g.node(c)->preview);
    CHECK(ed->redo());
    CHECK(!g.node(b)->preview && !g.node(c)->preview);
    ed->selectNodes({b, c});  // redo does not put the selection back
    key(canvas, Qt::Key_P);  // all off: on
    CHECK(g.node(b)->preview && g.node(c)->preview);
    // Mixed: one on, one off -> all on; the canvas call with a value sets it.
    canvas->setPreview({b}, false);
    ed->selectNodes({b, c});
    key(canvas, Qt::Key_P);
    CHECK(g.node(b)->preview && g.node(c)->preview);
    canvas->setPreview({a, b, c}, false);
    CHECK(!g.node(a)->preview && !g.node(b)->preview && !g.node(c)->preview && ed->previewedNodes().empty());
    CHECK(ed->undo());
    CHECK(g.node(a)->preview && g.node(b)->preview && g.node(c)->preview);

    // ---- the eye held and dragged over the other two: all three off, one undo step.
    {
        ed->selectNodes({});
        canvas->resetTransform();
        canvas->centerOn(QPointF(355, 40));
        QApplication::processEvents();
        QWidget* vp = canvas->viewport();
        NodeItem* ia = canvas->item(a);
        NodeItem* ib = canvas->item(b);
        NodeItem* ic = canvas->item(c);
        CHECK(ia && ib && ic);
        if (ia && ib && ic) {
            const QPointF eye = canvas->mapFromScene(ia->mapToScene(ia->eyeButton()));
            const QPointF overB = canvas->mapFromScene(ib->mapToScene(QPointF(NodeItem::kWidth / 2, 40)));
            const QPointF overC = canvas->mapFromScene(ic->mapToScene(QPointF(NodeItem::kWidth / 2, 40)));
            mouse(vp, QEvent::MouseButtonPress, eye, Qt::LeftButton, Qt::LeftButton);
            CHECK(!g.node(a)->preview);
            for (int i = 1; i <= 8; ++i) mouse(vp, QEvent::MouseMove, eye + (overB - eye) * (i / 8.0), Qt::NoButton, Qt::LeftButton);
            CHECK(!g.node(b)->preview && g.node(c)->preview);
            for (int i = 1; i <= 8; ++i) mouse(vp, QEvent::MouseMove, overB + (overC - overB) * (i / 8.0), Qt::NoButton, Qt::LeftButton);
            mouse(vp, QEvent::MouseButtonRelease, overC, Qt::LeftButton, Qt::NoButton);
            QApplication::processEvents();
            CHECK(!g.node(a)->preview && !g.node(b)->preview && !g.node(c)->preview);
            CHECK(ia->pos() == pa && ib->pos() == pb && ic->pos() == pc);  // nothing dragged along
            CHECK(ed->undo());  // one step for the whole drag
            CHECK(g.node(a)->preview && g.node(b)->preview && g.node(c)->preview);
            // A plain click on the eye still switches only that node.
            // Card 41A: undo reads the graph again and the canvas makes every node item anew (viewChanged ->
            // resetItems), so the item is looked up again here. Kept from before the undo, `ib` pointed at freed
            // memory: mostly the new item for b happened to be made in the same place, but when other threads were
            // allocating too (a busy machine) it was not, and the click went to whatever item was there now (the new
            // a or c: "a off" instead of "b off") or the test crashed reading the old item.
            ib = canvas->item(b);
            const QPointF eyeB = ib ? canvas->mapFromScene(ib->mapToScene(ib->eyeButton())) : QPointF(-1000, -1000);
            CHECK(ib != nullptr);
            CHECK(!canvas->scene()->mouseGrabberItem());
            CHECK(canvas->itemAt(eyeB.toPoint()) == static_cast<QGraphicsItem*>(ib));
            mouse(vp, QEvent::MouseButtonPress, eyeB, Qt::LeftButton, Qt::LeftButton);
            mouse(vp, QEvent::MouseButtonRelease, eyeB, Qt::LeftButton, Qt::NoButton);
            CHECK(g.node(a)->preview && !g.node(b)->preview && g.node(c)->preview);
            CHECK(ed->undo());
        }
    }

    // ---- Selected Only: only the selected nodes' results; the nodes' own previews untouched; kept in the settings.
    {
        const int before = previewCalls;
        ed->setPreviewSelectedOnly(true);
        CHECK(ed->previewSelectedOnly() && previewCalls > before);
        CHECK(QSettings().value(QStringLiteral("nodeEditor/previewSelectedOnly")).toBool());
        CHECK(ed->previewedNodes().empty());  // nothing selected
        ed->selectNodes({b});
        CHECK(ed->previewedNodes() == std::vector<NodeId>{b});
        ed->selectNodes({b, c});
        CHECK(ed->previewedNodes().size() == 2);
        canvas->setPreview({c}, false);  // its own preview off: not drawn even when selected
        CHECK(ed->previewedNodes() == std::vector<NodeId>{b});
        CHECK(ed->undo());
        CHECK(g.node(a)->preview && g.node(b)->preview && g.node(c)->preview);
        // A new window reads it back.
        auto ed2 = std::make_unique<NodeEditorWindow>(h);
        CHECK(ed2->previewSelectedOnly());
        ed2.reset();
        ed->setPreviewSelectedOnly(false);
        CHECK(!QSettings().value(QStringLiteral("nodeEditor/previewSelectedOnly")).toBool());
        CHECK(ed->previewedNodes().size() == 3);
        ed->selectNodes({});
    }

    // ---- freezing: Shift+B on the selection; undo and redo.
    const unsigned rb = g.state(b)->revision, rc = g.state(c)->revision;
    ed->selectNodes({b});
    key(canvas, Qt::Key_B, Qt::ShiftModifier);
    CHECK(g.node(b)->frozen && !g.node(b)->bypass);
    CHECK(ed->undo());
    CHECK(!g.node(b)->frozen);
    CHECK(ed->redo());
    CHECK(g.node(b)->frozen);
    settle(*ed);
    CHECK(!ed->computing());
    CHECK(g.state(b)->revision == rb);  // freezing computes nothing
    // Drawn: the look says frozen, the footer says so.
    {
        const NodeItem::Look& L = canvas->item(b)->look();
        CHECK(L.frozen && L.footer == qtr("Frozen"));
        CHECK(!canvas->item(c)->look().frozen);
        // Drawn at the three detail tiers without trouble; frozen stripes are blue-grey on the body.
        for (double z : {1.0, 0.45, 0.25}) {
            canvas->resetTransform();
            canvas->scale(z, z);
            canvas->centerOn(canvas->item(b)->sceneBoundingRect().center());
            QApplication::processEvents();
            const QImage img = canvas->viewport()->grab().toImage();
            CHECK(!img.isNull());
            if (z == 1.0) {
                // On b's body (below the band) many pixels bluer than they are red; on c's (not frozen) few.
                auto bluish = [&](NodeId id) {
                    const QRect r = canvas->mapFromScene(canvas->item(id)->sceneBoundingRect()).boundingRect();
                    const double sx = double(img.width()) / canvas->viewport()->width(), sy = double(img.height()) / canvas->viewport()->height();
                    int n = 0;
                    for (int y = r.top() + 30; y < r.bottom() - 4; y += 2)
                        for (int x = r.left() + 10; x < r.right() - 10; x += 2) {
                            const int ix = int(x * sx), iy = int(y * sy);
                            if (ix < 0 || iy < 0 || ix >= img.width() || iy >= img.height()) continue;
                            const QColor px = img.pixelColor(ix, iy);
                            if (px.blue() > px.red() + 18) ++n;
                        }
                    return n;
                };
                const int nb = bluish(b), nc = bluish(c);
                CHECK(nb > nc + 20);
                if (!(nb > nc + 20)) std::printf("  bluish pixels: frozen %d, not frozen %d\n", nb, nc);
            }
        }
        canvas->resetTransform();
    }
    // A change upstream: b keeps 6, c is not computed again; the pass ends.
    ed->edit(QStringLiteral("Value"), [&] { g.setValue(a, "Value", {Value::number(10)}); });
    settle(*ed);
    CHECK(!ed->computing());
    CHECK(numOf(g, a) == 10 && numOf(g, b) == 6 && numOf(g, c) == 7);
    CHECK(g.state(b)->revision == rb && g.state(c)->revision == rc);
    // Recompute: everything dirty, the frozen one still keeps its result, and the pass ends.
    ed->edit(QStringLiteral("Recompute"), [&] { g.markAllDirty(); });
    settle(*ed);
    CHECK(!ed->computing() && !g.anyDirty());
    CHECK(numOf(g, b) == 6 && numOf(g, c) == 7 && g.state(b)->revision == rb);
    // Undo the value change and redo it: b still keeps its result (states kept through undo).
    CHECK(ed->undo());  // the recompute
    CHECK(ed->undo());  // the value
    settle(*ed);
    CHECK(numOf(g, a) == 3 && numOf(g, b) == 6);
    CHECK(ed->redo());
    CHECK(ed->redo());
    settle(*ed);
    CHECK(numOf(g, a) == 10 && numOf(g, b) == 6 && g.node(b)->frozen);

    // ---- the file: "frozen" written only for it; read back frozen (it computes once, having no result yet).
    {
        CHECK(kept.find("\"frozen\"") != std::string::npos);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("frozen.dnnodes"));
        CHECK(ed->saveTo(path));
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        CHECK(text.count("\"frozen\"") == 1);
        auto ed2 = std::make_unique<NodeEditorWindow>(h);
        ed2->resize(900, 600);
        ed2->show();
        CHECK(ed2->loadFrom(path));
        settle(*ed2);
        const Graph& g2 = ed2->graph();
        CHECK(g2.node(b) && g2.node(b)->frozen && !g2.node(a)->frozen && !g2.node(c)->frozen);
        CHECK(numOf(g2, b) == 20 && numOf(g2, c) == 21);  // computed once from a = 10
        CHECK(!ed2->computing());
        ed2->close();
    }

    // ---- thawed (the canvas call, as MCP's freeze on=false): it and c compute from a = 10.
    canvas->setFrozen({b}, false);
    settle(*ed);
    CHECK(!g.node(b)->frozen && numOf(g, b) == 20 && numOf(g, c) == 21 && g.state(b)->revision > rb);
    CHECK(canvas->item(b)->look().footer != qtr("Frozen"));
    CHECK(ed->undo());
    settle(*ed);
    CHECK(g.node(b)->frozen);
    // Toggle on a mixed selection: all frozen; then all thawed.
    ed->selectNodes({b, c});
    key(canvas, Qt::Key_B, Qt::ShiftModifier);
    CHECK(g.node(b)->frozen && g.node(c)->frozen);
    key(canvas, Qt::Key_B, Qt::ShiftModifier);
    CHECK(!g.node(b)->frozen && !g.node(c)->frozen);
    settle(*ed);
    CHECK(!ed->computing() && numOf(g, c) == 21);
    // B alone still bypasses.
    ed->selectNodes({c});
    key(canvas, Qt::Key_B);
    CHECK(g.node(c)->bypass && !g.node(c)->frozen);
    CHECK(ed->undo());

    ed->close();
    if (hadOnly.isValid()) QSettings().setValue(QStringLiteral("nodeEditor/previewSelectedOnly"), hadOnly);
    else QSettings().remove(QStringLiteral("nodeEditor/previewSelectedOnly"));
}

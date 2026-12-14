// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40H (docs/commands/batch40_plan.md): the node canvas draws less as it zooms out. Full detail from 60 %, the band,
// name and port dots from 30 %, a coloured block below; what a node draws is worked out when something changed, not
// every frame. Checks: the three levels draw what they should; selecting, wiring, box selection and a reroute by double
// click work at 25 %; zooming changes neither the graph nor its undo; the kept look follows edits and results.
#include <QApplication>
#include <QElapsedTimer>
#include <QGraphicsScene>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>

#include <cstdio>
#include <cstdlib>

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
        std::printf("  FAIL test_node_canvas_lod_40h.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void mouse(QWidget* w, QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held)
{
    QMouseEvent e(type, at, w->mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}

void drag(NodeCanvas* c, const QPointF& from, const QPointF& to)
{
    QWidget* vp = c->viewport();
    mouse(vp, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    for (int i = 1; i <= 6; ++i) mouse(vp, QEvent::MouseMove, from + (to - from) * (i / 6.0), Qt::NoButton, Qt::LeftButton);
    mouse(vp, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
}

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 30) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
}

void zoomTo(NodeCanvas* c, double z, const QPointF& centre)
{
    c->resetTransform();
    c->scale(z, z);
    c->centerOn(centre);
    QApplication::processEvents();
}

QImage shot(NodeCanvas* c) { return c->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32); }

// Pixels inside a rectangle (viewport pixels) that are not the body's plain colour: port names, fields, the footer.
int markedPixels(const QImage& img, const QRect& r)
{
    const QColor body(248, 249, 251);
    int n = 0;
    for (int y = std::max(0, r.top()); y <= std::min(img.height() - 1, r.bottom()); ++y)
        for (int x = std::max(0, r.left()); x <= std::min(img.width() - 1, r.right()); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (std::abs(c.red() - body.red()) + std::abs(c.green() - body.green()) + std::abs(c.blue() - body.blue()) > 12) ++n;
        }
    return n;
}
}  // namespace

void nodeCanvasLodChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    NodeEditorWindow ed(h);
    ed.resize(1000, 700);
    ed.show();
    QApplication::processEvents();
    auto* canvas = ed.findChild<NodeCanvas*>();
    CHECK(canvas != nullptr);
    if (!canvas) return;
    canvas->setMinimapShown(false);
    Graph& g = ed.graph();

    // The levels and their thresholds.
    const auto [full, block] = nodeDetailThresholds();
    CHECK(full == 0.6 && block == 0.3);
    CHECK(nodeDetail(1.0) == NodeDetail::Full && nodeDetail(0.6) == NodeDetail::Full && nodeDetail(0.45) == NodeDetail::Medium &&
          nodeDetail(0.3) == NodeDetail::Medium && nodeDetail(0.2) == NodeDetail::Block);

    const QPointF a(0, 0), b(320, 0);
    const NodeId num = ed.addNode("number", &a), expr = ed.addNode("expression", &b);
    CHECK(num && expr);
    ed.edit({}, [&] { g.setValue(num, "Value", {Value::number(4)}); });
    settle(ed);
    NodeItem* ni = canvas->item(num);
    NodeItem* ei = canvas->item(expr);
    CHECK(ni && ei);
    if (!ni || !ei) return;
    const QPointF centre(250, 40);

    // The kept look: the field's value, and it follows an edit.
    CHECK(!ni->look().ins.empty() && ni->look().ins[0].field && ni->look().ins[0].value == u"4");
    ed.edit(QStringLiteral("Set Value"), [&] { g.setValue(num, "Value", {Value::number(9)}); });
    settle(ed);
    CHECK(ni->look().ins[0].value == u"9");
    CHECK(!ni->look().outs.empty() && ni->look().outs[0].text.startsWith(u"9"));  // the computed result beside the output

    // Full at 100 %, then the same zoom drawn as Medium: no port names, values or footer inside the body.
    auto body = [&](NodeItem* it) {
        const QRectF r = canvas->mapFromScene(it->mapToScene(QRectF(14, NodeItem::kHead + 4, NodeItem::kWidth - 28, it->size().height() - NodeItem::kHead - 12)))
                             .boundingRect();
        return r.toRect();
    };
    zoomTo(canvas, 0.45, centre);
    setNodeDetailThresholds(0.4, 0.3);  // 45 % drawn in full
    canvas->viewport()->repaint();
    const QImage fullAt45 = shot(canvas);
    setNodeDetailThresholds(0.6, 0.3);
    canvas->viewport()->repaint();
    const QImage mediumAt45 = shot(canvas);
    CHECK(markedPixels(fullAt45, body(ni)) > 50);    // the port names, the field and its number, the footer
    CHECK(markedPixels(mediumAt45, body(ni)) == 0);  // none of that at 45 %
    CHECK(fullAt45 != mediumAt45);
    // The band is drawn in both: its colour at the band's middle.
    const NodeKind* ek = findKind("expression");
    const QColor band = ek ? nodeBandColour(*ek) : QColor();
    const QPoint bandAt = canvas->mapFromScene(ei->mapToScene(QPointF(NodeItem::kWidth - 60, NodeItem::kHead / 2 + 4)));
    CHECK(mediumAt45.pixelColor(bandAt) == band);

    // Below 30 %: a block in the band's colour (the middle of the node, where the body was light before).
    zoomTo(canvas, 0.25, centre);
    canvas->viewport()->repaint();
    const QImage blockAt25 = shot(canvas);
    const QPoint mid = canvas->mapFromScene(ei->mapToScene(QPointF(NodeItem::kWidth / 2, ei->size().height() / 2)));
    CHECK(blockAt25.pixelColor(mid) == band);

    // Zooming through the levels changes neither the graph nor its undo: undo still takes back the last edit (9 -> 4).
    const unsigned rev = g.revision();
    for (double z : {1.0, 0.5, 0.2, 0.1, 0.7, 0.25}) {
        zoomTo(canvas, z, centre);
        canvas->viewport()->repaint();
    }
    CHECK(g.revision() == rev);
    CHECK(ed.undo());
    settle(ed);
    {
        const Data v = g.inputData(num, "Value");
        CHECK(!v.empty() && v[0].asNumber() && *v[0].asNumber() == 4);
    }
    ni = canvas->item(num);
    ei = canvas->item(expr);
    CHECK(ni && ei);
    if (!ni || !ei) return;
    CHECK(ni->look().ins[0].value == u"4");

    // At 25 %: a click selects, a wire links, a box selects both, a double click on the link adds a reroute point.
    zoomTo(canvas, 0.25, centre);
    auto view = [&](const QPointF& scene) { return QPointF(canvas->mapFromScene(scene)); };
    const QPointF ntitle = view(ni->mapToScene(QPointF(60, 10)));
    mouse(canvas->viewport(), QEvent::MouseButtonPress, ntitle, Qt::LeftButton, Qt::LeftButton);
    mouse(canvas->viewport(), QEvent::MouseButtonRelease, ntitle, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    CHECK(ed.selectedNodes() == std::vector<NodeId>{num});
    drag(canvas, view(ni->portPos(false, 0)), view(ei->portPos(true, 1)));
    CHECK(g.links().size() == 1 && g.linkInto(expr, "x"));
    settle(ed);
    drag(canvas, view(QPointF(-80, -80)), view(QPointF(600, 300)));
    CHECK(ed.selectedNodes().size() == 2);
    // The hover tip on a port is the full one at 25 % too.
    ei = canvas->item(expr);
    if (ei) {
        const QPointF port = view(ei->portPos(true, 1));
        mouse(canvas->viewport(), QEvent::MouseMove, port + QPointF(1, 0), Qt::NoButton, Qt::NoButton);
        mouse(canvas->viewport(), QEvent::MouseMove, port, Qt::NoButton, Qt::NoButton);
        QApplication::processEvents();
        CHECK(!ei->toolTip().isEmpty() && ei->toolTip() == canvas->portTip(expr, true, 1));
    }
    const size_t before = g.nodes().size();
    ni = canvas->item(num);
    ei = canvas->item(expr);
    if (ni && ei) {
        const QPointF from = ni->portPos(false, 0), to = ei->portPos(true, 1);
        const QPointF onLink = view((from + to) / 2);
        QWidget* vp = canvas->viewport();
        mouse(vp, QEvent::MouseButtonPress, onLink, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, onLink, Qt::LeftButton, Qt::NoButton);
        mouse(vp, QEvent::MouseButtonDblClick, onLink, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, onLink, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        settle(ed);
        CHECK(g.nodes().size() == before + 1);
        bool reroute = false;
        for (const Node& n : g.nodes()) reroute = reroute || n.kind == "reroute";
        CHECK(reroute && g.links().size() == 2);
        CHECK(ed.undo() && g.nodes().size() == before);
    }
    // Back to 100 %: drawn in full again (the port names are back).
    zoomTo(canvas, 1.0, centre);
    canvas->viewport()->repaint();
    ni = canvas->item(num);
    if (ni) CHECK(markedPixels(shot(canvas), body(ni)) > 10);
    ed.close();
}

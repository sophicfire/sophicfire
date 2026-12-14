// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40M (docs/commands/batch40_plan.md): how wires are drawn and view bookmarks. Each input's wire normal, faint or
// hidden (a prop of its node: saved, one undo step, nothing computed again); faint wires come back while a node at either
// end is selected; hidden ones are two stubs with the other node's name, shown whole under the mouse; the toolbar's
// Wires menu (as set, all faint, long wires faded in the middle; kept in the settings); far out only normal wires are
// drawn. Cmd+1-5 keep the view (subnet level, centre, zoom) and 1-5 go back to it; kept in the graph's text, not undone.
#include <QApplication>
#include <QFile>
#include <QElapsedTimer>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>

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
        std::printf("  FAIL test_node_wires_40m.cpp line %d: %s\n", line, what);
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

void key(QWidget* w, int k, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QKeyEvent press(QEvent::KeyPress, k, mods);
    QApplication::sendEvent(w, &press);
    QKeyEvent release(QEvent::KeyRelease, k, mods);
    QApplication::sendEvent(w, &release);
}

void hover(NodeCanvas* canvas, const QPointF& scenePos)
{
    const QPointF at = canvas->mapFromScene(scenePos);
    QMouseEvent e(QEvent::MouseMove, at, canvas->viewport()->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas->viewport(), &e);
    QApplication::processEvents();
}

QAction* findAction(QMenu& menu, const char* name)
{
    for (QAction* a : menu.findChildren<QAction*>())
        if (a->objectName() == QLatin1String(name)) return a;
    return nullptr;
}

// The scene around `centre` drawn into an image at zoom 1 (white where nothing is drawn).
QImage drawn(NodeCanvas* canvas, const QRectF& source)
{
    QImage img(source.size().toSize(), QImage::Format_ARGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    canvas->scene()->render(&p, QRectF(QPointF(0, 0), source.size()), source);
    return img;
}
// Anything but white near (x, y) in a 5 x 5 square.
bool inked(const QImage& img, int x, int y)
{
    for (int dx = -2; dx <= 2; ++dx)
        for (int dy = -2; dy <= 2; ++dy)
            if (img.rect().contains(x + dx, y + dy) && QColor(img.pixel(x + dx, y + dy)) != QColor(Qt::white)) return true;
    return false;
}
// Dark pixels (text) in a rectangle.
int darkPixels(const QImage& img, const QRect& r)
{
    int n = 0;
    for (int x = r.left(); x <= r.right(); ++x)
        for (int y = r.top(); y <= r.bottom(); ++y)
            if (img.rect().contains(x, y) && QColor(img.pixel(x, y)).lightness() < 150) ++n;
    return n;
}
}  // namespace

void nodeWiresChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    const QVariant hadMode = QSettings().value(QStringLiteral("nodeEditor/wireMode"));
    QSettings().remove(QStringLiteral("nodeEditor/wireMode"));

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    std::string kept;
    h.graphChanged = [&](const std::string& json) { kept = json; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    NodeCanvas* canvas = ed->canvas();
    canvas->setMinimapShown(false);
    Graph& g = ed->graph();
    CHECK(canvas->wireMode() == NodeCanvas::WireMode::AsSet);

    // a (number) -> b (x*2) -> c (x+1), c far to the right (a long wire).
    const QPointF pa(0, 0), pb(260, 0), pc(3200, 0);
    const NodeId a = ed->addNode("number", &pa), b = ed->addNode("expression", &pb), c = ed->addNode("expression", &pc);
    ed->edit(QStringLiteral("Wire"), [&] {
        g.setValue(a, "Value", {Value::number(3)});
        g.setValue(b, "Expression", {Value::text("x*2")});
        g.setValue(c, "Expression", {Value::text("x+1")});
        g.connect(a, "Value", b, "x");
        g.connect(b, "Result", c, "x");
    });
    settle(*ed);
    const Link ab{a, "Value", b, "x"}, bc{b, "Result", c, "x"};
    ed->selectNodes({});
    canvas->resetTransform();
    canvas->centerOn(QPointF(300, 40));
    QApplication::processEvents();
    CHECK(canvas->linkLook(ab) == u"normal" && canvas->linkLook(bc) == u"normal");
    CHECK(NodeCanvas::wireShow(*g.node(b), "x") == NodeCanvas::WireShow::Normal);
    const int xIndex = findKind("expression")->inputIndex("x");
    CHECK(xIndex >= 0);

    // ---- the port's menu: Hidden. A prop of b, one undo step, nothing computed again.
    const unsigned rb = g.state(b)->revision, rc = g.state(c)->revision;
    {
        QMenu menu;
        canvas->addWireActions(menu, b, xIndex);
        QAction* hide = findAction(menu, "nodeWireHidden");
        QAction* normal = findAction(menu, "nodeWireNormal");
        CHECK(hide && normal && normal->isChecked() && !hide->isChecked());
        if (hide) hide->trigger();
    }
    settle(*ed);
    CHECK(g.node(b)->prop("wire.x") == "hidden");
    CHECK(NodeCanvas::wireShow(*g.node(b), "x") == NodeCanvas::WireShow::Hidden);
    CHECK(g.state(b)->revision == rb && g.state(c)->revision == rc);
    CHECK(canvas->linkLook(ab) == u"hidden" && canvas->linkLook(bc) == u"normal");
    CHECK(ed->undo());
    CHECK(g.node(b)->prop("wire.x").empty() && canvas->linkLook(ab) == u"normal");
    CHECK(ed->redo());
    CHECK(canvas->linkLook(ab) == u"hidden");
    {
        QMenu menu;
        canvas->addWireActions(menu, b, xIndex);
        CHECK(findAction(menu, "nodeWireHidden") && findAction(menu, "nodeWireHidden")->isChecked());
    }

    // ---- hidden drawn: nothing in the middle, two stubs with the other node's name; whole under the mouse.
    const auto stubs = canvas->linkStubs(ab);
    CHECK(stubs.has_value());
    const QPointF from = canvas->item(a)->portPos(false, 0), to = canvas->item(b)->portPos(true, xIndex);
    const QRectF area(from.x() - 10, std::min(from.y(), to.y()) - 40, to.x() - from.x() + 20, std::abs(to.y() - from.y()) + 80);
    const QPointF mid = (from + to) / 2 - area.topLeft();
    {
        const QImage img = drawn(canvas, area);
        CHECK(!inked(img, int(mid.x()), int(mid.y())));
        const QPointF s = from - area.topLeft();
        CHECK(inked(img, int(s.x()) + 12, int(s.y())));  // the stub out of a
        CHECK(darkPixels(img, QRect(int(s.x()) + 34, int(s.y()) - 6, 40, 12)) > 5);  // b's name beside it
        const QPointF e = to - area.topLeft();
        CHECK(inked(img, int(e.x()) - 12, int(e.y())));  // the stub into b
        CHECK(darkPixels(img, QRect(int(e.x()) - 80, int(e.y()) - 6, 46, 12)) > 5);  // a's name beside it
    }
    if (stubs) {
        hover(canvas, stubs->second);
        CHECK(canvas->linkLook(ab) == u"shown");
        hover(canvas, QPointF(150, 400));
        CHECK(canvas->linkLook(ab) == u"hidden");
        hover(canvas, stubs->first);
        CHECK(canvas->linkLook(ab) == u"shown");
        hover(canvas, QPointF(150, 400));
    }
    canvas->setWireShow({{b, "x"}}, NodeCanvas::WireShow::Normal);
    {
        const QImage img = drawn(canvas, area);
        CHECK(inked(img, int(mid.x()), int(mid.y())));  // normal: drawn through the middle
    }

    // ---- faint: thin and see-through, back while a node at either end is selected.
    canvas->setWireShow({{c, "x"}}, NodeCanvas::WireShow::Faint);
    CHECK(g.node(c)->prop("wire.x") == "faint");
    CHECK(canvas->linkLook(bc) == u"faint");
    ed->selectNodes({c});
    CHECK(canvas->linkLook(bc) == u"normal");
    ed->selectNodes({b});
    CHECK(canvas->linkLook(bc) == u"normal");
    ed->selectNodes({a});
    CHECK(canvas->linkLook(bc) == u"faint");
    ed->selectNodes({});

    // ---- several nodes selected: the menu sets every input of each, one undo step.
    ed->selectNodes({b, c});
    {
        QMenu menu;
        canvas->addWireActions(menu, b, xIndex);
        QMenu* sub = menu.findChild<QMenu*>(QStringLiteral("nodeWireMenu"));
        CHECK(sub && sub->title() == qtr("Wires into the %1 Selected Nodes", 2));
        QAction* hide = findAction(menu, "nodeWireHidden");
        CHECK(hide && !hide->isChecked() && !findAction(menu, "nodeWireFaint")->isChecked());  // mixed: none ticked
        if (hide) hide->trigger();
    }
    CHECK(canvas->linkLook(ab) == u"hidden" && canvas->linkLook(bc) == u"hidden");
    CHECK(g.node(b)->prop("wire.Expression") == "hidden");  // every input, linked or not
    CHECK(ed->undo());
    CHECK(canvas->linkLook(ab) == u"normal" && g.node(c)->prop("wire.x") == "faint");
    ed->selectNodes({});

    // ---- the Wires menu on the toolbar: all faint (but the selected nodes'), long wires faded; kept in the settings.
    QToolButton* wiresButton = ed->findChild<QToolButton*>(QStringLiteral("nodeWires"));
    CHECK(wiresButton && wiresButton->menu());
    QAction* allFaint = wiresButton ? findAction(*wiresButton->menu(), "nodeWireModeAllFaint") : nullptr;
    QAction* fadeLong = wiresButton ? findAction(*wiresButton->menu(), "nodeWireModeFadeLong") : nullptr;
    QAction* asSet = wiresButton ? findAction(*wiresButton->menu(), "nodeWireModeAsSet") : nullptr;
    CHECK(allFaint && fadeLong && asSet && asSet->isChecked());
    if (allFaint) allFaint->trigger();
    CHECK(canvas->wireMode() == NodeCanvas::WireMode::AllFaint);
    CHECK(QSettings().value(QStringLiteral("nodeEditor/wireMode")).toInt() == int(NodeCanvas::WireMode::AllFaint));
    CHECK(canvas->linkLook(ab) == u"faint" && canvas->linkLook(bc) == u"faint");
    ed->selectNodes({a});
    CHECK(canvas->linkLook(ab) == u"normal" && canvas->linkLook(bc) == u"faint");
    ed->selectNodes({});
    {
        auto ed2 = std::make_unique<NodeEditorWindow>(h);
        CHECK(ed2->canvas()->wireMode() == NodeCanvas::WireMode::AllFaint);
        QToolButton* w2 = ed2->findChild<QToolButton*>(QStringLiteral("nodeWires"));
        QAction* f2 = w2 ? findAction(*w2->menu(), "nodeWireModeAllFaint") : nullptr;
        CHECK(f2 && f2->isChecked());
    }
    if (fadeLong) fadeLong->trigger();
    CHECK(canvas->wireMode() == NodeCanvas::WireMode::FadeLong && fadeLong && fadeLong->isChecked() && !allFaint->isChecked());
    canvas->setWireShow({{c, "x"}}, NodeCanvas::WireShow::Normal);
    CHECK(canvas->linkLook(bc) == u"fading" && canvas->linkLook(ab) == u"normal");  // ~2900 px against half the view
    {
        // Faded in the middle, whole near its ends.
        const QPointF f = canvas->item(b)->portPos(false, 0), t = canvas->item(c)->portPos(true, xIndex);
        const QRectF strip(f.x() - 10, f.y() - 20, t.x() - f.x() + 20, 40);
        const QImage img = drawn(canvas, strip);
        const QColor middle(img.pixel(int((t.x() - f.x()) / 2) + 10, 20)), nearEnd(img.pixel(40, 20));
        CHECK(middle.lightness() > nearEnd.lightness() + 40);
    }
    ed->selectNodes({c});
    CHECK(canvas->linkLook(bc) == u"normal");
    ed->selectNodes({});
    canvas->scale(0.05, 0.05);  // the whole wire under half the view now (~145 px); and far out (block)
    CHECK(canvas->linkLook(bc) == u"normal");
    canvas->setWireMode(NodeCanvas::WireMode::AsSet);
    CHECK(asSet && asSet->isChecked());

    // ---- far out (below 30 %): only normal wires.
    canvas->setWireShow({{b, "x"}}, NodeCanvas::WireShow::Faint);
    CHECK(canvas->linkLook(ab) == u"none" && canvas->linkLook(bc) == u"normal");
    canvas->setWireShow({{b, "x"}}, NodeCanvas::WireShow::Hidden);
    CHECK(canvas->linkLook(ab) == u"none");
    canvas->resetTransform();
    canvas->centerOn(QPointF(300, 40));
    CHECK(canvas->linkLook(ab) == u"hidden");

    // ---- view bookmarks: Cmd+1 keeps, 1 goes back (zoom, centre); not a step of the undo; written in the graph's text.
    const unsigned revBefore = g.revision();
    canvas->resetTransform();
    canvas->scale(0.8, 0.8);
    canvas->centerOn(QPointF(1000, 300));
    QApplication::processEvents();
    const QPointF kept1 = canvas->viewCentre();
    key(canvas, Qt::Key_1, Qt::ControlModifier);
    CHECK(ed->bookmark(1).set && std::abs(ed->bookmark(1).zoom - 0.8) < 1e-9 && ed->bookmark(1).path.empty());
    CHECK(g.revision() == revBefore);  // the graph is not changed
    CHECK(kept.find("\"bookmarks\"") != std::string::npos);
    canvas->resetTransform();
    canvas->centerOn(QPointF(-500, -500));
    key(canvas, Qt::Key_1);
    CHECK(std::abs(canvas->transform().m11() - 0.8) < 1e-9);
    CHECK(QLineF(canvas->viewCentre(), kept1).length() < 2);
    CHECK(!ed->goToBookmark(3));  // nothing kept there
    CHECK(std::abs(canvas->transform().m11() - 0.8) < 1e-9);
    // Cmd+1-5 are the canvas's (the main window's menus do not take them).
    {
        QKeyEvent over(QEvent::ShortcutOverride, Qt::Key_2, Qt::ControlModifier);
        QApplication::sendEvent(canvas, &over);
        CHECK(over.isAccepted());
    }

    // ---- across subnets: kept inside one, gone back to from the top.
    const NodeId sub = ed->makeSubnet({c});
    CHECK(sub != 0);
    CHECK(ed->enterSubnet(sub));
    CHECK(ed->subnetDepth() == 1);
    canvas->resetTransform();
    canvas->scale(1.25, 1.25);
    canvas->centerOn(QPointF(120, 60));
    QApplication::processEvents();
    const QPointF kept2 = canvas->viewCentre();
    key(canvas, Qt::Key_2, Qt::ControlModifier);
    CHECK(ed->bookmark(2).path == std::vector<NodeId>{sub});
    ed->exitSubnet(1);
    CHECK(ed->subnetDepth() == 0);
    key(canvas, Qt::Key_2);
    CHECK(ed->subnetDepth() == 1 && std::abs(canvas->transform().m11() - 1.25) < 1e-9);
    CHECK(QLineF(canvas->viewCentre(), kept2).length() < 2);
    key(canvas, Qt::Key_1);
    CHECK(ed->subnetDepth() == 0 && std::abs(canvas->transform().m11() - 0.8) < 1e-9);
    // The undo does not take bookmarks back.
    CHECK(ed->undo());  // the subnet made
    CHECK(ed->bookmark(1).set && ed->bookmark(2).set);
    CHECK(ed->redo());

    // ---- the file: the wire props and the bookmarks; read back by another window.
    const std::string docText = kept;
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("wires.dnnodes"));
        CHECK(ed->saveTo(path));
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        CHECK(text.contains("\"wire.x\"") && text.contains("\"bookmarks\""));
        Graph probe;
        CHECK(readGraph(text.toStdString(), probe));  // the graph reader passes over the bookmarks
        auto ed2 = std::make_unique<NodeEditorWindow>(h);
        ed2->resize(900, 600);
        ed2->show();
        CHECK(ed2->loadFrom(path));
        settle(*ed2);
        CHECK(ed2->graph().node(b) && ed2->graph().node(b)->prop("wire.x") == "hidden");
        CHECK(ed2->canvas()->linkLook(ab) == u"none");  // opened fitted: far out, hidden ones not drawn
        ed2->canvas()->resetTransform();
        CHECK(ed2->canvas()->linkLook(ab) == u"hidden");
        CHECK(ed2->bookmark(1).set && std::abs(ed2->bookmark(1).zoom - 0.8) < 1e-9);
        CHECK(ed2->bookmark(2).path == std::vector<NodeId>{sub} && !ed2->bookmark(3).set);
        CHECK(ed2->goToBookmark(2) && ed2->subnetDepth() == 1);
        ed2->close();
        // The document's text (as the model keeps it) too.
        auto ed3 = std::make_unique<NodeEditorWindow>(h);
        ed3->loadDocumentGraph(docText);
        CHECK(ed3->bookmark(1).set && ed3->bookmark(2).set);
        ed3->loadDocumentGraph(std::string());
        CHECK(!ed3->bookmark(1).set);
        ed3->close();
    }
    // No bookmarks: nothing written.
    {
        auto ed4 = std::make_unique<NodeEditorWindow>(h);
        const QPointF p0(0, 0);
        ed4->addNode("number", &p0);
        CHECK(ed4->graphText(0).find("bookmarks") == std::string::npos);
        ed4->close();
    }

    ed->close();
    ed.reset();
    if (hadMode.isValid()) QSettings().setValue(QStringLiteral("nodeEditor/wireMode"), hadMode);
    else QSettings().remove(QStringLiteral("nodeEditor/wireMode"));
}

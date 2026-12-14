// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEIMG (docs/commands/node_image_export.md): the node graph as a picture that can be read. Checks: a PNG at x2
// is twice the drawing's size and not blank; the picture is the same whatever the canvas's zoom (drawn in full detail);
// an SVG keeps a port's name and a slider's value as text; a PDF is written; the selected nodes alone make a smaller
// picture; a frame's title and note never overlap and the frame's band holds both; a collapsed slider shows its value;
// each link has its input end drawn over the nodes; the toolbar has Export Image.
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsScene>
#include <QImage>
#include <QSvgRenderer>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "NodeImageExport.h"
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
        std::printf("  FAIL test_node_image_nodeimg.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 30) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);
}

// Pixels that are not white (the background).
int inked(const QImage& img)
{
    int n = 0;
    const QImage rgb = img.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < rgb.height(); ++y)
        for (int x = 0; x < rgb.width(); ++x)
            if (QColor(rgb.pixel(x, y)).lightness() < 245) ++n;
    return n;
}
}  // namespace

void nodeImageChecks(int& checks, int& failed)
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
    NodeCanvas* canvas = ed.canvas();
    CHECK(canvas != nullptr);
    if (!canvas) return;
    canvas->setMinimapShown(false);
    CHECK(ed.findChild<QAction*>(QStringLiteral("nodeExportImage")) != nullptr);  // the toolbar's Export Image...
    Graph& g = ed.graph();

    const QPointF a(0, 0), b(320, 40), c(320, 260);
    const NodeId slider = ed.addNode("slider", &a), circle = ed.addNode("crv.circle", &b), num = ed.addNode("number", &c);
    CHECK(slider && circle && num);
    int frame = 0;
    ed.edit(QStringLiteral("Set"), [&] {
        g.setValue(slider, "Min", {Value::number(0)});
        g.setValue(slider, "Max", {Value::number(1)});
        g.setValue(slider, "Value", {Value::number(0.35)});
        g.setValue(num, "Value", {Value::number(7)});
        g.connect(slider, "Value", circle, "Radius");
        frame = g.addGroup("Two attractors", {slider, circle});
        g.setGroupLook(frame, "Two attractors",
                       "The circles' radius follows the nearer of two attractor points: the distance to each, the smaller of the "
                       "two, divided down to a radius between the slider's ends.",
                       0, 0);
    });
    settle(ed);
    canvas->sync();
    QApplication::processEvents();

    // ---- a frame's header: title above, note below, never overlapping; the band holds both
    const Group* gr = nullptr;
    for (const Group& x : g.groups())
        if (x.id == frame) gr = &x;
    CHECK(gr != nullptr);
    if (gr) {
        for (double w : {120.0, 228.0, 400.0}) {
            const FrameHeader hd = frameHeaderLayout(*gr, w);
            CHECK(!hd.noteLines.isEmpty());
            CHECK(!hd.title.intersects(hd.note));
            CHECK(hd.note.top() >= hd.title.bottom());
            CHECK(hd.note.bottom() <= hd.height);
            CHECK(hd.title.right() <= w && hd.note.right() <= w);
        }
        CHECK(frameHeaderLayout(*gr, 120).noteLines.size() > frameHeaderLayout(*gr, 400).noteLines.size());  // narrower: more lines
        // On the canvas the frame's top is above its nodes by the whole header.
        NodeItem* si = canvas->item(slider);
        QRectF frameRect;
        for (QGraphicsItem* it : canvas->scene()->items())
            if (it->zValue() == -2) frameRect = it->sceneBoundingRect();
        CHECK(si && !frameRect.isNull());
        if (si && !frameRect.isNull()) CHECK(si->sceneBoundingRect().top() - frameRect.top() >= frameHeaderLayout(*gr, frameRect.width()).height);
    }

    // ---- every link's input end drawn over the nodes (an item of its own, above them)
    int ends = 0;
    for (QGraphicsItem* it : canvas->scene()->items())
        if (it->zValue() == 1 && it->shape().isEmpty()) ++ends;
    CHECK(ends == int(g.links().size()));

    // ---- a collapsed slider still shows its value
    NodeItem* si = canvas->item(slider);
    CHECK(si && si->look().badge == u"0.35");
    if (NodeItem* ni = canvas->item(num)) CHECK(ni->look().badge == u"7");

    QTemporaryDir dir;
    CHECK(dir.isValid());

    // ---- PNG at x2: twice the drawing's size (with its margin), not blank
    nodeimg::Options png;
    png.scale = 2;
    const std::vector<NodeId> all = canvas->imageNodes({});
    CHECK(all.size() == 3);
    const QRectF rect = canvas->imageRect(all).adjusted(-40, -40, 40, 40);
    const nodeimg::Result r = nodeimg::write(canvas, png, dir.filePath(QStringLiteral("graph")));
    CHECK(r.ok && r.path.endsWith(QStringLiteral("graph.png")) && r.nodes == 3);
    const QImage img(r.path);
    CHECK(!img.isNull());
    CHECK(img.width() == int(std::ceil(rect.width() * 2)) && img.height() == int(std::ceil(rect.height() * 2)));
    CHECK(inked(img) > img.width() * img.height() / 50);
    CHECK(QColor(img.pixel(2, 2)).lightness() >= 250);  // white, no grid in the margin
    // The same picture at any zoom: drawn in full whatever the canvas shows (at 20 % it shows blocks).
    canvas->resetTransform();
    canvas->scale(0.2, 0.2);
    QApplication::processEvents();
    const QImage far = nodeimg::render(canvas, png);
    canvas->resetTransform();
    QApplication::processEvents();
    const QImage near = nodeimg::render(canvas, png);
    CHECK(!far.isNull() && far == near);
    CHECK(nodeDetail(0.2) == NodeDetail::Block);  // the image mode is over after the picture

    // By width.
    nodeimg::Options wide;
    wide.width = 1200;
    nodeimg::Result rw;
    const QImage byWidth = nodeimg::render(canvas, wide, &rw);
    CHECK(byWidth.width() == 1200 || byWidth.width() == 1201);

    // ---- SVG: a port's name and the slider's value as text
    nodeimg::Options svg;
    svg.format = nodeimg::Format::Svg;
    const nodeimg::Result rs = nodeimg::write(canvas, svg, dir.filePath(QStringLiteral("graph.svg")));
    CHECK(rs.ok);
    QFile sf(rs.path);
    CHECK(sf.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(sf.readAll());
    CHECK(text.contains(QStringLiteral("<text")));
    CHECK(text.contains(QStringLiteral("Radius")));
    CHECK(text.contains(QStringLiteral("0.35")));
    CHECK(text.contains(QStringLiteral("Two attractors")));
    CHECK(QSvgRenderer(rs.path).isValid());
    CHECK(!text.contains(QStringLiteral("font-family=\".")));  // no private system font name: other programs know the face

    // ---- PDF
    nodeimg::Options pdf;
    pdf.format = nodeimg::Format::Pdf;
    const nodeimg::Result rp = nodeimg::write(canvas, pdf, dir.filePath(QStringLiteral("graph.pdf")));
    CHECK(rp.ok);
    QFile pf(rp.path);
    CHECK(pf.open(QIODevice::ReadOnly) && pf.size() > 1000 && pf.read(5) == "%PDF-");

    // ---- the selected nodes only
    ed.selectNodes({num});
    QApplication::processEvents();
    nodeimg::Options sel = png;
    sel.scope.kind = NodeCanvas::ImageScope::Selected;
    nodeimg::Result rsel;
    const QImage part = nodeimg::render(canvas, sel, &rsel);
    CHECK(rsel.ok && rsel.nodes == 1);
    CHECK(!part.isNull() && part.width() < img.width() && part.height() < img.height());
    CHECK(canvas->selectedNodes() == std::vector<NodeId>{num});  // the selection is put back after the picture
    // One frame's nodes.
    nodeimg::Options grp = png;
    grp.scope.kind = NodeCanvas::ImageScope::Group;
    grp.scope.group = QStringLiteral("two attractors");
    nodeimg::Result rg;
    CHECK(!nodeimg::render(canvas, grp, &rg).isNull() && rg.nodes == 2);
    grp.scope.group = QStringLiteral("nowhere");
    nodeimg::Result rn;
    CHECK(nodeimg::render(canvas, grp, &rn).isNull() && rn.error.contains(QStringLiteral("Two attractors")));
    // Nothing selected: refused with the reason.
    ed.selectNodes({});
    nodeimg::Result none;
    CHECK(nodeimg::render(canvas, sel, &none).isNull() && !none.error.isEmpty());

    // ---- collapsed: the picture still says the slider's value (in its title bar)
    canvas->setCollapsed({slider}, true);
    settle(ed);
    nodeimg::Options svg2 = svg;
    const nodeimg::Result rc = nodeimg::write(canvas, svg2, dir.filePath(QStringLiteral("collapsed.svg")));
    QFile cf(rc.path);
    CHECK(rc.ok && cf.open(QIODevice::ReadOnly) && QString::fromUtf8(cf.readAll()).contains(QStringLiteral("0.35")));
}

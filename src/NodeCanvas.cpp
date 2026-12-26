// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 21, nodes card (docs/commands/nodes.md): the node editor's canvas and side panel. Batch 22 (card B): the
// floating search (Tab, Space, a wire let go on empty canvas), clipboard, reroute points, comment frames, minimap,
// arranging, snapping, collapsed and bypassed nodes, hover tips and wires coloured by type.
#include "NodeCanvas.h"
#include "core/nodes/LoopPair.h"  // card 77J: loop frames
#include "NodeImageExport.h"  // card NODEIMG

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QAbstractItemView>
#include <QCompleter>
#include <QStandardItemModel>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QHash>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QGraphicsPathItem>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStyleOptionGraphicsItem>
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <tuple>

#include "Language.h"
#include "NodeHandlesUi.h"  // card 44D
#include "NodeEditor.h"
#include "NodeExtras.h"
#include "core/nodes/ScriptNode.h"  // batch 22: script node panel, node help
#include "NodeLibrary.h"
#include "NodeTreeUi.h"
#include "NodeInputsUi.h"  // batch 24 card N
#include "core/nodes/ModelRefs.h"  // card 37A
#include "core/nodes/NodeFile.h"
#include "core/nodes/InputSections.h"  // card 45C
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"  // batch 23
#include "core/nodes/WireDots.h"  // card 44F
#include "NodeSubnetUi.h"       // batch 23
#include "NodeWatch.h"          // card 40K
#include "NodePointPickUi.h"     // card NPICK
#include "core/nodes/PointPick.h"  // card NPICK

using namespace dn::nodes;

// 2026-12-25: the far-out savings on (setNodeCanvasLean, the canvas benchmark turns them off to measure them).
namespace {
bool g_lean = true;
}
void setNodeCanvasLean(bool on) { g_lean = on; }

namespace {

// Card NPICK: the pick glyph (our own): a ring with four ticks pointing in, the place picked in the middle.
void paintPickGlyph(QPainter* p, const QPointF& c, const QColor& ink, const QBrush& fill)
{
    p->setPen(QPen(ink, 1.4));
    p->setBrush(fill);
    p->drawEllipse(c, 5.5, 5.5);
    for (const QPointF& d : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)}) p->drawLine(c + d * 8.5, c + d * 3.5);
    p->setPen(Qt::NoPen);
    p->setBrush(ink);
    p->drawEllipse(c, 1.4, 1.4);
}

// Category colours: our own palette.
QColor bandColour(const NodeKind& k)
{
    if (k.colour) return QColor::fromRgb(QRgb(k.colour));  // batch 23: a saved node's own colour
    if (k.category == "Subnet") return QColor(64, 92, 118);
    if (k.category == "User") return QColor(150, 104, 56);
    if (k.category == "Params") return QColor(66, 128, 206);
    if (k.category == "Vector") return QColor(138, 92, 196);
    if (k.category == "List") return QColor(54, 156, 98);
    if (k.category == "Math") return QColor(222, 134, 40);
    if (k.category == "Model") return QColor(110, 116, 124);
    // Batch 22's categories (docs/commands/nodes.md, 修正 of card A).
    if (k.category == "Text") return QColor(176, 150, 52);
    if (k.category == "Logic") return QColor(196, 72, 72);
    if (k.category == "Curve") return QColor(28, 150, 168);
    if (k.category == "Surface") return QColor(200, 92, 140);
    if (k.category == "Transform") return QColor(78, 110, 190);
    if (k.category == "Tree") return QColor(104, 140, 30);  // batch 22 card C
    if (k.category == "Mesh") return QColor(70, 150, 120);  // batch 23 card A
    if (k.category == "Display") return QColor(214, 92, 120);  // batch 24 card M
    // Batch 23 card C (docs/commands/panels_shapes_nodes.md).
    if (k.category == "Panels") return QColor(186, 120, 60);
    if (k.category == "Shapes") return QColor(150, 70, 200);
    if (k.category == "Structure") return QColor(90, 120, 140);
    if (k.category == "Learn") return QColor(40, 170, 120);
    if (k.category == "Data") return QColor(130, 130, 70);
    if (k.category == "Physics") return QColor(214, 96, 52);  // batch 23 card B
    if (k.category == "SubD") return QColor(176, 70, 170);   // batch 23 card F
    if (k.category == "Intersect") return QColor(220, 80, 110);  // batch 24 card J
    // Batch 24 card K (docs/commands/vector_transform_nodes.md): purples near Vector's, Morph near Transform's blue.
    if (k.category == "Point") return QColor(156, 100, 206);
    if (k.category == "Plane") return QColor(116, 84, 180);
    if (k.category == "Grid") return QColor(160, 120, 190);
    if (k.category == "Field") return QColor(186, 84, 160);
    if (k.category == "Morph") return QColor(60, 130, 200);
    if (k.category == "Sets") return QColor(40, 140, 140);   // batch 24 card L
    if (k.category == "Time") return QColor(120, 96, 176);   // batch 24 card L
    if (k.category == "Attributes") return QColor(232, 156, 28);  // card 43A
    if (k.category == "Architecture") return QColor(150, 110, 80);  // card 45A
    if (k.category == "Placing") return QColor(196, 150, 60);  // card 66S-1: the scale-free tools
    if (k.category == "Jewelry") return QColor(186, 120, 150);  // card 66B: jewelry pieces and batch 18 tools
    if (k.category == "Vehicle") return QColor(70, 120, 150);   // card 67A: vehicle packages
    if (k.category == "Garment") return QColor(176, 96, 120);  // card 68A: mannequins and garments
    if (k.category == "Origami") return QColor(206, 132, 72);  // card 72E: crease patterns and folding
    if (k.category == "Generative") return QColor(120, 160, 90);  // card 72H: aggregation, phyllotaxis, fractals, agents
    // Batch 24 card N (docs/commands/model_inputs_nodes.md).
    if (k.category == "Input") return QColor(40, 140, 210);
    if (k.category == "Import") return QColor(120, 96, 170);
    if (k.category == "Annotation") return QColor(90, 90, 150);
    static const std::map<std::string, QColor> groups = {
        {"curve", QColor(20, 150, 160)},    {"surface", QColor(196, 84, 120)}, {"solid", QColor(170, 98, 54)},
        {"mesh", QColor(96, 132, 64)},      {"subd", QColor(176, 70, 170)},    {"transform", QColor(70, 104, 180)},
        {"analyze", QColor(150, 140, 40)},  {"drafting", QColor(90, 90, 150)}, {"edit", QColor(120, 100, 90)},
    };
    const auto it = groups.find(k.group);
    return it != groups.end() ? it->second : QColor(100, 110, 128);
}

QString elided(const QString& s, const QFontMetricsF& fm, double width)
{
    return fm.elidedText(s, Qt::ElideRight, width);
}

// 修正 2026-11-23 (the user: Decimal places 4, and the field still showed 1.5): a Number node set to Decimal with
// Decimal places, or a Slider with Decimals..., shows its numbers with that many decimals (1.5000), not only rounds them.
// -1: as typed.
int shownPlaces(const Node* n)
{
    if (!n) return -1;
    std::string p;
    if (n->kind == "number" && n->prop("number.type") != "integer") p = n->prop("number.decimals");
    else if (n->kind == "slider") p = n->prop("slider.decimals");
    return p.empty() ? -1 : std::clamp(std::atoi(p.c_str()), 0, 12);
}

QString shownText(const Value& v, int places)
{
    if (places >= 0)
        if (const double* x = v.asNumber()) return QString::number(*x, 'f', places);
    return QString::fromStdString(toText(v));
}

QString valueText(const Data& d, int places = -1)
{
    if (d.empty()) return {};
    QString s = shownText(d[0], places);
    s.replace(u'\n', u' ');
    if (d.size() > 1) s += QStringLiteral(" … (%1)").arg(d.size());
    return s;
}

QPainterPath linkPath(const QPointF& a, const QPointF& b)
{
    QPainterPath p(a);
    const double dx = std::max(40.0, std::abs(b.x() - a.x()) * 0.5);
    p.cubicTo(a + QPointF(dx, 0), b - QPointF(dx, 0), b);
    return p;
}

// Text of the warnings and error, joined.
QString problems(const NodeState* s)
{
    if (!s) return {};
    if (!s->error.empty()) return QString::fromStdString(s->error);
    QStringList w;
    for (const std::string& x : s->warnings) w << QString::fromStdString(x);
    return w.join(QStringLiteral("; "));
}

NodeCanvas* canvasOf(const QGraphicsItem* item)
{
    return item->scene() ? qobject_cast<NodeCanvas*>(item->scene()->views().value(0)) : nullptr;
}

QString typeWord(Type t) { return NodeEditorWindow::nodeWord(typeName(t)); }

// Batch 23: what the canvas calls a node: a subnet's own name, "Input: x" inside one, else its kind's name.
QString nodeTitle(NodeEditorWindow* editor, const Node& n, const NodeKind* k)
{
    const std::string own = nodeOwnTitle(n, k);  // card 77H: a renamed node, a named slider
    if (!own.empty()) return QString::fromStdString(own);
    return k ? editor->kindTitle(*k) : QString::fromStdString(n.kind);
}

// Batch 23: inputs whose value can be typed (or dragged, ticked) on the node itself.
bool fieldType(const Port& p)
{
    if (p.multiline) return false;
    switch (p.type) {
    case Type::Number:
    case Type::Integer:
    case Type::Text:
    case Type::Boolean:
    case Type::Point:
    case Type::Vector:
    case Type::Colour: return true;  // batch 24 card M: "#ff8000", "255,128,0", "orange"
    case Type::Any: return !p.wholeList;
    default: return false;
    }
}

// The first few values of a list, for a tip.
QString firstItems(const Data& d, size_t most = 5)
{
    QStringList parts;
    for (size_t i = 0; i < d.size() && i < most; ++i) {
        QString t = QString::fromStdString(toText(d[i]));
        t.replace(u'\n', u' ');
        if (t.size() > 40) t = t.left(39) + u'…';
        parts << t.toHtmlEscaped();
    }
    if (d.size() > most) parts << QStringLiteral("…");
    return parts.join(QStringLiteral(", "));
}

const QColor kPicked(240, 140, 30);

// The comment frames' colours: our own palette (0: the default blue-grey).
struct FrameColour {
    const char* name;
    unsigned rgb;
};
const std::vector<FrameColour>& frameColours()
{
    static const std::vector<FrameColour> c = {{"Default", 0},       {"Blue", 0x5b8fd0},  {"Green", 0x4fa86a},
                                               {"Yellow", 0xd8b13a}, {"Orange", 0xe08a3c}, {"Red", 0xd05454},
                                               {"Purple", 0x9a6ad0}, {"Teal", 0x3aa6a8},  {"Grey", 0x8a9099}};
    return c;
}
QColor frameColour(unsigned rgb) { return rgb ? QColor::fromRgb(QRgb(rgb)) : QColor(150, 180, 210); }
QFont frameTitleFont(const Group& g)
{
    QFont f;
    f.setBold(true);
    f.setPointSizeF(g.titleSize > 0 ? g.titleSize : 11);
    return f;
}
QFont frameNoteFont()
{
    QFont f;
    f.setPointSizeF(9.5);
    return f;
}
QString frameColourWord(const char* english)
{
    static const QHash<QString, QString> w = {
        {QStringLiteral("Default"), qtr("Default")}, {QStringLiteral("Blue"), qtr("Blue")},     {QStringLiteral("Green"), qtr("Green")},
        {QStringLiteral("Yellow"), qtr("Yellow")},   {QStringLiteral("Orange"), qtr("Orange")}, {QStringLiteral("Red"), qtr("Red")},
        {QStringLiteral("Purple"), qtr("Purple")},   {QStringLiteral("Teal"), qtr("Teal")},     {QStringLiteral("Grey"), qtr("Grey")}};
    return w.value(QString::fromLatin1(english), QString::fromLatin1(english));
}

class LinkItem;

// Card NODEIMG (docs/commands/node_image_export.md): a link's input end drawn over the nodes: the last stretch of the
// wire and a small arrowhead into the port, so where a wire arrives shows even when it runs behind other nodes. One per
// link, a scene item of its own (a child would be drawn at its link's depth, under the nodes); takes no mouse.
class LinkEndItem : public QGraphicsItem {
public:
    explicit LinkEndItem(LinkItem* owner) : m_owner(owner)
    {
        setZValue(1);  // over the nodes (0), under the watch bubbles (5)
        setAcceptedMouseButtons(Qt::NoButton);
        setAcceptHoverEvents(false);
    }
    static constexpr double kStub = 20, kHead = 7;
    void place(const QPointF& end)
    {
        prepareGeometryChange();
        m_end = end;
    }
    QRectF boundingRect() const override { return QRectF(m_end.x() - kStub - 4, m_end.y() - kHead, kStub + 4, kHead * 2); }
    // Never under the mouse: a click, a right-click or a drop there finds the port or the node below.
    QPainterPath shape() const override { return {}; }
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override;
    // Whichever goes first (the canvas drops its link, or the scene empties itself) lets the other know.
    ~LinkEndItem() override;
    LinkItem* m_owner;

private:
    QPointF m_end;
};

class LinkItem : public QGraphicsPathItem {
public:
    Link link;
    const Graph* graph = nullptr;  // to see whether it carries several branches (drawn double)
    NodeItem *a = nullptr, *b = nullptr;
    QColor colour;  // the data type's (batch 22 card B)
    LinkItem(const Link& l, const Graph* g, NodeItem* from, NodeItem* to, const QColor& c) : link(l), graph(g), a(from), b(to), colour(c)
    {
        setFlag(ItemIsSelectable);
        setZValue(-1);
        setAcceptHoverEvents(true);
        end = new LinkEndItem(this);
    }
    ~LinkItem() override
    {
        if (end) {
            end->m_owner = nullptr;
            delete end;
        }
    }
    // Card NODEIMG: the input end over the nodes; put in the scene with the link, moved with its path.
    LinkEndItem* end = nullptr;
    void setWire(const QPainterPath& p)
    {
        setPath(p);
        if (end) end->place(endPoint());
    }
    // How the input end is drawn now (the link's own look): nothing for a hidden wire or one not drawn at this zoom.
    bool endShown(const QPainter* p) const
    {
        if (show == NodeCanvas::WireShow::Hidden) return false;
        if (nodeImageMode()) return true;
        if (nodeDetail(p) == NodeDetail::Block) return false;
        NodeCanvas* canvas = canvasOf(this);
        const NodeCanvas::WireMode mode = canvas ? canvas->wireMode() : NodeCanvas::WireMode::AsSet;
        const bool hot = (a && a->isSelected()) || (b && b->isSelected()) || isSelected() || m_hover;
        return hot || (show != NodeCanvas::WireShow::Faint && mode != NodeCanvas::WireMode::AllFaint);
    }
    // Card 40M: the input's own setting (set when the links are built: a change to it rebuilds them). A hidden link is
    // two stubs with the other node's name beside each; `stack` puts the names of several hidden links leaving one output
    // under each other.
    NodeCanvas::WireShow show = NodeCanvas::WireShow::Normal;
    QString fromName, toName;  // beside the input's stub (where it comes from), beside the output's (where it goes)
    double fromWidth = 0, toWidth = 0;
    int stack = 0;
    static constexpr double kStub = 26;
    static QFont stubFont()
    {
        QFont f;
        f.setPointSizeF(8);
        return f;
    }
    void setHidden(const QString& from, const QString& to, int stackAt)
    {
        prepareGeometryChange();
        show = NodeCanvas::WireShow::Hidden;
        const QFontMetricsF fm(stubFont());
        fromName = QStringLiteral("← ") + from;
        toName = to + QStringLiteral(" →");
        fromWidth = fm.horizontalAdvance(fromName) + 4;
        toWidth = fm.horizontalAdvance(toName) + 4;
        stack = stackAt;
    }
    QPointF startPoint() const { return path().elementCount() ? QPointF(path().elementAt(0)) : QPointF(); }
    QPointF endPoint() const { return path().currentPosition(); }
    // The stubs with their names (item coordinates are the scene's): at the output, at the input.
    QRectF outStubRect() const
    {
        const QPointF p = startPoint();
        return QRectF(p.x(), p.y() - 7 + stack * 12, kStub + 6 + toWidth, 14);
    }
    QRectF inStubRect() const
    {
        const QPointF p = endPoint();
        return QRectF(p.x() - kStub - 6 - fromWidth, p.y() - 7, kStub + 6 + fromWidth, 14);
    }
    QRectF boundingRect() const override
    {
        QRectF r = QGraphicsPathItem::boundingRect();
        if (show == NodeCanvas::WireShow::Hidden) r = r.united(outStubRect()).united(inStubRect());
        return r.adjusted(-6, -6, 6, 6);
    }
    QPainterPath shape() const override
    {
        if (show == NodeCanvas::WireShow::Hidden) {
            // Only the stubs and their names catch the mouse (the rest is not drawn).
            QPainterPath p;
            p.addRect(outStubRect());
            p.addRect(inStubRect());
            return p;
        }
        QPainterPathStroker s;
        s.setWidth(10);
        return s.createStroke(path());
    }
    // Card 40H: its place among an input's several links and whether it carries several branches, worked out when the
    // graph or a computed result changed (not every frame).
    int order = 0, wires = 0;
    bool tree = false;
    unsigned lookRevision = 0, lookEpoch = 0;
    std::uint64_t lookData = 0;
    void refreshLook()
    {
        NodeCanvas* c = canvasOf(this);
        if (!graph || !c) return;
        if (lookEpoch == c->epoch() && lookRevision == graph->revision() && lookData == graph->dataRevision()) return;
        lookEpoch = c->epoch();
        lookRevision = graph->revision();
        lookData = graph->dataRevision();
        const NodeCanvas::Index& ix = c->index();
        const std::vector<const Link*> all = ix.linksInto(link.to, link.in);
        wires = int(all.size());
        order = 0;
        for (size_t i = 0; i < all.size(); ++i)
            if (*all[i] == link) {
                order = int(i) + 1;
                break;
            }
        // As linkCarriesTree (NodeTreeUi), the kind found through the index.
        const NodeKind* k = ix.kindOf(link.from);
        const NodeState* s = graph->state(link.from);
        const int o = k ? k->outputIndex(link.out) : -1;
        tree = s && o >= 0 && size_t(o) < s->trees.size() && s->trees[size_t(o)].branches.size() > 1;
    }
    // Card 40M: how it is drawn now: its own setting, the canvas's wire mode, the selection, the mouse; `pixels` its
    // length on the screen (end to end) and `half` half the view's width (long wires).
    enum class Drawn { Normal, Faint, Hidden, Shown, Fading };
    Drawn drawn(NodeCanvas::WireMode mode, double pixels, double half) const
    {
        if (show == NodeCanvas::WireShow::Hidden) return m_hover ? Drawn::Shown : Drawn::Hidden;
        if (nodeImageMode()) return Drawn::Normal;  // card NODEIMG: a picture draws every wire whole
        const bool hot = (a && a->isSelected()) || (b && b->isSelected()) || isSelected();
        if (hot || m_hover) return Drawn::Normal;
        if (show == NodeCanvas::WireShow::Faint || mode == NodeCanvas::WireMode::AllFaint) return Drawn::Faint;
        if (mode == NodeCanvas::WireMode::FadeLong && pixels > half) return Drawn::Fading;
        return Drawn::Normal;
    }
    static double scaleOf(const QTransform& t) { return std::sqrt(std::abs(t.determinant())); }
    double screenLength(double scale) const { return QLineF(startPoint(), endPoint()).length() * scale; }
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget* widget) override
    {
        refreshLook();
        NodeCanvas* canvas = canvasOf(this);
        const NodeCanvas::WireMode mode = canvas ? canvas->wireMode() : NodeCanvas::WireMode::AsSet;
        Drawn how = Drawn::Normal;
        if (show != NodeCanvas::WireShow::Normal || (mode != NodeCanvas::WireMode::AsSet && !nodeImageMode())) {
            const double half = (widget ? widget->width() : 1000) / 2.0;
            how = drawn(mode, mode == NodeCanvas::WireMode::FadeLong ? screenLength(scaleOf(p->transform())) : 0, half);
        }
        p->setRenderHint(QPainter::Antialiasing);
        if (nodeDetail(p) == NodeDetail::Block) {
            // Card 40H: far out, a thin line in the type's colour (no halo, no double line, no order). Card 40M: only
            // the wires drawn normally (a long one faded in the middle counts, a hidden one under the mouse too).
            // 2026-12-25: one pixel wide (it was 1.2): Qt draws a cosmetic pen of up to one pixel by its fast line
            // drawing, a wider one by stroking the curve into a shape and filling that (5000 wires in view: 7 of a
            // frame's 8.5 ms).
            if (how == Drawn::Faint || how == Drawn::Hidden) return;
            // A little darker than the type's colour, so the thinner line reads as before.
            QPen pen(isSelected() ? kPicked : g_lean ? colour.darker(125) : colour, g_lean ? 1.0 : 1.2);
            pen.setCosmetic(true);
            p->setPen(pen);
            p->setBrush(Qt::NoBrush);
            p->drawPath(path());
            return;
        }
        if (how == Drawn::Hidden) return paintStubs(p);
        p->setBrush(Qt::NoBrush);
        if (how == Drawn::Faint) {
            QColor c = colour;
            c.setAlpha(70);
            p->setPen(QPen(c, 1.2, Qt::SolidLine, Qt::RoundCap));
            p->drawPath(path());
            return;
        }
        if (how == Drawn::Fading) {
            // Long: whole near its two ends, faint in the middle (a gradient from end to end).
            QLinearGradient grad(startPoint(), endPoint());
            QColor faint = colour;
            faint.setAlpha(28);
            grad.setColorAt(0, colour);
            grad.setColorAt(0.12, colour);
            grad.setColorAt(0.3, faint);
            grad.setColorAt(0.7, faint);
            grad.setColorAt(0.88, colour);
            grad.setColorAt(1, colour);
            p->setPen(QPen(QBrush(grad), graph && tree ? 3.5 : 2, Qt::SolidLine, Qt::RoundCap));
            p->drawPath(path());
            return;
        }
        // A selected node's links stand out: wider, with a pale halo.
        const bool hot = (a && a->isSelected()) || (b && b->isSelected());
        if (hot && !isSelected()) {
            QColor halo = colour.lighter(160);
            halo.setAlpha(140);
            p->setPen(QPen(halo, 7, Qt::SolidLine, Qt::RoundCap));
            p->drawPath(path());
        }
        const double w = isSelected() ? 3 : hot ? 3.2 : m_hover ? 3 : 2;
        const QColor c = isSelected() ? kPicked : colour;
        if (graph && tree) {
            // Several branches (batch 22 card C): a double line, a wide stroke in the type's colour with a light middle.
            p->setPen(QPen(c, w + 3, Qt::SolidLine, Qt::RoundCap));
            p->drawPath(path());
            p->setPen(QPen(QColor(232, 235, 239), 1.6));
            p->drawPath(path());
            drawOrder(p, c);
            return;
        }
        p->setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap));
        p->drawPath(path());
        drawOrder(p, c);
    }
    // Card 40M: a hidden link: a short stub out of the output and into the input, each ending in a small open circle,
    // with the name of the node at the other end beside it.
    void paintStubs(QPainter* p)
    {
        const bool hot = (a && a->isSelected()) || (b && b->isSelected()) || isSelected();
        const QColor c = isSelected() ? kPicked : colour;
        const QPointF s = startPoint(), e = endPoint();
        const QPointF s2 = s + QPointF(kStub, stack * 12), e2 = e - QPointF(kStub, 0);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(c, hot ? 2.6 : 2, Qt::SolidLine, Qt::RoundCap));
        if (stack) {
            QPainterPath bend(s);
            bend.cubicTo(s + QPointF(kStub * 0.6, 0), s2 - QPointF(kStub * 0.4, 0), s2);
            p->drawPath(bend);
        } else p->drawLine(s, s2);
        p->drawLine(e2, e);
        p->setBrush(QColor(250, 250, 252));
        p->setPen(QPen(c, 1.4));
        p->drawEllipse(s2, 3, 3);
        p->drawEllipse(e2, 3, 3);
        p->setFont(stubFont());
        p->setPen(QColor(70, 76, 88));
        p->drawText(QRectF(s2.x() + 5, s2.y() - 7, toWidth, 14), Qt::AlignLeft | Qt::AlignVCenter, toName);
        p->drawText(QRectF(e2.x() - 5 - fromWidth, e2.y() - 7, fromWidth, 14), Qt::AlignRight | Qt::AlignVCenter, fromName);
    }
    // For tests (NodeCanvas::linkLook): the word for how it is drawn at this view scale and view width.
    QString lookWord(NodeCanvas::WireMode mode, double scale, double half) const
    {
        const Drawn how = drawn(mode, screenLength(scale), half);
        if (nodeDetail(scale) == NodeDetail::Block && (how == Drawn::Faint || how == Drawn::Hidden)) return QStringLiteral("none");
        switch (how) {
        case Drawn::Faint: return QStringLiteral("faint");
        case Drawn::Hidden: return QStringLiteral("hidden");
        case Drawn::Shown: return QStringLiteral("shown");
        case Drawn::Fading: return QStringLiteral("fading");
        default: return QStringLiteral("normal");
        }
    }
    bool hovered() const { return m_hover; }
    // Card 38A: an input with several links: each link's place in the wiring order, in a small disc near the input.
    void drawOrder(QPainter* p, const QColor& c)
    {
        if (!graph) return;
        if (wires < 2 || order < 1) return;
        const QPointF pt = path().pointAtPercent(0.86);
        p->setPen(QPen(c, 1.4));
        p->setBrush(QColor(250, 250, 252));
        p->drawEllipse(pt, 7.5, 7.5);
        QFont f = p->font();
        f.setPointSizeF(7.5);
        f.setBold(true);
        p->setFont(f);
        p->setPen(QColor(40, 44, 52));
        p->drawText(QRectF(pt.x() - 8, pt.y() - 8, 16, 16), Qt::AlignCenter, QString::number(order));
    }

protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent* e) override
    {
        if (NodeCanvas* c = canvasOf(this)) setToolTip(c->linkTip(link));
        m_hover = true;
        update();
        QGraphicsPathItem::hoverEnterEvent(e);
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* e) override
    {
        m_hover = false;
        update();
        QGraphicsPathItem::hoverLeaveEvent(e);
    }
    void mousePressEvent(QGraphicsSceneMouseEvent* e) override
    {
        // Alt-click: a reroute point here (later: making it rebuilds the links, this one too).
        if (e->button() == Qt::LeftButton && (e->modifiers() & Qt::AltModifier)) {
            addRerouteLater(e->scenePos());
            e->accept();
            return;
        }
        QGraphicsPathItem::mousePressEvent(e);
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton) {
            addRerouteLater(e->scenePos());
            e->accept();
            return;
        }
        QGraphicsPathItem::mouseDoubleClickEvent(e);
    }

private:
    void addRerouteLater(const QPointF& at)
    {
        if (NodeCanvas* c = canvasOf(this))
            QMetaObject::invokeMethod(c, [c, l = link, at] { c->addReroute(l, at); }, Qt::QueuedConnection);
    }
    bool m_hover = false;
};

LinkEndItem::~LinkEndItem()
{
    if (m_owner) m_owner->end = nullptr;
}

void LinkEndItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*)
{
    if (!m_owner || !m_owner->endShown(p)) return;
    const bool picked = m_owner->isSelected();
    const QColor c = picked ? kPicked : m_owner->colour;
    // The wire's ends are level (linkPath leaves and arrives horizontally): a straight stub, then the arrowhead whose tip
    // touches the port's dot.
    const double tip = m_end.x() - 4.5;
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(c, 2, Qt::SolidLine, Qt::RoundCap));
    p->drawLine(QPointF(m_end.x() - kStub, m_end.y()), QPointF(tip - kHead + 1, m_end.y()));
    QPolygonF head;
    head << QPointF(tip, m_end.y()) << QPointF(tip - kHead, m_end.y() - kHead * 0.55) << QPointF(tip - kHead, m_end.y() + kHead * 0.55);
    p->setPen(QPen(c.darker(125), 1));
    p->setBrush(c);
    p->drawPolygon(head);
}

// A group, drawn as a comment frame behind its members: its colour, a title and a note.
class GroupItem : public QGraphicsObject {
public:
    GroupItem(NodeCanvas* canvas, const Group& g, const QRectF& r, double head)
        : m_canvas(canvas), m_group(g), m_rect(r), m_head(head), m_layout(frameHeaderLayout(g, r.width()))
    {
        setZValue(-2);
        setFlag(ItemIsSelectable);
    }
    const FrameHeader& header() const { return m_layout; }  // card NODEIMG, from the frame's top-left corner
    int groupId() const { return m_group.id; }
    const Group& group() const { return m_group; }
    QRectF boundingRect() const override { return m_rect; }
    static QFont titleFont(const Group& g) { return frameTitleFont(g); }
    static QFont noteFont() { return frameNoteFont(); }
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override
    {
        p->setRenderHint(QPainter::Antialiasing);
        const QColor c = frameColour(m_group.colour);
        QColor fill = c;
        fill.setAlpha(55);
        p->setPen(QPen(isSelected() ? kPicked : c.darker(115), isSelected() ? 2 : 1.2));
        p->setBrush(fill);
        p->drawRoundedRect(m_rect, 10, 10);
        if (nodeDetail(p) == NodeDetail::Block) {
            // Card 40H: far out, the frame and its title only.
            const QFont tf = titleFont(m_group);
            p->setFont(tf);
            p->setPen(c.darker(260));
            p->drawText(QRectF(m_rect.left() + 10, m_rect.top() + 3, m_rect.width() - 20, QFontMetricsF(tf).height() + 2),
                        Qt::AlignLeft | Qt::AlignVCenter, QString::fromStdString(m_group.name));
            return;
        }
        // The header: a stronger band of the same colour, as tall as its title and note need (card NODEIMG: laid out once,
        // drawn line by line as laid out, so the note never runs into the title or out of the band).
        const FrameHeader& L = m_layout;
        const double headH = std::max(m_head, L.height);
        QColor band = c;
        band.setAlpha(95);
        QPainterPath head;
        head.addRoundedRect(QRectF(m_rect.left(), m_rect.top(), m_rect.width(), headH), 10, 10);
        QPainterPath square;
        square.addRect(QRectF(m_rect.left(), m_rect.top() + headH / 2, m_rect.width(), headH / 2));
        p->setPen(Qt::NoPen);
        p->setBrush(band);
        p->drawPath(head.united(square));
        p->save();
        p->setClipRect(QRectF(m_rect.left(), m_rect.top(), m_rect.width(), headH));
        const QFont tf = titleFont(m_group);
        p->setFont(tf);
        p->setPen(c.darker(260));
        const QRectF titleBox = L.title.translated(m_rect.topLeft());
        p->drawText(titleBox, Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetricsF(tf).elidedText(QString::fromStdString(m_group.name), Qt::ElideRight, titleBox.width()));
        if (!L.noteLines.isEmpty()) {
            p->setFont(noteFont());
            p->setPen(QColor(50, 56, 66));
            const QRectF note = L.note.translated(m_rect.topLeft());
            for (qsizetype i = 0; i < L.noteLines.size(); ++i)
                p->drawText(QRectF(note.left(), note.top() + double(i) * L.lineHeight, note.width() + 40, L.lineHeight), Qt::AlignLeft | Qt::AlignVCenter,
                            L.noteLines[i]);
        }
        p->restore();
    }

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* e) override
    {
        m_last = e->scenePos();
        m_moved = false;
        QGraphicsObject::mousePressEvent(e);
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent* e) override
    {
        QPointF d = e->scenePos() - m_last;
        if (m_canvas->snap()) {
            // Whole grid steps, so the nodes stay on the grid.
            d = QPointF(std::round(d.x() / NodeCanvas::kGrid) * NodeCanvas::kGrid, std::round(d.y() / NodeCanvas::kGrid) * NodeCanvas::kGrid);
            if (d.isNull()) return;
        }
        m_last += d;
        m_moved = true;
        for (NodeId id : m_group.members)
            if (NodeItem* it = m_canvas->item(id)) it->moveBy(d.x(), d.y());
        prepareGeometryChange();
        m_rect.translate(d);
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* e) override
    {
        QGraphicsObject::mouseReleaseEvent(e);
        // Later: taking the move rebuilds the groups, this one too.
        if (m_moved) QMetaObject::invokeMethod(m_canvas, [c = m_canvas] { c->itemsMoved(); }, Qt::QueuedConnection);
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e) override
    {
        // The header: edit the title, note and colour.
        if (e->pos().y() < m_rect.top() + m_head)
            QMetaObject::invokeMethod(m_canvas, [c = m_canvas, id = m_group.id] { c->editFrame(id); }, Qt::QueuedConnection);
    }

private:
    NodeCanvas* m_canvas;
    Group m_group;
    QRectF m_rect;
    double m_head;
    FrameHeader m_layout;
    QPointF m_last;
    bool m_moved = false;
};

// The frame dialog: title, note, colour, title size.
bool frameDialog(QWidget* parent, QString& title, QString& note, unsigned& colour, double& size)
{
    QDialog d(parent);
    d.setWindowTitle(qtr("Comment Frame"));
    d.setObjectName(QStringLiteral("nodeFrameDialog"));
    auto* form = new QFormLayout(&d);
    auto* t = new QLineEdit(title, &d);
    t->setObjectName(QStringLiteral("frameTitle"));
    auto* n = new QPlainTextEdit(note, &d);
    n->setObjectName(QStringLiteral("frameNote"));
    n->setPlaceholderText(qtr("What these nodes do (optional)"));
    n->setFixedHeight(90);
    auto* c = new QComboBox(&d);
    c->setObjectName(QStringLiteral("frameColour"));
    for (const FrameColour& fc : frameColours()) {
        QPixmap swatch(14, 14);
        swatch.fill(frameColour(fc.rgb));
        c->addItem(QIcon(swatch), frameColourWord(fc.name), fc.rgb);
        if (fc.rgb == colour) c->setCurrentIndex(c->count() - 1);
    }
    auto* s = new QSpinBox(&d);
    s->setObjectName(QStringLiteral("frameTitleSize"));
    s->setRange(8, 48);
    s->setValue(size > 0 ? int(size) : 11);
    form->addRow(qtr("Title"), t);
    form->addRow(qtr("Note"), n);
    form->addRow(qtr("Colour"), c);
    form->addRow(qtr("Title size"), s);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(buttons);
    t->selectAll();
    if (d.exec() != QDialog::Accepted) return false;
    title = t->text();
    note = n->toPlainText();
    colour = c->currentData().toUInt();
    size = s->value() == 11 ? 0 : s->value();
    return true;
}

}  // namespace

QColor nodeBandColour(const NodeKind& k) { return bandColour(k); }

FrameHeader frameHeaderLayout(const Group& g, double width)
{
    FrameHeader h;
    const double pad = 10, inner = std::max(20.0, width - 2 * pad);
    const QFont tf = frameTitleFont(g);
    const QFontMetricsF tm(tf);
    const QString title = QString::fromStdString(g.name);
    // The title's own height (a fallback font for Chinese can be taller than the font's).
    const double titleH = std::max(tm.height(), tm.boundingRect(title.isEmpty() ? QStringLiteral("M") : title).height()) + 2;
    h.title = QRectF(pad, 5, inner, titleH);
    double bottom = h.title.bottom();
    const QString note = QString::fromStdString(g.note).trimmed();
    if (!note.isEmpty()) {
        const QFont nf = frameNoteFont();
        h.lineHeight = QFontMetricsF(nf).lineSpacing();
        for (const QString& para : note.split(u'\n')) {
            if (para.trimmed().isEmpty()) {
                h.noteLines << QString();
                continue;
            }
            QTextLayout layout(para, nf);
            QTextOption opt;
            opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(opt);
            layout.beginLayout();
            for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
                line.setLineWidth(inner - 4);  // a little room: drawn at another zoom a line can come out a hair wider
                h.lineHeight = std::max(h.lineHeight, line.height());
                h.noteLines << para.mid(line.textStart(), line.textLength()).trimmed();
            }
            layout.endLayout();
        }
        h.note = QRectF(pad, bottom + 4, inner, h.lineHeight * double(h.noteLines.size()));
        bottom = h.note.bottom();
    }
    h.height = bottom + 7;
    return h;
}

// ---------------------------------------------------------------- card 40H: detail by zoom

namespace {
double g_detailFull = 0.6, g_detailBlock = 0.3;
bool g_imageMode = false;  // card NODEIMG
}

void setNodeImageMode(bool on) { g_imageMode = on; }
bool nodeImageMode() { return g_imageMode; }

void setNodeDetailThresholds(double full, double block)
{
    if (!(full > 0) || !(block > 0) || block > full) return;
    g_detailFull = full;
    g_detailBlock = block;
}

std::pair<double, double> nodeDetailThresholds() { return {g_detailFull, g_detailBlock}; }

QColor nodeTimingColour(double share, bool fresh)
{
    // Our own ramp: pale amber, orange, red, deep red. The square root spreads the small shares (most nodes of a graph
    // take a few percent) so they still differ.
    struct Stop {
        double at;
        QColor c;
    };
    static const Stop stops[] = {{0.0, QColor(248, 226, 150)}, {0.3, QColor(242, 162, 64)}, {0.65, QColor(208, 64, 46)}, {1.0, QColor(136, 22, 40)}};
    const double t = std::sqrt(std::clamp(share, 0.0, 1.0));
    QColor c = stops[3].c;
    for (int i = 0; i < 3; ++i)
        if (t <= stops[i + 1].at) {
            const double f = (t - stops[i].at) / (stops[i + 1].at - stops[i].at);
            const QColor &a = stops[i].c, &b = stops[i + 1].c;
            c = QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * f), float(a.greenF() + (b.greenF() - a.greenF()) * f),
                                 float(a.blueF() + (b.blueF() - a.blueF()) * f));
            break;
        }
    if (!fresh) {  // from an earlier pass: one shade lighter
        const double w = 0.5;
        c = QColor::fromRgbF(float(c.redF() + (1 - c.redF()) * w), float(c.greenF() + (1 - c.greenF()) * w), float(c.blueF() + (1 - c.blueF()) * w));
    }
    return QColor(c.red(), c.green(), c.blue());  // 8 bits a channel, as drawn
}

NodeDetail nodeDetail(double lod)
{
    if (g_imageMode) return NodeDetail::Full;  // card NODEIMG: a picture is drawn in full whatever its scale
    return lod >= g_detailFull ? NodeDetail::Full : lod >= g_detailBlock ? NodeDetail::Medium : NodeDetail::Block; }

NodeDetail nodeDetail(const QPainter* p) { return nodeDetail(QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform())); }

const Node* NodeCanvas::Index::nodeOf(NodeId id) const
{
    const auto it = node.find(id);
    return it == node.end() ? nullptr : it->second;
}

const NodeKind* NodeCanvas::Index::kindOf(NodeId id) const
{
    const auto it = kind.find(id);
    return it == kind.end() ? nullptr : it->second;
}

std::vector<const Link*> NodeCanvas::Index::linksInto(NodeId id, const std::string& in) const
{
    std::vector<const Link*> out;
    if (const auto it = into.find(id); it != into.end())
        for (const Link* l : it->second)
            if (l->in == in) out.push_back(l);
    return out;
}

const Link* NodeCanvas::Index::linkInto(NodeId id, const std::string& in) const
{
    if (const auto it = into.find(id); it != into.end())
        for (const Link* l : it->second)
            if (l->in == in) return l;
    return nullptr;
}

QColor NodeCanvas::Index::bandOf(NodeId id) const
{
    const NodeKind* k = kindOf(id);
    if (!k) return QColor(160, 60, 60);
    const auto it = band.find(k);
    if (it != band.end()) return it->second;
    return band[k] = bandColour(*k);
}

const NodeCanvas::Index& NodeCanvas::index() const
{
    const Graph& g = m_editor->graph();
    Index& ix = m_index;
    if (ix.valid && ix.graph == &g && ix.shape == g.shapeRevision() && ix.nodeData == g.nodes().data() && ix.linkData == g.links().data() &&
        ix.nodeCount == g.nodes().size() && ix.linkCount == g.links().size())
        return ix;
    ix.graph = &g;
    ix.shape = g.shapeRevision();
    ix.nodeData = g.nodes().data();
    ix.linkData = g.links().data();
    ix.nodeCount = g.nodes().size();
    ix.linkCount = g.links().size();
    ix.node.clear();
    ix.kind.clear();
    ix.into.clear();
    ix.band.clear();
    ix.node.reserve(g.nodes().size());
    ix.kind.reserve(g.nodes().size());
    std::unordered_map<std::string, const NodeKind*> kinds;  // findKind looks through every kind: once per key
    for (const Node& n : g.nodes()) {
        ix.node.emplace(n.id, &n);
        auto k = kinds.find(n.kind);
        if (k == kinds.end()) k = kinds.emplace(n.kind, findKind(n.kind)).first;
        ix.kind.emplace(n.id, k->second);
    }
    for (const Link& l : g.links()) ix.into[l.to].push_back(&l);
    ix.valid = true;
    return ix;
}

bool readInputText(const QString& text, Type type, Data& out, QString* bad)
{
    Data values;
    // N-B: ';' inside {} or [] does not split ("{0;0;4}" is one path mask).
    QStringList parts;
    if (type == Type::Text && !text.contains(u';')) parts = QStringList{text};
    else
        for (const std::string& s : splitValues(text.toStdString())) parts << QString::fromStdString(s);
    for (const QString& part : parts) {
        const std::string t = (type == Type::Text ? part : part.trimmed()).toStdString();
        const auto c = type == Type::Any ? std::optional<Value>(readInput(t)) : convert(Value::text(t), type);
        if (!c) {
            if (bad) *bad = part.trimmed();
            return false;
        }
        values.push_back(*c);
    }
    out = std::move(values);
    return true;
}

QString inputText(const Data& d, int places)
{
    QStringList parts;
    for (const Value& v : d)
        if (v.type() != Type::Geometry) parts << shownText(v, places);
    return parts.join(QStringLiteral("; "));
}

QString inputText(const Data& d) { return inputText(d, -1); }

// ---------------------------------------------------------------- NodeItem

NodeItem::NodeItem(NodeEditorWindow* editor, NodeId id) : m_editor(editor), m_id(id)
{
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setAcceptHoverEvents(true);
    relayout();
}

void NodeItem::relayout()
{
    const Node* n = m_editor->graph().node(m_id);
    const NodeKind* k = m_editor->graph().kindOf(m_id);
    prepareGeometryChange();
    m_reroute = k && k->key == "reroute";
    m_collapsed = n && n->collapsed && !m_reroute;
    if (m_reroute) {
        m_width = kRerouteWidth;
        m_height = kRerouteHeight;
        return;
    }
    m_width = kWidth;
    const int ins = k ? int(k->inputs.size()) : 0, outs = k ? int(k->outputs.size()) : 0;
    m_rows = std::max({1, ins, outs});
    const bool slider = k && k->key == "slider";
    m_height = m_collapsed ? kHead : kHead + m_rows * kRow + (slider ? kRow + 6 : 0) + 8 + 18;  // the footer: time or problem
}

QRectF NodeItem::boundingRect() const
{
    // Batch 23: a subnet's second card; card 40I: the time written above the node.
    return m_timeRoom ? QRectF(-6, -kTimeLift, m_width + 12, m_height + 7 + kTimeLift) : QRectF(-6, -2, m_width + 12, m_height + 9);
}

QPainterPath NodeItem::shape() const
{
    QPainterPath path;
    path.addRect(QRectF(-6, -2, m_width + 12, m_height + 9));
    return path;
}

void NodeItem::setTimeRoom(bool on)
{
    if (on == m_timeRoom) return;
    prepareGeometryChange();
    m_timeRoom = on;
}

QPointF NodeItem::portPos(bool input, int index) const
{
    if (m_reroute) return mapToScene(QPointF(input ? 0 : kRerouteWidth, kRerouteHeight / 2));
    if (m_collapsed) return mapToScene(QPointF(input ? 0 : kWidth, kHead / 2));
    return mapToScene(QPointF(input ? 0 : kWidth, kHead + kRow * index + kRow / 2));
}

std::optional<std::pair<bool, int>> NodeItem::portAt(const QPointF& scenePos) const
{
    const NodeKind* k = m_editor->graph().kindOf(m_id);
    if (!k) return std::nullopt;
    const QPointF p = mapFromScene(scenePos);
    if (m_reroute || m_collapsed) {
        // The two ends; the middle of a reroute dot moves it.
        const double w = m_reroute ? kRerouteWidth : kWidth, y = m_reroute ? kRerouteHeight / 2 : kHead / 2;
        const double reach = m_reroute ? 6 : 10;
        if (!k->inputs.empty() && QLineF(p, QPointF(0, y)).length() <= reach) return std::make_pair(true, 0);
        if (!k->outputs.empty() && QLineF(p, QPointF(w, y)).length() <= reach) return std::make_pair(false, 0);
        return std::nullopt;
    }
    for (int side = 0; side < 2; ++side) {
        const bool input = side == 0;
        const int n = int(input ? k->inputs.size() : k->outputs.size());
        for (int i = 0; i < n; ++i) {
            const QPointF c(input ? 0 : kWidth, kHead + kRow * i + kRow / 2);
            // The dot, or the row's half nearest it.
            if (QLineF(p, c).length() <= 9 ||
                (std::abs(p.y() - c.y()) <= kRow / 2 && (input ? p.x() < 40 && p.x() > -8 : p.x() > kWidth - 40 && p.x() < kWidth + 8)))
                return std::make_pair(input, i);
        }
    }
    return std::nullopt;
}

bool NodeItem::hasBandPickButton() const
{
    const Node* n = m_reroute ? nullptr : m_editor->graph().node(m_id);
    return n && n->kind == dn::nodes::pick::kPickKind;
}

bool NodeItem::picking() const
{
    return !m_reroute && !m_collapsed && m_editor->pointPick && m_editor->pointPick->active() && m_editor->pointPick->node() == m_id;
}

std::optional<std::pair<int, QPointF>> NodeItem::inputPickButton() const
{
    if (m_reroute || m_collapsed) return std::nullopt;
    const NodeKind* k = m_editor->graph().kindOf(m_id);
    if (!k) return std::nullopt;
    for (int i = 0; i < int(k->inputs.size()); ++i)
        if (hasPickButton(k->key, k->inputs[size_t(i)].name)) return std::make_pair(i, QPointF(kWidth * 0.58 + 11, kHead + kRow * i + kRow / 2));
    return std::nullopt;
}

std::optional<QRectF> NodeItem::inlineField(int input) const
{
    if (m_reroute || m_collapsed) return std::nullopt;
    const Look& L = look();  // card 40H: worked out with the rest of what is drawn
    if (input < 0 || input >= int(L.ins.size())) return std::nullopt;
    return L.ins[size_t(input)].field;
}

namespace {
constexpr double kFileButton = 18;  // the folder button's width at the right end of a File field
// An input's value field (item coordinates), when it has one (not linked, a kind of value typed on the node).
std::optional<QRectF> fieldRect(const NodeKind& k, int input, bool linked)
{
    const Port& p = k.inputs[size_t(input)];
    if (!fieldType(p) || linked) return std::nullopt;
    const double kWidth = NodeItem::kWidth, kHead = NodeItem::kHead, kRow = NodeItem::kRow;
    // From after the port's name to the middle (an output shares the row) or the right edge.
    QFont f;
    f.setPointSizeF(10);
    const double nameW = std::min(70.0, QFontMetricsF(f).horizontalAdvance(NodeEditorWindow::portWord(k, p.name)));
    const double right = input < int(k.outputs.size()) ? kWidth * 0.58 : kWidth - 10;
    double left = 12 + nameW + 6;
    if (right - left < 40) left = right - 40;
    const double y = kHead + kRow * input;
    return QRectF(left, y + 2, right - left, kRow - 4);
}
}  // namespace

const NodeItem::Look& NodeItem::look(bool blockOnly) const
{
    const Graph& g = m_editor->graph();
    NodeCanvas* canvas = canvasOf(this);
    const NodeState* s = g.state(m_id);
    const unsigned epoch = canvas ? canvas->epoch() : 0;
    const NodeId computing = m_editor->computingNode();
    Look& L = m_look;
    if (L.valid && L.graph == &g && L.revision == g.revision() && L.data == g.dataRevision() && L.epoch == epoch && L.state == s &&
        (!s || (L.stateRevision == s->revision && L.dirty == s->dirty && L.stopped == s->stopped)) && L.computing == computing &&
        (L.full || blockOnly))
        return L;
    {
        // The shortened texts outlive the look (paint() checks each against its text and room).
        std::vector<Look::Short> shortened = std::move(L.shortened);
        const QFont shortFont = L.shortFont;
        L = Look{};
        if (g_lean) L.shortened = std::move(shortened), L.shortFont = shortFont;
    }
    L.valid = true;
    L.graph = &g;
    L.revision = g.revision();
    L.data = g.dataRevision();
    L.epoch = epoch;
    L.state = s;
    L.stateRevision = s ? s->revision : 0;
    L.dirty = s && s->dirty;
    L.stopped = s && s->stopped;
    L.computing = computing;
    const NodeCanvas::Index* ix = canvas ? &canvas->index() : nullptr;
    const Node* n = ix ? ix->nodeOf(m_id) : g.node(m_id);
    if (!n) return L;
    L.exists = true;
    const NodeKind* k = ix ? ix->kindOf(m_id) : g.kindOf(m_id);
    L.kind = k;
    auto linksInto = [&](const std::string& in) { return ix ? ix->linksInto(m_id, in).size() : g.linksInto(m_id, in).size(); };
    if (m_reroute) {
        L.rerouteColour = canvas ? NodeCanvas::typeColour(canvas->outputType(m_id, "Out")) : QColor(130, 136, 146);
        return L;
    }
    L.bypass = n->bypass;
    L.frozen = n->frozen;  // card 40L
    L.preview = n->preview;
    L.secondCard = k && (k->category == "Subnet" && k->key != kSubnetInput && k->key != kSubnetOutput && k->key.rfind("loop.", 0) != 0 ||
                         k->category == "User" && k->wholeTree);
    L.failed = s && !s->error.empty() && !n->bypass;
    L.warned = s && s->error.empty() && !s->warnings.empty() && !n->bypass;
    L.band = k ? bandColour(*k) : QColor(160, 60, 60);
    L.title = nodeTitle(m_editor, *n, k);
    if (ix) L.anyIn = ix->into.count(m_id) && !ix->into.at(m_id).empty();
    else
        for (const Link& l : g.links()) L.anyIn = L.anyIn || l.to == m_id;
    // The value an input not linked holds (as Graph::inputData without links).
    auto ownData = [&](const Port& port) -> Data {
        if (const auto it = n->values.find(port.name); it != n->values.end()) return it->second;
        return port.defaults;
    };
    auto modsOf = [&](bool output, const std::string& port) {
        const auto& m = output ? n->outputMods : n->inputMods;
        const auto it = m.find(port);
        return it == m.end() ? 0u : it->second;
    };
    // 2026-12-25: far out a node is a block in its colour (paintBlock): its ports' texts, their widths and the footer
    // are not drawn and not worked out (with thousands of nodes in view they were, for every node, each time results
    // came in). A Slider's or Number's value is read from its ports, so those are worked out in full.
    const bool full = !blockOnly || (k && (k->key == "slider" || k->key == "number"));
    L.full = full;
    if (k && full) {
        L.ins.resize(k->inputs.size());
        for (int i = 0; i < int(k->inputs.size()); ++i) {
            const Port& port = k->inputs[size_t(i)];
            InLook& in = L.ins[size_t(i)];
            in.linked = linksInto(port.name) > 0;
            in.colour = NodeCanvas::typeColour(port.type);
            in.mods = modsOf(false, port.name);
            in.text = NodeEditorWindow::portWord(*k, port.name);
            in.field = fieldRect(*k, i, in.linked);
            if (in.field) {
                const Data d = ownData(port);
                in.boolean = port.type == Type::Boolean;
                if (in.boolean) in.on = !d.empty() && d[0].asBoolean() && *d[0].asBoolean();
                in.number = port.type == Type::Number || port.type == Type::Integer;
                in.arrows = in.number && d.size() <= 1;
                if (!in.boolean) in.value = valueText(d, port.name == "Value" ? shownPlaces(n) : -1);
                in.file = isFileInput(*k, port.name);
                if (in.file && d.size() == 1) in.value = QFileInfo(QString::fromStdString(toText(d[0]))).fileName();  // the name, not the folders
            } else if (!in.linked) {
                const QString v = valueText(ownData(port));
                if (!v.isEmpty()) in.text += QStringLiteral(" = ") + v;
            }
        }
        L.outs.resize(k->outputs.size());
        for (int i = 0; i < int(k->outputs.size()); ++i) {
            const Port& port = k->outputs[size_t(i)];
            OutLook& out = L.outs[size_t(i)];
            out.colour = canvas ? NodeCanvas::typeColour(canvas->outputType(m_id, port.name)) : L.band;
            out.mods = modsOf(true, port.name);
            out.text = NodeEditorWindow::portWord(*k, port.name);
            // A single short result is shown beside its name (a number's value).
            if (s && size_t(i) < s->outputs.size() && s->outputs[size_t(i)].size() == 1 &&
                s->outputs[size_t(i)][0].type() != Type::Geometry && s->outputs[size_t(i)][0].type() != Type::Text)
                out.text = valueText(s->outputs[size_t(i)], shownPlaces(n)) + QStringLiteral(" · ") + out.text;
            const bool field = i < int(L.ins.size()) && L.ins[size_t(i)].field;  // batch 23: beside a field
            out.from = field ? L.ins[size_t(i)].field->right() + 4 : kWidth * 0.3;
            // Card 77H: an input's name and an output's value on one row share it (a Solver's "Energy 3285.004262042" was
            // drawn over "Goals 3"): each gets what it needs when both fit, else the input at least two fifths.
            if (!field && i < int(L.ins.size())) {
                QFont pf;
                pf.setPointSizeF(10);
                const QFontMetricsF pm(pf);
                const double avail = kWidth - 30, wIn = pm.horizontalAdvance(L.ins[size_t(i)].text) + 4, wOut = pm.horizontalAdvance(out.text) + 4;
                const bool both = wIn + wOut <= avail;
                const double inRoom = both ? wIn : std::clamp(avail - wOut, avail * 0.4, avail * 0.62);
                out.from = std::max(10 + inRoom + 8, both ? kWidth * 0.3 : 0.0);
                out.from = std::min(out.from, kWidth - 10 - std::min(wOut, avail - inRoom));
                L.ins[size_t(i)].room = out.from - 16;
            }
        }
        // Card NODEIMG: a Slider's or Number's value, for the collapsed bar and the far-out block.
        if (k->key == "slider" || k->key == "number") {
            const int vi = k->inputIndex("Value");
            if (vi >= 0 && size_t(vi) < L.ins.size()) {
                const InLook& v = L.ins[size_t(vi)];
                if (v.field) L.badge = v.value;
                else if (!v.linked) L.badge = valueText(ownData(k->inputs[size_t(vi)]), shownPlaces(n));
            }
            if (L.badge.isEmpty() && s && !s->outputs.empty() && s->outputs[0].size() == 1) L.badge = valueText(s->outputs[0], shownPlaces(n));
        }
        if (k->key == "slider") {
            L.slider = true;
            const Data lo = g.inputData(m_id, "Min"), hi = g.inputData(m_id, "Max"), v = g.inputData(m_id, "Value");
            auto num = [](const Data& d, double f) {
                const auto c = d.empty() ? std::nullopt : convert(d[0], Type::Number);
                return c ? *c->asNumber() : f;
            };
            double a = num(lo, 0), b = num(hi, 10);
            if (a > b) std::swap(a, b);
            L.sliderT = b > a ? std::clamp((num(v, 0) - a) / (b - a), 0.0, 1.0) : 0;
        }
    }
    // Card 40I: the node's time with timing on (read from its state; a subnet's covers everything inside it).
    if (m_editor->timingShown()) {
        const NodeEditorWindow::NodeTiming t = m_editor->nodeTiming(m_id);
        if (t.known && t.ms >= m_editor->timingThreshold() && !n->bypass) {
            L.timed = true;
            L.timeFresh = t.fresh;
            L.timeColour = nodeTimingColour(t.share, t.fresh);
            L.timeText = (t.container ? QStringLiteral("\u03a3 ") : QString()) + NodeEditorWindow::timeText(t.ms);
        }
    }
    if (!full) return L;
    // Footer: the problem, or how long it took and how many results.
    L.hasFooterPen = true;
    if (n->bypass) {
        L.footerPen = QColor(90, 96, 110);
        L.footer = qtr("Bypassed: inputs pass through");
    } else if (n->frozen) {  // card 40L
        L.footerPen = QColor(60, 92, 124);
        L.footer = qtr("Frozen");
    } else if (int was = 0; !L.failed && dn::nodes::assetBaseKey(n->kind, &was) != n->kind && was > 0) {  // card 44F
        L.footerPen = QColor(150, 90, 20);
        L.footer = qtr("Version %1 of %2: right-click to update", was, dn::nodes::assetVersion(dn::nodes::assetBaseKey(n->kind)));
    } else if (n->prop("display.template") == "1" && !L.failed && !L.warned) {  // card 44F
        L.footerPen = QColor(100, 110, 128);
        L.footer = qtr("Template: drawn as a reference");
    } else if (L.failed || L.warned) {
        L.footerPen = L.failed ? QColor(190, 30, 30) : QColor(170, 100, 0);
        L.footer = problems(s);
    } else if (s && s->stopped) {
        L.footerPen = QColor(170, 100, 0);
        L.footer = qtr("Stopped");
    } else if (s && s->dirty && computing == m_id) {  // batch 23: the one the thread is on
        L.footerPen = QColor(40, 110, 200);
        L.footer = qtr("Computing…");
    } else if (s && s->dirty) {
        L.footerPen = QColor(120, 120, 130);
        L.footer = qtr("Waiting");
    } else if (s && n->kind == "model.pick") {  // card 37A: what it holds
        L.footerPen = QColor(60, 110, 70);
        L.footer = m_editor->referenceSummary(m_id);
    } else if (s && n->kind == dn::nodes::pick::kPickKind) {  // card NPICK: how many it holds
        const size_t picked = s->outputs.empty() ? 0 : s->outputs[0].size();
        L.footerPen = picked ? QColor(60, 110, 70) : QColor(150, 90, 20);
        L.footer = picked ? qtr("%1 picked", int(picked)) : qtr("Nothing picked: Pick in View");
        // Card NPICK-2: nothing to pick on, said plainly with the node that gave nothing.
        if (!picked && g.inputTree(m_id, dn::nodes::pick::kInput).empty()) {
            L.footerPen = QColor(170, 100, 0);
            if (const auto l = g.linkInto(m_id, dn::nodes::pick::kInput)) {
                const Node* from = g.node(l->from);
                const NodeKind* fk = from ? g.kindOf(from->id) : nullptr;
                const QString who = from && !from->prop("name").empty() ? QString::fromStdString(from->prop("name")) : fk ? m_editor->kindTitle(*fk) : QString();
                L.footer = qtr("Geometry is empty: %1 gave 0 items", who);
            } else {
                L.footer = qtr("Geometry is empty: connect points or geometry");
            }
        }
    } else if (s) {
        L.footerPen = QColor(120, 126, 136);
        size_t count = 0, branches = 1;
        for (const Data& d : s->outputs) count = std::max(count, d.size());
        for (const Tree& t : s->trees) {  // batch 28 card D: a tree's branches show
            count = std::max(count, t.count());
            branches = std::max(branches, t.branches.size());
        }
        const QString ms = QString::number(s->ms, 'f', s->ms < 10 ? 2 : 0);
        L.footer = branches > 1 ? qtr("%1 ms · %2 results · %3 branches", ms, int(count), int(branches)) : qtr("%1 ms · %2 results", ms, int(count));
    } else L.hasFooterPen = false;
    return L;
}

Value NodeItem::scrubbed(const Value& start, dn::nodes::Type type, double dx, bool fine)
{
    const auto n = convert(start, Type::Number);
    const double v0 = n ? *n->asNumber() : 0;
    if (type == Type::Integer) {
        const double perStep = fine ? 30 : 6;  // pixels per whole step
        return Value::integer((long long)std::llround(v0 + std::trunc(dx / perStep)));
    }
    // A tenth of the number's size per pixel (0.1 for 1-9, 1 for 10-99 ...), a hundredth with Shift.
    const double step = std::pow(10.0, std::floor(std::log10(std::max(1.0, std::abs(v0))))) / (fine ? 100.0 : 10.0);
    const double v = std::round((v0 + dx * step) / step) * step;
    return Value::number(std::abs(v) < step * 1e-6 ? 0.0 : v);
}

Value NodeItem::stepped(const Value& start, dn::nodes::Type type, int dir, bool fine)
{
    const auto n = convert(start, Type::Number);
    const double v0 = n ? *n->asNumber() : 0;
    if (type == Type::Integer) return Value::integer((long long)std::llround(v0) + dir);
    // A tenth of the number's size (0.1 for 0-9, 1 for 10-99 ...), a hundredth with Shift: 10 steps down to 9, then by 0.1.
    const double step = std::pow(10.0, std::floor(std::log10(std::max(1.0, std::abs(v0))))) / (fine ? 100.0 : 10.0);

    double v = v0 + dir * step;
    v = std::round(v / step * 1e6) / 1e6 * step;  // no 0.30000000000000004
    return Value::number(std::abs(v) < step * 1e-6 ? 0.0 : v);
}

int NodeItem::fieldArrowAt(int input, const QPointF& pos) const
{
    const auto field = inlineField(input);
    if (!field || !field->contains(pos)) return 0;
    const NodeKind* k = m_editor->graph().kindOf(m_id);
    const Port& port = k->inputs[size_t(input)];
    if ((port.type != Type::Number && port.type != Type::Integer) || m_editor->graph().inputData(m_id, port.name).size() > 1) return 0;
    const double w = std::min(14.0, field->width() / 4);
    if (pos.x() < field->left() + w) return -1;
    if (pos.x() > field->right() - w) return 1;
    return 0;
}

dn::nodes::Type NodeItem::fieldValueType(int input) const
{
    const Graph& g = m_editor->graph();
    const NodeKind* k = g.kindOf(m_id);
    if (!k || input < 0 || input >= int(k->inputs.size())) return Type::Any;
    const dn::nodes::Type t = k->inputs[size_t(input)].type;
    const Node* n = g.node(m_id);
    if (t == Type::Number && n && n->kind == "number" && n->prop("number.type") == "integer") return Type::Integer;
    return t;
}

void NodeItem::stepField(bool first)
{
    const NodeKind* k = m_editor->graph().kindOf(m_id);
    if (!k || m_step.input < 0 || m_step.input >= int(k->inputs.size()) || !hasInlineField(m_step.input)) return stopStepping();
    const Port& port = k->inputs[size_t(m_step.input)];
    const Data d = m_editor->graph().inputData(m_id, port.name);
    Value v = stepped(d.empty() ? Value::number(0) : d[0], fieldValueType(m_step.input), m_step.dir, m_step.fine);
    if (port.type == Type::Number && v.asInteger()) v = Value::number(double(*v.asInteger()));
    m_editor->edit(first ? qtr("Step Value") : QString(), [&] { m_editor->graph().setValue(m_id, port.name, {v}); });
}

void NodeItem::stopStepping()
{
    if (m_repeat) m_repeat->stop();
    if (m_step.input >= 0) {
        m_step = {};
        update();
        m_editor->liveEditDone();  // card NODEDRAG
    }
}

bool NodeItem::sceneEvent(QEvent* e)
{
    if (e->type() == QEvent::UngrabMouse) stopStepping();  // the mouse went elsewhere while an arrow was held
    return QGraphicsObject::sceneEvent(e);
}


QRectF NodeItem::sliderBar() const { return QRectF(12, kHead + m_rows * kRow + 8, kWidth - 24, 10); }

void NodeItem::setSliderFrom(double x, bool fine)
{
    const Graph& g = m_editor->graph();
    const auto num = [&](const char* port, double fallback) {
        const Data d = g.inputData(m_id, port);
        const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Number);
        return v ? *v->asNumber() : fallback;
    };
    double lo = num("Min", 0), hi = num("Max", 10);
    if (lo > hi) std::swap(lo, hi);
    const QRectF bar = sliderBar();
    double t = std::clamp((x - bar.left()) / bar.width(), 0.0, 1.0);
    if (fine && hi > lo)  // Shift: a tenth of the movement, from where the drag started
        t = std::clamp((m_slideFromValue - lo) / (hi - lo) + (x - m_slideFromX) / bar.width() * 0.1, 0.0, 1.0);
    double v = lo + t * (hi - lo);
    // Steps of a hundredth of the range, in round numbers.
    const double step = std::pow(10.0, std::floor(std::log10(std::max(1e-9, (hi - lo) / (fine ? 1000 : 100)))));
    v = std::round(v / step) * step;
    m_editor->graph().setValue(m_id, "Value", {Value::number(v)});
}

void NodeItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*)
{
    // Card 40H: what is drawn comes from look() (worked out when something changed, not every frame); how much of it
    // depends on the zoom (nodeDetail): all of it from 60 %, the band, name and ports from 30 %, a block below.
    const double lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
    const NodeDetail detail = nodeDetail(lod);
    const Look& L = look(g_lean && detail == NodeDetail::Block && !m_reroute);
    if (!L.exists) return;
    const NodeKind* k = L.kind;
    p->setRenderHint(QPainter::Antialiasing);
    if (m_reroute) {
        // A dot on the link, in its type's colour, the link drawn through it.
        const QColor c = L.rerouteColour;
        const QPointF mid(kRerouteWidth / 2, kRerouteHeight / 2);
        if (detail == NodeDetail::Block) {
            p->setPen(Qt::NoPen);
            p->setBrush(isSelected() ? kPicked : c);
            p->drawEllipse(mid, 6, 6);
            return;
        }
        p->setPen(QPen(c, 2));
        p->drawLine(QPointF(0, mid.y()), QPointF(kRerouteWidth, mid.y()));
        p->setPen(QPen(isSelected() ? kPicked : c.darker(150), isSelected() ? 2.2 : 1.2));
        p->setBrush(c);
        p->drawEllipse(mid, 6, 6);
        return;
    }
    if (detail == NodeDetail::Block) {
        paintBlock(p, L, lod);
        return;
    }
    if (detail == NodeDetail::Medium) {
        paintMedium(p, L);
        paintTime(p, L, detail);
        return;
    }
    if (L.bypass) p->setOpacity(effectiveOpacity() * 0.55);  // switched off: faded, and striped below
    const QRectF box(0, 0, kWidth, m_height);
    if (L.secondCard) {
        // Batch 23: a subnet or a saved subnet node: a second card behind it, so it reads as "more inside".
        p->setPen(QPen(QColor(92, 98, 108, 160), 1.1));
        p->setBrush(QColor(232, 236, 242));
        p->drawRoundedRect(box.translated(5, 5), 8, 8);
    }
    const bool failed = L.failed, warned = L.warned;
    QColor border = isSelected() ? kPicked : failed ? QColor(214, 48, 48) : warned ? QColor(226, 150, 30) : QColor(92, 98, 108);
    // Body.
    p->setPen(QPen(border, isSelected() || failed || warned ? 2.2 : 1.2));
    p->setBrush(failed ? QColor(252, 236, 236) : QColor(248, 249, 251));
    p->drawRoundedRect(box, 8, 8);
    // Band and title.
    const QColor band = L.band;
    // Card 40H: the band's outline is the same for every node: made once (united() is slow), not every frame.
    static const QPainterPath openHead = [] {
        QPainterPath head;
        head.addRoundedRect(QRectF(0, 0, kWidth, kHead), 8, 8);
        QPainterPath square;
        square.addRect(QRectF(0, kHead / 2, kWidth, kHead / 2));
        return head.united(square);
    }();
    static const QPainterPath closedHead = [] {
        QPainterPath head;
        head.addRoundedRect(QRectF(0, 0, kWidth, kHead), 8, 8);
        return head;
    }();
    const QPainterPath& head = m_collapsed ? closedHead : openHead;
    p->setPen(Qt::NoPen);
    p->setBrush(band);
    p->drawPath(head);
    if (m_collapsed && (isSelected() || failed || warned)) {
        p->setPen(QPen(border, 2.2));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(box, 8, 8);
    }
    QFont f = p->font();
    // Card 40H: texts shortened to their room once per look (and painter font), not every frame. Slots: 0 the title,
    // 1 the footer, then three per input (name, field's name, value), then one per output.
    Look& M = m_look;
    if (M.shortened.size() != 2 + 3 * L.ins.size() + L.outs.size() || M.shortFont != f) {
        M.shortFont = f;
        M.shortened.assign(2 + 3 * L.ins.size() + L.outs.size(), Look::Short{});
    }
    auto shortened = [&](size_t slot, const QString& s, const QFontMetricsF& fm, double width) -> const QString& {
        Look::Short& c = M.shortened[slot];
        if (c.width != width || c.from != s) {
            c.to = elided(s, fm, width);
            c.from = s;
            c.width = width;
        }
        return c.to;
    };
    f.setPointSizeF(11);
    f.setBold(true);
    p->setFont(f);
    p->setPen(Qt::white);
    double titleRoom = hasBandPickButton() ? 22 : 0;  // card NPICK: room for the pick button
    if (m_collapsed && !L.badge.isEmpty()) titleRoom += paintBadge(p, L, kWidth - 46) + 4;  // card NODEIMG: the value on the bar
    p->setFont(f);
    p->setPen(Qt::white);
    p->drawText(QRectF(10, 0, kWidth - 54 - titleRoom, kHead), Qt::AlignVCenter | Qt::AlignLeft, shortened(0, L.title, QFontMetricsF(f), kWidth - 56 - titleRoom));
    // The collapse arrow: down when open, right when collapsed.
    {
        const QPointF c = collapseButton();
        QPolygonF tri;
        if (m_collapsed) tri << c + QPointF(-3, -5) << c + QPointF(4, 0) << c + QPointF(-3, 5);
        else tri << c + QPointF(-5, -3) << c + QPointF(5, -3) << c + QPointF(0, 4);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(255, 255, 255, 220));
        p->drawPolygon(tri);
    }
    // Preview off: a small crossed eye-ring in the band's corner.
    p->setPen(QPen(QColor(255, 255, 255, L.preview ? 230 : 110), 1.4));
    p->setBrush(Qt::NoBrush);
    const QPointF eye = eyeButton();
    p->drawEllipse(eye, 6, 3.6);
    p->drawEllipse(eye, 1.6, 1.6);
    if (!L.preview) p->drawLine(eye + QPointF(-7, 5), eye + QPointF(7, -5));
    // Card NPICK: Pick in View (a cross in a ring) on a Pick Points node's band.
    if (hasBandPickButton()) paintPickGlyph(p, pickButton(), QColor(255, 255, 255, 235), picking() ? QBrush(QColor(242, 122, 24)) : QBrush(Qt::NoBrush));
    f.setBold(false);
    f.setPointSizeF(10);
    p->setFont(f);
    const QFontMetricsF fm(f);
    if (m_collapsed) {
        // Every port on the bar's two ends: one dot each side (filled when something is linked there).
        p->setPen(QPen(QColor(70, 76, 86), 1.2));
        if (k && !k->inputs.empty()) {
            p->setBrush(L.anyIn ? QColor(70, 76, 86) : QColor(255, 255, 255));
            p->drawEllipse(QPointF(0, kHead / 2), 4.5, 4.5);
        }
        if (k && !k->outputs.empty()) {
            p->setBrush(band.lighter(130));
            p->drawEllipse(QPointF(kWidth, kHead / 2), 4.5, 4.5);
        }
    } else if (k) {
        for (int i = 0; i < int(L.ins.size()); ++i) {
            const InLook& in = L.ins[size_t(i)];
            const double y = kHead + kRow * i;
            const QColor tc = in.colour;
            p->setPen(QPen(tc.darker(130), 1.4));
            p->setBrush(in.linked ? tc : QColor(255, 255, 255));
            p->drawEllipse(QPointF(0, y + kRow / 2), 4.5, 4.5);
            const double mark = paintPortMarks(p, in.mods, QPointF(8, y + kRow / 2), true);
            if (const auto& field = in.field) {
                // Batch 23: the value in a field of its own: click to type, drag a number left or right (Shift: finer),
                // tick a yes/no.
                p->setPen(QColor(40, 44, 52));
                p->drawText(QRectF(10 + mark, y, field->left() - 12 - mark, kRow), Qt::AlignVCenter | Qt::AlignLeft,
                            shortened(2 + 3 * size_t(i), in.text, fm, field->left() - 12 - mark));
                const bool scrubbing = m_scrub.input == i;
                p->setPen(QPen(scrubbing ? kPicked : QColor(196, 202, 212), 1));
                p->setBrush(scrubbing ? QColor(255, 244, 228) : QColor(236, 240, 246));
                p->drawRoundedRect(*field, 4, 4);
                if (in.boolean) {
                    const bool on = in.on;
                    const QRectF tick(field->left() + 4, field->center().y() - 5, 10, 10);
                    p->setPen(QPen(QColor(90, 96, 110), 1.2));
                    p->setBrush(on ? QColor(66, 128, 206) : QColor(255, 255, 255));
                    p->drawRoundedRect(tick, 2, 2);
                    if (on) {
                        p->setPen(QPen(Qt::white, 1.6));
                        p->drawPolyline(QPolygonF{tick.topLeft() + QPointF(2, 5), tick.topLeft() + QPointF(4.5, 7.5), tick.topLeft() + QPointF(8, 2.5)});
                    }
                    p->setPen(QColor(40, 44, 52));
                    p->drawText(field->adjusted(18, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft, on ? qtr("Yes") : qtr("No"));
                } else {
                    const bool number = in.number;
                    if (in.arrows) {
                        // Arrows at both ends (batch 28 card D: a click on one steps the value, held it repeats); the
                        // middle opens the field to type in, a drag scrubs.
                        const double cy = field->center().y();
                        for (int dir : {-1, 1}) {
                            const bool held = m_step.input == i && m_step.dir == dir;
                            p->setPen(QPen(held ? kPicked : QColor(120, 126, 140), held ? 1.8 : 1.3));
                            const double x = dir < 0 ? field->left() + 3 : field->right() - 3;
                            p->drawLine(QPointF(x, cy), QPointF(x - dir * 3.5, cy - 3.5));
                            p->drawLine(QPointF(x, cy), QPointF(x - dir * 3.5, cy + 3.5));
                        }
                    }
                    p->setPen(QColor(30, 34, 42));
                    const QRectF tr = field->adjusted(number ? 8 : 4, 0, number ? -8 : in.file ? -kFileButton : -3, 0);
                    p->drawText(tr, Qt::AlignVCenter | (number ? Qt::AlignHCenter : Qt::AlignLeft), shortened(3 + 3 * size_t(i), in.value, fm, tr.width()));
                }
                if (in.file) {  // a folder at the field's right end: a click on it opens the file dialog
                    const QPointF c(field->right() - kFileButton / 2, field->center().y());
                    p->setPen(QPen(QColor(90, 96, 110), 1.2));
                    p->setBrush(QColor(255, 236, 190));
                    p->drawPolygon(QPolygonF{c + QPointF(-6, 4.5), c + QPointF(-6, -4.5), c + QPointF(-1.5, -4.5), c + QPointF(0, -2.5), c + QPointF(6, -2.5), c + QPointF(6, 4.5)});
                }
                continue;
            }
            p->setPen(QColor(40, 44, 52));
            const double room = (in.room > 0 ? in.room : kWidth * 0.62) - mark;  // card 77H
            p->drawText(QRectF(10 + mark, y, room, kRow), Qt::AlignVCenter | Qt::AlignLeft, shortened(4 + 3 * size_t(i), in.text, fm, room));
        }
        if (const auto pb = inputPickButton())  // card NPICK: the pick button beside an Anchor's Point
            paintPickGlyph(p, pb->second, QColor(70, 76, 86), QColor(255, 236, 214));
        for (int i = 0; i < int(L.outs.size()); ++i) {
            const OutLook& out = L.outs[size_t(i)];
            const double y = kHead + kRow * i;
            const QColor tc = out.colour;
            p->setPen(QPen(tc.darker(130), 1.4));
            p->setBrush(tc);
            p->drawEllipse(QPointF(kWidth, y + kRow / 2), 4.5, 4.5);
            const double mark = paintPortMarks(p, out.mods, QPointF(kWidth - 8, y + kRow / 2), false);
            p->setPen(QColor(40, 44, 52));
            const double from = out.from;
            p->drawText(QRectF(from, y, kWidth - 10 - mark - from, kRow), Qt::AlignVCenter | Qt::AlignRight, shortened(2 + 3 * L.ins.size() + size_t(i), out.text, fm, kWidth - 10 - mark - from));
        }
        if (L.slider) {
            const QRectF bar = sliderBar();
            const double t = L.sliderT;
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(220, 224, 230));
            p->drawRoundedRect(bar, 5, 5);
            p->setBrush(band);
            p->drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * t, bar.height()), 5, 5);
            p->setBrush(Qt::white);
            p->setPen(QPen(band.darker(130), 1.4));
            p->drawEllipse(QPointF(bar.left() + bar.width() * t, bar.center().y()), 7, 7);
        }
    }
    if (!m_collapsed) {
        // Footer: the problem, or how long it took and how many results.
        const QRectF foot(8, m_height - 20, kWidth - 16, 18);
        f.setPointSizeF(9);
        p->setFont(f);
        if (L.hasFooterPen) p->setPen(L.footerPen);
        if (picking()) {
            // Card NPICK-2: Done (N) and Cancel while picking in the viewports.
            const int n = int(m_editor->pointPick->picks().size());
            p->setPen(QColor(40, 110, 200));
            p->drawText(QRectF(foot.left(), foot.top(), pickDoneRect().left() - foot.left() - 4, foot.height()), Qt::AlignVCenter | Qt::AlignLeft,
                        qtr("Picking…"));
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(47, 123, 216));
            p->drawRoundedRect(pickDoneRect(), 6, 6);
            p->setBrush(QColor(226, 230, 236));
            p->drawRoundedRect(pickCancelRect(), 6, 6);
            p->setPen(Qt::white);
            p->drawText(pickDoneRect(), Qt::AlignCenter, qtr("Done (%1)", n));
            p->setPen(QColor(40, 44, 52));
            p->drawText(pickCancelRect(), Qt::AlignCenter, qtr("Cancel"));
        } else {
            p->drawText(foot, Qt::AlignVCenter | Qt::AlignLeft, shortened(1, L.footer, QFontMetricsF(f), foot.width()));
        }
    }
    paintStripes(p, box, L);
    paintTime(p, L, detail);
}

// Stripes across the body: grey for a bypassed node; blue-grey the other way, on a blue-grey wash, for a frozen one (card
// 40L).
void NodeItem::paintStripes(QPainter* p, const QRectF& box, const Look& L)
{
    if (!L.bypass && !L.frozen) return;
    p->save();
    QPainterPath clip;
    clip.addRoundedRect(box, 8, 8);
    p->setClipPath(clip);
    const double h = box.height(), w = box.width();
    if (L.frozen) {
        p->setOpacity(effectiveOpacity());  // card 41A: not 1: a node the find (40J) dims stays dimmed
        p->fillRect(box, QColor(120, 150, 180, 46));
        p->setPen(QPen(QColor(84, 118, 152, 120), 2.4));
        for (double x = -h; x < w + h; x += 10) p->drawLine(QPointF(x, 0), QPointF(x + h, h));
    }
    if (L.bypass) {
        p->setPen(QPen(QColor(90, 96, 110, 120), 3));
        for (double x = -h; x < w; x += 14) p->drawLine(QPointF(x, h), QPointF(x + h, 0));
    }
    p->restore();
}

// Card 40I: a node's time with timing on. Full: a band under the title bar in the colour of its share and the time in a
// tab above the node's top right corner; Medium: a thicker band and the time, bigger, in the title bar's right end (a
// block's colour is the time's: paintBlock).
void NodeItem::paintTime(QPainter* p, const Look& L, NodeDetail detail)
{
    if (!L.timed) return;
    p->setOpacity(effectiveOpacity());  // card 41A: not 1: the time of a node the find (40J) dims is dimmed with it
    const bool medium = detail == NodeDetail::Medium;
    const double h = medium ? 7 : 4;
    p->setPen(Qt::NoPen);
    p->setBrush(L.timeColour);
    if (m_collapsed) p->drawRect(QRectF(1, kHead - h, kWidth - 2, h));
    else p->drawRect(QRectF(1, kHead, kWidth - 2, h));
    QFont f = p->font();
    f.setBold(true);
    f.setItalic(!L.timeFresh);
    f.setPointSizeF(medium ? 13 : 8.5);
    p->setFont(f);
    const QFontMetricsF fm(f);
    const double w = fm.horizontalAdvance(L.timeText) + (medium ? 12 : 10);
    const QRectF tab = medium ? QRectF(kWidth - w - 4, 3, w, kHead - 6) : QRectF(kWidth - w - 2, -kTimeLift + 1, w, kTimeLift - 3);
    const QColor c = L.timeColour;
    p->setPen(QPen(c.darker(135), 1));
    p->setBrush(c);
    p->drawRoundedRect(tab, 4, 4);
    const bool dark = 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF() < 0.55;
    p->setPen(dark ? QColor(255, 255, 255) : QColor(50, 30, 20));
    p->drawText(tab, Qt::AlignCenter, L.timeText);
}

// Card NODEIMG: a Slider's or Number's value in a light pill on the title bar, its right end at `right`; its width.
double NodeItem::paintBadge(QPainter* p, const Look& L, double right)
{
    QFont f = p->font();
    f.setBold(true);
    f.setPointSizeF(10);
    const QFontMetricsF fm(f);
    const QString text = fm.elidedText(L.badge, Qt::ElideRight, 80);
    const double w = fm.horizontalAdvance(text) + 12;
    const QRectF pill(right - w, 5, w, kHead - 10);
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(255, 255, 255, 235));
    p->drawRoundedRect(pill, 6, 6);
    p->setFont(f);
    p->setPen(L.band.darker(170));
    p->drawText(pill, Qt::AlignCenter, text);
    return w;
}

// Card 40H, 30 % to 60 %: the body, the band with the name (not shortened: clipped to the band), a problem's border,
// the port dots; no port names, value fields, footer or preview eye.
void NodeItem::paintMedium(QPainter* p, const Look& L)
{
    if (L.bypass) p->setOpacity(effectiveOpacity() * 0.55);
    const QRectF box(0, 0, kWidth, m_height);
    if (L.secondCard) {
        p->setPen(QPen(QColor(92, 98, 108, 160), 1.1));
        p->setBrush(QColor(232, 236, 242));
        p->drawRoundedRect(box.translated(5, 5), 8, 8);
    }
    const QColor border = isSelected() ? kPicked : L.failed ? QColor(214, 48, 48) : L.warned ? QColor(226, 150, 30) : QColor(92, 98, 108);
    const bool strong = isSelected() || L.failed || L.warned;
    p->setPen(QPen(border, strong ? 2.2 : 1.2));
    p->setBrush(L.failed ? QColor(252, 236, 236) : QColor(248, 249, 251));
    p->drawRoundedRect(box, 8, 8);
    QPainterPath head;
    head.addRoundedRect(QRectF(0, 0, kWidth, kHead), 8, 8);
    if (!m_collapsed) head.addRect(QRectF(0, kHead / 2, kWidth, kHead / 2));
    head.setFillRule(Qt::WindingFill);
    p->setPen(Qt::NoPen);
    p->setBrush(L.band);
    p->drawPath(head);
    if (m_collapsed && strong) {
        p->setPen(QPen(border, 2.2));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(box, 8, 8);
    }
    QFont f = p->font();
    f.setPointSizeF(11);
    f.setBold(true);
    p->setFont(f);
    p->setPen(Qt::white);
    const double badge = m_collapsed && !L.badge.isEmpty() ? paintBadge(p, L, kWidth - 8) + 4 : 0;  // card NODEIMG
    p->setFont(f);
    p->setPen(Qt::white);
    p->drawText(QRectF(10, 0, kWidth - 20 - badge, kHead), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                badge > 0 ? QFontMetricsF(f).elidedText(L.title, Qt::ElideRight, kWidth - 20 - badge) : L.title);  // clipped to the band
    const NodeKind* k = L.kind;
    if (m_collapsed) {
        p->setPen(QPen(QColor(70, 76, 86), 1.2));
        if (k && !k->inputs.empty()) {
            p->setBrush(L.anyIn ? QColor(70, 76, 86) : QColor(255, 255, 255));
            p->drawEllipse(QPointF(0, kHead / 2), 4.5, 4.5);
        }
        if (k && !k->outputs.empty()) {
            p->setBrush(L.band.lighter(130));
            p->drawEllipse(QPointF(kWidth, kHead / 2), 4.5, 4.5);
        }
    } else {
        for (int i = 0; i < int(L.ins.size()); ++i) {
            const InLook& in = L.ins[size_t(i)];
            p->setPen(QPen(in.colour.darker(130), 1.4));
            p->setBrush(in.linked ? in.colour : QColor(255, 255, 255));
            p->drawEllipse(QPointF(0, kHead + kRow * i + kRow / 2), 4.5, 4.5);
        }
        for (int i = 0; i < int(L.outs.size()); ++i) {
            const OutLook& out = L.outs[size_t(i)];
            p->setPen(QPen(out.colour.darker(130), 1.4));
            p->setBrush(out.colour);
            p->drawEllipse(QPointF(kWidth, kHead + kRow * i + kRow / 2), 4.5, 4.5);
        }
    }
    paintStripes(p, box, L);
}

// Card 40H, below 30 %: a rounded block in the category's colour (a problem's border, the selection kept) and the name
// in big bold letters while the node is big enough on screen to read it.
void NodeItem::paintBlock(QPainter* p, const Look& L, double lod)
{
    if (L.bypass) p->setOpacity(effectiveOpacity() * 0.55);
    const QRectF box(0, 0, kWidth, m_height);
    const bool strong = isSelected() || L.failed || L.warned;
    if (strong) {
        QPen pen(isSelected() ? kPicked : L.failed ? QColor(214, 48, 48) : QColor(226, 150, 30), 2.2);
        pen.setCosmetic(true);
        p->setPen(pen);
    } else p->setPen(Qt::NoPen);
    // Card 40I: with timing on, a heat map: the block in its time's colour, a node below the threshold greyed.
    QColor fill = L.band;
    if (L.timed) fill = L.timeColour;
    else if (m_editor->timingShown()) fill = QColor::fromRgbF(float(0.4 * fill.redF() + 0.6 * 0.82), float(0.4 * fill.greenF() + 0.6 * 0.83),
                                                             float(0.4 * fill.blueF() + 0.6 * 0.85));
    p->setBrush(fill);
    if (kWidth * lod < 12) {
        // A few pixels: corners cannot be seen; a plain rectangle is cheaper.
        p->setRenderHint(QPainter::Antialiasing, false);
        p->drawRect(box);
    } else p->drawRoundedRect(box, 8, 8);
    if (L.frozen && kWidth * lod >= 12) paintStripes(p, box, L);  // card 40L: frozen shows at any size it can
    if (kWidth * lod < 48 || L.title.isEmpty()) return;  // too small to read
    QFont f = p->font();
    f.setBold(true);
    f.setPointSizeF(std::min(m_height * 0.4, 11.0 / lod));
    p->setFont(f);
    const bool dark = !L.timed || 0.299 * fill.redF() + 0.587 * fill.greenF() + 0.114 * fill.blueF() < 0.55;
    p->setPen(dark ? QColor(255, 255, 255) : QColor(50, 30, 20));
    if (L.timed) {  // card 40I: the time under the name
        p->drawText(box.adjusted(8, 0, -8, -m_height * 0.45), Qt::AlignBottom | Qt::AlignLeft, L.title);
        p->drawText(box.adjusted(8, m_height * 0.55, -8, 0), Qt::AlignTop | Qt::AlignLeft, L.timeText);
        return;
    }
    if (!L.badge.isEmpty()) {  // card NODEIMG: a Slider's or Number's value with its name ("Slider 0.35")
        if (m_collapsed) {
            p->drawText(box.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, L.title + QStringLiteral("  ") + L.badge);
            return;
        }
        p->drawText(box.adjusted(8, 0, -8, -m_height * 0.5), Qt::AlignBottom | Qt::AlignLeft | Qt::TextSingleLine, L.title);
        QFont v = f;
        v.setBold(false);
        p->setFont(v);
        p->drawText(box.adjusted(8, m_height * 0.52, -8, 0), Qt::AlignTop | Qt::AlignLeft | Qt::TextSingleLine, L.badge);
        return;
    }
    p->drawText(box.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, L.title);
}

void NodeItem::mousePressEvent(QGraphicsSceneMouseEvent* e)
{
    NodeCanvas* canvas = canvasOf(this);
    if (e->button() == Qt::LeftButton && canvas) {
        if (const auto port = portAt(e->scenePos())) {
            canvas->beginWire(m_id, port->first, port->second, e->scenePos());
            e->accept();
            return;
        }
        const NodeKind* k = m_editor->graph().kindOf(m_id);
        if (!m_collapsed && k && k->key == "slider" && sliderBar().adjusted(-8, -8, 8, 8).contains(e->pos()) &&
            !m_editor->graph().linkInto(m_id, "Value")) {
            m_sliding = true;
            m_slideFromX = e->pos().x();
            const Data v = m_editor->graph().inputData(m_id, "Value");
            const auto c = v.empty() ? std::nullopt : convert(v[0], Type::Number);
            m_slideFromValue = c ? *c->asNumber() : 0;
            m_editor->edit(qtr("Slide"), [&] { setSliderFrom(e->pos().x()); });
            e->accept();
            return;
        }
        // Batch 23: the value fields on the node.
        for (int i = 0; k && i < int(k->inputs.size()); ++i) {
            const auto field = inlineField(i);
            if (!field || !field->contains(e->pos())) continue;
            const Port& port = k->inputs[size_t(i)];
            const Data d = m_editor->graph().inputData(m_id, port.name);
            if (port.type == Type::Boolean) {
                const bool on = !d.empty() && d[0].asBoolean() && *d[0].asBoolean();
                m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(m_id, port.name, {Value::boolean(!on)}); });
            } else if ((port.type == Type::Number || port.type == Type::Integer) && d.size() <= 1) {
                if (const int dir = fieldArrowAt(i, e->pos())) {
                    // Batch 28 card D: an arrow steps the value; held, it goes on stepping. One undo step.
                    m_step = {i, dir, bool(e->modifiers() & Qt::ShiftModifier)};
                    stepField(true);
                    if (!m_repeat) {
                        m_repeat = new QTimer(this);
                        QObject::connect(m_repeat, &QTimer::timeout, this, [this] {
                            m_repeat->setInterval(70);
                            stepField(false);
                        });
                    }
                    m_repeat->start(400);
                    update();
                    e->accept();
                    return;
                }
                m_scrub = {i, double(e->screenPos().x()), d.empty() ? (port.type == Type::Integer ? Value::integer(0) : Value::number(0)) : d[0], false};
                update();
            } else if (isFileInput(*k, port.name) && e->pos().x() > field->right() - kFileButton) {
                QMetaObject::invokeMethod(m_editor, [ed = m_editor, id = m_id] { chooseNodeFile(ed, id); }, Qt::QueuedConnection);
            } else if (canvas) {
                const NodeId id = m_id;
                QMetaObject::invokeMethod(canvas, [canvas, id, i] { canvas->openInlineEditor(id, i); }, Qt::QueuedConnection);
            }
            e->accept();
            return;
        }
        if (!m_reroute) {
            // The arrow in the band: collapse or open (later: the canvas lays this node out again).
            if (QLineF(e->pos(), collapseButton()).length() <= 8) {
                QMetaObject::invokeMethod(canvas, [canvas, id = m_id] { canvas->setCollapsed({id}); }, Qt::QueuedConnection);
                e->accept();
                return;
            }
            // Card NPICK-2: Done and Cancel while picking; the band's pick button then finishes.
            if (picking()) {
                const bool done = pickDoneRect().contains(e->pos()) || QLineF(e->pos(), pickButton()).length() <= 9;
                if (done || pickCancelRect().contains(e->pos())) {
                    QPointer<NodePointPickController> c = m_editor->pointPick;
                    QMetaObject::invokeMethod(m_editor, [c, done] {
                        if (c && c->active()) done ? c->finish() : c->cancel();
                    }, Qt::QueuedConnection);
                    e->accept();
                    return;
                }
            }
            // Card NPICK: Pick in View on a Pick Points node; the pick button beside an Anchor's Point.
            if (hasBandPickButton() && QLineF(e->pos(), pickButton()).length() <= 9) {
                QMetaObject::invokeMethod(m_editor, [ed = m_editor, id = m_id] { startNodePointPick(ed, id); }, Qt::QueuedConnection);
                e->accept();
                return;
            }
            if (const auto pb = inputPickButton(); pb && QLineF(e->pos(), pb->second).length() <= 8) {
                const NodeKind* pk = m_editor->graph().kindOf(m_id);
                const std::string input = pk ? pk->inputs[size_t(pb->first)].name : std::string();
                const QPoint global = e->screenPos();
                QWidget* parent = canvas;
                QMetaObject::invokeMethod(m_editor, [ed = m_editor, id = m_id, input, parent, global] { pickForInput(ed, id, input, parent, global); },
                                          Qt::QueuedConnection);
                e->accept();
                return;
            }
            // The eye in the band: preview on or off.
            if (QLineF(e->pos(), eyeButton()).length() <= 9) {
                const bool on = !m_editor->graph().node(m_id)->preview;
                m_editor->edit(on ? qtr("Preview On") : qtr("Preview Off"), [&] { m_editor->graph().setPreview(m_id, on); });
                m_eyeDrag = true;  // card 40L: dragged on over other nodes, each is set the same (the same undo step)
                m_eyeOn = on;
                e->accept();
                return;
            }
        }
    }
    QGraphicsObject::mousePressEvent(e);
}

void NodeItem::mouseMoveEvent(QGraphicsSceneMouseEvent* e)
{
    if (m_step.input >= 0) return;  // an arrow held: the node stays put
    if (m_eyeDrag) {  // card 40L: the eye dragged over nodes: each one passed gets the same preview, no new undo step
        if (scene())
            for (QGraphicsItem* it : scene()->items(e->scenePos()))
                if (auto* ni = dynamic_cast<NodeItem*>(it); ni && !ni->isReroute()) {
                    const Node* n = m_editor->graph().node(ni->id());
                    if (n && n->preview != m_eyeOn) m_editor->edit(QString(), [&] { m_editor->graph().setPreview(ni->id(), m_eyeOn); });
                    break;
                }
        return;
    }
    if (m_sliding) {
        // Live: the value changes as it is dragged; one undo step for the whole drag (taken at the press).
        const double x = e->pos().x();
        const bool fine = e->modifiers() & Qt::ShiftModifier;
        m_editor->edit({}, [&] { setSliderFrom(x, fine); });
        return;
    }
    if (m_scrub.input >= 0) {
        // Batch 23: a number field dragged left or right; Shift for small steps. One undo step for the drag.
        const double dx = e->screenPos().x() - m_scrub.fromX;
        if (!m_scrub.moved && std::abs(dx) < 3) return;
        const NodeKind* k = m_editor->graph().kindOf(m_id);
        if (!k || m_scrub.input >= int(k->inputs.size())) return;
        const Port& port = k->inputs[size_t(m_scrub.input)];
        Value v = scrubbed(m_scrub.start, fieldValueType(m_scrub.input), dx, e->modifiers() & Qt::ShiftModifier);
        if (port.type == Type::Number && v.asInteger()) v = Value::number(double(*v.asInteger()));
        const bool first = !m_scrub.moved;
        m_scrub.moved = true;
        m_editor->edit(first ? qtr("Drag Value") : QString(), [&] { m_editor->graph().setValue(m_id, port.name, {v}); });
        return;
    }
    QGraphicsObject::mouseMoveEvent(e);
}

void NodeItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* e)
{
    // Card NODEDRAG: a value dragged and let go: the document gets the graph's text, and the final value computes now.
    if (m_eyeDrag) {  // card 40L
        m_eyeDrag = false;
        m_editor->liveEditDone();
        return;
    }
    if (m_step.input >= 0) {  // batch 28 card D: an arrow let go
        stopStepping();
        return;
    }
    if (m_sliding) {
        m_sliding = false;
        m_editor->liveEditDone();
        return;
    }
    if (m_scrub.input >= 0) {  // batch 23: let go; a click without a drag opens the field to type in
        const int input = m_scrub.input;
        const bool moved = m_scrub.moved;
        m_scrub = {};
        update();
        if (moved) m_editor->liveEditDone();
        if (!moved)
            if (NodeCanvas* canvas = canvasOf(this)) {
                const NodeId id = m_id;
                QMetaObject::invokeMethod(canvas, [canvas, id, input] { canvas->openInlineEditor(id, input); }, Qt::QueuedConnection);
            }
        return;
    }
    const bool moved = e->buttonDownScenePos(Qt::LeftButton) != e->scenePos();
    QGraphicsObject::mouseReleaseEvent(e);
    if (moved)
        if (NodeCanvas* canvas = canvasOf(this)) canvas->itemsMoved();
}

void NodeItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e)
{
    NodeCanvas* canvas = canvasOf(this);
    // The title bar: collapse to it, or open again.
    if (canvas && !m_reroute && e->pos().y() < kHead && e->button() == Qt::LeftButton) {
        QMetaObject::invokeMethod(canvas, [canvas, id = m_id] { canvas->setCollapsed({id}); }, Qt::QueuedConnection);
        return;
    }
    // Batch 23: a double click on a value field is a second click there (tick again; open the number to type).
    if (const NodeKind* fk = m_editor->graph().kindOf(m_id); fk && e->button() == Qt::LeftButton)
        for (int i = 0; i < int(fk->inputs.size()); ++i)
            if (const auto field = inlineField(i); field && field->contains(e->pos())) {
                mousePressEvent(e);
                return;
            }
    // A Pick from Model node: a double click on it takes the objects selected in the model (as Use Selected).
    if (const NodeKind* pk = m_editor->graph().kindOf(m_id); pk && pk->key == "model.pick" && e->button() == Qt::LeftButton) {
        m_editor->useModelSelection(m_id);
        return;
    }
    // Batch 23: a subnet (or a saved node, read only) is gone into with a double click on its body.
    if (canvas && e->button() == Qt::LeftButton)
        if (const Node* n = m_editor->graph().node(m_id); n && (isSubnetNode(*n) || isAssetKey(n->kind))) {
            QMetaObject::invokeMethod(m_editor, [ed = m_editor, id = m_id] { ed->enterSubnet(id); }, Qt::QueuedConnection);
            return;
        }
    // A script node: its code in a window of its own (2026-11-22, the user: the panel's code box is too small to write in).
    if (const Node* n = m_editor->graph().node(m_id); n && isScriptNode(*n) && e->button() == Qt::LeftButton) {
        QMetaObject::invokeMethod(m_editor, [ed = m_editor, id = m_id] { openScriptWindow(ed, id); }, Qt::QueuedConnection);
        return;
    }
    // A Boolean node's value flips with a double click on it.
    const NodeKind* k = m_editor->graph().kindOf(m_id);
    if (k && k->key == "boolean" && !m_editor->graph().linkInto(m_id, "Value")) {
        const Data d = m_editor->graph().inputData(m_id, "Value");
        const bool on = !d.empty() && d[0].asBoolean() && *d[0].asBoolean();
        m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(m_id, "Value", {Value::boolean(!on)}); });
        return;
    }
    QGraphicsObject::mouseDoubleClickEvent(e);
}

void NodeItem::hoverMoveEvent(QGraphicsSceneHoverEvent* e)
{
    // A port: its type and value. A collapsed node: what it is and any problem.
    NodeCanvas* canvas = canvasOf(this);
    QString tip;
    if (canvas)
        if (const auto port = portAt(e->scenePos())) tip = canvas->portTip(m_id, port->first, port->second);
    if (tip.isEmpty() && m_collapsed) {
        const NodeKind* k = m_editor->graph().kindOf(m_id);
        tip = QStringLiteral("<b>%1</b>").arg((k ? m_editor->kindTitle(*k) : QString()).toHtmlEscaped());
        const QString pr = problems(m_editor->graph().state(m_id));
        if (!pr.isEmpty()) tip += QStringLiteral("<br>") + pr.toHtmlEscaped();
    }
    // Card 58F: an open node's footer (a problem, a warning) cut short to the node's width: the whole of it over the footer.
    if (tip.isEmpty() && !m_collapsed && !m_reroute && e->pos().y() >= m_height - 22) {
        const QString full = look().footer;
        QFont f;
        f.setPointSizeF(9);
        if (!full.isEmpty() && (full.contains(u'\n') || QFontMetricsF(f).horizontalAdvance(full) > kWidth - 16))
            tip = full.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"));
    }
    if (tip != toolTip()) setToolTip(tip);
    QGraphicsObject::hoverMoveEvent(e);
}

QVariant NodeItem::itemChange(GraphicsItemChange change, const QVariant& value)
{
    if (change == ItemSelectedHasChanged) QMetaObject::invokeMethod(m_editor, [ed = m_editor] { ed->selectionChanged(); }, Qt::QueuedConnection);
    // Snapping: a node moved by hand lands on the dot grid (the graph's own places are taken as they are).
    if (change == ItemPositionChange && scene() && m_editor->property("dnDragging").toBool())
        if (NodeCanvas* canvas = canvasOf(this); canvas && canvas->snap()) return canvas->snapped(value.toPointF());
    if (change == ItemPositionHasChanged && scene())
        if (NodeCanvas* canvas = canvasOf(this)) {
            canvas->followLinks(this);  // the user, 2026-11-19: the links did not follow a dragged node
            canvas->viewport()->update();
        }
    return QGraphicsObject::itemChange(change, value);
}

// ---------------------------------------------------------------- NodeCanvas

NodeCanvas::NodeCanvas(NodeEditorWindow* editor) : m_editor(editor), m_scene(new QGraphicsScene(this))
{
    setScene(m_scene);
    setAcceptDrops(true);
    m_scene->setSceneRect(-20000, -20000, 40000, 40000);
    setRenderHint(QPainter::Antialiasing);
    setDragMode(RubberBandDrag);
    setTransformationAnchor(AnchorUnderMouse);
    // Card 40H measured Smart and BoundingRect updates and item caching (docs/commands/node_benchmark.md): the update
    // modes gave nothing (a dragged node repaints the whole view anyway, the minimap with it); ItemCoordinateCache was
    // 7-18x slower zoomed out, DeviceCoordinateCache faster at 100 % but every zoom step drops it, and parts of a node
    // that change without an update() of their own would show stale. Kept: the whole view, no cache.
    setViewportUpdateMode(FullViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::StrongFocus);
    setObjectName(QStringLiteral("nodeCanvas"));
    viewport()->setMouseTracking(true);
    centerOn(300, 150);
    connect(m_scene, &QGraphicsScene::selectionChanged, m_editor, [this] { m_editor->selectionChanged(); });
    QSettings s;
    m_snap = s.value(QStringLiteral("nodeEditor/snap"), false).toBool();
    m_minimap = s.value(QStringLiteral("nodeEditor/minimap"), true).toBool();
    // Card 40H: how much of a node is drawn by zoom (the thresholds can be changed in the settings).
    setNodeDetailThresholds(s.value(QStringLiteral("nodeEditor/detailFull"), 0.6).toDouble(), s.value(QStringLiteral("nodeEditor/detailBlock"), 0.3).toDouble());
    m_wireMode = WireMode(std::clamp(s.value(QStringLiteral("nodeEditor/wireMode"), 0).toInt(), 0, 2));  // card 40M
    m_quick = new NodeQuickAdd(editor, this);
}

NodeCanvas::~NodeCanvas()
{
    // The scene empties itself as it goes and says the selection changed: nobody is to look at the half-gone items.
    m_scene->disconnect(m_editor);
    m_items.clear();
    m_watches.clear();  // card 40K: the scene deletes them
}

NodeItem* NodeCanvas::item(NodeId id) const
{
    const auto it = m_items.find(id);
    return it == m_items.end() ? nullptr : it->second;
}

void NodeCanvas::sync()
{
    ++m_epoch;  // card 40H: every node works out what it draws again
    const Graph& g = m_editor->graph();
    std::set<NodeId> alive;
    for (const Node& n : g.nodes()) {
        alive.insert(n.id);
        NodeItem* it = item(n.id);
        if (!it) {
            it = new NodeItem(m_editor, n.id);
            m_scene->addItem(it);
            m_items[n.id] = it;
        } else it->relayout();
        it->setTimeRoom(m_editor->timingShown());  // card 40I
        syncTreePanel(it, m_editor);  // a Panel's sheet (batch 22 card C)
        syncInputWidget(it, m_editor);  // a special input's widget (batch 24 card N)
        if (it->pos() != QPointF(n.x, n.y)) it->setPos(n.x, n.y);
        it->update();
    }
    for (auto it = m_items.begin(); it != m_items.end();) {
        if (!alive.count(it->first)) {
            delete it->second;
            it = m_items.erase(it);
        } else ++it;
    }
    rebuildLinks();
    rebuildGroups();
    syncWatches();  // card 40K
    applyFindLook();  // card 40J: new items dimmed or not as the find says
    m_syncedRevision = g.revision();
    viewport()->update();
}

void NodeCanvas::syncNodes(const std::vector<NodeId>& ids)
{
    const Graph& g = m_editor->graph();
    for (NodeId id : ids)
        if (!item(id) || !g.node(id)) return sync();  // not what the canvas has: all of it again
    ++m_epoch;  // every node works out what it draws again (the downstream ones are dirty now)
    bool resized = false;
    for (NodeId id : ids) {
        NodeItem* it = item(id);
        const QRectF was = it->boundingRect();
        it->relayout();
        syncTreePanel(it, m_editor);
        syncInputWidget(it, m_editor);
        if (it->boundingRect() != was) followLinks(it), resized = true;
    }
    if (resized) rebuildGroups();  // a frame fits its nodes
    if (!m_watches.empty()) syncWatches();  // card 40K: the bubbles say the new values
    m_syncedRevision = g.revision();
    viewport()->update();
}

// ---------------------------------------------------------------- card 40J: find

void NodeCanvas::setFindHits(std::optional<std::unordered_set<NodeId>> hits, NodeId current)
{
    m_findOn = hits.has_value();
    m_findHits = hits ? std::move(*hits) : std::unordered_set<NodeId>{};
    m_findCurrent = current;
    applyFindLook();
    viewport()->update();
}

void NodeCanvas::applyFindLook()
{
    // The nodes that match stay as they are, the rest are faded; a link stays when both its ends match.
    constexpr double kFaded = 0.22;
    for (auto& [id, it] : m_items) it->setOpacity(!m_findOn || m_findHits.count(id) ? 1.0 : kFaded);
    for (QGraphicsItem* i : m_linkItems) {
        const auto* l = static_cast<LinkItem*>(i);
        i->setOpacity(!m_findOn || (m_findHits.count(l->link.from) && m_findHits.count(l->link.to)) ? 1.0 : kFaded);
    }
    for (auto& [key, w] : m_watches) w->setOpacity(!m_findOn || m_findHits.count(key.first) ? 1.0 : kFaded);  // card 40K
}

// ---------------------------------------------------------------- card 40K: watched values

void NodeCanvas::syncWatches()
{
    const Graph& g = m_editor->graph();
    std::set<std::pair<NodeId, std::string>> alive;
    for (const Node& n : g.nodes()) {
        if (n.props.empty()) continue;
        NodeItem* ni = item(n.id);
        if (!ni) continue;
        for (const nodewatch::Spec& spec : nodewatch::of(g, n)) {
            const auto key = std::make_pair(n.id, spec.key);
            alive.insert(key);
            WatchItem*& w = m_watches[key];
            if (!w) {
                w = new WatchItem(m_editor, spec);
                m_scene->addItem(w);
            } else w->setSpec(spec);
            w->setPos(ni->portPos(spec.input, spec.index));
            w->setContent(nodewatch::content(g, spec));
        }
    }
    for (auto it = m_watches.begin(); it != m_watches.end();) {
        if (!alive.count(it->first)) {
            delete it->second;
            it = m_watches.erase(it);
        } else ++it;
    }
}

void NodeCanvas::placeWatches(const NodeItem* moved)
{
    if (m_watches.empty()) return;
    for (auto it = m_watches.lower_bound({moved->id(), std::string()}); it != m_watches.end() && it->first.first == moved->id(); ++it)
        it->second->setPos(moved->portPos(it->second->spec().input, it->second->spec().index));
}

WatchItem* NodeCanvas::watchItem(NodeId id, const std::string& key) const
{
    const auto it = m_watches.find({id, key});
    return it == m_watches.end() ? nullptr : it->second;
}

std::vector<WatchItem*> NodeCanvas::watchItems() const
{
    std::vector<WatchItem*> out;
    for (const auto& [key, w] : m_watches) out.push_back(w);
    return out;
}

void NodeCanvas::addWatchActions(QMenu& menu, NodeId id, bool input, int index)
{
    const NodeKind* k = m_editor->graph().kindOf(id);
    if (!k || index < 0 || size_t(index) >= (input ? k->inputs.size() : k->outputs.size())) return;
    const std::string port = (input ? k->inputs : k->outputs)[size_t(index)].name;
    menu.addSeparator();
    if (m_editor->watching(id, input, port)) {
        QAction* a = menu.addAction(qtr("Stop Watching This Value"), this, [this, id, input, port] { m_editor->setWatch(id, input, port, false); });
        a->setObjectName(QStringLiteral("nodeWatchOff"));
        return;
    }
    QAction* a = menu.addAction(qtr("Watch This Value"), this, [this, id, input, port] { m_editor->setWatch(id, input, port, true); });
    a->setObjectName(QStringLiteral("nodeWatchOn"));
    a->setToolTip(qtr("A bubble beside the port shows its value and follows every recompute (drag it aside, x closes it)."));
    if (m_editor->watchCount() >= NodeEditorWindow::kMaxWatches) {
        a->setEnabled(false);
        a->setText(qtr("Watch This Value (at most %1 in a graph)", NodeEditorWindow::kMaxWatches));
    }
}

// ---------------------------------------------------------------- card 40M: how wires are drawn

NodeCanvas::WireShow NodeCanvas::wireShow(const Node& n, const std::string& input)
{
    if (n.props.empty()) return WireShow::Normal;
    const auto it = n.props.find(wireKey(input));
    if (it == n.props.end()) return WireShow::Normal;
    return it->second == "hidden" ? WireShow::Hidden : it->second == "faint" ? WireShow::Faint : WireShow::Normal;
}

void NodeCanvas::setWireShow(const std::vector<std::pair<NodeId, std::string>>& inputs, WireShow show)
{
    Graph& g = m_editor->graph();
    std::vector<std::pair<NodeId, std::string>> all;
    for (const auto& [id, in] : inputs) {
        const NodeKind* k = g.kindOf(id);
        if (!k) continue;
        if (in.empty())
            for (const Port& p : k->inputs) all.emplace_back(id, p.name);
        else if (k->inputIndex(in) >= 0) all.emplace_back(id, in);
    }
    bool change = false;
    for (const auto& [id, in] : all)
        if (const Node* n = g.node(id); n && wireShow(*n, in) != show) change = true;
    if (!change) return;
    const std::string word = show == WireShow::Hidden ? "hidden" : show == WireShow::Faint ? "faint" : std::string();
    // A prop the computing does not read: the nodes are not computed again for it.
    m_editor->edit(show == WireShow::Hidden ? qtr("Hide Wires") : show == WireShow::Faint ? qtr("Faint Wires") : qtr("Normal Wires"), [&] {
        for (const auto& [id, in] : all) g.setProp(id, wireKey(in), word, false);
    });
}

void NodeCanvas::setWireMode(WireMode mode)
{
    if (mode == m_wireMode) return;
    m_wireMode = mode;
    QSettings().setValue(QStringLiteral("nodeEditor/wireMode"), int(mode));
    viewport()->update();
    emit optionsChanged();
}

QGraphicsItem* NodeCanvas::linkItemOf(const Link& l) const
{
    for (QGraphicsItem* i : m_linkItems)
        if (static_cast<LinkItem*>(i)->link == l) return i;
    return nullptr;
}

QString NodeCanvas::linkLook(const Link& l) const
{
    const auto* li = static_cast<const LinkItem*>(linkItemOf(l));
    if (!li) return {};
    return li->lookWord(m_wireMode, LinkItem::scaleOf(transform()), viewport()->width() / 2.0);
}

std::optional<std::pair<QPointF, QPointF>> NodeCanvas::linkStubs(const Link& l) const
{
    const auto* li = static_cast<const LinkItem*>(linkItemOf(l));
    if (!li || li->show != WireShow::Hidden) return std::nullopt;
    const QPointF s = li->startPoint(), e = li->endPoint();
    return std::make_pair(s + QPointF(LinkItem::kStub / 2, li->stack * 6), e - QPointF(LinkItem::kStub / 2, 0));
}

void NodeCanvas::addWireActions(QMenu& menu, NodeId id, int input)
{
    const Graph& g = m_editor->graph();
    std::vector<std::pair<NodeId, std::string>> targets;
    std::optional<WireShow> now;
    QString title;
    const std::vector<NodeId> sel = selectedNodes();
    const bool many = sel.size() > 1 && (id == 0 || std::find(sel.begin(), sel.end(), id) != sel.end());
    if (input >= 0 && !many) {
        // One input: its own wire.
        const NodeKind* k = g.kindOf(id);
        const Node* n = g.node(id);
        if (!k || !n || size_t(input) >= k->inputs.size()) return;
        targets.emplace_back(id, k->inputs[size_t(input)].name);
        now = wireShow(*n, k->inputs[size_t(input)].name);
        title = qtr("Wire Display");
    } else {
        // Several nodes selected (or the node's own menu): every input of the selected nodes; ticked when all agree.
        const std::vector<NodeId> ids = sel.empty() && id ? std::vector<NodeId>{id} : sel;
        std::optional<WireShow> same;
        bool mixed = false;
        for (NodeId n : ids) {
            targets.emplace_back(n, std::string());
            const Node* node = g.node(n);
            const NodeKind* k = g.kindOf(n);
            if (!node || !k) continue;
            for (const Port& p : k->inputs) {
                if (g.linksInto(n, p.name).empty()) continue;
                const WireShow w = wireShow(*node, p.name);
                if (same && *same != w) mixed = true;
                same = w;
            }
        }
        if (targets.empty()) return;
        if (!mixed) now = same.value_or(WireShow::Normal);
        title = ids.size() > 1 ? qtr("Wires into the %1 Selected Nodes", int(ids.size())) : qtr("Wires into This Node");
    }
    menu.addSeparator();
    QMenu* sub = menu.addMenu(title);
    sub->setObjectName(QStringLiteral("nodeWireMenu"));
    const std::vector<std::tuple<WireShow, QString, const char*, QString>> rows = {
        {WireShow::Normal, qtr("Drawn in Full"), "nodeWireNormal", qtr("Draw the wire in full")},
        {WireShow::Faint, qtr("Faint"), "nodeWireFaint", qtr("Thin and see-through; in full while a node at either end is selected")},
        {WireShow::Hidden, qtr("Hidden"), "nodeWireHidden",
         qtr("Only a short stub at each end with the other node's name; the whole wire shows while the mouse is on a stub")},
    };
    for (const auto& [show, text, name, tip] : rows) {
        QAction* a = sub->addAction(text, this, [this, targets, s = show] { setWireShow(targets, s); });
        a->setObjectName(QLatin1String(name));
        a->setCheckable(true);
        a->setChecked(now == show);
        a->setToolTip(tip);
    }
    sub->setToolTipsVisible(true);
}

QColor NodeCanvas::findColour() { return QColor(232, 176, 20); }

void NodeCanvas::drawFindRings(QPainter* p)
{
    if (!m_findOn || m_findHits.empty()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setBrush(Qt::NoBrush);
    for (const NodeId id : m_findHits) {
        const NodeItem* it = item(id);
        if (!it) continue;
        const QRectF r = it->mapRectToScene(QRectF(QPointF(0, 0), it->size())).adjusted(-5, -5, 5, 5);
        const bool current = id == m_findCurrent;
        QPen pen(findColour(), current ? 4 : 2);
        pen.setCosmetic(true);
        p->setPen(pen);
        p->drawRoundedRect(r, 9, 9);
        if (current) {
            QPen outer(QColor(findColour().red(), findColour().green(), findColour().blue(), 90), 9);
            outer.setCosmetic(true);
            p->setPen(outer);
            p->drawRoundedRect(r.adjusted(-3, -3, 3, 3), 11, 11);
        }
    }
    p->restore();
}

void NodeCanvas::refreshNodes()
{
    ++m_epoch;  // card 40H: computed results came in: every node works out what it draws again
    const bool timing = m_editor->timingShown();  // card 40I
    // 2026-12-25: the whole viewport is drawn again below (the view's update mode is FullViewportUpdate): asking each
    // of thousands of nodes for its own repaint as well cost 3.5 ms of the next frame and changed nothing.
    for (auto& [id, it] : m_items) {
        it->setTimeRoom(timing);
        if (!g_lean) it->update();
    }
    // Computed results tell an Any output's real type: the links take its colour.
    for (QGraphicsItem* i : m_linkItems)
        if (auto* l = static_cast<LinkItem*>(i)) l->colour = typeColour(outputType(l->link.from, l->link.out));
    syncWatches();  // card 40K: the bubbles say the new values
    viewport()->update();
}

void NodeCanvas::rebuildLinks()
{
    for (QGraphicsItem* i : m_linkItems) delete i;
    m_linkItems.clear();
    const Graph& g = m_editor->graph();
    const Index& ix = index();  // card 40H
    std::map<std::pair<NodeId, std::string>, int> hiddenOut;  // card 40M: hidden links leaving one output, stacked
    for (const Link& l : g.links()) {
        NodeItem* a = item(l.from);
        NodeItem* b = item(l.to);
        const NodeKind* ka = ix.kindOf(l.from);
        const NodeKind* kb = ix.kindOf(l.to);
        if (!a || !b || !ka || !kb) continue;
        auto* li = new LinkItem(l, &g, a, b, typeColour(outputType(l.from, l.out)));
        li->setWire(linkPath(a->portPos(false, ka->outputIndex(l.out)), b->portPos(true, kb->inputIndex(l.in))));
        // Card 40M: the input's own wire setting (a prop of the node it goes into).
        if (const Node* to = ix.nodeOf(l.to); to && !to->props.empty()) {
            const WireShow show = wireShow(*to, l.in);
            if (show == WireShow::Hidden) {
                const Node* from = ix.nodeOf(l.from);
                li->setHidden(from ? nodeTitle(m_editor, *from, ka) : QString(), nodeTitle(m_editor, *to, kb), hiddenOut[{l.from, l.out}]++);
            } else li->show = show;
        }
        m_scene->addItem(li);
        m_scene->addItem(li->end);  // card NODEIMG: its input end over the nodes
        m_linkItems.push_back(li);
    }
}

void NodeCanvas::followLinks(const NodeItem* moved)
{
    const Index& ix = index();  // card 40H
    for (QGraphicsItem* i : m_linkItems) {
        auto* l = static_cast<LinkItem*>(i);
        if (l->a != moved && l->b != moved) continue;
        const NodeKind* ka = ix.kindOf(l->link.from);
        const NodeKind* kb = ix.kindOf(l->link.to);
        if (!ka || !kb) continue;
        l->setWire(linkPath(l->a->portPos(false, ka->outputIndex(l->link.out)), l->b->portPos(true, kb->inputIndex(l->link.in))));
    }
    placeWatches(moved);  // card 40K
}

// Card 58F: a node's rectangle with what hangs off it (a Panel node's text box below it, its own child item): the picture
// cut the box off at the node's foot, and a frame round a Panel node left the box out.
QRectF NodeCanvas::withParts(const QGraphicsItem* it)
{
    QRectF r = it->sceneBoundingRect();
    for (const QGraphicsItem* c : it->childItems())
        if (c->isVisible()) r = r.united(c->sceneBoundingRect());
    return r;
}

void NodeCanvas::rebuildGroups()
{
    for (QGraphicsItem* i : m_groupItems) delete i;
    m_groupItems.clear();
    for (const Group& gr : m_editor->graph().groups()) {
        QRectF r;
        for (NodeId id : gr.members)
            if (NodeItem* it = item(id)) r = r.united(withParts(it));
        if (r.isNull()) continue;
        // The header: the title on its own line, the note wrapped under it to the frame's width (card NODEIMG: the
        // frame grows to fit both; a title wider than the nodes widens the frame to the right, up to 640).
        const QRectF fr = frameRectAround(gr, r);
        const double head = fr.top() < r.top() ? r.top() - 8 - fr.top() : 0;
        auto* gi = new GroupItem(this, gr, fr, head);
        m_scene->addItem(gi);
        m_groupItems.push_back(gi);
    }
}

std::vector<NodeId> NodeCanvas::selectedNodes() const
{
    std::vector<NodeId> out;
    for (const auto& [id, it] : m_items)
        if (it->isSelected()) out.push_back(id);
    return out;
}

void NodeCanvas::selectNodes(const std::vector<NodeId>& ids)
{
    const QSignalBlocker block(m_scene);
    m_scene->clearSelection();
    for (NodeId id : ids)
        if (NodeItem* it = item(id)) it->setSelected(true);
}

QPointF NodeCanvas::viewCentre() const { return mapToScene(viewport()->rect().center()); }

namespace {
void fitRect(NodeCanvas* c, QRectF r)
{
    if (r.isNull()) return;
    r.adjust(-60, -60, 60, 60);
    c->resetTransform();
    const double f = std::min({1.0, c->viewport()->width() / r.width(), c->viewport()->height() / r.height()});
    c->scale(std::max(0.2, f), std::max(0.2, f));
    c->centerOn(r.center());
}
}  // namespace

void NodeCanvas::fitAll() { fitRect(this, contentRect()); }

void NodeCanvas::frameSelection()
{
    QRectF r;
    for (const auto& [id, it] : m_items)
        if (it->isSelected()) r = r.united(it->sceneBoundingRect());
    if (r.isNull()) fitAll();
    else fitRect(this, r);
}

void NodeCanvas::resetZoom()
{
    const QPointF c = viewCentre();
    resetTransform();
    centerOn(c);
}

QRectF NodeCanvas::contentRect() const
{
    QRectF r;
    for (const auto& [id, it] : m_items) r = r.united(it->sceneBoundingRect());
    for (QGraphicsItem* g : m_groupItems) r = r.united(g->sceneBoundingRect());
    return r;
}

// ---------------------------------------------------------------- card NODEIMG: the graph as a picture

std::vector<NodeId> NodeCanvas::imageNodes(const ImageScope& scope, QString* why) const
{
    std::vector<NodeId> out;
    auto say = [&](const QString& w) {
        if (why) *why = w;
        return std::vector<NodeId>{};
    };
    switch (scope.kind) {
    case ImageScope::All:
        for (const auto& [id, it] : m_items) out.push_back(id);
        if (out.empty()) return say(QStringLiteral("the graph has no nodes"));
        break;
    case ImageScope::Selected:
        out = selectedNodes();
        if (out.empty()) return say(QStringLiteral("no nodes are selected"));
        break;
    case ImageScope::Group: {
        const QString want = scope.group.trimmed();
        bool number = false;
        const int gid = want.toInt(&number);
        QStringList names;
        for (const Group& gr : m_editor->graph().groups()) {
            names << QString::fromStdString(gr.name);
            if ((number && gr.id == gid) || QString::fromStdString(gr.name).compare(want, Qt::CaseInsensitive) == 0) {
                for (NodeId id : gr.members)
                    if (item(id)) out.push_back(id);
                break;
            }
        }
        if (out.empty())
            return say(names.isEmpty() ? QStringLiteral("the graph has no comment frames")
                                       : QStringLiteral("no comment frame \"%1\" (frames: %2)").arg(want, names.join(QStringLiteral(", "))));
        break;
    }
    case ImageScope::Ids:
        for (NodeId id : scope.ids) {
            if (!item(id)) return say(QStringLiteral("no node %1 in the graph shown").arg(qulonglong(id)));
            out.push_back(id);
        }
        if (out.empty()) return say(QStringLiteral("no ids given"));
        break;
    }
    return out;
}

namespace {
// The frames drawn in a picture of these nodes: those whose members are all among them.
bool frameAmong(const Group& g, const std::unordered_set<NodeId>& keep)
{
    if (g.members.empty()) return false;
    for (NodeId id : g.members)
        if (!keep.count(id)) return false;
    return true;
}
}  // namespace

QRectF NodeCanvas::imageRect(const std::vector<NodeId>& nodes) const
{
    const std::unordered_set<NodeId> keep(nodes.begin(), nodes.end());
    QRectF r;
    for (NodeId id : nodes)
        if (NodeItem* it = item(id)) r = r.united(withParts(it));  // card 58F: a Panel node's text box under it too
    for (QGraphicsItem* i : m_groupItems)
        if (auto* gi = static_cast<GroupItem*>(i); frameAmong(gi->group(), keep)) r = r.united(gi->sceneBoundingRect());
    for (const auto& [key, w] : m_watches)  // card 40K: a watched value's bubble goes with its node
        if (keep.count(key.first) && w->isVisible()) r = r.united(w->sceneBoundingRect());
    return r;
}

void NodeCanvas::paintImage(QPainter* p, const QRectF& source, const std::vector<NodeId>& nodes)
{
    const std::unordered_set<NodeId> keep(nodes.begin(), nodes.end());
    closeInlineEditor();
    // Nothing selected or hovered in the picture; what is not drawn is hidden for the while (put back after).
    const QSignalBlocker block(m_scene);
    const QList<QGraphicsItem*> selected = m_scene->selectedItems();
    m_scene->clearSelection();
    std::vector<QGraphicsItem*> hidden;
    auto hide = [&](QGraphicsItem* i) {
        if (i && i->isVisible()) {
            i->setVisible(false);
            hidden.push_back(i);
        }
    };
    for (const auto& [id, it] : m_items)
        if (!keep.count(id)) hide(it);
    std::vector<LinkItem*> drawn;
    for (QGraphicsItem* i : m_linkItems) {
        auto* l = static_cast<LinkItem*>(i);
        if (keep.count(l->link.from) && keep.count(l->link.to)) drawn.push_back(l);
        else {
            hide(l);
            hide(l->end);
        }
    }
    for (QGraphicsItem* i : m_groupItems)
        if (!frameAmong(static_cast<GroupItem*>(i)->group(), keep)) hide(i);
    for (const auto& [key, w] : m_watches)
        if (!keep.count(key.first)) hide(w);
    if (m_wire.path) hide(m_wire.path);
    setNodeImageMode(true);
    ++m_epoch;  // looks worked out again (none depends on the zoom, but a hover's may)
    p->save();
    p->fillRect(source, QColor(255, 255, 255));
    m_scene->render(p, source, source, Qt::IgnoreAspectRatio);
    // Every wire traced faintly over the nodes it passes behind (only there: elsewhere it is drawn already), so a long
    // wire can be followed to its end; the input ends' arrows are drawn over the nodes by their own items.
    QPainterPath bodies;
    bodies.setFillRule(Qt::WindingFill);
    for (NodeId id : nodes)
        if (NodeItem* it = item(id); it && !it->isReroute()) bodies.addRect(it->mapRectToScene(QRectF(QPointF(0, 0), it->size())));
    p->setClipPath(bodies);
    p->setRenderHint(QPainter::Antialiasing);
    p->setBrush(Qt::NoBrush);
    for (LinkItem* l : drawn) {
        if (l->show == WireShow::Hidden) continue;
        QColor c = l->colour;
        c.setAlpha(95);
        p->setPen(QPen(c, 1.3, Qt::DashLine, Qt::RoundCap));
        p->drawPath(l->path());
    }
    p->restore();
    setNodeImageMode(false);
    ++m_epoch;
    for (QGraphicsItem* i : hidden) i->setVisible(true);
    for (QGraphicsItem* i : selected) i->setSelected(true);
    viewport()->update();
}

void NodeCanvas::itemsMoved()
{
    // Positions on the canvas go to the graph as one undo step (none when nothing moved: a click, a link drawn).
    bool any = false;
    for (const auto& [id, it] : m_items)
        if (const Node* n = m_editor->graph().node(id); n && (n->x != std::round(it->pos().x()) || n->y != std::round(it->pos().y()))) any = true;
    if (!any) return;
    m_editor->edit(qtr("Move"), [this] {
        for (const auto& [id, it] : m_items) m_editor->graph().move(id, std::round(it->pos().x()), std::round(it->pos().y()));
    });
}

// ---------------------------------------------------------------- types

bool NodeCanvas::typesFit(Type from, Type to)
{
    if (from == to || from == Type::Any || to == Type::Any) return true;
    // A sample of each type tried with the real conversion rules (text: a number and a point, as people type them).
    static const std::map<Type, std::vector<Value>> samples = [] {
        std::map<Type, std::vector<Value>> m;
        m[Type::Number] = {Value::number(1.5)};
        m[Type::Integer] = {Value::integer(1)};
        m[Type::Boolean] = {Value::boolean(true)};
        m[Type::Text] = {Value::text("1"), Value::text("1,2,3")};
        m[Type::Point] = {Value::point(ON_3dPoint(1, 2, 3))};
        m[Type::Vector] = {Value::vector(ON_3dVector(1, 2, 3))};
        m[Type::Plane] = {Value::plane(ON_Plane::World_xy)};
        m[Type::Colour] = {Value::colour(ON_Color(255, 128, 0))};  // batch 24 card M
        m[Type::Geometry] = {Value::geometry(std::make_shared<ON_LineCurve>(ON_Line(ON_3dPoint::Origin, ON_3dPoint(1, 0, 0)))),
                             Value::geometry(std::make_shared<ON_Point>(ON_3dPoint(1, 2, 3)))};
        return m;
    }();
    const auto it = samples.find(from);
    if (it == samples.end()) return false;
    for (const Value& v : it->second)
        if (convert(v, to)) return true;
    return false;
}

Type NodeCanvas::outputType(NodeId node, const std::string& output) const
{
    const Graph& g = m_editor->graph();
    const Index& ix = index();  // card 40H: looked up by node, not through every node and kind
    std::string out = output;
    for (int depth = 0; depth < 1000; ++depth) {
        const NodeKind* k = ix.kindOf(node);
        const int o = k ? k->outputIndex(out) : -1;
        if (o < 0) return Type::Any;
        const NodeState* s = g.state(node);
        if (s && !s->dirty && size_t(o) < s->outputs.size() && !s->outputs[size_t(o)].empty() && !s->outputs[size_t(o)][0].empty())
            return s->outputs[size_t(o)][0].type();
        if (k->key != "reroute") return k->outputs[size_t(o)].type;
        // A reroute point gives what comes into it.
        const Link* l = ix.linkInto(node, "In");
        if (!l) return Type::Any;
        node = l->from;
        out = l->out;
    }
    return Type::Any;
}

QColor NodeCanvas::typeColour(Type t)
{
    switch (t) {
    case Type::Number: return QColor(52, 120, 212);
    case Type::Integer: return QColor(32, 156, 176);
    case Type::Boolean: return QColor(206, 74, 74);
    case Type::Text: return QColor(196, 144, 26);
    case Type::Point: return QColor(140, 88, 204);
    case Type::Vector: return QColor(204, 84, 168);
    case Type::Plane: return QColor(98, 98, 200);
    case Type::Geometry: return QColor(38, 150, 92);
    case Type::Colour: return QColor(232, 96, 40);  // batch 24 card M
    case Type::Any: break;
    }
    return QColor(128, 134, 146);
}

QString NodeCanvas::legendHtml()
{
    QString h = QStringLiteral("<b>%1</b><table>").arg(qtr("Wire colours"));
    for (Type t : {Type::Number, Type::Integer, Type::Boolean, Type::Text, Type::Point, Type::Vector, Type::Plane, Type::Geometry, Type::Colour, Type::Any})
        h += QStringLiteral("<tr><td><span style='color:%1'>━━━</span></td><td>%2</td></tr>").arg(typeColour(t).name(), typeWord(t));
    h += QStringLiteral("</table><br><b>%1</b><table>").arg(qtr("Keys on the canvas"));
    const std::vector<std::pair<QString, QString>> keys = {
        {qtr("Tab, or tap Space"), qtr("Search for a node to add at the mouse")},
        {qtr("Drag from a port to empty canvas"), qtr("Add a node that fits, linked")},
        {QStringLiteral("⌘C ⌘X ⌘V ⌘D"), qtr("Copy, cut, paste at the mouse, duplicate")},
        {qtr("Double-click a wire, or ⌥-click"), qtr("Add a reroute point")},
        {QStringLiteral("⌘G"), qtr("Comment frame around the selection")},
        {QStringLiteral("⌘⌥ ← → ↑ ↓"), qtr("Align left, right, top, bottom")},
        {QStringLiteral("⌘⌥H  ⌘⌥V"), qtr("Spread out across, down")},
        {QStringLiteral("L"), qtr("Tidy: lay out left to right by data flow")},
        {QStringLiteral("B"), qtr("Bypass: switch the selected nodes off and on")},
        {QStringLiteral("Shift+B"), qtr("Freeze: the selected nodes keep their results (not computed again), or thaw them")},  // card 40L
        {QStringLiteral("P"), qtr("Preview the selected nodes' results in the viewports, or not")},
        {qtr("Double-click a title"), qtr("Collapse to the title bar, or open")},
        {QStringLiteral("F  ⇧F  Home"), qtr("Frame the selection, frame all, zoom 1:1")},
        {QStringLiteral("M"), qtr("Show or hide the minimap")},
        {QStringLiteral("R"), qtr("Reference Selected: the objects selected in the model as a node at the mouse")},
        {QStringLiteral("⌘1–⌘5  1–5"), qtr("Keep the view (and the subnet it is in), go back to it")},  // card 40M
    };
    for (const auto& [k, what] : keys) h += QStringLiteral("<tr><td><b>%1</b>&nbsp;&nbsp;</td><td>%2</td></tr>").arg(dn::platformKeys(k).toHtmlEscaped(), what.toHtmlEscaped());
    return h + QStringLiteral("</table>");
}

QString NodeCanvas::linkTip(const Link& l) const
{
    const Graph& g = m_editor->graph();
    const NodeKind* from = g.kindOf(l.from);
    const NodeKind* to = g.kindOf(l.to);
    const NodeState* s = g.state(l.from);
    const int o = from ? from->outputIndex(l.out) : -1;
    const Data d = s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : Data{};
    const Type t = outputType(l.from, l.out);
    QString tip = QStringLiteral("<span style='color:%1'>━━</span> <b>%2</b> · %3")
                      .arg(typeColour(t).name(), typeWord(t), qtr("%1 items", int(d.size())));
    if (s && s->dirty) tip += QStringLiteral(" (%1)").arg(qtr("not computed yet"));
    if (!d.empty()) tip += QStringLiteral("<br>") + firstItems(d);
    tip += QStringLiteral("<br><span style='color:#667'>%1 · %2 → %3 · %4</span>")
               .arg((from ? m_editor->kindTitle(*from) : QString()).toHtmlEscaped(), NodeEditorWindow::nodeWord(l.out),
                    (to ? m_editor->kindTitle(*to) : QString()).toHtmlEscaped(), NodeEditorWindow::nodeWord(l.in));
    return tip;
}

QString NodeCanvas::portTip(NodeId node, bool input, int index) const
{
    const Graph& g = m_editor->graph();
    const NodeKind* k = g.kindOf(node);
    if (!k || index < 0 || size_t(index) >= (input ? k->inputs.size() : k->outputs.size())) return {};
    NodeItem* it = item(node);
    if (it && (it->isCollapsed() || it->isReroute()) && (input ? k->inputs.size() : k->outputs.size()) > 1) {
        // Stacked ports: name them all.
        QStringList names;
        for (const Port& p : input ? k->inputs : k->outputs) names << QStringLiteral("%1 (%2)").arg(NodeEditorWindow::portWord(*k, p.name), typeWord(p.type));
        return QStringLiteral("<b>%1</b><br>%2").arg(input ? qtr("Inputs") : qtr("Outputs"), names.join(QStringLiteral("<br>")));
    }
    const Port& p = input ? k->inputs[size_t(index)] : k->outputs[size_t(index)];
    const Type t = input ? p.type : outputType(node, p.name);
    QString tip = QStringLiteral("<span style='color:%1'>●</span> <b>%2</b> — %3").arg(typeColour(t).name(), NodeEditorWindow::portWord(*k, p.name), typeWord(t));
    Data d;
    if (input) {
        if (p.wholeList) tip += QStringLiteral("<br>%1").arg(qtr("Takes the whole list at once."));
        if (p.optional) tip += QStringLiteral("<br>%1").arg(qtr("May be left empty."));
        const std::vector<Link> wires = g.linksInto(node, p.name);
        for (size_t w = 0; w < wires.size(); ++w) {
            const NodeKind* fk = g.kindOf(wires[w].from);
            const QString from = qtr("from %1 · %2", fk ? m_editor->kindTitle(*fk) : QString(), NodeEditorWindow::nodeWord(wires[w].out));
            tip += QStringLiteral("<br>%1").arg((wires.size() > 1 ? QStringLiteral("%1. ").arg(w + 1) : QString()) + from.toHtmlEscaped());
        }
        // Card 38A: several links join in wiring order.
        if (wires.size() > 1) tip += QStringLiteral("<br><i>%1</i>").arg(qtr("Links join in this order (right-click a link to move it)."));
        d = g.inputData(node, p.name);
    } else if (const NodeState* s = g.state(node); s && size_t(index) < s->outputs.size()) {
        if (p.aside) tip += QStringLiteral("<br><i>%1</i>").arg(qtr("Not drawn in the preview nor baked with the node's other results (bake this output by itself)."));
        d = s->outputs[size_t(index)];
        // Batch 28 card D: several branches: how many, then each one's path, count and first items.
        if (size_t(index) < s->trees.size() && s->trees[size_t(index)].branches.size() > 1)
            return tip + QStringLiteral("<br>") + branchesHtml(s->trees[size_t(index)], 6, 4);
    }
    tip += QStringLiteral("<br>%1").arg(qtr("%1 items", int(d.size())));

    if (!d.empty()) tip += QStringLiteral(": ") + firstItems(d);
    return tip;
}

namespace {
// How well a value of `from` fits an input of `to`: the same type best, then Any, then a conversion; -1 not at all.
int fitRank(Type from, Type to)
{
    if (from == to) return 0;
    if (from == Type::Any || to == Type::Any) return 1;
    return NodeCanvas::typesFit(from, to) ? 2 : -1;
}
// The port that fits best (the first of those).
int bestPort(const std::vector<Port>& ports, const std::function<int(Type)>& rank)
{
    int best = -1, bestRank = 99;
    for (size_t i = 0; i < ports.size(); ++i)
        if (const int r = rank(ports[i].type); r >= 0 && r < bestRank) best = int(i), bestRank = r;
    return best;
}
}  // namespace

// ---------------------------------------------------------------- wires

void NodeCanvas::beginWire(NodeId node, bool fromInput, int port, const QPointF& scenePos)
{
    Graph& g = m_editor->graph();
    const NodeKind* k = g.kindOf(node);
    if (!k) return;
    m_wire.pickedUp = false;
    // Dragging a linked input picks its link up by that end: the link goes, and the wire hangs from its output.
    if (fromInput) {
        // A collapsed node's stacked inputs: the one with a link, if any.
        if (NodeItem* it = item(node); it && (it->isCollapsed() || it->isReroute()))
            for (size_t i = 0; i < k->inputs.size(); ++i)
                if (g.linkInto(node, k->inputs[i].name)) {
                    port = int(i);
                    break;
                }
        const std::string in = k->inputs[size_t(port)].name;
        const std::vector<Link> wires = g.linksInto(node, in);  // card 38A: the last of several is picked up
        if (const std::optional<Link> l = wires.empty() ? std::nullopt : std::optional<Link>(wires.back())) {
            const NodeKind* fk = g.kindOf(l->from);
            if (!m_editor->edit(qtr("Disconnect"), [&] { g.disconnect(*l); })) return;
            node = l->from;
            fromInput = false;
            port = fk ? fk->outputIndex(l->out) : 0;
            m_wire.pickedUp = true;
        }
    }
    m_wire.active = true;
    m_wire.node = node;
    m_wire.fromInput = fromInput;
    m_wire.port = port;
    m_wire.path = new QGraphicsPathItem;
    const NodeKind* wk = g.kindOf(node);
    const Type t = !wk ? Type::Any : fromInput ? wk->inputs[size_t(port)].type : outputType(node, wk->outputs[size_t(port)].name);
    m_wire.path->setPen(QPen(typeColour(t), 2, Qt::DashLine));
    m_wire.path->setZValue(10);
    m_scene->addItem(m_wire.path);
    setDragMode(NoDrag);
    updateWire(scenePos);
}

void NodeCanvas::updateWire(const QPointF& scenePos)
{
    NodeItem* it = item(m_wire.node);
    if (!m_wire.active || !it) return;
    const QPointF fixed = it->portPos(m_wire.fromInput, m_wire.port);
    m_wire.path->setPath(m_wire.fromInput ? linkPath(scenePos, fixed) : linkPath(fixed, scenePos));
}

void NodeCanvas::endWire(const QPointF& scenePos)
{
    if (!m_wire.active) return;
    delete m_wire.path;
    m_wire.path = nullptr;
    m_wire.active = false;
    setDragMode(RubberBandDrag);
    Graph& g = m_editor->graph();
    const NodeKind* ka = g.kindOf(m_wire.node);
    if (!ka) return;
    const Type fixedType = m_wire.fromInput ? ka->inputs[size_t(m_wire.port)].type : outputType(m_wire.node, ka->outputs[size_t(m_wire.port)].name);
    for (const auto& [id, it] : m_items) {
        auto port = it->portAt(scenePos);
        if (!port || port->first != !m_wire.fromInput) continue;
        const NodeKind* kb = g.kindOf(id);
        if (!kb) return;
        if (it->isCollapsed()) {
            // Stacked ports: the first that fits (an input: one not linked yet, if there is one).
            int best = -1, bestRank = 99;
            const auto& ports = m_wire.fromInput ? kb->outputs : kb->inputs;
            for (size_t i = 0; i < ports.size(); ++i) {
                int r = m_wire.fromInput ? fitRank(outputType(id, ports[i].name), fixedType) : fitRank(fixedType, ports[i].type);
                if (r < 0) continue;
                if (!m_wire.fromInput && g.linkInto(id, ports[i].name)) r += 10;  // inputs not linked yet first
                if (r < bestRank) best = int(i), bestRank = r;
            }
            if (best < 0) {
                m_editor->say(qtr("Not linked: nothing on that node takes %1.", typeWord(fixedType)));
                return;
            }
            port->second = best;
        }
        const NodeId from = m_wire.fromInput ? id : m_wire.node, to = m_wire.fromInput ? m_wire.node : id;
        const std::string out = m_wire.fromInput ? kb->outputs[size_t(port->second)].name : ka->outputs[size_t(m_wire.port)].name;
        const std::string in = m_wire.fromInput ? ka->inputs[size_t(m_wire.port)].name : kb->inputs[size_t(port->second)].name;
        std::string why;
        if (g.wouldCycle(from, to) || from == to) {
            m_editor->say(qtr("Not linked: a node cannot take its own result (the link would make a loop)."));
            return;
        }
        // Card 38A: Shift keeps the links the input has and adds this one after them (they join in wiring order).
        const bool add = m_wire.add && !g.linksInto(to, in).empty();
        m_editor->edit(add ? qtr("Add Link") : qtr("Connect"), [&] { add ? g.addLink(from, out, to, in, &why) : g.connect(from, out, to, in, &why); });
        if (add) m_editor->say(qtr("Link added: %1 now takes %2 links, joined in wiring order.", NodeEditorWindow::nodeWord(in), int(g.linksInto(to, in).size())));
        return;
    }
    // Let go on empty canvas (not a link picked up to throw away): the search, for nodes that fit this wire.
    bool onItem = false;
    for (QGraphicsItem* i : m_scene->items(scenePos))
        if (dynamic_cast<NodeItem*>(i)) onItem = true;
    if (!onItem && !m_wire.pickedUp) showQuickAdd(scenePos, WireEnd{m_wire.node, m_wire.fromInput, m_wire.port});
}

// ---------------------------------------------------------------- quick add

std::optional<QPointF> NodeCanvas::mouseScenePos() const
{
    const QPoint vp = viewport()->mapFromGlobal(QCursor::pos());
    if (viewport()->rect().contains(vp)) return mapToScene(vp);
    return std::nullopt;
}

void NodeCanvas::showQuickAdd(const QPointF& scenePos, std::optional<WireEnd> wire)
{
    m_quickAt = scenePos;
    m_quickWire = wire;
    std::function<bool(const NodeKind&)> keep;
    QString hint;
    const Graph& g = m_editor->graph();
    const NodeKind* wk = wire ? g.kindOf(wire->node) : nullptr;
    if (wk && !wire->fromInput) {
        const Type t = outputType(wire->node, wk->outputs[size_t(wire->port)].name);
        keep = [t](const NodeKind& k) {
            for (const Port& p : k.inputs)
                if (typesFit(t, p.type)) return true;
            return false;
        };
        hint = qtr("Nodes that take %1", typeWord(t));
    } else if (wk) {
        const Type t = wk->inputs[size_t(wire->port)].type;
        keep = [t](const NodeKind& k) {
            for (const Port& p : k.outputs)
                if (typesFit(p.type, t)) return true;
            return false;
        };
        hint = qtr("Nodes that give %1", typeWord(t));
    }
    m_quick->open(mapFromScene(scenePos), keep, hint);
}

NodeId NodeCanvas::quickAddChosen(const std::string& kind)
{
    const NodeKind* k = findKind(kind);
    if (!k) return 0;
    Graph& g = m_editor->graph();
    const std::optional<WireEnd> wire = m_quickWire;
    m_quickWire.reset();
    const NodeKind* wk = wire ? g.kindOf(wire->node) : nullptr;
    // The port of the new node the wire goes to: its first that fits.
    int inPort = -1, outPort = -1;
    if (wk && !wire->fromInput) {
        const Type t = outputType(wire->node, wk->outputs[size_t(wire->port)].name);
        inPort = bestPort(k->inputs, [t](Type p) { return fitRank(t, p); });
    } else if (wk) {
        const Type t = wk->inputs[size_t(wire->port)].type;
        outPort = bestPort(k->outputs, [t](Type p) { return fitRank(p, t); });
    }
    // That port lands where the wire was let go; else the title is under the pointer.
    QPointF at = m_quickAt;
    if (inPort >= 0) at -= QPointF(0, NodeItem::kHead + NodeItem::kRow * inPort + NodeItem::kRow / 2);
    else if (outPort >= 0) at -= QPointF(NodeItem::kWidth, NodeItem::kHead + NodeItem::kRow * outPort + NodeItem::kRow / 2);
    else at -= QPointF(NodeItem::kWidth / 2, 12);
    if (m_snap) at = snapped(at);
    NodeId id = 0;
    m_editor->edit(qtr("Add %1", m_editor->kindTitle(*k)), [&] {
        id = g.add(kind, std::round(at.x()), std::round(at.y()));
        if (!id) return;
        if (inPort >= 0) g.connect(wire->node, wk->outputs[size_t(wire->port)].name, id, k->inputs[size_t(inPort)].name);
        else if (outPort >= 0) g.connect(id, k->outputs[size_t(outPort)].name, wire->node, wk->inputs[size_t(wire->port)].name);
    });
    if (!id) return 0;
    if (m_editor->library()) m_editor->library()->noteUsed(kind);
    selectNodes({id});
    m_editor->selectionChanged();
    setFocus();
    return id;
}

// ---------------------------------------------------------------- clipboard

QString NodeCanvas::selectionText() const
{
    const Graph& g = m_editor->graph();
    const std::vector<NodeId> sel = selectedNodes();
    if (sel.empty()) return {};
    const std::set<NodeId> in(sel.begin(), sel.end());
    Graph sub;
    for (NodeId id : sel)
        if (const Node* n = g.node(id)) sub.insert(*n);  // the ids are free in an empty graph: kept
    for (const Link& l : g.links())
        if (in.count(l.from) && in.count(l.to)) sub.connect(l.from, l.out, l.to, l.in);
    for (const Group& gr : g.groups())
        if (std::all_of(gr.members.begin(), gr.members.end(), [&](NodeId m) { return in.count(m) != 0; })) {
            const int id = sub.addGroup(gr.name, gr.members);
            sub.setGroupLook(id, gr.name, gr.note, gr.colour, gr.titleSize);
        }
    return QString::fromStdString(writeGraph(sub, 0));
}

void NodeCanvas::copySelected(bool cut)
{
    const QString text = selectionText();
    if (text.isEmpty()) return;
    QApplication::clipboard()->setText(text);
    const int n = int(selectedNodes().size());
    if (cut) {
        const std::vector<NodeId> nodes = selectedNodes();
        m_editor->edit(qtr("Cut"), [&] {
            for (NodeId id : nodes) m_editor->graph().remove(id);
        });
        m_editor->say(qtr("Cut %1 nodes.", n));
    } else m_editor->say(qtr("Copied %1 nodes.", n));
}

std::vector<NodeId> NodeCanvas::paste(const QString& text, const QPointF* at, const QString& undoName)
{
    Graph sub;
    std::string why;
    if (text.isEmpty() || !readGraph(text.toStdString(), sub, &why)) {
        m_editor->say(qtr("Nothing to paste: the clipboard holds no nodes."));
        return {};
    }
    if (sub.nodes().empty()) return {};
    double x0 = 1e300, y0 = 1e300;
    for (const Node& n : sub.nodes()) x0 = std::min(x0, n.x), y0 = std::min(y0, n.y);
    QPointF where;
    if (at) where = *at;
    else if (const auto m = mouseScenePos()) where = *m;
    else where = QPointF(x0 + 40, y0 + 40);  // beside where they were copied from
    if (m_snap) where = snapped(where);
    const double dx = where.x() - x0, dy = where.y() - y0;
    std::vector<NodeId> added;
    Graph& g = m_editor->graph();
    m_editor->edit(undoName.isEmpty() ? qtr("Paste") : undoName, [&] {
        std::map<NodeId, NodeId> ids;
        for (Node n : sub.nodes()) {
            const NodeId was = n.id;
            n.id = 0;  // a new id
            n.x = std::round(n.x + dx);
            n.y = std::round(n.y + dy);
            ids[was] = g.insert(std::move(n));
            added.push_back(ids[was]);
        }
        for (const Link& l : sub.links()) g.connect(ids[l.from], l.out, ids[l.to], l.in);
        for (const Group& gr : sub.groups()) {
            std::vector<NodeId> m;
            for (NodeId x : gr.members) m.push_back(ids[x]);
            const int id = g.addGroup(gr.name, m);
            g.setGroupLook(id, gr.name, gr.note, gr.colour, gr.titleSize);
        }
    });
    selectNodes(added);
    m_editor->selectionChanged();
    return added;
}

std::vector<NodeId> NodeCanvas::duplicateSelected()
{
    const QString text = selectionText();
    if (text.isEmpty()) return {};
    double x0 = 1e300, y0 = 1e300;
    for (NodeId id : selectedNodes())
        if (const Node* n = m_editor->graph().node(id)) x0 = std::min(x0, n->x), y0 = std::min(y0, n->y);
    const QPointF at(x0 + 2 * kGrid, y0 + 2 * kGrid);
    return paste(text, &at, qtr("Duplicate"));
}

// ---------------------------------------------------------------- reroute, bypass, collapse

NodeId NodeCanvas::addReroute(const Link& link, const QPointF& scenePos)
{
    Graph& g = m_editor->graph();
    if (!g.node(link.from) || !g.node(link.to)) return 0;
    const QPointF at = scenePos - QPointF(NodeItem::kRerouteWidth / 2, NodeItem::kRerouteHeight / 2);
    NodeId r = 0;
    m_editor->edit(qtr("Add Reroute"), [&] {
        r = g.add("reroute", std::round(at.x()), std::round(at.y()));
        if (!r) return;
        g.disconnect(link);
        g.connect(link.from, link.out, r, "In");
        g.connect(r, "Out", link.to, link.in);
    });
    return r;
}

void NodeCanvas::setBypass(const std::vector<NodeId>& given, std::optional<bool> on)
{
    const std::vector<NodeId> ids = given.empty() ? selectedNodes() : given;
    Graph& g = m_editor->graph();
    if (ids.empty()) return;
    if (!on) {
        bool all = true;
        for (NodeId id : ids)
            if (const Node* n = g.node(id)) all = all && n->bypass;
        on = !all;
    }
    m_editor->edit(*on ? qtr("Bypass") : qtr("Bypass Off"), [&] {
        for (NodeId id : ids) g.setBypass(id, *on);
    });
}

void NodeCanvas::setPreview(const std::vector<NodeId>& given, std::optional<bool> on)
{
    const std::vector<NodeId> ids = given.empty() ? selectedNodes() : given;
    Graph& g = m_editor->graph();
    if (ids.empty()) return;
    if (!on) {
        bool all = true;
        for (NodeId id : ids)
            if (const Node* n = g.node(id)) all = all && n->preview;
        on = !all;
    }
    m_editor->edit(*on ? qtr("Preview On") : qtr("Preview Off"), [&] {
        for (NodeId id : ids) g.setPreview(id, *on);
    });
}

void NodeCanvas::setFrozen(const std::vector<NodeId>& given, std::optional<bool> on)
{
    const std::vector<NodeId> ids = given.empty() ? selectedNodes() : given;
    Graph& g = m_editor->graph();
    if (ids.empty()) return;
    if (!on) {
        bool all = true;
        for (NodeId id : ids)
            if (const Node* n = g.node(id)) all = all && n->frozen;
        on = !all;
    }
    m_editor->edit(*on ? qtr("Freeze") : qtr("Unfreeze"), [&] {
        for (NodeId id : ids) g.setFrozen(id, *on);
    });
}

void NodeCanvas::setCollapsed(const std::vector<NodeId>& given, std::optional<bool> on)
{
    const std::vector<NodeId> ids = given.empty() ? selectedNodes() : given;
    Graph& g = m_editor->graph();
    if (ids.empty()) return;
    if (!on) {
        bool all = true;
        for (NodeId id : ids)
            if (const Node* n = g.node(id)) all = all && n->collapsed;
        on = !all;
    }
    m_editor->edit(*on ? qtr("Collapse") : qtr("Expand"), [&] {
        for (NodeId id : ids) g.setCollapsed(id, *on);
    });
}

// ---------------------------------------------------------------- frames

void NodeCanvas::groupSelected()
{
    const std::vector<NodeId> nodes = selectedNodes();
    if (nodes.empty()) return;
    QString title = qtr("Comment"), note;
    unsigned colour = 0;
    double size = 0;
    if (!frameDialog(this, title, note, colour, size)) return;
    frameNodes(nodes, title, note, colour, size);
}

int NodeCanvas::frameNodes(const std::vector<NodeId>& ids, const QString& title, const QString& note, unsigned colour, double titleSize)
{
    int id = 0;
    m_editor->edit(qtr("Comment Frame"), [&] {
        Graph& g = m_editor->graph();
        id = g.addGroup(title.toStdString(), ids);
        if (id) g.setGroupLook(id, title.toStdString(), note.toStdString(), colour, titleSize);
    });
    return id;
}

void NodeCanvas::editFrame(int groupId)
{
    for (const Group& gr : m_editor->graph().groups())
        if (gr.id == groupId) {
            QString title = QString::fromStdString(gr.name), note = QString::fromStdString(gr.note);
            unsigned colour = gr.colour;
            double size = gr.titleSize;
            if (!frameDialog(this, title, note, colour, size)) return;
            m_editor->edit(qtr("Edit Frame"), [&] { m_editor->graph().setGroupLook(groupId, title.toStdString(), note.toStdString(), colour, size); });
            return;
        }
}

// ---------------------------------------------------------------- arranging

void NodeCanvas::setSnap(bool on)
{
    if (m_snap == on) return;
    m_snap = on;
    QSettings().setValue(QStringLiteral("nodeEditor/snap"), on);
    emit optionsChanged();
}

QPointF NodeCanvas::snapped(const QPointF& p) const { return {std::round(p.x() / kGrid) * kGrid, std::round(p.y() / kGrid) * kGrid}; }

void NodeCanvas::setMinimapShown(bool on)
{
    if (m_minimap == on) return;
    m_minimap = on;
    QSettings().setValue(QStringLiteral("nodeEditor/minimap"), on);
    viewport()->update();
    emit optionsChanged();
}

QRectF NodeCanvas::frameRectAround(const Group& gr, const QRectF& r)
{
    const double titleW = QFontMetricsF(GroupItem::titleFont(gr)).horizontalAdvance(QString::fromStdString(gr.name)) + 24;
    const double extra = std::clamp(titleW - (r.width() + 28), 0.0, std::max(0.0, 640 - (r.width() + 28)));
    const double width = r.width() + 28 + extra;
    const double head = frameHeaderLayout(gr, width).height;
    return r.adjusted(-14, -head - 8, 14 + extra, 14);
}

bool NodeCanvas::arrange(Arrange how, std::vector<NodeId> ids, bool ownStep)
{
    Graph& g = m_editor->graph();
    if (ids.empty()) ids = selectedNodes();
    if (ids.empty() && how == Arrange::Tidy)
        for (const Node& n : g.nodes()) ids.push_back(n.id);
    struct Box {
        NodeId id;
        QPointF pos;
        QSizeF size;
    };
    std::vector<Box> boxes;
    for (NodeId id : ids)
        if (const Node* n = g.node(id)) {
            const NodeItem* it = item(id);
            // Card 58F: as tall as what hangs under it (a Panel's text box), so nothing is stacked over that.
            boxes.push_back({id, QPointF(n->x, n->y),
                             it ? QSizeF(it->size().width(), std::max(it->size().height(), withParts(it).bottom() - it->sceneBoundingRect().top()))
                                : QSizeF(NodeItem::kWidth, 80)});
        }
    if (boxes.size() < (how == Arrange::Tidy ? 1u : 2u)) return false;
    double left = 1e300, right = -1e300, top = 1e300, bottom = -1e300;
    for (const Box& b : boxes) {
        left = std::min(left, b.pos.x());
        right = std::max(right, b.pos.x() + b.size.width());
        top = std::min(top, b.pos.y());
        bottom = std::max(bottom, b.pos.y() + b.size.height());
    }
    std::map<NodeId, QPointF> to;
    QString name;
    switch (how) {
    case Arrange::Left:
        name = qtr("Align Left");
        for (const Box& b : boxes) to[b.id] = {left, b.pos.y()};
        break;
    case Arrange::Right:
        name = qtr("Align Right");
        for (const Box& b : boxes) to[b.id] = {right - b.size.width(), b.pos.y()};
        break;
    case Arrange::Top:
        name = qtr("Align Top");
        for (const Box& b : boxes) to[b.id] = {b.pos.x(), top};
        break;
    case Arrange::Bottom:
        name = qtr("Align Bottom");
        for (const Box& b : boxes) to[b.id] = {b.pos.x(), bottom - b.size.height()};
        break;
    case Arrange::SpreadH:
    case Arrange::SpreadV: {
        // Even gaps between the boxes, the first and last staying where they are.
        const bool h = how == Arrange::SpreadH;
        name = h ? qtr("Spread Across") : qtr("Spread Down");
        std::sort(boxes.begin(), boxes.end(), [h](const Box& a, const Box& b) { return h ? a.pos.x() < b.pos.x() : a.pos.y() < b.pos.y(); });
        double sum = 0;
        for (const Box& b : boxes) sum += h ? b.size.width() : b.size.height();
        const double span = h ? right - left : bottom - top;
        const double gap = boxes.size() > 1 ? (span - sum) / double(boxes.size() - 1) : 0;
        double at = h ? left : top;
        for (const Box& b : boxes) {
            to[b.id] = h ? QPointF(at, b.pos.y()) : QPointF(b.pos.x(), at);
            at += (h ? b.size.width() : b.size.height()) + gap;
        }
        break;
    }
    case Arrange::Tidy: {
        // Columns by depth along the links (sources on the left; counted through nodes not arranged, a reroute
        // point between two), the depths in use closed up; in a column, by where the nodes feeding them went (else
        // where they were), stacked down from the top.
        name = qtr("Tidy");
        std::map<NodeId, int> depth;
        for (NodeId id : g.order()) {
            int d = 0;
            for (const Link& l : g.links())
                if (l.to == id) d = std::max(d, depth[l.from] + 1);
            depth[id] = d;
        }
        std::map<int, int> rank;
        for (const Box& b : boxes) rank[depth[b.id]] = 0;
        int r = 0;
        for (auto& [d, k] : rank) k = r++;
        // Card 58F: nodes in comment frames: each frame laid out on its own (its members tidied inside it), then the
        // frames and the other nodes placed as blocks, column by column, so no frame lies over another (they did: the
        // nodes were placed one by one and the frames drawn round them after).
        std::map<NodeId, int> frameOf;
        {
            std::set<NodeId> arranged;
            for (const Box& b : boxes) arranged.insert(b.id);
            for (size_t gi = 0; gi < g.groups().size(); ++gi)
                for (NodeId m : g.groups()[gi].members)
                    if (arranged.count(m) && !frameOf.count(m)) frameOf[m] = int(gi);
        }
        if (!frameOf.empty()) {
            // Columns by rank, stacked from (0, 0): positions relative to the block's top-left, and its size.
            auto stack = [&](std::vector<const Box*> members, std::map<NodeId, QPointF>& rel) {
                std::map<int, std::vector<const Box*>> cols;
                for (const Box* b : members) cols[rank[depth[b->id]]].push_back(b);
                double cx = 0, h = 0;
                for (auto& [d, col] : cols) {
                    std::stable_sort(col.begin(), col.end(), [](const Box* a, const Box* b) { return a->pos.y() < b->pos.y(); });
                    double cy = 0, w = 0;
                    for (const Box* b : col) {
                        rel[b->id] = {cx, cy};
                        cy += b->size.height() + kGrid;
                        w = std::max(w, b->size.width());
                    }
                    h = std::max(h, cy - kGrid);
                    cx += w + 3 * kGrid;
                }
                return QSizeF(std::max(0.0, cx - 3 * kGrid), h);
            };
            struct Block {
                std::vector<const Box*> members;
                int column = 0;
                double y = 0;  // where it was (the order in its column)
                QPointF inner;  // the members' corner inside the block (a frame's header and margin)
                QSizeF size;
                std::map<NodeId, QPointF> rel;
            };
            std::vector<Block> blocks;
            std::map<int, size_t> blockOfFrame;
            for (const Box& b : boxes) {
                const auto f = frameOf.find(b.id);
                if (f == frameOf.end()) {
                    blocks.push_back({{&b}, 0, 0, {}, {}, {}});
                } else if (const auto it = blockOfFrame.find(f->second); it != blockOfFrame.end()) {
                    blocks[it->second].members.push_back(&b);
                } else {
                    blockOfFrame[f->second] = blocks.size();
                    blocks.push_back({{&b}, 0, 0, {}, {}, {}});
                }
            }
            for (auto& [gi, bi] : blockOfFrame) blocks[bi].column = -1 - gi;  // marked as a frame's (gi) for the loop below
            for (Block& bl : blocks) {
                const int gi = bl.column < 0 ? -1 - bl.column : -1;
                int col = INT_MAX;
                double y = 1e300;
                for (const Box* b : bl.members) col = std::min(col, rank[depth[b->id]]), y = std::min(y, b->pos.y());
                bl.column = col;
                bl.y = y;
                const QSizeF inner = stack(bl.members, bl.rel);
                if (gi >= 0) {
                    const QRectF fr = frameRectAround(g.groups()[size_t(gi)], QRectF(QPointF(0, 0), inner));
                    bl.inner = -fr.topLeft();
                    bl.size = fr.size();
                } else {
                    bl.size = inner;
                }
            }
            std::map<int, std::vector<Block*>> cols;
            for (Block& bl : blocks) cols[bl.column].push_back(&bl);
            double x = left;
            for (auto& [c, col] : cols) {
                std::stable_sort(col.begin(), col.end(), [](const Block* a, const Block* b) { return a->y < b->y; });
                double y = top, width = 0;
                for (const Block* bl : col) {
                    for (const auto& [id, p] : bl->rel) to[id] = QPointF(x, y) + bl->inner + p;
                    y += bl->size.height() + 2 * kGrid;
                    width = std::max(width, bl->size.width());
                }
                x += width + 3 * kGrid;
            }
            break;
        }
        std::map<int, std::vector<const Box*>> columns;
        for (const Box& b : boxes) columns[rank[depth[b.id]]].push_back(&b);
        double x = left;
        for (auto& [d, col] : columns) {
            std::map<NodeId, double> key;
            for (const Box* b : col) {
                double sum = 0;
                int n = 0;
                for (const Link& l : g.links())
                    if (l.to == b->id && to.count(l.from)) sum += to[l.from].y(), ++n;
                key[b->id] = n ? sum / n : b->pos.y();
            }
            std::stable_sort(col.begin(), col.end(), [&](const Box* a, const Box* b) { return key[a->id] < key[b->id]; });
            double y = top, width = 0;
            for (const Box* b : col) {
                to[b->id] = {x, y};
                y += b->size.height() + kGrid;
                width = std::max(width, b->size.width());
            }
            x += width + 3 * kGrid;
        }
        break;
    }
    }
    if (m_snap)
        for (auto& [id, p] : to) p = snapped(p);
    return m_editor->edit(ownStep ? name : QString(), [&] {
        for (const auto& [id, p] : to) g.move(id, std::round(p.x()), std::round(p.y()));
    });
}

void NodeCanvas::addArrangeMenu(QMenu* menu)
{
    QMenu* m = menu->addMenu(qtr("Arrange"));
    const std::vector<std::tuple<QString, Arrange, QKeySequence>> items = {
        {qtr("Align Left"), Arrange::Left, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Left)},
        {qtr("Align Right"), Arrange::Right, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Right)},
        {qtr("Align Top"), Arrange::Top, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Up)},
        {qtr("Align Bottom"), Arrange::Bottom, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Down)},
        {qtr("Spread Across"), Arrange::SpreadH, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_H)},
        {qtr("Spread Down"), Arrange::SpreadV, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V)},
        {qtr("Tidy (by data flow)"), Arrange::Tidy, QKeySequence(Qt::Key_L)},
    };
    for (const auto& [text, how, keys] : items) {
        QAction* a = m->addAction(text, this, [this, how = how] { arrange(how); });
        a->setShortcut(keys);  // shown in the menu; the canvas takes the keys itself
        if (how == Arrange::Tidy) m->insertSeparator(a);
    }
}

// ---------------------------------------------------------------- minimap

QRectF NodeCanvas::minimapRect() const
{
    const QSize vs = viewport()->size();
    const double w = std::min(200.0, vs.width() * 0.3), h = std::min(140.0, vs.height() * 0.3);
    return QRectF(vs.width() - w - 12, vs.height() - h - 12, w, h);
}

namespace {
// The minimap's scale: the content into the box, centred.
struct MiniMap {
    QRectF box, content;
    double s = 1;
    MiniMap(const QRectF& b, QRectF c) : box(b)
    {
        content = c.adjusted(-80, -80, 80, 80);
        s = std::min((box.width() - 8) / content.width(), (box.height() - 8) / content.height());
    }
    QPointF to(const QPointF& p) const { return box.center() + (p - content.center()) * s; }
    QRectF to(const QRectF& r) const { return QRectF(to(r.topLeft()), to(r.bottomRight())); }
    QPointF from(const QPointF& v) const { return content.center() + (v - box.center()) / s; }
};
}  // namespace

void NodeCanvas::drawForeground(QPainter* p, const QRectF&)
{
    drawFindRings(p);  // card 40J
    if (!m_minimap || m_items.empty()) return;
    const QRectF box = minimapRect();
    if (box.width() < 60 || box.height() < 40) return;
    p->save();
    p->resetTransform();
    const MiniMap mm(box, contentRect());
    const Index& ix = index();  // card 40H: a colour per kind, kept
    auto nodeColour = [&](NodeId id, const NodeItem* it) {
        QColor c = ix.bandOf(id);
        if (it->isSelected()) c = kPicked;
        else if (m_findOn && m_findHits.count(id)) c = findColour();  // card 40J: the matches stand out
        else if (m_findOn) c.setAlpha(70);
        return c;
    };
    // The box, the frames and the nodes: drawn by `to`, on the view or into the kept picture.
    auto drawMap = [&](QPainter* q) {
        q->setRenderHint(QPainter::Antialiasing);
        q->setPen(QPen(QColor(150, 156, 166), 1));
        q->setBrush(QColor(250, 251, 253, 225));
        q->drawRoundedRect(box, 6, 6);
        q->setClipRect(box.adjusted(2, 2, -2, -2));
        for (QGraphicsItem* gi : m_groupItems) {
            const auto* fr = static_cast<GroupItem*>(gi);
            QColor c = frameColour(fr->group().colour);
            c.setAlpha(90);
            q->setPen(Qt::NoPen);
            q->setBrush(c);
            q->drawRect(mm.to(gi->sceneBoundingRect()).intersected(box));
        }
        for (const auto& [id, it] : m_items) {
            q->setBrush(nodeColour(id, it));
            q->drawRect(mm.to(QRectF(it->pos(), it->size())));
        }
    };
    // 2026-12-25: with many nodes the picture is kept (5000 small rectangles were drawn again every frame, 4 ms of
    // each, whatever was in view): a number out of everything it shows says whether it still holds.
    if (g_lean && m_items.size() >= 200) {
        const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
        std::uint64_t key = 1469598103934665603ull;
        auto mix = [&](std::uint64_t v) { key = (key ^ v) * 1099511628211ull; };
        auto mixNumber = [&](double d) {
            std::uint64_t u = 0;
            std::memcpy(&u, &d, sizeof u);
            mix(u);
        };
        auto mixRect = [&](const QRectF& r) { mixNumber(r.x()), mixNumber(r.y()), mixNumber(r.width()), mixNumber(r.height()); };
        mixRect(box), mixRect(mm.content), mixNumber(dpr);
        for (QGraphicsItem* gi : m_groupItems) {
            mixRect(gi->sceneBoundingRect());
            mix(frameColour(static_cast<GroupItem*>(gi)->group().colour).rgba());
        }
        for (const auto& [id, it] : m_items) {
            mix(id), mixNumber(it->pos().x()), mixNumber(it->pos().y()), mixNumber(it->size().width()), mixNumber(it->size().height());
            mix(nodeColour(id, it).rgba());
        }
        const QPointF corner(std::floor(box.left()) - 1, std::floor(box.top()) - 1);
        if (key != m_minimapKey || m_minimapPicture.isNull()) {
            const QSize size(int(std::ceil(box.right() - corner.x())) + 2, int(std::ceil(box.bottom() - corner.y())) + 2);
            QPixmap picture(size * dpr);
            picture.setDevicePixelRatio(dpr);
            picture.fill(Qt::transparent);
            QPainter q(&picture);
            q.translate(-corner);
            drawMap(&q);
            q.end();
            m_minimapPicture = picture;
            m_minimapKey = key;
        }
        p->drawPixmap(corner, m_minimapPicture);
        p->setRenderHint(QPainter::Antialiasing);
        p->setClipRect(box.adjusted(2, 2, -2, -2));
    } else drawMap(p);
    // The part in view.
    p->setPen(QPen(kPicked, 1.6));
    p->setBrush(QColor(240, 140, 30, 30));
    // Batch 23: kept to the box before drawing (zoomed far out it is much bigger than the box, and filling huge
    // rectangles sends the painter into its slow, threaded fills).
    p->drawRect(mm.to(mapToScene(viewport()->rect()).boundingRect()).intersected(box.adjusted(-2, -2, 2, 2)));
    p->restore();
}

void NodeCanvas::minimapGo(const QPoint& viewportPos)
{
    const MiniMap mm(minimapRect(), contentRect());
    centerOn(mm.from(QPointF(viewportPos)));
    viewport()->update();
}

// ---------------------------------------------------------------- mouse and keys

bool NodeCanvas::event(QEvent* e)
{
    // Tab opens the search at the mouse (it would move the focus otherwise).
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Tab && !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            showQuickAdd(mouseScenePos().value_or(viewCentre()));
            return true;
        }
    }
    // Cmd+Z, Shift+Cmd+Z (Cmd+Y), Cmd+X/C/V are the graph's here, not DNURBS's menu bar, which has the same keys and on the
    // Mac would take them first (the user, 2026-11-19: Cmd+Z did nothing in the node editor). Taken as key presses below.
    if (e->type() == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(e);
        const bool redoY = k->key() == Qt::Key_Y && k->modifiers() == Qt::ControlModifier;
        // Card 40M: Cmd+1-5 keep the view here.
        const bool bookmark = k->key() >= Qt::Key_1 && k->key() <= Qt::Key_5 && (k->modifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier;
        if (k->matches(QKeySequence::Undo) || k->matches(QKeySequence::Redo) || redoY || k->matches(QKeySequence::Copy) ||
            k->matches(QKeySequence::Cut) || k->matches(QKeySequence::Paste) || bookmark) {
            e->accept();
            return true;
        }
    }
    return QGraphicsView::event(e);
}

void NodeCanvas::wheelEvent(QWheelEvent* e)
{
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0) {
        // A trackpad's sideways scroll pans.
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->pixelDelta().x());
        return;
    }
    const double f = std::pow(1.15, steps);
    const double now = transform().m11();
    if (now * f < 0.15 || now * f > 4) return;
    scale(f, f);
}

void NodeCanvas::mousePressEvent(QMouseEvent* e)
{
    if (m_quick->isVisible()) m_quick->dismiss();
    if (e->button() == Qt::LeftButton && m_minimap && !m_items.empty() && minimapRect().contains(e->position())) {
        m_minimapDrag = true;
        minimapGo(e->pos());
        e->accept();
        return;
    }
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && m_space) ||
        (e->button() == Qt::RightButton && !itemAt(e->pos()))) {
        if (m_space) m_spaceUsed = true;
        m_panning = true;
        m_panFrom = e->pos();
        setCursor(Qt::ClosedHandCursor);
        e->accept();
        return;
    }
    m_editor->setProperty("dnDragging", e->button() == Qt::LeftButton);
    QGraphicsView::mousePressEvent(e);
}

void NodeCanvas::mouseMoveEvent(QMouseEvent* e)
{
    if (m_minimapDrag) {
        minimapGo(e->pos());
        e->accept();
        return;
    }
    if (m_panning) {
        const QPoint d = e->pos() - m_panFrom;
        m_panFrom = e->pos();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - d.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - d.y());
        // The scene is bigger than any view: the scroll bars (hidden) do the panning.
        e->accept();
        return;
    }
    if (m_wire.active) {
        updateWire(mapToScene(e->pos()));
        e->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(e);
}

void NodeCanvas::mouseReleaseEvent(QMouseEvent* e)
{
    m_editor->setProperty("dnDragging", false);
    if (m_minimapDrag) {
        m_minimapDrag = false;
        e->accept();
        return;
    }
    if (m_panning) {
        m_panning = false;
        unsetCursor();
        e->accept();
        return;
    }
    if (m_wire.active) {
        m_wire.add = e->modifiers().testFlag(Qt::ShiftModifier);
        endWire(mapToScene(e->pos()));
        QGraphicsView::mouseReleaseEvent(e);  // the node that took the press lets go of the mouse
        return;
    }
    QGraphicsView::mouseReleaseEvent(e);
}

void NodeCanvas::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (!itemAt(e->pos()) && e->button() == Qt::LeftButton && !(m_minimap && minimapRect().contains(e->position()))) {
        showQuickAdd(mapToScene(e->pos()));
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(e);
}

void NodeCanvas::keyPressEvent(QKeyEvent* e)
{
    const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
    const bool cmd = mods & Qt::ControlModifier, alt = mods & Qt::AltModifier, shift = mods & Qt::ShiftModifier;
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_space = true;
        m_spaceUsed = false;
        setProperty("dnSpaceAt", QDateTime::currentMSecsSinceEpoch());
        setDragMode(ScrollHandDrag);
        return;
    }
    if (e->key() == Qt::Key_Space) return;  // held
    if (e->key() == Qt::Key_F1) {  // batch 22: the selected node's help, else the node editor's
        const std::vector<NodeId> sel = selectedNodes();
        const Node* n = sel.size() == 1 ? m_editor->graph().node(sel[0]) : nullptr;
        if (n) showNodeKindHelp(m_editor, n->kind);
        else runNodeWindowCommand(QStringLiteral("NodeEditorHelp"));
        return;
    }
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
        deleteSelected();
        return;
    }
    if (e->matches(QKeySequence::Undo)) return void(m_editor->undo());
    if (e->matches(QKeySequence::Redo) || (e->key() == Qt::Key_Y && mods == Qt::ControlModifier)) return void(m_editor->redo());
    if (e->matches(QKeySequence::Copy)) return copySelected(false);
    if (e->matches(QKeySequence::Cut)) return copySelected(true);
    if (e->matches(QKeySequence::Paste)) {
        paste(QApplication::clipboard()->text());
        return;
    }
    if (cmd && !alt && e->key() == Qt::Key_D) {
        duplicateSelected();
        return;
    }
    if (cmd && shift && !alt && e->key() == Qt::Key_G) {  // batch 23: Cmd+Shift+G packs the selection into a subnet
        m_editor->makeSubnet();
        return;
    }
    if (cmd && shift && !alt && e->key() == Qt::Key_E) {  // batch 23: Cmd+Shift+E unpacks it
        m_editor->explodeSubnet();
        return;
    }
    if (cmd && !alt && e->key() == Qt::Key_G) {  // Cmd+G on the Mac
        groupSelected();
        return;
    }
    if (cmd && !alt && e->key() == Qt::Key_A) {
        for (auto& [id, it] : m_items) it->setSelected(true);
        return;
    }
    // Card 40M: Cmd+1-5 keep the view (with the subnet it is in), 1-5 go back to it.
    if (!alt && !shift && e->key() >= Qt::Key_1 && e->key() <= Qt::Key_5) {
        const int slot = e->key() - Qt::Key_0;
        if (cmd) m_editor->setBookmark(slot);
        else m_editor->goToBookmark(slot);
        return;
    }
    if (cmd && alt) {
        static const std::map<int, Arrange> keys = {{Qt::Key_Left, Arrange::Left},  {Qt::Key_Right, Arrange::Right},
                                                    {Qt::Key_Up, Arrange::Top},     {Qt::Key_Down, Arrange::Bottom},
                                                    {Qt::Key_H, Arrange::SpreadH}, {Qt::Key_V, Arrange::SpreadV}};
        if (const auto it = keys.find(e->key()); it != keys.end()) {
            arrange(it->second);
            return;
        }
    }
    if (!cmd && !alt) {
        switch (e->key()) {
        case Qt::Key_F:
            if (shift) fitAll();
            else frameSelection();
            return;
        case Qt::Key_Home: resetZoom(); return;
        case Qt::Key_L: arrange(Arrange::Tidy); return;
        case Qt::Key_B:  // card 40L: Shift+B freezes (B bypasses)
            if (shift) setFrozen({});
            else setBypass({});
            return;
        case Qt::Key_P: setPreview({}); return;  // card 40L: the selected nodes' preview on or off
        case Qt::Key_M: setMinimapShown(!m_minimap); return;
        case Qt::Key_R: {  // card 37A: the model's selected objects into the graph, at the mouse
            const QPointF at = mouseScenePos().value_or(viewCentre()) - QPointF(NodeItem::kWidth / 2, 12);
            m_editor->referenceSelected(&at);
            return;
        }
        case Qt::Key_I:  // batch 23: into the selected subnet; U: up out of this one
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (const auto sel = selectedNodes(); sel.size() == 1 && m_editor->enterSubnet(sel[0])) return;
            break;
        case Qt::Key_U: m_editor->exitSubnet(1); return;
        case Qt::Key_Escape:
            if (m_quick->isVisible()) m_quick->dismiss();
            else if (m_editor->computing()) m_editor->stopComputing();  // card N-A: Esc stops a recompute
            else m_scene->clearSelection();
            return;
        default: break;
        }
    }
    QGraphicsView::keyPressEvent(e);
}

void NodeCanvas::keyReleaseEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_space = false;
        setDragMode(RubberBandDrag);
        // A tap (not held to pan): the search at the mouse.
        const qint64 held = QDateTime::currentMSecsSinceEpoch() - property("dnSpaceAt").toLongLong();
        if (!m_spaceUsed && held < 400) showQuickAdd(mouseScenePos().value_or(viewCentre()));
        return;
    }
    QGraphicsView::keyReleaseEvent(e);
}

void NodeCanvas::resetItems()
{
    closeInlineEditor();
    m_quick->dismiss();
    const QSignalBlocker block(m_scene);
    for (auto& [id, it] : m_items) delete it;
    m_items.clear();
    for (QGraphicsItem* i : m_linkItems) delete i;
    for (QGraphicsItem* i : m_groupItems) delete i;
    m_linkItems.clear();
    m_groupItems.clear();
    for (auto& [key, w] : m_watches) delete w;  // card 40K
    m_watches.clear();
    m_syncedRevision = ~0u;
}

namespace {

// An input with choices (Port::choices): an editable list, searched by any part of a name as typed; a heading ("## ")
// greyed and not pickable. Shows the label of the value set, or the text as it is when it is none of them.
QComboBox* makeChoiceBox(const std::vector<std::pair<std::string, std::string>>& choices, const QString& current, QWidget* parent)
{
    auto* c = new QComboBox(parent);
    c->setEditable(true);
    c->setInsertPolicy(QComboBox::NoInsert);
    c->setMaxVisibleItems(24);
    auto* model = qobject_cast<QStandardItemModel*>(c->model());
    for (const auto& [value, label] : choices) {  // card 65F: portChoices (they may follow the other inputs)
        const QString l = QString::fromStdString(label);
        if (l.startsWith(QStringLiteral("## "))) {
            c->addItem(qtr(l.mid(3).toUtf8().constData()));
            if (QStandardItem* it = model ? model->item(c->count() - 1) : nullptr) {
                it->setFlags(Qt::NoItemFlags);
                QFont f = it->font();
                f.setBold(true);
                it->setFont(f);
            }
            continue;
        }
        // "value — what it does": the part after the dash in this run's language.
        const qsizetype dash = l.indexOf(QStringLiteral(" \u2014 "));
        const QString shown = dash > 0 ? l.left(dash) + QStringLiteral(" \u2014 ") + qtr(l.mid(dash + 3).toUtf8().constData())
                              : l.startsWith(u'(') || l == u"Neutral (by function)" ? qtr(l.toUtf8().constData())
                                                                                     : l;
        c->addItem(shown, QString::fromStdString(value));
    }
    c->completer()->setFilterMode(Qt::MatchContains);
    c->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    c->completer()->setCompletionMode(QCompleter::PopupCompletion);
    const int at = c->findData(current);
    if (at >= 0) c->setCurrentIndex(at);
    else c->setEditText(current);
    c->setToolTip(qtr("Pick from the list, or type to search it (any part of a name, either language); anything else typed is kept as it is"));
    return c;
}

// The value a choice box stands for: the picked item's, else the text as typed.
QString choiceValue(const QComboBox* c)
{
    const QString t = c->currentText();
    const int at = c->findText(t, Qt::MatchExactly);
    if (at >= 0 && c->itemData(at).isValid()) return c->itemData(at).toString();
    return t;
}

}  // namespace

void NodeCanvas::openInlineEditor(NodeId node, int input)
{
    closeInlineEditor();
    NodeItem* it = item(node);
    const NodeKind* k = m_editor->graph().kindOf(node);
    const auto field = it ? it->inlineField(input) : std::nullopt;
    if (!field || !k) return;
    const QRect r = mapFromScene(it->mapToScene(*field)).boundingRect();
    if (const Port& p = k->inputs[size_t(input)]; p.hasChoices()) {
        m_inlineBox = makeChoiceBox(portChoices(m_editor->graph(), node, p), inputText(m_editor->graph().inputData(node, p.name)), viewport());
        m_inlineBox->setObjectName(QStringLiteral("nodeInlineChoices"));
        m_inlineBox->setGeometry(r.left(), r.center().y() - 13, std::max(r.width(), 260), 26);
        m_inline = m_inlineBox->lineEdit();
        m_inline->setObjectName(QStringLiteral("nodeInlineEditor"));
        m_inlineNode = node;
        m_inlineInput = input;
        m_inline->installEventFilter(this);
        connect(m_inlineBox, qOverload<int>(&QComboBox::activated), this, [this](int) {
            if (commitInlineEditor()) closeInlineEditor();
        });
        connect(m_inline, &QLineEdit::returnPressed, this, [this] {
            if (commitInlineEditor()) closeInlineEditor();
        });
        m_inlineBox->show();
        m_inline->selectAll();
        m_inline->setFocus();
        QTimer::singleShot(0, m_inlineBox, [b = m_inlineBox] { b->showPopup(); });  // the list open at once
        return;
    }
    m_inline = new QLineEdit(viewport());
    m_inline->setObjectName(QStringLiteral("nodeInlineEditor"));
    m_inline->setText(inputText(m_editor->graph().inputData(node, k->inputs[size_t(input)].name)));
    m_inline->setToolTip(qtr("%1. Several values: separate them with ';'. Enter keeps it, Esc drops it.", typeWord(k->inputs[size_t(input)].type)));
    m_inline->setGeometry(r.left(), r.center().y() - 12, std::max(r.width(), 120), 24);
    m_inlineNode = node;
    m_inlineInput = input;
    m_inline->installEventFilter(this);
    connect(m_inline, &QLineEdit::returnPressed, this, [this] {
        if (commitInlineEditor()) closeInlineEditor();
    });
    m_inline->show();
    m_inline->selectAll();
    m_inline->setFocus();
}

bool NodeCanvas::commitInlineEditor()
{
    if (!m_inline) return false;
    const NodeKind* k = m_editor->graph().kindOf(m_inlineNode);
    if (!k || m_inlineInput < 0 || m_inlineInput >= int(k->inputs.size())) return true;
    const Port& p = k->inputs[size_t(m_inlineInput)];
    Data values;
    QString bad;
    if (!readInputText(m_inlineBox ? choiceValue(m_inlineBox) : m_inline->text(), p.type, values, &bad)) {
        m_editor->say(qtr("\"%1\" is not a %2.", bad, typeWord(p.type)));
        return false;
    }
    const Data now = m_editor->graph().inputData(m_inlineNode, p.name);
    bool same = now.size() == values.size();
    for (size_t i = 0; same && i < values.size(); ++i) same = toText(now[i]) == toText(values[i]);
    const NodeId node = m_inlineNode;
    const std::string name = p.name;
    if (!same) m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(node, name, values); });
    return true;
}

void NodeCanvas::closeInlineEditor()
{
    if (!m_inline) return;
    QLineEdit* e = m_inline;
    QComboBox* box = m_inlineBox;
    m_inline = nullptr;
    m_inlineBox = nullptr;
    m_inlineNode = 0;
    m_inlineInput = -1;
    e->removeEventFilter(this);
    QWidget* gone = box ? static_cast<QWidget*>(box) : e;  // a choice box takes its text field with it
    gone->hide();
    gone->deleteLater();
    setFocus();
}

bool NodeCanvas::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_inline) {
        if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            QTimer::singleShot(0, this, [this] { closeInlineEditor(); });
            return true;
        }
        if (e->type() == QEvent::FocusOut) {  // clicking elsewhere keeps what was typed
            QTimer::singleShot(0, this, [this] {
                // A choice box's list (or its search list) open keeps the editor: it took the focus for the pick.
                if (m_inlineBox && (m_inlineBox->view()->isVisible() || m_inlineBox->completer()->popup()->isVisible() ||
                                    m_inlineBox->hasFocus()))
                    return;
                if (m_inline && !m_inline->hasFocus()) {
                    commitInlineEditor();
                    closeInlineEditor();
                }
            });
        }
    }
    return QGraphicsView::eventFilter(o, e);
}

void NodeCanvas::deleteSelected()
{
    std::vector<NodeId> nodes = selectedNodes();
    std::vector<Link> links;
    std::vector<int> groups;
    for (QGraphicsItem* i : m_scene->selectedItems()) {
        if (auto* l = dynamic_cast<LinkItem*>(i)) links.push_back(l->link);
        if (auto* gi = dynamic_cast<GroupItem*>(i)) groups.push_back(gi->groupId());
    }
    if (nodes.empty() && links.empty() && groups.empty()) return;
    m_editor->edit(qtr("Delete"), [&] {
        Graph& g = m_editor->graph();
        for (const Link& l : links) g.disconnect(l);
        for (int id : groups) g.removeGroup(id);
        // Card 44F: a reroute point taken away keeps its wire (the source linked on to what it fed).
        const std::vector<Link> past = dn::nodes::linksPastDots(g, nodes);
        for (NodeId id : nodes) g.remove(id);
        g.addLinks(past);
    });
}

void NodeCanvas::contextMenuEvent(QContextMenuEvent* e)
{
    QGraphicsItem* at = itemAt(e->pos());
    const QPointF scenePos = mapToScene(e->pos());
    QMenu menu(this);
    if (auto* l = dynamic_cast<LinkItem*>(at)) {
        const Link link = l->link;
        menu.addAction(qtr("Add Reroute Point"), this, [this, link, scenePos] { addReroute(link, scenePos); });
        menu.addAction(qtr("Disconnect"), this, [this, link] { m_editor->edit(qtr("Disconnect"), [&] { m_editor->graph().disconnect(link); }); });
        // Card 38A: one of several links into an input: move it in the wiring order.
        const std::vector<Link> wires = m_editor->graph().linksInto(link.to, link.in);
        const auto at = std::find(wires.begin(), wires.end(), link);
        if (wires.size() > 1 && at != wires.end()) {
            const int i = int(at - wires.begin());
            menu.addSeparator();
            auto move = [this, link, wires, i](int j) {
                std::vector<Link> order = wires;
                std::swap(order[size_t(i)], order[size_t(j)]);
                m_editor->edit(qtr("Wiring Order"), [&] { m_editor->graph().reorderLinks(link.to, link.in, order); });
            };
            if (QAction* a = menu.addAction(qtr("Earlier in Wiring Order (%1 of %2)", i + 1, int(wires.size())), this, [move, i] { move(i - 1); })) a->setEnabled(i > 0);
            if (QAction* a = menu.addAction(qtr("Later in Wiring Order"), this, [move, i] { move(i + 1); })) a->setEnabled(i + 1 < int(wires.size()));
        }
    } else if (auto* gi = dynamic_cast<GroupItem*>(at)) {
        const int id = gi->groupId();
        const Group gr = gi->group();
        menu.addAction(qtr("Edit Frame..."), this, [this, id] { editFrame(id); });
        QMenu* colours = menu.addMenu(qtr("Colour"));
        for (const FrameColour& fc : frameColours()) {
            QPixmap swatch(14, 14);
            swatch.fill(frameColour(fc.rgb));
            colours->addAction(QIcon(swatch), frameColourWord(fc.name), this, [this, gr, rgb = fc.rgb] {
                m_editor->edit(qtr("Frame Colour"), [&] { m_editor->graph().setGroupLook(gr.id, gr.name, gr.note, rgb, gr.titleSize); });
            });
        }
        menu.addAction(qtr("Select Its Nodes"), this, [this, gr] { m_editor->selectNodes(gr.members); });
        menu.addAction(qtr("Export Image of Frame..."), this, [this, id] {  // card NODEIMG
            ImageScope scope;
            scope.kind = ImageScope::Group;
            scope.group = QString::number(id);
            nodeimg::exportDialog(m_editor, scope);
        })->setObjectName(QStringLiteral("nodeExportImageFrame"));
        menu.addSeparator();
        menu.addAction(qtr("Remove Frame"), this, [this, id] { m_editor->edit(qtr("Remove Frame"), [&] { m_editor->graph().removeGroup(id); }); });
    } else if (auto* pn = dynamic_cast<NodeItem*>(at); pn && pn->portAt(mapToScene(e->pos()))) {
        // A port: its tree modifiers (batch 22 card C).
        const auto port = *pn->portAt(mapToScene(e->pos()));
        addPortModifierActions(menu, m_editor, pn->id(), port.first, port.second);
        addWatchActions(menu, pn->id(), port.first, port.second);  // card 40K
        if (port.first) addWireActions(menu, pn->id(), port.second);  // card 40M
    } else if (auto* wi = dynamic_cast<WatchItem*>(at)) {  // card 40K: a watch's bubble
        const nodewatch::Spec s = wi->spec();
        menu.addAction(qtr("Stop Watching This Value"), this, [this, s] { m_editor->setWatch(s.node, s.input, s.port, false); });
        menu.addAction(qtr("Put Back Beside the Port"), this, [this, s] { m_editor->moveWatch(s.node, s.input, s.port, nodewatch::defaultOffset(s.input)); });
    } else {
        if (auto* ni = dynamic_cast<NodeItem*>(at); ni && !ni->isSelected()) selectNodes({ni->id()});
        const std::vector<NodeId> sel = selectedNodes();
        if (!sel.empty()) {
            const Graph& g = m_editor->graph();
            bool bypassed = true, collapsed = true, previewed = true, frozen = true;
            for (NodeId id : sel)
                if (const Node* n = g.node(id))
                    bypassed = bypassed && n->bypass, collapsed = collapsed && n->collapsed, previewed = previewed && n->preview,
                    frozen = frozen && n->frozen;
            // A Pick from Model node: take the model's selection from here too (the user, 2026-11-19: Use Selected not
            // found; it was only in the panel on the right).
            if (auto* pk = dynamic_cast<NodeItem*>(at))
                if (const NodeKind* kk = m_editor->graph().kindOf(pk->id()); kk && kk->readsModel) {
                    menu.addAction(qtr("Use Selected"), this, [this, id = pk->id()] { m_editor->useModelSelection(id); })
                        ->setToolTip(qtr("The objects selected in the model become this node's."));
                    // Card 37A: add to and take from what the node holds, show it in the model, drop deleted objects.
                    if (kk->key == "model.pick") {
                        menu.addAction(qtr("Add Selected"), this, [this, id = pk->id()] { m_editor->addModelSelection(id); })
                            ->setToolTip(qtr("The objects selected in the model are added to this node's."));
                        menu.addAction(qtr("Remove Selected"), this, [this, id = pk->id()] { m_editor->removeModelSelection(id); })
                            ->setToolTip(qtr("The objects selected in the model are taken off this node."));
                        menu.addAction(qtr("Select in Model"), this, [this, id = pk->id()] { m_editor->selectReferencedInModel(id); })
                            ->setToolTip(qtr("Selects this node's objects in the model, to see which they are."));
                        if (const Node* pn = m_editor->graph().node(pk->id());
                            pn && dn::nodes::presentRefs(pn->refs, m_editor->model()).size() < pn->refs.size())
                            menu.addAction(qtr("Remove Deleted"), this, [this, id = pk->id()] { m_editor->removeDeletedRefs(id); })
                                ->setToolTip(qtr("Takes the objects deleted from the model off this node."));
                    }
                    menu.addSeparator();
                }
            // Card 77H: any node may be given its own title (a slider "Rib count" instead of "Slider").
            if (sel.size() == 1)
                if (const Node* rn = g.node(sel[0])) {
                    const NodeKind* rk = g.kindOf(sel[0]);
                    const QString shown = QString::fromStdString(dn::nodes::nodeOwnTitle(*rn, rk));
                    menu.addAction(qtr("Rename..."), this, [this, id = sel[0], shown] {
                        bool ok = false;
                        const QString t = QInputDialog::getText(this, qtr("Rename Node"), qtr("Title shown on the node (empty: the kind's name):"),
                                                                QLineEdit::Normal, shown, &ok);
                        if (ok) m_editor->renameNode(id, t);
                    })->setObjectName(QStringLiteral("nodeRenameAction"));
                }
            // Card 77J: a Loop End: which round its loop's inside shows.
            if (sel.size() == 1)
                if (const Node* le = g.node(sel.front()); le && dn::nodes::isLoopEndKey(le->kind)) {
                    const NodeId endId = le->id;
                    menu.addAction(qtr("Show Round..."), this, [this, endId] {
                        bool ok = false;
                        const long long now = dn::nodes::loopShow(m_editor->graph(), endId);
                        const int r = QInputDialog::getInt(this, qtr("Show Round"), qtr("The round the nodes inside the loop show (0: the first):"), int(now), 0,
                                                           int(dn::nodes::kLoopMaxRounds), 1, &ok);
                        if (ok) m_editor->edit(qtr("Show Round"), [&] { dn::nodes::setLoopShow(m_editor->graph(), endId, r); });
                    })->setObjectName(QStringLiteral("nodeLoopShowRound"));
                    menu.addSeparator();
                }
            menu.addAction(qtr("Cut"), this, [this] { copySelected(true); })->setShortcut(QKeySequence::Cut);
            menu.addAction(qtr("Copy"), this, [this] { copySelected(false); })->setShortcut(QKeySequence::Copy);
            menu.addAction(qtr("Duplicate"), this, [this] { duplicateSelected(); })->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
            menu.addSeparator();
            QAction* b = menu.addAction(qtr("Bypass"), this, [this] { setBypass({}); });
            b->setCheckable(true);
            b->setChecked(bypassed);
            b->setShortcut(QKeySequence(Qt::Key_B));
            // Card 40L: preview and freeze for every selected node at once.
            QAction* pv = menu.addAction(qtr("Preview"), this, [this, previewed] { setPreview({}, !previewed); });
            pv->setObjectName(QStringLiteral("nodePreviewAction"));
            pv->setCheckable(true);
            pv->setChecked(previewed);
            pv->setShortcut(QKeySequence(Qt::Key_P));
            pv->setToolTip(qtr("Show the selected nodes' results in the viewports, or not"));
            QAction* fz = menu.addAction(qtr("Freeze"), this, [this, frozen] { setFrozen({}, !frozen); });
            fz->setObjectName(QStringLiteral("nodeFreezeAction"));
            fz->setCheckable(true);
            fz->setChecked(frozen);
            fz->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_B));
            fz->setToolTip(qtr("Keep the selected nodes' results as they are: not computed again when what feeds them changes"));
            {  // card 44F: results drawn see-through as a reference (not baked, not an output)
                bool templ = true;
                for (NodeId id : sel)
                    if (const Node* n = g.node(id)) templ = templ && n->prop("display.template") == "1";
                QAction* t = menu.addAction(qtr("Template Display"), this, [this, templ] { m_editor->setTemplateDisplay({}, !templ); });
                t->setObjectName(QStringLiteral("nodeTemplateAction"));
                t->setCheckable(true);
                t->setChecked(templ);
                t->setToolTip(qtr("Draw the selected nodes' results grey and see-through in the viewports, as a reference to model against; "
                                  "they are not baked"));
                std::vector<NodeId> stale;
                for (const dn::nodes::StaleAsset& s : dn::nodes::staleAssetNodes(g))
                    if (std::find(sel.begin(), sel.end(), s.id) != sel.end()) stale.push_back(s.id);
                if (!stale.empty())
                    menu.addAction(qtr("Update to Latest Version"), this, [this, stale] { m_editor->updateAssetNodes(stale); })
                        ->setObjectName(QStringLiteral("nodeAssetUpdateAction"));
            }
            QAction* c = menu.addAction(qtr("Collapse"), this, [this] { setCollapsed({}); });
            c->setCheckable(true);
            c->setChecked(collapsed);
            if (sel.size() == 1) addNodeHandleActions(menu, m_editor, sel[0]);  // card 44D: viewport handles
            addWireActions(menu, 0, -1);  // card 40M: every input of the selected nodes
            // N-B: a node from a graph saved before per-run branches joins its runs into one list; it can be switched over.
            bool joined = false;
            for (NodeId id : sel)
                if (const Node* n = g.node(id); n && n->prop("runs") == "join") joined = true;
            if (joined) {
                QAction* j = menu.addAction(qtr("Join Runs (Older Graph)"), this, [this, sel] {
                    m_editor->edit(qtr("Branch per Run"), [&] {
                        for (NodeId id : sel) m_editor->graph().setProp(id, "runs", {});
                    });
                });
                j->setCheckable(true);
                j->setChecked(true);
                j->setToolTip(qtr("This node comes from a graph saved before each run's list got a branch of its own: it joins them into "
                                  "one list per branch, as it did then. Untick to give each run its own branch."));
            }
            addArrangeMenu(&menu);
            menu.addAction(qtr("Comment Frame..."), this, [this] { groupSelected(); })->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
            addSubnetMenu(m_editor, &menu, dynamic_cast<NodeItem*>(at) ? dynamic_cast<NodeItem*>(at)->id() : 0);  // batch 23
            if (auto* wn = dynamic_cast<NodeItem*>(at)) addInputWidgetMenu(m_editor, &menu, wn->id());  // batch 24 card N
            menu.addAction(qtr("Bake"), this, [this] { m_editor->bake(); });
            menu.addAction(qtr("Bake to Layer..."), this, [this] { m_editor->bakeToLayer(); });  // card 38B
            menu.addAction(qtr("Delete"), this, [this] { deleteSelected(); })->setShortcut(QKeySequence::Delete);
            if (auto* hn = dynamic_cast<NodeItem*>(at)) {  // batch 22: the node kind's help
                const std::string kind = m_editor->graph().node(hn->id()) ? m_editor->graph().node(hn->id())->kind : std::string();
                menu.addAction(qtr("Help"), this, [this, kind] { showNodeKindHelp(m_editor, kind); });
            }
            menu.addSeparator();
        }
        menu.addAction(qtr("Add Node..."), this, [this, scenePos] { showQuickAdd(scenePos); })->setShortcut(QKeySequence(Qt::Key_Tab));
        // Card 37A: the model's selected objects as a node here, in one step.
        QAction* ref = menu.addAction(qtr("Reference Selected Objects"), this, [this, scenePos] { m_editor->referenceSelected(&scenePos); });
        ref->setShortcut(QKeySequence(Qt::Key_R));
        ref->setToolTip(qtr("The objects selected in the model become a node here that follows them."));
        QAction* p = menu.addAction(qtr("Paste"), this, [this, scenePos] { paste(QApplication::clipboard()->text(), &scenePos); });
        p->setShortcut(QKeySequence::Paste);
        p->setEnabled(QApplication::clipboard()->text().contains(QLatin1String(kFileFormat)));
        if (sel.empty() && !m_items.empty()) addArrangeMenu(&menu);
        menu.addSeparator();
        QAction* s = menu.addAction(qtr("Snap to Grid"), this, [this] { setSnap(!m_snap); });
        s->setCheckable(true);
        s->setChecked(m_snap);
        QAction* m = menu.addAction(qtr("Minimap"), this, [this] { setMinimapShown(!m_minimap); });
        m->setCheckable(true);
        m->setChecked(m_minimap);
        m->setShortcut(QKeySequence(Qt::Key_M));
        menu.addAction(qtr("Frame All"), this, [this] { fitAll(); })->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
        // Card NODEIMG: a picture of the graph (the selected nodes when some are).
        menu.addAction(qtr("Export Image..."), this, [this, any = !sel.empty()] {
            ImageScope scope;
            if (any) scope.kind = ImageScope::Selected;
            nodeimg::exportDialog(m_editor, scope);
        })->setObjectName(QStringLiteral("nodeExportImageMenu"));
    }
    menu.exec(e->globalPos());
}

void NodeCanvas::drawBackground(QPainter* p, const QRectF& rect)
{
    p->fillRect(rect, QColor(232, 235, 239));
    // A dot grid every 24 units (the snapping grid), sparser when zoomed out.
    double step = transform().m11() < 0.5 ? 4 * kGrid : kGrid;
    while (step * transform().m11() < 8) step *= 4;  // card 40H: far out, sparser still (dots at least 8 pixels apart)
    p->setPen(QPen(m_snap ? QColor(170, 178, 190) : QColor(196, 201, 208), m_snap ? 1.5 / transform().m11() : 0));
    const double x0 = std::floor(rect.left() / step) * step, y0 = std::floor(rect.top() / step) * step;
    QVector<QPointF> dots;
    for (double x = x0; x < rect.right(); x += step)
        for (double y = y0; y < rect.bottom(); y += step) dots.push_back(QPointF(x, y));
    p->drawPoints(dots.data(), int(dots.size()));
    drawLoopFrames(p);
}

// Card 77J: each loop (a Loop Start, the nodes inside, its Loop End) framed on the canvas, with the round its inside
// shows and how many rounds ran. Only drawn: nothing is kept in the graph.
void NodeCanvas::drawLoopFrames(QPainter* p)
{
    const Graph& g = m_editor->graph();
    for (const Node& n : g.nodes()) {
        if (!dn::nodes::isLoopEndKey(n.kind)) continue;
        const dn::nodes::LoopRegion reg = dn::nodes::loopRegion(g, n.id);
        if (!reg.error.empty() || !reg.start) continue;
        QRectF box;
        auto add = [&](NodeId id) {
            if (const NodeItem* it = item(id); it && it->isVisible()) box = box.isNull() ? it->sceneBoundingRect() : box.united(it->sceneBoundingRect());
        };
        add(reg.start);
        add(n.id);
        for (NodeId id : reg.inside) add(id);
        if (box.isNull()) continue;
        box.adjust(-14, -30, 14, 14);
        p->save();
        p->setPen(QPen(QColor(110, 140, 190), 1.5, Qt::DashLine));
        p->setBrush(QColor(110, 140, 190, 28));
        p->drawRoundedRect(box, 10, 10);
        long long rounds = -1;
        if (const NodeState* st = g.state(n.id); st && !st->dirty && st->error.empty()) {
            const int streams = dn::nodes::loopStreams(n.kind);
            if (size_t(2 * streams) < st->outputs.size() && !st->outputs[size_t(2 * streams)].empty())
                if (const auto v = dn::nodes::convert(st->outputs[size_t(2 * streams)].front(), dn::nodes::Type::Integer); v && v->asInteger())
                    rounds = *v->asInteger();
        }
        const long long shown = dn::nodes::loopShow(g, n.id);
        QString label = qtr("Loop: inside shows round %1").arg(shown);
        if (rounds >= 0) label += QStringLiteral("  ·  ") + qtr("%1 rounds run").arg(rounds);
        QFont f = p->font();
        f.setPointSizeF(f.pointSizeF() * 0.95);
        p->setFont(f);
        p->setPen(QColor(60, 85, 130));
        p->drawText(box.adjusted(10, 6, -10, 0), Qt::AlignLeft | Qt::AlignTop, label);
        p->restore();
    }
}

// ---------------------------------------------------------------- NodeQuickAdd

NodeQuickAdd::NodeQuickAdd(NodeEditorWindow* editor, NodeCanvas* canvas) : QFrame(canvas->viewport()), m_editor(editor), m_canvas(canvas)
{
    setObjectName(QStringLiteral("nodeQuickAdd"));
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);
    m_hint = new QLabel(this);
    m_hint->setStyleSheet(QStringLiteral("color: #556;"));
    v->addWidget(m_hint);
    m_edit = new QLineEdit(this);
    m_edit->setObjectName(QStringLiteral("nodeQuickSearch"));
    m_edit->setPlaceholderText(qtr("Add a node: type its name (English or Chinese)"));
    m_edit->installEventFilter(this);
    v->addWidget(m_edit);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("nodeQuickList"));
    m_list->setFocusPolicy(Qt::NoFocus);
    v->addWidget(m_list);
    connect(m_edit, &QLineEdit::textChanged, this, [this] { refill(); });
    connect(m_edit, &QLineEdit::returnPressed, this, [this] { accept(); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { accept(m_list->row(it)); });
    resize(380, 300);
    hide();
}

void NodeQuickAdd::open(const QPoint& viewportPos, std::function<bool(const NodeKind&)> keep, const QString& hint)
{
    m_keep = std::move(keep);
    m_hint->setText(hint);
    m_hint->setVisible(!hint.isEmpty());
    {
        const QSignalBlocker b(m_edit);
        m_edit->clear();
    }
    refill();
    // At the pointer, kept inside the canvas.
    const QSize vs = m_canvas->viewport()->size();
    const int x = std::clamp(viewportPos.x(), 4, std::max(4, vs.width() - width() - 4));
    const int y = std::clamp(viewportPos.y(), 4, std::max(4, vs.height() - height() - 4));
    move(x, y);
    show();
    raise();
    m_edit->setFocus();
}

void NodeQuickAdd::setText(const QString& t) { m_edit->setText(t); }

void NodeQuickAdd::refill()
{
    m_list->clear();
    for (const NodeEditorWindow::KindHit& h : m_editor->searchKinds(m_edit->text(), m_keep, 60)) {
        auto* it = new QListWidgetItem(h.shown, m_list);
        it->setData(Qt::UserRole, h.key);
    }
    if (m_list->count()) m_list->setCurrentRow(0);
}

QStringList NodeQuickAdd::rows() const
{
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i) out << m_list->item(i)->data(Qt::UserRole).toString();
    return out;
}

bool NodeQuickAdd::accept(int row)
{
    if (row >= 0 && row < m_list->count()) m_list->setCurrentRow(row);
    QListWidgetItem* it = m_list->currentItem();
    if (!it || !isVisible()) return false;
    const std::string key = it->data(Qt::UserRole).toString().toStdString();
    hide();
    return m_canvas->quickAddChosen(key) != 0;
}

void NodeQuickAdd::dismiss()
{
    hide();
    m_canvas->setFocus();
}

bool NodeQuickAdd::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_edit && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up) {
            if (m_list->count()) m_list->setCurrentRow(std::clamp(m_list->currentRow() + (k->key() == Qt::Key_Down ? 1 : -1), 0, m_list->count() - 1));
            return true;
        }
        if (k->key() == Qt::Key_Escape) {
            dismiss();
            return true;
        }
        if (k->key() == Qt::Key_Tab) return true;  // stays here
    }
    // Clicking elsewhere closes it; another window taking the focus leaves it.
    if (o == m_edit && e->type() == QEvent::FocusOut && static_cast<QFocusEvent*>(e)->reason() != Qt::ActiveWindowFocusReason)
        QTimer::singleShot(150, this, [this] {
            if (!m_edit->hasFocus()) hide();
        });
    return QFrame::eventFilter(o, e);
}

// ---------------------------------------------------------------- NodeInspector

NodeInspector::NodeInspector(NodeEditorWindow* editor) : m_editor(editor), m_layout(new QVBoxLayout(this))
{
    setObjectName(QStringLiteral("nodeInspector"));
    setMinimumWidth(250);
    m_layout->setContentsMargins(8, 8, 8, 8);
    show(0, true);
}

void NodeInspector::show(NodeId id, bool rebuild)
{
    const Graph& g = m_editor->graph();
    const Node* n = g.node(id);
    const NodeKind* k = n ? findKind(n->kind) : nullptr;
    const NodeState* s = n ? g.state(id) : nullptr;
    // Batch 23: built again only when what it lists changed (another node, its kind, links in, settings); a value
    // changed elsewhere (dragged on the node) is written into the fields in place, so the panel keeps up as it moves.
    QString shape;
    if (n) {
        shape = QString::fromStdString(n->kind) + u'|' + QString::number(n->refs.size()) + u'|' + (n->preview ? u'p' : u'-');
        for (const Link& l : g.links())
            if (l.to == id) shape += QString::fromStdString(l.in + "<" + std::to_string(l.from) + "." + l.out) + u';';
        for (const auto& [key, text] : n->props) shape += QString::fromStdString(key + "=" + text) + u';';
    }
    (void)rebuild;
    rebuild = id != m_id || shape != m_shape;
    m_id = id;
    m_shape = shape;
    if (!rebuild && n && m_body && k)
        for (const Port& p : k->inputs) {
            const QString name = QString::fromStdString(p.name);
            const Data d = g.inputData(id, p.name);
            if (auto* box = m_body->findChild<QCheckBox*>(name)) {
                const QSignalBlocker b(box);
                box->setChecked(!d.empty() && d[0].asBoolean() && *d[0].asBoolean());
            } else if (auto* line = m_body->findChild<QLineEdit*>(name); line && !line->hasFocus()) {
                line->setText(inputText(d, p.name == "Value" ? shownPlaces(n) : -1));
            }
        }
    if (rebuild) {
        if (m_body) {  // later: its own field may be the one that asked for this
            m_body->hide();
            m_body->deleteLater();
        }
        m_body = new QWidget(this);
        m_layout->addWidget(m_body);
        auto* v = new QVBoxLayout(m_body);
        v->setContentsMargins(0, 0, 0, 0);
        m_results = m_messages = nullptr;
        if (!n) {
            auto* hint = new QLabel(qtr("Select a node to see and change its inputs. To add nodes: drag them from the library on the left, double-click the canvas, or use the search box."), m_body);
            hint->setWordWrap(true);
            v->addWidget(hint);
            v->addStretch();
            return;
        }
        auto* title = new QLabel(QStringLiteral("<b>%1</b>").arg(nodeTitle(m_editor, *n, k).toHtmlEscaped()), m_body);
        v->addWidget(title);
        if (k && k->key == "model.pick") {  // the one kind that takes picked objects (Read Music ... only read the model)
            // Batch 28 card D: Pick from Model's Use Selected first in the panel, and standing out while nothing is picked.
            auto* use = new QPushButton(qtr("Use Selected"), m_body);
            use->setObjectName(QStringLiteral("useSelected"));
            use->setToolTip(qtr("The objects selected in the model become this node's."));
            if (n->refs.empty())
                use->setStyleSheet(QStringLiteral("QPushButton { background: #2f7bd8; color: white; font-weight: bold; border-radius: 4px; padding: 5px 10px; }"
                                                  "QPushButton:hover { background: #3d8ae6; }"));
            connect(use, &QPushButton::clicked, this, [this, id] { m_editor->useModelSelection(id); });
            auto* row = new QHBoxLayout;
            row->addWidget(use, 1);
            const bool pickKind = n->kind == "model.pick";
            auto* picked = new QLabel(pickKind ? m_editor->referenceSummary(id)
                                               : n->refs.empty() ? qtr("Nothing picked yet: select objects in the model, then click.") : qtr("%1 picked", int(n->refs.size())),
                                      m_body);
            if (pickKind && n->refs.empty() && !dn::nodes::refsByQuery(*n)) picked->setText(qtr("Nothing referenced yet: select objects in the model, then click (or press R on the canvas)."));
            picked->setWordWrap(true);
            picked->setObjectName(QStringLiteral("pickedCount"));
            row->addWidget(picked, 1);
            v->addLayout(row);
            if (pickKind) {
                // Card 37A: add to, take from, show in the model; or take objects by name / layer / type.
                auto* more = new QHBoxLayout;
                auto button = [&](const QString& text, const char* object, const QString& tip, auto fn) {
                    auto* b = new QPushButton(text, m_body);
                    b->setObjectName(QLatin1String(object));
                    b->setToolTip(tip);
                    connect(b, &QPushButton::clicked, this, fn);
                    more->addWidget(b);
                };
                button(qtr("Add"), "refAdd", qtr("The objects selected in the model are added to this node's."), [this, id] { m_editor->addModelSelection(id); });
                button(qtr("Remove"), "refRemove", qtr("The objects selected in the model are taken off this node."), [this, id] { m_editor->removeModelSelection(id); });
                button(qtr("Show"), "refShow", qtr("Selects this node's objects in the model, to see which they are."), [this, id] { m_editor->selectReferencedInModel(id); });
                v->addLayout(more);
                auto* byForm = new QFormLayout;
                auto field = [&](const char* key, const char* object, const QString& hint) {
                    auto* e = new QLineEdit(QString::fromStdString(n->prop(key)), m_body);
                    e->setObjectName(QLatin1String(object));
                    e->setPlaceholderText(hint);
                    e->setClearButtonEnabled(true);
                    return e;
                };
                QLineEdit* byName = field(dn::nodes::kRefName, "refName", qtr("e.g. Rail*  (* and ? allowed)"));
                QLineEdit* byLayer = field(dn::nodes::kRefLayer, "refLayer", qtr("e.g. Facade::Glass"));
                QLineEdit* byType = field(dn::nodes::kRefType, "refType", qtr("e.g. Curve, Surface, Mesh"));
                byForm->addRow(qtr("By name"), byName);
                byForm->addRow(qtr("By layer"), byLayer);
                byForm->addRow(qtr("By type"), byType);
                auto apply = [this, id, byName, byLayer, byType] { m_editor->setReferenceQuery(id, byName->text(), byLayer->text(), byType->text()); };
                for (QLineEdit* e : {byName, byLayer, byType}) connect(e, &QLineEdit::editingFinished, this, apply);
                auto* note = new QLabel(qtr("Filled in: every object that matches (also ones added later) instead of the picked ones."), m_body);
                note->setWordWrap(true);
                note->setStyleSheet(QStringLiteral("color: #667;"));
                v->addLayout(byForm);
                v->addWidget(note);
            }
        }
        if (n->kind == dn::nodes::pick::kPickKind) {
            // Card NPICK: Pick in View first, standing out while nothing is picked; Clear beside it.
            namespace pk = dn::nodes::pick;
            const size_t held = pk::readPicks(n->prop(pk::kPicksProp)).size();
            auto* go = new QPushButton(qtr("Pick in View"), m_body);
            go->setObjectName(QStringLiteral("pickInView"));
            go->setToolTip(qtr("Pick points on this node's input in a viewport: click to add (Shift too), Ctrl (Cmd) takes one off, drag a box; Enter when done, Esc cancels. Nothing is added to the model."));
            if (!held)
                go->setStyleSheet(QStringLiteral("QPushButton { background: #2f7bd8; color: white; font-weight: bold; border-radius: 4px; padding: 5px 10px; }"
                                                 "QPushButton:hover { background: #3d8ae6; }"));
            connect(go, &QPushButton::clicked, this, [this, id] { startNodePointPick(m_editor, id); });
            auto* clear = new QPushButton(qtr("Clear"), m_body);
            clear->setObjectName(QStringLiteral("pickClear"));
            clear->setToolTip(qtr("Takes every pick off this node."));
            clear->setEnabled(held > 0);
            connect(clear, &QPushButton::clicked, this, [this, id] {
                m_editor->edit(qtr("Clear Picks"), [&] { m_editor->graph().setProp(id, pk::kPicksProp, {}); });
            });
            auto* row = new QHBoxLayout;
            row->addWidget(go, 1);
            row->addWidget(clear);
            // Card NPICK-2: while this node is picking, Done (N) finishes and Cancel goes back to the old picks.
            QPointer<NodePointPickController> c = m_editor->pointPick;
            if (c && c->active() && c->node() == id) {
                go->setText(qtr("Done (%1)", int(c->picks().size())));
                go->setToolTip(qtr("Keeps the points picked (also Enter, Space or a right click in a viewport)."));
                go->setStyleSheet(QStringLiteral("QPushButton { background: #2f7bd8; color: white; font-weight: bold; border-radius: 4px; padding: 5px 10px; }"
                                                 "QPushButton:hover { background: #3d8ae6; }"));
                disconnect(go, &QPushButton::clicked, this, nullptr);
                connect(go, &QPushButton::clicked, this, [c] {
                    if (c && c->active()) c->finish();
                });
                auto* cancel = new QPushButton(qtr("Cancel"), m_body);
                cancel->setObjectName(QStringLiteral("pickCancel"));
                cancel->setToolTip(qtr("Goes back to the points picked before (also Esc)."));
                connect(cancel, &QPushButton::clicked, this, [c] {
                    if (c && c->active()) c->cancel();
                });
                row->insertWidget(1, cancel);
                clear->setEnabled(false);
            }
            v->addLayout(row);
            auto* count = new QLabel(held ? qtr("%1 picked", int(held)) : qtr("Nothing picked yet."), m_body);
            count->setObjectName(QStringLiteral("pickCount"));
            v->addWidget(count);
        }
        if (k)
            for (const Port& p : k->inputs)
                if (hasPickButton(k->key, p.name)) {
                    // Card NPICK: a Pick Points node put in front of this input, then picking.
                    auto* b = new QPushButton(qtr("Pick %1 in View", NodeEditorWindow::portWord(*k, p.name)), m_body);
                    b->setObjectName(QStringLiteral("pickForInput"));
                    b->setToolTip(qtr("Adds a Pick Points node feeding this input (on what feeds it now, or on a node you choose) and starts picking in the viewports."));
                    const std::string input = p.name;
                    connect(b, &QPushButton::clicked, this, [this, id, input, b] { pickForInput(m_editor, id, input, b, b->mapToGlobal(QPoint(0, b->height()))); });
                    v->addWidget(b);
                }
        auto* preview = new QCheckBox(qtr("Preview"), m_body);
        preview->setChecked(n->preview);
        connect(preview, &QCheckBox::toggled, this, [this, id](bool on) {
            m_editor->edit(on ? qtr("Preview On") : qtr("Preview Off"), [&] { m_editor->graph().setPreview(id, on); });
        });
        v->addWidget(preview);
        auto* form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        v->addLayout(form);
        // Card 44F: a saved node's parameters are shown in their own panel (addSubnetInspectorRows), not here.
        std::set<std::string> asParams;
        if (const auto a = k ? dn::nodes::assetOf(n->kind) : std::nullopt)
            for (const dn::nodes::AssetParam& ap : a->params) asParams.insert(ap.name);
        if (k)
            for (const Port& p : k->inputs) {
                if (asParams.count(p.name)) continue;
                // Card 45C: a kind with many inputs shows them in titled sections.
                if (const std::string sec = dn::nodes::sectionStartingAt(n->kind, p.name); !sec.empty()) {
                    auto* head = new QLabel(QStringLiteral("<b>%1</b>").arg(qtr(sec.c_str()).toHtmlEscaped()), m_body);
                    head->setObjectName(QStringLiteral("section:") + QString::fromStdString(sec));
                    form->addRow(head);
                }
                const QString label = NodeEditorWindow::portWord(*k, p.name);
                if (const std::vector<Link> wires = g.linksInto(id, p.name); !wires.empty()) {
                    QStringList froms;  // card 38A: every link, in wiring order
                    for (const Link& l : wires) {
                        const NodeKind* fk = g.kindOf(l.from);
                        froms << qtr("from %1 · %2", fk ? m_editor->kindTitle(*fk) : QString(), NodeEditorWindow::nodeWord(l.out));
                    }
                    if (froms.size() > 1)
                        for (int w = 0; w < froms.size(); ++w) froms[w] = QStringLiteral("%1. %2").arg(w + 1).arg(froms[w]);
                    auto* from = new QLabel(froms.join(u'\n'), m_body);
                    from->setStyleSheet(QStringLiteral("color: #667;"));
                    form->addRow(label, from);
                    continue;
                }
                const Data d = g.inputData(id, p.name);
                const std::string name = p.name;
                const Type type = p.type;
                if (type == Type::Boolean && !p.wholeList) {
                    auto* box = new QCheckBox(m_body);
                    box->setObjectName(QString::fromStdString(name));
                    box->setChecked(!d.empty() && d[0].asBoolean() && *d[0].asBoolean());
                    connect(box, &QCheckBox::toggled, this, [this, id, name](bool on) {
                        m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(id, name, {Value::boolean(on)}); });
                    });
                    form->addRow(label, box);
                    continue;
                }
                QStringList parts;
                const int places = name == "Value" ? shownPlaces(g.node(id)) : -1;
                for (const Value& val : d)
                    if (val.type() != Type::Geometry) parts << shownText(val, places);
                if (p.multiline) {
                    auto* edit = new QPlainTextEdit(parts.join(QStringLiteral("\n")), m_body);
                    edit->setObjectName(QString::fromStdString(name));
                    edit->setFixedHeight(80);
                    edit->setPlaceholderText(name == "Options" ? qtr("One per line: Name=Value") : qtr("One input per line; {A} to {D} put in those inputs"));
                    auto* apply = new QPushButton(qtr("Apply"), m_body);
                    connect(apply, &QPushButton::clicked, this, [this, id, name, edit] {
                        m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(id, name, {Value::text(edit->toPlainText().toStdString())}); });
                    });
                    auto* box = new QWidget(m_body);
                    auto* bl = new QVBoxLayout(box);
                    bl->setContentsMargins(0, 0, 0, 0);
                    bl->addWidget(edit);
                    bl->addWidget(apply, 0, Qt::AlignRight);
                    // The user, 2026-12-07: what a command takes, listed under its Options and Steps.
                    if (!k->command.empty())
                        if (QWidget* help = commandInputHelper(m_editor, id, k->command, name, edit, box)) bl->addWidget(help);
                    form->addRow(label, box);
                    continue;
                }
                if (type == Type::Geometry) {
                    form->addRow(label, new QLabel(qtr("(link a node that gives geometry)"), m_body));
                    continue;
                }
                if (p.hasChoices()) {  // a list to pick from (Port::choices, card 65F: or choicesFrom)
                    auto* box = makeChoiceBox(portChoices(m_editor->graph(), id, p), parts.join(QStringLiteral("; ")), m_body);
                    box->setObjectName(QString::fromStdString(name));
                    auto apply = [this, id, name, type, box = QPointer<QComboBox>(box)] {
                        if (!box) return;  // the panel was made again meanwhile
                        Data values;
                        QString bad;
                        if (!readInputText(choiceValue(box), type, values, &bad)) return;
                        const Data now = m_editor->graph().inputData(id, name);
                        bool same = now.size() == values.size();
                        for (size_t i = 0; same && i < values.size(); ++i) same = toText(now[i]) == toText(values[i]);
                        if (!same) m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(id, name, values); });
                    };
                    connect(box, qOverload<int>(&QComboBox::activated), this, [apply](int) { QTimer::singleShot(0, apply); });
                    connect(box->lineEdit(), &QLineEdit::editingFinished, this, [apply] { QTimer::singleShot(0, apply); });
                    form->addRow(label, box);
                    continue;
                }
                auto* edit = new QLineEdit(parts.join(QStringLiteral("; ")), m_body);
                edit->setObjectName(QString::fromStdString(name));
                edit->setToolTip(qtr("%1. Several values: separate them with ';'.", NodeEditorWindow::nodeWord(typeName(type))));
                connect(edit, &QLineEdit::editingFinished, this, [this, id, name, type, edit] {
                    Data values;
                    QString bad;
                    if (!readInputText(edit->text(), type, values, &bad)) {
                        m_editor->say(qtr("\"%1\" is not a %2.", bad, NodeEditorWindow::nodeWord(typeName(type))));
                        return;
                    }
                    const Data now = m_editor->graph().inputData(id, name);
                    bool same = now.size() == values.size();
                    for (size_t i = 0; same && i < values.size(); ++i) same = toText(now[i]) == toText(values[i]);
                    if (!same) m_editor->edit(qtr("Set Value"), [&] { m_editor->graph().setValue(id, name, values); });
                });
                if (isFileInput(*k, name)) {  // a file's path: typed, or chosen in a dialog
                    auto* row = new QWidget(m_body);
                    auto* h = new QHBoxLayout(row);
                    h->setContentsMargins(0, 0, 0, 0);
                    h->addWidget(edit, 1);
                    auto* choose = new QPushButton(qtr("Choose..."), row);
                    choose->setObjectName(QStringLiteral("chooseFile"));
                    choose->setToolTip(qtr("Choose File..."));
                    choose->setAutoDefault(false);
                    connect(choose, &QPushButton::clicked, this, [ed = m_editor, id] { QTimer::singleShot(0, ed, [ed, id] { chooseNodeFile(ed, id); }); });
                    h->addWidget(choose);
                    form->addRow(label, row);
                    continue;
                }
                form->addRow(label, edit);
            }
        if (k && (k->key == "number" || k->key == "slider")) addNumberFormatRows(id, *n, form);

        addSubnetInspectorRows(m_editor, id, v, m_body);  // batch 23: a subnet's name and ports, a saved node's details
        addNodeInspectorExtras(m_editor, id, v, m_body);  // batch 22: script node, NodePlayer switches, Help
        v->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(qtr("Results")), m_body));
        m_results = new QLabel(m_body);
        m_results->setWordWrap(true);
        m_results->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_results->setObjectName(QStringLiteral("results"));
        v->addWidget(m_results);
        m_messages = new QLabel(m_body);
        m_messages->setWordWrap(true);
        v->addWidget(m_messages);
        v->addStretch();
    }
    if (!m_results || !k) return;
    // 2026-11-22, the user: a playing Live Solver made the panel jump up and down. Each frame the node is marked to run
    // again (dirty) and then computed: the "ms, runs" line went away and came back, and the results with it. While it
    // waits to run, the panel keeps what it showed.
    if (s && s->dirty && !m_results->text().isEmpty()) return;
    m_results->setText(treeResultsHtml(*k, s, shownPlaces(m_editor->graph().node(m_id))));  // branch by branch when there are several (batch 22 card C)
    QString msg;
    if (s && !s->error.empty()) msg = QStringLiteral("<span style='color:#c02020'>%1</span>").arg(QString::fromStdString(s->error).toHtmlEscaped());
    if (s)
        for (const std::string& w : s->warnings) msg += QStringLiteral("<br><span style='color:#a06000'>%1</span>").arg(QString::fromStdString(w).toHtmlEscaped());
    if (s)  // card N-G1: notes (a grafted input meeting a whole list), plain
        for (const std::string& w : s->notes) msg += QStringLiteral("<br><span style='color:#667'>%1</span>").arg(QString::fromStdString(w).toHtmlEscaped());
    if (s && !s->dirty) msg += QStringLiteral("<br><span style='color:#667'>%1</span>").arg(qtr("%1 ms, %2 runs", QString::number(s->ms, 'f', 2), s->runs));
    m_messages->setText(msg);
}

void NodeInspector::addNumberFormatRows(NodeId id, const Node& node, QFormLayout* form)
{
    const bool number = node.kind == "number";
    const std::string placesKey = number ? "number.decimals" : "slider.decimals";  // the slider's, as its right-click Decimals...
    const bool integer = number && node.prop("number.type") == "integer";
    if (number) {
        auto* type = new QComboBox(m_body);
        type->setObjectName(QStringLiteral("numberType"));
        type->addItem(qtr("Decimal"), QStringLiteral("decimal"));
        type->addItem(qtr("Integer"), QStringLiteral("integer"));
        type->setCurrentIndex(integer ? 1 : 0);
        type->setToolTip(qtr("Integer: the node gives whole numbers, and its field steps by whole numbers."));
        connect(type, qOverload<int>(&QComboBox::activated), this, [this, id, type](int) {
            const bool toInteger = type->currentData().toString() == u"integer";
            m_editor->edit(qtr("Number Type"), [&] {
                Graph& g = m_editor->graph();
                g.setProp(id, "number.type", toInteger ? "integer" : "");
                if (!toInteger) return;
                // The values typed so far become whole numbers too, so the field shows what comes out.
                Data d = g.inputData(id, "Value");
                bool changed = false;
                for (Value& v : d)
                    if (const double* x = v.asNumber(); x && std::round(*x) != *x) v = Value::number(std::round(*x)), changed = true;
                if (changed) g.setValue(id, "Value", d);
            });
        });
        form->addRow(qtr("Type"), type);
    }
    auto* places = new QSpinBox(m_body);
    places->setObjectName(QStringLiteral("decimals"));
    places->setRange(-1, 6);
    places->setSpecialValueText(qtr("As typed"));  // -1: no rounding
    const std::string now = node.prop(placesKey);
    places->setValue(now.empty() ? -1 : std::clamp(std::atoi(now.c_str()), 0, 6));
    places->setEnabled(!integer);
    places->setToolTip(qtr("Round the value to this many decimals (As typed: no rounding; 0: whole numbers)."));
    connect(places, qOverload<int>(&QSpinBox::valueChanged), this, [this, id, placesKey](int value) {
        const std::string want = value < 0 ? std::string() : std::to_string(value);

        if (m_editor->graph().node(id) && m_editor->graph().node(id)->prop(placesKey) != want)
            m_editor->edit(qtr("Decimal Places"), [&] { m_editor->graph().setProp(id, placesKey, want); });
    });
    form->addRow(qtr("Decimal places"), places);
}

// ---------------------------------------------------------------- drops from the node library


// Card 71E: an asset dragged from the Asset Library (its key, AssetLibraryPanel::mimeType()).
static const char* const kAssetMime = "application/x-sophicfire-asset";

void NodeCanvas::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasFormat(NodeLibraryList::mimeType()) || e->mimeData()->hasFormat(QLatin1String(kAssetMime))) e->acceptProposedAction();
    else QGraphicsView::dragEnterEvent(e);
}

void NodeCanvas::dragMoveEvent(QDragMoveEvent* e)
{
    if (e->mimeData()->hasFormat(NodeLibraryList::mimeType()) || e->mimeData()->hasFormat(QLatin1String(kAssetMime))) e->acceptProposedAction();
    else QGraphicsView::dragMoveEvent(e);
}

void NodeCanvas::dropEvent(QDropEvent* e)
{
    if (e->mimeData()->hasFormat(QLatin1String(kAssetMime))) {  // card 71E: a node group asset becomes a subnet node
        const QString key = QString::fromUtf8(e->mimeData()->data(QLatin1String(kAssetMime)));
        const QPointF at = mapToScene(e->position().toPoint()) - QPointF(NodeItem::kWidth / 2, 12);
        e->acceptProposedAction();
        const auto& lookup = NodeEditorWindow::assetLookup();
        const auto asset = lookup ? lookup(key) : std::nullopt;
        if (!asset || asset->kind != "node_group") {
            m_editor->say(qtr("Only node group assets become nodes; drop %1 on a viewport instead.", key));
            return;
        }
        QString why;
        if (!m_editor->addAssetNode(*asset, &at, &why)) m_editor->say(why);
        return;
    }
    if (!e->mimeData()->hasFormat(NodeLibraryList::mimeType())) {
        QGraphicsView::dropEvent(e);
        return;
    }
    const std::string kind = QString::fromUtf8(e->mimeData()->data(NodeLibraryList::mimeType())).toStdString();
    // The node's top-left a little up and left of the pointer, so the pointer lands on its title.
    const QPointF at = mapToScene(e->position().toPoint()) - QPointF(NodeItem::kWidth / 2, 12);
    e->acceptProposedAction();
    m_editor->placeNode(kind, &at);
}

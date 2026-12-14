// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40K (docs/commands/batch40_plan.md): watching a port's value. The watches (kept in the nodes' props), what a
// bubble says, the bubble itself, and the editor's side: watch / stop / move one (an undo step each), the list of every
// watch under the side panel (inside subnets too; a row goes to the port).
#include "NodeWatch.h"

#include <QFontMetricsF>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/nodes/Subnet.h"

using namespace dn::nodes;

namespace nodewatch {

namespace {
constexpr const char* kIn = "watch.in.";
constexpr const char* kOut = "watch.out.";
bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
}  // namespace

std::string key(bool input, const std::string& port) { return (input ? kIn : kOut) + port; }
bool isWatchKey(const std::string& k) { return startsWith(k, kIn) || startsWith(k, kOut); }

QPointF defaultOffset(bool input) { return input ? QPointF(-WatchItem::kWidth - 24, -16) : QPointF(24, -16); }

std::string offsetText(const QPointF& p)
{
    return QStringLiteral("%1,%2").arg(std::round(p.x() * 10) / 10).arg(std::round(p.y() * 10) / 10).toStdString();
}

QPointF readOffset(const std::string& text, bool input)
{
    const QStringList parts = QString::fromStdString(text).split(u',');
    bool okX = false, okY = false;
    const double x = parts.value(0).trimmed().toDouble(&okX), y = parts.value(1).trimmed().toDouble(&okY);
    if (parts.size() != 2 || !okX || !okY || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e5 || std::abs(y) > 1e5)
        return defaultOffset(input);
    return {x, y};
}

std::vector<Spec> of(const Graph& g, const Node& n)
{
    std::vector<Spec> out;
    const NodeKind* k = g.kindOf(n.id);
    if (!k) return out;
    for (auto it = n.props.lower_bound("watch."); it != n.props.end() && startsWith(it->first, "watch."); ++it) {
        Spec s;
        s.node = n.id;
        s.key = it->first;
        if (startsWith(it->first, kIn)) s.input = true, s.port = it->first.substr(std::char_traits<char>::length(kIn));
        else if (startsWith(it->first, kOut)) s.port = it->first.substr(std::char_traits<char>::length(kOut));
        else continue;
        s.index = s.input ? k->inputIndex(s.port) : k->outputIndex(s.port);
        if (s.index < 0) continue;  // the kind no longer has it (a script node's ports changed): kept, not shown
        s.offset = readOffset(it->second, s.input);
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<Spec> all(const Graph& g)
{
    std::vector<Spec> out;
    for (const Node& n : g.nodes()) {
        if (n.props.empty()) continue;
        for (Spec& s : of(g, n)) out.push_back(std::move(s));
    }
    return out;
}

int count(const Graph& g) { return int(all(g).size()); }

const Tree* treeAt(const Graph& g, NodeId id, bool input, const std::string& port, Tree& keep)
{
    const NodeKind* k = g.kindOf(id);
    if (!k) return nullptr;
    if (input) {
        if (k->inputIndex(port) < 0) return nullptr;
        // One link: its source's tree as computed (not copied); else the input's own tree.
        const std::vector<Link> wires = g.linksInto(id, port);
        if (wires.size() == 1) {
            const NodeKind* fk = g.kindOf(wires[0].from);
            const NodeState* fs = g.state(wires[0].from);
            const int o = fk ? fk->outputIndex(wires[0].out) : -1;
            if (fs && o >= 0 && size_t(o) < fs->trees.size()) return &fs->trees[size_t(o)];
            if (!fs || o < 0 || size_t(o) >= fs->outputs.size()) return nullptr;  // not computed yet
        }
        keep = g.inputTree(id, port);
        return &keep;
    }
    const int o = k->outputIndex(port);
    const NodeState* st = g.state(id);
    if (o < 0 || !st) return nullptr;
    if (size_t(o) < st->trees.size()) return &st->trees[size_t(o)];
    if (size_t(o) < st->outputs.size()) {
        keep = Tree::list(st->outputs[size_t(o)]);
        return &keep;
    }
    return nullptr;
}

namespace {
QString num(double x) { return QString::number(x, 'g', 4); }
}  // namespace

QString itemText(const Value& v)
{
    if (const auto* g = v.asGeometry(); g && *g) {
        const ON_BoundingBox b = (*g)->BoundingBox();
        QString t = QString::fromStdString(geometryKind(**g));
        if (b.IsValid()) {
            const ON_3dVector d = b.Diagonal();
            t += QStringLiteral(" %1 × %2 × %3").arg(num(d.x), num(d.y), num(d.z));
        }
        return t;
    }
    QString t = QString::fromStdString(toText(v));
    t.replace(u'\n', u' ');
    if (t.size() > 60) t = t.left(59) + u'…';
    return t;
}

Content content(const Graph& g, const Spec& s)
{
    Content c;
    const NodeKind* k = g.kindOf(s.node);
    if (!k || s.index < 0) return c;
    const Port& port = s.input ? k->inputs[size_t(s.index)] : k->outputs[size_t(s.index)];
    Type type = port.type;
    Tree keep;
    const Tree* t = treeAt(g, s.node, s.input, s.port, keep);
    const NodeState* st = g.state(s.node);
    if (!s.input && st && !st->error.empty()) c.failed = true;
    if (!t) {
        c.summary = c.failed ? qtr("Failed: %1", QString::fromStdString(st->error)) : qtr("Not computed yet");
    } else {
        c.computed = true;
        c.items = t->count();
        c.branches = t->branches.size();
        for (const Branch& b : t->branches) {
            const auto it = std::find_if(b.items.begin(), b.items.end(), [](const Value& v) { return !v.empty(); });
            if (it != b.items.end()) {
                type = it->type();
                break;
            }
        }
        if (c.items == 0) c.summary = c.branches > 1 ? qtr("Empty, %1 branches", int(c.branches)) : qtr("Empty");
        else if (c.branches <= 1) {
            c.summary = qtr("%1 items", int(c.items));
            const Data& d = t->branches.front().items;
            for (size_t i = 0; i < d.size() && i < 4; ++i) c.lines << itemText(d[i]);
            if (d.size() > 4) c.lines << qtr("… and %1 more", int(d.size() - 4));
        } else {
            c.summary = qtr("%1 items in %2 branches", int(c.items), int(c.branches));
            for (size_t b = 0; b < t->branches.size() && b < 3; ++b) {
                const Branch& br = t->branches[b];
                QStringList first;
                for (size_t i = 0; i < br.items.size() && i < 4; ++i) first << itemText(br.items[i]);
                c.lines << QStringLiteral("%1 (%2): %3%4")
                               .arg(QString::fromStdString(pathText(br.path)))
                               .arg(br.items.size())
                               .arg(first.join(QStringLiteral("; ")), br.items.size() > 4 ? QStringLiteral(" …") : QString());
            }
            if (t->branches.size() > 3) c.lines << qtr("… %1 more branches", int(t->branches.size() - 3));
        }
        if (c.failed) c.summary += QStringLiteral(" — ") + qtr("failed");
    }
    c.head = NodeEditorWindow::nodeWord(s.port) + QStringLiteral(" · ") + NodeEditorWindow::nodeWord(typeName(type));
    if (s.input) c.head += QStringLiteral(" (%1)").arg(qtr("input"));
    return c;
}

}  // namespace nodewatch

// ---------------------------------------------------------------- the bubble

WatchItem::WatchItem(NodeEditorWindow* editor, const nodewatch::Spec& spec) : m_editor(editor), m_spec(spec)
{
    setAcceptedMouseButtons(Qt::LeftButton);
    setZValue(5);  // over the nodes and links
    setContent({});
}

void WatchItem::setSpec(const nodewatch::Spec& s)
{
    if (m_dragging) {  // the one being dragged keeps where the mouse put it
        m_spec.index = s.index;
        return;
    }
    if (s.offset != m_spec.offset) prepareGeometryChange();
    m_spec = s;
    update();
}

void WatchItem::setContent(nodewatch::Content c)
{
    m_content = std::move(c);
    const double h = 8 + 16 + 14.0 * double(1 + m_content.lines.size()) + 4;
    if (h != m_height) {
        prepareGeometryChange();
        m_height = h;
    }
    update();
}

QColor WatchItem::colour() { return QColor(22, 138, 150); }

QRectF WatchItem::cardRect() const { return QRectF(m_spec.offset, QSizeF(kWidth, m_height)); }
QRectF WatchItem::closeRect() const
{
    const QRectF c = cardRect();
    return QRectF(c.right() - 20, c.top() + 4, 16, 16);
}

QRectF WatchItem::boundingRect() const { return cardRect().united(QRectF(-12, -12, 24, 24)).adjusted(-3, -3, 3, 3); }

bool WatchItem::dotOnly() const
{
    const QGraphicsView* v = scene() ? scene()->views().value(0) : nullptr;
    if (!v) return false;
    return nodeDetail(QStyleOptionGraphicsItem::levelOfDetailFromTransform(v->viewportTransform())) != NodeDetail::Full;
}

QPainterPath WatchItem::shape() const
{
    QPainterPath path;
    if (dotOnly()) path.addEllipse(QPointF(0, 0), 8, 8);
    else path.addRoundedRect(cardRect(), 6, 6);
    return path;
}

void WatchItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*)
{
    p->setRenderHint(QPainter::Antialiasing);
    const double lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
    const QColor c = colour();
    if (nodeDetail(lod) != NodeDetail::Full) {
        // Zoomed out (card 40H): a dot at the port, a few pixels across whatever the zoom.
        const double r = 4.5 / std::max(lod, 0.01);
        QPen ring(Qt::white, 1.5);
        ring.setCosmetic(true);
        p->setPen(ring);
        p->setBrush(m_content.failed ? QColor(200, 60, 60) : c);
        p->drawEllipse(QPointF(0, 0), r, r);
        return;
    }
    const QRectF card = cardRect();
    const QPointF near(std::clamp(0.0, card.left(), card.right()), std::clamp(0.0, card.top(), card.bottom()));
    QPen lead(c, 1.2, Qt::DashLine);
    lead.setCosmetic(true);
    p->setPen(lead);
    p->drawLine(QPointF(0, 0), near);
    p->setPen(Qt::NoPen);
    p->setBrush(c);
    p->drawEllipse(QPointF(0, 0), 3.2, 3.2);
    p->setPen(QPen(m_content.failed ? QColor(200, 60, 60) : c, 1.4));
    p->setBrush(QColor(251, 253, 252, 245));
    p->drawRoundedRect(card, 6, 6);
    QFont f = p->font();
    f.setPointSizeF(8.5);
    f.setBold(true);
    p->setFont(f);
    QFontMetricsF fm(f);
    p->setPen(c.darker(135));
    const double textW = card.width() - 16;
    p->drawText(QRectF(card.left() + 8, card.top() + 5, textW - 18, 16), Qt::AlignLeft | Qt::AlignVCenter,
                fm.elidedText(m_content.head, Qt::ElideRight, textW - 18));
    const QRectF x = closeRect();
    p->setPen(QPen(QColor(120, 124, 130), 1.3));
    p->drawLine(x.topLeft() + QPointF(4, 4), x.bottomRight() - QPointF(4, 4));
    p->drawLine(QPointF(x.right() - 4, x.top() + 4), QPointF(x.left() + 4, x.bottom() - 4));
    f.setBold(false);
    f.setPointSizeF(8);
    p->setFont(f);
    fm = QFontMetricsF(f);
    double y = card.top() + 22;
    p->setPen(m_content.failed ? QColor(190, 50, 50) : QColor(88, 94, 102));
    p->drawText(QRectF(card.left() + 8, y, textW, 14), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_content.summary, Qt::ElideRight, textW));
    y += 14;
    p->setPen(QColor(30, 34, 40));
    for (const QString& line : m_content.lines) {
        p->drawText(QRectF(card.left() + 8, y, textW, 14), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(line, Qt::ElideRight, textW));
        y += 14;
    }
}

void WatchItem::mousePressEvent(QGraphicsSceneMouseEvent* e)
{
    if (dotOnly() || e->button() != Qt::LeftButton) {
        e->ignore();
        return;
    }
    m_closing = closeRect().contains(e->pos());
    m_dragging = !m_closing;
    m_moved = false;
    m_pressScene = e->scenePos();
    m_pressOffset = m_spec.offset;
    e->accept();
}

void WatchItem::mouseMoveEvent(QGraphicsSceneMouseEvent* e)
{
    if (!m_dragging) return;
    const QPointF d = e->scenePos() - m_pressScene;
    if (!m_moved && std::hypot(d.x(), d.y()) < 3) return;
    m_moved = true;
    prepareGeometryChange();
    m_spec.offset = m_pressOffset + d;
    update();
}

void WatchItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* e)
{
    const nodewatch::Spec s = m_spec;
    NodeEditorWindow* ed = m_editor;
    if (m_closing && closeRect().contains(e->pos())) {
        // Later: taking the watch off removes this item.
        QTimer::singleShot(0, ed, [ed, s] { ed->setWatch(s.node, s.input, s.port, false); });
    } else if (m_dragging && m_moved) {
        QTimer::singleShot(0, ed, [ed, s] { ed->moveWatch(s.node, s.input, s.port, s.offset); });
    }
    m_closing = m_dragging = m_moved = false;
    e->accept();
}

// ---------------------------------------------------------------- the editor's side

bool NodeEditorWindow::watching(NodeId id, bool input, const std::string& port) const
{
    const Node* n = graph().node(id);
    return n && n->props.count(nodewatch::key(input, port));
}

int NodeEditorWindow::watchCount() const { return nodewatch::count(graph()); }

bool NodeEditorWindow::setWatch(NodeId id, bool input, const std::string& port, bool on, QString* why)
{
    auto fail = [&](const QString& w) {
        if (why) *why = w;
        return false;
    };
    const Graph& g = graph();
    const NodeKind* k = g.kindOf(id);
    if (!g.node(id) || !k) return fail(QStringLiteral("There is no node %1 in the graph shown.").arg(qint64(id)));
    if ((input ? k->inputIndex(port) : k->outputIndex(port)) < 0) {
        QStringList names;
        for (const Port& p : input ? k->inputs : k->outputs) names << QString::fromStdString(p.name);
        return fail(QStringLiteral("%1 (%2) has no %3 %4; its %3s: %5.")
                        .arg(QString::fromStdString(k->name), QString::number(qint64(id)), input ? QStringLiteral("input") : QStringLiteral("output"),
                             QString::fromStdString(port), names.join(QStringLiteral(", "))));
    }
    if (watching(id, input, port) == on) return true;
    if (viewReadOnly()) return fail(QStringLiteral("This is the inside of a saved node (My Nodes): it is not changed here."));
    if (on && watchCount() >= kMaxWatches) {
        say(qtr("At most %1 values are watched in a graph: stop watching one first.", kMaxWatches));
        return fail(QStringLiteral("At most %1 values are watched in a graph: stop watching one first (watch on=false).").arg(kMaxWatches));
    }
    const std::string key = nodewatch::key(input, port);
    const std::string value = on ? nodewatch::offsetText(nodewatch::defaultOffset(input)) : std::string();
    // A watch changes nothing that is computed: the node is not marked dirty.
    if (!edit(on ? qtr("Watch Value") : qtr("Stop Watching"), [&] { graph().setProp(id, key, value, false); }))
        return fail(QStringLiteral("The graph could not be changed now."));
    return true;
}

bool NodeEditorWindow::moveWatch(NodeId id, bool input, const std::string& port, const QPointF& offset)
{
    if (!watching(id, input, port)) return false;
    const std::string key = nodewatch::key(input, port), value = nodewatch::offsetText(offset);
    return edit(qtr("Move Watch"), [&] { graph().setProp(id, key, value, false); });
}

std::vector<NodeEditorWindow::WatchRow> NodeEditorWindow::watchList() const
{
    std::vector<WatchRow> rows;
    std::vector<NodeId> path;
    QStringList where;
    std::function<void(const Graph&)> rec = [&](const Graph& g) {
        for (const nodewatch::Spec& s : nodewatch::all(g)) {
            WatchRow r;
            r.path = path;
            r.where = where.join(QStringLiteral(" / "));
            r.id = s.node;
            r.input = s.input;
            r.port = s.port;
            r.shown = nodeShown(g, *g.node(s.node));
            rows.push_back(std::move(r));
        }
        if (path.size() > 32) return;
        for (const Node& n : g.nodes()) {
            // A subnet's inside is read only when its saved text has a watch in it.
            if (!isSubnetNode(n) || n.prop(kSubnetGraphProp).find("\"watch.") == std::string::npos) continue;
            Graph inner;
            if (!innerGraphOf(g, n.id, inner)) continue;
            path.push_back(n.id);
            where << nodeShown(g, n);
            rec(inner);
            path.pop_back();
            where.removeLast();
        }
    };
    rec(m_graph);
    return rows;
}

bool NodeEditorWindow::goToWatch(const WatchRow& r)
{
    if (!goToNode(r.path, r.id)) return false;
    if (const WatchItem* w = m_canvas->watchItem(r.id, nodewatch::key(r.input, r.port))) m_canvas->centerOn(w->pos());
    return true;
}

QWidget* NodeEditorWindow::makeWatchPanel()
{
    m_watchPanel = new QWidget(this);
    m_watchPanel->setObjectName(QStringLiteral("nodeWatchPanel"));
    auto* v = new QVBoxLayout(m_watchPanel);
    v->setContentsMargins(6, 4, 6, 4);
    v->setSpacing(3);
    auto* title = new QLabel(QStringLiteral("<b>%1</b>").arg(qtr("Watched Values")), m_watchPanel);
    title->setToolTip(qtr("Right-click a port, Watch This Value: a bubble beside it follows the value. Click a row to go there."));
    v->addWidget(title);
    m_watchList = new QListWidget(m_watchPanel);
    m_watchList->setObjectName(QStringLiteral("nodeWatchList"));
    v->addWidget(m_watchList, 1);
    connect(m_watchList, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        const int row = it ? it->data(Qt::UserRole).toInt() : -1;
        if (row >= 0 && size_t(row) < m_watchRows.size()) goToWatch(m_watchRows[size_t(row)]);
    });
    m_watchPanel->hide();  // shown once something is watched
    return m_watchPanel;
}

void NodeEditorWindow::refreshWatchList()
{
    if (!m_watchList) return;
    m_watchRows = watchList();
    m_watchList->clear();
    for (size_t i = 0; i < m_watchRows.size(); ++i) {
        const WatchRow& r = m_watchRows[i];
        QString text = QStringLiteral("%1 · %2").arg(r.shown, nodeWord(r.port));
        if (r.input) text += QStringLiteral(" (%1)").arg(qtr("input"));
        if (!r.where.isEmpty()) text += qtr(" — in %1", r.where);
        auto* it = new QListWidgetItem(text, m_watchList);
        it->setData(Qt::UserRole, int(i));
    }
    m_watchPanel->setVisible(!m_watchRows.empty());
}

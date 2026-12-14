// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK (docs/commands/node_point_pick.md): the Pick Points node's viewport pick mode. See NodePointPickUi.h.
#include "NodePointPickUi.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QKeyEvent>
#include <QLineF>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <set>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;
namespace pk = dn::nodes::pick;

namespace {

// Our own colours: candidates small pale rings with a dark rim, picks orange squares with a dark rim (they read on light
// and dark backgrounds); the box dashed.
const QColor kCandidate(235, 238, 242), kRim(43, 47, 54), kPicked(242, 122, 24);
constexpr double kTolerance = 8;   // pixels a click may be off a candidate or a curve
constexpr int kMostCandidatesDrawn = 50000;

bool finite(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }
ON_2dPoint on2(const QPointF& p) { return ON_2dPoint(p.x(), p.y()); }

}  // namespace

NodePointPickController::NodePointPickController(NodeEditorWindow* editor) : QObject(editor), m_editor(editor)
{
    setObjectName(QStringLiteral("nodePointPick"));
    if (editor) editor->pointPick = this;  // card NPICK-2: the canvas and the panel show Done / Cancel while picking
    connect(this, &NodePointPickController::modeChanged, this, [this] {
        if (!m_editor) return;
        if (m_editor->canvas()) m_editor->canvas()->viewport()->update();
        m_editor->selectionChanged();  // the panel's Done (N) / Pick in View
    });
}

void NodePointPickController::readInput()
{
    m_input = {};
    m_candidates.clear();
    if (!m_editor || !m_node || !m_editor->graph().node(m_node)) return;
    m_input = m_editor->graph().inputTree(m_node, pk::kInput);
    m_merge = pk::mergeDistance(m_editor->graph(), m_node, m_editor->model().absoluteTolerance());
    m_candidates = pk::candidates(m_input, m_merge);
}

bool NodePointPickController::start(NodeId id)
{
    if (!m_editor) return false;
    const Node* n = m_editor->graph().node(id);
    if (!n || n->kind != pk::kPickKind) {
        m_editor->say(qtr("Pick in View works on a Pick Points node."));
        return false;
    }
    if (active()) end(false);
    m_rightClickEnd = false;
    m_node = id;
    readInput();
    m_picks = m_before = pk::readPicks(n->prop(pk::kPicksProp));
    m_pressAt.reset();
    m_dragTo.reset();
    if (m_input.empty()) {
        // Card NPICK-2: which node gave nothing (the user, 12-07: a Cull Duplicates fed by an empty Pick Points).
        const Graph& g = m_editor->graph();
        if (const auto l = g.linkInto(id, pk::kInput)) {
            const Node* from = g.node(l->from);
            const NodeKind* fk = from ? g.kindOf(from->id) : nullptr;
            const QString who = from && !from->prop("name").empty() ? QString::fromStdString(from->prop("name")) : fk ? m_editor->kindTitle(*fk) : QString();
            m_editor->say(qtr("Pick Points: Geometry is empty: %1 gave 0 items. Pick or connect something there first (Esc to stop).", who));
        } else {
            m_editor->say(qtr("Pick Points: its Geometry input is empty. Connect points, curves, surfaces, meshes or SubDs to it first."));
        }
    }
    else
        m_editor->say(qtr("Pick points in a viewport: click to add (Shift too), Ctrl (Cmd) takes one off, drag a box; Enter, Space, right-click or Done when done, Esc cancels. %1 points to choose from.",
                          int(m_candidates.size())));
    emit changed();
    emit modeChanged();
    return true;
}

std::vector<ON_3dPoint> NodePointPickController::pickedPoints() const { return pk::resolve(m_picks, m_input, m_merge).points; }

bool NodePointPickController::press(const View&, const QPointF& at, Qt::KeyboardModifiers mods)
{
    if (!active()) return false;
    m_pressAt = at;
    m_dragTo.reset();
    m_pressMods = mods;
    m_boxView = m_mouseView;
    return true;
}

bool NodePointPickController::move(const View&, const QPointF& at, Qt::KeyboardModifiers)
{
    if (!active()) return false;
    if (!m_pressAt) return true;
    if (!m_dragTo && std::hypot(at.x() - m_pressAt->x(), at.y() - m_pressAt->y()) < 4) return true;
    m_dragTo = at;
    emit changed();
    return true;
}

bool NodePointPickController::release(const View& v, const QPointF& at, Qt::KeyboardModifiers mods)
{
    if (!active()) return false;
    if (!m_pressAt) return true;
    const QPointF from = *m_pressAt;
    const bool dragged = m_dragTo.has_value();
    m_pressAt.reset();
    m_dragTo.reset();
    m_boxView = nullptr;
    // The input may have been computed again since the mode started.
    readInput();
    const bool remove = (mods | m_pressMods) & (Qt::ControlModifier | Qt::MetaModifier);
    const auto points = pk::resolve(m_picks, m_input, m_merge).points;
    const std::vector<pk::Pick> had = m_picks;
    if (dragged) {
        const double x0 = std::min(from.x(), at.x()), x1 = std::max(from.x(), at.x()), y0 = std::min(from.y(), at.y()), y1 = std::max(from.y(), at.y());
        if (remove) {
            // Every pick whose point lies in the box.
            std::vector<pk::Pick> kept;
            for (size_t i = 0; i < m_picks.size(); ++i) {
                const ON_2dPoint s = i < points.size() ? v.project(points[i]) : ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
                const bool in = finite(s) && s.x >= x0 && s.x <= x1 && s.y >= y0 && s.y <= y1;
                if (!in) kept.push_back(m_picks[i]);
            }
            m_picks = std::move(kept);
        } else {
            for (const pk::Pick& p : pk::picksInRect(m_input, v.project, on2(from), on2(at), m_merge)) pk::addPick(m_picks, p);
        }
    } else if (remove) {
        // The pick nearest the cursor on screen.
        int best = -1;
        double bestD = kTolerance;
        for (size_t i = 0; i < points.size() && i < m_picks.size(); ++i) {
            const ON_2dPoint s = v.project(points[i]);
            if (!finite(s)) continue;
            const double d = s.DistanceTo(on2(at));
            if (d <= bestD) bestD = d, best = int(i);
        }
        if (best >= 0) m_picks.erase(m_picks.begin() + best);
    } else {
        pk::ScreenPick s;
        s.project = v.project;
        s.ray = v.ray ? v.ray(at) : ON_Line();
        s.cursor = on2(at);
        s.tolerance = kTolerance;
        if (auto p = pk::pickAt(m_input, s, m_merge)) pk::addPick(m_picks, *p);
    }
    if (m_editor) m_editor->say(qtr("%1 points picked (Enter, Space, right-click or Done when done; Esc cancels).", int(m_picks.size())));
    if (pk::writePicks(had) != pk::writePicks(m_picks)) writeLive();
    emit changed();
    emit modeChanged();
    return true;
}

void NodePointPickController::writeLive()
{
    if (!m_editor || !active()) return;
    const Node* n = m_editor->graph().node(m_node);
    if (!n || n->kind != pk::kPickKind) return;
    const std::string value = m_picks.empty() ? std::string() : pk::writePicks(m_picks);
    if (value == n->prop(pk::kPicksProp)) return;
    const NodeId id = m_node;
    m_editor->edit(QString(), [&] { m_editor->graph().setProp(id, pk::kPicksProp, value); });
}

std::optional<QRectF> NodePointPickController::box() const
{
    if (!m_pressAt || !m_dragTo) return std::nullopt;
    return QRectF(*m_pressAt, *m_dragTo).normalized();
}

void NodePointPickController::finish() { end(true); }
void NodePointPickController::cancel() { end(false); }

void NodePointPickController::end(bool kept)
{
    if (!active()) return;
    const NodeId id = m_node;
    m_node = 0;
    m_pressAt.reset();
    m_dragTo.reset();
    // The picks were written to the node as they were made (no undo step): put the old ones back, then (kept) the new
    // ones as one undo step.
    const std::string before = m_before.empty() ? std::string() : pk::writePicks(m_before);
    const std::string after = m_picks.empty() ? std::string() : pk::writePicks(m_picks);
    const Node* n = m_editor ? m_editor->graph().node(id) : nullptr;
    const bool pickNode = n && n->kind == pk::kPickKind;
    if (kept && m_editor) {
        if (pickNode && after != before) {
            m_editor->graph().setProp(id, pk::kPicksProp, before);
            m_editor->edit(qtr("Pick Points"), [&] { m_editor->graph().setProp(id, pk::kPicksProp, after); });
        }
        m_editor->say(qtr("Pick Points: %1 points kept.", int(m_picks.size())));
    } else if (m_editor) {
        if (pickNode && n->prop(pk::kPicksProp) != before) m_editor->edit(QString(), [&] { m_editor->graph().setProp(id, pk::kPicksProp, before); });
        m_editor->say(qtr("Pick Points cancelled: the picks are as they were."));
    }
    m_picks.clear();
    m_before.clear();
    m_candidates.clear();
    m_input = {};
    emit changed();
    emit modeChanged();
    emit ended(kept);
}

void NodePointPickController::paint(QPainter& p, const dn::Projector& project, const void* view) const
{
    if (!active()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // The candidates: small rings.
    p.setPen(QPen(kRim, 1.2));
    p.setBrush(kCandidate);
    int drawn = 0;
    for (const pk::Candidate& c : m_candidates) {
        if (++drawn > kMostCandidatesDrawn) break;
        const ON_2dPoint s = project(c.point);
        if (!finite(s)) continue;
        p.drawEllipse(QPointF(s.x, s.y), 3.2, 3.2);
    }
    // The picks: orange squares, numbered in order when there are not many.
    const auto pts = pk::resolve(m_picks, m_input, m_merge).points;
    QFont f = p.font();
    if (f.pointSizeF() > 0) f.setPointSizeF(std::max(7.5, f.pointSizeF() * 0.85));
    p.setFont(f);
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_2dPoint s = project(pts[i]);
        if (!finite(s)) continue;
        const QPointF q(s.x, s.y);
        p.setPen(QPen(kRim, 1.5));
        p.setBrush(kPicked);
        p.drawRect(QRectF(q - QPointF(5, 5), QSizeF(10, 10)));
        if (pts.size() <= 60) {
            p.setPen(kRim);
            p.drawText(q + QPointF(8, -6), QString::number(i + 1));
        }
    }
    // The box being dragged, in the view it is dragged in.
    if (const auto b = box(); b && (!view || !m_boxView || view == m_boxView)) {
        QPen pen(kRim, 1.2, Qt::DashLine);
        p.setPen(pen);
        p.setBrush(QColor(242, 122, 24, 30));
        p.drawRect(*b);
    }
    p.restore();
}

// ---- card NPICK-2: the keys and buttons that end it

NodePointPickFilter::NodePointPickFilter(NodePointPickController* c, std::function<bool(QObject*)> isView,
                                         std::function<NodePointPickController::View(QObject*)> viewOf)
    : QObject(c), m_c(c), m_isView(std::move(isView)), m_viewOf(std::move(viewOf))
{
    setObjectName(QStringLiteral("nodePointPickFilter"));
}

namespace {
// Space typed into a text field that holds text (a name being typed) stays a space.
bool typingText(QObject* o)
{
    if (auto* l = qobject_cast<QLineEdit*>(o)) return !l->text().isEmpty();
    return qobject_cast<QTextEdit*>(o) || qobject_cast<QPlainTextEdit*>(o) || qobject_cast<QAbstractSpinBox*>(o);
}
}  // namespace

bool NodePointPickFilter::eventFilter(QObject* o, QEvent* e)
{
    if (!m_c || !m_c->active()) return false;
    const QEvent::Type t = e->type();
    if (t == QEvent::KeyPress || t == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(e);
        const int key = k->key();
        // (The key reaches this filter first on its way to the window, before the focused widget: judge by that widget.)
        QObject* typedInto = QApplication::focusWidget() ? static_cast<QObject*>(QApplication::focusWidget()) : o;
        const bool space = key == Qt::Key_Space && (k->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier && !typingText(typedInto);
        if (key != Qt::Key_Escape && key != Qt::Key_Return && key != Qt::Key_Enter && !space) return false;
        if (t == QEvent::ShortcutOverride) {  // keep them from menus' and the command line's shortcuts while picking
            e->accept();
            return true;
        }
        if (k->isAutoRepeat()) return true;
        if (key == Qt::Key_Escape) m_c->cancel();
        else m_c->finish();
        return true;
    }
    if (t == QEvent::KeyRelease) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        return key == Qt::Key_Return || key == Qt::Key_Enter;
    }
    if (t != QEvent::MouseButtonPress && t != QEvent::MouseMove && t != QEvent::MouseButtonRelease && t != QEvent::MouseButtonDblClick)
        return false;
    if (!m_isView || !m_isView(o)) return false;
    auto* me = static_cast<QMouseEvent*>(e);
    const QPointF at = me->position();
    m_c->setMouseView(o);
    // The right button: a click (no drag) finishes; a drag turns the view as always. The event always goes on.
    if (t == QEvent::MouseButtonPress && me->button() == Qt::RightButton) {
        m_rightView = o;
        m_rightAt = at;
        m_rightMoved = false;
        return false;
    }
    if (t == QEvent::MouseMove && m_rightView == o && (me->buttons() & Qt::RightButton)) {
        if (QLineF(at, m_rightAt).length() > 4) m_rightMoved = true;
    }
    if (t == QEvent::MouseButtonRelease && me->button() == Qt::RightButton) {
        const bool click = m_rightView == o && !m_rightMoved && QLineF(at, m_rightAt).length() <= 4;
        m_rightView = nullptr;
        if (click && !(me->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier))) {
            m_c->setEndedByRightClick();
            m_c->finish();
        }
        return false;
    }
    if (t == QEvent::MouseButtonDblClick) return me->button() == Qt::LeftButton;
    const NodePointPickController::View v = m_viewOf ? m_viewOf(o) : NodePointPickController::View{};
    if (t == QEvent::MouseButtonPress) {
        if (me->button() != Qt::LeftButton) return false;  // the other buttons turn and pan the view as always
        m_leftView = o;
        return m_c->press(v, at, me->modifiers());
    }
    if (t == QEvent::MouseMove) {
        if (m_leftView && o == m_leftView && (me->buttons() & Qt::LeftButton)) return m_c->move(v, at, me->modifiers());
        return false;
    }
    if (me->button() == Qt::LeftButton && m_leftView && o == m_leftView) {
        m_leftView = nullptr;
        return m_c->release(v, at, me->modifiers());
    }
    return false;
}

// ---- the editor's side

void startNodePointPick(NodeEditorWindow* editor, NodeId id)
{
    if (!editor) return;
    if (editor->pointPickStarter) editor->pointPickStarter(id);
    else editor->say(qtr("Pick in View needs the viewports of the main window."));
}

bool hasPickButton(const std::string& kind, const std::string& input)
{
    return (kind == "phys.anchor" || kind == "phys.anchor.xyz") && input == "Point";
}

std::vector<PickSource> pointPickSources(NodeEditorWindow* editor, NodeId target, size_t limit)
{
    std::vector<std::pair<double, PickSource>> found;
    if (!editor) return {};
    const Graph& g = editor->graph();
    const Node* t = g.node(target);
    if (!t) return {};
    const std::set<NodeId> after = g.downstream(target);
    for (const Node& n : g.nodes()) {
        if (n.id == target || after.count(n.id) || n.kind == pk::kPickKind) continue;
        const NodeKind* k = g.kindOf(n.id);
        const NodeState* s = g.state(n.id);
        if (!k || !s) continue;
        for (size_t i = 0; i < k->outputs.size() && i < s->outputs.size(); ++i) {
            const Port& o = k->outputs[i];
            if (o.type != Type::Geometry && o.type != Type::Point && o.type != Type::Any) continue;
            if (s->outputs[i].empty()) continue;
            bool shape = false;
            for (const Value& v : s->outputs[i])
                if (v.asPoint() || v.asGeometry()) {
                    shape = true;
                    break;
                }
            if (!shape) continue;
            PickSource ps;
            ps.node = n.id;
            ps.out = o.name;
            ps.label = QStringLiteral("%1 · %2 (%3)").arg(editor->kindTitle(*k), NodeEditorWindow::nodeWord(o.name)).arg(int(s->outputs[i].size()));
            if (!n.prop("name").empty()) ps.label = QString::fromStdString(n.prop("name")) + QStringLiteral(" · ") + ps.label;
            found.push_back({std::hypot(n.x - t->x, n.y - t->y), ps});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<PickSource> out;
    for (size_t i = 0; i < found.size() && i < limit; ++i) out.push_back(found[i].second);
    return out;
}

NodeId insertPointPick(NodeEditorWindow* editor, NodeId target, const std::string& input, NodeId source, const std::string& out)
{
    if (!editor) return 0;
    Graph& g = editor->graph();
    const Node* t = g.node(target);
    if (!t) return 0;
    std::string from = out;
    if (!source) {
        const auto l = g.linkInto(target, input);
        if (!l) return 0;
        source = l->from;
        from = l->out;
    }
    NodeId made = 0;
    const double x = t->x - 230, y = t->y;
    editor->edit(qtr("Pick Points for %1", NodeEditorWindow::nodeWord(input)), [&] {
        made = g.add(pk::kPickKind, std::round(x), std::round(y));
        if (!made) return;
        g.connect(source, from, made, pk::kInput);
        g.connect(made, "Points", target, input);
    });
    if (made) {
        editor->selectNodes({made});
        startNodePointPick(editor, made);
    }
    return made;
}

void pickForInput(NodeEditorWindow* editor, NodeId target, const std::string& input, QWidget* menuParent, const QPoint& globalPos)
{
    if (!editor) return;
    const Graph& g = editor->graph();
    // Already fed by a Pick Points node: pick on it again.
    if (const auto l = g.linkInto(target, input))
        if (const Node* n = g.node(l->from); n && n->kind == pk::kPickKind) {
            editor->selectNodes({n->id});
            startNodePointPick(editor, n->id);
            return;
        }
    // Linked: the pick node goes between what feeds it and the input.
    if (g.linkInto(target, input)) {
        insertPointPick(editor, target, input, 0, {});
        return;
    }
    const auto sources = pointPickSources(editor, target);
    if (sources.empty()) {
        editor->say(qtr("Nothing to pick on: no node gives points or geometry yet."));
        return;
    }
    QMenu menu(menuParent);
    menu.setObjectName(QStringLiteral("pointPickSources"));
    menu.addSection(qtr("Pick points on"));
    for (const PickSource& s : sources) {
        QAction* a = menu.addAction(s.label);
        a->setData(QVariant::fromValue(qulonglong(s.node)));
        a->setProperty("out", QString::fromStdString(s.out));
    }
    if (QAction* chosen = menu.exec(globalPos))
        insertPointPick(editor, target, input, NodeId(chosen->data().toULongLong()), chosen->property("out").toString().toStdString());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): the special input nodes' widgets on the canvas, their right-click
// actions, and the evolutionary solver's window. Our own look: plain shapes in the editor's colours.
#include "NodeInputsUi.h"
#include "NodePhysicsUi.h"
#include "NodeWedgeWindow.h"  // card 44E
#include "ExploreUi.h"       // card 72C

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFormLayout>
#include <QGraphicsObject>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGraphicsSceneMouseEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <thread>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/SpecialInputs.h"

using namespace dn::nodes;
using namespace dn::nodes::special;

namespace {

std::function<const dn::Document*()>& modelSource()
{
    static std::function<const dn::Document*()> m;
    return m;
}

std::string propOf(NodeEditorWindow* ed, NodeId id, const char* key, const std::string& fallback = {})
{
    const Node* n = ed->graph().node(id);
    return n ? n->prop(key, fallback) : fallback;
}
void setProp(NodeEditorWindow* ed, const QString& undoName, NodeId id, const std::string& key, const std::string& value)
{
    ed->edit(undoName, [&] { ed->graph().setProp(id, key, value); });
}
// Something kept only while the program runs changed (a timer ticked, a button went down): computes again, no undo step.
void computeAgain(NodeEditorWindow* ed, NodeId id)
{
    ed->edit(QString(), [&] { ed->graph().markDirty(id); });
}
std::vector<double> numbers(const std::string& text)
{
    std::vector<double> out;
    for (const QString& p : QString::fromStdString(text).split(u',', Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = p.trimmed().toDouble(&ok);
        if (ok) out.push_back(v);
    }
    return out;
}
std::string numbersText(const std::vector<double>& v)
{
    QStringList parts;
    for (double d : v) parts << QString::number(d, 'g', 8);
    return parts.join(u',').toStdString();
}
QColor rgbColour(unsigned rgb) { return QColor(int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255)); }
unsigned colourRgb(const QColor& c) { return unsigned(c.red()) << 16 | unsigned(c.green()) << 8 | unsigned(c.blue()); }

// The gradient presets' and graph types' names, for tools/i18n (shown through qtr / nodeWord).
[[maybe_unused]] const char* const kPresetWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Traffic"), QT_TRANSLATE_NOOP("DNURBS", "Heat"),  QT_TRANSLATE_NOOP("DNURBS", "Greys"),
    QT_TRANSLATE_NOOP("DNURBS", "Ocean"),   QT_TRANSLATE_NOOP("DNURBS", "Earth"), QT_TRANSLATE_NOOP("DNURBS", "Spectrum"),
    QT_TRANSLATE_NOOP("DNURBS", "linear"),  QT_TRANSLATE_NOOP("DNURBS", "bezier"), QT_TRANSLATE_NOOP("DNURBS", "sine"),
    QT_TRANSLATE_NOOP("DNURBS", "parabola"), QT_TRANSLATE_NOOP("DNURBS", "gaussian"), QT_TRANSLATE_NOOP("DNURBS", "power"),
    QT_TRANSLATE_NOOP("DNURBS", "sigmoid"), QT_TRANSLATE_NOOP("DNURBS", "sqrt"), QT_TRANSLATE_NOOP("DNURBS", "conic"),
    QT_TRANSLATE_NOOP("DNURBS", "free"),
};

const QColor kInk(52, 58, 68), kSoft(140, 146, 156), kAccent(40, 120, 200), kPaper(250, 251, 253), kLine(196, 202, 210);

void drawButton(QPainter* p, const QRectF& r, const QString& text, bool down = false)
{
    p->setPen(QPen(kLine, 1));
    p->setBrush(down ? QColor(200, 216, 236) : QColor(236, 240, 246));
    p->drawRoundedRect(r, 4, 4);
    p->setPen(kInk);
    p->drawText(r, Qt::AlignCenter, text);
}

bool hasWidget(const std::string& kind)
{
    static const std::set<std::string> kinds = {"input.valuelist", "input.graphmapper", "input.gradient", "input.mdslider", "input.button",
                                                "input.colour",    "input.imagesampler", "input.timer",   "input.genepool", "input.dam",
                                                "input.timeline",  "solver.evolve",   "phys.live"};
    return kinds.count(kind) != 0;
}

// ---- the widget under a special input node

class InputWidget : public QGraphicsObject {
public:
    InputWidget(NodeEditorWindow* editor, NodeId id, std::string kind, QGraphicsItem* parent)
        : QGraphicsObject(parent), m_editor(editor), m_id(id), m_kind(std::move(kind))
    {
        setAcceptHoverEvents(true);
        setData(0, QStringLiteral("dn-input-widget"));
        relayout();
    }
    ~InputWidget() override
    {
        if (m_timer) m_timer->stop();
    }
    const std::string& kind() const { return m_kind; }
    NodeId id() const { return m_id; }
    double width() const { return NodeItem::kWidth; }

    void relayout()
    {
        double h = 30;
        if (m_kind == "input.valuelist") {
            const auto items = readListItems(propOf(m_editor, m_id, "valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
            h = propOf(m_editor, m_id, "valuelist.mode") == "check" ? 8 + 20 * double(std::min<size_t>(items.size(), 12)) : 28;
        } else if (m_kind == "input.graphmapper" || m_kind == "input.mdslider") h = 178;
        else if (m_kind == "input.gradient") h = 46;
        else if (m_kind == "input.imagesampler") h = 124;
        else if (m_kind == "input.genepool") h = 10 + rowH() * double(geneCount());
        else if (m_kind == "input.timeline") h = 40;
        else if (m_kind == "solver.evolve") h = 64;
        else if (m_kind == "phys.live") h = 52;
        if (h != m_h) {
            prepareGeometryChange();
            m_h = h;
        }
    }
    QRectF boundingRect() const override { return QRectF(-1, -1, width() + 2, m_h + 2); }

    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override
    {
        relayout();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(kLine, 1));
        p->setBrush(kPaper);
        p->drawRoundedRect(QRectF(0, 0, width(), m_h), 6, 6);
        if (nodeDetail(p) != NodeDetail::Full) return;  // card 40H: zoomed out, the paper only
        QFont f = QApplication::font();
        f.setPointSizeF(9);
        p->setFont(f);
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        if (m_kind == "input.valuelist") paintValueList(p, *n);
        else if (m_kind == "input.graphmapper") paintGraph(p, *n);
        else if (m_kind == "input.gradient") paintGradient(p, *n);
        else if (m_kind == "input.mdslider") paintPad(p, *n);
        else if (m_kind == "input.button") drawButton(p, QRectF(8, 4, width() - 16, m_h - 8), qtr("Press"), m_pressed);
        else if (m_kind == "input.colour") paintSwatch(p, *n);
        else if (m_kind == "input.imagesampler") paintImage(p, *n);
        else if (m_kind == "input.timer") paintTimer(p, *n);
        else if (m_kind == "input.genepool") paintGenes(p, *n);
        else if (m_kind == "input.dam") paintDam(p, *n);
        else if (m_kind == "input.timeline") paintTimeline(p, *n);
        else if (m_kind == "solver.evolve") paintSolver(p, *n);
        else if (m_kind == "phys.live") paintLive(p);
    }

    // The control channel's presses (and the mouse's).
    void pressButton(bool down)
    {
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        m_pressed = down;
        setCounter(liveKey(*n, "button"), down ? 1 : 0);
        computeAgain(m_editor, m_id);
        update();
    }
    void tick()
    {
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        const std::string key = liveKey(*n, "timer");
        setCounter(key, counter(key) + 1);
        computeAgain(m_editor, m_id);
        update();
    }
    void release()
    {
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        const std::string key = liveKey(*n, "dam") + ":release";
        setCounter(key, counter(key) + 1);
        computeAgain(m_editor, m_id);
        update();
    }
    void setPlaying(bool on)
    {
        if (on == playing()) return;
        if (!on) {
            m_timer->stop();
            update();
            return;
        }
        if (!m_timer) {
            m_timer = new QTimer(this);
            connect(m_timer, &QTimer::timeout, this, [this] { timerStep(); });
        }
        if (m_kind == "input.timer") {
            const Data d = m_editor->graph().inputData(m_id, "Interval");
            const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Integer);
            m_timer->start(int(std::clamp<long long>(v ? *v->asInteger() : 500, 20, 3600000)));
        } else m_timer->start(33);
        m_clock.start();
        update();
    }
    bool playing() const { return m_timer && m_timer->isActive(); }

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton) return QGraphicsObject::mousePressEvent(e);
        e->accept();
        const QPointF at = e->pos();
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        m_drag = -1;
        if (m_kind == "input.valuelist") return pressValueList(*n, at);
        if (m_kind == "input.button") return pressButton(true);
        if (m_kind == "input.colour") return chooseColour();
        if (m_kind == "input.imagesampler") return choosePicture();
        if (m_kind == "input.timer") return setPlaying(!playing());
        if (m_kind == "input.dam") return release();
        if (m_kind == "phys.live") {  // Play / Pause on the left half, Reset on the right
            if (liveButton(0).contains(at)) liveTogglePlay(m_editor, m_id);
            else if (liveButton(1).contains(at)) liveReset(m_editor, m_id);
            update();
            return;
        }
        if (m_kind == "solver.evolve") {
            showEvolveWindow(m_editor, m_id);
            return;
        }
        if (m_kind == "input.timeline" && QRectF(8, 8, 24, 24).contains(at)) return setPlaying(!playing());
        // Dragging: graph handles, gradient stops, the pad, gene bars, the timeline's playhead.
        m_startProps = n->props;
        m_moved = false;
        if (m_kind == "input.graphmapper") {
            const auto h = graphHandles(graphType(), graphParams());
            for (int i = 0; i < int(h.size()); ++i)
                if (QLineF(toGraph(h[size_t(i)].first, h[size_t(i)].second), at).length() < 8) m_drag = i;
            m_viewLo = m_lo, m_viewHi = m_hi;
        } else if (m_kind == "input.gradient") {
            auto stops = readStops(propOf(m_editor, m_id, "gradient.stops", gradientPresets()[0].second));
            for (int i = 0; i < int(stops.size()); ++i)
                if (std::abs(stopX(stops[size_t(i)].t) - at.x()) < 6 && at.y() > 24) m_drag = i;
            if (m_drag < 0 && barRect().contains(at)) {  // a new stop, in the colour the gradient has there
                const double t = std::clamp((at.x() - barRect().left()) / barRect().width(), 0.0, 1.0);
                stops.push_back({t, gradientAt(stops, t)});
                setProp(m_editor, qtr("Add Colour Stop"), m_id, "gradient.stops", stopsText(stops));
            }
        } else if (m_kind == "input.mdslider") {
            m_drag = 0;
            dragTo(at);
        } else if (m_kind == "input.genepool") {
            m_drag = std::clamp(int((at.y() - 5) / rowH()), 0, geneCount() - 1);
            dragTo(at);
        } else if (m_kind == "input.timeline") {
            m_drag = 0;
            dragTo(at);
        }
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent* e) override
    {
        if (m_drag < 0) return;
        m_moved = true;
        dragTo(e->pos());
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* e) override
    {
        if (m_kind == "input.button") {
            pressButton(false);
            return;
        }
        if (m_drag < 0) return;
        const int dragged = m_drag;
        m_drag = -1;
        // One drag is one undo step: back to where it started without a step, then to where it ended with one.
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        auto end = n->props;
        if (m_kind == "input.gradient" && e->pos().y() > m_h + 24) {  // pulled off: the stop goes (two stay at least)
            auto stops = readStops(end["gradient.stops"]);
            if (stops.size() > 2 && dragged < int(stops.size())) stops.erase(stops.begin() + dragged);
            end["gradient.stops"] = stopsText(stops);
        }
        // Card NODEGAP2: a free graph's point pulled off below the graph goes (two stay at least).
        if (m_kind == "input.graphmapper" && graphType() == "free" && e->pos().y() > graphRect().bottom() + 24)
            end["graph.params"] = paramsText(removeGraphPoint(readParams("free", end["graph.params"]), dragged));
        if (end == m_startProps) return;
        const auto start = m_startProps;
        m_editor->edit(QString(), [&] {
            for (const auto& [k, v] : start) m_editor->graph().setProp(m_id, k, v, false);
        });
        m_editor->edit(qtr("Change %1").arg(NodeEditorWindow::nodeWord(m_editor->graph().kindOf(m_id)->name)), [&] {
            for (const auto& [k, v] : end) m_editor->graph().setProp(m_id, k, v);
        });
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e) override
    {
        e->accept();
        // Card NODEGAP2: a double-click on a free graph puts a point there.
        if (m_kind == "input.graphmapper" && graphType() == "free" && graphRect().contains(e->pos())) {
            const QRectF r = graphRect();
            const double x = (e->pos().x() - r.left()) / r.width();
            const double y = m_lo + (r.bottom() - e->pos().y()) / r.height() * (m_hi - m_lo);
            setProp(m_editor, qtr("Add Graph Point"), m_id, "graph.params", paramsText(addGraphPoint(graphParams(), x, y)));
            return;
        }
        if (m_kind != "input.gradient") return;
        auto stops = readStops(propOf(m_editor, m_id, "gradient.stops", gradientPresets()[0].second));
        for (Stop& s : stops)
            if (std::abs(stopX(s.t) - e->pos().x()) < 6) {
                const QColor c = QColorDialog::getColor(rgbColour(s.rgb), nullptr, qtr("Colour Stop"));
                if (!c.isValid()) return;
                s.rgb = colourRgb(c);
                setProp(m_editor, qtr("Colour Stop"), m_id, "gradient.stops", stopsText(stops));
                return;
            }
    }

private:
    // ---- Live Solver: Play / Pause and Reset on the node, the progress line under them
    QRectF liveButton(int i) const
    {
        const double w = (width() - 24) / 2;
        return QRectF(8 + i * (w + 8), 4, w, 24);
    }
    void paintLive(QPainter* p)
    {
        if (!m_liveTimer) {  // the progress line keeps up while it plays
            m_liveTimer = new QTimer(this);
            connect(m_liveTimer, &QTimer::timeout, this, [this] { update(); });
            m_liveTimer->start(250);
        }
        const bool on = livePlayOn(m_editor, m_id);
        drawButton(p, liveButton(0), on ? qtr("Pause") : qtr("Play"), on);
        drawButton(p, liveButton(1), qtr("Reset"));
        p->setPen(kSoft);
        p->drawText(QRectF(8, 30, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
                    p->fontMetrics().elidedText(liveProgress(m_id), Qt::ElideRight, int(width() - 16)));
    }
    QTimer* m_liveTimer = nullptr;

    // ---- value list
    void paintValueList(QPainter* p, const Node& n)
    {
        const auto items = readListItems(n.prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
        const auto sel = readSelection(n.prop("valuelist.selected", "0"), items.size());
        const std::string mode = n.prop("valuelist.mode", "dropdown");
        if (mode == "check") {
            for (size_t i = 0; i < items.size() && i < 12; ++i) {
                const QRectF r(8, 4 + 20 * double(i), width() - 16, 20);
                const bool on = std::find(sel.begin(), sel.end(), int(i)) != sel.end();
                p->setPen(QPen(kSoft, 1));
                p->setBrush(on ? kAccent : Qt::white);
                p->drawRoundedRect(QRectF(r.left() + 2, r.center().y() - 6, 12, 12), 2, 2);
                p->setPen(kInk);
                p->drawText(r.adjusted(20, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString(items[i].name));
            }
            return;
        }
        const QRectF r(8, 4, width() - 16, 20);
        p->setPen(QPen(kLine, 1));
        p->setBrush(Qt::white);
        p->drawRoundedRect(r, 4, 4);
        p->setPen(kInk);
        const QString shown = items.empty() ? qtr("(no values)") : QString::fromStdString(items[size_t(sel[0])].name);
        p->drawText(r.adjusted(8, 0, -20, 0), Qt::AlignVCenter | Qt::AlignLeft, shown);
        QPainterPath arrow;  // a small triangle: it opens / cycles
        const QPointF c(r.right() - 11, r.center().y());
        if (mode == "cycle") {
            arrow.moveTo(c + QPointF(-4, -4));
            arrow.lineTo(c + QPointF(4, 0));
            arrow.lineTo(c + QPointF(-4, 4));
        } else {
            arrow.moveTo(c + QPointF(-4, -2));
            arrow.lineTo(c + QPointF(4, -2));
            arrow.lineTo(c + QPointF(0, 3));
        }
        arrow.closeSubpath();
        p->fillPath(arrow, kSoft);
    }
    void pressValueList(const Node& n, const QPointF& at)
    {
        const auto items = readListItems(n.prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
        if (items.empty()) return;
        auto sel = readSelection(n.prop("valuelist.selected", "0"), items.size());
        const std::string mode = n.prop("valuelist.mode", "dropdown");
        if (mode == "check") {
            const int i = int((at.y() - 4) / 20);
            if (i < 0 || i >= int(items.size())) return;
            auto it = std::find(sel.begin(), sel.end(), i);
            if (it != sel.end() && sel.size() > 1) sel.erase(it);
            else if (it == sel.end()) sel.push_back(i);
            std::sort(sel.begin(), sel.end());
            QStringList s;
            for (int v : sel) s << QString::number(v);
            return setProp(m_editor, qtr("Choose Value"), m_id, "valuelist.selected", s.join(u',').toStdString());
        }
        if (mode == "cycle") return setProp(m_editor, qtr("Choose Value"), m_id, "valuelist.selected", std::to_string((sel[0] + 1) % int(items.size())));
        QMenu menu;
        for (size_t i = 0; i < items.size(); ++i) {
            QAction* a = menu.addAction(QString::fromStdString(items[i].name));
            a->setCheckable(true);
            a->setChecked(int(i) == sel[0]);
            a->setData(int(i));
        }
        QGraphicsView* view = scene() && !scene()->views().isEmpty() ? scene()->views().first() : nullptr;
        const QPoint global = view ? view->viewport()->mapToGlobal(view->mapFromScene(mapToScene(QPointF(8, 26)))) : QCursor::pos();
        if (QAction* a = menu.exec(global)) setProp(m_editor, qtr("Choose Value"), m_id, "valuelist.selected", std::to_string(a->data().toInt()));
    }

    // ---- graph mapper
    std::string graphType() const { return propOf(m_editor, m_id, "graph.type", "bezier"); }
    std::vector<double> graphParams() const { return readParams(graphType(), propOf(m_editor, m_id, "graph.params")); }
    QRectF graphRect() const { return QRectF(20, 12, 150, 150); }
    QPointF toGraph(double x, double y) const
    {
        const QRectF r = graphRect();
        const double t = m_hi > m_lo ? (y - m_lo) / (m_hi - m_lo) : 0;
        return {r.left() + x * r.width(), r.bottom() - t * r.height()};
    }
    void paintGraph(QPainter* p, const Node& n)
    {
        const std::string type = graphType();
        const auto params = graphParams();
        if (m_drag < 0) {  // the view's height range: 0..1, widened to the curve
            m_lo = 0, m_hi = 1;
            for (int i = 0; i <= 60; ++i) {
                const double y = graphValue(type, params, i / 60.0);
                if (std::isfinite(y)) m_lo = std::min(m_lo, y), m_hi = std::max(m_hi, y);
            }
            for (const auto& h : graphHandles(type, params)) m_lo = std::min(m_lo, h.second), m_hi = std::max(m_hi, h.second);
        } else m_lo = m_viewLo, m_hi = m_viewHi;
        const QRectF r = graphRect();
        p->setPen(QPen(QColor(226, 230, 236), 1));
        for (int i = 1; i < 4; ++i) {
            p->drawLine(QPointF(r.left() + r.width() * i / 4, r.top()), QPointF(r.left() + r.width() * i / 4, r.bottom()));
            p->drawLine(QPointF(r.left(), r.top() + r.height() * i / 4), QPointF(r.right(), r.top() + r.height() * i / 4));
        }
        p->setPen(QPen(kLine, 1));
        p->setBrush(Qt::NoBrush);
        p->drawRect(r);
        QPainterPath curve;
        for (int i = 0; i <= 120; ++i) {
            const double x = i / 120.0, y = graphValue(type, params, x);
            const QPointF q = toGraph(x, std::isfinite(y) ? y : 0);
            if (i == 0) curve.moveTo(q);
            else curve.lineTo(q);
        }
        p->setPen(QPen(kAccent, 1.8));
        p->drawPath(curve);
        // The values going through (from the Values input) as dots on the curve.
        std::vector<double> dom = numbers(n.prop("graph.domain", "0,1,0,1"));
        if (dom.size() < 4) dom = {0, 1, 0, 1};
        const Data in = m_editor->graph().inputData(m_id, "Values");
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(230, 120, 30));
        for (size_t i = 0; i < in.size() && i < 400; ++i)
            if (const auto v = convert(in[i], Type::Number); v && dom[1] != dom[0]) {
                const double x = std::clamp((*v->asNumber() - dom[0]) / (dom[1] - dom[0]), 0.0, 1.0);
                p->drawEllipse(toGraph(x, graphValue(type, params, x)), 2.2, 2.2);
            }
        p->setPen(QPen(kInk, 1));
        p->setBrush(Qt::white);
        for (const auto& h : graphHandles(type, params)) p->drawRect(QRectF(toGraph(h.first, h.second) - QPointF(3.5, 3.5), QSizeF(7, 7)));
        p->setPen(kSoft);
        p->drawText(QRectF(r.left(), r.bottom() + 1, r.width(), 10), Qt::AlignCenter, NodeEditorWindow::nodeWord(type));
    }

    // ---- gradient
    QRectF barRect() const { return QRectF(10, 6, width() - 20, 18); }
    double stopX(double t) const { return barRect().left() + t * barRect().width(); }
    void paintGradient(QPainter* p, const Node& n)
    {
        const auto stops = readStops(n.prop("gradient.stops", gradientPresets()[0].second));
        QLinearGradient lg(barRect().topLeft(), barRect().topRight());
        for (const Stop& s : stops) lg.setColorAt(s.t, rgbColour(s.rgb));
        p->setPen(QPen(kLine, 1));
        p->setBrush(lg);
        p->drawRect(barRect());
        for (const Stop& s : stops) {
            QPainterPath tri;
            const double x = stopX(s.t);
            tri.moveTo(x, 26);
            tri.lineTo(x - 5, 36);
            tri.lineTo(x + 5, 36);
            tri.closeSubpath();
            p->setPen(QPen(kInk, 1));
            p->setBrush(rgbColour(s.rgb));
            p->drawPath(tri);
        }
        // The parameters going through, as ticks above the bar.
        const Data lo = m_editor->graph().inputData(m_id, "Lower"), hi = m_editor->graph().inputData(m_id, "Upper");
        const Data t = m_editor->graph().inputData(m_id, "Parameter");
        const auto l = lo.empty() ? std::nullopt : convert(lo[0], Type::Number), h = hi.empty() ? std::nullopt : convert(hi[0], Type::Number);
        const double a = l ? *l->asNumber() : 0, b = h ? *h->asNumber() : 1;
        p->setPen(QPen(kInk, 1));
        for (size_t i = 0; i < t.size() && i < 400 && b != a; ++i)
            if (const auto v = convert(t[i], Type::Number)) {
                const double x = stopX(std::clamp((*v->asNumber() - a) / (b - a), 0.0, 1.0));
                p->drawLine(QPointF(x, 2), QPointF(x, 6));
            }
    }

    // ---- MD slider
    QRectF padRect() const { return QRectF(20, 8, 150, 150); }
    void paintPad(QPainter* p, const Node& n)
    {
        std::vector<double> v = numbers(n.prop("md.value", "0.5,0.5"));
        v.resize(2, 0.5);
        const QRectF r = padRect();
        p->setPen(QPen(kLine, 1));
        p->setBrush(Qt::white);
        p->drawRect(r);
        const QPointF at(r.left() + v[0] * r.width(), r.bottom() - v[1] * r.height());
        p->setPen(QPen(QColor(210, 216, 224), 1, Qt::DashLine));
        p->drawLine(QPointF(at.x(), r.top()), QPointF(at.x(), r.bottom()));
        p->drawLine(QPointF(r.left(), at.y()), QPointF(r.right(), at.y()));
        p->setPen(QPen(kInk, 1));
        p->setBrush(kAccent);
        p->drawEllipse(at, 5, 5);
        const NodeState* s = m_editor->graph().state(m_id);
        if (s && s->outputs.size() > 2 && !s->outputs[1].empty() && !s->outputs[2].empty()) {
            p->setPen(kSoft);
            p->drawText(QRectF(r.left(), r.bottom() + 1, r.width(), 10), Qt::AlignCenter,
                        QStringLiteral("%1, %2").arg(QString::fromStdString(toText(s->outputs[1][0])), QString::fromStdString(toText(s->outputs[2][0]))));
        }
    }

    // ---- colour swatch
    void paintSwatch(QPainter* p, const Node& n)
    {
        const auto c = dn::nodes::model::readColour(n.prop("colour.value", "#2080e0"));
        p->setPen(QPen(kLine, 1));
        p->setBrush(c ? QColor(c->Red(), c->Green(), c->Blue()) : QColor(Qt::gray));
        p->drawRoundedRect(QRectF(8, 4, width() - 16, m_h - 8), 4, 4);
    }
    void chooseColour()
    {
        const auto c = dn::nodes::model::readColour(propOf(m_editor, m_id, "colour.value", "#2080e0"));
        const QColor got = QColorDialog::getColor(c ? QColor(c->Red(), c->Green(), c->Blue()) : QColor(32, 128, 224), nullptr, qtr("Colour Swatch"));
        if (got.isValid()) setProp(m_editor, qtr("Choose Colour"), m_id, "colour.value", got.name().toStdString());
    }

    // ---- image sampler
    void paintImage(QPainter* p, const Node&)
    {
        const Data file = m_editor->graph().inputData(m_id, "File");
        const std::string path = file.empty() ? std::string() : toText(file[0]);
        const QRectF r(8, 4, width() - 16, m_h - 8);
        if (path.empty()) {
            drawButton(p, r, qtr("Choose Picture..."));
            return;
        }
        if (path != m_imagePath) {
            m_imagePath = path;
            std::string why;
            const auto img = loadImage(path, why);
            m_image = img ? QImage(reinterpret_cast<const uchar*>(img->argb.data()), img->width, img->height, QImage::Format_ARGB32).copy() : QImage();
        }
        if (m_image.isNull()) {
            p->setPen(QColor(190, 60, 50));
            p->drawText(r, Qt::AlignCenter | Qt::TextWordWrap, qtr("Cannot read the picture %1.", QString::fromStdString(path)));
            return;
        }
        const QSizeF s = QSizeF(m_image.size()).scaled(r.size(), Qt::KeepAspectRatio);
        const QRectF ir(r.center() - QPointF(s.width() / 2, s.height() / 2), s);
        p->drawImage(ir, m_image);
        const Data uv = m_editor->graph().inputData(m_id, "UV");
        p->setPen(QPen(Qt::white, 1));
        p->setBrush(Qt::NoBrush);
        for (size_t i = 0; i < uv.size() && i < 400; ++i)
            if (const auto q = convert(uv[i], Type::Point)) {
                const ON_3dPoint pt = *q->asPoint();
                p->drawEllipse(QPointF(ir.left() + (pt.x - std::floor(pt.x)) * ir.width(), ir.bottom() - (pt.y - std::floor(pt.y)) * ir.height()), 2.5, 2.5);
            }
    }
    void choosePicture()
    {
        const QString f = QFileDialog::getOpenFileName(nullptr, qtr("Choose Picture"), QString(), qtr("Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff *.ppm)"));
        if (f.isEmpty()) return;
        m_editor->edit(qtr("Choose Picture"), [&] { m_editor->graph().setValue(m_id, "File", {Value::text(f.toStdString())}); });
    }

    // ---- timer and timeline
    void timerStep()
    {
        if (m_kind == "input.timer") {
            if (!m_editor->computing()) tick();  // never pile up ticks while the last one computes
            return;
        }
        if (m_kind == "input.timeline") {
            const double seconds = std::max(0.2, std::strtod(propOf(m_editor, m_id, "timeline.seconds", "4").c_str(), nullptr));
            double t = std::strtod(propOf(m_editor, m_id, "timeline.t", "0").c_str(), nullptr) + double(m_clock.restart()) / 1000.0 / seconds;
            if (t > 1) t = 0;  // loops
            if (!m_editor->computing()) m_editor->edit(QString(), [&] { m_editor->graph().setProp(m_id, "timeline.t", QString::number(t, 'g', 6).toStdString()); });
            update();
        }
    }
    void paintTimer(QPainter* p, const Node& n)
    {
        drawButton(p, QRectF(8, 4, 26, m_h - 8), playing() ? QStringLiteral("❚❚") : QStringLiteral("▶"), playing());
        const Data d = m_editor->graph().inputData(m_id, "Interval");
        const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Integer);
        p->setPen(kInk);
        p->drawText(QRectF(40, 0, width() - 46, m_h), Qt::AlignVCenter | Qt::AlignLeft,
                    qtr("Tick %1 · every %2 ms", int(counter(liveKey(n, "timer"))), int(v ? *v->asInteger() : 500)) + (playing() ? QString() : qtr(" (paused)")));
    }
    QRectF timeBar() const { return QRectF(40, 14, width() - 50, 10); }
    void paintTimeline(QPainter* p, const Node& n)
    {
        drawButton(p, QRectF(8, 8, 24, 24), playing() ? QStringLiteral("❚❚") : QStringLiteral("▶"), playing());
        const QRectF bar = timeBar();
        p->setPen(QPen(kLine, 1));
        p->setBrush(QColor(232, 236, 242));
        p->drawRoundedRect(bar, 4, 4);
        p->setBrush(QColor(230, 160, 40));
        for (const auto& [t, v] : readKeys(n.prop("timeline.keys", "0:0;1:10"))) {
            QPainterPath dia;
            const QPointF c(bar.left() + t * bar.width(), bar.center().y());
            dia.moveTo(c + QPointF(0, -5));
            dia.lineTo(c + QPointF(4, 0));
            dia.lineTo(c + QPointF(0, 5));
            dia.lineTo(c + QPointF(-4, 0));
            dia.closeSubpath();
            p->drawPath(dia);
        }
        const double t = std::clamp(std::strtod(n.prop("timeline.t", "0").c_str(), nullptr), 0.0, 1.0);
        const double x = bar.left() + t * bar.width();
        p->setPen(QPen(kAccent, 2));
        p->drawLine(QPointF(x, bar.top() - 6), QPointF(x, bar.bottom() + 6));
        p->setPen(kSoft);
        p->drawText(QRectF(bar.left(), bar.bottom() + 2, bar.width(), 12), Qt::AlignCenter, QStringLiteral("t = %1").arg(t, 0, 'f', 3));
    }

    // ---- gene pool
    int geneCount() const { return std::clamp(std::atoi(propOf(m_editor, m_id, "genes.count", "5").c_str()), 1, 1000); }
    double rowH() const { return std::clamp(240.0 / geneCount(), 3.0, 16.0); }
    void paintGenes(QPainter* p, const Node& n)
    {
        const int count = geneCount();
        const double lo = std::strtod(n.prop("genes.min", "0").c_str(), nullptr), hi = std::strtod(n.prop("genes.max", "1").c_str(), nullptr);
        std::vector<double> v = numbers(n.prop("genes.values"));
        v.resize(size_t(count), (lo + hi) / 2);
        const double rh = rowH();
        for (int i = 0; i < count; ++i) {
            const QRectF r(8, 5 + rh * i + 1, width() - 16, std::max(2.0, rh - 2));
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(232, 236, 242));
            p->drawRect(r);
            const double f = hi > lo ? std::clamp((v[size_t(i)] - lo) / (hi - lo), 0.0, 1.0) : 0;
            p->setBrush(QColor(90, 150, 210));
            p->drawRect(QRectF(r.left(), r.top(), r.width() * f, r.height()));
            if (rh >= 12) {
                p->setPen(kInk);
                p->drawText(r.adjusted(4, -1, -4, 1), Qt::AlignVCenter | Qt::AlignRight, QString::number(v[size_t(i)], 'g', 4));
            }
        }
    }

    // ---- data dam
    void paintDam(QPainter* p, const Node& n)
    {
        const NodeState* s = m_editor->graph().state(m_id);
        const bool waiting = s && s->outputs.size() > 1 && !s->outputs[1].empty() && s->outputs[1][0].asBoolean() && *s->outputs[1][0].asBoolean();
        drawButton(p, QRectF(8, 4, 80, m_h - 8), qtr("Release"));
        p->setPen(Qt::NoPen);
        p->setBrush(waiting ? QColor(230, 150, 30) : QColor(60, 170, 90));
        p->drawEllipse(QPointF(100, m_h / 2), 5, 5);
        const int delay = std::atoi(n.prop("dam.delay", "0").c_str());
        p->setPen(kInk);
        p->drawText(QRectF(110, 0, width() - 114, m_h), Qt::AlignVCenter | Qt::AlignLeft,
                    waiting ? (delay > 0 ? qtr("Waiting %1 ms", delay) : qtr("Waiting")) : qtr("Let through"));
        // A delay lets the new data through by itself.
        if (waiting && delay > 0 && !m_releasePending) {
            m_releasePending = true;
            QTimer::singleShot(delay, this, [this] {
                m_releasePending = false;
                release();
            });
        }
    }

    // ---- solver
    void paintSolver(QPainter* p, const Node& n)
    {
        drawButton(p, QRectF(8, 4, 70, 22), qtr("Solve..."));
        const auto r = evolve::recordFromProps(n);
        p->setPen(kInk);
        p->drawText(QRectF(84, 4, width() - 88, 22), Qt::AlignVCenter | Qt::AlignLeft,
                    r.top.empty() ? qtr("Not solved yet") : qtr("Best %1", QString::number(r.top[0].fitness, 'g', 6)));
        if (r.best.size() < 2) return;
        const QRectF c(8, 30, width() - 16, m_h - 36);
        double lo = *std::min_element(r.best.begin(), r.best.end()), hi = *std::max_element(r.best.begin(), r.best.end());
        if (hi <= lo) hi = lo + 1;
        QPainterPath path;
        for (size_t i = 0; i < r.best.size(); ++i) {
            const QPointF q(c.left() + c.width() * double(i) / double(r.best.size() - 1), c.bottom() - (r.best[i] - lo) / (hi - lo) * c.height());
            if (i == 0) path.moveTo(q);
            else path.lineTo(q);
        }
        p->setPen(QPen(QColor(40, 150, 90), 1.5));
        p->setBrush(Qt::NoBrush);
        p->drawPath(path);
    }

    // ---- dragging
    void dragTo(const QPointF& at)
    {
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        std::string key, value;
        if (m_kind == "input.graphmapper") {
            if (m_drag < 0) return;
            const QRectF r = graphRect();
            const double x = (at.x() - r.left()) / r.width();
            const double y = m_viewLo + (r.bottom() - at.y()) / r.height() * (m_viewHi - m_viewLo);
            key = "graph.params";
            value = paramsText(dragGraphHandle(graphType(), graphParams(), m_drag, x, y));
        } else if (m_kind == "input.gradient") {
            auto stops = readStops(n->prop("gradient.stops", gradientPresets()[0].second));
            if (m_drag < 0 || m_drag >= int(stops.size())) return;
            // Keep the dragged stop's place in the list: move it, then sort only when let go.
            stops[size_t(m_drag)].t = std::clamp((at.x() - barRect().left()) / barRect().width(), 0.0, 1.0);
            const Stop moved = stops[size_t(m_drag)];
            std::stable_sort(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) { return a.t < b.t; });
            for (int i = 0; i < int(stops.size()); ++i)
                if (stops[size_t(i)].t == moved.t && stops[size_t(i)].rgb == moved.rgb) m_drag = i;
            key = "gradient.stops";
            value = stopsText(stops);
        } else if (m_kind == "input.mdslider") {
            const QRectF r = padRect();
            const double x = std::clamp((at.x() - r.left()) / r.width(), 0.0, 1.0), y = std::clamp((r.bottom() - at.y()) / r.height(), 0.0, 1.0);
            key = "md.value";
            value = numbersText({x, y});
        } else if (m_kind == "input.genepool") {
            const int count = geneCount();
            const double lo = std::strtod(n->prop("genes.min", "0").c_str(), nullptr), hi = std::strtod(n->prop("genes.max", "1").c_str(), nullptr);
            const int dec = std::atoi(n->prop("genes.decimals", "2").c_str());
            std::vector<double> v = numbers(n->prop("genes.values"));
            v.resize(size_t(count), (lo + hi) / 2);
            double g = lo + std::clamp((at.x() - 8) / (width() - 16), 0.0, 1.0) * (hi - lo);
            const double f = std::pow(10.0, std::clamp(dec, 0, 8));
            g = std::round(g * f) / f;
            v[size_t(std::clamp(m_drag, 0, count - 1))] = g;
            key = "genes.values";
            value = numbersText(v);
        } else if (m_kind == "input.timeline") {
            const QRectF bar = timeBar();
            key = "timeline.t";
            value = QString::number(std::clamp((at.x() - bar.left()) / bar.width(), 0.0, 1.0), 'g', 6).toStdString();
        }
        if (key.empty() || n->prop(key) == value) return;
        m_editor->edit(QString(), [&] { m_editor->graph().setProp(m_id, key, value); });
        update();
    }

    NodeEditorWindow* m_editor;
    NodeId m_id;
    std::string m_kind;
    double m_h = 30;
    int m_drag = -1;
    bool m_moved = false, m_pressed = false, m_releasePending = false;
    std::map<std::string, std::string> m_startProps;
    double m_lo = 0, m_hi = 1, m_viewLo = 0, m_viewHi = 1;
    QTimer* m_timer = nullptr;
    QElapsedTimer m_clock;
    std::string m_imagePath;
    QImage m_image;
};

InputWidget* widgetOf(QGraphicsItem* item)
{
    for (QGraphicsItem* c : item->childItems())
        if (c->data(0).toString() == QLatin1String("dn-input-widget")) return static_cast<InputWidget*>(c);
    return nullptr;
}

InputWidget* widgetFor(NodeEditorWindow* ed, NodeId id)
{
    NodeItem* it = ed->canvas() ? ed->canvas()->item(id) : nullptr;
    return it ? widgetOf(it) : nullptr;
}

// ---- slider animation (a slider's right-click: Animate): its value runs from Min to Max over a few seconds, again and
// again, without undo steps; Stop Animation leaves it where it is.
std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<QTimer>>& animations()
{
    static std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<QTimer>> a;
    return a;
}

void animateSlider(NodeEditorWindow* ed, NodeId id, bool on)
{
    auto& all = animations();
    const auto key = std::make_pair(ed, id);
    if (QTimer* t = all[key]) {
        t->stop();
        t->deleteLater();
    }
    all.erase(key);
    if (!on) return;
    auto* t = new QTimer(ed);
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    QObject::connect(t, &QTimer::timeout, ed, [ed, id, clock] {
        Graph& g = ed->graph();
        if (!g.node(id) || ed->computing()) return;
        auto num = [&](const char* in, double fallback) {
            const Data d = g.inputData(id, in);
            const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Number);
            return v ? *v->asNumber() : fallback;
        };
        const double lo = num("Min", 0), hi = num("Max", 10);
        const double seconds = std::max(0.5, std::strtod(g.node(id)->prop("slider.seconds", "5").c_str(), nullptr));
        const double f = std::fmod(double(clock->elapsed()) / 1000.0 / seconds, 1.0);
        ed->edit(QString(), [&] { g.setValue(id, "Value", {Value::number(lo + (hi - lo) * f)}); });
    });
    t->start(40);
    all[key] = t;
}

QString fileFilter(const std::string& kind)
{
    if (kind == "import.3dm" || kind == "import.content" || kind == "model.block.import" || kind == "model.block.export" || kind == "model.bake_file") return qtr("Models (*.3dm)");
    if (kind == "import.image" || kind == "input.imagesampler" || kind == "input.imagepreview") return qtr("Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff *.ppm)");
    if (kind == "import.coords") return qtr("Text files (*.csv *.txt *.xyz *.tsv);;All files (*)");
    if (kind == "import.shp") return qtr("Shapefiles (*.shp)");
    if (kind == "import.pdb") return qtr("Protein Data Bank files (*.pdb *.ent)");
    if (kind == "music.read") return qtr("Scores (*.mid *.midi *.musicxml *.xml *.mxl)");
    if (kind == "arch.osm") return qtr("OpenStreetMap files (*.osm *.xml)");
    if (kind == "draft.pattern.import" || kind == "draft.pattern.export") return qtr("Hatch patterns (*.pat)");
    if (kind == "data.input" || kind == "data.output") return qtr("Data files (*.dndata *.json);;All files (*)");
    return qtr("All files (*)");
}
bool writesFile(const std::string& kind) { return kind == "data.output" || kind == "model.block.export" || kind == "model.bake_file" || kind == "draft.pattern.export"; }

// ---- the solver's window

class FitnessChart : public QWidget {
public:
    using QWidget::QWidget;
    std::vector<double> best, average;
    bool maximize = false;
    QSize sizeHint() const override { return {420, 160}; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), Qt::white);
        const QRectF r = QRectF(rect()).adjusted(44, 10, -10, -22);
        p.setPen(QPen(kLine, 1));
        p.drawRect(r);
        if (best.empty()) {
            p.setPen(kSoft);
            p.drawText(r, Qt::AlignCenter, qtr("Fitness by generation appears here."));
            return;
        }
        double lo = 1e300, hi = -1e300;
        for (const auto* v : {&best, &average})
            for (double d : *v)
                if (std::isfinite(d)) lo = std::min(lo, d), hi = std::max(hi, d);
        if (hi <= lo) hi = lo + 1;
        auto line = [&](const std::vector<double>& v, const QColor& c) {
            QPainterPath path;
            for (size_t i = 0; i < v.size(); ++i) {
                const double x = r.left() + (v.size() > 1 ? r.width() * double(i) / double(v.size() - 1) : 0);
                const QPointF q(x, r.bottom() - (v[i] - lo) / (hi - lo) * r.height());
                if (i == 0) path.moveTo(q);
                else path.lineTo(q);
            }
            p.setPen(QPen(c, 1.8));
            p.drawPath(path);
        };
        line(average, QColor(150, 170, 200));
        line(best, QColor(30, 150, 80));
        p.setPen(kInk);
        p.drawText(QRectF(0, r.top() - 6, 42, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(hi, 'g', 4));
        p.drawText(QRectF(0, r.bottom() - 8, 42, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(lo, 'g', 4));
        p.drawText(QRectF(r.left(), r.bottom() + 4, r.width(), 14), Qt::AlignCenter,
                   qtr("%1 generations · green: best · blue: average", int(best.size())));
    }
};

class LandscapeView : public QWidget {
public:
    using QWidget::QWidget;
    std::vector<double> values;
    int n = 0;
    std::vector<std::pair<double, double>> marks;  // genes 0 and 1 as 0..1 of their ranges
    QSize sizeHint() const override { return {180, 180}; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), Qt::white);
        const QRectF r = QRectF(rect()).adjusted(6, 6, -6, -6);
        if (n < 2 || values.size() != size_t(n * n)) {
            p.setPen(kSoft);
            p.drawText(r, Qt::AlignCenter | Qt::TextWordWrap, qtr("With two genes, Landscape maps the fitness over both."));
            return;
        }
        double lo = 1e300, hi = -1e300;
        for (double d : values)
            if (std::isfinite(d)) lo = std::min(lo, d), hi = std::max(hi, d);
        if (hi <= lo) hi = lo + 1;
        QImage img(n, n, QImage::Format_RGB32);
        const auto stops = readStops(gradientPresets()[1].second);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const double v = values[size_t(j * n + i)];
                img.setPixel(i, n - 1 - j, std::isfinite(v) ? rgbColour(gradientAt(stops, (v - lo) / (hi - lo))).rgb() : qRgb(200, 200, 200));
            }
        p.drawImage(r, img);
        p.setPen(QPen(Qt::white, 1.5));
        for (size_t k = 0; k < marks.size(); ++k) {
            const QPointF q(r.left() + marks[k].first * r.width(), r.bottom() - marks[k].second * r.height());
            p.setBrush(k == 0 ? QColor(Qt::black) : QColor(Qt::transparent));
            p.drawEllipse(q, k == 0 ? 4 : 2.5, k == 0 ? 4 : 2.5);
        }
    }
};

}  // namespace

class EvolveWindow : public QDialog {
public:
    EvolveWindow(NodeEditorWindow* editor, NodeId solver) : QDialog(editor), m_editor(editor), m_id(solver)
    {
        setWindowTitle(qtr("Evolutionary Solver"));
        setAttribute(Qt::WA_DeleteOnClose, false);
        auto* top = new QVBoxLayout(this);
        auto* row = new QHBoxLayout;
        auto* form = new QFormLayout;
        m_method = new QComboBox;
        m_method->addItem(qtr("Genetic search"), QStringLiteral("genetic"));
        m_method->addItem(qtr("Simulated annealing"), QStringLiteral("annealing"));
        m_goal = new QComboBox;
        m_goal->addItem(qtr("Minimize"), QStringLiteral("min"));
        m_goal->addItem(qtr("Maximize"), QStringLiteral("max"));
        m_population = new QSpinBox;
        m_population->setRange(2, 1000);
        m_generations = new QSpinBox;
        m_generations->setRange(1, 10000);
        m_mutation = new QDoubleSpinBox;
        m_mutation->setRange(0, 1);
        m_mutation->setSingleStep(0.05);
        m_crossover = new QDoubleSpinBox;
        m_crossover->setRange(0, 1);
        m_crossover->setSingleStep(0.05);
        m_elite = new QSpinBox;
        m_elite->setRange(0, 100);
        m_temperature = new QDoubleSpinBox;
        m_temperature->setRange(0.0001, 1000);
        m_temperature->setDecimals(4);
        m_cooling = new QDoubleSpinBox;
        m_cooling->setRange(0.01, 0.9999);
        m_cooling->setDecimals(4);
        m_seed = new QSpinBox;
        m_seed->setRange(0, 1000000);
        m_target = new QLineEdit;
        m_target->setPlaceholderText(qtr("none"));
        form->addRow(qtr("Method"), m_method);
        form->addRow(qtr("Goal"), m_goal);
        form->addRow(qtr("Population"), m_population);
        form->addRow(qtr("Generations"), m_generations);
        form->addRow(qtr("Mutation"), m_mutation);
        form->addRow(qtr("Crossover"), m_crossover);
        form->addRow(qtr("Elite"), m_elite);
        form->addRow(qtr("Temperature"), m_temperature);
        form->addRow(qtr("Cooling"), m_cooling);
        form->addRow(qtr("Seed"), m_seed);
        form->addRow(qtr("Stop at fitness"), m_target);
        row->addLayout(form);
        auto* right = new QVBoxLayout;
        m_chart = new FitnessChart;
        right->addWidget(m_chart, 1);
        m_landscape = new LandscapeView;
        auto* lrow = new QHBoxLayout;
        lrow->addWidget(m_landscape);
        m_table = new QTableWidget(0, 3);
        m_table->setHorizontalHeaderLabels({qtr("Fitness"), qtr("Generation"), qtr("Genes")});
        m_table->horizontalHeader()->setStretchLastSection(true);
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        lrow->addWidget(m_table, 1);
        right->addLayout(lrow, 1);
        row->addLayout(right, 1);
        top->addLayout(row, 1);
        m_status = new QLabel;
        m_status->setWordWrap(true);
        top->addWidget(m_status);
        auto* buttons = new QHBoxLayout;
        m_start = new QPushButton(qtr("Start"));
        m_stopBtn = new QPushButton(qtr("Stop"));
        auto* restore = new QPushButton(qtr("Restore Genome"));
        m_landBtn = new QPushButton(qtr("Landscape"));
        auto* exploreBtn = new QPushButton(qtr("Explore..."));  // card 72C
        connect(exploreBtn, &QPushButton::clicked, this, [this] { showExploreWindow(m_editor, m_id); });
        auto* close = new QPushButton(qtr("Close"));
        for (QPushButton* b : {m_start, m_stopBtn, restore, m_landBtn, exploreBtn}) buttons->addWidget(b);
        buttons->addStretch(1);
        buttons->addWidget(close);
        top->addLayout(buttons);
        connect(m_start, &QPushButton::clicked, this, [this] { start(); });
        connect(m_stopBtn, &QPushButton::clicked, this, [this] { m_stop = true; });
        connect(restore, &QPushButton::clicked, this, [this] { restoreRow(m_table->currentRow()); });
        connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int r, int) { restoreRow(r); });
        connect(m_landBtn, &QPushButton::clicked, this, [this] { landscape(); });
        connect(close, &QPushButton::clicked, this, &QDialog::hide);
        resize(820, 520);
        loadFromNode();
    }
    ~EvolveWindow() override
    {
        m_stop = true;
        if (m_thread.joinable()) m_thread.join();
    }
    NodeId solver() const { return m_id; }
    bool running() const { return m_running; }
    const evolve::Record& record() const { return m_record; }
    QString status() const { return m_status->text(); }

    void loadFromNode()
    {
        const Node* n = m_editor->graph().node(m_id);
        if (!n) return;
        const evolve::Settings s = evolve::Settings::fromProps(*n);
        m_method->setCurrentIndex(s.annealing ? 1 : 0);
        m_goal->setCurrentIndex(s.maximize ? 1 : 0);
        m_population->setValue(s.population);
        m_generations->setValue(s.generations);
        m_mutation->setValue(s.mutation);
        m_crossover->setValue(s.crossover);
        m_elite->setValue(s.elite);
        m_temperature->setValue(s.temperature);
        m_cooling->setValue(s.cooling);
        m_seed->setValue(int(s.seed));
        m_target->setText(std::isfinite(s.target) ? QString::number(s.target, 'g', 10) : QString());
        // A record kept in the node (else the one this window found, which an undo may have taken out of the node).
        evolve::Record kept = evolve::recordFromProps(*n);
        if (!kept.top.empty() || m_record.top.empty()) m_record = std::move(kept);
        showRecord();
    }
    // Settings by name, as the control channel gives them ("population" ...).
    void apply(const QJsonObject& o)
    {
        if (o.contains("method")) m_method->setCurrentIndex(o.value("method").toString() == u"annealing" ? 1 : 0);
        if (o.contains("goal")) m_goal->setCurrentIndex(o.value("goal").toString() == u"max" ? 1 : 0);
        auto num = [&](const char* k) { return o.value(QLatin1String(k)).toVariant().toDouble(); };
        if (o.contains("population")) m_population->setValue(int(num("population")));
        if (o.contains("generations")) m_generations->setValue(int(num("generations")));
        if (o.contains("mutation")) m_mutation->setValue(num("mutation"));
        if (o.contains("crossover")) m_crossover->setValue(num("crossover"));
        if (o.contains("elite")) m_elite->setValue(int(num("elite")));
        if (o.contains("temperature")) m_temperature->setValue(num("temperature"));
        if (o.contains("cooling")) m_cooling->setValue(num("cooling"));
        if (o.contains("seed")) m_seed->setValue(int(num("seed")));
        if (o.contains("target")) m_target->setText(o.value("target").toVariant().toString());
    }
    evolve::Settings settings() const
    {
        evolve::Settings s;
        s.annealing = m_method->currentIndex() == 1;
        s.maximize = m_goal->currentIndex() == 1;
        s.population = m_population->value();
        s.generations = m_generations->value();
        s.mutation = m_mutation->value();
        s.crossover = m_crossover->value();
        s.elite = std::min(m_elite->value(), s.population - 1);
        s.temperature = m_temperature->value();
        s.cooling = m_cooling->value();
        s.seed = unsigned(m_seed->value());
        bool ok = false;
        const double t = m_target->text().trimmed().toDouble(&ok);
        if (ok) s.target = t;
        return s;
    }

    bool start()
    {
        if (m_running) return false;
        std::string why;
        Graph& g = m_editor->graph();
        if (!g.node(m_id)) return say(qtr("The solver node is gone.")), false;
        m_genes = evolve::solverGenes(g, m_id, &why);
        if (m_genes.empty()) return say(QString::fromStdString(why)), false;
        if (!g.linkInto(m_id, "Fitness")) return say(qtr("Link the number to make small (or large) to Fitness.")), false;
        if (dn::nodes::explore::objectiveValues(g, m_id).size() > 1) {  // card 72C: several objectives
            say(qtr("Fitness gets several numbers: the Explore window searches for their Pareto front."));
            showExploreWindow(m_editor, m_id);
            return false;
        }
        const evolve::Settings s = settings();
        m_startValues = evolve::currentGenes(g, m_genes);
        m_record = {};
        m_stop = false;
        m_running = true;
        m_start->setEnabled(false);
        m_landBtn->setEnabled(false);
        say(qtr("Solving: %1 genes, %2 generations of %3 ...", int(m_genes.size()), s.generations, s.population));
        auto copy = std::make_shared<Graph>(g);
        auto scratch = std::make_shared<dn::Document>();
        if (const dn::Document* d = modelSource() ? modelSource()() : nullptr) {
            scratch->setUnits(d->units());
            scratch->setAbsoluteTolerance(d->absoluteTolerance());
        }
        const auto genes = m_genes;
        m_thread = std::thread([this, copy, scratch, s, genes] {
            dn::nodes::EvalContext ctx = workerContext(scratch.get());
            auto fitness = evolve::graphFitness(*copy, m_id, genes, ctx);
            QElapsedTimer shown;
            shown.start();
            evolve::Record rec = evolve::run(s, genes, fitness, [this, &shown](int gen, const evolve::Record& r) {
                if (shown.elapsed() > 120 || m_stop) {
                    shown.restart();
                    QMetaObject::invokeMethod(this, [this, r, gen] { progress(r, gen); }, Qt::QueuedConnection);
                }
                return !m_stop.load();
            });
            QMetaObject::invokeMethod(this, [this, rec] { finished(rec); }, Qt::QueuedConnection);
        });
        return true;
    }

    void restoreRow(int row)
    {
        if (row < 0 || row >= int(m_record.top.size())) return;
        std::string why;
        auto genes = evolve::solverGenes(m_editor->graph(), m_id, &why);
        if (genes.size() != m_record.top[size_t(row)].genes.size()) {
            say(qtr("The genes changed since this genome was found."));
            return;
        }
        const auto values = m_record.top[size_t(row)].genes;
        m_editor->edit(qtr("Restore Genome"), [&] { evolve::setGenes(m_editor->graph(), genes, values); });
        say(qtr("Restored the genome with fitness %1.", QString::number(m_record.top[size_t(row)].fitness, 'g', 8)));
    }

    void landscape()
    {
        if (m_running) return;
        std::string why;
        Graph& g = m_editor->graph();
        auto genes = evolve::solverGenes(g, m_id, &why);
        if (genes.size() < 2) {
            say(qtr("The landscape needs two genes (the first two are mapped)."));
            return;
        }
        const auto others = evolve::currentGenes(g, genes);
        auto copy = std::make_shared<Graph>(g);
        auto scratch = std::make_shared<dn::Document>();
        dn::nodes::EvalContext ctx = workerContext(scratch.get());
        auto fitness = evolve::graphFitness(*copy, m_id, genes, ctx);
        say(qtr("Mapping the landscape ..."));
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const int n = 24;
        m_landscape->values = evolve::landscape(genes, n, fitness, others, [](double) {
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            return true;
        });
        m_landscape->n = n;
        QApplication::restoreOverrideCursor();
        markLandscape();
        say(qtr("Landscape of %1 and %2: %3 x %3 samples.", QString::fromStdString(genes[0].label), QString::fromStdString(genes[1].label), n));
    }

private:
    bool say(const QString& s)
    {
        m_status->setText(s);
        m_editor->say(s);
        return true;
    }
    dn::nodes::EvalContext workerContext(const dn::Document* scratch)
    {
        dn::nodes::EvalContext ctx;
        ctx.model = scratch;
        ctx.progress = [this](const std::string&, double) { return !m_stop.load(); };
        ctx.runOnMain = [this](const NodeKind& k, RunArgs& a, std::string& error) {
            bool ok = false;
            auto run = [&] {
                dn::nodes::EvalContext here;
                here.model = modelSource() ? modelSource()() : nullptr;
                here.subnetInputs = a.ctx.subnetInputs;
                here.depth = a.ctx.depth;
                RunArgs b{a.node, a.in, a.out, a.warnings, here, a.item, a.items, a.inTrees, a.outTrees, a.inner};
                ok = k.run(b, error);
            };
            if (QThread::currentThread() == thread()) run();
            else QMetaObject::invokeMethod(this, run, Qt::BlockingQueuedConnection);
            return ok;
        };
        return ctx;
    }
    void progress(const evolve::Record& r, int gen)
    {
        m_record = r;
        showRecord();
        say(qtr("Generation %1: best %2 (%3 computed).", gen + 1, QString::number(r.best.empty() ? 0 : r.best.back(), 'g', 8), r.evaluations));
        // The best so far shown in the model as it goes (no undo step; the last one is kept as one at the end).
        if (!r.top.empty()) {
            const auto values = r.top[0].genes;
            m_editor->edit(QString(), [&] { evolve::setGenes(m_editor->graph(), m_genes, values); });
        }
    }
    void finished(const evolve::Record& r)
    {
        if (m_thread.joinable()) m_thread.join();
        m_running = false;
        m_start->setEnabled(true);
        m_landBtn->setEnabled(true);
        m_record = r;
        showRecord();
        if (r.top.empty()) {
            say(qtr("The solver found no genome with a fitness: check that Fitness gets a number."));
            return;
        }
        const evolve::Settings s = settings();
        const auto values = r.top[0].genes;
        // Back to the genes it started from (the best shown while solving took no undo step), then:
        const auto startValues = m_startValues;
        m_editor->edit(QString(), [&] { evolve::setGenes(m_editor->graph(), m_genes, startValues); });
        // the best genome, the settings and the record: one undo step.
        m_editor->edit(qtr("Evolutionary Solver"), [&] {
            Graph& g = m_editor->graph();
            evolve::setGenes(g, m_genes, values);
            std::map<std::string, std::string> props;
            s.toProps(props);
            evolve::recordToProps(r, props);
            for (const auto& [k, v] : props) g.setProp(m_id, k, v, false);
        });
        say(qtr("%1: best fitness %2 after %3 generations (%4 computed). The genes are set to it.",
                r.stopped ? qtr("Stopped") : qtr("Done"), QString::number(r.top[0].fitness, 'g', 8), int(r.best.size()), r.evaluations));
        markLandscape();
    }
    void showRecord()
    {
        m_chart->best = m_record.best;
        m_chart->average = m_record.average;
        m_chart->update();
        m_table->setRowCount(int(m_record.top.size()));
        for (int i = 0; i < int(m_record.top.size()); ++i) {
            const auto& gm = m_record.top[size_t(i)];
            QStringList gs;
            for (double v : gm.genes) gs << QString::number(v, 'g', 6);
            m_table->setItem(i, 0, new QTableWidgetItem(QString::number(gm.fitness, 'g', 8)));
            m_table->setItem(i, 1, new QTableWidgetItem(QString::number(gm.generation + 1)));
            m_table->setItem(i, 2, new QTableWidgetItem(gs.join(QStringLiteral(", "))));
        }
    }
    void markLandscape()
    {
        m_landscape->marks.clear();
        if (m_genes.size() >= 2)
            for (const auto& gm : m_record.top)
                if (gm.genes.size() >= 2)
                    m_landscape->marks.push_back({(gm.genes[0] - m_genes[0].min) / std::max(1e-12, m_genes[0].max - m_genes[0].min),
                                                  (gm.genes[1] - m_genes[1].min) / std::max(1e-12, m_genes[1].max - m_genes[1].min)});
        m_landscape->update();
    }

    NodeEditorWindow* m_editor;
    NodeId m_id;
    QComboBox *m_method, *m_goal;
    QSpinBox *m_population, *m_generations, *m_elite, *m_seed;
    QDoubleSpinBox *m_mutation, *m_crossover, *m_temperature, *m_cooling;
    QLineEdit* m_target;
    FitnessChart* m_chart;
    LandscapeView* m_landscape;
    QTableWidget* m_table;
    QLabel* m_status;
    QPushButton *m_start, *m_stopBtn, *m_landBtn;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    bool m_running = false;
    std::vector<evolve::Gene> m_genes;
    std::vector<double> m_startValues;
    evolve::Record m_record;
};

namespace {
std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<EvolveWindow>>& evolveWindows()
{
    static std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<EvolveWindow>> w;
    return w;
}
}  // namespace

EvolveWindow* showEvolveWindow(NodeEditorWindow* editor, NodeId solver, bool show)
{
    QPointer<EvolveWindow>& w = evolveWindows()[{editor, solver}];
    if (!w) w = new EvolveWindow(editor, solver);
    else if (!w->running()) w->loadFromNode();
    if (!show) return w;
    w->show();
    w->raise();
    w->activateWindow();
    return w;
}

void setNodeInputsModel(std::function<const dn::Document*()> model) { modelSource() = std::move(model); }
const dn::Document* nodeInputsModel() { return modelSource() ? modelSource()() : nullptr; }

void syncInputWidget(NodeItem* item, NodeEditorWindow* editor)
{
    const Node* n = editor->graph().node(item->id());
    InputWidget* w = widgetOf(item);
    if (!n || !hasWidget(n->kind) || (w && w->kind() != n->kind)) {
        delete w;
        w = nullptr;
        if (!n || !hasWidget(n->kind)) return;
    }
    if (!w) w = new InputWidget(editor, item->id(), n->kind, item);
    w->relayout();
    w->setPos(0, item->size().height() + 6);
    w->update();
}

bool isFileInput(const NodeKind& kind, const std::string& port)
{
    const Port* p = port == "File" ? kind.input(port) : nullptr;
    return p && p->type == Type::Text;
}

QString nodeFileFilter(const std::string& kind) { return fileFilter(kind); }

void chooseNodeFile(NodeEditorWindow* ed, NodeId id)
{
    const Node* n = ed->graph().node(id);
    if (!n) return;
    const std::string kind = n->kind;
    const Data now = ed->graph().inputData(id, "File");
    const QString from = now.empty() ? QString() : QString::fromStdString(toText(now[0]));  // starts where the file is
    const QString f = writesFile(kind) ? QFileDialog::getSaveFileName(ed, qtr("Choose File"), from, fileFilter(kind))
                                       : QFileDialog::getOpenFileName(ed, qtr("Choose File"), from, fileFilter(kind));
    if (f.isEmpty() || !ed->graph().node(id)) return;
    ed->edit(qtr("Choose File"), [&] { ed->graph().setValue(id, "File", {Value::text(f.toStdString())}); });
}

void addInputWidgetMenu(NodeEditorWindow* ed, QMenu* menu, NodeId id)
{
    const Node* n = ed->graph().node(id);
    const NodeKind* k = n ? ed->graph().kindOf(id) : nullptr;
    if (!n || !k) return;
    const std::string kind = n->kind;
    bool any = false;
    auto add = [&](const QString& text, std::function<void()> f) {
        if (!any) menu->addSeparator();
        any = true;
        return menu->addAction(text, ed, std::move(f));
    };
    auto editText = [ed, id](const QString& title, const QString& label, const char* key, const std::string& fallback, bool multiline) {
        bool ok = false;
        const QString old = QString::fromStdString(propOf(ed, id, key, fallback));
        const QString t = multiline ? QInputDialog::getMultiLineText(ed, title, label, old, &ok) : QInputDialog::getText(ed, title, label, QLineEdit::Normal, old, &ok);
        if (ok) setProp(ed, title, id, key, t.toStdString());
    };
    if (kind == "input.valuelist") {
        add(qtr("Edit Values..."), [=] { editText(qtr("Value List"), qtr("One value per line, as Name=Value:"), "valuelist.items", "Circle=0\nSquare=1\nTriangle=2", true); });
        QMenu* mode = menu->addMenu(qtr("Show As"));
        for (const auto& [m, label] : std::vector<std::pair<std::string, QString>>{{"dropdown", qtr("Drop-down List")}, {"check", qtr("Check List")}, {"cycle", qtr("Value Cycle")}}) {
            QAction* a = mode->addAction(label, ed, [=] { setProp(ed, qtr("Value List"), id, "valuelist.mode", m); });
            a->setCheckable(true);
            a->setChecked(n->prop("valuelist.mode", "dropdown") == m);
        }
    }
    if (kind == "input.graphmapper") {
        any = true;
        menu->addSeparator();
        QMenu* types = menu->addMenu(qtr("Graph Type"));
        for (const std::string& t : graphTypes()) {
            QAction* a = types->addAction(NodeEditorWindow::nodeWord(t), ed, [=] {
                ed->edit(qtr("Graph Type"), [&] {
                    ed->graph().setProp(id, "graph.type", t);
                    ed->graph().setProp(id, "graph.params", paramsText(graphDefaults(t)));
                });
            });
            a->setCheckable(true);
            a->setChecked(n->prop("graph.type", "bezier") == t);
        }
        add(qtr("Domain..."), [=] { editText(qtr("Graph Mapper"), qtr("X from, X to, Y from, Y to:"), "graph.domain", "0,1,0,1", false); });
        add(qtr("Reset Curve"), [=] { setProp(ed, qtr("Reset Curve"), id, "graph.params", paramsText(graphDefaults(propOf(ed, id, "graph.type", "bezier")))); });
    }
    if (kind == "input.gradient") {
        any = true;
        menu->addSeparator();
        QMenu* presets = menu->addMenu(qtr("Preset"));
        for (const auto& [name, stops] : gradientPresets())
            presets->addAction(qtr(name.c_str()), ed, [=] { setProp(ed, qtr("Gradient"), id, "gradient.stops", stops); });
        add(qtr("Edit Stops..."), [=] { editText(qtr("Gradient"), qtr("Stops as t:#rrggbb, separated by ';':"), "gradient.stops", gradientPresets()[0].second, false); });
        add(qtr("Reverse"), [=] {
            auto stops = readStops(propOf(ed, id, "gradient.stops", gradientPresets()[0].second));
            for (Stop& s : stops) s.t = 1 - s.t;
            setProp(ed, qtr("Reverse"), id, "gradient.stops", stopsText(stops));
        });
    }
    if (kind == "input.mdslider") add(qtr("Domain..."), [=] { editText(qtr("MD Slider"), qtr("X from, X to, Y from, Y to:"), "md.domain", "0,1,0,1", false); });
    if (kind == "input.colour")
        add(qtr("Choose Colour..."), [=] {
            const auto c = dn::nodes::model::readColour(propOf(ed, id, "colour.value", "#2080e0"));
            const QColor got = QColorDialog::getColor(c ? QColor(c->Red(), c->Green(), c->Blue()) : QColor(32, 128, 224), ed, qtr("Colour Swatch"));
            if (got.isValid()) setProp(ed, qtr("Choose Colour"), id, "colour.value", got.name().toStdString());
        });
    if (kind == "input.genepool")
        add(qtr("Gene Pool Settings..."), [=] {
            QDialog d(ed);
            d.setWindowTitle(qtr("Gene Pool"));
            auto* f = new QFormLayout(&d);
            auto* count = new QSpinBox;
            count->setRange(1, 1000);
            count->setValue(std::atoi(propOf(ed, id, "genes.count", "5").c_str()));
            auto* lo = new QDoubleSpinBox;
            auto* hi = new QDoubleSpinBox;
            for (QDoubleSpinBox* b : {lo, hi}) b->setRange(-1e9, 1e9), b->setDecimals(6);
            lo->setValue(std::strtod(propOf(ed, id, "genes.min", "0").c_str(), nullptr));
            hi->setValue(std::strtod(propOf(ed, id, "genes.max", "1").c_str(), nullptr));
            auto* dec = new QSpinBox;
            dec->setRange(0, 8);
            dec->setValue(std::atoi(propOf(ed, id, "genes.decimals", "2").c_str()));
            f->addRow(qtr("Genes"), count);
            f->addRow(qtr("Min"), lo);
            f->addRow(qtr("Max"), hi);
            f->addRow(qtr("Decimals"), dec);
            auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            f->addRow(bb);
            QObject::connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
            QObject::connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
            if (d.exec() != QDialog::Accepted) return;
            ed->edit(qtr("Gene Pool"), [&] {
                Graph& g = ed->graph();
                g.setProp(id, "genes.count", std::to_string(count->value()));
                g.setProp(id, "genes.min", QString::number(lo->value(), 'g', 10).toStdString());
                g.setProp(id, "genes.max", QString::number(hi->value(), 'g', 10).toStdString());
                g.setProp(id, "genes.decimals", std::to_string(dec->value()));
            });
        });
    if (kind == "input.dam") {
        add(qtr("Release"), [=] {
            if (InputWidget* w = widgetFor(ed, id)) w->release();
        });
        add(qtr("Delay..."), [=] { editText(qtr("Data Dam"), qtr("Let new data through by itself after this many milliseconds (0: only by Release):"), "dam.delay", "0", false); });
    }
    if (kind == "input.timeline") {
        add(qtr("Edit Keys..."), [=] { editText(qtr("Timeline"), qtr("Keys as time:value (times 0 to 1), separated by ';':"), "timeline.keys", "0:0;1:10", false); });
        add(qtr("Duration..."), [=] { editText(qtr("Timeline"), qtr("Seconds to play from 0 to 1:"), "timeline.seconds", "4", false); });
    }
    if (kind == "solver.evolve") add(qtr("Open Solver..."), [=] { showEvolveWindow(ed, id); });
    if (kind == "solver.evolve") add(qtr("Explore Design Space..."), [=] { showExploreWindow(ed, id); });  // card 72C
    if (kind == "wedge") add(qtr("Open Wedge..."), [=] { showWedgeWindow(ed, id); });  // card 44E
    if (kind == "slider") {
        add(qtr("Decimals..."), [=] { editText(qtr("Slider"), qtr("Round the value to this many decimals (empty: no rounding; 0: whole numbers):"), "slider.decimals", "", false); });
        const bool on = animations().count({ed, id}) && animations()[{ed, id}];
        add(on ? qtr("Stop Animation") : qtr("Animate"), [=] { animateSlider(ed, id, !on); });
    }
    if (isFileInput(*k, "File") && !hasWidget(kind)) add(qtr("Choose File..."), [=] { chooseNodeFile(ed, id); });
    if (kind == "input.imagesampler")
        add(qtr("Choose Picture..."), [=] {
            const QString f = QFileDialog::getOpenFileName(ed, qtr("Choose Picture"), QString(), fileFilter(kind));
            if (!f.isEmpty()) ed->edit(qtr("Choose Picture"), [&] { ed->graph().setValue(id, "File", {Value::text(f.toStdString())}); });
        });
}

QJsonObject nodeInputsRequest(NodeEditorWindow* ed, const QString& op, const QJsonObject& req)
{
    auto fail = [](const QString& w) { return QJsonObject{{"ok", false}, {"error", w}}; };
    const NodeId id = NodeId(req.value(QStringLiteral("id")).toVariant().toULongLong());
    const Node* n = ed->graph().node(id);
    if (!n) return fail(qtr("No such node."));
    if (op == u"evolve") {
        if (n->kind != "solver.evolve") return fail(qtr("Not an Evolutionary Solver node."));
        // Not shown: a window opening answers the control channel's request before the solve is done.
        EvolveWindow* w = showEvolveWindow(ed, id, req.value(QStringLiteral("show")).toVariant().toBool());
        if (req.contains(QStringLiteral("restore"))) {
            w->restoreRow(req.value(QStringLiteral("restore")).toVariant().toInt());
            return QJsonObject{{"ok", true}, {"status", w->status()}};
        }
        if (req.value(QStringLiteral("action")).toString() == u"landscape") {
            w->landscape();
            return QJsonObject{{"ok", true}, {"status", w->status()}};
        }
        // Card 72C: several numbers into Fitness are several objectives: the Pareto search of the Explore window.
        if (dn::nodes::explore::objectiveValues(ed->graph(), id).size() > 1) {
            QJsonObject q = req;
            q["op"] = QStringLiteral("run");
            q["mode"] = QStringLiteral("pareto");
            q["solver"] = qint64(id);
            return exploreRequest(ed, q);
        }
        w->apply(req);
        if (!w->start()) return fail(w->status());
        QElapsedTimer t;
        t.start();
        while (w->running() && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 50);
        const auto& r = w->record();
        QJsonArray top;
        for (const auto& gm : r.top) {
            QJsonArray genes;
            for (double v : gm.genes) genes.append(v);
            top.append(QJsonObject{{"fitness", gm.fitness}, {"generation", gm.generation + 1}, {"genes", genes}});
        }
        return QJsonObject{{"ok", true}, {"status", w->status()}, {"generations", int(r.best.size())}, {"evaluations", r.evaluations}, {"top", top}};
    }
    if (op == u"live") {
        InputWidget* w = widgetFor(ed, id);
        if (!w) return fail(qtr("That node has no widget on the canvas."));
        const QString action = req.value(QStringLiteral("action")).toString();
        if (action == u"press") w->pressButton(true);
        else if (action == u"unpress") w->pressButton(false);
        else if (action == u"tick") w->tick();
        else if (action == u"release") w->release();
        else if (action == u"play") w->setPlaying(true);
        else if (action == u"pause") w->setPlaying(false);
        else return fail(qtr("action: press unpress tick release play pause"));
        return QJsonObject{{"ok", true}, {"playing", w->playing()}};
    }
    return fail(qtr("Unknown op."));
}

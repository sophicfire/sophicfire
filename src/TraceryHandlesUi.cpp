// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47B: a tracery arc's grips in the viewports (TraceryHandlesUi.h, docs/commands/tracery.md §13).
#include "TraceryHandlesUi.h"

#include <QElapsedTimer>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

#include "Language.h"
#include "core/Document.h"
#include "core/TraceryDoc.h"

namespace tr = dn::tracery;

namespace {

// Ink and paper of the construction drawings (47A's SVG), and one warm accent for what the hand holds.
const QColor kInk(29, 27, 24);
const QColor kPaper(251, 250, 246);
const QColor kQuiet(138, 133, 120);
const QColor kAccent(214, 112, 40);
const QColor kLocus(70, 120, 190);
const QColor kRed(210, 60, 42);

bool finite(const QPointF& p) { return std::isfinite(p.x()) && std::isfinite(p.y()); }

// What an arc holds, in words.
QString holdPhrase(const std::string& h)
{
    if (h == "centre") return qtr("centre and radius");
    if (h == "points") return qtr("three points");
    if (h == "rise") return qtr("ends and rise");
    if (h == "radius") return qtr("ends and radius");
    if (h == "tangent") return qtr("start tangent");
    return QString::fromStdString(h);
}

}  // namespace

TraceryHandleController::TraceryHandleController(dn::Document& doc, QObject* parent) : QObject(parent), m_doc(doc) {}

TraceryHandleController::~TraceryHandleController() = default;

void TraceryHandleController::refresh()
{
    if (m_drag) return;
    const int before = int(m_handles.size());
    m_handles.clear();
    m_graph.reset();
    m_name.clear();
    m_key.clear();
    m_ids.clear();
    const auto sel = m_doc.selected();
    if (sel.size() == 1) {
        const auto [graph, key] = tr::productOf(m_doc, sel[0]);
        if (!graph.empty())
            if (auto g = tr::loadGraph(m_doc, graph)) {
                m_graph = *g;
                m_eval = tr::evaluate(*g);
                m_name = graph;
                m_key = key;
                // the grips sit on the centre line (an offset curve shows its centre line's grips)
                const size_t slash = key.find('/');
                m_handles = tr::handlesFor(*g, m_eval, slash == std::string::npos ? key : key.substr(0, slash));
                for (const auto& [id, k] : tr::productObjects(m_doc, graph)) m_ids[k] = id;
            }
    }
    if (m_hover >= int(m_handles.size())) m_hover = -1;
    if (before || !m_handles.empty()) emit changed();
}

tr::Vec2 TraceryHandleController::planeXY(const ON_3dPoint& p) const
{
    double u = 0, v = 0;
    if (m_graph) m_graph->plane.ClosestPointTo(p, &u, &v);
    return {u, v};
}

ON_3dPoint TraceryHandleController::world(tr::Vec2 p) const { return m_graph ? m_graph->plane.PointAt(p.x, p.y) : ON_3dPoint(p.x, p.y, 0); }

std::optional<ON_3dPoint> TraceryHandleController::onPlane(const View& v, const QPointF& at) const
{
    if (!m_graph || !v.ray) return std::nullopt;
    const ON_Line ray = v.ray(at);
    double t = 0;
    if (!ON_Intersect(ray, m_graph->plane, &t)) return std::nullopt;
    return ray.PointAt(t);
}

int TraceryHandleController::pick(const View& v, const QPointF& at) const
{
    int best = -1;
    double bestD = 9.0;  // pixels
    for (size_t i = 0; i < m_handles.size(); ++i) {
        const ON_2dPoint s = v.project(world(m_handles[i].at));
        if (!std::isfinite(s.x)) continue;
        double d = std::hypot(s.x - at.x(), s.y - at.y());
        if (!m_handles[i].editable) d += 2.5;  // a grip that moves wins a tie with a marker
        if (m_handles[i].upstream) d += 1.0;
        if (d < bestD) {
            bestD = d;
            best = int(i);
        }
    }
    return best;
}

bool TraceryHandleController::hover(const View& v, const QPointF& at)
{
    if (m_drag || m_handles.empty()) return false;
    const int h = pick(v, at);
    if (h == m_hover) return false;
    m_hover = h;
    emit changed();
    return true;
}

bool TraceryHandleController::press(const View& v, const QPointF& at, Qt::MouseButton button, Qt::KeyboardModifiers mods)
{
    if (m_drag || !m_graph) return false;
    const int h = pick(v, at);
    if (h < 0) return false;
    const tr::Handle hd = m_handles[size_t(h)];
    const std::string product = m_key.substr(0, m_key.find_first_of("#/~"));
    if (button == Qt::RightButton) {
        // what the arc holds, switched; the arc stays where it is (one undo step)
        m_rightPressed = true;
        const std::string next = tr::nextHold(*m_graph, product);
        if (next.empty()) {
            const tr::ArcHold ah = tr::holdOf(*m_graph, product);
            emit message(qtr("Tracery: %1 cannot switch what it holds (%2).").arg(QString::fromStdString(product), QString::fromStdString(ah.why)));
            return true;
        }
        tr::Graph g = *m_graph;
        std::string why;
        if (!tr::switchHold(g, product, next, &why)) {
            emit message(qtr("Tracery: %1").arg(QString::fromStdString(why)));
            return true;
        }
        const tr::ApplyResult r = tr::applyGraph(m_doc, g, "Tracery hold");
        (void)r;
        emit message(qtr("Tracery: %1 holds its %2 now (it did not move).").arg(QString::fromStdString(product), holdPhrase(next)));
        refresh();
        return true;
    }
    if (button != Qt::LeftButton) return false;
    auto p = onPlane(v, at);
    if (!p) return false;
    // the snap reach: about 9 pixels in the model here
    tr::DragOptions o;
    o.snap = !(mods & Qt::ShiftModifier);
    if (auto p2 = onPlane(v, at + QPointF(9, 0))) o.snapRadius = p->DistanceTo(*p2);
    if (mods & Qt::AltModifier) o.release = "*";
    const std::string key = m_key.substr(0, m_key.find('/'));
    auto d = std::make_unique<tr::Drag>(*m_graph, key, hd.id, planeXY(*p), o);
    if (!d->ok()) {
        emit message(qtr("Tracery: %1 does not move: %2").arg(QString::fromStdString(hd.id), QString::fromStdString(d->why())));
        m_hover = h;
        emit changed();
        return true;  // taken: the press was on a grip
    }
    m_saved.clear();
    for (const auto& [k, id] : m_ids)
        if (const dn::Object* o2 = m_doc.find(id)) m_saved[id] = o2->geometry;
    m_drag = std::move(d);
    m_hover = h;
    m_stats = {};
    m_note.clear();
    emit changed();
    return true;
}

void TraceryHandleController::swapIn(const tr::Evaluation& e)
{
    m_doc.holdNotify(true);
    for (const tr::ProductResult& pr : e.products) {
        if (pr.status != tr::Status::Ok) continue;
        for (const tr::ProductCurve& c : pr.curves) {
            auto it = m_ids.find(c.key);
            if (it == m_ids.end()) continue;
            m_doc.swapGeometry(it->second, std::make_shared<ON_NurbsCurve>(tr::toNurbs(m_drag->graph(), c)));
        }
    }
    m_doc.holdNotify(false);
}

void TraceryHandleController::restore()
{
    m_doc.holdNotify(true);
    for (const auto& [id, geo] : m_saved) m_doc.swapGeometry(id, geo);
    m_doc.holdNotify(false);
    m_saved.clear();
}

bool TraceryHandleController::move(const View& v, const QPointF& at, Qt::KeyboardModifiers mods)
{
    (void)mods;
    if (!m_drag) return false;
    auto p = onPlane(v, at);
    if (!p) return true;
    QElapsedTimer t;
    t.start();
    if (m_drag->move(planeXY(*p))) swapIn(m_drag->eval());
    const double ms = t.nsecsElapsed() / 1e6;
    m_stats.meanMs = (m_stats.meanMs * m_stats.moves + ms) / (m_stats.moves + 1);
    m_stats.maxMs = std::max(m_stats.maxMs, ms);
    m_stats.graphUs = m_drag->evalMicros();
    ++m_stats.moves;
    m_handles = m_drag->handles();
    emit changed();
    return true;
}

bool TraceryHandleController::release(const View& v, const QPointF& at, Qt::KeyboardModifiers mods)
{
    if (m_rightPressed) {
        m_rightPressed = false;
        return true;
    }
    if (!m_drag) return false;
    (void)v;
    (void)at;
    (void)mods;
    std::string note;
    tr::Graph g = m_drag->finish(&note);
    const bool moved = m_drag->graph().items.size() && m_stats.moves > 0;
    restore();
    m_drag.reset();
    if (moved) {
        const tr::ApplyResult r = tr::applyGraph(m_doc, g, "Tracery drag");
        m_note = note;
        if (!note.empty()) emit message(qtr("Tracery: %1").arg(QString::fromStdString(note)));
        if (!r.eval.ok()) emit message(QString::fromStdString(r.summary));
    }
    refresh();
    emit changed();
    return true;
}

void TraceryHandleController::cancel()
{
    if (!m_drag) return;
    restore();
    m_drag.reset();
    refresh();
    emit changed();
}

std::vector<tr::Marker> TraceryHandleController::markers() const { return m_drag ? m_drag->markers() : std::vector<tr::Marker>{}; }

void TraceryHandleController::paint(QPainter& p, const dn::Projector& project) const
{
    if (m_handles.empty() || !m_graph) return;
    auto S = [&](tr::Vec2 x) {
        const ON_2dPoint s = project(world(x));
        return QPointF(s.x, s.y);
    };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const tr::Graph& g = m_drag ? m_drag->graph() : *m_graph;
    const tr::Evaluation& e = m_drag ? m_drag->eval() : m_eval;
    // the held arc's whole circle, faint (where the arc can go)
    {
        const std::string product = m_key.substr(0, m_key.find_first_of("#/~"));
        if (const tr::ProductResult* pr = e.product(product))
            for (const tr::ProductCurve& c : pr->curves)
                if (c.key == m_key.substr(0, m_key.find('/')) && c.isArc && !c.full) {
                    QPainterPath path;
                    for (int i = 0; i <= 96; ++i) {
                        const double a = 2 * M_PI * i / 96;
                        const QPointF s = S({c.c.x + c.r * std::cos(a), c.c.y + c.r * std::sin(a)});
                        if (!finite(s)) continue;
                        if (path.elementCount() == 0) path.moveTo(s);
                        else path.lineTo(s);
                    }
                    QPen pen(QColor(kQuiet.red(), kQuiet.green(), kQuiet.blue(), 110), 1, Qt::DashLine);
                    pen.setDashPattern({4, 4});
                    p.setPen(pen);
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(path);
                }
    }
    // upstream circles (what the arc's circle is tangent to): faint too, so their grips are not floating
    for (const tr::Handle& h : m_handles)
        if (h.upstream && h.role == "radius")
            if (auto v = tr::valueIn(e, h.circle); v && v->kind == tr::Value::Kind::Circle) {
                const QPointF c = S(h.from);
                const double r = std::hypot(h.at.x - h.from.x, h.at.y - h.from.y);
                QPainterPath path;
                for (int i = 0; i <= 120; ++i) {
                    const double a = 2 * M_PI * i / 120;
                    const QPointF s = S({h.from.x + r * std::cos(a), h.from.y + r * std::sin(a)});
                    if (!finite(s)) continue;
                    if (path.elementCount() == 0) path.moveTo(s);
                    else path.lineTo(s);
                }
                (void)c;
                QPen pen(QColor(kQuiet.red(), kQuiet.green(), kQuiet.blue(), 80), 1, Qt::DotLine);
                p.setPen(pen);
                p.drawPath(path);
            }
    // labels kept inside the view
    const QRectF view = p.window();
    auto inside = [&](QRectF b) {
        if (b.right() > view.right() - 4) b.moveRight(view.right() - 4);
        if (b.left() < view.left() + 4) b.moveLeft(view.left() + 4);
        if (b.bottom() > view.bottom() - 4) b.moveBottom(view.bottom() - 4);
        if (b.top() < view.top() + 4) b.moveTop(view.top() + 4);
        return b;
    };
    QFont f = p.font();
    f.setPointSizeF(10.5);
    p.setFont(f);
    QFont small = f;
    small.setPointSizeF(9.5);
    auto label = [&](const QPointF& at, const QString& text, const QColor& col, bool italic = false) {
        QFont lf = small;
        lf.setItalic(italic);
        p.setFont(lf);
        const QFontMetricsF fm(lf);
        const QRectF box = inside(fm.boundingRect(text).adjusted(-4, -2, 4, 2).translated(at + QPointF(10, -8)));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(kPaper.red(), kPaper.green(), kPaper.blue(), 225));
        p.drawRoundedRect(box, 3, 3);
        p.setPen(col);
        p.drawText(box, Qt::AlignCenter, text);
    };
    // markers: the locus first (under the grips), then the kept tangent and meeting points, a snap, a relation let go
    const auto marks = markers();
    for (const tr::Marker& m : marks)
        if (m.kind == "locus") {
            QPen pen(QColor(kLocus.red(), kLocus.green(), kLocus.blue(), 120), 1.2, Qt::DashLine);
            pen.setDashPattern({6, 4});
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            for (const auto& piece : m.paths) {
                QPainterPath path;
                for (const tr::Vec2& x : piece) {
                    const QPointF s = S(x);
                    if (!finite(s)) continue;
                    if (path.elementCount() == 0) path.moveTo(s);
                    else path.lineTo(s);
                }
                p.drawPath(path);
            }
        }
    // stems
    for (const tr::Handle& h : m_handles) {
        if (!h.stem) continue;
        const QPointF a = S(h.from), b = S(h.at);
        if (!finite(a) || !finite(b)) continue;
        QPen pen(QColor(kInk.red(), kInk.green(), kInk.blue(), h.upstream ? 70 : 120), 1, h.role == "turn" ? Qt::SolidLine : Qt::DashLine);
        if (h.role != "turn") pen.setDashPattern({3, 3});
        p.setPen(pen);
        p.drawLine(a, b);
    }
    // grips
    for (size_t i = 0; i < m_handles.size(); ++i) {
        const tr::Handle& h = m_handles[i];
        const QPointF s = S(h.at);
        if (!finite(s)) continue;
        const bool hot = int(i) == m_hover;
        const double k = (h.upstream ? 0.8 : 1.0) * (hot ? 1.25 : 1.0);
        const QColor line = hot ? kAccent : h.editable ? kInk : kQuiet;
        QPen pen(line, hot ? 1.8 : 1.3);
        p.setPen(pen);
        p.setBrush(h.editable ? (hot && m_drag ? kAccent : kPaper) : QColor(kPaper.red(), kPaper.green(), kPaper.blue(), 160));
        if (h.role == "fixed") {
            // a point fixed by its step: a small cross (meeting) or ring (touching)
            const tr::Item* it = g.item(h.item);
            const double r = 3.6 * k;
            p.setBrush(Qt::NoBrush);
            if (it && it->op == "touch") {
                p.drawEllipse(s, r, r);
                p.drawPoint(s);
            } else if (h.id.rfind("fixed:", 0) == 0 && it && (it->op == "circle3" || it->op == "arcto" || it->op == "tangent")) {
                p.drawLine(s + QPointF(-r, 0), s + QPointF(r, 0));
                p.drawLine(s + QPointF(0, -r), s + QPointF(0, r));
            } else {
                p.drawLine(s + QPointF(-r, -r), s + QPointF(r, r));
                p.drawLine(s + QPointF(-r, r), s + QPointF(r, -r));
            }
        } else if (h.role == "centre") {
            const double r = 5.2 * k;
            p.drawEllipse(s, r, r);
            p.drawLine(s + QPointF(-r - 3, 0), s + QPointF(r + 3, 0));
            p.drawLine(s + QPointF(0, -r - 3), s + QPointF(0, r + 3));
            if (h.dof == 0) {  // determined: a small solid core
                p.setBrush(line);
                p.drawEllipse(s, 1.8, 1.8);
            }
        } else if (h.role == "radius") {
            const double r = 4.6 * k;
            QPolygonF d;
            d << s + QPointF(0, -r) << s + QPointF(r, 0) << s + QPointF(0, r) << s + QPointF(-r, 0);
            p.drawPolygon(d);
        } else if (h.role == "rise") {
            // a triangle pointing away from the chord
            const QPointF base = S(h.from);
            QPointF dir = s - base;
            const double l = std::hypot(dir.x(), dir.y());
            dir = l > 1e-6 ? dir / l : QPointF(0, -1);
            const QPointF n(-dir.y(), dir.x());
            const double r = 5.5 * k;
            QPolygonF t;
            t << s + dir * r << s - dir * (r * 0.6) + n * (r * 0.8) << s - dir * (r * 0.6) - n * (r * 0.8);
            p.drawPolygon(t);
        } else if (h.role == "turn") {
            const QPointF base = S(h.from);
            QPointF dir = s - base;
            const double l = std::hypot(dir.x(), dir.y());
            dir = l > 1e-6 ? dir / l : QPointF(1, 0);
            const QPointF n(-dir.y(), dir.x());
            const double r = 6 * k;
            QPolygonF t;
            t << s + dir * r << s - dir * (r * 0.5) + n * (r * 0.6) << s - dir * (r * 0.5) - n * (r * 0.6);
            p.setBrush(h.editable ? line : QColor(kQuiet.red(), kQuiet.green(), kQuiet.blue(), 120));
            p.drawPolygon(t);
        } else if (h.role == "slide") {
            const double r = 4.4 * k;
            p.drawEllipse(s, r, r);
            p.setBrush(line);
            p.drawEllipse(s, 1.5, 1.5);
        } else {
            const double r = 4.4 * k;
            p.drawEllipse(s, r, r);
        }
    }
    for (const tr::Marker& m : marks) {
        const QPointF s = S(m.at);
        if (!finite(s)) continue;
        if (m.kind == "touch") {
            p.setPen(QPen(kLocus, 1.4));
            p.setBrush(kPaper);
            p.drawEllipse(s, 3, 3);
        } else if (m.kind == "released") {
            p.setPen(QPen(kRed, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(s, 5, 5);
            p.drawLine(s + QPointF(-7, 7), s + QPointF(7, -7));
            label(s, qtr("%1 let go").arg(QString::fromStdString(m.text)), kRed);
        } else if (m.kind == "snap") {
            p.setPen(QPen(kAccent, 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(s, 8, 8);
            label(s, QString::fromStdString(m.text), kAccent);
        } else if (m.kind == "note") {
            label(s + QPointF(0, 18), QString::fromStdString(m.text), kRed, true);
        }
    }
    // the hovered (or held) grip: what it sets and its value; a fixed one: why
    const bool snapShown = std::any_of(marks.begin(), marks.end(), [](const tr::Marker& m) { return m.kind == "snap"; });
    if (!snapShown && m_hover >= 0 && m_hover < int(m_handles.size())) {  // (a snap's own label says it then)
        const tr::Handle& h = m_handles[size_t(m_hover)];
        const QPointF s = S(h.at);
        if (finite(s)) {
            QString text;
            if (!h.editable) text = QString::fromStdString(h.why);
            else {
                text = QString::fromStdString(h.holds);
                if (h.hasValue) text += QStringLiteral("  ") + QString::number(h.value, 'g', 5);
                const std::string product = m_key.substr(0, m_key.find_first_of("#/~"));
                const tr::ArcHold ah = tr::holdOf(g, product);
                if (!ah.hold.empty() && ah.hold != "derived" && !m_drag)
                    text += QStringLiteral("\n") + qtr("holds its %1 · right-click to switch").arg(holdPhrase(ah.hold));
            }
            QFont lf = small;
            lf.setItalic(!h.editable);
            p.setFont(lf);
            const QFontMetricsF fm(lf);
            const QStringList lines = text.split(QLatin1Char('\n'));
            double w = 0;
            for (const QString& l : lines) w = std::max(w, fm.horizontalAdvance(l));
            const QRectF box = inside(QRectF(s + QPointF(12, -10), QSizeF(w + 10, fm.height() * lines.size() + 4)));
            p.setPen(QPen(QColor(kQuiet.red(), kQuiet.green(), kQuiet.blue(), 90), 1));
            p.setBrush(QColor(kPaper.red(), kPaper.green(), kPaper.blue(), 235));
            p.drawRoundedRect(box, 3, 3);
            p.setPen(h.editable ? kInk : kQuiet);
            for (int i = 0; i < lines.size(); ++i)
                p.drawText(QPointF(box.left() + 5, box.top() + 2 + fm.ascent() + i * fm.height()), lines[i]);
        }
    }
    p.restore();
}

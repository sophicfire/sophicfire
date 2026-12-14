// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72C: the Explore window of an Evolutionary Solver node and the control channel's explore request (ExploreUi.h).
// Our own look: plain shapes in the editor's colours.
#include "ExploreUi.h"

#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
#include <QThread>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <thread>

#include "Language.h"
#include "NodeEditor.h"
#include "NodeInputsUi.h"
#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;
namespace ex = dn::nodes::explore;

ExploreHooks& exploreHooks()
{
    static ExploreHooks h;
    return h;
}

QColor exploreClusterColour(int i)
{
    static const QColor c[] = {QColor(222, 110, 60), QColor(52, 128, 196), QColor(84, 160, 90), QColor(160, 96, 180),
                               QColor(206, 166, 40), QColor(60, 170, 170), QColor(200, 80, 120), QColor(120, 120, 120)};
    return i < 0 ? QColor(170, 174, 182) : c[i % 8];
}

namespace {

const QColor kInk(52, 58, 68), kSoft(140, 146, 156), kAccent(40, 120, 200), kPaper(250, 251, 253), kLine(196, 202, 210), kPick(220, 60, 40);

QString num(double v) { return QString::number(v, 'g', 5); }

std::map<std::pair<int, size_t>, QImage>& thumbCache()
{
    static std::map<std::pair<int, size_t>, QImage> c;
    return c;
}
QImage thumbOf(const ex::Entry& e)
{
    if (e.thumbnail.empty()) return {};
    const auto key = std::make_pair(e.id, std::hash<std::string>{}(e.thumbnail));
    auto& c = thumbCache();
    if (auto it = c.find(key); it != c.end()) return it->second;
    QImage im = QImage::fromData(reinterpret_cast<const uchar*>(e.thumbnail.data()), int(e.thumbnail.size()), "PNG");
    if (c.size() > 2000) c.clear();
    c[key] = im;
    return im;
}

// The first few metrics of an entry in a line ("Area 2400 · Facade 980").
QString metricsLine(const ex::Catalogue& c, const ex::Entry& e, int most = 2)
{
    QStringList parts;
    for (size_t i = 0; i < e.metrics.size() && int(i) < most; ++i)
        parts << QStringLiteral("%1 %2").arg(i < c.metricNames.size() ? QString::fromStdString(c.metricNames[i]) : QStringLiteral("m%1").arg(i), num(e.metrics[i]));
    return parts.join(QStringLiteral(" · "));
}

// ---------------------------------------------------------------- the thumbnail grid

class ThumbGrid : public QWidget {
public:
    using QWidget::QWidget;
    ex::Catalogue cat;
    std::vector<int> ids;
    std::set<int> selected;
    bool showClusters = false;
    std::function<void(int id, bool twice)> clicked;
    static constexpr int kCell = 138, kText = 34, kGap = 8;

    int columns() const { return std::max(1, (width() - kGap) / (kCell + kGap)); }
    QRect cellRect(int index) const
    {
        const int cols = columns();
        return QRect(kGap + (index % cols) * (kCell + kGap), kGap + (index / cols) * (kCell + kText + kGap), kCell, kCell + kText);
    }
    int idAt(const QPoint& p) const
    {
        for (size_t i = 0; i < ids.size(); ++i)
            if (cellRect(int(i)).contains(p)) return ids[i];
        return 0;
    }
    QRect rectOf(int id) const
    {
        for (size_t i = 0; i < ids.size(); ++i)
            if (ids[i] == id) return cellRect(int(i));
        return {};
    }
    void relayout()
    {
        const int rows = (int(ids.size()) + columns() - 1) / columns();
        setMinimumHeight(std::max(kCell, rows * (kCell + kText + kGap) + kGap));
        update();
    }
    QSize sizeHint() const override { return {4 * (kCell + kGap) + kGap, 2 * (kCell + kText + kGap) + kGap}; }

protected:
    void resizeEvent(QResizeEvent*) override { relayout(); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), kPaper);
        if (ids.empty()) {
            p.setPen(kSoft);
            p.drawText(rect(), Qt::AlignCenter, qtr("No solutions yet."));
            return;
        }
        QFont small = p.font();
        small.setPointSizeF(std::max(7.0, small.pointSizeF() - 2));
        for (size_t i = 0; i < ids.size(); ++i) {
            const ex::Entry* e = cat.find(ids[i]);
            if (!e) continue;
            const QRect r = cellRect(int(i));
            const bool sel = selected.count(e->id) > 0;
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawRoundedRect(r, 6, 6);
            if (showClusters && e->cluster >= 0) {
                p.setBrush(exploreClusterColour(e->cluster));
                p.drawRoundedRect(QRect(r.left(), r.top(), r.width(), 6), 3, 3);
            }
            const QImage im = thumbOf(*e);
            const QRect pic(r.left() + 5, r.top() + 8, r.width() - 10, kCell - 12);
            if (!im.isNull()) p.drawImage(pic, im);
            else {
                p.setPen(kSoft);
                p.drawText(pic, Qt::AlignCenter, qtr("no picture"));
            }
            p.setFont(small);
            p.setPen(kInk);
            QString head = QStringLiteral("#%1").arg(e->id);
            if (e->pareto) head += QStringLiteral(" ◆");
            if (showClusters && e->cluster >= 0) head += QStringLiteral("  ") + qtr("cluster %1", e->cluster + 1);
            p.drawText(QRect(r.left() + 6, r.top() + kCell - 4, r.width() - 12, 14), Qt::AlignLeft | Qt::AlignVCenter, head);
            p.setPen(kSoft);
            p.drawText(QRect(r.left() + 6, r.top() + kCell + 10, r.width() - 12, 14), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(metricsLine(cat, *e), Qt::ElideRight, r.width() - 12));
            p.setFont(font());
            p.setBrush(Qt::NoBrush);
            if (e->picked) {
                p.setPen(QPen(kPick, 3));
                p.drawRoundedRect(QRectF(r).adjusted(1.5, 1.5, -1.5, -1.5), 6, 6);
                p.setBrush(kPick);
                p.setPen(Qt::NoPen);
                p.drawEllipse(QPointF(r.right() - 14, r.top() + 18), 8, 8);
                p.setPen(QPen(Qt::white, 2));
                p.drawLine(QPointF(r.right() - 18, r.top() + 18), QPointF(r.right() - 15, r.top() + 21));
                p.drawLine(QPointF(r.right() - 15, r.top() + 21), QPointF(r.right() - 10, r.top() + 14));
                p.setBrush(Qt::NoBrush);
            } else if (sel) {
                p.setPen(QPen(kAccent, 2.5));
                p.drawRoundedRect(QRectF(r).adjusted(1.5, 1.5, -1.5, -1.5), 6, 6);
            } else {
                p.setPen(QPen(kLine, 1));
                p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            }
        }
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (const int id = idAt(e->position().toPoint()); id && clicked) clicked(id, false);
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        if (const int id = idAt(e->position().toPoint()); id && clicked) clicked(id, true);
    }
};

// ---------------------------------------------------------------- the objective-space scatter

class ObjectiveScatter : public QWidget {
public:
    using QWidget::QWidget;
    ex::Catalogue cat;
    std::vector<int> ids;     // drawn
    std::set<int> front;      // drawn bold (the front of the round)
    int xCol = 0, yCol = 1;   // metric indices
    int selected = 0;
    std::function<void(int)> clicked;
    QSize sizeHint() const override { return {420, 300}; }

    QRectF plotRect() const { return QRectF(rect()).adjusted(64, 14, -14, -40); }
    std::optional<QPointF> pointOf(const ex::Entry& e) const
    {
        if (size_t(std::max(xCol, yCol)) >= e.metrics.size()) return std::nullopt;
        const QRectF r = plotRect();
        return QPointF(r.left() + (e.metrics[size_t(xCol)] - lo[0]) / std::max(1e-12, hi[0] - lo[0]) * r.width(),
                       r.bottom() - (e.metrics[size_t(yCol)] - lo[1]) / std::max(1e-12, hi[1] - lo[1]) * r.height());
    }
    std::optional<QPointF> pointOfId(int id)
    {
        bounds();
        const ex::Entry* e = cat.find(id);
        return e ? pointOf(*e) : std::nullopt;
    }
    int idNear(const QPointF& at, double radius = 10)
    {
        bounds();
        int best = 0;
        double bd = radius * radius;
        for (int id : ids)
            if (const ex::Entry* e = cat.find(id))
                if (const auto q = pointOf(*e)) {
                    const double d = (q->x() - at.x()) * (q->x() - at.x()) + (q->y() - at.y()) * (q->y() - at.y());
                    if (d <= bd) bd = d, best = id;
                }
        return best;
    }

protected:
    double lo[2] = {0, 0}, hi[2] = {1, 1};
    void bounds()
    {
        lo[0] = lo[1] = 1e300;
        hi[0] = hi[1] = -1e300;
        for (int id : ids)
            if (const ex::Entry* e = cat.find(id); e && size_t(std::max(xCol, yCol)) < e->metrics.size()) {
                lo[0] = std::min(lo[0], e->metrics[size_t(xCol)]), hi[0] = std::max(hi[0], e->metrics[size_t(xCol)]);
                lo[1] = std::min(lo[1], e->metrics[size_t(yCol)]), hi[1] = std::max(hi[1], e->metrics[size_t(yCol)]);
            }
        for (int k = 0; k < 2; ++k) {
            if (lo[k] > hi[k]) lo[k] = 0, hi[k] = 1;
            if (hi[k] - lo[k] < 1e-12) lo[k] -= 0.5, hi[k] += 0.5;
            const double pad = 0.05 * (hi[k] - lo[k]);
            lo[k] = lo[k] >= 0 ? std::max(0.0, lo[k] - pad) : lo[k] - pad;
            hi[k] += pad;
        }
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), Qt::white);
        bounds();
        const QRectF r = plotRect();
        p.setPen(QPen(kLine, 1));
        p.drawRect(r);
        auto colName = [&](int i) { return i < int(cat.metricNames.size()) ? QString::fromStdString(cat.metricNames[size_t(i)]) : QString(); };
        auto goal = [&](int i) {
            const int g = i < int(cat.metricGoals.size()) ? cat.metricGoals[size_t(i)] : 0;
            return g > 0 ? qtr(" (max)") : g < 0 ? qtr(" (min)") : QString();
        };
        QFont small = p.font();
        small.setPointSizeF(std::max(7.0, small.pointSizeF() - 2));
        p.setFont(small);
        for (int t = 0; t <= 4; ++t) {
            const double fx = lo[0] + (hi[0] - lo[0]) * t / 4, fy = lo[1] + (hi[1] - lo[1]) * t / 4;
            const double x = r.left() + r.width() * t / 4, y = r.bottom() - r.height() * t / 4;
            p.setPen(QPen(QColor(236, 238, 242), 1));
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            p.setPen(kSoft);
            p.drawText(QRectF(x - 40, r.bottom() + 2, 80, 14), Qt::AlignCenter, num(fx));
            p.drawText(QRectF(r.left() - 62, y - 7, 58, 14), Qt::AlignRight | Qt::AlignVCenter, num(fy));
        }
        p.setFont(font());
        p.setPen(kInk);
        p.drawText(QRectF(r.left(), r.bottom() + 18, r.width(), 18), Qt::AlignCenter, colName(xCol) + goal(xCol));
        p.save();
        p.translate(12, r.center().y());
        p.rotate(-90);
        p.drawText(QRectF(-r.height() / 2, -9, r.height(), 18), Qt::AlignCenter, colName(yCol) + goal(yCol));
        p.restore();
        if (ids.empty()) {
            p.setPen(kSoft);
            p.drawText(r, Qt::AlignCenter, qtr("Run the search: the Pareto front appears here."));
            return;
        }
        // The front of the round as a line through its points (in x order), then every point.
        std::vector<QPointF> fp;
        for (int id : ids)
            if (front.count(id))
                if (const ex::Entry* e = cat.find(id))
                    if (const auto q = pointOf(*e)) fp.push_back(*q);
        std::sort(fp.begin(), fp.end(), [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
        if (cat.metricNames.size() == 2 && fp.size() > 1) {
            QPainterPath path(fp[0]);
            for (size_t i = 1; i < fp.size(); ++i) path.lineTo(fp[i]);
            p.setPen(QPen(QColor(232, 150, 110), 1.2, Qt::DashLine));
            p.drawPath(path);
        }
        for (int pass = 0; pass < 2; ++pass)
            for (int id : ids) {
                const ex::Entry* e = cat.find(id);
                if (!e || (front.count(id) > 0) != (pass == 1)) continue;
                const auto q = pointOf(*e);
                if (!q) continue;
                const QColor c = e->cluster >= 0 ? exploreClusterColour(e->cluster) : QColor(222, 110, 60);
                p.setPen(QPen(pass ? c.darker(130) : QColor(200, 204, 210), 1));
                p.setBrush(pass ? c : QColor(225, 228, 233));
                const double rad = pass ? 4.5 : 3;
                p.drawEllipse(*q, rad, rad);
                if (e->picked) {
                    p.setBrush(Qt::NoBrush);
                    p.setPen(QPen(kPick, 2));
                    p.drawEllipse(*q, 8, 8);
                }
            }
        if (const ex::Entry* e = cat.find(selected))
            if (const auto q = pointOf(*e)) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(kInk, 2));
                p.drawEllipse(*q, 10, 10);
                p.setPen(kInk);
                p.drawText(QRectF(q->x() + 12, q->y() - 18, 200, 16), Qt::AlignLeft, QStringLiteral("#%1").arg(e->id));
            }
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (const int id = idNear(e->position()); id && clicked) clicked(id);
    }
};

// ---------------------------------------------------------------- parallel coordinates

class ParallelCoords : public QWidget {
public:
    using QWidget::QWidget;
    ex::Catalogue cat;
    std::vector<int> ids;
    int selected = 0;
    std::function<void(int)> clicked;
    QSize sizeHint() const override { return {420, 220}; }

    // Columns: the metrics (objectives first), then the parameters.
    int columnCount() const { return int(cat.metricNames.size() + cat.paramNames.size()); }
    double valueOf(const ex::Entry& e, int col) const
    {
        const size_t m = cat.metricNames.size();
        if (size_t(col) < m) return size_t(col) < e.metrics.size() ? e.metrics[size_t(col)] : 0;
        const size_t p = size_t(col) - m;
        return p < e.params.size() ? e.params[p] : 0;
    }
    QString columnName(int col) const
    {
        const size_t m = cat.metricNames.size();
        return QString::fromStdString(size_t(col) < m ? cat.metricNames[size_t(col)] : cat.paramNames[size_t(col) - m]);
    }
    QRectF plotRect() const { return QRectF(rect()).adjusted(30, 30, -30, -26); }
    std::vector<QPointF> lineOf(const ex::Entry& e) const
    {
        std::vector<QPointF> pts;
        const QRectF r = plotRect();
        const int n = columnCount();
        for (int c = 0; c < n; ++c) {
            const double x = n > 1 ? r.left() + r.width() * c / (n - 1) : r.center().x();
            const double t = (valueOf(e, c) - lo[size_t(c)]) / std::max(1e-12, hi[size_t(c)] - lo[size_t(c)]);
            // A maximised objective reads best at the top, a minimised one best at the top too (flipped).
            const int goal = size_t(c) < cat.metricGoals.size() ? cat.metricGoals[size_t(c)] : 0;
            const double up = goal < 0 ? 1 - t : t;
            pts.emplace_back(x, r.bottom() - up * r.height());
        }
        return pts;
    }
    int idNear(const QPointF& at, double radius = 6)
    {
        bounds();
        int best = 0;
        double bd = radius;
        for (int id : ids)
            if (const ex::Entry* e = cat.find(id)) {
                const auto pts = lineOf(*e);
                for (size_t i = 0; i + 1 < pts.size(); ++i) {
                    const QPointF a = pts[i], b = pts[i + 1];
                    const double L2 = (b.x() - a.x()) * (b.x() - a.x()) + (b.y() - a.y()) * (b.y() - a.y());
                    const double t = L2 > 0 ? std::clamp(((at.x() - a.x()) * (b.x() - a.x()) + (at.y() - a.y()) * (b.y() - a.y())) / L2, 0.0, 1.0) : 0;
                    const QPointF q(a.x() + t * (b.x() - a.x()), a.y() + t * (b.y() - a.y()));
                    const double d = std::hypot(q.x() - at.x(), q.y() - at.y());
                    if (d < bd) bd = d, best = id;
                }
            }
        return best;
    }
    // A point on an entry's line (between the first two axes) for tests and the control channel.
    std::optional<QPointF> pointOn(int id)
    {
        bounds();
        const ex::Entry* e = cat.find(id);
        if (!e) return std::nullopt;
        const auto pts = lineOf(*e);
        if (pts.size() < 2) return std::nullopt;
        return QPointF((pts[0].x() * 3 + pts[1].x()) / 4, (pts[0].y() * 3 + pts[1].y()) / 4);
    }

protected:
    std::vector<double> lo, hi;
    void bounds()
    {
        const int n = columnCount();
        lo.assign(size_t(n), 1e300);
        hi.assign(size_t(n), -1e300);
        for (int id : ids)
            if (const ex::Entry* e = cat.find(id))
                for (int c = 0; c < n; ++c) lo[size_t(c)] = std::min(lo[size_t(c)], valueOf(*e, c)), hi[size_t(c)] = std::max(hi[size_t(c)], valueOf(*e, c));
        for (int c = 0; c < n; ++c)
            if (lo[size_t(c)] > hi[size_t(c)]) lo[size_t(c)] = 0, hi[size_t(c)] = 1;
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), Qt::white);
        bounds();
        const QRectF r = plotRect();
        const int n = columnCount();
        if (n == 0 || ids.empty()) {
            p.setPen(kSoft);
            p.drawText(rect(), Qt::AlignCenter, qtr("Parallel coordinates: an axis a column, a line a solution."));
            return;
        }
        QFont small = p.font();
        small.setPointSizeF(std::max(7.0, small.pointSizeF() - 2));
        for (int pass = 0; pass < 2; ++pass)
            for (int id : ids) {
                const ex::Entry* e = cat.find(id);
                if (!e) continue;
                const bool hot = id == selected || e->picked;
                if (hot != (pass == 1)) continue;
                const auto pts = lineOf(*e);
                QPainterPath path(pts[0]);
                for (size_t i = 1; i < pts.size(); ++i) path.lineTo(pts[i]);
                QColor c = e->cluster >= 0 ? exploreClusterColour(e->cluster) : QColor(222, 110, 60);
                if (!hot) c.setAlpha(e->pareto ? 150 : 60);
                p.setPen(QPen(id == selected ? kInk : e->picked ? kPick : c, hot ? 2.4 : 1.1));
                p.setBrush(Qt::NoBrush);
                p.drawPath(path);
            }
        p.setFont(small);
        for (int c = 0; c < n; ++c) {
            const double x = n > 1 ? r.left() + r.width() * c / (n - 1) : r.center().x();
            const bool metric = size_t(c) < cat.metricNames.size();
            p.setPen(QPen(metric ? kInk : kSoft, metric ? 1.6 : 1));
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
            const int goal = size_t(c) < cat.metricGoals.size() ? cat.metricGoals[size_t(c)] : 0;
            const double top = goal < 0 ? lo[size_t(c)] : hi[size_t(c)], bottom = goal < 0 ? hi[size_t(c)] : lo[size_t(c)];
            p.setPen(kInk);
            QString name = columnName(c);
            if (goal) name += goal > 0 ? QStringLiteral(" ↑") : QStringLiteral(" ↓");
            p.drawText(QRectF(x - 60, 2, 120, 14), Qt::AlignCenter, name);
            p.setPen(kSoft);
            p.drawText(QRectF(x - 60, 15, 120, 13), Qt::AlignCenter, num(top));
            p.drawText(QRectF(x - 60, r.bottom() + 4, 120, 14), Qt::AlignCenter, num(bottom));
        }
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (const int id = idNear(e->position()); id && clicked) clicked(id);
    }
};

}  // namespace

// ---------------------------------------------------------------- the sheet of thumbnails

QImage exploreSheet(const ex::Catalogue& c, const std::vector<int>& ids, int columns, const QString& title)
{
    const int n = int(ids.size());
    if (n == 0) return {};
    const int cols = columns > 0 ? columns : std::min(n, n <= 4 ? n : n <= 9 ? 3 : n <= 16 ? 4 : 6);
    const int rows = (n + cols - 1) / cols;
    const int cw = 200, ch = 236, top = title.isEmpty() ? 8 : 36;
    QImage im(cols * cw + 8, rows * ch + top + 8, QImage::Format_ARGB32);
    im.fill(QColor(250, 251, 253));
    QPainter p(&im);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f = QApplication::font();
    if (!title.isEmpty()) {
        f.setPixelSize(16);
        f.setBold(true);
        p.setFont(f);
        p.setPen(kInk);
        p.drawText(QRect(12, 6, im.width() - 24, 24), Qt::AlignLeft | Qt::AlignVCenter, title);
    }
    for (int i = 0; i < n; ++i) {
        const ex::Entry* e = c.find(ids[size_t(i)]);
        if (!e) continue;
        const QRect r(8 + (i % cols) * cw, top + (i / cols) * ch, cw - 8, ch - 8);
        p.setPen(QPen(e->picked ? kPick : kLine, e->picked ? 3 : 1));
        p.setBrush(Qt::white);
        p.drawRoundedRect(r, 6, 6);
        if (e->cluster >= 0) {
            p.setPen(Qt::NoPen);
            p.setBrush(exploreClusterColour(e->cluster));
            p.drawRoundedRect(QRect(r.left(), r.top(), r.width(), 7), 3, 3);
        }
        const QImage t = thumbOf(*e);
        if (!t.isNull()) p.drawImage(QRect(r.left() + 6, r.top() + 10, r.width() - 12, r.width() - 12), t);
        f.setPixelSize(13);
        f.setBold(true);
        p.setFont(f);
        p.setPen(kInk);
        QString head = QStringLiteral("#%1").arg(e->id);
        if (e->cluster >= 0) head += QStringLiteral("  ") + qtr("cluster %1", e->cluster + 1);
        if (e->pareto) head += QStringLiteral("  ◆");
        p.drawText(QRect(r.left() + 8, r.top() + r.width() - 4, r.width() - 16, 16), Qt::AlignLeft | Qt::AlignVCenter, head);
        f.setBold(false);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(QColor(90, 96, 106));
        for (size_t m = 0; m < e->metrics.size() && m < 3; ++m) {
            const QString line = QStringLiteral("%1 %2").arg(m < c.metricNames.size() ? QString::fromStdString(c.metricNames[m]) : QString(), num(e->metrics[m]));
            p.drawText(QRect(r.left() + 8, r.top() + r.width() + 12 + int(m) * 13, r.width() - 16, 13), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(line, Qt::ElideRight, r.width() - 16));
        }
    }
    return im;
}

// ---------------------------------------------------------------- the window

class ExploreWindow : public QDialog {
public:
    ExploreWindow(NodeEditorWindow* editor, NodeId solver) : QDialog(editor), m_editor(editor), m_id(solver)
    {
        setWindowTitle(qtr("Explore Design Space"));
        setObjectName(QStringLiteral("exploreWindow"));
        setAttribute(Qt::WA_DeleteOnClose, false);
        auto* top = new QVBoxLayout(this);
        m_tabs = new QTabWidget;
        top->addWidget(m_tabs, 1);

        // Pareto
        auto* pareto = new QWidget;
        auto* pl = new QVBoxLayout(pareto);
        auto* prow = new QHBoxLayout;
        m_population = new QSpinBox;
        m_population->setRange(4, 1000);
        m_population->setValue(32);
        m_generations = new QSpinBox;
        m_generations->setRange(1, 5000);
        m_generations->setValue(25);
        m_seed = new QSpinBox;
        m_seed->setRange(0, 1000000);
        m_seed->setValue(1);
        m_xAxis = new QComboBox;
        m_yAxis = new QComboBox;
        for (auto [label, w] : std::initializer_list<std::pair<QString, QWidget*>>{{qtr("Population"), m_population}, {qtr("Generations"), m_generations},
                                                                                    {qtr("Seed"), m_seed}, {qtr("X"), m_xAxis}, {qtr("Y"), m_yAxis}}) {
            prow->addWidget(new QLabel(label));
            prow->addWidget(w);
        }
        m_runPareto = new QPushButton(qtr("Find Pareto Front"));
        m_runPareto->setObjectName(QStringLiteral("exploreRunPareto"));
        m_stop = new QPushButton(qtr("Stop"));
        prow->addStretch(1);
        prow->addWidget(m_runPareto);
        prow->addWidget(m_stop);
        pl->addLayout(prow);
        auto* charts = new QHBoxLayout;
        m_scatter = new ObjectiveScatter;
        m_scatter->setObjectName(QStringLiteral("exploreScatter"));
        m_parallel = new ParallelCoords;
        m_parallel->setObjectName(QStringLiteral("exploreParallel"));
        charts->addWidget(m_scatter, 1);
        charts->addWidget(m_parallel, 1);
        pl->addLayout(charts, 1);
        m_tabs->addTab(pareto, qtr("Pareto"));

        // Interactive
        auto* inter = new QWidget;
        auto* il = new QVBoxLayout(inter);
        auto* irow = new QHBoxLayout;
        m_count = new QSpinBox;
        m_count->setRange(2, 64);
        m_count->setValue(12);
        m_mutation = new QDoubleSpinBox;
        m_mutation->setRange(0, 1);
        m_mutation->setSingleStep(0.05);
        m_mutation->setValue(0.12);
        irow->addWidget(new QLabel(qtr("Count")));
        irow->addWidget(m_count);
        irow->addWidget(new QLabel(qtr("Mutation")));
        irow->addWidget(m_mutation);
        irow->addStretch(1);
        m_newGen = new QPushButton(qtr("New Generation"));
        m_breed = new QPushButton(qtr("Breed from Picked"));
        m_breed->setObjectName(QStringLiteral("exploreBreed"));
        irow->addWidget(m_newGen);
        irow->addWidget(m_breed);
        il->addLayout(irow);
        m_genGrid = new ThumbGrid;
        m_genGrid->setObjectName(QStringLiteral("exploreGenerationGrid"));
        auto* gs = new QScrollArea;
        gs->setWidgetResizable(true);
        gs->setWidget(m_genGrid);
        il->addWidget(gs, 1);
        il->addWidget(new QLabel(qtr("Click the ones you like (picked: red), then Breed from Picked. Double-click one to switch the graph to it.")));
        m_tabs->addTab(inter, qtr("Interactive"));

        // Catalogue
        auto* cat = new QWidget;
        auto* cl = new QVBoxLayout(cat);
        auto* crow = new QHBoxLayout;
        m_filter = new QLineEdit;
        m_filter->setObjectName(QStringLiteral("exploreFilter"));
        m_filter->setPlaceholderText(qtr("Filter, e.g. Area > 1000 and Facade < 3000"));
        m_k = new QSpinBox;
        m_k->setRange(0, 12);
        m_k->setSpecialValueText(qtr("auto"));
        m_k->setMinimumWidth(80);
        auto* clusterBtn = new QPushButton(qtr("Cluster"));
        crow->addWidget(m_filter, 1);
        crow->addWidget(new QLabel(qtr("Clusters")));
        crow->addWidget(m_k);
        crow->addWidget(clusterBtn);
        cl->addLayout(crow);
        m_catGrid = new ThumbGrid;
        m_catGrid->setObjectName(QStringLiteral("exploreCatalogueGrid"));
        m_catGrid->showClusters = true;
        auto* cs = new QScrollArea;
        cs->setWidgetResizable(true);
        cs->setWidget(m_catGrid);
        cl->addWidget(cs, 1);
        auto* brow = new QHBoxLayout;
        auto* restoreBtn = new QPushButton(qtr("Restore"));
        auto* optionsBtn = new QPushButton(qtr("To Design Options"));
        auto* assetBtn = new QPushButton(qtr("Save as Asset"));
        auto* clearBtn = new QPushButton(qtr("Clear Catalogue"));
        for (QPushButton* b : {restoreBtn, optionsBtn, assetBtn}) brow->addWidget(b);
        brow->addStretch(1);
        brow->addWidget(clearBtn);
        cl->addLayout(brow);
        m_tabs->addTab(cat, qtr("Catalogue"));

        m_status = new QLabel;
        m_status->setWordWrap(true);
        top->addWidget(m_status);

        connect(m_runPareto, &QPushButton::clicked, this, [this] {
            Args a;
            a.population = m_population->value();
            a.generations = m_generations->value();
            a.seed = unsigned(m_seed->value());
            startPareto(a);
        });
        connect(m_stop, &QPushButton::clicked, this, [this] { m_stopFlag = true; });
        connect(m_newGen, &QPushButton::clicked, this, [this] { startInteractive(m_count->value(), m_mutation->value(), false, true); });
        connect(m_breed, &QPushButton::clicked, this, [this] { startInteractive(m_count->value(), m_mutation->value(), true, false); });
        connect(clusterBtn, &QPushButton::clicked, this, [this] { clusterNow(m_k->value(), m_filter->text(), 1); });
        connect(m_filter, &QLineEdit::returnPressed, this, [this] { refresh(); });
        connect(restoreBtn, &QPushButton::clicked, this, [this] {
            if (m_catGrid->selected.empty()) say(qtr("Click a solution in the catalogue first."));
            else restore(*m_catGrid->selected.begin());
        });
        connect(optionsBtn, &QPushButton::clicked, this, [this] {
            std::vector<int> ids(m_catGrid->selected.begin(), m_catGrid->selected.end());
            if (ids.empty()) ids = catalogue().picked();
            if (ids.empty()) say(qtr("Click solutions in the catalogue (or pick some) first."));
            else toOptions(ids, QStringLiteral("Explore"));
        });
        connect(assetBtn, &QPushButton::clicked, this, [this] {
            QString why;
            if (m_catGrid->selected.empty()) say(qtr("Click a solution in the catalogue first."));
            else toAsset(*m_catGrid->selected.begin(), {}, &why);
        });
        connect(clearBtn, &QPushButton::clicked, this, [this] { clear(); });
        auto axisChanged = [this] {
            m_scatter->xCol = std::max(0, m_xAxis->currentIndex());
            m_scatter->yCol = std::max(0, m_yAxis->currentIndex());
            m_scatter->update();
        };
        connect(m_xAxis, qOverload<int>(&QComboBox::activated), this, axisChanged);
        connect(m_yAxis, qOverload<int>(&QComboBox::activated), this, axisChanged);
        m_scatter->clicked = [this](int id) { restore(id); };
        m_parallel->clicked = [this](int id) { restore(id); };
        m_genGrid->clicked = [this](int id, bool twice) {
            if (twice) restore(id);
            else togglePick(id);
        };
        m_catGrid->clicked = [this](int id, bool twice) {
            if (twice) {
                restore(id);
                return;
            }
            m_catGrid->selected = {id};
            m_catGrid->update();
        };
        resize(1040, 680);
        refresh();
    }
    ~ExploreWindow() override
    {
        m_stopFlag = true;
        if (m_thread.joinable()) m_thread.join();
    }

    struct Args {
        int population = 32, generations = 25;
        unsigned seed = 1;
        int show = 4;          // representatives answered
        bool fromPicks = true; // the picks seed the first population
        int keep = 40;         // front members kept in the catalogue (evenly along the front)
        std::string niching = "auto";  // card 77J: auto | crowding | reference (NSGA-III)
    };

    NodeId solver() const { return m_id; }
    bool running() const { return m_running; }
    QString status() const { return m_status->text(); }
    const QJsonObject& lastRun() const { return m_last; }
    QTabWidget* tabs() const { return m_tabs; }
    ObjectiveScatter* scatter() const { return m_scatter; }
    ParallelCoords* parallel() const { return m_parallel; }
    ThumbGrid* generationGrid() const { return m_genGrid; }
    ThumbGrid* catalogueGrid() const { return m_catGrid; }

    ex::Catalogue catalogue() const
    {
        const Node* n = m_editor->rootGraph().node(m_id) ? m_editor->rootGraph().node(m_id) : m_editor->graph().node(m_id);
        return n ? ex::catalogueOf(*n) : ex::Catalogue{};
    }
    Graph& graph() { return m_editor->graph().node(m_id) ? m_editor->graph() : m_editor->rootGraph(); }

    // The entries shown as the current interactive generation: the last one of the last interactive round.
    std::vector<int> currentGeneration(const ex::Catalogue& c) const
    {
        int round = -1, gen = -1;
        for (const ex::Entry& e : c.entries)
            if (e.source == "interactive" && (e.round > round || (e.round == round && e.generation > gen))) round = e.round, gen = e.generation;
        std::vector<int> ids;
        for (const ex::Entry& e : c.entries)
            if (e.source == "interactive" && e.round == round && e.generation == gen) ids.push_back(e.id);
        return ids;
    }
    // The front of the last Pareto round (and every entry of that round, drawn faint).
    std::vector<int> lastFront(const ex::Catalogue& c, std::vector<int>* all = nullptr) const
    {
        int round = -1;
        for (const ex::Entry& e : c.entries)
            if (e.source == "pareto") round = std::max(round, e.round);
        std::vector<int> ids;
        for (const ex::Entry& e : c.entries) {
            if (all && !c.metricNames.empty()) all->push_back(e.id);
            if (e.source == "pareto" && e.round == round && e.pareto) ids.push_back(e.id);
        }
        return ids;
    }

    void refresh()
    {
        const ex::Catalogue c = catalogue();
        // Axes: objectives (and metrics) by name.
        const int xs = m_xAxis->currentIndex(), ys = m_yAxis->currentIndex();
        QStringList names;
        for (const auto& m : c.metricNames) names << QString::fromStdString(m);
        if (names != m_axisNames) {
            m_axisNames = names;
            m_xAxis->clear();
            m_yAxis->clear();
            m_xAxis->addItems(names);
            m_yAxis->addItems(names);
            m_xAxis->setCurrentIndex(names.isEmpty() ? -1 : 0);
            m_yAxis->setCurrentIndex(names.size() > 1 ? 1 : names.isEmpty() ? -1 : 0);
        } else {
            m_xAxis->setCurrentIndex(xs);
            m_yAxis->setCurrentIndex(ys);
        }
        m_scatter->cat = c;
        m_scatter->xCol = std::max(0, m_xAxis->currentIndex());
        m_scatter->yCol = std::max(0, m_yAxis->currentIndex());
        const auto front = lastFront(c);
        m_scatter->front = std::set<int>(front.begin(), front.end());
        m_scatter->ids.clear();
        for (const ex::Entry& e : c.entries)
            if (e.metrics.size() == c.metricNames.size()) m_scatter->ids.push_back(e.id);
        m_scatter->update();
        m_parallel->cat = c;
        m_parallel->ids = front.empty() ? m_scatter->ids : front;
        m_parallel->update();
        m_genGrid->cat = c;
        m_genGrid->ids = currentGeneration(c);
        m_genGrid->relayout();
        m_catGrid->cat = c;
        std::string why;
        m_catGrid->ids = ex::filterIds(c, m_filter->text().toStdString(), &why);
        if (!why.empty()) say(qtr("Filter: %1", QString::fromStdString(why)));
        std::set<int> keep;
        for (int id : m_catGrid->selected)
            if (c.find(id)) keep.insert(id);
        m_catGrid->selected = keep;
        m_catGrid->relayout();
        m_breed->setEnabled(!m_running);
        m_newGen->setEnabled(!m_running);
        m_runPareto->setEnabled(!m_running);
    }

    // ---- the operations (the buttons and the control channel)

    bool startPareto(const Args& a)
    {
        if (m_running) return say(qtr("A run is under way.")), false;
        QString why;
        auto genes = genesNow(&why);
        if (genes.empty()) return say(why), false;
        const ex::Catalogue c = catalogue();
        Job job;
        job.pareto = true;
        job.args = a;
        job.genes = genes;
        job.current = evolve::currentGenes(graph(), genes);
        if (a.fromPicks && sameGenes(c, genes))
            for (int id : c.picked())
                if (const ex::Entry* e = c.find(id)) job.seeds.push_back(e->params);
        say(qtr("Searching for the Pareto front: %1 genes, %2 generations of %3 ...", int(genes.size()), a.generations, a.population));
        return launch(std::move(job));
    }
    // An interactive generation: bred from the picks (`fromPicks`, when there are some), else spread over the ranges.
    // `newRound`: a new round of the catalogue (op=run), else the next generation of the round.
    bool startInteractive(int count, double mutation, bool fromPicks, bool newRound, unsigned seed = 0)
    {
        if (m_running) return say(qtr("A run is under way.")), false;
        QString why;
        auto genes = genesNow(&why);
        if (genes.empty()) return say(why), false;
        const ex::Catalogue c = catalogue();
        std::vector<std::vector<double>> picks;
        if (fromPicks && sameGenes(c, genes))
            for (int id : c.picked())
                if (const ex::Entry* e = c.find(id)) picks.push_back(e->params);
        if (fromPicks && picks.empty() && !newRound) return say(qtr("Pick a few solutions first (click their pictures).")), false;
        Job job;
        job.genes = genes;
        job.current = evolve::currentGenes(graph(), genes);
        job.newRound = newRound || c.mode != "interactive";
        int gen = 0;
        if (!job.newRound)
            for (const ex::Entry& e : c.entries)
                if (e.source == "interactive" && e.round == c.round) gen = std::max(gen, e.generation + 1);
        job.generation = gen;
        const unsigned s = seed ? seed : unsigned(1 + c.round * 1009 + gen * 31);
        job.genomes = picks.empty() ? ex::firstGeneration(genes, count, s) : ex::breed(genes, picks, count, mutation, s, true);
        job.bred = !picks.empty();
        job.pickedIds = c.picked();
        say(picks.empty() ? qtr("Drawing a generation of %1 ...", count) : qtr("Breeding %1 from %2 picked ...", count, int(picks.size())));
        return launch(std::move(job));
    }

    void setPicks(const std::vector<int>& ids, bool add)
    {
        ex::Catalogue c = catalogue();
        for (ex::Entry& e : c.entries) {
            const bool in = std::find(ids.begin(), ids.end(), e.id) != ids.end();
            e.picked = add ? (e.picked || in) : in;
        }
        store(c, QString());
        refresh();
    }
    void togglePick(int id)
    {
        ex::Catalogue c = catalogue();
        if (ex::Entry* e = c.find(id)) e->picked = !e->picked;
        store(c, QString());
        refresh();
        say(qtr("%1 picked.", int(c.picked().size())));
    }

    bool restore(int id)
    {
        const ex::Catalogue c = catalogue();
        const ex::Entry* e = c.find(id);
        if (!e) return say(qtr("No solution #%1 in the catalogue.", id)), false;
        QString why;
        auto genes = genesNow(&why);
        if (genes.empty()) return say(why), false;
        if (!sameGenes(c, genes) || genes.size() != e->params.size()) return say(qtr("The genes changed since this solution was found.")), false;
        const auto values = e->params;
        m_editor->edit(qtr("Restore Solution"), [&] { evolve::setGenes(graph(), genes, values); });
        m_scatter->selected = m_parallel->selected = id;
        m_scatter->update();
        m_parallel->update();
        say(qtr("Switched to solution #%1: %2", id, QString::fromStdString(ex::entryLine(c, *e))));
        return true;
    }

    ex::Clusters clusterNow(int k, const QString& filter, unsigned seed)
    {
        ex::Catalogue c = catalogue();
        std::string why;
        const auto ids = ex::filterIds(c, filter.toStdString(), &why);
        if (!why.empty()) {
            say(qtr("Filter: %1", QString::fromStdString(why)));
            return {};
        }
        const ex::Clusters cl = ex::cluster(c, ids, k, seed);
        m_k->setValue(k);
        ex::applyClusters(c, cl);
        store(c, qtr("Cluster Solutions"));
        refresh();
        say(qtr("%1 solutions in %2 clusters (silhouette %3).", int(cl.ids.size()), cl.k, QString::number(cl.silhouette, 'f', 2)));
        return cl;
    }

    // Each solution computed on a copy of the graph, its shown geometry baked as an option of `group` (51C).
    int toOptions(const std::vector<int>& ids, const QString& group, QString* why = nullptr)
    {
        const ex::Catalogue c = catalogue();
        std::vector<NodeEditorWindow::Hooks::OptionBake> options;
        for (int id : ids) {
            const ex::Entry* e = c.find(id);
            if (!e) continue;
            auto geo = geometryOf(*e, why);
            if (geo.empty()) continue;
            options.push_back({QStringLiteral("S%1").arg(id).toStdString(), ex::entryLine(c, *e), std::move(geo)});
        }
        if (options.empty()) {
            if (why && why->isEmpty()) *why = qtr("No geometry to keep (link what to show to the solver's Show input).");
            if (why) say(*why);
            return 0;
        }
        const int made = m_editor->saveDesignOptions(group.toStdString(), options);
        if (made < 0) {
            if (why) *why = qtr("This window cannot save design options.");
            return 0;
        }
        say(qtr("%1 solutions saved as design options of %2.", made, group));
        return made;
    }
    QString toAsset(int id, const QString& nameIn, QString* why)
    {
        const ex::Catalogue c = catalogue();
        const ex::Entry* e = c.find(id);
        if (!e) return *why = qtr("No solution #%1 in the catalogue.", id), say(*why), QString();
        if (!exploreHooks().saveAsset) return *why = qtr("Saving assets needs the main window."), say(*why), QString();
        auto geo = geometryOf(*e, why);
        if (geo.empty()) {
            if (why->isEmpty()) *why = qtr("No geometry to keep (link what to show to the solver's Show input).");
            say(*why);
            return {};
        }
        const QString name = nameIn.isEmpty() ? QStringLiteral("%1 #%2").arg(QString::fromStdString(c.name)).arg(id) : nameIn;
        const QString key = exploreHooks().saveAsset(name, geo, {QStringLiteral("explore"), QString::fromStdString(c.name)},
                                                     QString::fromStdString(ex::entryLine(c, *e)), why);
        if (!key.isEmpty()) say(qtr("Solution #%1 saved as the asset %2.", id, key));
        else say(*why);
        return key;
    }
    void clear()
    {
        ex::Catalogue c = catalogue();
        c.entries.clear();
        c.k = 0;
        store(c, qtr("Clear Catalogue"));
        refresh();
        say(qtr("The catalogue is empty."));
    }
    bool say(const QString& s)
    {
        m_status->setText(s);
        m_editor->say(s);
        return true;
    }

private:
    struct Job {
        bool pareto = false;
        Args args;
        std::vector<evolve::Gene> genes;
        std::vector<double> current;
        std::vector<std::vector<double>> seeds, genomes;
        bool newRound = true, bred = false;
        int generation = 0;
        std::vector<int> pickedIds;
    };
    struct Result {
        Job job;
        std::vector<ex::Objective> objectives;
        std::vector<std::string> metricNames;
        ex::ParetoRecord record;
        std::vector<ex::Entry> entries;
        QString error;
        double seconds = 0;
        bool stopped = false;
    };

    bool sameGenes(const ex::Catalogue& c, const std::vector<evolve::Gene>& genes) const
    {
        if (c.paramNames.size() != genes.size()) return false;
        for (size_t i = 0; i < genes.size(); ++i)
            if (c.paramNames[i] != genes[i].label) return false;
        return true;
    }
    std::vector<evolve::Gene> genesNow(QString* why)
    {
        std::string w;
        if (!graph().node(m_id)) return *why = qtr("The solver node is gone."), std::vector<evolve::Gene>{};
        auto genes = evolve::solverGenes(graph(), m_id, &w);
        if (genes.empty()) *why = QString::fromStdString(w);
        else if (!graph().linkInto(m_id, "Fitness")) *why = qtr("Link the numbers to make small or large (the objectives) to Fitness."), genes.clear();
        return genes;
    }
    dn::nodes::EvalContext workerContext(const dn::Document* scratch)
    {
        dn::nodes::EvalContext ctx;
        ctx.model = scratch;
        ctx.progress = [this](const std::string&, double) { return !m_stopFlag.load(); };
        ctx.runOnMain = [this](const NodeKind& k, RunArgs& a, std::string& error) {
            bool ok = false;
            auto run = [&] {
                dn::nodes::EvalContext here;
                here.model = nodeInputsModel();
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
    // A solution's shown geometry, computed on a copy of the graph here.
    std::vector<std::shared_ptr<const ON_Geometry>> geometryOf(const ex::Entry& e, QString* why)
    {
        QString w;
        auto genes = genesNow(&w);
        if (genes.empty() || genes.size() != e.params.size()) {
            if (why) *why = w.isEmpty() ? qtr("The genes changed since this solution was found.") : w;
            return {};
        }
        Graph copy(graph());
        dn::Document scratch;
        dn::nodes::EvalContext ctx;
        ctx.model = nodeInputsModel() ? nodeInputsModel() : &scratch;
        return ex::evaluate(copy, m_id, genes, e.params, ctx).geometry;
    }
    void store(const ex::Catalogue& c, const QString& step, const std::map<std::string, std::string>& more = {})
    {
        m_editor->edit(step, [&] {
            Graph& g = graph();
            ex::storeCatalogue(g, m_id, c);
            for (const auto& [k, v] : more) g.setProp(m_id, k, v, false);
        });
    }

    bool launch(Job job)
    {
        m_stopFlag = false;
        m_running = true;
        refresh();
        auto copy = std::make_shared<Graph>(graph());
        auto scratch = std::make_shared<dn::Document>();
        if (const dn::Document* d = nodeInputsModel()) {
            scratch->setUnits(d->units());
            scratch->setAbsoluteTolerance(d->absoluteTolerance());
        }
        if (m_thread.joinable()) m_thread.join();
        m_thread = std::thread([this, copy, scratch, job] {
            const auto t0 = std::chrono::steady_clock::now();
            Result res;
            res.job = job;
            dn::nodes::EvalContext ctx = workerContext(scratch.get());
            ctx.cancel = &m_stopFlag;
            const NodeId id = m_id;
            // The objectives and metrics as the graph gives them now.
            const ex::Evaluated first = ex::evaluate(*copy, id, job.genes, job.current, ctx);
            res.objectives = ex::objectivesOf(*copy, id, int(first.objectives.size()));
            for (const auto& [name, v] : ex::metricValues(*copy, id)) res.metricNames.push_back(name);
            if (!first.ok) res.error = qtr("The solver's Fitness gets no number: link the objectives to it.");
            std::vector<std::vector<double>> genomes = job.genomes;
            if (res.error.isEmpty() && job.pareto) {
                ex::ParetoSettings s;
                s.population = job.args.population;
                s.generations = job.args.generations;
                s.seed = job.args.seed;
                s.seeds = job.seeds;
                s.archive = std::max(job.args.keep * 2, 60);
                s.niching = job.args.niching;  // card 77J
                auto fit = ex::graphObjectives(*copy, id, job.genes, ctx);
                QElapsedTimer shown;
                shown.start();
                res.record = ex::runPareto(s, job.genes, res.objectives, fit, [this, &shown](int gen, const ex::ParetoRecord& r) {
                    if (shown.elapsed() > 200) {
                        shown.restart();
                        const int size = int(r.front.size());
                        QMetaObject::invokeMethod(this, [this, gen, size] { say(qtr("Generation %1: %2 on the front ...", gen + 1, size)); }, Qt::QueuedConnection);
                    }
                    return !m_stopFlag.load();
                });
                res.stopped = res.record.stopped;
                // At most `keep` of the front, evenly along it (it is sorted by the first objective).
                const auto& f = res.record.front;
                const size_t keep = size_t(std::max(2, job.args.keep));
                for (size_t i = 0; i < f.size() && genomes.size() < keep; ++i) {
                    const size_t at = f.size() <= keep ? i : size_t(std::llround(double(i) * double(f.size() - 1) / double(keep - 1)));
                    if (at < f.size() && (genomes.empty() || genomes.back() != f[at].genes)) genomes.push_back(f[at].genes);
                }
            }
            // Every solution computed first, then drawn at one scale (so a bigger mass looks bigger).
            std::vector<ex::Evaluated> evs;
            std::vector<std::vector<double>> values;
            if (res.error.isEmpty())
                for (size_t i = 0; i < genomes.size() && !m_stopFlag.load(); ++i) {
                    evs.push_back(ex::evaluate(*copy, id, job.genes, genomes[i], ctx));
                    values.push_back(evolve::currentGenes(*copy, job.genes));
                }
            std::vector<std::vector<std::shared_ptr<const ON_Geometry>>> sets;
            for (const auto& ev : evs) sets.push_back(ev.geometry);
            const double span = ex::commonSpan(sets);
            if (res.error.isEmpty())
                for (size_t i = 0; i < evs.size(); ++i) {
                    const ex::Evaluated& ev = evs[i];
                    if (!ev.ok) continue;
                    ex::Entry e = ex::makeEntry(ev, values[i], 96, span);
                    e.source = job.pareto ? "pareto" : "interactive";
                    e.pareto = job.pareto;
                    e.generation = job.pareto ? 0 : job.generation;
                    if (job.pareto)
                        for (const auto& s : res.record.front)
                            if (s.genes == genomes[i]) e.generation = s.generation;
                    res.entries.push_back(std::move(e));
                }
            if (m_stopFlag.load()) res.stopped = true;
            res.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            QMetaObject::invokeMethod(this, [this, res] { finished(res); }, Qt::QueuedConnection);
        });
        return true;
    }

    void finished(const Result& r)
    {
        if (m_thread.joinable()) m_thread.join();
        m_running = false;
        m_last = QJsonObject{};
        if (!r.error.isEmpty()) {
            say(r.error);
            m_last = {{"ok", false}, {"error", r.error}};
            refresh();
            return;
        }
        ex::Catalogue c = catalogue();
        const bool kept = ex::prepareCatalogue(c, r.job.genes, r.objectives, r.metricNames);
        const bool newRound = r.job.pareto || r.job.newRound || !kept;
        if (newRound) ++c.round;
        c.mode = r.job.pareto ? "pareto" : "interactive";
        // Picks used to breed are let go (the new generation is picked from next); a Pareto round keeps them.
        if (!r.job.pareto && r.job.bred)
            for (ex::Entry& e : c.entries) e.picked = false;
        std::vector<int> ids;
        for (ex::Entry e : r.entries) {
            e.round = c.round;
            if (!r.job.pareto && !newRound) e.generation = r.job.generation;
            if (!r.job.pareto && newRound) e.generation = 0;
            const int id = c.add(std::move(e));
            if (ex::Entry* x = c.find(id)) {
                x->round = c.round;
                if (!r.job.pareto) x->source = "interactive", x->generation = newRound ? 0 : r.job.generation;
                else x->source = "pareto", x->pareto = true;
            }
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        }
        std::map<std::string, std::string> more;
        if (r.job.pareto) ex::frontToProps(r.record, more);
        store(c, r.job.pareto ? qtr("Pareto Front") : qtr("Interactive Generation"), more);
        // Representatives of what this run made (the AI shows these to the user).
        const std::vector<int> reps = ex::representatives(c, ids, std::max(1, r.job.args.show), r.job.args.seed);
        refresh();
        m_last = QJsonObject{{"ok", true},
                             {"mode", QString::fromStdString(c.mode)},
                             {"round", c.round},
                             {"evaluations", r.record.evaluations},
                             {"front_size", int(r.record.front.size())},
                             {"hypervolume", r.record.hypervolume},  // card 77J
                             {"niching", QString::fromStdString(r.record.niching)},
                             {"seconds", std::round(r.seconds * 100) / 100},
                             {"stopped", r.stopped}};
        if (!r.record.hvReference.empty()) {
            QJsonArray ref, hist;
            for (double v : r.record.hvReference) ref.append(v);
            for (double v : r.record.hvHistory) hist.append(v);
            m_last["hypervolume_reference"] = ref;
            m_last["hypervolume_history"] = hist;
        }
        QJsonArray made, rep;
        for (int id : ids) made.append(id);
        for (int id : reps) rep.append(id);
        m_last["ids"] = made;
        m_last["representatives"] = rep;
        if (r.job.pareto)
            say(qtr("%1: %2 solutions on the Pareto front (%3 computed, %4 s); %5 kept in the catalogue (round %6).",
                    r.stopped ? qtr("Stopped") : qtr("Done"), int(r.record.front.size()), r.record.evaluations, QString::number(r.seconds, 'f', 1),
                    int(ids.size()), c.round) +
                QStringLiteral(" ") + qtr("Hypervolume %1.", QString::number(r.record.hypervolume, 'g', 5)));
        else
            say(qtr("Generation %1 of round %2: %3 solutions%4. Click the ones you like, then Breed from Picked.", newRound ? 0 : r.job.generation, c.round,
                    int(ids.size()), r.job.bred ? qtr(" bred from %1 picked", int(r.job.pickedIds.size())) : QString()));
    }

    NodeEditorWindow* m_editor;
    NodeId m_id;
    QTabWidget* m_tabs;
    QSpinBox *m_population, *m_generations, *m_seed, *m_count, *m_k;
    QDoubleSpinBox* m_mutation;
    QComboBox *m_xAxis, *m_yAxis;
    QStringList m_axisNames;
    QPushButton *m_runPareto, *m_stop, *m_newGen, *m_breed;
    ObjectiveScatter* m_scatter;
    ParallelCoords* m_parallel;
    ThumbGrid *m_genGrid, *m_catGrid;
    QLineEdit* m_filter;
    QLabel* m_status;
    std::thread m_thread;
    std::atomic<bool> m_stopFlag{false};
    bool m_running = false;
    QJsonObject m_last;
};

namespace {
std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<ExploreWindow>>& exploreWindows()
{
    static std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<ExploreWindow>> w;
    return w;
}

QString pngBase64(const QImage& im)
{
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    im.save(&buf, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

QJsonObject entryJson(const ex::Catalogue& c, const ex::Entry& e)
{
    QJsonObject params, metrics;
    for (size_t i = 0; i < e.params.size() && i < c.paramNames.size(); ++i) params[QString::fromStdString(c.paramNames[i])] = e.params[i];
    for (size_t i = 0; i < e.metrics.size() && i < c.metricNames.size(); ++i) metrics[QString::fromStdString(c.metricNames[i])] = e.metrics[i];
    QJsonObject o{{"id", e.id},           {"round", e.round},     {"source", QString::fromStdString(e.source)}, {"generation", e.generation},
                  {"params", params},     {"metrics", metrics},   {"line", QString::fromStdString(ex::entryLine(c, e))}};
    if (e.pareto) o["front"] = true;
    if (e.picked) o["picked"] = true;
    if (e.cluster >= 0) o["cluster"] = e.cluster + 1;
    o["thumbnail"] = !e.thumbnail.empty();
    return o;
}

std::vector<int> idsOf(const QJsonValue& v)
{
    std::vector<int> out;
    if (v.isArray())
        for (const auto& x : v.toArray()) out.push_back(x.toVariant().toInt());
    else if (!v.isUndefined() && !v.isNull()) out.push_back(v.toVariant().toInt());
    return out;
}

void waitFor(ExploreWindow* w)
{
    QElapsedTimer t;
    t.start();
    while (w->running() && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 20);
}
}  // namespace

ExploreWindow* showExploreWindow(NodeEditorWindow* editor, NodeId solver, bool show)
{
    QPointer<ExploreWindow>& w = exploreWindows()[{editor, solver}];
    if (!w) w = new ExploreWindow(editor, solver);
    else if (!w->running()) w->refresh();
    if (!show) return w;
    w->show();
    w->raise();
    w->activateWindow();
    return w;
}

QWidget* showExploreWidget(NodeEditorWindow* editor, NodeId solver, bool show) { return showExploreWindow(editor, solver, show); }

NodeId exploreSolver(NodeEditorWindow* editor, const QJsonObject& req, QString* why)
{
    const Graph& g = editor->graph();
    const QJsonValue idv = req.value(QStringLiteral("solver")).isUndefined() ? req.value(QStringLiteral("node")) : req.value(QStringLiteral("solver"));
    if (!idv.isUndefined() && !idv.isNull()) {
        const NodeId id = NodeId(idv.toVariant().toULongLong());
        const Node* n = g.node(id);
        if (!n || n->kind != "solver.evolve") return *why = QStringLiteral("Node %1 is not an Evolutionary Solver.").arg(qint64(id)), 0;
        return id;
    }
    NodeId found = 0;
    int count = 0;
    for (const Node& n : g.nodes())
        if (n.kind == "solver.evolve") found = n.id, ++count;
    if (count == 1) return found;
    *why = count == 0 ? QStringLiteral("The node graph has no Evolutionary Solver (solver.evolve): add one, link sliders to Genome and the objectives to Fitness.")
                      : QStringLiteral("The graph has %1 Evolutionary Solvers: say which with solver=<id>.").arg(count);
    return 0;
}

QJsonObject exploreRequest(NodeEditorWindow* ed, const QJsonObject& req)
{
    auto fail = [](const QString& w) { return QJsonObject{{"ok", false}, {"error", w}}; };
    QString why;
    const NodeId id = exploreSolver(ed, req, &why);
    if (!id) return fail(why);
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    ExploreWindow* w = showExploreWindow(ed, id, false);
    if (w->running() && op != u"list") return fail(QStringLiteral("A run is under way: wait for it (op=list shows what is kept)."));
    const bool wantImage = req.value(QStringLiteral("image")).toBool(true);
    auto withSheet = [&](QJsonObject r, const ex::Catalogue& c, const std::vector<int>& ids, const QString& title) {
        QJsonArray es;
        for (int x : ids)
            if (const ex::Entry* e = c.find(x)) es.append(entryJson(c, *e));
        r["entries"] = es;
        if (wantImage && !ids.empty()) r["sheet"] = pngBase64(exploreSheet(c, ids, 0, title));
        return r;
    };
    auto columns = [](const ex::Catalogue& c) {
        QJsonArray p, m;
        for (const auto& s : c.paramNames) p.append(QString::fromStdString(s));
        for (size_t i = 0; i < c.metricNames.size(); ++i) {
            const int g = i < c.metricGoals.size() ? c.metricGoals[i] : 0;
            m.append(QString::fromStdString(c.metricNames[i]) + (g > 0 ? QStringLiteral(" (max)") : g < 0 ? QStringLiteral(" (min)") : QString()));
        }
        return QJsonObject{{"params", p}, {"metrics", m}};
    };

    if (op == u"run") {
        // Objectives' names and goals, when given, are kept in the node first (an undo step of their own).
        const QJsonArray objs = req.value(QStringLiteral("objectives")).toArray();
        QStringList names, goals;
        for (const auto& v : objs) {
            const QJsonObject o = v.toObject();
            names << o.value(QStringLiteral("name")).toString();
            goals << (o.value(QStringLiteral("goal")).toString().startsWith(QStringLiteral("max")) ? QStringLiteral("max") : QStringLiteral("min"));
        }
        for (const auto& v : req.value(QStringLiteral("goals")).toArray()) goals << (v.toString().startsWith(QStringLiteral("max")) ? QStringLiteral("max") : QStringLiteral("min"));
        if (!names.isEmpty() || !goals.isEmpty())
            ed->edit(qtr("Objectives"), [&] {
                Graph& g = ed->graph();
                if (!names.isEmpty() && std::any_of(names.begin(), names.end(), [](const QString& s) { return !s.isEmpty(); }))
                    g.setProp(id, "evolve.objective_names", names.join(QLatin1Char(',')).toStdString(), false);
                if (!goals.isEmpty()) g.setProp(id, "evolve.goals", goals.join(QLatin1Char(',')).toStdString(), false);
            });
        const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("pareto"));
        ExploreWindow::Args a;
        a.population = std::clamp(req.value(QStringLiteral("population")).toInt(32), 4, 1000);
        a.generations = std::clamp(req.value(QStringLiteral("generations")).toInt(25), 1, 5000);
        a.seed = unsigned(req.value(QStringLiteral("seed")).toInt(1));
        a.show = std::clamp(req.value(QStringLiteral("show")).toInt(4), 1, 24);
        a.fromPicks = req.value(QStringLiteral("from_picks")).toBool(true);
        a.keep = std::clamp(req.value(QStringLiteral("keep")).toInt(40), 2, 200);
        a.niching = req.value(QStringLiteral("niching")).toString(QStringLiteral("auto")).toStdString();  // card 77J
        if (a.niching != "auto" && a.niching != "crowding" && a.niching != "reference")
            return QJsonObject{{"ok", false}, {"error", QStringLiteral("explore: niching is auto, crowding or reference.")}};
        bool started = false;
        if (mode == u"pareto") started = w->startPareto(a);
        else if (mode == u"interactive")
            started = w->startInteractive(std::clamp(req.value(QStringLiteral("count")).toInt(12), 2, 64), req.value(QStringLiteral("mutation")).toDouble(0.12),
                                          a.fromPicks, true, unsigned(req.value(QStringLiteral("seed")).toInt(0)));
        else return fail(QStringLiteral("mode: pareto or interactive"));
        if (!started) return fail(w->status());
        waitFor(w);
        QJsonObject r = w->lastRun();
        if (!r.value(QStringLiteral("ok")).toBool()) return r.isEmpty() ? fail(w->status()) : r;
        const ex::Catalogue c = w->catalogue();
        std::vector<int> show;
        const QJsonArray which = mode == u"pareto" ? r.value(QStringLiteral("representatives")).toArray() : r.value(QStringLiteral("ids")).toArray();
        for (const auto& v : which) show.push_back(v.toInt());
        r["status"] = w->status();
        r["columns"] = columns(c);
        r["catalogue_size"] = int(c.entries.size());
        if (mode == u"pareto") {
            QJsonArray front;
            for (int x : w->lastFront(c))
                if (const ex::Entry* e = c.find(x)) front.append(QString::fromStdString(ex::entryLine(c, *e)));
            r["front"] = front;
            if (req.value(QStringLiteral("chart")).toBool(false)) {
                w->tabs()->setCurrentIndex(0);
                QImage chart(w->size(), QImage::Format_ARGB32);
                chart.fill(Qt::white);
                w->render(&chart);
                r["chart"] = pngBase64(chart);
            }
        }
        return withSheet(r, c, show,
                         mode == u"pareto" ? qtr("Round %1: representatives of the Pareto front", c.round) : qtr("Round %1: generation to pick from", c.round));
    }
    if (op == u"pick") {
        const std::vector<int> ids = idsOf(req.value(QStringLiteral("ids")).isUndefined() ? req.value(QStringLiteral("id")) : req.value(QStringLiteral("ids")));
        ex::Catalogue c = w->catalogue();
        for (int x : ids)
            if (!c.find(x)) return fail(qtr("No solution #%1 in the catalogue.", x));
        w->setPicks(ids, req.value(QStringLiteral("add")).toBool(false));
        c = w->catalogue();
        QJsonObject r{{"ok", true}, {"picked", int(c.picked().size())}};
        if (req.value(QStringLiteral("restore")).toBool(false) && ids.size() == 1) r["restored"] = w->restore(ids[0]);
        const bool breed = req.value(QStringLiteral("breed")).toBool(c.mode == "interactive");
        if (breed && !ids.empty()) {
            const int count = std::clamp(req.value(QStringLiteral("count")).toInt(int(w->currentGeneration(c).size()) > 1 ? int(w->currentGeneration(c).size()) : 12), 2, 64);
            if (!w->startInteractive(count, req.value(QStringLiteral("mutation")).toDouble(0.12), true, false, unsigned(req.value(QStringLiteral("seed")).toInt(0))))
                return fail(w->status());
            waitFor(w);
            QJsonObject run = w->lastRun();
            if (!run.value(QStringLiteral("ok")).toBool()) return run.isEmpty() ? fail(w->status()) : run;
            c = w->catalogue();
            std::vector<int> gen;
            for (const auto& v : run.value(QStringLiteral("ids")).toArray()) gen.push_back(v.toInt());
            r["bred"] = true;
            r["round"] = c.round;
            r["ids"] = run.value(QStringLiteral("ids"));
            r["seconds"] = run.value(QStringLiteral("seconds"));
            r["status"] = w->status();
            return withSheet(r, c, gen, qtr("Bred from your picks: the next generation"));
        }
        r["status"] = QStringLiteral("%1 picked; op=run uses them as the next round's starting point.").arg(int(c.picked().size()));
        return withSheet(r, c, c.picked(), qtr("Picked"));
    }
    if (op == u"list") {
        const ex::Catalogue c = w->catalogue();
        std::string fwhy;
        std::vector<int> ids = ex::filterIds(c, req.value(QStringLiteral("filter")).toString().toStdString(), &fwhy);
        if (!fwhy.empty()) return fail(QStringLiteral("filter: ") + QString::fromStdString(fwhy));
        auto keepIf = [&](const std::function<bool(const ex::Entry&)>& f) {
            ids.erase(std::remove_if(ids.begin(), ids.end(), [&](int x) { return !f(*c.find(x)); }), ids.end());
        };
        if (req.contains(QStringLiteral("cluster"))) keepIf([&](const ex::Entry& e) { return e.cluster + 1 == req.value(QStringLiteral("cluster")).toInt(); });
        if (req.contains(QStringLiteral("round"))) keepIf([&](const ex::Entry& e) { return e.round == req.value(QStringLiteral("round")).toInt(); });
        if (req.value(QStringLiteral("picked")).toBool(false)) keepIf([](const ex::Entry& e) { return e.picked; });
        if (req.value(QStringLiteral("front")).toBool(false)) keepIf([](const ex::Entry& e) { return e.pareto; });
        const int total = int(ids.size());
        const int limit = std::clamp(req.value(QStringLiteral("limit")).toInt(24), 1, 600);
        if (int(ids.size()) > limit) ids.resize(size_t(limit));
        QJsonObject r{{"ok", true}, {"total", total}, {"catalogue_size", int(c.entries.size())}, {"round", c.round},
                      {"mode", QString::fromStdString(c.mode)}, {"clusters", c.k}, {"columns", columns(c)}, {"name", QString::fromStdString(c.name)}};
        return withSheet(r, c, ids, qtr("Catalogue: %1 of %2", int(ids.size()), int(c.entries.size())));
    }
    if (op == u"cluster") {
        const ex::Clusters cl = w->clusterNow(req.value(QStringLiteral("k")).toInt(0), req.value(QStringLiteral("filter")).toString(),
                                              unsigned(req.value(QStringLiteral("seed")).toInt(1)));
        if (cl.ids.empty()) return fail(w->status().isEmpty() ? QStringLiteral("Nothing to cluster.") : w->status());
        const ex::Catalogue c = w->catalogue();
        QJsonArray sizes, reps;
        for (int s : cl.sizes) sizes.append(s);
        std::vector<int> rep(cl.representative.begin(), cl.representative.end());
        for (int x : rep) reps.append(x);
        QJsonObject r{{"ok", true}, {"k", cl.k}, {"silhouette", std::round(cl.silhouette * 1000) / 1000}, {"sizes", sizes}, {"representatives", reps},
                      {"clustered", int(cl.ids.size())}, {"status", w->status()}};
        return withSheet(r, c, rep, qtr("One solution a cluster (%1 clusters)", cl.k));
    }
    if (op == u"restore") {
        const int x = req.value(QStringLiteral("id")).toInt();
        if (!w->restore(x)) return fail(w->status());
        const ex::Catalogue c = w->catalogue();
        return withSheet(QJsonObject{{"ok", true}, {"status", w->status()}}, c, {x}, {});
    }
    if (op == u"to_options") {
        QString err;
        std::vector<int> ids = idsOf(req.value(QStringLiteral("ids")).isUndefined() ? req.value(QStringLiteral("id")) : req.value(QStringLiteral("ids")));
        if (ids.empty()) ids = w->catalogue().picked();
        if (ids.empty()) return fail(QStringLiteral("Give ids= (or pick some first)."));
        const int made = w->toOptions(ids, req.value(QStringLiteral("group")).toString(QStringLiteral("Explore")), &err);
        if (made <= 0) return fail(err.isEmpty() ? w->status() : err);
        return {{"ok", true}, {"made", made}, {"group", req.value(QStringLiteral("group")).toString(QStringLiteral("Explore"))}, {"status", w->status()}};
    }
    if (op == u"to_asset") {
        QString err;
        const QString key = w->toAsset(req.value(QStringLiteral("id")).toInt(), req.value(QStringLiteral("name")).toString(), &err);
        if (key.isEmpty()) return fail(err);
        return {{"ok", true}, {"asset", key}, {"status", w->status()}};
    }
    if (op == u"clear") {
        w->clear();
        return {{"ok", true}, {"status", w->status()}};
    }
    if (op == u"ui") {
        // Tests and pictures: the window shown on a tab; click= an entry's point in the scatter (switching to it), line=
        // an entry's line in the parallel coordinates, pick= an entry's picture in the generation grid.
        w = showExploreWindow(ed, id, true);
        if (req.contains(QStringLiteral("size"))) {
            const QJsonArray s = req.value(QStringLiteral("size")).toArray();
            if (s.size() == 2) w->resize(s[0].toInt(), s[1].toInt());
        }
        const QString tab = req.value(QStringLiteral("tab")).toString();
        if (tab == u"pareto") w->tabs()->setCurrentIndex(0);
        else if (tab == u"interactive") w->tabs()->setCurrentIndex(1);
        else if (tab == u"catalogue") w->tabs()->setCurrentIndex(2);
        QApplication::processEvents();
        auto press = [](QWidget* target, const QPointF& at) {
            QMouseEvent down(QEvent::MouseButtonPress, at, target->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(target, &down);
            QMouseEvent up(QEvent::MouseButtonRelease, at, target->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target, &up);
        };
        QJsonObject r{{"ok", true}};
        if (req.contains(QStringLiteral("click"))) {
            const auto at = w->scatter()->pointOfId(req.value(QStringLiteral("click")).toInt());
            if (!at) return fail(QStringLiteral("That solution has no point in the scatter."));
            press(w->scatter(), *at);
        }
        if (req.contains(QStringLiteral("line"))) {
            const auto at = w->parallel()->pointOn(req.value(QStringLiteral("line")).toInt());
            if (!at) return fail(QStringLiteral("That solution has no line."));
            press(w->parallel(), *at);
        }
        if (req.contains(QStringLiteral("pick"))) {
            const QRect at = w->generationGrid()->rectOf(req.value(QStringLiteral("pick")).toInt());
            if (at.isEmpty()) return fail(QStringLiteral("That solution is not in the generation shown."));
            press(w->generationGrid(), QPointF(at.center()));
        }
        if (req.contains(QStringLiteral("filter"))) {
            if (auto* f = w->findChild<QLineEdit*>(QStringLiteral("exploreFilter"))) f->setText(req.value(QStringLiteral("filter")).toString());
            w->refresh();
        }
        QApplication::processEvents();
        r["status"] = w->status();
        r["selected"] = w->scatter()->selected;
        if (req.value(QStringLiteral("grab")).toBool(false)) r["png"] = pngBase64(w->grab().toImage());
        return r;
    }
    return fail(QStringLiteral("op: run, pick, list, cluster, restore, to_options, to_asset, clear"));
}

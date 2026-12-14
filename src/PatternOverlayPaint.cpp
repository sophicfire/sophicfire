// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A: the pattern overlay painted (PatternOverlayPaint.h).
#include "PatternOverlayPaint.h"

#include <cmath>

#include <QFontMetricsF>
#include <QPainterPath>
#include <QPen>

namespace {

QColor qc(const ON_Color& c) { return QColor(c.Red(), c.Green(), c.Blue()); }
bool shown(const QPointF& p) { return std::isfinite(p.x()) && std::isfinite(p.y()); }

}  // namespace

void paintPatternOverlay(QPainter& p, const dn::PatternOverlay& ov, const std::function<QPointF(const ON_3dPoint&)>& project, bool labels)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const dn::PatternOverlay::Line& l : ov.lines) {
        QPen pen(qc(l.color), l.width);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        if (l.dashed) pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        QPainterPath path;
        bool open = false;
        for (const ON_3dPoint& w : l.points) {
            const QPointF s = project(w);
            if (!shown(s)) {
                open = false;
                continue;
            }
            if (!open) path.moveTo(s), open = true;
            else path.lineTo(s);
        }
        p.drawPath(path);
    }
    // Direction marks: a filled arrowhead pointing the way the seam runs.
    for (const dn::PatternOverlay::Arrow& a : ov.arrows) {
        const QPointF s0 = project(a.at), s1 = project(a.at + a.dir);
        if (!shown(s0) || !shown(s1)) continue;
        QPointF d = s1 - s0;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-9) continue;
        d /= len;
        const QPointF n(-d.y(), d.x());
        const double size = 9;
        QPolygonF head;
        head << s0 + d * size << s0 - d * size * 0.4 + n * size * 0.6 << s0 - d * size * 0.4 - n * size * 0.6;
        p.setPen(Qt::NoPen);
        p.setBrush(qc(a.color));
        p.drawPolygon(head);
    }
    if (labels) {
        QFont f = p.font();
        f.setPixelSize(11);
        p.setFont(f);
        const QFontMetricsF fm(f);
        for (const dn::PatternOverlay::Label& l : ov.labels) {
            const QPointF s = project(l.at);
            if (!shown(s)) continue;
            const QString t = QString::fromStdString(l.text);
            QRectF r = fm.boundingRect(t);
            r.moveCenter(s);
            r.adjust(-3, -1, 3, 1);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 200));
            p.drawRoundedRect(r, 3, 3);
            p.setPen(qc(l.color));
            p.drawText(r, Qt::AlignCenter, t);
        }
    }
    p.restore();
}

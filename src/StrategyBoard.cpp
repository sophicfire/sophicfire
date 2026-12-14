// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X2: the modeling-strategy storyboard. See StrategyBoard.h. Every control here is drawn in the window's palette
// (light or dark, as the app follows the system), with its own icons; the curves' three kinds have one restrained colour
// each. Phase 1: the window and its look.
#include "StrategyBoard.h"

#include <QAbstractButton>
#include <QEvent>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QBuffer>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QTimer>
#include <QHelpEvent>
#include <QStyle>
#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <functional>

#include "Language.h"

namespace {

QColor mix(const QColor& a, const QColor& b, double t)
{
    return QColor::fromRgbF(float(a.redF() * (1 - t) + b.redF() * t), float(a.greenF() * (1 - t) + b.greenF() * t),
                            float(a.blueF() * (1 - t) + b.blueF() * t), float(a.alphaF() * (1 - t) + b.alphaF() * t));
}
QColor withAlpha(QColor c, double a)
{
    c.setAlphaF(float(std::clamp(a, 0.0, 1.0)));
    return c;
}

// The window's colours, from its palette.
struct Look {
    bool dark = false;
    QColor window, base, ink, soft, faint, line, fill, card, paper, accent, onAccent;
};
Look lookOf(const QWidget* w)
{
    Look l;
    const QPalette& p = w->palette();
    l.window = p.color(QPalette::Window);
    l.base = p.color(QPalette::Base);
    l.ink = p.color(QPalette::WindowText);
    l.dark = l.window.lightness() < 128;
    l.soft = mix(l.ink, l.window, 0.40);
    l.faint = mix(l.ink, l.window, 0.62);
    l.line = mix(l.ink, l.window, l.dark ? 0.80 : 0.86);
    l.fill = mix(l.ink, l.window, l.dark ? 0.90 : 0.94);
    l.card = l.dark ? mix(l.window, QColor(255, 255, 255), 0.05) : mix(l.window, QColor(255, 255, 255), 0.7);
    l.paper = l.dark ? mix(l.window, QColor(0, 0, 0), 0.28) : QColor(252, 252, 250);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    l.accent = p.color(QPalette::Active, QPalette::Accent);  // the system's accent (Highlight is the pale selection colour on macOS)
#else
    l.accent = p.color(QPalette::Active, QPalette::Highlight);
#endif
    if (l.accent.lightness() > 190) l.accent = l.accent.darker(150);
    l.onAccent = QColor(255, 255, 255);
    return l;
}

QFont fontPx(const QWidget* w, double px, int weight = QFont::Normal)
{
    QFont f = w->font();
    f.setPixelSize(int(std::round(px)));
    f.setWeight(QFont::Weight(weight));
    return f;
}

// ---- curves: the smooth curve through the clicked points (Catmull-Rom as cubic Béziers)
QPointF handleOf(const QVector<QPointF>& P, int i)  // the tangent's sixth at point i
{
    const int n = int(P.size());
    const QPointF a = P[std::max(0, i - 1)], b = P[std::min(n - 1, i + 1)];
    return (b - a) / 6.0;
}
QPainterPath smoothPath(const QVector<QPointF>& P)
{
    QPainterPath path;
    if (P.isEmpty()) return path;
    path.moveTo(P[0]);
    for (int i = 0; i + 1 < P.size(); ++i) path.cubicTo(P[i] + handleOf(P, i), P[i + 1] - handleOf(P, i + 1), P[i + 1]);
    return path;
}
QPointF bilinear(const QVector<QPointF>& c, double u, double v)
{
    return (c[0] * (1 - u) + c[1] * u) * (1 - v) + (c[3] * (1 - u) + c[2] * u) * v;
}

// ---- icons (drawn in an 18 x 18 box)
enum class Icon { Select, Polyline, Curve, Invert, Face, Line, Merge, Fit, Overlay, Side, RunTo, Plus, Board, Image, Chevron, Spark, Person, Check };

void drawIcon(QPainter& p, Icon icon, const QRectF& r, const QColor& ink, const QColor& accent)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(r.topLeft());
    p.scale(r.width() / 18.0, r.height() / 18.0);
    QPen pen(ink, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    auto dot = [&](QPointF c, double rr, const QColor& col) {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawEllipse(c, rr, rr);
        p.restore();
    };
    switch (icon) {
    case Icon::Select: {
        QPainterPath a;
        a.moveTo(4.5, 2.8);
        a.lineTo(13.6, 9.6);
        a.lineTo(9.4, 10.4);
        a.lineTo(11.8, 15.2);
        a.lineTo(10.0, 16.0);
        a.lineTo(7.7, 11.3);
        a.lineTo(4.5, 14.0);
        a.closeSubpath();
        p.drawPath(a);
        break;
    }
    case Icon::Polyline: {
        const QPolygonF P{{2.6, 13.8}, {6.4, 4.6}, {11.4, 13.4}, {15.4, 4.2}};
        p.drawPolyline(P);
        for (const QPointF& q : P) dot(q, 1.6, accent);
        break;
    }
    case Icon::Curve: {
        QPainterPath c;
        c.moveTo(2.6, 13.6);
        c.cubicTo(4.5, 2.5, 13.5, 15.5, 15.4, 4.4);
        p.drawPath(c);
        dot({2.6, 13.6}, 1.7, accent);
        dot({15.4, 4.4}, 1.7, accent);
        break;
    }
    case Icon::Invert: {
        p.drawEllipse(QPointF(9, 9), 6, 6);
        QPainterPath h;
        h.moveTo(9, 3);
        h.arcTo(QRectF(3, 3, 12, 12), 90, 180);
        h.closeSubpath();
        p.setBrush(ink);
        p.drawPath(h);
        break;
    }
    case Icon::Face: {
        const QVector<QPointF> c{{2.8, 13.6}, {12.2, 15.0}, {15.4, 5.4}, {6.2, 3.6}};
        QPolygonF q(c);
        p.setBrush(withAlpha(accent, 0.18));
        p.drawPolygon(q);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(withAlpha(ink, 0.45), 0.9));
        p.drawLine(bilinear(c, 0.5, 0), bilinear(c, 0.5, 1));
        p.drawLine(bilinear(c, 0, 0.5), bilinear(c, 1, 0.5));
        for (const QPointF& pt : c) dot(pt, 1.7, accent);
        break;
    }
    case Icon::Line: {
        const QVector<QPointF> P{{3.0, 14.5}, {6.8, 8.0}, {12.0, 7.6}, {15.0, 3.2}};
        p.drawPath(smoothPath(P));
        dot(P[0], 1.7, accent);
        dot(P[1], 1.5, accent);
        dot(P[2], 1.5, accent);
        p.drawLine(QPointF(15.0, 3.2), QPointF(11.9, 3.6));
        p.drawLine(QPointF(15.0, 3.2), QPointF(14.6, 6.3));
        break;
    }
    case Icon::Merge: {
        QPainterPath a, b;
        a.moveTo(2.5, 3.5);
        a.cubicTo(7, 4, 8.5, 8.0, 10.6, 8.8);
        b.moveTo(2.5, 14.5);
        b.cubicTo(7, 14, 8.5, 10.0, 10.6, 9.2);
        p.drawPath(a);
        p.drawPath(b);
        p.setPen(QPen(accent, 1.5));
        p.drawEllipse(QPointF(13.0, 9.0), 2.9, 2.9);
        dot({13.0, 9.0}, 1.1, accent);
        break;
    }
    case Icon::Fit: {
        const double a = 3, b = 15, k = 4;
        p.drawPolyline(QPolygonF{{a, a + k}, {a, a}, {a + k, a}});
        p.drawPolyline(QPolygonF{{b - k, a}, {b, a}, {b, a + k}});
        p.drawPolyline(QPolygonF{{b, b - k}, {b, b}, {b - k, b}});
        p.drawPolyline(QPolygonF{{a + k, b}, {a, b}, {a, b - k}});
        p.drawEllipse(QPointF(9, 9), 1.6, 1.6);
        break;
    }
    case Icon::Overlay: {
        p.drawRoundedRect(QRectF(2.5, 2.5, 10, 10), 2, 2);
        p.setBrush(withAlpha(accent, 0.22));
        p.drawRoundedRect(QRectF(5.5, 5.5, 10, 10), 2, 2);
        break;
    }
    case Icon::Side: {
        p.drawRoundedRect(QRectF(1.8, 4, 6.6, 10), 1.8, 1.8);
        p.setBrush(withAlpha(accent, 0.22));
        p.drawRoundedRect(QRectF(9.6, 4, 6.6, 10), 1.8, 1.8);
        break;
    }
    case Icon::RunTo: {
        QPainterPath t;
        t.moveTo(4.5, 4.2);
        t.lineTo(11.6, 9);
        t.lineTo(4.5, 13.8);
        t.closeSubpath();
        p.setBrush(withAlpha(ink, 0.12));
        p.drawPath(t);
        p.drawLine(QPointF(14, 4.2), QPointF(14, 13.8));
        break;
    }
    case Icon::Plus:
        p.drawLine(QPointF(9, 4), QPointF(9, 14));
        p.drawLine(QPointF(4, 9), QPointF(14, 9));
        break;
    case Icon::Board: {
        for (int i = 0; i < 3; ++i) {
            const QRectF f(1.2 + i * 5.4, 4.6, 4.4, 5.8);
            p.setBrush(i == 1 ? QBrush(withAlpha(accent, 0.25)) : QBrush(Qt::NoBrush));
            p.setPen(QPen(i == 1 ? accent : ink, 1.1));
            p.drawRoundedRect(f, 1.2, 1.2);
        }
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(1.8, 13.4), QPointF(6.4, 13.4));
        p.drawLine(QPointF(7.1, 13.4), QPointF(11.7, 13.4));
        p.drawLine(QPointF(12.4, 13.4), QPointF(16.2, 13.4));
        break;
    }
    case Icon::Image: {
        p.drawRoundedRect(QRectF(2.5, 3.5, 13, 11), 2, 2);
        QPainterPath m;
        m.moveTo(4, 13);
        m.lineTo(8, 8.5);
        m.lineTo(10.5, 11);
        m.lineTo(12, 9.6);
        m.lineTo(14.4, 12.6);
        p.drawPath(m);
        dot({11.8, 6.6}, 1.2, ink);
        break;
    }
    case Icon::Chevron:
        p.drawPolyline(QPolygonF{{5.5, 7.5}, {9, 11}, {12.5, 7.5}});
        break;
    case Icon::Spark: {
        QPainterPath s;
        s.moveTo(9, 2.5);
        s.quadTo(9.8, 8.2, 15.5, 9);
        s.quadTo(9.8, 9.8, 9, 15.5);
        s.quadTo(8.2, 9.8, 2.5, 9);
        s.quadTo(8.2, 8.2, 9, 2.5);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawPath(s);
        break;
    }
    case Icon::Person:
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawEllipse(QPointF(9, 6.2), 3, 3);
        p.drawPie(QRectF(3.4, 10.2, 11.2, 9.6), 0, 180 * 16);
        break;
    case Icon::Check:
        p.drawPolyline(QPolygonF{{4, 9.4}, {7.6, 12.8}, {14, 5.6}});
        break;
    }
    p.restore();
}

// ---- small drawn controls

// Text cut to what fits a box when wrapped (ending in an ellipsis): a card's sentence never runs into what is under it.
QString fitWrapped(const QFontMetricsF& fm, const QString& text, const QRectF& box)
{
    auto fits = [&](const QString& t) { return fm.boundingRect(box, Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, t).height() <= box.height() + 0.5; };
    if (fits(text)) return text;
    int lo = 0, hi = int(text.size());
    while (lo < hi) {  // the longest start that fits with "…"
        const int mid = (lo + hi + 1) / 2;
        if (fits(text.left(mid).trimmed() + QStringLiteral("…"))) lo = mid;
        else hi = mid - 1;
    }
    return text.left(lo).trimmed() + QStringLiteral("…");
}

// A rounded pill: a faint caption and a value ("Kind  armchair"), or a tag with an icon.
class Chip : public QWidget {
public:
    Chip(QString caption, QString value, QWidget* parent) : QWidget(parent), caption(std::move(caption)), value(std::move(value))
    {
        setAttribute(Qt::WA_Hover, true);
        setToolTip(this->caption.isEmpty() ? this->value : this->caption + QStringLiteral(": ") + this->value);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }
    QString caption, value;
    bool hasIcon = false;
    Icon icon = Icon::Spark;
    QColor tint;  // valid: a tinted tag
    bool dropdown = false;
    bool placeholder = false;
    double height = 26;
    QSize sizeHint() const override
    {
        const QFontMetricsF cf(fontPx(this, 11.5)), vf(fontPx(this, 12.5, QFont::Medium));
        // a long value (an approach written as a sentence) is cut short, the whole of it in the tooltip: it never widens the window
        double w = 22 + std::min(vf.horizontalAdvance(value), 280.0);
        if (!caption.isEmpty()) w += cf.horizontalAdvance(caption) + 7;
        if (hasIcon) w += 18;
        if (dropdown) w += 14;
        return {int(std::ceil(w)), int(height)};
    }
    QSize minimumSizeHint() const override
    {
        const QSize s = sizeHint();
        return {std::min(s.width(), 120), s.height()};
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (tint.isValid()) {
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(tint, l.dark ? 0.2 : 0.11));
        } else {
            p.setPen(placeholder ? QPen(l.line, 1, Qt::DashLine) : QPen(l.line, 1));
            p.setBrush(underMouse() ? l.fill : (placeholder ? QColor(Qt::transparent) : l.card));
        }
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        double x = r.left() + 11;
        if (hasIcon) {
            drawIcon(p, icon, QRectF(x - 2, r.center().y() - 7, 14, 14), l.ink, tint.isValid() ? tint : l.accent);
            x += 17;
        }
        if (!caption.isEmpty()) {
            p.setFont(fontPx(this, 11.5));
            p.setPen(l.faint);
            const double w = QFontMetricsF(p.font()).horizontalAdvance(caption);
            p.drawText(QRectF(x, r.top(), w + 1, r.height()), Qt::AlignVCenter | Qt::AlignLeft, caption);
            x += w + 7;
        }
        p.setFont(fontPx(this, 12.5, QFont::Medium));
        p.setPen(placeholder ? l.faint : (tint.isValid() ? mix(tint, l.ink, l.dark ? 0.15 : 0.35) : l.ink));
        const double room = r.right() - x - (dropdown ? 22 : 10);
        p.drawText(QRectF(x, r.top(), room + 2, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(p.font()).elidedText(value, Qt::ElideRight, room));
        if (dropdown) drawIcon(p, Icon::Chevron, QRectF(r.right() - 19, r.center().y() - 6, 12, 12), l.faint, l.accent);
    }
};

// A button: primary (filled in the accent), secondary (outlined) or quiet (text only).
class Button : public QAbstractButton {
public:
    enum Kind { Primary, Secondary, Quiet };
    Button(const QString& text, Kind k, QWidget* parent) : QAbstractButton(parent), kind(k)
    {
        setText(text);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }
    Kind kind;
    bool hasIcon = false;
    Icon icon = Icon::Check;
    QSize sizeHint() const override
    {
        const double w = QFontMetricsF(fontPx(this, 13, QFont::DemiBold)).horizontalAdvance(text());
        return {int(std::ceil(w)) + (hasIcon ? 48 : 32), 34};
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const bool hover = underMouse() && isEnabled();
        QColor fg = l.ink;
        if (kind == Primary) {
            const QColor bg = isEnabled() ? (hover ? l.accent.lighter(108) : l.accent) : l.fill;
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawRoundedRect(r, 9, 9);
            fg = isEnabled() ? l.onAccent : l.faint;
        } else if (kind == Secondary) {
            p.setPen(QPen(l.line, 1));
            p.setBrush(hover ? l.fill : l.card);
            p.drawRoundedRect(r, 9, 9);
            fg = isEnabled() ? l.ink : l.faint;
        } else if (hover) {
            p.setPen(Qt::NoPen);
            p.setBrush(l.fill);
            p.drawRoundedRect(r, 9, 9);
        }
        p.setFont(fontPx(this, 13, kind == Quiet ? QFont::Medium : QFont::DemiBold));
        const double tw = QFontMetricsF(p.font()).horizontalAdvance(text());
        double x = r.center().x() - (tw + (hasIcon ? 22 : 0)) / 2;
        if (hasIcon) {
            drawIcon(p, icon, QRectF(x, r.center().y() - 8, 16, 16), fg, kind == Primary ? fg : l.accent);
            x += 22;
        }
        p.setPen(fg);
        p.drawText(QRectF(x, r.top(), tw + 2, r.height()), Qt::AlignVCenter | Qt::AlignLeft, text());
    }
};

// A square tool button for the rail; `kindTint` tints its icon's accent.
class ToolButton : public QAbstractButton {
public:
    ToolButton(Icon i, const QString& tip, QWidget* parent) : QAbstractButton(parent), icon(i)
    {
        setCheckable(true);
        setToolTip(tip);
        setFixedSize(38, 38);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }
    Icon icon;
    QColor kindTint;

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5);
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.accent, l.dark ? 0.26 : 0.13));
            p.drawRoundedRect(r, 9, 9);
        } else if (underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(l.fill);
            p.drawRoundedRect(r, 9, 9);
        }
        const QColor ink = isChecked() ? (l.dark ? QColor(236, 238, 242) : l.ink) : l.soft;
        drawIcon(p, icon, QRectF(r.center().x() - 9, r.center().y() - 9, 18, 18), ink,
                 kindTint.isValid() ? kindTint : (isChecked() ? l.accent : l.soft));
    }
};

// Overlay / side by side, with the key that switches them.
class ModeSwitch : public QWidget {
public:
    explicit ModeSwitch(QWidget* parent) : QWidget(parent) { setFixedSize(2 * segment() + 6 + 34, 34); }
    std::function<void(int)> picked;
    int current = 0;

protected:
    double segment() const
    {
        const QFontMetricsF fm(fontPx(this, 12, QFont::DemiBold));
        return std::max(86.0, std::ceil(std::max(fm.horizontalAdvance(qtr("Overlay")), fm.horizontalAdvance(qtr("Side by side")))) + 40);
    }
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const double seg = segment();
        const QRectF r(0.5, 0.5, 2 * seg + 6, 33);
        p.setPen(QPen(l.line, 1));
        p.setBrush(withAlpha(l.card, 0.94));
        p.drawRoundedRect(r, 10, 10);
        const QString names[2] = {qtr("Overlay"), qtr("Side by side")};
        const Icon icons[2] = {Icon::Overlay, Icon::Side};
        for (int i = 0; i < 2; ++i) {
            const QRectF s(r.left() + 3 + i * seg, r.top() + 3, seg, r.height() - 6);
            if (i == current) {
                p.setPen(Qt::NoPen);
                p.setBrush(l.dark ? mix(l.card, QColor(255, 255, 255), 0.1) : QColor(255, 255, 255));
                p.drawRoundedRect(s, 7.5, 7.5);
                p.setPen(QPen(withAlpha(l.ink, l.dark ? 0.0 : 0.07), 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(s, 7.5, 7.5);
            }
            drawIcon(p, icons[i], QRectF(s.left() + 9, s.center().y() - 7.5, 15, 15), i == current ? l.ink : l.faint, l.accent);
            p.setFont(fontPx(this, 12, i == current ? QFont::DemiBold : QFont::Normal));
            p.setPen(i == current ? l.ink : l.soft);
            p.drawText(QRectF(s.left() + 28, s.top(), s.width() - 30, s.height()), Qt::AlignVCenter | Qt::AlignLeft, names[i]);
        }
        const QRectF k(r.right() + 8, 7.5, 24, 20);  // the key
        p.setPen(QPen(l.line, 1));
        p.setBrush(l.card);
        p.drawRoundedRect(k, 5, 5);
        p.drawLine(QPointF(k.left() + 4, k.bottom() + 0.2), QPointF(k.right() - 4, k.bottom() + 0.2));
        p.setFont(fontPx(this, 11, QFont::DemiBold));
        p.setPen(l.soft);
        p.drawText(k, Qt::AlignCenter, QStringLiteral("S"));
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        const double seg = segment();
        if (e->position().x() > 2 * seg + 6) return;
        current = e->position().x() < seg + 3 ? 0 : 1;
        update();
        if (picked) picked(current);
    }
};

// The reference image picker, its opacity and "invert photo", floating over the board's lower left.
class OpacityBar : public QWidget {
public:
    explicit OpacityBar(QWidget* parent) : QWidget(parent)
    {
        setFixedSize(396, 38);
        setAttribute(Qt::WA_Hover, true);
        setMouseTracking(true);
    }
    std::function<void(double)> changed;
    std::function<void(bool)> invertToggled;
    std::function<void(const QPoint&)> imageClicked;
    double value = 0.55;
    QString imageName;
    int image = 0, images = 1;
    bool sliderShown = true;
    bool inverted = false;

protected:
    QRectF track() const { return QRectF(222, 17, 86, 4); }
    QRectF invertBox() const { return QRectF(sliderShown ? 362 : 166, 6, 26, 26); }
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const double w = sliderShown ? width() - 0.5 : 196.5;
        const QRectF r(0.5, 0.5, w - 0.5, height() - 1);
        p.setPen(QPen(l.line, 1));
        p.setBrush(withAlpha(l.card, 0.95));
        p.drawRoundedRect(r, 11, 11);
        drawIcon(p, Icon::Image, QRectF(12, 11, 16, 16), l.soft, l.accent);
        p.setFont(fontPx(this, 12, QFont::Medium));
        p.setPen(l.ink);
        const QString name = QFontMetricsF(p.font()).elidedText(imageName, Qt::ElideMiddle, 82);
        p.drawText(QRectF(34, 0, 86, height()), Qt::AlignVCenter | Qt::AlignLeft, name);
        p.setFont(fontPx(this, 11));
        p.setPen(l.faint);
        p.drawText(QRectF(116, 0, 30, height()), Qt::AlignVCenter | Qt::AlignLeft, QString::number(image + 1) + QLatin1Char('/') + QString::number(images));
        drawIcon(p, Icon::Chevron, QRectF(138, 13, 12, 12), l.faint, l.accent);
        auto sep = [&](double x) {
            p.setPen(QPen(l.line, 1));
            p.drawLine(QPointF(x, 9), QPointF(x, height() - 9));
        };
        sep(160.5);
        if (sliderShown) {
            p.setFont(fontPx(this, 11.5));
            p.setPen(l.soft);
            p.drawText(QRectF(172, 0, 46, height()), Qt::AlignVCenter | Qt::AlignLeft, qtr("Photo"));
            const QRectF t = track();
            p.setPen(Qt::NoPen);
            p.setBrush(l.line);
            p.drawRoundedRect(t, 2, 2);
            p.setBrush(l.soft);
            p.drawRoundedRect(QRectF(t.left(), t.top(), t.width() * value, t.height()), 2, 2);
            const QPointF knob(t.left() + t.width() * value, t.center().y());
            p.setBrush(withAlpha(QColor(0, 0, 0), l.dark ? 0.4 : 0.14));
            p.drawEllipse(knob + QPointF(0, 1), 7.5, 7.5);
            p.setBrush(l.dark ? QColor(232, 233, 236) : QColor(255, 255, 255));
            p.setPen(QPen(withAlpha(l.ink, 0.12), 0.8));
            p.drawEllipse(knob, 7, 7);
            p.setFont(fontPx(this, 11.5, QFont::Medium));
            p.setPen(l.ink);
            p.drawText(QRectF(318, 0, 34, height()), Qt::AlignVCenter | Qt::AlignLeft, QString::number(int(std::round(value * 100))) + QLatin1Char('%'));
            sep(355.5);
        }
        const QRectF ib = invertBox();
        if (inverted) {
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.accent, l.dark ? 0.28 : 0.14));
            p.drawRoundedRect(ib, 7, 7);
        }
        drawIcon(p, Icon::Invert, ib.adjusted(5, 5, -5, -5), inverted ? l.ink : l.soft, l.accent);
    }
    void setFrom(double x)
    {
        const QRectF t = track();
        value = std::clamp((x - t.left()) / t.width(), 0.0, 1.0);
        update();
        if (changed) changed(value);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        const QPointF at = e->position();
        if (invertBox().contains(at)) {
            inverted = !inverted;
            update();
            if (invertToggled) invertToggled(inverted);
        } else if (at.x() < 160) {
            if (imageClicked) imageClicked(mapToGlobal(QPoint(0, height())));
        } else if (sliderShown && at.x() > 212 && at.x() < 312) {
            setFrom(at.x());
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (sliderShown && (e->buttons() & Qt::LeftButton) && e->position().x() > 200 && e->position().x() < 330) setFrom(e->position().x());
        setToolTip(invertBox().contains(e->position()) ? qtr("Invert the photo") : QString());
    }
};

// A small on / off switch with its words.
class Toggle : public QAbstractButton {
public:
    Toggle(const QString& text, QWidget* parent) : QAbstractButton(parent)
    {
        setText(text);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
    }
    QSize sizeHint() const override
    {
        return {int(std::ceil(QFontMetricsF(fontPx(this, 12)).horizontalAdvance(text()))) + 42, 22};
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF track(0.5, 3.5, 28, 15);
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked() ? l.accent : l.line);
        p.drawRoundedRect(track, 7.5, 7.5);
        p.setBrush(QColor(255, 255, 255));
        p.drawEllipse(QPointF(isChecked() ? track.right() - 7.5 : track.left() + 7.5, track.center().y()), 5.6, 5.6);
        p.setFont(fontPx(this, 12));
        p.setPen(l.soft);
        p.drawText(QRectF(36, 0, width() - 36, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
    }
};

using dn::board::Board;
using dn::board::Frame;
using dn::board::Join;
using dn::board::Line;
using dn::board::Pt;

QPointF qp(const Pt& p) { return {p.x, p.y}; }
Pt pt(const QPointF& q) { return {q.x(), q.y()}; }
QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

// A line's path: a smooth curve through its points (Catmull-Rom as cubic Béziers) or a polyline; closed or open.
QPainterPath linePath(const QVector<QPointF>& P, bool curve, bool closed)
{
    QPainterPath path;
    const int n = int(P.size());
    if (n == 0) return path;
    if (!curve || n < 3) {
        path.addPolygon(QPolygonF(P));
        if (closed) path.closeSubpath();
        return path;
    }
    if (!closed) return smoothPath(P);
    auto h = [&](int i) { return (P[(i + 1) % n] - P[(i - 1 + n) % n]) / 6.0; };
    path.moveTo(P[0]);
    for (int i = 0; i < n; ++i) path.cubicTo(P[i] + h(i), P[(i + 1) % n] - h((i + 1) % n), P[(i + 1) % n]);
    path.closeSubpath();
    return path;
}
QPointF handleAt(const QVector<QPointF>& P, int i, bool closed)
{
    const int n = int(P.size());
    if (closed) return (P[(i + 1) % n] - P[(i - 1 + n) % n]) / 6.0;
    return handleOf(P, i);
}

// This frame's lines in the accent colour; the others faint grey.
QColor lineColor(const Look& l, bool lit) { return lit ? l.accent : mix(l.ink, l.paper, l.dark ? 0.58 : 0.64); }

// One line drawn: a halo so it reads over the photo, a faint fill when closed, an arrowhead where an open line goes.
void paintLine(QPainter& p, const QVector<QPointF>& P, const Line& g, const QColor& c, const QColor& halo, double width, bool arrow)
{
    if (P.size() < 2) return;
    const QPainterPath path = linePath(P, g.curve, g.closed);
    if (g.closed) {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(c, 0.1 * c.alphaF()));
        p.drawPath(path);
    }
    p.setBrush(Qt::NoBrush);
    if (halo.alpha()) {
        p.setPen(QPen(halo, width + 4.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    }
    p.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    if (!arrow || g.closed) return;
    const QPointF end = P.back();
    QPointF t = g.curve ? handleOf(P, int(P.size()) - 1) : P.back() - P[P.size() - 2];
    const double len = std::hypot(t.x(), t.y());
    if (len < 1e-6) return;
    t /= len;
    const QPointF n(-t.y(), t.x());
    const double k = width / 2.4;
    const QPointF tip = end + t * 13 * k;
    QPainterPath chev;
    chev.moveTo(tip - t * 8 * k + n * 5.5 * k);
    chev.lineTo(tip);
    chev.lineTo(tip - t * 8 * k - n * 5.5 * k);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0 && !halo.alpha()) continue;
        p.setPen(QPen(pass ? c : halo, pass ? width : width + 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(end, tip);
        p.drawPath(chev);
    }
}

void paintMerge(QPainter& p, const QPointF& m, const QColor& c, const QColor& paper, double r)
{
    p.setPen(QPen(withAlpha(c, 0.5 * c.alphaF()), 1.1, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(m, r * 1.9, r * 1.9);
    p.setPen(QPen(c, std::max(1.2, r / 4.2)));
    p.setBrush(paper);
    p.drawEllipse(m, r, r);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(m, r * 0.4, r * 0.4);
}

// ---- the schematic of one frame, drawn from the lines: earlier frames faint, this one in the accent colour
void drawSchematic(QPainter& p, const QRectF& box, const Board& b, int frame, const Look& l)
{
    QRectF bounds;
    for (const Line& g : b.lines)
        for (const Pt& q : g.points) bounds = bounds.isNull() ? QRectF(qp(q), QSizeF(1, 1)) : bounds.united(QRectF(qp(q), QSizeF(1, 1)));
    if (bounds.isNull()) {
        p.setFont(QFont(p.font().family(), 11));
        return;
    }
    const QRectF in = box.adjusted(14, 14, -14, -14);
    const double s = std::min(in.width() / bounds.width(), in.height() / bounds.height());
    const QPointF o = in.center() - bounds.center() * s;
    auto map = [&](const Pt& q) { return o + qp(q) * s; };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setClipRect(box);
    for (int pass = 0; pass < 2; ++pass)
        for (const Line& g : b.lines) {
            if (g.frame > frame || (pass == 0) != (g.frame < frame)) continue;
            QVector<QPointF> P;
            for (const Pt& q : g.points) P.push_back(map(q));
            const bool now = g.frame == frame;
            paintLine(p, P, g, lineColor(l, now), QColor(Qt::transparent), now ? 2.4 : 1.3, now);
        }
    for (const Join& j : b.joins) {
        const Line* a = dn::board::lineById(b, j.a);
        const Line* c = dn::board::lineById(b, j.b);
        const auto at = dn::board::joinPoint(b, j);
        if (!a || !c || !at || std::max(a->frame, c->frame) > frame) continue;
        paintMerge(p, map(*at), lineColor(l, a->frame == frame || c->frame == frame), l.paper, 4.2);
    }
    p.restore();
}

QImage resultImage(const Frame& f)
{
    if (f.result.empty()) return {};
    return QImage::fromData(QByteArray::fromBase64(QByteArray::fromStdString(f.result)), "PNG");
}

// ---- one frame of the storyboard
// The sentence of a frame, typed on the card: Enter keeps it (Shift+Enter a new line), Esc drops the change, a click
// elsewhere keeps it.
class InlineText : public QPlainTextEdit {
public:
    InlineText(const QString& text, QWidget* parent) : QPlainTextEdit(text, parent)
    {
        setFrameShape(QFrame::NoFrame);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFont(fontPx(this, 12.5));
        setPlaceholderText(qtr("What this step does, in a sentence"));
        const Look l = lookOf(parent);
        setStyleSheet(QStringLiteral("QPlainTextEdit{background:%1;color:%2;border:1.5px solid %3;border-radius:8px;padding:2px 4px;}")
                          .arg(l.card.name(), l.ink.name(), l.accent.name()));
        document()->setModified(false);
    }
    std::function<void(const QString&, bool)> done;

protected:
    void keyPressEvent(QKeyEvent* e) override
    {
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !(e->modifiers() & Qt::ShiftModifier)) {
            if (done) done(toPlainText().trimmed(), true);
            return;
        }
        if (e->key() == Qt::Key_Escape) {
            if (done) done(QString(), false);
            return;
        }
        QPlainTextEdit::keyPressEvent(e);
    }
    void focusOutEvent(QFocusEvent* e) override
    {
        QPlainTextEdit::focusOutEvent(e);
        if (done) done(toPlainText().trimmed(), document()->isModified());
    }
};

class FrameCard : public QWidget {
public:
    FrameCard(const Board* b, int index, bool editing, QWidget* parent) : QWidget(parent), board(b), index(index), editing(editing)
    {
        setFixedSize(300, 252);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
        result = resultImage(b->frames[index]);
        if (editing) {
            // The user, 2026-11-25 ("要双击弹开个面板才能写，很麻烦"): the sentence is typed right on the card.
            auto* ed = new InlineText(qs(b->frames[index].does), this);
            ed->setObjectName(QStringLiteral("frameText"));
            ed->setGeometry(textRect().toRect());
            ed->done = [this](const QString& t, bool keep) {
                if (committed) return;
                committed = true;
                if (textCommitted) textCommitted(this->index, t, keep);
            };
            QTimer::singleShot(0, ed, [ed] {
                ed->setFocus();
                ed->moveCursor(QTextCursor::End);
            });
        }
    }
    static QRectF textRect() { return QRectF(41, 129, 248, 64); }  // beside the number, above the run button
    const Board* board;
    int index;
    bool editing = false, committed = false;
    bool selected = false;
    QImage result;
    std::function<void(int)> clicked, doubleClicked, noteClicked, runClicked, textClicked;
    std::function<void(int, const QString&, bool)> textCommitted;  // the text, and whether to keep it (Esc: no)
    std::function<void(int, const QPoint&)> menuAsked;
    // Card 39X3: the card dragged left or right in the strip (the mouse's global position), and dropped there.
    std::function<void(int, const QPoint&)> dragMoved, dragDropped;

protected:
    QRectF noteRect, runRect, methodBox;
    QString methodTip;
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        const Frame& f = board->frames[index];
        const bool user = f.source == "user";
        QPainter p(this);
        if (dragging) p.setOpacity(0.45);  // card 39X3: the card being dragged stays faint where it was
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRectF r = QRectF(rect()).adjusted(3, 3, -3, -3);
        if (selected) {
            p.setPen(QPen(withAlpha(l.accent, 0.22), 6));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 13, 13);
        }
        p.setPen(selected ? QPen(l.accent, 1.5) : QPen(underMouse() ? mix(l.line, l.ink, 0.15) : l.line, 1));
        p.setBrush(l.card);
        p.drawRoundedRect(r, 13, 13);

        // the plan; once built, the plan and the result side by side
        const double pad = 12, gap = 8, th = 104;
        const bool split = !result.isNull();
        const double tw = split ? (r.width() - 2 * pad - gap) / 2 : r.width() - 2 * pad;
        const QRectF plan(r.left() + pad, r.top() + pad, tw, th), shot(plan.right() + gap, plan.top(), tw, th);
        p.setPen(Qt::NoPen);
        p.setBrush(l.paper);
        p.drawRoundedRect(plan, 8, 8);
        QPainterPath clip;
        clip.addRoundedRect(plan, 8, 8);
        p.save();
        p.setClipPath(clip);
        drawSchematic(p, plan, *board, index, l);
        if (std::none_of(board->lines.begin(), board->lines.end(), [&](const Line& g) { return g.frame == index; })) {
            p.setFont(fontPx(this, 11));
            p.setPen(l.faint);
            p.drawText(plan.adjusted(10, 0, -10, -8), Qt::AlignHCenter | Qt::AlignBottom, qtr("No lines: the sentence says it"));
        }
        p.restore();
        if (split) {
            QPainterPath c2;
            c2.addRoundedRect(shot, 8, 8);
            p.save();
            p.setClipPath(c2);
            const QSizeF is = result.size();
            const double s = std::max(shot.width() / is.width(), shot.height() / is.height());
            const QSizeF ds = is * s;
            p.drawImage(QRectF(shot.center() - QPointF(ds.width() / 2, ds.height() / 2), ds), result);
            p.restore();
        }
        auto caption = [&](const QRectF& t, const QString& s, bool warn) {
            p.setFont(fontPx(this, 10, QFont::DemiBold));
            const double w = QFontMetricsF(p.font()).horizontalAdvance(s) + 10;
            const QRectF c(t.left() + 6, t.top() + 6, w, 16);
            p.setPen(Qt::NoPen);
            p.setBrush(warn ? l.accent : withAlpha(l.card, 0.88));
            p.drawRoundedRect(c, 5, 5);
            p.setPen(warn ? l.onAccent : l.soft);
            p.drawText(c, Qt::AlignCenter, s);
        };
        caption(plan, qtr("Plan"), false);
        if (split) caption(shot, f.stale ? qtr("Changed: build again") : qtr("Result"), f.stale);

        // who gave it: a small tag in the plan's top-right corner (the user, 2026-11-25: no title, the number is enough)
        {
            const QString tag = user ? qtr("Yours") : QStringLiteral("AI");
            QFont tf = fontPx(this, 10, QFont::DemiBold);
            const double tagW = QFontMetricsF(tf).horizontalAdvance(tag) + 22;
            const QRectF tagR(plan.right() - 6 - tagW, plan.top() + 6, tagW, 16);
            const QColor tagC = user ? l.soft : l.accent;
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.card, 0.9));
            p.drawRoundedRect(tagR, 8, 8);
            p.setBrush(withAlpha(tagC, l.dark ? 0.2 : 0.1));
            p.drawRoundedRect(tagR, 8, 8);
            drawIcon(p, user ? Icon::Person : Icon::Spark, QRectF(tagR.left() + 5, tagR.top() + 2.5, 11, 11), l.ink, tagC);
            p.setFont(tf);
            p.setPen(mix(tagC, l.ink, l.dark ? 0.1 : 0.3));
            p.drawText(tagR.adjusted(16, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, tag);
        }

        // the number, and beside it what this step does; the AI's remark on a user's frame (one line; a click opens it)
        const double y0 = plan.bottom() + 12;
        const QRectF num(r.left() + pad, y0, 22, 22);
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? l.accent : mix(l.ink, l.card, 0.1));
        p.drawEllipse(num);
        p.setFont(fontPx(this, 11.5, QFont::Bold));
        p.setPen(selected ? l.onAccent : l.card);
        p.drawText(num, Qt::AlignCenter, QString::number(index + 1));
        const QRectF tr = textRect();
        p.setFont(fontPx(this, 12.5));
        p.setPen(f.does.empty() ? l.faint : l.ink);
        const QString does = f.does.empty() ? qtr("Click here and type what this step does") : qs(f.does);
        noteRect = {};
        if (editing) {
            // the inline editor sits here
        } else if (f.note.empty()) {
            const QRectF tb = tr.adjusted(5, 3, -4, 0);
            p.drawText(tb, Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, fitWrapped(QFontMetricsF(p.font()), does, tb));
        } else {
            const QRectF tb = tr.adjusted(5, 3, -4, -24);
            p.drawText(tb, Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, fitWrapped(QFontMetricsF(p.font()), does, tb));
            noteRect = QRectF(r.left() + pad - 2, tr.bottom() - 20, r.width() - 2 * pad + 4, 19);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.accent, l.dark ? 0.2 : 0.09));
            p.drawRoundedRect(noteRect, 6, 6);
            drawIcon(p, Icon::Spark, QRectF(noteRect.left() + 6, noteRect.top() + 4, 11, 11), l.ink, l.accent);
            p.setFont(fontPx(this, 11.5, QFont::Medium));
            p.setPen(mix(l.accent, l.ink, l.dark ? 0.15 : 0.3));
            p.drawText(noteRect.adjusted(22, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetricsF(p.font()).elidedText(qs(f.note), Qt::ElideRight, noteRect.width() - 28));
        }
        double y;

        // the method (a choice), what it works on, and run up to here
        y = r.bottom() - pad - 26;
        auto pill = [&](double x, const QString& cap, const QString& val, bool drop, double room) {
            QFont cf = fontPx(this, 10.5), vf = fontPx(this, 11.5, QFont::Medium);
            const double cw = QFontMetricsF(cf).horizontalAdvance(cap);
            const double vw = std::min({QFontMetricsF(vf).horizontalAdvance(val), 120.0, room - cw - (drop ? 34 : 22)});
            const double w = cw + vw + (drop ? 34 : 22);
            const QRectF pr(x, y, w, 26);
            p.setPen(QPen(l.line, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(pr.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
            p.setFont(cf);
            p.setPen(l.faint);
            p.drawText(QRectF(x + 9, y, cw + 1, 26), Qt::AlignVCenter | Qt::AlignLeft, cap);
            p.setFont(vf);
            p.setPen(val.isEmpty() ? l.faint : l.ink);
            p.drawText(QRectF(x + 9 + cw + 5, y, vw + 2, 26), Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(vf).elidedText(val, Qt::ElideRight, vw + 1));
            if (drop) drawIcon(p, Icon::Chevron, QRectF(pr.right() - 17, y + 7, 12, 12), l.faint, l.accent);
            return pr;
        };
        double x = r.left() + pad;
        const double end = r.right() - pad - 34;  // the run button's left
        // The user, 2026-11-25 ("method不应该让用户再选了"): the method is the AI's to choose; shown, not picked.
        // How the AI reads this frame (the user, 2026-11-25): its method and what it works on, two lines at most, read-only.
        if (!f.method.empty()) {
            const QRectF box(x, y - 14, end - x - 8, 40);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.accent, l.dark ? 0.16 : 0.07));
            p.drawRoundedRect(box, 8, 8);
            drawIcon(p, Icon::Spark, QRectF(box.left() + 7, box.top() + 6, 11, 11), l.ink, l.accent);
            p.setFont(fontPx(this, 11.5));
            p.setPen(mix(l.accent, l.ink, l.dark ? 0.25 : 0.45));
            const QString read = f.targets.empty() ? qs(f.method) : qtr("%1 · on %2", qs(f.method), qs(f.targets));
            const QRectF tr2 = box.adjusted(23, 3, -6, -3);
            const QString shown = fitWrapped(QFontMetricsF(p.font()), read, tr2);
            const double th = QFontMetricsF(p.font()).boundingRect(tr2, Qt::TextWordWrap, shown).height();
            p.drawText(tr2.adjusted(0, std::max(0.0, (tr2.height() - th) / 2), 0, 0), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, shown);
            methodTip = read;
            methodBox = box;
        }
        runRect = QRectF(r.right() - pad - 28, y - 1, 28, 28);
        p.setPen(Qt::NoPen);
        p.setBrush(l.fill);
        p.drawRoundedRect(runRect, 8, 8);
        drawIcon(p, Icon::RunTo, runRect.adjusted(6, 6, -6, -6), l.soft, l.accent);
    }
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::ToolTip) {
            auto* he = static_cast<QHelpEvent*>(e);
            if (runRect.contains(he->pos())) setToolTip(qtr("Build up to this frame (only what changed is built again)"));
            else if (noteRect.contains(he->pos())) setToolTip(qtr("Open the AI's note"));
            else if (methodBox.contains(he->pos())) setToolTip(qtr("How the AI reads this frame: %1", methodTip));
            else if (textRect().contains(he->pos()))
                setToolTip(board->frames[index].does.empty() ? qtr("Click to type what this step does")
                                                              : qs(board->frames[index].does) + QStringLiteral("\n\n") + qtr("Click to type what this step does"));
            else setToolTip(qtr("Right-click to insert, move or delete"));
        }
        return QWidget::event(e);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        const QPointF at = e->position();
        if (e->button() == Qt::RightButton) {
            if (menuAsked) menuAsked(index, e->globalPosition().toPoint());
        } else if (runRect.contains(at)) {
            if (runClicked) runClicked(index);
        } else if (noteRect.contains(at)) {
            if (noteClicked) noteClicked(index);
        } else if (textRect().contains(at) && !editing) {
            if (textClicked) textClicked(index);
        } else if (e->button() == Qt::LeftButton) {
            // card 39X3: a click picks the frame when the mouse comes up without moving; held and moved, the card is dragged
            pressed = true;
            pressAt = at;
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (!pressed || !(e->buttons() & Qt::LeftButton)) return;
        if (!dragging && QLineF(pressAt, e->position()).length() < QApplication::startDragDistance()) return;
        if (!dragging) {
            dragging = true;
            setCursor(Qt::ClosedHandCursor);
            update();
        }
        if (dragMoved) dragMoved(index, e->globalPosition().toPoint());
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (!pressed) return;
        pressed = false;
        if (dragging) {
            dragging = false;
            setCursor(Qt::PointingHandCursor);
            update();
            if (dragDropped) dragDropped(index, e->globalPosition().toPoint());
        } else if (clicked) {
            clicked(index);
        }
    }
    void mouseDoubleClickEvent(QMouseEvent*) override
    {
        if (textClicked) textClicked(index);
    }
    bool pressed = false, dragging = false;
    QPointF pressAt;
};

// Card 39X3: where a dragged frame card would go, between two cards.
class DropMarker : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(l.accent);
        const QRectF r = QRectF(rect());
        p.drawRoundedRect(QRectF(r.center().x() - 1.5, r.top() + 8, 3, r.height() - 16), 1.5, 1.5);
        p.drawEllipse(QPointF(r.center().x(), r.top() + 6), 4, 4);
        p.drawEllipse(QPointF(r.center().x(), r.bottom() - 6), 4, 4);
    }
};

// The card that adds a frame.
class AddFrameCard : public QWidget {
public:
    AddFrameCard(bool first, bool noImage, QWidget* parent) : QWidget(parent), first(first), noImage(noImage)
    {
        setFixedSize(first ? 300 : 132, 252);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }
    bool first;
    bool noImage;  // the user, 2026-11-25: with no reference image yet, the first card adds one (not an empty frame)
    std::function<void()> clicked;

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(3.5, 3.5, -3.5, -3.5);
        p.setPen(QPen(underMouse() ? l.faint : l.line, 1.2, Qt::DashLine));
        p.setBrush(underMouse() ? QBrush(l.fill) : QBrush(Qt::NoBrush));
        p.drawRoundedRect(r, 13, 13);
        const QPointF c(r.center().x(), r.center().y() - (first ? 22 : 12));
        p.setPen(Qt::NoPen);
        p.setBrush(l.fill);
        p.drawEllipse(c, 17, 17);
        drawIcon(p, noImage ? Icon::Image : Icon::Plus, QRectF(c.x() - 9, c.y() - 9, 18, 18), l.soft, l.accent);
        p.setFont(fontPx(this, 12.5, QFont::Medium));
        p.setPen(l.soft);
        p.drawText(QRectF(r.left(), c.y() + 24, r.width(), 20), Qt::AlignCenter,
                   noImage ? qtr("Add a reference image first") : first ? qtr("Add the first frame") : qtr("Add a frame"));
        if (first) {
            p.setFont(fontPx(this, 11.5));
            p.setPen(l.faint);
            p.drawText(QRectF(r.left() + 28, c.y() + 46, r.width() - 56, 40), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                       noImage ? qtr("The frames are drawn on it") : qtr("A sentence is enough: drawing is optional"));
        }
    }
    void mousePressEvent(QMouseEvent*) override
    {
        if (clicked) clicked();
    }
};

}  // namespace

// ---- the board: the reference image, the lines, their points
class StrategyBoardCanvas : public QWidget {
public:
    explicit StrategyBoardCanvas(StrategyBoard* owner) : QWidget(owner), owner(owner)
    {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(300);
    }
    StrategyBoard* owner;
    double zoom = 1.0;
    QPointF pan;
    int hoverLine = -1, hoverPoint = -1;
    int selLine = -1, selPoint = -1;
    bool dragging = false, dragMoved = false;
    QVector<QPointF> drawing;  // a line being drawn (image pixels)
    QPointF mouseImage;
    bool mouseIn = false;
    QWidget* emptyHint = nullptr;
    QWidget* opacityBar = nullptr;
    QWidget* modeSwitch = nullptr;

    const Board& board() const { return owner->m_board; }
    bool sideBySide() const { return owner->m_mode == StrategyBoard::Mode::SideBySide; }
    QSizeF imageSize() const
    {
        const QImage& im = owner->image(owner->m_imageIndex);
        return im.isNull() ? QSizeF(1200, 1200) : QSizeF(im.size());
    }
    QRectF paneRect(int i) const
    {
        const QRectF r = QRectF(rect());
        if (!sideBySide()) return r;
        return i == 0 ? QRectF(r.left(), r.top(), r.width() / 2, r.height()) : QRectF(r.center().x(), r.top(), r.width() / 2, r.height());
    }
    struct View {
        double s = 1;
        QPointF o;
        QPointF map(const QPointF& q) const { return o + q * s; }
        QPointF unmap(const QPointF& w) const { return (w - o) / s; }
    };
    View viewOf(const QRectF& pane) const
    {
        const QSizeF is = imageSize();
        const double reserve = emptyHint && !emptyHint->property("centered").toBool() && pane.width() > 1000 ? emptyHint->width() + 40 : 0;
        const QRectF in = pane.adjusted(36, 30, -36 - reserve, -64);
        View v;
        v.s = std::min(in.width() / is.width(), in.height() / is.height()) * zoom;
        const QPointF c = QPointF(is.width() / 2, is.height() / 2) + pan;
        v.o = QPointF(in.center().x(), in.center().y()) - c * v.s;
        return v;
    }
    int editPane() const { return sideBySide() ? 1 : 0; }
    View editView() const { return viewOf(paneRect(editPane())); }
    bool lit(const Line& g) const { return owner->m_frame < 0 || g.frame == owner->m_frame; }
    bool editable(const Line& g) const { return lit(g) && g.image == owner->m_imageIndex; }

    void paintDotGrid(QPainter& p, const QRectF& pane, const Look& l)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.ink, l.dark ? 0.13 : 0.11));
        const double step = 22;
        for (double y = pane.top() + 11; y < pane.bottom(); y += step)
            for (double x = pane.left() + 11; x < pane.right(); x += step) p.drawEllipse(QPointF(x, y), 0.9, 0.9);
    }
    void paintPoints(QPainter& p, const QVector<QPointF>& P, const Line& g, int gi, const Look& l)
    {
        const QColor c = l.accent;
        for (int i = 0; i < P.size(); ++i) {
            const bool sel = gi == selLine && i == selPoint;
            const bool hov = gi == hoverLine && i == hoverPoint;
            if (sel && dragging && g.curve && P.size() > 2) {
                const QPointF h = handleAt(P, i, g.closed);
                const QPointF h1 = P[i] - h * 1.6, h2 = P[i] + h * 1.6;
                p.setPen(QPen(withAlpha(c, 0.75), 1.1));
                p.drawLine(h1, h2);
                for (const QPointF& e : {h1, h2}) {
                    p.save();
                    p.translate(e);
                    p.rotate(45);
                    p.setPen(QPen(c, 1.3));
                    p.setBrush(l.paper);
                    p.drawRect(QRectF(-3.2, -3.2, 6.4, 6.4));
                    p.restore();
                }
            }
            if (sel) {
                p.setPen(Qt::NoPen);
                p.setBrush(withAlpha(c, 0.2));
                p.drawEllipse(P[i], 11, 11);
                p.setPen(QPen(l.paper, 2));
                p.setBrush(c);
                p.drawEllipse(P[i], 6, 6);
            } else {
                const double rr = hov ? 6.2 : 4.2;
                if (hov) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(withAlpha(c, 0.16));
                    p.drawEllipse(P[i], 10, 10);
                }
                p.setPen(QPen(c, 1.7));
                p.setBrush(hov ? mix(l.paper, c, 0.3) : l.paper);
                p.drawEllipse(P[i], rr, rr);
            }
            if (sel && dragging) {
                const QPointF q = qp(g.points[i]);
                const QString s = QString::number(int(std::round(q.x()))) + QStringLiteral(", ") + QString::number(int(std::round(q.y())));
                p.setFont(fontPx(this, 11, QFont::Medium));
                const double w = QFontMetricsF(p.font()).horizontalAdvance(s) + 14;
                const QRectF tag(P[i].x() + 14, P[i].y() - 30, w, 20);
                p.setPen(Qt::NoPen);
                p.setBrush(l.dark ? QColor(236, 237, 240) : QColor(32, 33, 36));
                p.drawRoundedRect(tag, 6, 6);
                p.setPen(l.dark ? QColor(30, 31, 33) : QColor(255, 255, 255));
                p.drawText(tag, Qt::AlignCenter, s);
            }
        }
    }
    void paintPane(QPainter& p, int pane, const Look& l)
    {
        const QRectF r = paneRect(pane);
        const View v = viewOf(r);
        const bool reference = sideBySide() && pane == 0;
        p.save();
        p.setClipRect(r);
        p.fillRect(r, l.paper);
        if (!reference) paintDotGrid(p, r, l);
        const QImage& image = owner->image(owner->m_imageIndex);
        const QSizeF is = imageSize();
        const QRectF ir(v.map(QPointF(0, 0)), v.map(QPointF(is.width(), is.height())));
        const double op = reference ? 1.0 : (sideBySide() ? 0.0 : owner->m_opacity);
        if (!image.isNull() && op > 0) {
            QPainterPath clip;
            clip.addRoundedRect(ir, 10, 10);
            p.save();
            p.setClipPath(clip, Qt::IntersectClip);
            p.setOpacity(op);
            p.drawImage(ir, image);
            p.restore();
            p.setPen(QPen(withAlpha(l.ink, 0.08 + 0.06 * op), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(ir.adjusted(-0.5, -0.5, 0.5, 0.5), 10, 10);
        }
        const Board& b = board();
        const QColor halo = withAlpha(l.paper, 0.72);
        for (int pass = 0; pass < 2; ++pass)
            for (int gi = 0; gi < b.lines.size(); ++gi) {
                const Line& g = b.lines[gi];
                if (g.image != owner->m_imageIndex || (pass == 1) != lit(g)) continue;
                QVector<QPointF> P;
                for (const Pt& q : g.points) P.push_back(v.map(qp(q)));
                QColor c = lineColor(l, lit(g));
                if (reference) c = withAlpha(c, 0.6);
                paintLine(p, P, g, c, reference ? QColor(Qt::transparent) : halo, lit(g) ? 2.4 : 1.6, true);
                if (!reference && lit(g) && g.frame >= 0 && !P.isEmpty()) {  // the frame's number at the line's start
                    QPointF at = P[0];
                    if (g.closed) {
                        QPointF m;
                        for (const QPointF& q : P) m += q;
                        at = m / double(P.size());
                    } else if (P.size() > 1) {
                        const QPointF t = P[1] - P[0];
                        const double len = std::hypot(t.x(), t.y());
                        if (len > 1e-6) at -= t / len * 17;
                    }
                    p.setPen(QPen(l.paper, 2));
                    p.setBrush(c);
                    p.drawEllipse(at, 9.5, 9.5);
                    p.setFont(fontPx(this, 10.5, QFont::Bold));
                    p.setPen(l.onAccent);
                    p.drawText(QRectF(at.x() - 10, at.y() - 10, 20, 20), Qt::AlignCenter, QString::number(g.frame + 1));
                }
            }
        for (const Join& j : b.joins) {
            const Line* a = dn::board::lineById(b, j.a);
            const Line* c = dn::board::lineById(b, j.b);
            const auto at = dn::board::joinPoint(b, j);
            if (!a || !c || !at || a->image != owner->m_imageIndex) continue;
            QColor col = lineColor(l, lit(*a) || lit(*c));
            if (reference) col = withAlpha(col, 0.6);
            paintMerge(p, v.map(qp(*at)), col, l.paper, 8.5);
        }
        if (!reference)
            for (int gi = 0; gi < b.lines.size(); ++gi) {
                const Line& g = b.lines[gi];
                if (!editable(g)) continue;
                QVector<QPointF> P;
                for (const Pt& q : g.points) P.push_back(v.map(qp(q)));
                paintPoints(p, P, g, gi, l);
            }
        if (!reference && !drawing.isEmpty()) {  // the line being drawn, and where the next click puts its point
            QVector<QPointF> P;
            for (const QPointF& q : drawing) P.push_back(v.map(q));
            QVector<QPointF> Q = P;
            if (mouseIn) Q.push_back(v.map(mouseImage));
            Line g;
            g.curve = owner->m_tool == StrategyBoard::Tool::Curve;
            paintLine(p, Q, g, withAlpha(l.accent, 0.85), halo, 2.2, false);
            const bool closing = P.size() >= 3 && mouseIn && QLineF(v.map(mouseImage), P[0]).length() < 12;
            for (int i = 0; i < P.size(); ++i) {
                p.setPen(QPen(l.accent, 1.7));
                p.setBrush(i == 0 && closing ? l.accent : l.paper);
                p.drawEllipse(P[i], i == 0 && closing ? 7 : 4.2, i == 0 && closing ? 7 : 4.2);
            }
        }
        if (sideBySide()) {
            const QString name = reference ? qtr("Reference") : qtr("Board");
            p.setFont(fontPx(this, 11, QFont::DemiBold));
            const double w = QFontMetricsF(p.font()).horizontalAdvance(name) + 16;
            const QRectF t(r.left() + 14, r.top() + 14, w, 22);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.card, 0.92));
            p.drawRoundedRect(t, 7, 7);
            p.setPen(l.soft);
            p.drawText(t, Qt::AlignCenter, name);
        }
        p.restore();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QPainterPath round;
        round.addRoundedRect(QRectF(rect()), 8, 8);
        p.setClipPath(round);
        paintPane(p, 0, l);
        if (sideBySide()) {
            paintPane(p, 1, l);
            p.setPen(QPen(l.line, 1));
            p.drawLine(QPointF(rect().center().x() + 0.5, 0), QPointF(rect().center().x() + 0.5, height()));
        }
        p.setFont(fontPx(this, 11, QFont::Medium));
        p.setPen(l.faint);
        QString hint;
        if (owner->m_tool != StrategyBoard::Tool::Select)
            hint = drawing.isEmpty() ? qtr("Click to place points · back on the first point closes it · double-click or Enter ends it")
                                     : qtr("Double-click or Enter ends the line · Esc drops it");
        p.drawText(QRectF(width() - 760, height() - 34, 690, 20), Qt::AlignRight | Qt::AlignVCenter, hint);
        p.drawText(QRectF(width() - 70, height() - 34, 56, 20), Qt::AlignRight | Qt::AlignVCenter, QString::number(int(std::round(zoom * 100))) + QLatin1Char('%'));
    }
    void resizeEvent(QResizeEvent*) override { place(); }
    bool hitPoint(const QPointF& at, int* gi, int* pi) const
    {
        const View v = editView();
        double best = 10;
        bool found = false;
        const Board& b = board();
        for (int g = 0; g < b.lines.size(); ++g) {
            if (!editable(b.lines[g])) continue;
            for (int i = 0; i < b.lines[g].points.size(); ++i) {
                const QPointF d = v.map(qp(b.lines[g].points[i])) - at;
                const double dist = std::hypot(d.x(), d.y());
                if (dist < best) best = dist, *gi = g, *pi = i, found = true;
            }
        }
        return found;
    }
    // A line under the point (any frame): its index, and after which point a new one goes.
    int hitLine(const QPointF& at, int* after) const
    {
        const View v = editView();
        const Board& b = board();
        for (int pass = 0; pass < 2; ++pass)
            for (int g = 0; g < b.lines.size(); ++g) {
                const Line& line = b.lines[g];
                if (line.image != owner->m_imageIndex || (pass == 0) != lit(line)) continue;
                QVector<QPointF> P;
                for (const Pt& q : line.points) P.push_back(v.map(qp(q)));
                QPainterPathStroker st;
                st.setWidth(12);
                if (!st.createStroke(linePath(P, line.curve, line.closed)).contains(at)) continue;
                if (after) {  // the segment nearest the click
                    double best = 1e18;
                    const int n = int(P.size()), segs = line.closed ? n : n - 1;
                    for (int i = 0; i < segs; ++i) {
                        const QLineF s(P[i], P[(i + 1) % n]);
                        const QPointF d = s.p2() - s.p1();
                        const double len2 = d.x() * d.x() + d.y() * d.y();
                        double t = len2 > 0 ? QPointF::dotProduct(at - s.p1(), d) / len2 : 0;
                        t = std::clamp(t, 0.0, 1.0);
                        const double dist = QLineF(at, s.p1() + d * t).length();
                        if (dist < best) best = dist, *after = i;
                    }
                }
                return g;
            }
        return -1;
    }
    void finishDrawing(bool closed)
    {
        QVector<QPointF> pts = drawing;
        drawing.clear();
        if (pts.size() >= 2) {
            int frame = owner->m_frame;
            if (frame < 0) {
                if (owner->m_board.frames.empty()) owner->userAddFrame(0);
                frame = std::max(0, int(owner->m_board.frames.size()) - 1);
            }
            owner->userAddLine(frame, pts, owner->m_tool == StrategyBoard::Tool::Curve, closed && pts.size() >= 3);
        }
        update();
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        mouseIn = true;
        mouseImage = editView().unmap(e->position());
        if (dragging && selLine >= 0) {
            owner->m_board.lines[selLine].points[selPoint] = pt(mouseImage);
            dragMoved = true;
            update();
            return;
        }
        int g = -1, i = -1;
        hitPoint(e->position(), &g, &i);
        if (g != hoverLine || i != hoverPoint) {
            hoverLine = g, hoverPoint = i;
        }
        if (owner->m_tool == StrategyBoard::Tool::Select) setCursor(g >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
        else setCursor(Qt::CrossCursor);
        update();
    }
    void leaveEvent(QEvent*) override
    {
        mouseIn = false;
        update();
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        setFocus();
        if (e->button() != Qt::LeftButton) return;
        if (sideBySide() && e->position().x() < width() / 2.0) return;  // the reference is shown, not drawn on
        const View v = editView();
        if (owner->m_tool != StrategyBoard::Tool::Select) {
            const QPointF q = v.unmap(e->position());
            if (drawing.size() >= 3 && QLineF(v.map(drawing.front()), e->position()).length() < 12) {
                finishDrawing(true);
                return;
            }
            drawing.push_back(q);
            update();
            return;
        }
        int g = -1, i = -1;
        if (hitPoint(e->position(), &g, &i)) {
            selLine = g, selPoint = i, dragging = true, dragMoved = false;
            setCursor(Qt::ClosedHandCursor);
        } else {
            // Another frame's (faint) line is not picked and does not switch frames (the user, 2026-11-25: writing frame 2,
            // a click on frame 1's line jumped to frame 1). Frames are switched in the storyboard strip.
            selLine = selPoint = -1;
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent*) override
    {
        if (dragging && dragMoved && selLine >= 0) {
            const Pt to = owner->m_board.lines[selLine].points[selPoint];
            owner->userMovePoint(selLine, selPoint, qp(to));
        }
        dragging = false;
        setCursor(owner->m_tool == StrategyBoard::Tool::Select ? (hoverLine >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor) : Qt::CrossCursor);
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        if (owner->m_tool != StrategyBoard::Tool::Select) {
            if (drawing.size() >= 2) drawing.pop_back();  // the double-click's second press put a point already
            finishDrawing(false);
            return;
        }
        int after = -1;
        const int g = hitLine(e->position(), &after);
        if (g < 0 || after < 0 || !editable(board().lines[g])) return;
        Board& b = owner->m_board;
        Line& line = b.lines[g];
        line.points.insert(line.points.begin() + after + 1, pt(editView().unmap(e->position())));
        line.source = "user";
        selLine = g, selPoint = after + 1;
        owner->userChanged(line.frame, "added a point to " + line.id + " in frame " + std::to_string(line.frame + 1));
        update();
    }
    void wheelEvent(QWheelEvent* e) override
    {
        zoom = std::clamp(zoom * std::pow(1.0015, e->angleDelta().y()), 0.25, 8.0);
        update();
    }

public:
    void place()
    {
        if (opacityBar) opacityBar->move(16, height() - opacityBar->height() - 16);
        if (modeSwitch) modeSwitch->move(width() - modeSwitch->width() - 16, 16);
        if (emptyHint && emptyHint->property("centered").toBool()) {
            const QRectF pane = paneRect(editPane());
            emptyHint->move(int(pane.center().x() - emptyHint->width() / 2.0), int(pane.center().y() - emptyHint->height() / 2.0 - 10));
        } else if (emptyHint) {
            const QRectF pane = paneRect(editPane());
            const View v = viewOf(pane);
            const double right = v.map(QPointF(imageSize().width(), 0)).x();
            const double x = right + 32 + emptyHint->width() <= pane.right() - 16 ? right + 32 : pane.center().x() - emptyHint->width() / 2.0;
            emptyHint->move(int(x), int(pane.center().y() - emptyHint->height() / 2.0 - 10));
        }
    }
};

namespace {

// The board with no reference image yet (the user, 2026-11-25: "add ref image 有点隐蔽"): one big target in the middle of the
// board; a click opens the file dialog, an image dragged anywhere onto the window is taken too.
class ImageDrop : public QWidget {
public:
    ImageDrop(QWidget* parent, std::function<void()> pick) : QWidget(parent), pick(std::move(pick))
    {
        setFixedSize(460, 280);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
        setObjectName(QStringLiteral("addImage"));
        setProperty("centered", true);
    }
    std::function<void()> pick;
    bool dragging = false;

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        const bool hot = underMouse() || dragging;
        p.setPen(QPen(hot ? l.accent : l.faint, 1.5, Qt::DashLine));
        p.setBrush(hot ? withAlpha(l.accent, l.dark ? 0.10 : 0.05) : QColor(l.card));
        p.drawRoundedRect(r, 18, 18);
        const QPointF c(r.center().x(), r.top() + 92);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.accent, l.dark ? 0.20 : 0.10));
        p.drawEllipse(c, 30, 30);
        drawIcon(p, Icon::Image, QRectF(c.x() - 15, c.y() - 15, 30, 30), l.accent, l.accent);
        p.setFont(fontPx(this, 17, QFont::DemiBold));
        p.setPen(l.ink);
        p.drawText(QRectF(r.left(), c.y() + 44, r.width(), 26), Qt::AlignCenter, qtr("Add a reference image"));
        p.setFont(fontPx(this, 12.5));
        p.setPen(l.soft);
        p.drawText(QRectF(r.left() + 30, c.y() + 76, r.width() - 60, 40), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   qtr("Click to choose a photo or sketch, or drag one in. The storyboard is drawn on it."));
    }
    void mousePressEvent(QMouseEvent*) override
    {
        if (pick) pick();
    }
};

// What the empty board says: who draws first, and how the tools work.
class EmptyHint : public QWidget {
public:
    EmptyHint(QWidget* parent, std::function<void()> aiFirst, std::function<void()> meFirst) : QWidget(parent)
    {
        setFixedSize(440, 300);
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(28, 26, 28, 22);
        v->setSpacing(0);
        v->addSpacing(80);
        auto* row = new QHBoxLayout;
        row->setSpacing(10);
        auto* ai = new Button(qtr("Let the AI draft it"), Button::Primary, this);
        ai->hasIcon = true;
        ai->icon = Icon::Spark;
        auto* me = new Button(qtr("I'll draw first"), Button::Secondary, this);
        QObject::connect(ai, &QAbstractButton::clicked, this, [aiFirst] { aiFirst(); });
        QObject::connect(me, &QAbstractButton::clicked, this, [meFirst] { meFirst(); });
        row->addWidget(ai);
        row->addWidget(me);
        row->addStretch(1);
        v->addLayout(row);
        v->addStretch(1);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(6, 6, -6, -6);
        for (int i = 3; i >= 1; --i) {
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(QColor(0, 0, 0), (l.dark ? 0.16 : 0.035) / i));
            p.drawRoundedRect(r.adjusted(-i * 1.5, -i * 1.5 + 2, i * 1.5, i * 1.5 + 2), 16 + i, 16 + i);
        }
        p.setPen(QPen(l.line, 1));
        p.setBrush(l.card);
        p.drawRoundedRect(r, 16, 16);
        p.setFont(fontPx(this, 16, QFont::DemiBold));
        p.setPen(l.ink);
        p.drawText(QRectF(28, 26, width() - 56, 24), Qt::AlignLeft | Qt::AlignVCenter, qtr("Who draws first?"));
        p.setFont(fontPx(this, 12.5));
        p.setPen(l.soft);
        p.drawText(QRectF(28, 54, width() - 56, 40), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                   qtr("The AI reads the photo and drafts the frames for you to confirm, or you sketch a few and hand them over."));
        const double y0 = 176;
        p.setPen(QPen(l.line, 1));
        p.drawLine(QPointF(28, y0 - 10), QPointF(width() - 28, y0 - 10));
        struct K {
            Icon i;
            const char* name;
            const char* how;
        };
        const K ks[3] = {{Icon::Polyline, "Polyline", "A few clicks; back on the first point: a face"},
                         {Icon::Curve, "Curve", "The same, smooth: where a part grows"},
                         {Icon::Merge, "Join", "Drag one line's end onto another's"}};
        for (int i = 0; i < 3; ++i) {
            const double y = y0 + i * 30;
            QRectF ib(28, y + 2, 24, 24);
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.accent, l.dark ? 0.18 : 0.09));
            p.drawRoundedRect(ib, 7, 7);
            drawIcon(p, ks[i].i, ib.adjusted(4, 4, -4, -4), l.ink, l.accent);
            p.setFont(fontPx(this, 12.5, QFont::DemiBold));
            p.setPen(l.ink);
            p.drawText(QRectF(62, y, 64, 28), Qt::AlignVCenter | Qt::AlignLeft, qtr(ks[i].name));
            p.setFont(fontPx(this, 12));
            p.setPen(l.soft);
            p.drawText(QRectF(128, y, width() - 156, 28), Qt::AlignVCenter | Qt::AlignLeft, qtr(ks[i].how));
        }
    }
};

class BoardCard : public QWidget {
public:
    explicit BoardCard(QWidget* parent) : QWidget(parent) {}

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(l.line, 1));
        p.setBrush(l.card);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 14, 14);
    }
};

QLabel* label(const QString& text, QWidget* parent, double px, int weight, bool soft)
{
    auto* lb = new QLabel(text, parent);
    lb->setFont(fontPx(parent, px, weight));
    const Look l = lookOf(parent);
    QPalette pal = lb->palette();
    pal.setColor(QPalette::WindowText, soft ? l.soft : l.ink);
    lb->setPalette(pal);
    return lb;
}

class TitleIcon : public QWidget {
public:
    explicit TitleIcon(QWidget* parent) : QWidget(parent) { setFixedSize(30, 30); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Look l = lookOf(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.accent, l.dark ? 0.22 : 0.11));
        p.drawRoundedRect(QRectF(rect()), 9, 9);
        drawIcon(p, Icon::Board, QRectF(6, 6, 18, 18), l.ink, l.accent);
    }
};

bool waitsForAi(const Board& b) { return b.state == "confirmed" || b.state == "handed_over" || b.state == "run_to"; }

// The request "Copy the request for the AI" puts on the clipboard: what the user asked, not always "build it".
// The user, 2026-11-25: after "Let the AI draft it" the copied text still asked to build a confirmed storyboard.
QString askText(const Board& b)
{
    if (b.state == "handed_over" && b.frames.empty())
        return qtr("Draft my modeling storyboard in Sophicfire: read it and its reference image (storyboard op=get), write the frames and their lines (storyboard op=write), then wait for me to confirm (storyboard op=wait). Do not change the model before I confirm.");
    if (b.state == "handed_over")
        return qtr("I started a modeling storyboard in Sophicfire and hand it to you: read it (storyboard op=get), complete it (storyboard op=write: the missing frames, methods and hidden parts, keeping my frames as they are), then wait for me to confirm (storyboard op=wait). Do not change the model before I confirm.");
    if (b.state == "run_to")
        return qtr("Read my modeling storyboard in Sophicfire (storyboard op=get) and build it up to frame %1, frame by frame; after each frame, storyboard op=frame_done.", QString::number(b.runTo + 1));
    return qtr("Read my confirmed modeling storyboard in Sophicfire (storyboard op=get) and build it frame by frame; after each frame, storyboard op=frame_done.");
}

QString stateWords(const Board& b, bool listening = false, bool copied = false, int connection = 2)
{
    if (b.state == "draft") return qtr("Waiting for you · the model is untouched until you confirm");
    if (b.state == "review") return qtr("The AI wrote how it reads each frame (blue, under each frame): check it, then confirm to build");
    // The user, 2026-11-25 ("我点了build，但是不知道ai有没有在建模"): say whether an AI is actually waiting on this board.
    if (waitsForAi(b) && listening) return qtr("Sent · the AI is picking it up");
    if (waitsForAi(b) && copied) return qtr("Copied · paste it into your AI client");
    // The user, 2026-11-25: an AI client connected before the storyboard existed has no storyboard tool; say so.
    if (waitsForAi(b) && connection == 1)
        return qtr("Your AI app is still running Sophicfire's old connection, without the storyboard. Restarting Sophicfire does not fix it: quit and reopen Claude (in Claude Code: /mcp, Reconnect sophicfire)");
    if (b.state == "handed_over" && b.frames.empty()) return qtr("No AI is waiting on this board yet: ask your AI client to draft it (Copy the request for the AI)");
    if (b.state == "handed_over") return qtr("No AI is waiting on this board yet: ask your AI client to complete it (Copy the request for the AI)");
    if (waitsForAi(b)) return qtr("No AI is waiting on this board yet: ask your AI client to build it");
    if (b.state == "building") {
        const int built = int(std::count_if(b.frames.begin(), b.frames.end(), [](const Frame& f) { return f.built && !f.stale; }));
        return qtr("The AI is building · %1 of %2 frames done", QString::number(built), QString::number(b.frames.size()));
    }
    if (b.state == "done") return qtr("Built");
    return b.frames.empty() ? qtr("No storyboard yet") : qtr("Your draft · hand it to the AI when ready");
}

}  // namespace

// ---- the window
StrategyBoard::StrategyBoard(QWidget* parent) : QWidget(parent)
{
    setWindowTitle(qtr("Modeling Strategy"));
    setFocusPolicy(Qt::StrongFocus);
    resize(1440, 960);
    setAcceptDrops(true);  // a reference image dragged onto the window is added
    auto* tick = new QTimer(this);  // whether an AI is waiting on the board changes without the board changing
    connect(tick, &QTimer::timeout, this, [this] {
        if (isVisible()) updateStatus();
    });
    tick->start(1000);
    rebuild();
}

void StrategyBoard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window));
}

void StrategyBoard::changeEvent(QEvent* e)
{
    if (e->type() == QEvent::PaletteChange && m_canvas) rebuild();
    QWidget::changeEvent(e);
}

const QImage& StrategyBoard::image(int i)
{
    static const QImage none;
    if (m_imagePaths != [&] {
            QStringList l;
            for (const std::string& s : m_board.images) l << qs(s);
            return l;
        }()) {
        m_imagePaths.clear();
        m_images.clear();
        for (const std::string& s : m_board.images) {
            m_imagePaths << qs(s);
            QImage im(qs(s));
            if (m_invert && !im.isNull()) {
                im = im.convertToFormat(QImage::Format_RGB32);
                im.invertPixels();
            }
            m_images << im;
        }
    }
    return i >= 0 && i < m_images.size() ? m_images[i] : none;
}

void StrategyBoard::setBoard(const Board& b)
{
    m_board = b;
    if (m_frame >= int(m_board.frames.size())) m_frame = -1;
    if (m_imageIndex >= int(m_board.images.size())) m_imageIndex = 0;
    if (m_canvas) {
        m_canvas->drawing.clear();
        m_canvas->selLine = m_canvas->selPoint = m_canvas->hoverLine = m_canvas->hoverPoint = -1;
    }
    rebuild();
}

void StrategyBoard::rebuild()
{
    for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        w->hide();
        w->deleteLater();
    }
    // what the canvas held over a rebuild: the view, the line being drawn
    double zoom = 1;
    QPointF pan;
    QVector<QPointF> drawing;
    int selLine = -1, selPoint = -1;
    if (m_canvas) zoom = m_canvas->zoom, pan = m_canvas->pan, drawing = m_canvas->drawing, selLine = m_canvas->selLine, selPoint = m_canvas->selPoint;
    m_canvas = nullptr;
    const int scrollX = m_scroll ? m_scroll->horizontalScrollBar()->value() : 0;  // the strip stays where the user left it
    m_scroll = nullptr;
    m_status = nullptr;
    m_copyAsk = nullptr;
    delete layout();
    const Look l = lookOf(this);
    if (m_opacity < 0) m_opacity = l.dark ? 0.25 : 0.55;
    const bool empty = m_board.frames.empty() && m_board.lines.empty();
    const bool anyUser = std::any_of(m_board.frames.begin(), m_board.frames.end(), [](const Frame& f) { return f.source == "user"; }) ||
                         std::any_of(m_board.lines.begin(), m_board.lines.end(), [](const Line& g) { return g.source == "user"; });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 20, 24, 14);
    v->setSpacing(0);

    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    head->addWidget(new TitleIcon(this));
    head->addSpacing(4);
    head->addWidget(label(qtr("Modeling Strategy"), this, 18, QFont::DemiBold, false));
    head->addSpacing(6);
    {
        auto* file = new Button(qtr("File"), Button::Secondary, this);
        file->setObjectName(QStringLiteral("fileMenu"));
        file->hasIcon = true;
        file->icon = Icon::Chevron;
        connect(file, &QAbstractButton::clicked, this, [this, file] {
            QMenu m(this);
            const QString last = lastInfo ? lastInfo() : QString();
            QAction* cont = m.addAction(last.isEmpty() ? qtr("Continue the Last Storyboard") : qtr("Continue the Last Storyboard (%1)", last), this, [this] {
                if (openLast) openLast();
            });
            cont->setEnabled(!last.isEmpty());
            m.addSeparator();
            m.addAction(qtr("Open Storyboard…"), this, [this] {
                if (openFile) openFile();
            });
            m.addAction(qtr("Save Storyboard As…"), this, [this] {
                if (saveFile) saveFile();
            });
            m.exec(file->mapToGlobal(QPoint(0, file->height() + 4)));
        });
        head->addWidget(file);
    }
    head->addSpacing(10);
    auto chip = [&](const QString& cap, const std::string& val) {
        auto* c = new Chip(cap, val.empty() ? qtr("not set") : qs(val), this);
        c->placeholder = val.empty();
        head->addWidget(c);
    };
    chip(qtr("Kind"), m_board.kind);
    chip(qtr("Symmetry"), m_board.symmetry);
    chip(qtr("Approach"), m_board.approach);
    if (!empty) {
        const bool user = m_board.source == "user";
        auto* src = new Chip(QString(), user ? qtr("From you") : qtr("Drafted by the AI"), this);
        src->hasIcon = true;
        src->icon = user ? Icon::Person : Icon::Spark;
        src->tint = user ? l.soft : l.accent;
        head->addWidget(src);
    }
    if (empty) {  // a restart without saving the model: carry on where it was
        const QString last = lastInfo ? lastInfo() : QString();
        if (!last.isEmpty()) {
            auto* cont = new Button(qtr("Continue the last storyboard · %1", last), Button::Secondary, this);
            cont->setObjectName(QStringLiteral("continueLast"));
            connect(cont, &QAbstractButton::clicked, this, [this] {
                if (openLast) openLast();
            });
            head->addWidget(cont);
        }
    }
    head->addStretch(1);
    m_status = label(stateWords(m_board, aiListening && aiListening(), m_copied, aiConnection ? aiConnection() : 2), this, 12, QFont::Normal, true);
    // On the line under the header (the user, 2026-11-25: squeezed into the header it wrapped a word a line and made the
    // header tall): the header keeps one row, the status gets the width it needs beside the hint.
    m_status->setWordWrap(true);
    m_status->setMaximumWidth(560);
    m_status->setAlignment(Qt::AlignRight | Qt::AlignTop);
    m_status->setObjectName(QStringLiteral("status"));
    m_copyAsk = new Button(qtr("Copy the request for the AI"), Button::Secondary, this);
    m_copyAsk->setObjectName(QStringLiteral("copyAsk"));
    m_copyAsk->setToolTip(qtr("No AI client is waiting on this board: copy a request and paste it into your AI client (Claude)"));
    connect(m_copyAsk, &QAbstractButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(aiRequest());
        m_copied = true;
        updateStatus();
    });
    m_copyAsk->setVisible(waitsForAi(m_board) && !(aiListening && aiListening()));
    head->addWidget(m_copyAsk);
    if (!empty && anyUser && !waitsForAi(m_board) && m_board.state != "building" && m_board.state != "review") {  // only while it is still a draft
        auto* hand = new Button(qtr("Hand over to the AI"), Button::Secondary, this);
        hand->setObjectName(QStringLiteral("handOver"));
        connect(hand, &QAbstractButton::clicked, this, [this] { userAsk("hand_over"); });
        head->addWidget(hand);
    }
    auto* confirm = new Button(qtr("Confirm and build"), Button::Primary, this);
    confirm->setObjectName(QStringLiteral("confirm"));
    confirm->hasIcon = true;
    confirm->icon = Icon::Check;
    confirm->setEnabled(!m_board.frames.empty() && m_board.state != "confirmed" && m_board.state != "building");
    connect(confirm, &QAbstractButton::clicked, this, [this] { userAsk("confirm"); });
    head->addWidget(confirm);
    v->addLayout(head);

    v->addSpacing(10);
    auto* whyRow = new QHBoxLayout;
    whyRow->setContentsMargins(42, 0, 0, 0);
    auto* why = label(m_board.why.empty() ? qtr("Draw on the photo, or let the AI read it first. Hidden parts (the far legs, the back) are filled in by symmetry: no need to draw them.")
                                          : qtr("Why: %1", qs(m_board.why)),
                      this, 12.5, QFont::Normal, true);
    why->setWordWrap(true);
    whyRow->addWidget(why, 1);
    whyRow->addSpacing(16);
    whyRow->addWidget(m_status, 0, Qt::AlignTop);
    v->addLayout(whyRow);
    v->addSpacing(16);

    // the board
    auto* card = new BoardCard(this);
    auto* ch = new QHBoxLayout(card);
    ch->setContentsMargins(8, 8, 8, 8);
    ch->setSpacing(8);
    auto* rail = new QVBoxLayout;
    rail->setSpacing(2);
    rail->setContentsMargins(0, 6, 0, 6);
    auto tool = [&](Icon i, const QString& tip, Tool t) {
        auto* b = new ToolButton(i, tip, card);
        b->setChecked(m_tool == t);
        connect(b, &QAbstractButton::clicked, this, [this, t] { setTool(t); });
        rail->addWidget(b);
    };
    tool(Icon::Select, qtr("Select and drag points; double-click a line to add a point (V)"), Tool::Select);
    rail->addSpacing(6);
    tool(Icon::Polyline, qtr("Polyline: a few clicks; back on the first point makes a face (P)"), Tool::Polyline);
    tool(Icon::Curve, qtr("Curve: a few clicks, a smooth curve (C)"), Tool::Curve);
    rail->addStretch(1);
    auto* fit = new ToolButton(Icon::Fit, qtr("Fit the image"), card);
    fit->setCheckable(false);
    connect(fit, &QAbstractButton::clicked, this, [this] {
        if (m_canvas) m_canvas->zoom = 1, m_canvas->pan = {}, m_canvas->update();
    });
    rail->addWidget(fit);
    ch->addLayout(rail);

    m_canvas = new StrategyBoardCanvas(this);
    m_canvas->setParent(card);
    m_canvas->zoom = zoom, m_canvas->pan = pan, m_canvas->drawing = drawing, m_canvas->selLine = selLine, m_canvas->selPoint = selPoint;
    {
        auto* ob = new OpacityBar(m_canvas);
        ob->imageName = m_board.images.empty() ? qtr("No image") : QFileInfo(qs(m_board.images[m_imageIndex])).fileName();
        ob->image = m_imageIndex;
        ob->images = std::max<int>(1, int(m_board.images.size()));
        ob->value = m_opacity;
        ob->inverted = m_invert;
        ob->sliderShown = m_mode == Mode::Overlay;
        ob->changed = [this](double t) { setImageOpacity(t); };
        ob->invertToggled = [this](bool on) { setInvertPhoto(on); };
        ob->imageClicked = [this](const QPoint& at) { imageMenu(at); };
        m_canvas->opacityBar = ob;
        if (m_board.images.empty()) ob->hide();  // nothing to fade yet: the drop target in the middle adds the image
        auto* ms = new ModeSwitch(m_canvas);
        ms->current = m_mode == Mode::Overlay ? 0 : 1;
        ms->picked = [this](int i) { setMode(i == 0 ? Mode::Overlay : Mode::SideBySide); };
        m_canvas->modeSwitch = ms;
        if (m_board.images.empty())
            m_canvas->emptyHint = new ImageDrop(m_canvas, [this] { addImageFromDialog(); });
        else if (empty)
            m_canvas->emptyHint = new EmptyHint(
                m_canvas, [this] { userAsk("ask_draft"); },
                [this] {
                    userAddFrame(0);
                    setTool(Tool::Curve);
                });
    }
    ch->addWidget(m_canvas, 1);
    v->addWidget(card, 1);

    // the storyboard
    v->addSpacing(18);
    auto* sh = new QHBoxLayout;
    sh->setSpacing(10);
    sh->addWidget(label(qtr("Storyboard"), this, 14, QFont::DemiBold, false));
    sh->addWidget(label(m_board.frames.empty() ? qtr("empty") : qtr("%1 frames", QString::number(m_board.frames.size())), this, 12.5, QFont::Normal, true));
    sh->addStretch(1);
    sh->addWidget(label(qtr("Click a frame to show its lines · click its text to type · drag it to move it · right-click for more"), this, 11.5, QFont::Normal, true));
    v->addLayout(sh);
    v->addSpacing(8);

    auto* scroll = new QScrollArea(this);
    m_scroll = scroll;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->setFixedHeight(262 + std::max(16, scroll->style()->pixelMetric(QStyle::PM_ScrollBarExtent)));  // room for a scroll bar under the frames
    scroll->viewport()->setAutoFillBackground(false);
    auto* strip = new QWidget;
    strip->setAutoFillBackground(false);
    auto* row = new QHBoxLayout(strip);
    row->setContentsMargins(0, 2, 0, 2);
    row->setSpacing(14);
    for (int i = 0; i < int(m_board.frames.size()); ++i) {
        auto* fc = new FrameCard(&m_board, i, i == m_editFrame, strip);
        fc->setObjectName(QStringLiteral("frame%1").arg(i));
        fc->selected = i == m_frame;
        fc->clicked = [this](int k) { selectFrame(k == m_frame ? -1 : k); };
        fc->textClicked = [this](int k) { editFrame(k); };
        fc->textCommitted = [this](int k, const QString& t, bool keep) {
            if (m_editFrame == k) m_editFrame = -1;
            if (k >= 0 && k < int(m_board.frames.size()) && keep && t != qs(m_board.frames[k].does)) {
                const Frame& f = m_board.frames[k];
                userSetFrame(k, qs(f.title), t, qs(f.method), qs(f.targets));  // rebuilds after this event
            } else if (!m_rebuildQueued) {
                m_rebuildQueued = true;
                QTimer::singleShot(0, this, [this] {
                    m_rebuildQueued = false;
                    rebuild();
                });
            }
        };
        fc->noteClicked = [this](int k) { openNote(k); };
        fc->runClicked = [this](int k) { userAsk("run_to", k); };
        fc->menuAsked = [this](int k, const QPoint& at) { frameMenu(k, at); };
        fc->dragMoved = [this](int k, const QPoint& at) { frameDragMoved(k, at); };
        fc->dragDropped = [this](int k, const QPoint& at) { frameDragDropped(k, at); };
        row->addWidget(fc);
    }
    QWidget* editCard = m_editFrame >= 0 ? strip->findChild<QWidget*>(QStringLiteral("frame%1").arg(m_editFrame)) : nullptr;
    QTimer::singleShot(0, scroll, [scroll, scrollX, editCard] {
        scroll->horizontalScrollBar()->setValue(scrollX);
        if (editCard) scroll->ensureWidgetVisible(editCard, 24, 0);  // a frame being typed in is in view
    });
    auto* add = new AddFrameCard(m_board.frames.empty(), m_board.images.empty(), strip);
    add->clicked = [this] {
        if (m_board.images.empty()) addImageFromDialog();
        else userAddFrame(int(m_board.frames.size()));
    };
    row->addWidget(add);
    row->addStretch(1);
    scroll->setWidget(strip);
    v->addWidget(scroll);

    v->addSpacing(6);
    auto* foot = new QHBoxLayout;
    int open = 0, closed = 0;
    for (const Line& g : m_board.lines) (g.closed ? closed : open)++;
    const QSizeF is = m_canvas->imageSize();
    foot->addWidget(label(qtr("%1 lines · %2 closed (faces) · %3 joins · kept in the photo's pixels (%4 × %5) with the model, not as objects",
                              QString::number(open + closed), QString::number(closed), QString::number(m_board.joins.size()),
                              QString::number(int(is.width())), QString::number(int(is.height()))),
                          this, 11.5, QFont::Normal, true));
    foot->addStretch(1);
    auto* direct = new Toggle(qtr("Build without asking me"), this);
    direct->setChecked(m_board.buildWithoutConfirm);
    connect(direct, &QAbstractButton::toggled, this, [this](bool on) { userSetBuildWithoutConfirm(on); });
    foot->addWidget(direct);
    v->addLayout(foot);
    m_canvas->place();
    m_canvas->setFocus();
}

// Tests: a real left click on the board at a point of the reference image (its pixels), as the mouse gives it.
void StrategyBoard::userClickBoard(const QPointF& imagePx)
{
    if (!m_canvas) return;
    const QPointF at = m_canvas->editView().map(imagePx);
    QMouseEvent press(QEvent::MouseButtonPress, at, m_canvas->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(m_canvas, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, m_canvas->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(m_canvas, &release);
}

void StrategyBoard::updateStatus()
{
    const bool listening = aiListening && aiListening();
    if (listening) m_copied = false;
    if (m_status) m_status->setText(stateWords(m_board, listening, m_copied, aiConnection ? aiConnection() : 2));
    if (m_copyAsk) m_copyAsk->setVisible(waitsForAi(m_board) && !listening);
}

void StrategyBoard::setMode(Mode m)
{
    m_mode = m;
    rebuild();
}

void StrategyBoard::setTool(Tool t)
{
    if (m_canvas && !m_canvas->drawing.isEmpty()) m_canvas->drawing.clear();
    m_tool = t;
    rebuild();
}

void StrategyBoard::setImageOpacity(double t)
{
    m_opacity = t;
    if (m_canvas) m_canvas->update();
}

void StrategyBoard::setInvertPhoto(bool on)
{
    m_invert = on;
    m_imagePaths.clear();  // loaded again, inverted or not
    if (m_canvas) m_canvas->update();
}

void StrategyBoard::selectFrame(int i)
{
    m_frame = i >= 0 && i < int(m_board.frames.size()) ? i : -1;
    rebuild();
}

void StrategyBoard::showPointState(int line, int point, bool dragging)
{
    if (!m_canvas) return;
    if (dragging) m_canvas->selLine = line, m_canvas->selPoint = point, m_canvas->dragging = true;
    else m_canvas->hoverLine = line, m_canvas->hoverPoint = point;
    m_canvas->update();
}

// ---- card 39X3: a frame card dragged left or right in the strip to a new place
int StrategyBoard::dropSlot(const QPoint& global) const
{
    QWidget* strip = m_scroll ? m_scroll->widget() : nullptr;
    if (!strip) return -1;
    const int x = strip->mapFromGlobal(global).x();
    int slot = 0;
    for (int i = 0; i < int(m_board.frames.size()); ++i)
        if (QWidget* c = strip->findChild<QWidget*>(QStringLiteral("frame%1").arg(i)); c && x > c->geometry().center().x()) slot = i + 1;
    return slot;
}

void StrategyBoard::frameDragMoved(int from, const QPoint& global)
{
    QWidget* strip = m_scroll ? m_scroll->widget() : nullptr;
    const int n = int(m_board.frames.size());
    const int slot = dropSlot(global);
    if (!strip || slot < 0 || n == 0) return;
    auto* marker = strip->findChild<QWidget*>(QStringLiteral("dropMarker"));
    if (!marker) {
        marker = new DropMarker(strip);
        marker->setObjectName(QStringLiteral("dropMarker"));
        marker->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }
    // between the cards (the gap is 14 px), or after the last one
    QWidget* c = strip->findChild<QWidget*>(QStringLiteral("frame%1").arg(std::min(slot, n - 1)));
    if (!c) return;
    const QRect g = c->geometry();
    const int x = std::max(6, slot < n ? g.left() - 7 : g.right() + 8);  // before the first card: at the strip's edge
    const bool same = slot == from || slot == from + 1;  // dropped there it stays where it is
    marker->setGeometry(x - 6, g.top(), 12, g.height());
    marker->setVisible(!same);
    marker->raise();
    // near the strip's edges it scrolls
    const QPoint inView = m_scroll->viewport()->mapFromGlobal(global);
    if (inView.x() < 40) m_scroll->horizontalScrollBar()->setValue(m_scroll->horizontalScrollBar()->value() - 24);
    else if (inView.x() > m_scroll->viewport()->width() - 40) m_scroll->horizontalScrollBar()->setValue(m_scroll->horizontalScrollBar()->value() + 24);
}

void StrategyBoard::frameDragDropped(int from, const QPoint& global)
{
    QWidget* strip = m_scroll ? m_scroll->widget() : nullptr;
    if (strip)
        if (auto* marker = strip->findChild<QWidget*>(QStringLiteral("dropMarker"))) marker->hide();
    const int slot = dropSlot(global);
    if (slot < 0) return;
    const int to = slot > from ? slot - 1 : slot;
    if (to != from) userMoveFrame(from, to);  // its lines go with it, the frames from there on are to be built again
}

int StrategyBoard::userDragFrame(int from, int slot)
{
    QWidget* strip = m_scroll ? m_scroll->widget() : nullptr;
    const int n = int(m_board.frames.size());
    if (!strip || from < 0 || from >= n || slot < 0 || slot > n) return -1;
    QWidget* card = strip->findChild<QWidget*>(QStringLiteral("frame%1").arg(from));
    QWidget* target = strip->findChild<QWidget*>(QStringLiteral("frame%1").arg(std::min(slot, n - 1)));
    if (!card || !target) return -1;
    // the strip laid out in full width so every card has its place (the window may be narrower than the strip)
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    const QPoint press(60, 70);  // on the plan, away from the text, the note and the run button
    const QRect tg = target->geometry();
    const QPoint dropInStrip = slot < n ? QPoint(tg.left() + tg.width() / 4, tg.center().y()) : QPoint(tg.right() - tg.width() / 4, tg.center().y());
    const QPoint dropLocal = card->mapFrom(strip, dropInStrip);
    auto send = [&](QEvent::Type t, const QPoint& local, Qt::MouseButton b, Qt::MouseButtons held) {
        QMouseEvent e(t, QPointF(local), QPointF(card->mapToGlobal(local)), b, held, Qt::NoModifier);
        QApplication::sendEvent(card, &e);
    };
    send(QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::LeftButton);
    int markerX = -1;
    const int steps = 8;
    for (int i = 1; i <= steps; ++i) {
        const QPoint at = press + (dropLocal - press) * i / steps;
        send(QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton);
        QApplication::processEvents();
    }
    if (auto* marker = strip->findChild<QWidget*>(QStringLiteral("dropMarker")); marker && marker->isVisible()) markerX = marker->geometry().center().x();
    send(QEvent::MouseButtonRelease, dropLocal, Qt::LeftButton, Qt::NoButton);
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    return markerX;
}

void StrategyBoard::userChanged(int frame, const std::string& what)
{
    dn::board::markChanged(m_board, frame, what);
    // a frame the user changed: the AI's reading of it is out of date and is written again before building
    if (frame >= 0 && frame < int(m_board.frames.size()) && what.find("method (") == std::string::npos)
        m_board.frames[frame].method.clear(), m_board.frames[frame].targets.clear();
    if (m_board.state == "confirmed" || m_board.state == "done" || m_board.state == "draft" || m_board.state == "review")
        m_board.state = m_board.frames.empty() ? "empty" : "draft";
    if (changed) changed(what);
    if (!m_rebuildQueued) {  // after the event that changed it (a click on a child about to be rebuilt)
        m_rebuildQueued = true;
        QTimer::singleShot(0, this, [this] {
            m_rebuildQueued = false;
            rebuild();
        });
    }
}

// 12 screen pixels in the image's pixels, kept between 6 and 30 (a window not laid out yet has no sensible scale).
double StrategyBoard::snapTolerance() const
{
    if (!m_canvas || m_canvas->width() < 200) return 12.0;
    return std::clamp(12.0 / std::max(1e-6, m_canvas->editView().s), 6.0, 30.0);
}

void StrategyBoard::userMovePoint(int line, int point, const QPointF& to)
{
    if (line < 0 || line >= int(m_board.lines.size())) return;
    Line& g = m_board.lines[line];
    if (point < 0 || point >= int(g.points.size())) return;
    g.points[point] = pt(to);
    g.source = "user";
    const double tol = snapTolerance();
    if (!g.closed && (point == 0 || point == int(g.points.size()) - 1))
        dn::board::snapEnd(m_board, g.id, point == 0 ? 0 : 1, tol);
    dn::board::dropBrokenJoins(m_board, 0.5);
    const Line& moved = m_board.lines[line];
    userChanged(moved.frame, "moved a point of " + moved.id + " in frame " + std::to_string(moved.frame + 1));
}

void StrategyBoard::userAddLine(int frame, const QVector<QPointF>& points, bool curve, bool closed)
{
    if (points.size() < 2) return;
    while (frame >= int(m_board.frames.size())) userAddFrame(int(m_board.frames.size()));
    Line g;
    g.id = dn::board::newLineId(m_board);
    g.frame = frame;
    g.image = m_imageIndex;
    g.curve = curve;
    g.closed = closed;
    g.source = "user";
    for (const QPointF& q : points) g.points.push_back(pt(q));
    const double tol = snapTolerance();
    if (!g.closed) dn::board::closeIfBack(g, tol);
    m_board.lines.push_back(g);
    if (!g.closed) {
        dn::board::snapEnd(m_board, g.id, 0, tol);
        dn::board::snapEnd(m_board, g.id, 1, tol);
    }
    userChanged(frame, std::string("drew ") + (g.closed ? "a closed line (a face) " : "a line ") + g.id + " in frame " + std::to_string(frame + 1));
}

void StrategyBoard::userSetFrame(int frame, const QString& title, const QString& does, const QString& method, const QString& targets)
{
    if (frame < 0 || frame >= int(m_board.frames.size())) return;
    Frame& f = m_board.frames[frame];
    std::vector<std::string> what;
    if (ss(title) != f.title) what.push_back("title");
    if (ss(does) != f.does) what.push_back("sentence");
    if (ss(method) != f.method) what.push_back("method (" + ss(method) + ")");
    if (ss(targets) != f.targets) what.push_back("targets");
    if (what.empty()) return;
    f.title = ss(title), f.does = ss(does), f.method = ss(method), f.targets = ss(targets);
    f.source = "user";
    std::string w = "changed frame " + std::to_string(frame + 1) + "'s ";
    for (size_t i = 0; i < what.size(); ++i) w += (i ? ", " : "") + what[i];
    userChanged(frame, w);
}

void StrategyBoard::userAddFrame(int at)
{
    at = std::clamp(at, 0, int(m_board.frames.size()));
    Frame f;
    f.source = "user";
    m_board.frames.insert(m_board.frames.begin() + at, f);
    for (Line& g : m_board.lines)
        if (g.frame >= at) ++g.frame;
    m_frame = at;
    m_editFrame = at;  // type its sentence right away
    userChanged(at, "added frame " + std::to_string(at + 1));
}

void StrategyBoard::userDeleteFrame(int frame)
{
    if (frame < 0 || frame >= int(m_board.frames.size())) return;
    m_board.frames.erase(m_board.frames.begin() + frame);
    std::vector<Line> keep;
    for (Line g : m_board.lines) {
        if (g.frame == frame) continue;
        if (g.frame > frame) --g.frame;
        keep.push_back(g);
    }
    m_board.lines = keep;
    dn::board::dropBrokenJoins(m_board, 0.5);
    m_frame = -1;
    userChanged(frame, "deleted frame " + std::to_string(frame + 1));
}

void StrategyBoard::userMoveFrame(int from, int to)
{
    const int n = int(m_board.frames.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    Frame f = m_board.frames[from];
    m_board.frames.erase(m_board.frames.begin() + from);
    m_board.frames.insert(m_board.frames.begin() + to, f);
    for (Line& g : m_board.lines) {
        if (g.frame == from) g.frame = to;
        else if (from < to && g.frame > from && g.frame <= to) --g.frame;
        else if (from > to && g.frame >= to && g.frame < from) ++g.frame;
    }
    m_frame = to;
    userChanged(std::min(from, to), "moved frame " + std::to_string(from + 1) + " to " + std::to_string(to + 1));
}

QString StrategyBoard::aiRequest() const { return askText(m_board); }

void StrategyBoard::userAsk(const std::string& action, int frame)
{
    if (action == "confirm") m_board.state = "confirmed";
    else if (action == "hand_over" || action == "ask_draft") m_board.state = "handed_over";
    else if (action == "run_to") m_board.state = "run_to", m_board.runTo = frame;
    else return;
    ++m_board.revision;
    if (asked) asked(action, frame);
    if (!m_rebuildQueued) {
        m_rebuildQueued = true;
        QTimer::singleShot(0, this, [this] {
            m_rebuildQueued = false;
            rebuild();
        });
    }
}

void StrategyBoard::userSetBuildWithoutConfirm(bool on)
{
    if (m_board.buildWithoutConfirm == on) return;
    m_board.buildWithoutConfirm = on;
    ++m_board.revision;
    if (changed) changed(on ? "build without asking: on" : "build without asking: off");
}

void StrategyBoard::editFrame(int i)
{
    if (i < 0 || i >= int(m_board.frames.size())) return;
    m_frame = i;
    m_editFrame = i;  // the card shows its sentence as a text field (no dialog)
    rebuild();
}

void StrategyBoard::frameMenu(int i, const QPoint& global)
{
    QMenu m(this);
    m.addAction(qtr("Edit the Sentence"), this, [this, i] { editFrame(i); });
    m.addSeparator();
    m.addAction(qtr("Insert a Frame Before"), this, [this, i] { userAddFrame(i); });
    m.addAction(qtr("Insert a Frame After"), this, [this, i] { userAddFrame(i + 1); });
    QAction* left = m.addAction(qtr("Move Left"), this, [this, i] { userMoveFrame(i, i - 1); });
    left->setEnabled(i > 0);
    QAction* right = m.addAction(qtr("Move Right"), this, [this, i] { userMoveFrame(i, i + 1); });
    right->setEnabled(i + 1 < int(m_board.frames.size()));
    m.addSeparator();
    m.addAction(qtr("Build Up to Here"), this, [this, i] { userAsk("run_to", i); });
    m.addSeparator();
    m.addAction(qtr("Delete Frame"), this, [this, i] { userDeleteFrame(i); });
    m.exec(global);
}

void StrategyBoard::methodMenu(int i, const QPoint& global)
{
    QMenu m(this);
    for (const QString& c : dn::board::methodChoices()) {
        QAction* a = m.addAction(c, this, [this, i, c] {
            const Frame& f = m_board.frames[i];
            userSetFrame(i, qs(f.title), qs(f.does), c, qs(f.targets));
        });
        a->setCheckable(true);
        a->setChecked(qs(m_board.frames[i].method) == c);
    }
    m.exec(global);
}

void StrategyBoard::imageMenu(const QPoint& global)
{
    QMenu m(this);
    for (int i = 0; i < int(m_board.images.size()); ++i) {
        QAction* a = m.addAction(QFileInfo(qs(m_board.images[i])).fileName(), this, [this, i] {
            m_imageIndex = i;
            rebuild();
        });
        a->setCheckable(true);
        a->setChecked(i == m_imageIndex);
    }
    if (!m_board.images.empty()) m.addSeparator();
    m.addAction(qtr("Add Image…"), this, [this] { addImageFromDialog(); });
    m.exec(global);
}

void StrategyBoard::addImageFromDialog()
{
    const QString path = QFileDialog::getOpenFileName(this, qtr("Reference Image"), QString(), qtr("Images (*.png *.jpg *.jpeg *.webp *.bmp *.tif *.tiff)"));
    if (!path.isEmpty()) addImagePath(path);
}

void StrategyBoard::addImagePath(QString path)
{
    if (imageAdded) path = imageAdded(path);
    m_board.images.push_back(ss(path));
    m_imageIndex = int(m_board.images.size()) - 1;
    ++m_board.revision;
    if (changed) changed("added the image " + ss(QFileInfo(path).fileName()));
    rebuild();
}

static QString droppedImage(const QMimeData* md)
{
    if (!md || !md->hasUrls()) return {};
    static const QStringList kinds{"png", "jpg", "jpeg", "webp", "bmp", "tif", "tiff"};
    for (const QUrl& u : md->urls())
        if (u.isLocalFile() && kinds.contains(QFileInfo(u.toLocalFile()).suffix().toLower())) return u.toLocalFile();
    return {};
}

void StrategyBoard::dragEnterEvent(QDragEnterEvent* e)
{
    if (droppedImage(e->mimeData()).isEmpty()) return;
    e->acceptProposedAction();
    if (auto* d = dynamic_cast<ImageDrop*>(m_canvas ? m_canvas->emptyHint : nullptr)) d->dragging = true, d->update();
}

void StrategyBoard::dragLeaveEvent(QDragLeaveEvent*)
{
    if (auto* d = dynamic_cast<ImageDrop*>(m_canvas ? m_canvas->emptyHint : nullptr)) d->dragging = false, d->update();
}

void StrategyBoard::dropEvent(QDropEvent* e)
{
    const QString path = droppedImage(e->mimeData());
    if (path.isEmpty()) return;
    e->acceptProposedAction();
    addImagePath(path);
}

void StrategyBoard::openNote(int frame)
{
    if (frame < 0 || frame >= int(m_board.frames.size()) || m_board.frames[frame].note.empty()) return;
    auto* d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(qtr("The AI's note on frame %1", QString::number(frame + 1)));
    auto* v = new QVBoxLayout(d);
    v->setContentsMargins(22, 20, 22, 16);
    auto* t = new QLabel(qs(m_board.frames[frame].note), d);
    t->setWordWrap(true);
    t->setTextInteractionFlags(Qt::TextSelectableByMouse);
    t->setMinimumWidth(360);
    v->addWidget(t);
    auto* hint = new QLabel(qtr("The AI does not change your frame: edit it yourself if you agree."), d);
    hint->setWordWrap(true);
    QPalette pal = hint->palette();
    pal.setColor(QPalette::WindowText, lookOf(this).soft);
    hint->setPalette(pal);
    v->addWidget(hint);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close, d);
    connect(bb, &QDialogButtonBox::rejected, d, &QDialog::close);
    v->addWidget(bb);
    d->show();
}

void StrategyBoard::keyPressEvent(QKeyEvent* e)
{
    // Card 39X3: the window's Ctrl+Z / Shift+Ctrl+Z (a text field being typed in keeps its own): the model's undo, whose
    // steps hold the board's changes too.
    if (undoAsked && (e->matches(QKeySequence::Undo) || e->matches(QKeySequence::Redo))) {
        if (m_canvas && !m_canvas->drawing.isEmpty()) {  // a line being drawn: its last point first
            m_canvas->drawing.pop_back();
            m_canvas->update();
            return;
        }
        undoAsked(e->matches(QKeySequence::Redo));
        return;
    }
    const bool plain = !(e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier));
    if (plain && e->key() == Qt::Key_S) return setMode(m_mode == Mode::Overlay ? Mode::SideBySide : Mode::Overlay);
    if (plain && e->key() == Qt::Key_V) return setTool(Tool::Select);
    if (plain && e->key() == Qt::Key_P) return setTool(Tool::Polyline);
    if (plain && e->key() == Qt::Key_C) return setTool(Tool::Curve);
    if (m_canvas && !m_canvas->drawing.isEmpty()) {
        if (e->key() == Qt::Key_Escape) {
            m_canvas->drawing.clear();
            m_canvas->update();
            return;
        }
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
            QVector<QPointF> pts = m_canvas->drawing;
            m_canvas->drawing.clear();
            int frame = m_frame >= 0 ? m_frame : std::max(0, int(m_board.frames.size()) - 1);
            userAddLine(frame, pts, m_tool == Tool::Curve, false);
            return;
        }
    }
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && m_canvas && m_canvas->selLine >= 0) {
        const int li = m_canvas->selLine;
        Line& g = m_board.lines[li];
        const int frame = g.frame;
        const size_t need = g.closed ? 3 : 2;
        std::string what;
        if (g.points.size() > need) {
            g.points.erase(g.points.begin() + m_canvas->selPoint);
            what = "deleted a point of " + g.id;
        } else {
            what = "deleted the line " + g.id;
            m_board.lines.erase(m_board.lines.begin() + li);
        }
        dn::board::dropBrokenJoins(m_board, 0.5);
        m_canvas->selLine = m_canvas->selPoint = -1;
        userChanged(frame, what + " in frame " + std::to_string(frame + 1));
        return;
    }
    QWidget::keyPressEvent(e);
}

// ---- the chair from batch 39's photo, in its 1200 × 1200 pixels (the design screenshots, the tests)
Board StrategyBoard::chairExample(const QString& imagePath)
{
    Board b;
    b.kind = "扶手椅（一体铸造）";
    b.symmetry = "x = 0";
    b.approach = "SubD 箱体建模";
    b.why = "腿、座面、扶手连成一体，过渡柔和、没有接缝：从一块座面挤出腿和扶手，比拼零件更顺。远侧的腿和扶手按对称补齐。";
    b.images = {ss(imagePath)};
    b.state = "draft";
    auto frame = [&](const char* title, const char* does, const QString& method, const char* targets) {
        Frame f;
        f.title = title, f.does = does, f.method = ss(method), f.targets = targets;
        b.frames.push_back(f);
    };
    frame("座面", "一块 4×4 的 SubD 面片做座面，前低后高，按座高 450 放平。", qtr("SubD plane"), "座面片");
    frame("四条腿", "从座面四个角上的面往下挤出，沿引导线向外撇。", qtr("Extrude SubD faces"), "角面 ×4");
    frame("两只扶手", "从座面两侧的面往上挤出，向后上方扫，在背后合成一体。", qtr("Extrude and merge"), "侧面 ×2");
    auto line = [&](const char* id, int f, bool closed, bool curve, std::vector<Pt> pts) {
        Line g;
        g.id = id, g.frame = f, g.closed = closed, g.curve = curve, g.points = std::move(pts);
        b.lines.push_back(g);
    };
    line("seat", 0, true, false, {{352, 600}, {792, 604}, {930, 528}, {528, 522}});
    line("leg_fl", 1, false, true, {{352, 606}, {268, 790}, {214, 930}, {168, 1036}});
    line("leg_fr", 1, false, true, {{792, 610}, {848, 770}, {902, 930}, {940, 1098}});
    line("leg_br", 1, false, true, {{928, 536}, {972, 700}, {1012, 860}, {1050, 1012}});
    line("leg_bl", 1, false, true, {{536, 552}, {510, 720}, {490, 870}, {478, 1008}});
    line("arm_l", 2, false, true, {{360, 588}, {318, 470}, {372, 330}, {560, 232}, {800, 190}, {968, 214}});
    line("arm_r", 2, false, true, {{640, 506}, {676, 430}, {760, 352}, {872, 290}, {968, 214}});
    b.joins.push_back({"arm_l", "arm_r", 1, 1});
    return b;
}

QStringList dn::board::methodChoices()
{
    return {qtr("SubD plane"), qtr("Extrude SubD faces"), qtr("Extrude and merge"), qtr("Bridge"), qtr("Mirror"),
            qtr("Pipe along a line"), qtr("Revolve a profile"), qtr("Extrude a profile"), qtr("Boolean cut")};
}

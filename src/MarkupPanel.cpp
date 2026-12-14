// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MarkupPanel.h"

#include <cmath>

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QFontMetricsF>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include "Language.h"

namespace {

const QColor kColors[] = {QColor(0xE0, 0x35, 0x2B), QColor(0x2B, 0x6B, 0xE0), QColor(0xF0, 0xB4, 0x00)};

QToolButton* barButton(const QString& text, QWidget* parent, bool checkable = false)
{
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setCheckable(checkable);
    b->setAutoRaise(false);
    b->setMinimumHeight(26);
    return b;
}

QFont markFont()
{
    QFont f;
    f.setPixelSize(16);
    f.setBold(true);
    return f;
}

}  // namespace

MarkupPanel::MarkupPanel(const QImage& picture, QWidget* parent) : QWidget(parent), m_picture(picture), m_color(kColors[0])
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(false);
    setCursor(Qt::CrossCursor);
    setFocusPolicy(Qt::StrongFocus);

    const QString barStyle = QStringLiteral("background: rgba(250,250,250,235); border: 1px solid #b8bcc4; border-radius: 6px;");
    m_top = new QWidget(this);
    m_top->setStyleSheet(QStringLiteral("QWidget#bar {") + barStyle + "}");
    m_top->setObjectName(QStringLiteral("bar"));
    m_top->setCursor(Qt::ArrowCursor);
    auto* h = new QHBoxLayout(m_top);
    h->setContentsMargins(8, 4, 8, 4);
    h->setSpacing(4);
    auto* title = new QLabel(qtr("Mark up issues"), m_top);
    title->setStyleSheet(QStringLiteral("font-weight: bold; border: none; background: transparent;"));
    h->addWidget(title);
    h->addSpacing(8);
    const std::pair<Tool, QString> tools[] = {{Tool::Pen, qtr("Pen")},     {Tool::Ellipse, qtr("Circle")},
                                              {Tool::Rect, qtr("Box")},    {Tool::Arrow, qtr("Arrow")},
                                              {Tool::Text, qtr("Text")}};
    for (const auto& [tool, label] : tools) {
        QToolButton* b = barButton(label, m_top, true);
        b->setChecked(tool == m_tool);
        connect(b, &QToolButton::clicked, this, [this, t = tool] { setTool(t); });
        m_toolButtons.push_back(b);
        h->addWidget(b);
    }
    h->addSpacing(8);
    for (const QColor& c : kColors) {
        QToolButton* b = barButton(QString(), m_top, true);
        b->setFixedSize(24, 24);
        b->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: 2px solid white; border-radius: 12px; }"
                                        "QToolButton:checked { border: 2px solid #222; }")
                             .arg(c.name()));
        b->setChecked(c == m_color);
        connect(b, &QToolButton::clicked, this, [this, c, b] {
            m_color = c;
            for (QToolButton* o : m_colorButtons) o->setChecked(o == b);
        });
        m_colorButtons.push_back(b);
        h->addWidget(b);
    }
    h->addSpacing(8);
    QToolButton* undo = barButton(qtr("Undo a mark"), m_top);
    connect(undo, &QToolButton::clicked, this, &MarkupPanel::undoMark);
    h->addWidget(undo);
    QToolButton* clear = barButton(qtr("Clear"), m_top);
    connect(clear, &QToolButton::clicked, this, &MarkupPanel::clearMarks);
    h->addWidget(clear);
    h->addSpacing(12);
    QToolButton* save = barButton(qtr("Save"), m_top);
    save->setStyleSheet(QStringLiteral("QToolButton { font-weight: bold; }"));
    connect(save, &QToolButton::clicked, this, &MarkupPanel::saveRequested);
    h->addWidget(save);
    QToolButton* cancel = barButton(qtr("Cancel"), m_top);
    connect(cancel, &QToolButton::clicked, this, &MarkupPanel::cancelRequested);
    h->addWidget(cancel);

    m_bottom = new QWidget(this);
    m_bottom->setObjectName(QStringLiteral("bar"));
    m_bottom->setStyleSheet(QStringLiteral("QWidget#bar {") + barStyle + "}");
    m_bottom->setCursor(Qt::ArrowCursor);
    auto* b = new QHBoxLayout(m_bottom);
    b->setContentsMargins(8, 4, 8, 4);
    m_note = new QLineEdit(m_bottom);
    m_note->setPlaceholderText(qtr("Describe the issue; Return saves, Esc gives up"));
    m_note->setMinimumWidth(420);
    connect(m_note, &QLineEdit::returnPressed, this, &MarkupPanel::saveRequested);
    b->addWidget(m_note);
    placeBars();
}

bool MarkupPanel::escape()
{
    if (!m_textEdit) return false;
    delete m_textEdit;
    setFocus();
    return true;
}

QString MarkupPanel::note() const { return m_note->text().trimmed(); }

void MarkupPanel::setNote(const QString& text) { m_note->setText(text); }

void MarkupPanel::setTool(Tool t)
{
    finishText();
    m_tool = t;
    for (int i = 0; i < m_toolButtons.size(); ++i) m_toolButtons[i]->setChecked(i == int(t));
    setCursor(t == Tool::Text ? Qt::IBeamCursor : Qt::CrossCursor);
}

QVector<QPointF> MarkupPanel::outline(Tool t, const QPointF& a, const QPointF& b)
{
    const QRectF r = QRectF(a, b).normalized();
    QVector<QPointF> pts;
    if (t == Tool::Rect) {
        pts = {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft()};
    } else {
        for (int i = 0; i <= 48; ++i)
            pts.push_back(r.center() + QPointF(0.5 * r.width() * std::cos(i * M_PI / 24), 0.5 * r.height() * std::sin(i * M_PI / 24)));
    }
    return pts;
}

void MarkupPanel::addMark(Mark m)
{
    if (m.tool == Tool::Text && m.textBox.isEmpty() && !m.points.isEmpty()) {
        const QFontMetricsF fm(markFont());
        m.textBox = QRectF(m.points[0] + QPointF(0, -fm.ascent()), QSizeF(fm.horizontalAdvance(m.text), fm.height()));
    }
    if (m.number <= 0) {
        int next = 1;
        for (const Mark& o : m_marks) next = std::max(next, o.number + 1);
        m.number = next;
        // A pen stroke starting or ending on the pen mark just before it goes on with it (a ring drawn in pieces).
        if (m.tool == Tool::Pen && !m_marks.isEmpty() && m_marks.last().tool == Tool::Pen && !m.points.isEmpty()) {
            const int last = m_marks.last().number;
            bool joins = false;
            for (const Mark& o : m_marks)
                if (o.number == last)
                    for (const QPointF& q : o.points)
                        for (const QPointF& e : {m.points.first(), m.points.last()})
                            joins = joins || QLineF(q, e).length() <= 30;
            if (joins) m.number = last;
        }
    }
    m_marks.push_back(m);
    update();
}

void MarkupPanel::undoMark()
{
    if (m_textEdit) {
        delete m_textEdit;
        return;
    }
    if (!m_marks.isEmpty()) m_marks.pop_back();
    update();
}

void MarkupPanel::clearMarks()
{
    delete m_textEdit;
    m_marks.clear();
    update();
}

void MarkupPanel::placeBars()
{
    m_top->adjustSize();
    m_top->move(std::max(8, (width() - m_top->width()) / 2), 8);
    m_bottom->adjustSize();
    m_bottom->move(std::max(8, (width() - m_bottom->width()) / 2), height() - m_bottom->height() - 8);
    m_top->raise();
    m_bottom->raise();
}

void MarkupPanel::resizeEvent(QResizeEvent*) { placeBars(); }

void MarkupPanel::drawMarks(QPainter& p, const QVector<Mark>& marks, const Mark* current)
{
    for (const Mark& m : marks) drawMark(p, m);
    if (current) drawMark(p, *current);
    // Each mark's number, once: by a pen mark's start, at an ellipse's or box's top left, an arrow's tail, before a text.
    QFont f;
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);
    QVector<int> done;
    for (const Mark& m : marks) {
        if (done.contains(m.number) || m.points.isEmpty()) continue;
        done.push_back(m.number);
        QPointF at;
        if (m.tool == Tool::Arrow) {
            at = m.points.first();
        } else if (m.tool == Tool::Text) {
            at = QPointF(m.textBox.left() - 14, m.textBox.center().y());
        } else if (m.tool == Tool::Pen) {  // by where it was started (its outline's corner can sit by another mark)
            at = m.points.first() + QPointF(-12, -12);
        } else {
            QRectF box;
            for (const Mark& o : marks)
                if (o.number == m.number)
                    for (const QPointF& q : o.points) box = box.isNull() ? QRectF(q, QSizeF(0.01, 0.01)) : box.united(QRectF(q, QSizeF(0.01, 0.01)));
            at = box.topLeft() + QPointF(-6, -6);
        }
        const QRectF badge(at - QPointF(10, 10), QSizeF(20, 20));
        p.setPen(QPen(Qt::white, 2));
        p.setBrush(m.color);
        p.drawEllipse(badge);
        p.setPen(Qt::white);
        p.drawText(badge, Qt::AlignCenter, QString::number(m.number));
    }
}

void MarkupPanel::drawMark(QPainter& p, const Mark& m)
{
    p.setRenderHint(QPainter::Antialiasing);
    if (m.tool == Tool::Text) {
        p.setFont(markFont());
        QPainterPath path;
        path.addText(m.points.value(0), markFont(), m.text);
        p.setPen(QPen(QColor(255, 255, 255, 230), 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));  // a halo, readable on any background
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        p.fillPath(path, m.color);
        return;
    }
    QPen pen(m.color, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if ((m.tool == Tool::Ellipse || m.tool == Tool::Rect) && m.points.size() == 2) {  // being dragged
        const QVector<QPointF> o = outline(m.tool, m.points[0], m.points[1]);
        p.drawPolyline(o.constData(), int(o.size()));
        return;
    }
    if (m.points.size() >= 2) p.drawPolyline(m.points.constData(), int(m.points.size()));
    if (m.tool == Tool::Arrow && m.points.size() >= 2) {
        const QPointF tip = m.points.last(), from = m.points.first();
        const double a = std::atan2(tip.y() - from.y(), tip.x() - from.x());
        const double len = 14, spread = 0.45;
        QPolygonF head;
        head << tip << tip - QPointF(len * std::cos(a - spread), len * std::sin(a - spread))
             << tip - QPointF(len * std::cos(a + spread), len * std::sin(a + spread));
        p.setBrush(m.color);
        p.drawPolygon(head);
    }
}

void MarkupPanel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.drawImage(rect(), m_picture);
    // A thin coloured frame: the picture is still, the model is not being worked on.
    p.setPen(QPen(QColor(0xE0, 0x35, 0x2B), 2));
    p.drawRect(rect().adjusted(1, 1, -1, -1));
    drawMarks(p, m_marks, m_drawing ? &m_current : nullptr);
}

QImage MarkupPanel::annotated() const
{
    QImage img = m_picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(m_picture.devicePixelRatio());  // the marks are in logical pixels, as the painter takes them
    QPainter p(&img);
    drawMarks(p, m_marks, nullptr);
    return img;
}

void MarkupPanel::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return;
    if (m_tool == Tool::Text) {
        finishText();
        startText(e->position());
        return;
    }
    finishText();
    m_drawing = true;
    m_current = Mark{m_tool, m_color, {e->position()}, {}};
    if (m_tool != Tool::Pen) m_current.points.push_back(e->position());  // arrows, ellipses, boxes: from here to the cursor
    update();
}

void MarkupPanel::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_drawing) return;
    if (m_current.tool != Tool::Pen) m_current.points.last() = e->position();
    else if ((e->position() - m_current.points.last()).manhattanLength() >= 2) m_current.points.push_back(e->position());
    update();
}

void MarkupPanel::mouseReleaseEvent(QMouseEvent* e)
{
    if (!m_drawing || e->button() != Qt::LeftButton) return;
    m_drawing = false;
    // A click without a drag makes no mark.
    const QPointF a = m_current.points.first(), b = m_current.points.last();
    if (m_current.points.size() >= 2 && (b - a).manhattanLength() + m_current.points.size() > 6) {
        if (m_current.tool == Tool::Ellipse || m_current.tool == Tool::Rect) m_current.points = outline(m_current.tool, a, b);
        addMark(m_current);
    }
    update();
}

void MarkupPanel::startText(const QPointF& at)
{
    m_textAt = at;
    m_textColor = m_color;
    auto* edit = new QLineEdit(this);
    edit->setFont(markFont());
    edit->setStyleSheet(QStringLiteral("QLineEdit { color: %1; background: rgba(255,255,255,220); border: 1px dashed %1; }")
                            .arg(m_color.name()));
    edit->setPlaceholderText(qtr("Text, then Return"));
    edit->setMinimumWidth(160);
    edit->adjustSize();
    edit->move((at - QPointF(2, edit->height() * 0.75)).toPoint());
    edit->show();
    edit->setFocus();
    m_textEdit = edit;
    connect(edit, &QLineEdit::returnPressed, this, &MarkupPanel::finishText);
}

void MarkupPanel::finishText()
{
    if (!m_textEdit) return;
    const QString t = m_textEdit->text().trimmed();
    QLineEdit* edit = m_textEdit;
    m_textEdit = nullptr;
    edit->deleteLater();
    if (!t.isEmpty()) addMark(Mark{Tool::Text, m_textColor, {m_textAt}, t, 0, {}});
}

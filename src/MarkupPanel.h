// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Markup panel (docs/commands/markup.md): a still picture of the viewports to draw on (pen, arrow, text) with a
// line for the note. It only draws; MainWindow works the marks out in the model and saves them.

#include <QColor>
#include <QImage>
#include <QPointer>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QToolButton;

class MarkupPanel : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Pen, Ellipse, Rect, Arrow, Text };  // in the order of the buttons
    struct Mark {
        Tool tool = Tool::Pen;
        QColor color;
        QVector<QPointF> points;  // in the panel's (and picture's) logical pixels; an ellipse's or box's outline
        QString text;
        int number = 0;  // 1, 2, ... shown beside it; a ring drawn in several pen strokes keeps one number
        QRectF textBox;  // the box a text takes up
    };
    // The outline of an ellipse or box dragged from `a` to `b`.
    static QVector<QPointF> outline(Tool t, const QPointF& a, const QPointF& b);
    // `picture` covers the whole panel (its device pixel ratio says how sharp it is).
    MarkupPanel(const QImage& picture, QWidget* parent);

    const QVector<Mark>& marks() const { return m_marks; }
    QString note() const;
    const QImage& picture() const { return m_picture; }
    QImage annotated() const;  // the picture with the marks drawn on it

    // Adds a mark, numbering it: a pen stroke that starts or ends on the pen mark just drawn joins it.
    void addMark(Mark m);
    void undoMark();
    void clearMarks();
    void setNote(const QString& text);
    void setTool(Tool t);
    // Esc: drops a text mark being typed (true), or there is none (false: the panel should close).
    bool escape();

signals:
    void saveRequested();
    void cancelRequested();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent*) override;

private:
    static void drawMarks(QPainter& p, const QVector<Mark>& marks, const Mark* current);
    static void drawMark(QPainter& p, const Mark& m);
    void startText(const QPointF& at);
    void finishText();
    void placeBars();

    QImage m_picture;
    QVector<Mark> m_marks;
    bool m_drawing = false;
    Mark m_current;
    Tool m_tool = Tool::Pen;
    QColor m_color;
    QWidget* m_top = nullptr;
    QWidget* m_bottom = nullptr;
    QLineEdit* m_note = nullptr;
    QPointer<QLineEdit> m_textEdit;  // a text mark being typed
    QPointF m_textAt;
    QColor m_textColor;
    QVector<QToolButton*> m_toolButtons, m_colorButtons;
};

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A toolbar button bound to registry actions: left click, right click, and a corner triangle for a flyout.

#include <QToolButton>

#include "Registry.h"

class CommandButton : public QToolButton {
    Q_OBJECT
public:
    CommandButton(const Registry& registry, const ToolButtonDef& def, QWidget* parent = nullptr);
    // A button for one of DNURBS's own commands that Rhino does not have (e.g. Markup): not in the registry, the same
    // look and behaviour; a left click asks for `name`.
    CommandButton(const QString& name, const QString& iconId, const QString& tip, QWidget* parent = nullptr);

    // Command names behind the left and right actions, to highlight the button while one runs.
    const QStringList& commandNames() const { return m_names; }
    void setRunning(bool on);
    const ToolButtonDef& def() const { return m_def; }
    // Greyed: its command is not made yet (planned) or not to be made (skip).
    bool muted() const { return m_muted; }

signals:
    void actionRequested(const QString& actionId);
    void flyoutRequested(const QString& toolbarId);

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;

private:
    void setLook();  // size, hover, held-down and running states
    ToolButtonDef m_def;
    bool m_muted = true;
    QStringList m_names;
    Qt::MouseButton m_pressed = Qt::NoButton;  // which button went down on us (left or right)
    bool m_running = false;
    // The lower-right corner that opens the flyout: it grows and turns blue while the cursor is on it,
    // so it is easy to hit.
    bool inCorner(const QPointF& p) const;
    void setOverCorner(bool on);
    bool m_overCorner = false;
    QString m_flyoutTip;
};

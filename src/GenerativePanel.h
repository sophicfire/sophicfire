// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Generative commands' shared panel (docs/commands/equal_distance.md): while a command's prompt carries a PanelSpec,
// its rows as sliders with their numbers, drop-downs, ticks and buttons. Everything is typed to the command as its
// options ("Spacing=12"); a slider being dragged types its value a few times a second, so the preview follows.

#include <QIcon>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;

#include "core/Command.h"

namespace dn {
class CommandRunner;
}

// A Gallery's small picture and its buttons' look, shared with the Tracery page of the panel column (the same pictures
// there, so the two read as one).
QIcon galleryPictureIcon(const dn::PanelSpec::Row::Picture& pic, int side, double ratio);
const char* galleryButtonStyle();

class GenerativePanel : public QWidget {
public:
    // `after`: called after each thing typed (the window draws the preview again).
    GenerativePanel(dn::CommandRunner& runner, std::function<void()> after, QWidget* parent = nullptr);

    // The rows and values as the running command's prompt has them.
    void refresh();
    // Types the slider values waiting to be typed now.
    void flush();

    // A row's widgets by option name, for the tests (null when the row has none).
    QSlider* slider(const QString& option) const;
    QDoubleSpinBox* spin(const QString& option) const;
    QComboBox* choice(const QString& option) const;
    QCheckBox* toggle(const QString& option) const;
    QPushButton* button(const QString& option) const;
    QToolButton* picture(const QString& option, const QString& choice) const;  // a Gallery's
    QPushButton* done() const { return m_done; }
    QLabel* about() const { return m_about; }  // what the tool makes
    QLabel* step() const { return m_step; }    // what to do now (hidden when the step is the panel's own values)
    bool rowShown(const QString& option) const;

protected:
    bool eventFilter(QObject* o, QEvent* e) override;  // the wheel scrolls the panel, it changes no value

private:
    struct Row {
        QLabel* label = nullptr;
        QSlider* slider = nullptr;
        QDoubleSpinBox* spin = nullptr;
        QComboBox* choice = nullptr;
        QCheckBox* toggle = nullptr;
        QPushButton* button = nullptr;
        QWidget* gallery = nullptr;
        std::map<QString, QToolButton*> pictures;
        double lo = 0, hi = 1;
        bool whole = false;
        bool shown = true;
    };
    bool running() const;
    void type(const QString& text);
    void build(const dn::PanelSpec& spec);

    dn::CommandRunner& m_runner;
    std::function<void()> m_after;
    QString m_command;
    std::map<QString, Row> m_rows;
    std::map<QString, double> m_pending;
    QTimer* m_timer = nullptr;
    class QScrollArea* m_scroll = nullptr;  // everything in it: a long panel must not make the window taller than the screen
    QWidget* m_page = nullptr;
    QWidget* m_body = nullptr;
    QLabel* m_icon = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_hint = nullptr;
    QLabel* m_about = nullptr;
    QLabel* m_step = nullptr;
    bool m_nothingPicked = false;  // Continue was pressed with nothing selected: said in the step until something is
    QPushButton* m_done = nullptr;
};

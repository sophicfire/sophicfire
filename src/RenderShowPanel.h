// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-SHOW (docs/commands/render_window.md): the render window's Presentation list, beside the picture. The
// stops in order (drag to reorder), Add View (the render window's camera now, kept as a named view), Remove, Play (full
// screen) and From Here; the chosen stop's view, title, caption, time, transition, scene, sun hour, layer state, what
// moves and "walk here". Every change is one undo step (the show is the document's, core/RenderShow.h).
#include <QWidget>
#include <functional>

#include "core/RenderShow.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
namespace dn {
class Document;
}

class RenderShowPanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const dn::render::Show& show, const QString& undoName)> setShow;
        std::function<QString()> addView;               // a named view of the render window's camera now; its name, or empty
        std::function<void(int from)> play;             // full screen from that stop (0-based)
        std::function<void(int stop)> preview;          // that stop in the window (a double click)
        std::function<QStringList()> scenes;            // the built-in scenes' names
        std::function<void()> openBoard;                // card SHOW-BOARD: the stops as a storyboard, in its own window
        std::function<void(int stop)> chosen;           // the stop chosen in the list
    };
    RenderShowPanel(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    // The list again from the document (after an undo, a change through MCP ...); keeps the chosen row.
    void refresh();
    int current() const;
    void setCurrent(int i);
    // What the stop's sun does otherwise than its hour says (the sun is down then, the scene has its own lights), in one
    // sentence; empty when it does what it says or has no hour.
    static QString sunNote(const dn::Document& doc, const dn::render::ShowStop& stop);
    void refreshSunNote();  // (the Sun settings' day or place, or the document's scene, may have changed)

private:
    void fillFields();
    void fieldsChanged(const QString& undoName);
    void change(const std::function<void(dn::render::Show&)>& f, const QString& undoName);
    dn::Document& m_doc;
    Hooks m_hooks;
    dn::render::Show m_show;
    bool m_filling = false;
    QListWidget* m_list = nullptr;
    QPushButton *m_add = nullptr, *m_remove = nullptr, *m_play = nullptr, *m_fromHere = nullptr;
    QCheckBox *m_autoplay = nullptr, *m_loop = nullptr;
    QWidget* m_fields = nullptr;
    QComboBox *m_view = nullptr, *m_transition = nullptr, *m_scene = nullptr, *m_layerState = nullptr, *m_animate = nullptr;
    QLineEdit* m_title = nullptr;
    QPlainTextEdit* m_caption = nullptr;
    QDoubleSpinBox *m_hold = nullptr, *m_glide = nullptr, *m_sun = nullptr, *m_sunTo = nullptr;
    QCheckBox *m_sunOn = nullptr, *m_walk = nullptr;
    QLabel* m_sunNote = nullptr;
};

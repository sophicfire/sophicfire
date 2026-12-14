// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51D (docs/commands/batch51_light_bim.md, "51D 活的图解视图"): the Diagram Views window. The document's diagram
// views and sheets in a list (core/DiagramViews.h), what the chosen one draws and how (kind, style, layers, design
// option, floor and cut, facing, hidden edges, title, caption; a sheet's views and columns), and the drawing itself,
// live: a second after the model stops changing it is drawn again (only when what it draws from changed); while the
// window is closed nothing is drawn, and it draws when it opens. Export SVG / PDF / PNG. Pop Out opens one view or
// sheet in a window of its own, live as well.

#include <QPointer>
#include <QWidget>
#include <array>
#include <functional>
#include <optional>

#include "core/DiagramViews.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QScrollArea;
class QSpinBox;
class QTimer;
class QToolButton;

namespace dn {
class Document;
}

class DiagramViewsWindow : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<dn::dviews::Sources()> sources;             // the node graph's analysis sheets
        std::function<ON_3dVector()> viewportFrom;                // the active viewport's eye direction (unset: none)
        std::function<std::optional<std::array<ON_3dPoint, 2>>()> selectedLine;  // a selected line's ends
        std::function<bool()> busy;                               // a command is running: wait
        std::function<void(const QString&)> say;
    };
    // `only`: a popped-out window showing that one view or sheet (no list, no form).
    DiagramViewsWindow(QWidget* parent, dn::Document& doc, Hooks hooks, const QString& only = {});
    // The model changed: draw again a second after the last change (or when shown, if hidden now).
    void documentChanged();
    // Choose a view or sheet by name (false when there is none).
    bool select(const QString& name);
    // Draw now (whatever the signature says).
    void redraw();
    const dn::DiagramSheet& sheet() const { return m_drawn.sheet; }
    const dn::dviews::Drawn& drawn() const { return m_drawn; }
    QString current() const { return m_current; }
    int redraws() const { return m_redraws; }
    QString exportTo(const QString& path);
    static constexpr int kIdleMs = 1000;  // the user's choice (51D): a second after the last change

protected:
    void showEvent(class QShowEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void idle();
    void refreshList();
    void fillForm();
    void formChanged();
    void sheetFormChanged();
    void newView(dn::dviews::Kind k);
    void newSheet();
    void removeCurrent();
    void popOut();
    void showPicture();
    void exportAs(const QString& ext);
    bool currentIsSheet() const;
    dn::Document& m_doc;
    Hooks m_hooks;
    QString m_only;
    dn::dviews::Set m_set;
    QString m_current;  // the chosen view or sheet's name
    dn::dviews::Drawn m_drawn;
    unsigned long long m_signature = 0;
    bool m_stale = true;
    bool m_filling = false;
    int m_redraws = 0;
    QTimer* m_idle = nullptr;
    QListWidget* m_list = nullptr;
    QWidget* m_viewForm = nullptr;
    QWidget* m_sheetForm = nullptr;
    QLineEdit* m_name = nullptr;
    QComboBox* m_kind = nullptr;
    QComboBox* m_style = nullptr;
    QLineEdit* m_title = nullptr;
    QLineEdit* m_caption = nullptr;
    QLineEdit* m_layers = nullptr;
    QComboBox* m_option = nullptr;
    QComboBox* m_level = nullptr;
    QDoubleSpinBox* m_cut = nullptr;
    QComboBox* m_facing = nullptr;
    QComboBox* m_hidden = nullptr;
    QComboBox* m_look = nullptr;
    QLineEdit* m_sheetName = nullptr;
    QLineEdit* m_sheetTitle = nullptr;
    QLineEdit* m_sheetCaption = nullptr;
    QSpinBox* m_columns = nullptr;
    QListWidget* m_sheetViews = nullptr;
    QScrollArea* m_scroll = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_status = nullptr;
    QList<QPointer<DiagramViewsWindow>> m_popped;
};

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41B (docs/commands/diagram.md): the Diagram command's preview window: the sheet drawn as it will be exported,
// what is drawn (selection, the Diagram layers, the whole model, the built-in examples), the view, the style, a title
// and caption for a single tile, the checks, and Export SVG / PDF / PNG.

#include <QWidget>
#include <functional>

#include "core/Diagram.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QScrollArea;

// Card 42B: the user's own diagram styles: the "diagram_styles" folder in the settings folder (DNURBS_SETTINGS_DIR, else
// the application's data folder). Reads them again (core: loadUserDiagramStyles); the message naming any file not taken
// and why (empty: all good).
QString diagramUserStylesFolder();
QString reloadDiagramUserStyles();

class DiagramWindow : public QWidget {
    Q_OBJECT
public:
    // What to draw: the source index (0 selection, 1 Diagram layers, 2 all shown, 3 six-step example, 4 curved example,
    // 5 the storyboard's built frames, card 41C; 6 a score kept in the model as the four-step music sheet, card 77J),
    // the view index (0 axonometric, 1 plan, 2 section, 3 the active viewport's direction), and a single tile's title and
    // caption. The main window answers with the request (steps and view).
    using Provider = std::function<dn::DiagramRequest(int source, int view, const QString& title, const QString& caption)>;
    explicit DiagramWindow(QWidget* parent, Provider provider);
    void setChoice(int source, int view);
    // Card 49F: a window drawing one fixed set (the style comparison): the source list shows only `label`.
    void setFixedSource(const QString& label);
    // Card 42B: the kind (0 steps, 1 exploded axon, 2 programme stack, 3 section perspective), how an exploded axon
    // splits (0 floor, 1 layer, 2 part) and the style (an id; empty keeps it).
    void setKind(int kind, int explodeBy = 0, const QString& style = {});
    void refresh();
    const dn::DiagramSheet& sheet() const { return m_sheet; }
    // Writes the sheet to a file (by its extension); the message to show.
    QString exportTo(const QString& path);

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void showPicture();
    void exportAs(const QString& ext);
    void fillStyles(const QString& select);  // card 42B: built-in and the user's styles
    void duplicateStyle();
    void openStylesFolder();
    Provider m_provider;
    dn::DiagramRequest m_request;
    dn::DiagramSheet m_sheet;
    QComboBox* m_source = nullptr;
    QComboBox* m_view = nullptr;
    QComboBox* m_style = nullptr;
    QComboBox* m_kind = nullptr;      // card 42B
    QComboBox* m_explodeBy = nullptr;
    QDoubleSpinBox* m_gap = nullptr;
    QString m_styleProblems;
    QLineEdit* m_title = nullptr;
    QLineEdit* m_caption = nullptr;
    QScrollArea* m_scroll = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_status = nullptr;
};

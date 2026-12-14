// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Print's window (docs/commands/files_print.md): DNURBS's own, since the system's print window knows nothing of
// viewports, scales or print widths. What to print (the current viewport, a page, all pages), the paper (a page uses its
// own), the scale, the area, colours and the shaded parts' resolution; then the printer, or a vector PDF.

#include <QDialog>
#include <QStringList>

#include "core/Print.h"

class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;

class PrintWindow : public QDialog {
public:
    enum class Target { Viewport, Page, AllPages };
    enum class Output { None, Printer, Pdf };
    struct Choice {
        Target target = Target::Viewport;
        int page = 0;  // with Target::Page: its index in the document's pages
        QString paper = QStringLiteral("A4");
        bool landscape = true;
        dn::PrintOptions options;
    };
    // `pages`: the document's pages by name; `currentPage` the one shown (-1: the model); `parallel`: the current
    // viewport is a parallel one (a scale can be set); `selectionBox`: the selected objects' box, for Area Box.
    PrintWindow(QWidget* parent, const QString& viewportTitle, bool parallel, const QStringList& pages, int currentPage,
                const ON_BoundingBox& selectionBox);
    Choice choice() const;
    Output output() const { return m_output; }
    // The last choices, kept while DNURBS runs.
    static Choice& remembered();

private:
    void updateEnabled();
    QRadioButton* m_viewport = nullptr;
    QRadioButton* m_page = nullptr;
    QRadioButton* m_all = nullptr;
    QComboBox* m_pages = nullptr;
    QComboBox* m_paper = nullptr;
    QComboBox* m_orientation = nullptr;
    QComboBox* m_scale = nullptr;
    QComboBox* m_area = nullptr;
    QLineEdit* m_corner1 = nullptr;
    QLineEdit* m_corner2 = nullptr;
    QComboBox* m_colors = nullptr;
    QSpinBox* m_dpi = nullptr;
    QDoubleSpinBox* m_margin = nullptr;
    QLabel* m_note = nullptr;
    bool m_parallel = false;
    ON_BoundingBox m_selectionBox;
    Output m_output = Output::None;
};

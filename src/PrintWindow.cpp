// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Print's window (docs/commands/files_print.md).
#include "PrintWindow.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Language.h"
#include "core/Layouts.h"

namespace {
QString pointText(const ON_3dPoint& p) { return QStringLiteral("%1,%2,%3").arg(p.x, 0, 'g', 10).arg(p.y, 0, 'g', 10).arg(p.z, 0, 'g', 10); }
bool parsePoint(const QString& t, ON_3dPoint& p)
{
    const QStringList parts = t.split(u',', Qt::SkipEmptyParts);
    if (parts.size() < 2 || parts.size() > 3) return false;
    bool ok[3] = {true, true, true};
    p.x = parts[0].trimmed().toDouble(&ok[0]);
    p.y = parts[1].trimmed().toDouble(&ok[1]);
    p.z = parts.size() == 3 ? parts[2].trimmed().toDouble(&ok[2]) : 0;
    return ok[0] && ok[1] && ok[2];
}
}  // namespace

PrintWindow::Choice& PrintWindow::remembered()
{
    static Choice c;
    return c;
}

PrintWindow::PrintWindow(QWidget* parent, const QString& viewportTitle, bool parallel, const QStringList& pages, int currentPage,
                         const ON_BoundingBox& selectionBox)
    : QDialog(parent), m_parallel(parallel), m_selectionBox(selectionBox)
{
    setWindowTitle(qtr("Print"));
    setObjectName(QStringLiteral("printWindow"));
    const Choice& last = remembered();
    auto* v = new QVBoxLayout(this);

    // What.
    auto* what = new QGroupBox(qtr("Print what"), this);
    auto* wv = new QVBoxLayout(what);
    m_viewport = new QRadioButton(qtr("Current viewport (%1)").arg(viewportTitle), what);
    m_viewport->setObjectName(QStringLiteral("Viewport"));
    auto* pageRow = new QHBoxLayout;
    m_page = new QRadioButton(qtr("Page layout"), what);
    m_page->setObjectName(QStringLiteral("Page"));
    m_pages = new QComboBox(what);
    m_pages->setObjectName(QStringLiteral("Pages"));
    m_pages->addItems(pages);
    pageRow->addWidget(m_page);
    pageRow->addWidget(m_pages, 1);
    m_all = new QRadioButton(qtr("All page layouts"), what);
    m_all->setObjectName(QStringLiteral("AllPages"));
    wv->addWidget(m_viewport);
    wv->addLayout(pageRow);
    wv->addWidget(m_all);
    v->addWidget(what);
    if (pages.isEmpty()) {
        m_page->setEnabled(false);
        m_pages->setEnabled(false);
        m_all->setEnabled(false);
    }
    if (currentPage >= 0 && currentPage < pages.size()) {
        m_page->setChecked(true);
        m_pages->setCurrentIndex(currentPage);
    } else {
        m_viewport->setChecked(true);
        if (last.page >= 0 && last.page < pages.size()) m_pages->setCurrentIndex(last.page);
    }

    // How.
    auto* form = new QFormLayout;
    m_paper = new QComboBox(this);
    m_paper->setObjectName(QStringLiteral("Paper"));
    for (const dn::PaperSize& p : dn::paperSizes())
        m_paper->addItem(QStringLiteral("%1 (%2 × %3 mm)").arg(QString::fromStdString(p.name)).arg(p.width).arg(p.height),
                         QString::fromStdString(p.name));
    m_paper->setCurrentIndex(std::max(0, m_paper->findData(last.paper)));
    m_orientation = new QComboBox(this);
    m_orientation->setObjectName(QStringLiteral("Orientation"));
    m_orientation->addItem(qtr("Landscape"));
    m_orientation->addItem(qtr("Portrait"));
    m_orientation->setCurrentIndex(last.landscape ? 0 : 1);
    auto* paperRow = new QHBoxLayout;
    paperRow->addWidget(m_paper, 1);
    paperRow->addWidget(m_orientation);
    form->addRow(qtr("Paper"), paperRow);
    m_scale = new QComboBox(this);
    m_scale->setObjectName(QStringLiteral("Scale"));
    m_scale->setEditable(true);
    m_scale->addItem(qtr("Fit to the paper"), 0.0);
    for (double s : dn::commonScales()) m_scale->addItem(QString::fromStdString(dn::scaleText(s)), s);
    {
        const int i = m_scale->findData(last.options.modelPerPaper);
        m_scale->setCurrentIndex(i >= 0 ? i : 0);
    }
    form->addRow(qtr("Scale"), m_scale);
    m_area = new QComboBox(this);
    m_area->setObjectName(QStringLiteral("Area"));
    m_area->addItem(qtr("Window (what the viewport shows)"));
    m_area->addItem(qtr("Extents (all objects)"));
    m_area->addItem(qtr("Box (two corners)"));
    m_area->setCurrentIndex(int(last.options.area));
    form->addRow(qtr("Area"), m_area);
    m_corner1 = new QLineEdit(this);
    m_corner1->setObjectName(QStringLiteral("Corner1"));
    m_corner2 = new QLineEdit(this);
    m_corner2->setObjectName(QStringLiteral("Corner2"));
    const ON_BoundingBox box = last.options.box.IsValid() ? last.options.box : selectionBox;
    if (box.IsValid()) {
        m_corner1->setText(pointText(box.m_min));
        m_corner2->setText(pointText(box.m_max));
    }
    m_corner1->setPlaceholderText(QStringLiteral("x,y,z"));
    m_corner2->setPlaceholderText(QStringLiteral("x,y,z"));
    auto* boxRow = new QHBoxLayout;
    boxRow->addWidget(m_corner1);
    boxRow->addWidget(m_corner2);
    auto* fromSel = new QPushButton(qtr("Selected"), this);
    fromSel->setObjectName(QStringLiteral("FromSelection"));
    fromSel->setToolTip(qtr("The box round the selected objects"));
    fromSel->setEnabled(selectionBox.IsValid());
    connect(fromSel, &QPushButton::clicked, this, [this] {
        m_corner1->setText(pointText(m_selectionBox.m_min));
        m_corner2->setText(pointText(m_selectionBox.m_max));
        m_area->setCurrentIndex(2);
    });
    boxRow->addWidget(fromSel);
    form->addRow(qtr("Box corners"), boxRow);
    m_colors = new QComboBox(this);
    m_colors->setObjectName(QStringLiteral("Colors"));
    m_colors->addItem(qtr("Display colours"));
    m_colors->addItem(qtr("Print colours"));
    m_colors->addItem(qtr("Black and white"));
    m_colors->setCurrentIndex(int(last.options.colors));
    form->addRow(qtr("Colours"), m_colors);
    m_dpi = new QSpinBox(this);
    m_dpi->setObjectName(QStringLiteral("DPI"));
    m_dpi->setRange(72, 1200);
    m_dpi->setSuffix(QStringLiteral(" dpi"));
    m_dpi->setValue(last.options.dpi);
    form->addRow(qtr("Shaded parts"), m_dpi);
    m_margin = new QDoubleSpinBox(this);
    m_margin->setObjectName(QStringLiteral("Margin"));
    m_margin->setRange(0, 50);
    m_margin->setSuffix(QStringLiteral(" mm"));
    m_margin->setValue(last.options.margin);
    form->addRow(qtr("Margin"), m_margin);
    v->addLayout(form);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->setStyleSheet(QStringLiteral("color: #666;"));
    v->addWidget(m_note);

    auto* buttons = new QDialogButtonBox(this);
    auto* pdf = buttons->addButton(qtr("Save as PDF..."), QDialogButtonBox::ActionRole);
    pdf->setObjectName(QStringLiteral("SavePdf"));
    auto* print = buttons->addButton(qtr("Print..."), QDialogButtonBox::AcceptRole);
    print->setObjectName(QStringLiteral("PrintButton"));
    print->setDefault(true);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(pdf, &QPushButton::clicked, this, [this] {
        m_output = Output::Pdf;
        remembered() = choice();
        accept();
    });
    connect(print, &QPushButton::clicked, this, [this] {
        m_output = Output::Printer;
        remembered() = choice();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);

    for (QRadioButton* r : {m_viewport, m_page, m_all}) connect(r, &QRadioButton::toggled, this, [this] { updateEnabled(); });
    connect(m_area, &QComboBox::currentIndexChanged, this, [this] { updateEnabled(); });
    connect(m_pages, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_page->isChecked()) m_page->setChecked(true);
    });
    updateEnabled();
}

void PrintWindow::updateEnabled()
{
    const bool view = m_viewport->isChecked();
    m_paper->setEnabled(view);
    m_orientation->setEnabled(view);
    m_scale->setEnabled(view && m_parallel);
    m_area->setEnabled(view);
    const bool box = view && m_area->currentIndex() == 2;
    m_corner1->setEnabled(box);
    m_corner2->setEnabled(box);
    m_margin->setEnabled(view);
    m_note->setText(view ? (m_parallel ? qtr("A parallel view can print at a scale; a perspective one is fitted to the paper.")
                                       : qtr("A perspective view is fitted to the paper (it has no scale)."))
                         : qtr("A page prints on its own paper at 1:1; each detail at its own scale and display mode."));
}

PrintWindow::Choice PrintWindow::choice() const
{
    Choice c;
    c.target = m_all->isChecked() ? Target::AllPages : m_page->isChecked() ? Target::Page : Target::Viewport;
    c.page = m_pages->currentIndex();
    c.paper = m_paper->currentData().toString();
    c.landscape = m_orientation->currentIndex() == 0;
    c.options.colors = dn::PrintColors(m_colors->currentIndex());
    c.options.area = dn::PrintArea(m_area->currentIndex());
    c.options.dpi = m_dpi->value();
    c.options.margin = m_margin->value();
    // The scale: one from the list, or typed ("1:25").
    double s = m_scale->currentData().toDouble();
    if (m_scale->currentText() != m_scale->itemText(m_scale->currentIndex()) || m_scale->currentIndex() < 0) s = 0;
    if (const auto typed = dn::parseScale(m_scale->currentText().toStdString()); typed && m_scale->currentIndex() != 0) s = *typed;
    c.options.modelPerPaper = m_parallel ? s : 0;
    ON_3dPoint a, b;
    if (parsePoint(m_corner1->text(), a) && parsePoint(m_corner2->text(), b)) {
        c.options.box = ON_BoundingBox();
        c.options.box.Set(a, true);
        c.options.box.Set(b, true);
    } else if (c.options.area == dn::PrintArea::Box) {
        c.options.area = dn::PrintArea::Window;
    }
    return c;
}

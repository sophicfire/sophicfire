// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of the voxel commands (docs/commands/voxel.md, batch 18): VoxelEdit's right click (a right press and
// release without dragging, which is Enter elsewhere, removes a block; a right drag still turns the view), and
// VoxelFromImage's picture read in colour. The left button's drags are TerrainSculpt's (Prompt::brushDrag,
// MainWindowTerrain.cpp).
#include "MainWindow.h"

#include <QColorDialog>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QImage>
#include <QLineEdit>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "Language.h"
#include "ViewportWidget.h"

bool MainWindow::voxelEvent(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::MouseButtonPress) return false;
    if (!m_runner.active() || !m_runner.prompt().brushDrag || !m_runner.prompt().rightDrag) return false;
    auto* vp = qobject_cast<ViewportWidget*>(watched);
    auto* e = static_cast<QMouseEvent*>(event);
    if (!vp || e->button() != Qt::RightButton) return false;
    m_voxelRightViewport = vp;  // the press goes on to the viewport (a drag turns the view; a click comes back as Enter)
    m_voxelRightAt = e->position();
    return false;
}

bool MainWindow::voxelRightClick()
{
    if (!m_runner.active() || !m_runner.prompt().brushDrag || !m_runner.prompt().rightDrag || !m_voxelRightViewport) return false;
    ViewportWidget* vp = m_voxelRightViewport;
    m_voxelRightViewport = nullptr;
    m_runner.setCPlane(vp->cplane());
    m_runner.setCursorRay(vp->viewRay(m_voxelRightAt), {});
    for (int phase : {0, 2}) {
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = phase;
        in.text = "right";
        in.point = vp->screenToCPlane(m_voxelRightAt);
        m_runner.input(in);
    }
    return true;
}

void MainWindow::setUpVoxelPictures()
{
    m_runner.setColourImageReader([](const std::string& path) -> std::optional<dn::RgbaImage> {
        QImage img(QString::fromStdString(path));
        if (img.isNull()) return std::nullopt;
        img = img.convertToFormat(QImage::Format_ARGB32);
        dn::RgbaImage out;
        out.width = img.width(), out.height = img.height();
        out.pixels.reserve(size_t(out.width) * size_t(out.height));
        for (int y = 0; y < out.height; ++y) {
            const auto* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < out.width; ++x) out.pixels.push_back(std::uint32_t(line[x]));  // 0xAARRGGBB
        }
        return out;
    });
}

// ---- The Voxel panel (docs/commands/voxel.md, fix 2026-11-17): tools, the palette, sizes, Hollow / Fill / ToMesh. Like
// the Sculpt panel it sits in the right-hand panel stack while the command runs and only types the command's options,
// so the command line and the panel always agree. No fixed widths: it follows the panel stack's width.

namespace {

bool voxelEditing(const dn::CommandRunner& run)
{
    return run.active() && run.prompt().brushDrag && run.prompt().rightDrag;
}

QString hexOf(const ON_Color& c)
{
    return QStringLiteral("#%1%2%3")
        .arg(c.Red(), 2, 16, QLatin1Char('0'))
        .arg(c.Green(), 2, 16, QLatin1Char('0'))
        .arg(c.Blue(), 2, 16, QLatin1Char('0'));
}

}  // namespace

void MainWindow::updateVoxelPanel()
{
    if (!voxelEditing(m_runner)) {
        if (m_voxelPanel && m_panels && m_panels->currentWidget() == m_voxelPanel) showPanel(m_voxelPanelBefore);
        return;
    }
    if (!m_panels) return;
    if (!m_voxelPanel) buildVoxelPanel();
    if (m_panels->currentWidget() != m_voxelPanel) {
        m_voxelPanelBefore = std::max(0, m_panels->currentIndex());
        m_panels->setCurrentWidget(m_voxelPanel);
    }
    if (m_voxelRefresh) m_voxelRefresh();
}

void MainWindow::buildVoxelPanel()
{
    auto* panel = new QWidget(m_panels);
    panel->setObjectName(QStringLiteral("voxelPanel"));
    auto* box = new QVBoxLayout(panel);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* title = new QLabel(qtr("Voxel"), panel);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    box->addWidget(title);
    auto type = [this](const QString& text) {
        if (!voxelEditing(m_runner)) return;
        m_runner.typed(text.toStdString());
        replayHover();
    };
    // Tools.
    static const char* const modes[] = {"Place", "Remove", "Paint", "Box", "Move"};
    const QString modeLabels[] = {qtr("Place"), qtr("Remove"), qtr("Paint"), qtr("Box"), qtr("Move")};
    const QString modeTips[] = {qtr("Click a face to put a block in front of it (Shift-drag: a row)"),
                                qtr("Click or drag over blocks to take them away (a right click works in every tool)"),
                                qtr("Click or drag over blocks to give them the current colour"),
                                qtr("Drag from one block to another to fill, remove or paint the box between"),
                                qtr("Drag over blocks to choose them, then drag one of them to move them by whole cells")};
    auto* tools = new QGridLayout;
    tools->setSpacing(3);
    std::vector<QToolButton*> modeButtons;
    for (int m = 0; m < 5; ++m) {
        auto* t = new QToolButton(panel);
        t->setObjectName(QStringLiteral("voxelMode%1").arg(QString::fromLatin1(modes[m])));
        t->setCheckable(true);
        t->setText(modeLabels[m]);
        t->setToolTip(modeTips[m]);
        t->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        // The tool in use clearly marked (a checked tool button is faint in the macOS style).
        t->setStyleSheet(QStringLiteral("QToolButton { padding: 3px; border: 1px solid #B8BCC4; border-radius: 4px; }"
                                        "QToolButton:checked { background: #1F6FEB; color: white; border-color: #1F6FEB; }"));
        const QString mode = QString::fromLatin1(modes[m]);
        connect(t, &QToolButton::clicked, this, [type, mode] { type(QStringLiteral("Mode=%1").arg(mode)); });
        tools->addWidget(t, m / 3, m % 3);
        modeButtons.push_back(t);
    }
    box->addLayout(tools);
    // The palette: the object's colours, then the user's own; the current one ringed. + picks a new colour.
    box->addWidget(new QLabel(qtr("Colours"), panel));
    auto* swatchHost = new QWidget(panel);
    auto* swatches = new QGridLayout(swatchHost);
    swatches->setContentsMargins(0, 0, 0, 0);
    swatches->setSpacing(3);
    swatches->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    box->addWidget(swatchHost);
    auto* current = new QLabel(panel);
    current->setObjectName(QStringLiteral("voxelCurrentColour"));
    box->addWidget(current);
    // Sizes.
    auto* form = new QGridLayout;
    auto* cell = new QDoubleSpinBox(panel);
    cell->setObjectName(QStringLiteral("voxelCellSize"));
    cell->setDecimals(3);
    cell->setRange(0.001, 1e6);
    cell->setToolTip(qtr("The blocks' size (kept once the object has blocks; Scale it instead)"));
    connect(cell, &QDoubleSpinBox::editingFinished, this, [type, cell] { type(QStringLiteral("CellSize=%1").arg(cell->value())); });
    auto* grid = new QSpinBox(panel);
    grid->setObjectName(QStringLiteral("voxelGridSize"));
    grid->setRange(1, 1000);
    grid->setToolTip(qtr("The base plate's size, in cells"));
    connect(grid, &QSpinBox::editingFinished, this, [type, grid] { type(QStringLiteral("GridSize=%1").arg(grid->value())); });
    auto* gap = new QDoubleSpinBox(panel);
    gap->setObjectName(QStringLiteral("voxelGap"));
    gap->setDecimals(2);
    gap->setRange(0, 0.5);
    gap->setSingleStep(0.02);
    gap->setToolTip(qtr("The gap between blocks as shown (a fraction of a cell; not in meshes or exports)"));
    connect(gap, &QDoubleSpinBox::editingFinished, this, [type, gap] { type(QStringLiteral("Gap=%1").arg(gap->value())); });
    form->addWidget(new QLabel(qtr("Cell size"), panel), 0, 0);
    form->addWidget(cell, 0, 1);
    form->addWidget(new QLabel(qtr("Grid size"), panel), 1, 0);
    form->addWidget(grid, 1, 1);
    form->addWidget(new QLabel(qtr("Gap"), panel), 2, 0);
    form->addWidget(gap, 2, 1);
    box->addLayout(form);
    // Whole-object actions.
    auto* actions = new QGridLayout;
    const std::pair<const char*, QString> buttons[] = {{"Hollow", qtr("Hollow")}, {"Fill", qtr("Fill")}, {"ToMesh", qtr("To Solid...")}};
    const char* const icons[] = {"voxel.voxel_hollow", "voxel.voxel_fill", "voxel.voxel_to_mesh"};
    int k = 0;
    for (const auto& [option, label] : buttons) {
        auto* b = new QPushButton(label, panel);
        b->setObjectName(QStringLiteral("voxel%1").arg(QString::fromLatin1(option)));
        b->setIcon(QIcon(QStringLiteral(":/assets/icons/%1.svg").arg(QString::fromLatin1(icons[k]))));
        const QString opt = QString::fromLatin1(option);
        if (opt == QLatin1String("ToMesh"))
            connect(b, &QPushButton::clicked, this, [this, type] {
                type(QStringLiteral("ToMesh"));  // ends the edit with the object selected
                if (!m_runner.active() && !m_doc.selected().empty()) {
                    m_runner.start("VoxelToMesh", "");
                    m_prompt->setFocus();
                }
            });
        else connect(b, &QPushButton::clicked, this, [type, opt] { type(opt); });
        actions->addWidget(b, 0, k);
        ++k;
    }
    box->addLayout(actions);
    auto* hint = new QLabel(qtr("A right click removes a block; a right drag turns the view. Enter ends."), panel);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(hint);
    box->addStretch(1);

    m_voxelRefresh = [=, this] {
        const dn::VoxelEditState& s = dn::voxelEditState();
        for (int m = 0; m < 5; ++m) modeButtons[size_t(m)]->setChecked(m == s.mode);
        // The swatches made again (few: a palette has at most a few dozen colours).
        while (QLayoutItem* it = swatches->takeAt(0)) {
            if (it->widget()) it->widget()->deleteLater();
            delete it;
        }
        std::vector<ON_Color> colours = s.palette;
        for (const ON_Color& c : s.own)
            if (std::none_of(colours.begin(), colours.end(), [&](const ON_Color& x) { return hexOf(x) == hexOf(c); })) colours.push_back(c);
        const int columns = 8;
        int n = 0;
        for (const ON_Color& c : colours) {
            auto* sw = new QToolButton(swatchHost);
            const QString hx = hexOf(c);
            sw->setObjectName(QStringLiteral("voxelSwatch%1").arg(hx.mid(1)));
            sw->setToolTip(hx);
            sw->setFixedSize(22, 22);
            const bool on = hx == hexOf(s.colour);
            sw->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: %2 solid %3; border-radius: 3px; }")
                                  .arg(hx, on ? QStringLiteral("3px") : QStringLiteral("1px"),
                                       on ? QStringLiteral("#1F6FEB") : QStringLiteral("#8A8F98")));
            connect(sw, &QToolButton::clicked, this, [type, hx] { type(QStringLiteral("Color=%1").arg(hx)); });
            swatches->addWidget(sw, n / columns, n % columns);
            ++n;
        }
        auto* add = new QToolButton(swatchHost);
        add->setObjectName(QStringLiteral("voxelAddColour"));
        add->setText(QStringLiteral("+"));
        add->setToolTip(qtr("Pick a colour and add it to the palette"));
        add->setFixedSize(22, 22);
        connect(add, &QToolButton::clicked, this, [this, type] {
            const QColor c = QColorDialog::getColor(QColor(dn::voxelEditState().colour.Red(), dn::voxelEditState().colour.Green(),
                                                           dn::voxelEditState().colour.Blue()),
                                                    this, qtr("Block colour"));
            if (c.isValid()) type(QStringLiteral("AddColor=%1").arg(c.name()));
        });
        swatches->addWidget(add, n / columns, n % columns);
        swatches->setColumnStretch(columns, 1);  // packed to the left at any panel width
        current->setText(qtr("Current colour %1 · %2 blocks").arg(hexOf(s.colour)).arg(qulonglong(s.blocks)));
        const QSignalBlocker b1(cell), b2(grid), b3(gap);
        if (!cell->hasFocus()) cell->setValue(s.cellSize);
        cell->setEnabled(!s.cellSizeFixed);
        if (!grid->hasFocus()) grid->setValue(s.gridSize);
        if (!gap->hasFocus()) gap->setValue(s.gap);
    };
    m_voxelPanel = panel;
    m_panels->addWidget(panel);
}

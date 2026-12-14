// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of SDFEdit (docs/commands/sdf.md, batch 23): the SDF panel in the right-hand panel stack while it
// runs, and the gumball on the chosen part. Like the Voxel and Sculpt panels, the panel only types SDFEdit's options
// (Part=, Add=, Op=, Blend=, SizeX= ...), so the command line and the panel always agree; sliders type them with a
// leading "~" while they move (shown coarsely, not recorded) and once more without it when let go (one undo step). The
// gumball's drags type "~Transform=" while moving and "Transform=" at the end, in the model's coordinates.
#include "MainWindow.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Language.h"
#include "SdfRegionOptionsPanel.h"  // card SDFR-2
#include "ViewportWidget.h"
#include "core/Sdf.h"

namespace {

bool sdfEditing(const dn::CommandRunner& run) { return run.active() && dn::sdfEditState().active; }

QString numText(double v) { return QString::number(v, 'g', 10); }

// 修正 2026-11-19 (user: the SDF panel is too wide): number boxes as narrow as their numbers need (no arrows; the
// range of ±1e6 with 3 decimals made each one about 120 points wide), so the panel fits the panel column.
template <class Box> Box* compact(Box* b, int width = 64)
{
    b->setButtonSymbols(QAbstractSpinBox::NoButtons);
    b->setFixedWidth(width);
    return b;
}

// The words shown for the English names (the names themselves are typed as they are).
QString shapeLabel(dn::SdfShape s)
{
    switch (s) {
    case dn::SdfShape::Group: return qtr("Group");
    case dn::SdfShape::Sphere: return qtr("Sphere");
    case dn::SdfShape::Box: return qtr("Box");
    case dn::SdfShape::Cylinder: return qtr("Cylinder");
    case dn::SdfShape::Capsule: return qtr("Capsule");
    case dn::SdfShape::Cone: return qtr("Cone");
    case dn::SdfShape::Torus: return qtr("Torus");
    case dn::SdfShape::Plane: return qtr("Plane");
    case dn::SdfShape::Extrude: return qtr("Extrude");
    case dn::SdfShape::Revolve: return qtr("Revolve");
    case dn::SdfShape::Field: return qtr("Field");
    }
    return QString();
}

QString opLabel(dn::SdfOp o)
{
    switch (o) {
    case dn::SdfOp::Union: return qtr("Union");
    case dn::SdfOp::Subtract: return qtr("Subtract");
    case dn::SdfOp::Intersect: return qtr("Intersect");
    case dn::SdfOp::Push: return qtr("Push");
    case dn::SdfOp::Emboss: return qtr("Emboss");
    case dn::SdfOp::Deboss: return qtr("Deboss");
    }
    return QString();
}

QString modLabel(dn::SdfModKind m)
{
    switch (m) {
    case dn::SdfModKind::Round: return qtr("Round");
    case dn::SdfModKind::Shell: return qtr("Shell");
    case dn::SdfModKind::Twist: return qtr("Twist");
    case dn::SdfModKind::Bend: return qtr("Bend");
    case dn::SdfModKind::Taper: return qtr("Taper");
    case dn::SdfModKind::Repeat: return qtr("Repeat");
    case dn::SdfModKind::RadialRepeat: return qtr("Radial repeat");
    case dn::SdfModKind::Mirror: return qtr("Mirror");
    case dn::SdfModKind::Noise: return qtr("Noise");
    }
    return QString();
}

// A slider with a number box: the slider types "~<option>" while it moves and "<option>" when let go; the box types it
// when edited. `scale`: the slider's whole range in model units.
struct SliderRow {
    QSlider* slider = nullptr;
    QDoubleSpinBox* box = nullptr;
    double range = 1;
    double lo = 0;
    void set(double v, double r, double from = 0)
    {
        // 修正 2026-11-19 (user: Blend sprang back): while the slider is held its range stays as it was, else the range
        // (worked out from the object's size, which the blend itself changes) moved under the cursor and the value
        // jumped.
        if (!slider->isSliderDown()) range = std::max(r, 1e-9), lo = from;
        const QSignalBlocker b1(slider), b2(box);
        if (!slider->isSliderDown()) slider->setValue(int(std::lround((v - lo) / range * 1000)));
        if (!box->hasFocus()) box->setValue(v);
    }
    double value() const { return lo + slider->value() / 1000.0 * range; }
};

}  // namespace

bool MainWindow::sdfGumball()
{
    if (!sdfEditing(m_runner) || !dn::sdfEditState().frame) return false;
    const ON_Plane f = *dn::sdfEditState().frame;
    for (auto* v : m_viewports)
        if (!v->gumballDragging()) v->setGumball(f.origin, false, f);
    return true;
}

bool MainWindow::sdfGumballDrag(const dn::GumballDrag& d, int phase)
{
    if (!sdfEditing(m_runner)) return false;
    for (auto* v : m_viewports) v->setLiveDrag({});
    if (!d.ok || phase > 1) {
        if (phase > 1) m_runner.input(dn::Input::typed("~Transform=1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1"));
        return true;
    }
    QStringList v;
    for (int i = 0; i < 16; ++i) v << QString::number(d.xf.m_xform[i / 4][i % 4], 'g', 17);
    const QString text = (phase == 0 ? QStringLiteral("~Transform=") : QStringLiteral("Transform=")) + v.join(QLatin1Char(','));
    m_runner.input(dn::Input::typed(text.toStdString()));
    if (phase == 1) sdfGumball();
    return true;
}

// Card SDFR-2: why the panel should show now ("" none): SDFEdit editing, another SDF command running, or (no command) an
// SDF object selected. A new reason brings the panel forward; the same one again does not (the person may have gone to
// another panel meanwhile).
QString MainWindow::sdfPanelReason() const
{
    if (sdfEditing(m_runner)) return QStringLiteral("edit");
    if (m_runner.active()) {
        const QString name = QString::fromStdString(m_runner.runningName());
        return name.startsWith(QLatin1String("SDF"), Qt::CaseInsensitive) ? QStringLiteral("cmd:") + name : QString();
    }
    for (dn::ObjectId id : m_doc.selected())
        if (const dn::Object* o = m_doc.find(id); o && o->geometry && dn::isSdf(*o->geometry)) return QStringLiteral("sel:%1").arg(qulonglong(id));
    return QString();
}

void MainWindow::updateSdfPanel()
{
    if (!m_panels) return;
    const QString reason = sdfPanelReason();
    const QString before = m_sdfPanelReason;
    m_sdfPanelReason = reason;
    if (reason.isEmpty()) {
        if (m_sdfPanel && m_panels->currentWidget() == m_sdfPanel) showPanel(m_sdfPanelBefore);
        return;
    }
    if (!m_sdfPanel) buildSdfPanel();
    if (reason != before && m_panels->currentWidget() != m_sdfPanel) {
        m_sdfPanelBefore = std::max(0, m_panels->currentIndex());
        m_panels->setCurrentWidget(m_sdfPanel);
    }
    if (m_sdfSectionsRefresh) m_sdfSectionsRefresh();
    if (sdfEditing(m_runner) && m_sdfRefresh) m_sdfRefresh();
}

void MainWindow::buildSdfPanel()
{
    auto* scroll = new QScrollArea(m_panels);
    scroll->setObjectName(QStringLiteral("sdfPanel"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* panel = new QWidget(scroll);
    scroll->setWidget(panel);
    auto* outerBox = new QVBoxLayout(panel);
    outerBox->setContentsMargins(8, 8, 8, 8);
    outerBox->setSpacing(6);
    auto* title = new QLabel(qtr("SDF"), panel);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    outerBox->addWidget(title);
    buildSdfPanelSections(panel, outerBox);  // card SDFR-2: the selected object, SDFRegion's options
    // SDFEdit's controls (shown while it edits).
    auto* editHost = new QWidget(panel);
    editHost->setObjectName(QStringLiteral("sdfEditSection"));
    outerBox->addWidget(editHost, 1);
    outerBox->addStretch(1);  // card SDFR-2: with SDFEdit's controls hidden, the sections stay packed at the top
    auto* box = new QVBoxLayout(editHost);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(6);

    // Every change is typed into SDFEdit (no history line for each slider step).
    auto type = [this](const QString& text) {
        if (!sdfEditing(m_runner)) return;
        m_runner.input(dn::Input::typed(text.toStdString()));
        replayHover();
    };

    // ---- the parts
    auto* tree = new QTreeWidget(panel);
    tree->setObjectName(QStringLiteral("sdfTree"));
    tree->setColumnCount(2);
    tree->setHeaderLabels({qtr("Part"), qtr("Operation")});
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);           // the names take the room
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree->setMinimumHeight(140);
    tree->setRootIsDecorated(true);
    box->addWidget(tree);
    connect(tree, &QTreeWidget::itemClicked, this, [type](QTreeWidgetItem* it) {
        const QString path = it->data(0, Qt::UserRole).toString();
        type(QStringLiteral("Part=%1").arg(path.isEmpty() ? QStringLiteral("Root") : path));
    });

    auto* rowButtons = new QGridLayout;
    rowButtons->setSpacing(3);
    auto* add = new QToolButton(panel);
    add->setObjectName(QStringLiteral("sdfAdd"));
    add->setText(qtr("Add"));
    add->setToolTip(qtr("Add a part next to the chosen one"));
    add->setPopupMode(QToolButton::InstantPopup);
    add->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* addMenu = new QMenu(add);
    for (dn::SdfShape s : {dn::SdfShape::Sphere, dn::SdfShape::Box, dn::SdfShape::Cylinder, dn::SdfShape::Capsule, dn::SdfShape::Cone,
                           dn::SdfShape::Torus, dn::SdfShape::Plane}) {
        const QString name = QString::fromLatin1(dn::sdfShapeName(s));
        addMenu->addAction(shapeLabel(s), this, [type, name] { type(QStringLiteral("Add=%1").arg(name)); });
    }
    addMenu->addSeparator();
    addMenu->addAction(qtr("Extrude or revolve curves..."), this, [this] {
        if (!sdfEditing(m_runner)) return;
        const dn::ObjectId id = dn::sdfEditState().object;
        m_runner.input(dn::Input::enter());  // ends the edit with the object selected
        if (!m_runner.active() && id) {
            m_doc.setSelection({id});
            m_runner.start("SDFAdd", "Shape=Extrude");
            m_prompt->setFocus();
        }
    });
    add->setMenu(addMenu);
    rowButtons->addWidget(add, 0, 0);
    const std::pair<const char*, QString> actions[] = {{"Duplicate", qtr("Duplicate")}, {"Delete", qtr("Delete")},
                                                       {"Group", qtr("Group")},         {"Up", qtr("Up")},
                                                       {"Down", qtr("Down")},           {"Hide", qtr("Hide")}};
    int k = 1;
    for (const auto& [option, label] : actions) {
        auto* b = new QToolButton(panel);
        b->setObjectName(QStringLiteral("sdf%1").arg(QString::fromLatin1(option)));
        b->setText(label);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        const QString opt = QString::fromLatin1(option);
        connect(b, &QToolButton::clicked, this, [type, opt] { type(opt); });
        rowButtons->addWidget(b, k / 4, k % 4);
        ++k;
    }
    box->addLayout(rowButtons);

    // ---- the chosen part
    auto* partBox = new QWidget(panel);
    auto* form = new QGridLayout(partBox);
    form->setContentsMargins(0, 4, 0, 0);
    form->setSpacing(4);
    auto* partTitle = new QLabel(partBox);
    partTitle->setObjectName(QStringLiteral("sdfPartTitle"));
    partTitle->setWordWrap(true);
    form->addWidget(partTitle, 0, 0, 1, 3);
    auto* op = new QComboBox(partBox);
    op->setObjectName(QStringLiteral("sdfOp"));
    for (int i = 0; i <= int(dn::SdfOp::Deboss); ++i) op->addItem(opLabel(dn::SdfOp(i)), QString::fromLatin1(dn::sdfOpName(dn::SdfOp(i))));
    op->setToolTip(qtr("How the part joins what comes before it in its group"));
    connect(op, qOverload<int>(&QComboBox::activated), this, [type, op](int i) { type(QStringLiteral("Op=%1").arg(op->itemData(i).toString())); });
    form->addWidget(new QLabel(qtr("Operation"), partBox), 1, 0);
    form->addWidget(op, 1, 1, 1, 2);

    auto sliderRow = [&](int row, const QString& label, const QString& option, const QString& tip, const char* objectName) {
        auto* s = new QSlider(Qt::Horizontal, partBox);
        s->setObjectName(QString::fromLatin1(objectName));
        s->setRange(0, 1000);
        s->setToolTip(tip);
        auto* b = compact(new QDoubleSpinBox(partBox));
        b->setObjectName(QString::fromLatin1(objectName) + QStringLiteral("Box"));
        b->setDecimals(3);
        b->setRange(-1e6, 1e6);
        b->setToolTip(tip);
        auto* r = new SliderRow{s, b};
        s->setPageStep(50);
        // Dragged: shown live; clicked on its track or moved by keys: the change made at once.
        connect(s, &QSlider::valueChanged, this, [type, r, option] {
            type(QStringLiteral("%1%2=%3").arg(r->slider->isSliderDown() ? QStringLiteral("~") : QString(), option, numText(r->value())));
        });
        connect(s, &QSlider::sliderReleased, this, [type, r, option] { type(QStringLiteral("%1=%2").arg(option, numText(r->value()))); });
        connect(b, &QDoubleSpinBox::editingFinished, this, [type, b, option] { type(QStringLiteral("%1=%2").arg(option, numText(b->value()))); });
        form->addWidget(new QLabel(label, partBox), row, 0);
        form->addWidget(s, row, 1);
        form->addWidget(b, row, 2);
        connect(partBox, &QObject::destroyed, [r] { delete r; });
        return r;
    };
    SliderRow* blend = sliderRow(2, qtr("Blend"), QStringLiteral("Blend"), qtr("The smooth radius of the seam with what comes before (0: sharp)"),
                                 "sdfBlend");
    SliderRow* rounding = sliderRow(4, qtr("Rounding"), QStringLiteral("Rounding"), qtr("The corner or rim radius (box, cylinder, extrude)"),
                                    "sdfRounding");
    SliderRow* depth = sliderRow(5, qtr("Depth"), QStringLiteral("Depth"), qtr("How high an emboss stands or how deep a deboss or push goes"),
                                 "sdfDepth");
    QDoubleSpinBox* sizes[3];
    const char* const sizeNames[] = {"SizeX", "SizeY", "SizeZ"};
    auto* sizeRow = new QHBoxLayout;
    for (int i = 0; i < 3; ++i) {
        sizes[i] = new QDoubleSpinBox(partBox);
        sizes[i]->setButtonSymbols(QAbstractSpinBox::NoButtons);
        sizes[i]->setMinimumWidth(40);
        sizes[i]->setObjectName(QStringLiteral("sdf%1").arg(QString::fromLatin1(sizeNames[i])));
        sizes[i]->setDecimals(3);
        sizes[i]->setRange(0, 1e6);
        const QString opt = QString::fromLatin1(sizeNames[i]);
        QDoubleSpinBox* sb = sizes[i];
        connect(sb, &QDoubleSpinBox::editingFinished, this, [type, sb, opt] { type(QStringLiteral("%1=%2").arg(opt, numText(sb->value()))); });
        sizeRow->addWidget(sb);
    }
    // The seam's shape (修正 2026-11-19): round, chamfer or stairs, and how many stairs.
    auto* style = new QComboBox(partBox);
    style->setObjectName(QStringLiteral("sdfBlendStyle"));
    style->addItem(qtr("Fillet"), QStringLiteral("Round"));  // the typed name stays Round
    style->addItem(qtr("Chamfer"), QStringLiteral("Chamfer"));
    style->addItem(qtr("Stairs"), QStringLiteral("Stairs"));
    style->setToolTip(qtr("The shape of the seam where the blend joins the part: a round fillet, a flat chamfer or stairs"));
    connect(style, qOverload<int>(&QComboBox::activated), this, [type, style](int i) { type(QStringLiteral("Style=%1").arg(style->itemData(i).toString())); });
    auto* steps = compact(new QSpinBox(partBox), 48);
    steps->setObjectName(QStringLiteral("sdfSteps"));
    steps->setRange(1, 64);
    steps->setToolTip(qtr("How many stairs"));
    connect(steps, &QSpinBox::editingFinished, this, [type, steps] { type(QStringLiteral("Steps=%1").arg(steps->value())); });
    form->addWidget(new QLabel(qtr("Seam"), partBox), 3, 0);  // right under Blend
    form->addWidget(style, 3, 1);
    form->addWidget(steps, 3, 2);
    auto* sizeLabel = new QLabel(qtr("Size"), partBox);
    sizeLabel->setToolTip(qtr("Sphere: radius. Box: sides. Cylinder: radius and height (Z). Capsule: radius and length (Z). "
                              "Cone: bottom and top radius, height. Torus: ring and tube radius."));
    form->addWidget(sizeLabel, 6, 0);
    form->addLayout(sizeRow, 6, 1, 1, 2);
    box->addWidget(partBox);

    // ---- modifiers (of the chosen part, or the whole object when the root is chosen)
    auto* modTitle = new QHBoxLayout;
    modTitle->addWidget(new QLabel(qtr("Modifiers"), panel));
    auto* addMod = new QToolButton(panel);
    addMod->setObjectName(QStringLiteral("sdfAddModifier"));
    addMod->setText(qtr("Add modifier"));
    addMod->setPopupMode(QToolButton::InstantPopup);
    auto* modMenu = new QMenu(addMod);
    for (int i = 0; i <= int(dn::SdfModKind::Noise); ++i) {
        const QString name = QString::fromLatin1(dn::sdfModName(dn::SdfModKind(i)));
        modMenu->addAction(modLabel(dn::SdfModKind(i)), this, [type, name] { type(QStringLiteral("Modifier=%1").arg(name)); });
    }
    addMod->setMenu(modMenu);
    modTitle->addStretch(1);
    modTitle->addWidget(addMod);
    box->addLayout(modTitle);
    auto* modHost = new QWidget(panel);
    auto* mods = new QGridLayout(modHost);
    mods->setContentsMargins(0, 0, 0, 0);
    mods->setSpacing(3);
    box->addWidget(modHost);

    // ---- the object
    auto* objRow = new QHBoxLayout;
    objRow->addWidget(new QLabel(qtr("Resolution"), panel));
    auto* res = compact(new QSpinBox(panel));
    res->setObjectName(QStringLiteral("sdfResolution"));
    res->setRange(8, 512);
    res->setToolTip(qtr("Grid cells along the longest side when meshing (finer: smoother, slower). While dragging a coarser grid is used."));
    connect(res, &QSpinBox::editingFinished, this, [type, res] { type(QStringLiteral("Resolution=%1").arg(res->value())); });
    objRow->addWidget(res);
    box->addLayout(objRow);
    auto* ends = new QHBoxLayout;
    auto* toMesh = new QPushButton(qtr("To Mesh..."), panel);
    toMesh->setObjectName(QStringLiteral("sdfToMesh"));
    toMesh->setIcon(QIcon(QStringLiteral(":/assets/icons/sdf.sdf_to_mesh.svg")));
    connect(toMesh, &QPushButton::clicked, this, [this, type] {
        type(QStringLiteral("ToMesh"));  // ends the edit with the object selected
        if (!m_runner.active() && !m_doc.selected().empty()) {
            m_runner.start("SDFToMesh", "");
            m_prompt->setFocus();
        }
    });
    auto* doneButton = new QPushButton(qtr("Done"), panel);
    doneButton->setObjectName(QStringLiteral("sdfDone"));
    connect(doneButton, &QPushButton::clicked, this, [type] { type(QStringLiteral("Done")); });
    ends->addWidget(toMesh);
    ends->addWidget(doneButton);
    box->addLayout(ends);
    auto* hint = new QLabel(qtr("Click a part in a viewport to choose it; drag the gumball to move, turn or scale it. Enter ends."), panel);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(hint);
    box->addStretch(1);

    m_sdfRefresh = [=, this] {
        const dn::SdfEditState& s = dn::sdfEditState();
        // The tree, made again when the parts changed (not while a slider moves: names and order stay).
        QStringList shape;
        for (const auto& [path, depthOf] : dn::sdfPaths(s.tree)) {
            const dn::SdfNode* n = dn::sdfAt(s.tree, path);
            shape << QString::fromStdString(dn::sdfPathText(path) + "|" + n->name + "|" + dn::sdfOpName(n->op) + (n->hidden ? "h" : ""));
        }
        const QString key = shape.join(QLatin1Char(';'));
        if (tree->property("sdfKey").toString() != key) {
            tree->setProperty("sdfKey", key);
            const QSignalBlocker b(tree);
            tree->clear();
            std::map<std::string, QTreeWidgetItem*> items;
            for (const auto& [path, depthOf] : dn::sdfPaths(s.tree)) {
                const dn::SdfNode* n = dn::sdfAt(s.tree, path);
                QTreeWidgetItem* it = nullptr;
                if (path.empty()) {
                    it = new QTreeWidgetItem(tree);
                    it->setText(0, qtr("Whole object"));
                } else {
                    QTreeWidgetItem* parent = items[dn::sdfPathText(dn::SdfPath(path.begin(), path.end() - 1))];
                    it = new QTreeWidgetItem(parent);
                    it->setText(0, QStringLiteral("%1 · %2").arg(QString::fromStdString(n->name), shapeLabel(n->shape)));
                    it->setText(1, path.back() == 0 ? qtr("first") : opLabel(n->op));
                    if (n->hidden) it->setForeground(0, QColor(150, 150, 150));
                }
                it->setData(0, Qt::UserRole, QString::fromStdString(dn::sdfPathText(path)));
                items[dn::sdfPathText(path)] = it;
            }
            tree->expandAll();
        }
        // The chosen one highlighted.
        const QString sel = QString::fromStdString(dn::sdfPathText(s.selected));
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == sel) {
                const QSignalBlocker b(tree);
                tree->setCurrentItem(*it);
            }
        const dn::SdfNode* n = dn::sdfAt(s.tree, s.selected);
        const bool part = n && !s.selected.empty();
        const ON_BoundingBox bb = dn::sdfBounds(s.tree);
        const double size = bb.IsValid() ? std::max(bb.Diagonal().Length(), 1e-6) : 1;
        partBox->setVisible(part);
        if (part) {
            partTitle->setText(QStringLiteral("<b>%1</b> · %2").arg(QString(QString::fromStdString(n->name)).toHtmlEscaped(), shapeLabel(n->shape)));
            {
                const QSignalBlocker b(op);
                op->setCurrentIndex(int(n->op));
            }
            blend->set(n->blend, std::max(size / 3, n->blend));
            {
                const QSignalBlocker b1(style), b2(steps);
                style->setCurrentIndex(int(n->blendStyle));
                if (!steps->hasFocus()) steps->setValue(n->steps);
                const bool seam = n->op == dn::SdfOp::Union || n->op == dn::SdfOp::Subtract || n->op == dn::SdfOp::Intersect;
                style->setEnabled(seam);
                steps->setEnabled(seam && n->blendStyle == dn::SdfBlendStyle::Stairs);
            }
            rounding->set(n->rounding, std::max(size / 6, n->rounding));
            depth->set(n->depth, std::max(size / 6, n->depth));
            const bool solid = !n->isGroup();
            rounding->slider->setEnabled(n->shape == dn::SdfShape::Box || n->shape == dn::SdfShape::Cylinder || n->shape == dn::SdfShape::Extrude);
            rounding->box->setEnabled(rounding->slider->isEnabled());
            depth->slider->setEnabled(n->op == dn::SdfOp::Emboss || n->op == dn::SdfOp::Deboss || n->op == dn::SdfOp::Push);
            depth->box->setEnabled(depth->slider->isEnabled());
            for (int i = 0; i < 3; ++i) {
                const QSignalBlocker b(sizes[i]);
                sizes[i]->setEnabled(solid && n->shape != dn::SdfShape::Plane && n->shape != dn::SdfShape::Field &&
                                     n->shape != dn::SdfShape::Revolve && (n->shape != dn::SdfShape::Extrude || i == 2));
                if (!sizes[i]->hasFocus()) sizes[i]->setValue(n->size[i]);
            }
        }
        // Modifier rows, made again each time (few).
        const dn::SdfNode* target = n ? n : &s.tree.root;
        const QString modKey = [&] {
            QString k = sel + QLatin1Char(':');
            for (const auto& m : target->mods)
                k += QStringLiteral("%1/%2/%3/%4/%5,").arg(int(m.kind)).arg(m.a).arg(m.b).arg(m.count).arg(m.axis);
            return k;
        }();
        // Made again when a modifier or one of its values changed, but never under a slider being dragged.
        bool dragging = false;
        for (QSlider* sl : modHost->findChildren<QSlider*>()) dragging = dragging || sl->isSliderDown();
        const bool rebuild = !dragging && modHost->property("sdfKey").toString() != modKey;
        if (rebuild) {
            modHost->setProperty("sdfKey", modKey);
            while (QLayoutItem* it = mods->takeAt(0)) {
                if (it->widget()) it->widget()->deleteLater();
                delete it;
            }
            int row = 0;
            for (size_t i = 0; i < target->mods.size(); ++i) {
                const dn::SdfModifier& m = target->mods[i];
                const int idx = int(i);
                mods->addWidget(new QLabel(modLabel(m.kind), modHost), row, 0);
                const bool counted = m.kind == dn::SdfModKind::RadialRepeat;
                const bool axisOnly = m.kind == dn::SdfModKind::Mirror;
                if (axisOnly || m.kind == dn::SdfModKind::Repeat) {
                    auto* axis = new QComboBox(modHost);
                    axis->setObjectName(QStringLiteral("sdfModAxis%1").arg(idx));
                    axis->addItems({QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});  // i18n: as is
                    axis->setCurrentIndex(std::clamp(m.axis, 0, 2));
                    connect(axis, qOverload<int>(&QComboBox::activated), this, [type, idx](int a) {
                        type(QStringLiteral("ModAxis=%1,%2").arg(idx).arg(QString(QChar('x' + a))));
                    });
                    mods->addWidget(axis, row, axisOnly ? 1 : 3);
                }
                if (!axisOnly) {
                    // The main amount: a slider (live) and a box; a count for radial repeat.
                    auto* sl = new QSlider(Qt::Horizontal, modHost);
                    sl->setObjectName(QStringLiteral("sdfModSlider%1").arg(idx));
                    auto* sb = compact(new QDoubleSpinBox(modHost));
                    sb->setObjectName(QStringLiteral("sdfModValue%1").arg(idx));
                    sb->setDecimals(counted ? 0 : 3);
                    double lo = 0, hi = 1, v = m.a;
                    switch (m.kind) {
                    case dn::SdfModKind::Twist:
                    case dn::SdfModKind::Bend: hi = 720 / size, lo = -hi; break;
                    case dn::SdfModKind::Taper: hi = 4 / size, lo = -hi; break;
                    case dn::SdfModKind::Repeat: hi = size, lo = -size; break;
                    case dn::SdfModKind::RadialRepeat: lo = 1, hi = 24, v = m.count; break;
                    case dn::SdfModKind::Noise: hi = size / 10; break;
                    default: hi = size / 6; break;
                    }
                    lo = std::min(lo, v), hi = std::max(hi, v);
                    sb->setRange(-1e6, 1e6);
                    sb->setValue(v);
                    sl->setRange(0, 1000);
                    sl->setValue(int(std::lround((v - lo) / std::max(hi - lo, 1e-12) * 1000)));
                    const QString opt = counted ? QStringLiteral("ModCount") : QStringLiteral("ModA");
                    sl->setPageStep(50);
                    connect(sl, &QSlider::valueChanged, this, [type, sl, lo, hi, idx, opt] {
                        type(QStringLiteral("%1%2=%3,%4")
                                 .arg(sl->isSliderDown() ? QStringLiteral("~") : QString(), opt)
                                 .arg(idx)
                                 .arg(numText(lo + sl->value() / 1000.0 * (hi - lo))));
                    });
                    connect(sl, &QSlider::sliderReleased, this, [type, sl, lo, hi, idx, opt] {
                        type(QStringLiteral("%1=%2,%3").arg(opt).arg(idx).arg(numText(lo + sl->value() / 1000.0 * (hi - lo))));
                    });
                    connect(sb, &QDoubleSpinBox::editingFinished, this,
                            [type, sb, idx, opt] { type(QStringLiteral("%1=%2,%3").arg(opt).arg(idx).arg(numText(sb->value()))); });
                    mods->addWidget(sl, row, 1);
                    mods->addWidget(sb, row, 2);
                }
                auto* rm = new QToolButton(modHost);
                rm->setObjectName(QStringLiteral("sdfRemoveModifier%1").arg(idx));
                rm->setText(QStringLiteral("×"));  // i18n: as is
                rm->setToolTip(qtr("Remove this modifier"));
                connect(rm, &QToolButton::clicked, this, [type, idx] { type(QStringLiteral("RemoveMod=%1").arg(idx)); });
                mods->addWidget(rm, row, 4);
                ++row;
                // A second number: Repeat's count, Noise's size.
                if (m.kind == dn::SdfModKind::Repeat || m.kind == dn::SdfModKind::Noise) {
                    auto* sb2 = compact(new QDoubleSpinBox(modHost));
                    sb2->setObjectName(QStringLiteral("sdfModSecond%1").arg(idx));
                    const bool count = m.kind == dn::SdfModKind::Repeat;
                    sb2->setDecimals(count ? 0 : 3);
                    sb2->setRange(count ? 1 : 0.001, 1e6);
                    sb2->setValue(count ? m.count : m.b);
                    const QString opt = count ? QStringLiteral("ModCount") : QStringLiteral("ModB");
                    connect(sb2, &QDoubleSpinBox::editingFinished, this,
                            [type, sb2, idx, opt] { type(QStringLiteral("%1=%2,%3").arg(opt).arg(idx).arg(numText(sb2->value()))); });
                    mods->addWidget(new QLabel(count ? qtr("Count") : qtr("Size"), modHost), row, 0);
                    mods->addWidget(sb2, row, 2);
                    ++row;
                }
            }
            if (target->mods.empty()) mods->addWidget(new QLabel(qtr("None"), modHost), 0, 0);
        }
        const QSignalBlocker b(res);
        if (!res->hasFocus()) res->setValue(s.tree.resolution);
    };
    m_sdfPanel = scroll;
    m_panels->addWidget(scroll);
}

// ---- Card SDFR-2 (docs/commands/batch54_plan.md, "SDFR-2 完成"): the panel's other sections --------------------------------
// The selected SDF object (no command running) with the commands that work on it; SDFRegion's options while it runs
// (SdfRegionOptionsPanel, self-contained: it types into the command and reads its prompt back); while another SDF command
// runs, a line saying so. SDFEdit's own controls (`sdfEditSection`) show only while it edits.
void MainWindow::buildSdfPanelSections(QWidget* panel, QVBoxLayout* box)
{
    auto* idle = new QWidget(panel);
    idle->setObjectName(QStringLiteral("sdfObjectSection"));
    auto* iv = new QVBoxLayout(idle);
    iv->setContentsMargins(0, 0, 0, 0);
    iv->setSpacing(4);
    auto* summary = new QLabel(idle);
    summary->setObjectName(QStringLiteral("sdfObjectSummary"));
    summary->setWordWrap(true);
    iv->addWidget(summary);
    auto* buttons = new QGridLayout;
    buttons->setSpacing(3);
    struct Action {
        const char* command;
        const char* icon;
        QString label, tip;
    };
    const Action actions[] = {
        {"SDFEdit", "sdf.sdf_edit", qtr("Edit parts"), qtr("Edit the SDF object's parts (SDFEdit)")},
        {"SDFAdd", "sdf.sdf_add", qtr("Add a part"), qtr("Add a part to the SDF object (SDFAdd)")},
        {"SDFRegion", "sdf.sdf_region", qtr("Work into objects"),
         qtr("Work the SDF shape into other objects: union, subtract or intersect, blended (SDFRegion)")},
        {"SDFToMesh", "sdf.sdf_to_mesh", qtr("To Mesh"), qtr("Turn the SDF object into a mesh (SDFToMesh)")},
    };
    std::vector<QPushButton*> starters;
    int k = 0;
    for (const Action& a : actions) {
        auto* b = new QPushButton(QIcon(QStringLiteral(":/assets/icons/%1.svg").arg(QString::fromLatin1(a.icon))), a.label, idle);
        b->setObjectName(QStringLiteral("sdfStart%1").arg(QString::fromLatin1(a.command)));
        b->setToolTip(a.tip);
        const std::string command = a.command;
        connect(b, &QPushButton::clicked, this, [this, command] {
            if (m_runner.active()) return;
            m_runner.start(command, "");
            if (m_prompt) m_prompt->setFocus();
        });
        buttons->addWidget(b, k / 2, k % 2);
        starters.push_back(b);
        ++k;
    }
    iv->addLayout(buttons);
    box->addWidget(idle);

    auto typeRegion = [this](const QString& text) {
        if (m_runner.runningName() != "SDFRegion") return;
        m_runner.input(dn::Input::typed(text.toStdString()));
        replayHover();
    };
    auto* region = new SdfRegionOptionsPanel(
        typeRegion,
        [this] {
            if (m_runner.runningName() == "SDFRegion") m_runner.input(dn::Input::enter());
        },
        [this] {
            if (m_runner.runningName() == "SDFRegion") m_runner.input(dn::Input::escape());
        },
        panel);
    region->setVisible(false);
    box->addWidget(region);

    m_sdfSectionsRefresh = [this, idle, summary, starters, region] {
        const QString reason = m_sdfPanelReason;
        const bool editing = reason == QLatin1String("edit");
        const bool regionRuns = reason == QLatin1String("cmd:SDFRegion");
        if (auto* edit = m_sdfPanel ? m_sdfPanel->findChild<QWidget*>(QStringLiteral("sdfEditSection")) : nullptr) edit->setVisible(editing);
        region->setVisible(regionRuns);
        idle->setVisible(!editing && !regionRuns);
        if (regionRuns) {
            if (!m_runner.askingValue()) region->refresh(m_runner.prompt().options);
            const std::string readout = m_runner.preview(ON_3dPoint::UnsetPoint).readout;
            region->setStatus(QString::fromStdString(m_runner.prompt().text) +
                              (readout.empty() ? QString() : QStringLiteral("\n") + QString::fromStdString(readout)));
            return;
        }
        if (editing) return;
        const bool running = m_runner.active();
        for (QPushButton* b : starters) b->setEnabled(!running);
        if (running) {
            summary->setText(qtr("%1 is running: %2", QString::fromStdString(m_runner.runningName()), QString::fromStdString(m_runner.prompt().text)));
            return;
        }
        QStringList lines;
        for (dn::ObjectId id : m_doc.selected()) {
            const dn::Object* o = m_doc.find(id);
            const auto sdf = o && o->geometry ? dn::sdfOf(*o->geometry) : std::nullopt;
            if (!sdf) continue;
            const int parts = std::max(0, int(dn::sdfPaths(sdf->tree).size()) - 1);
            const QString name = o->name.empty() ? qtr("SDF object %1", qulonglong(id)) : QString::fromStdString(o->name);
            lines << qtr("<b>%1</b> · %2 part(s)", name.toHtmlEscaped(), parts);
        }
        summary->setText(lines.join(QStringLiteral("<br>")));
    };
}

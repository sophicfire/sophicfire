// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDPanel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QFontMetrics>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Language.h"
#include "core/Gumball.h"

namespace {

QPushButton* small(const QString& text, const QString& name, const QString& tip, QWidget* parent, bool checkable = false)
{
    auto* b = new QPushButton(text, parent);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setFocusPolicy(Qt::NoFocus);  // the single keys keep working after a click here
    // The panel is narrow: the buttons share its width (Ignored), in a font a size smaller than the panel's so their text
    // fits (2026-12-01, the user: some labels were cut short: "Individual", "Vertical", "Clear Esc", the top of
    // "Move G"); never lower than their text.
    b->setStyleSheet(QStringLiteral("QPushButton { padding: 2px 1px; font-size: 11px; } QPushButton:checked { background: #ffd54a; font-weight: bold; }"));
    QFont f = b->font();
    f.setPixelSize(11);
    f.setBold(true);
    b->setMinimumWidth(0);
    b->setMinimumHeight(QFontMetrics(f).height() + 8);
    b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    return b;
}

// A group box with buttons laid out `columns` to a row.
QGroupBox* group(const QString& title, QWidget* parent, QGridLayout*& grid)
{
    auto* g = new QGroupBox(title, parent);
    grid = new QGridLayout(g);
    grid->setContentsMargins(6, 8, 6, 6);  // room under the title, and between rows, so a checked button's frame
    grid->setHorizontalSpacing(4);         // never runs into the one above it (2026-12-01)
    grid->setVerticalSpacing(6);
    return g;
}

void place(QGridLayout* grid, const std::vector<QWidget*>& widgets, int columns, int row0 = 0)
{
    for (size_t i = 0; i < widgets.size(); ++i) grid->addWidget(widgets[i], row0 + int(i) / columns, int(i) % columns);
}

int nextRow(QGridLayout* grid) { return grid->rowCount(); }

std::string remembered(const char* command, const char* option, const char* fallback)
{
    const std::string v = dn::rememberedOption(command, option);
    return v.empty() ? fallback : v;
}

}  // namespace

SubDPanel::SubDPanel(Hooks hooks, QWidget* parent) : QWidget(parent), m_hooks(std::move(hooks))
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* title = new QLabel(QStringLiteral("  SubD"), this);
    title->setStyleSheet(QStringLiteral("font-weight: bold; padding: 4px 0;"));
    outer->addWidget(title);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget(scroll);
    auto* v = new QVBoxLayout(body);
    v->setContentsMargins(4, 0, 4, 4);
    v->setSpacing(6);
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);

    QGridLayout* grid = nullptr;
    // ---- modes
    {
        QGroupBox* g = group(qtr("Modes"), body, grid);
        m_modes = new QButtonGroup(this);
        const QString names[] = {qtr("Object 0"), qtr("Vertex 1"), qtr("Edge 2"), qtr("Face 3")};
        const char* commands[] = {"SubDModeObject", "SubDModeVertex", "SubDModeEdge", "SubDModeFace"};
        std::vector<QWidget*> row;
        for (int i = 0; i < 4; ++i) {
            auto* b = small(names[i], QString::fromLatin1(commands[i]),
                            qtr("%1 (key %2)", QString::fromLatin1(commands[i]), i), body, true);
            m_modes->addButton(b, i);
            row.push_back(b);
            const QString c = QString::fromLatin1(commands[i]);
            connect(b, &QPushButton::clicked, this, [this, c] { run(c); });
        }
        place(grid, row, 4);
        m_box = small(qtr("Box B"), QStringLiteral("BoxMode"), qtr("When on, a drag always draws a box"), body, true);
        connect(m_box, &QAbstractButton::toggled, this, [this](bool on) {
            if (!m_refreshing && m_hooks.setBoxMode) m_hooks.setBoxMode(on);
        });
        auto* none = small(qtr("Clear Esc"), QStringLiteral("SelNone"), QStringLiteral("SelNone"), body);
        connect(none, &QPushButton::clicked, this, [this] { run(QStringLiteral("SelNone")); });
        place(grid, {m_box, none}, 2, nextRow(grid));
        v->addWidget(g);
    }
    // ---- transform
    {
        QGroupBox* g = group(qtr("Transform"), body, grid);
        m_handles = new QButtonGroup(this);
        m_handles->setExclusive(false);
        const QString names[] = {qtr("Move G"), qtr("Rotate R"), qtr("Scale S")};
        const unsigned bits[] = {dn::GumballMoveHandles, dn::GumballRotateHandles, dn::GumballScaleHandles};
        std::vector<QWidget*> row;
        for (int i = 0; i < 3; ++i) {
            auto* b = small(names[i], QStringLiteral("Handles%1").arg(i), qtr("Gumball shows only this kind of handle (click again to show all)"), body, true);
            m_handles->addButton(b, int(bits[i]));
            row.push_back(b);
            const unsigned bit = bits[i];
            connect(b, &QPushButton::clicked, this, [this, bit] {
                if (!m_hooks.setHandles || !m_hooks.handles) return;
                m_hooks.setHandles(m_hooks.handles() == bit ? unsigned(dn::GumballAllHandles) : bit);
                refresh();
            });
        }
        place(grid, row, 3);
        m_axes = new QButtonGroup(this);
        auto* local = small(qtr("Local"), QStringLiteral("AxesLocal"), qtr("Gumball along the object (or the picked faces, edges)"), body, true);
        auto* world = small(qtr("World"), QStringLiteral("AxesWorld"), qtr("Gumball along world coordinates"), body, true);
        m_axes->addButton(local, 0);
        m_axes->addButton(world, 1);
        connect(m_axes, &QButtonGroup::idClicked, this, [this](int id) {
            if (m_hooks.setWorldAxes) m_hooks.setWorldAxes(id == 1);
        });
        auto* origin = small(qtr("To origin O"), QStringLiteral("ToOrigin"), qtr("Move the selection to the origin (bounding box centre)"), body);
        connect(origin, &QPushButton::clicked, this, [this] {
            if (m_hooks.toOrigin) m_hooks.toOrigin(false);
        });
        place(grid, {local, world, origin}, 3, nextRow(grid));
        m_snap = new QButtonGroup(this);
        const QString snaps[] = {qtr("Free rotate"), qtr("Snap 15°"), qtr("Ortho 90°")};
        const int degrees[] = {0, 15, 90};
        row.clear();
        for (int i = 0; i < 3; ++i) {
            auto* b = small(snaps[i], QStringLiteral("Snap%1").arg(degrees[i]), qtr("Gumball rotation snap"), body, true);
            m_snap->addButton(b, degrees[i]);
            row.push_back(b);
        }
        connect(m_snap, &QButtonGroup::idClicked, this, [this](int deg) {
            if (m_hooks.setRotateSnap) m_hooks.setRotateSnap(deg);
        });
        place(grid, row, 3, nextRow(grid));
        auto* focus = small(qtr("Focus F"), QStringLiteral("ZoomSelected"), qtr("Zoom to the selection (nothing selected: everything)"), body);
        connect(focus, &QPushButton::clicked, this, [this] {
            if (m_hooks.zoomSelected) m_hooks.zoomSelected();
        });
        place(grid, {focus}, 3, nextRow(grid));
        v->addWidget(g);
    }
    // ---- symmetry (Symmetry and SubDMirrorCopy: docs/commands/subd_symmetry_edit.md)
    {
        QGroupBox* g = group(qtr("Symmetry"), body, grid);
        m_symmetry = new QButtonGroup(this);
        const char* axes[] = {"Off", "X", "Y", "Z"};
        const QString names[] = {qtr("Off"), QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
        std::vector<QWidget*> row;
        for (int i = 0; i < 4; ++i) {
            auto* b = small(names[i], QStringLiteral("Symmetry%1").arg(QString::fromLatin1(axes[i])),
                            QStringLiteral("Symmetry Axis=%1").arg(QString::fromLatin1(axes[i])), body, true);
            m_symmetry->addButton(b, i);
            row.push_back(b);
            const QString axis = QString::fromLatin1(axes[i]);
            connect(b, &QPushButton::clicked, this, [this, axis] {
                dn::rememberOption("Symmetry", "Axis", axis.toStdString());
                run(QStringLiteral("Symmetry"), QStringLiteral("Axis=%1").arg(axis));
            });
        }
        place(grid, row, 4);
        m_frame = new QButtonGroup(this);
        auto* fw = small(QStringLiteral("World"), QStringLiteral("FrameWorld"), qtr("Mirror plane through the world origin"), body, true);
        auto* fl = small(QStringLiteral("Local"), QStringLiteral("FrameLocal"), qtr("Mirror plane through the object's centre, along the object"), body, true);
        m_frame->addButton(fw, 0);
        m_frame->addButton(fl, 1);
        connect(m_frame, &QButtonGroup::idClicked, this, [](int id) {
            dn::rememberOption("Symmetry", "Frame", id == 1 ? "Local" : "World");
            dn::rememberOption("SubDMirrorCopy", "Frame", id == 1 ? "Local" : "World");
        });
        place(grid, {fw, fl}, 2, nextRow(grid));
        row.clear();
        for (const char* axis : {"X", "Y", "Z"}) {
            const QString a = QString::fromLatin1(axis);
            auto* b = small(qtr("Copy %1", a), QStringLiteral("MirrorCopy%1").arg(a), QStringLiteral("SubDMirrorCopy Axis=%1").arg(a), body);
            connect(b, &QPushButton::clicked, this, [this, a] {
                dn::rememberOption("SubDMirrorCopy", "Axis", a.toStdString());
                run(QStringLiteral("SubDMirrorCopy"), QStringLiteral("Axis=%1").arg(a));
            });
            row.push_back(b);
        }
        place(grid, row, 3, nextRow(grid));
        v->addWidget(g);
    }
    // ---- operations
    {
        QGroupBox* g = group(qtr("Operations"), body, grid);
        struct Op {
            QString text;
            const char* name;
            const char* command;
            const char* args;
        };
        const Op ops[] = {{qtr("Extrude faces E"), "ExtrudeFaces", "ExtrudeSubD", ""}, {qtr("Extrude edges ⇧E"), "ExtrudeEdges", "ExtrudeSubD", ""},
                          {qtr("Inset I"), "Inset", "Inset", ""},
                          {qtr("Split C"), "Split", "SubDSplit", ""},            {qtr("Loop cut L"), "LoopCut", "SubDLoopCut", ""},
                          {QStringLiteral("Stitch"), "Stitch", "Stitch", ""},              {QStringLiteral("Bridge"), "Bridge", "Bridge", ""},
                          {qtr("Cap P"), "Cap", "SubDCap", ""},                {qtr("Delete X"), "Delete", "Delete", ""},
                          {qtr("Knife K"), "Knife", "Knife", ""}};  // docs/commands/knife.md
        std::vector<QWidget*> row;
        for (const Op& op : ops) {
            auto* b = small(op.text, QString::fromLatin1(op.name), QString::fromLatin1(op.command), body);
            const QString c = QString::fromLatin1(op.command);
            const bool cut = c == u"SubDSplit" || c == u"SubDLoopCut";
            connect(b, &QPushButton::clicked, this, [this, c, cut] {
                // The cut's direction as the panel shows it (Direction, remembered with SubDSplit and SubDLoopCut).
                run(c, cut ? QStringLiteral("Direction=%1").arg(QString::fromStdString(remembered("SubDSplit", "Direction", "Auto"))) : QString());
            });
            row.push_back(b);
        }
        place(grid, row, 2);
        // Card MTOOLS (docs/commands/model_tools.md): the picked points (or a loop of edges) put on a shape, and a picked
        // point's corner rounded with segments.
        {
            auto* alignTag = new QLabel(qtr("Align points to"), body);
            grid->addWidget(alignTag, nextRow(grid), 0, 1, 2);
            std::vector<QWidget*> shapes;
            const std::pair<QString, const char*> targets[] = {{qtr("Circle"), "Circle"}, {qtr("Ellipse"), "Ellipse"}, {qtr("Hexagon"), "Polygon"},
                                                               {qtr("Wave"), "Wave"},     {qtr("Zigzag"), "ZigZag"},   {qtr("Line"), "Line"}};
            for (const auto& [text, target] : targets) {
                const QString t = QString::fromLatin1(target);
                auto* b = small(text, QStringLiteral("Align%1").arg(t), QStringLiteral("AlignVertices Target=%1").arg(t), body);
                connect(b, &QPushButton::clicked, this, [this, t] {
                    run(QStringLiteral("AlignVertices"), QStringLiteral("Target=%1").arg(t) + (t == u"Polygon" ? QStringLiteral(" Sides=6") : QString()));
                });
                shapes.push_back(b);
            }
            place(grid, shapes, 3, nextRow(grid));
            auto* round = small(qtr("Round corner"), QStringLiteral("BevelVertexRound"), qtr("Bevel Segments=3: the picked points' corners rounded"), body);
            connect(round, &QPushButton::clicked, this, [this] { run(QStringLiteral("Bevel"), QStringLiteral("Segments=3")); });
            place(grid, {round}, 2, nextRow(grid));
        }
        auto* tag = new QLabel(qtr("Extrude"), body);
        m_extrude = new QButtonGroup(this);
        auto* region = small(qtr("Region"), QStringLiteral("ExtrudeRegion"), qtr("ExtrudeSubD Mode=Region: connected faces extrude together"), body, true);
        auto* single = small(qtr("Individual"), QStringLiteral("ExtrudeIndividual"), qtr("ExtrudeSubD Mode=Individual: each face extrudes on its own"), body, true);
        m_extrude->addButton(region, 0);
        m_extrude->addButton(single, 1);
        connect(m_extrude, &QButtonGroup::idClicked, this, [](int id) {
            dn::rememberOption("ExtrudeSubD", "Mode", id == 1 ? "Individual" : "Region");
        });
        // The label on a line of its own, the buttons the panel's full width under it (2026-12-01, the user: the
        // buttons beside their label were too narrow and cut "Individual", "Vertical", "Horizontal" short).
        int r = nextRow(grid);
        grid->addWidget(tag, r, 0, 1, 2);
        auto* er = new QHBoxLayout;
        er->addWidget(region);
        er->addWidget(single);
        grid->addLayout(er, nextRow(grid), 0, 1, 2);
        auto* tag2 = new QLabel(qtr("Cut direction"), body);
        m_direction = new QButtonGroup(this);
        auto* dr = new QHBoxLayout;
        const char* dirs[] = {"Auto", "Vertical", "Horizontal"};
        const QString dirNames[] = {qtr("Auto"), qtr("Vertical"), qtr("Horizontal")};
        for (int i = 0; i < 3; ++i) {
            auto* b = small(dirNames[i], QStringLiteral("Direction%1").arg(QString::fromLatin1(dirs[i])),
                            QStringLiteral("SubDSplit / SubDLoopCut Direction=%1").arg(QString::fromLatin1(dirs[i])), body, true);
            m_direction->addButton(b, i);
            dr->addWidget(b);
        }
        connect(m_direction, &QButtonGroup::idClicked, this, [dirs](int id) {
            dn::rememberOption("SubDSplit", "Direction", dirs[id]);
            dn::rememberOption("SubDLoopCut", "Direction", dirs[id]);
        });
        r = nextRow(grid);
        grid->addWidget(tag2, r, 0, 1, 2);
        grid->addLayout(dr, nextRow(grid), 0, 1, 2);
        v->addWidget(g);
    }
    // ---- relax (SubDRelax: docs/commands/subd_stitch_relax.md)
    {
        QGroupBox* g = group(qtr("Relax"), body, grid);
        auto* local = small(qtr("Local J"), QStringLiteral("RelaxLocal"), qtr("SubDRelax: the picked parts"), body);
        auto* whole = small(qtr("Whole ⇧J"), QStringLiteral("RelaxWhole"), qtr("SubDRelax Whole: the whole object"), body);
        connect(local, &QPushButton::clicked, this, [this] { run(QStringLiteral("SubDRelax")); });
        connect(whole, &QPushButton::clicked, this, [this] { run(QStringLiteral("SubDRelax"), QStringLiteral("Whole")); });
        place(grid, {local, whole}, 2);
        auto spin = [&](const QString& label, const char* option, int lo, int hi, int def, QSpinBox*& out, const char* suffix) {
            const int r = nextRow(grid);
            grid->addWidget(new QLabel(label, body), r, 0);
            out = new QSpinBox(body);
            out->setRange(lo, hi);
            out->setSuffix(QString::fromUtf8(suffix));
            out->setValue(std::stoi(remembered("SubDRelax", option, std::to_string(def).c_str())));
            grid->addWidget(out, r, 1);
            const std::string o = option;
            connect(out, &QSpinBox::valueChanged, this, [o](int value) { dn::rememberOption("SubDRelax", o, std::to_string(value)); });
        };
        spin(qtr("Strength"), "Strength", 1, 100, 25, m_strength, "%");
        spin(qtr("Iterations"), "Iterations", 1, 20, 4, m_iterations, "");
        spin(qtr("Rings"), "Rings", 0, 8, 1, m_rings, "");
        m_preserve = new QCheckBox(qtr("Preserve open edges"), body);
        m_tangential = new QCheckBox(qtr("Tangential (less shrinking)"), body);
        m_preserve->setChecked(remembered("SubDRelax", "PreserveBoundary", "Yes") == "Yes");
        m_tangential->setChecked(remembered("SubDRelax", "Tangential", "Yes") == "Yes");
        connect(m_preserve, &QCheckBox::toggled, this, [](bool on) { dn::rememberOption("SubDRelax", "PreserveBoundary", on ? "Yes" : "No"); });
        connect(m_tangential, &QCheckBox::toggled, this, [](bool on) { dn::rememberOption("SubDRelax", "Tangential", on ? "Yes" : "No"); });
        grid->addWidget(m_preserve, nextRow(grid), 0, 1, 2);
        grid->addWidget(m_tangential, nextRow(grid), 0, 1, 2);
        v->addWidget(g);
    }
    // ---- subdivision
    {
        QGroupBox* g = group(qtr("Subdivision"), body, grid);
        m_auto = new QCheckBox(qtr("Auto (by face count)"), body);
        m_auto->setToolTip(qtr("Each SubD's shown subdivision level set from its face count"));
        m_level = new QSlider(Qt::Horizontal, body);
        m_level->setRange(0, dn::kSubDMaxLevel);
        m_level->setPageStep(1);
        m_level->setTickPosition(QSlider::TicksBelow);
        m_level->setTickInterval(1);
        m_level->setToolTip(qtr("Subdivision level shown: 0 is blocky (the control net), 4 the finest"));
        m_levelText = new QLabel(body);
        m_levelText->setMinimumWidth(36);
        grid->addWidget(m_auto, 0, 0, 1, 2);
        grid->addWidget(m_level, 1, 0);
        grid->addWidget(m_levelText, 1, 1);
        auto* apply = small(qtr("Apply level"), QStringLiteral("ApplyLevel"),
                            qtr("SubDApplyLevel: the selected SubD (none selected: all) subdivided at the current level, written as a new control net; the level goes back to Auto"), body);
        connect(apply, &QPushButton::clicked, this, [this] { run(QStringLiteral("SubDApplyLevel")); });
        grid->addWidget(apply, 2, 0, 1, 2);
        grid->setColumnStretch(0, 1);
        connect(m_auto, &QCheckBox::toggled, this, [this] { viewChanged(); });
        connect(m_level, &QSlider::valueChanged, this, [this] {
            if (!m_refreshing && m_auto->isChecked()) {
                m_refreshing = true;
                m_auto->setChecked(false);  // moving the slider sets a level of its own
                m_refreshing = false;
            }
            viewChanged();
        });
        v->addWidget(g);
    }
    // ---- display
    {
        QGroupBox* g = group(qtr("Display"), body, grid);
        m_net = new QCheckBox(qtr("Show control cage"), body);
        m_smooth = new QCheckBox(qtr("Show smooth surface"), body);
        grid->addWidget(m_net, 0, 0, 1, 2);
        grid->addWidget(m_smooth, 1, 0, 1, 2);
        grid->addWidget(new QLabel(qtr("Opacity"), body), 2, 0);
        m_opacity = new QSlider(Qt::Horizontal, body);
        m_opacity->setRange(30, 100);
        m_opacityText = new QLabel(body);
        m_opacityText->setMinimumWidth(36);
        auto* orow = new QHBoxLayout;
        orow->addWidget(m_opacity, 1);
        orow->addWidget(m_opacityText);
        grid->addLayout(orow, 2, 1);
        grid->addWidget(new QLabel(qtr("Grid lines"), body), 3, 0);
        m_grid = new QButtonGroup(this);
        auto* gr = new QHBoxLayout;
        const QString names[] = {qtr("White"), qtr("Black"), qtr("Hidden")};
        for (int i = 0; i < 3; ++i) {
            auto* b = small(names[i], QStringLiteral("Grid%1").arg(i), qtr("Grid lines on the smooth surface"), body, true);
            m_grid->addButton(b, i);
            gr->addWidget(b);
        }
        grid->addLayout(gr, 3, 1);
        grid->setColumnStretch(1, 1);
        connect(m_net, &QCheckBox::toggled, this, [this] { viewChanged(); });
        connect(m_smooth, &QCheckBox::toggled, this, [this] { viewChanged(); });
        connect(m_opacity, &QSlider::valueChanged, this, [this] { viewChanged(); });
        connect(m_grid, &QButtonGroup::idClicked, this, [this] { viewChanged(); });
        v->addWidget(g);
    }
    // ---- counts
    {
        QGroupBox* g = group(qtr("Counts"), body, grid);
        m_stats = new QLabel(body);
        m_stats->setWordWrap(true);
        m_stats->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(m_stats, 0, 0);
        v->addWidget(g);
    }
    v->addStretch(1);
    refresh();
}

QAbstractButton* SubDPanel::modeButton(int mode) const { return m_modes->button(mode); }
QAbstractButton* SubDPanel::gridButton(int which) const { return m_grid->button(which); }
QAbstractButton* SubDPanel::button(const QString& name) const { return findChild<QAbstractButton*>(name); }

void SubDPanel::run(const QString& command, const QString& args)
{
    if (m_hooks.run) m_hooks.run(command, args);
    refresh();
}

void SubDPanel::viewChanged()
{
    if (m_refreshing) return;
    dn::SubDView v = dn::subdView();
    v.level = m_auto->isChecked() ? -1 : m_level->value();
    v.showNet = m_net->isChecked();
    v.showSmooth = m_smooth->isChecked();
    v.opacity = m_opacity->value() / 100.0;
    v.gridLines = std::max(0, m_grid->checkedId());
    dn::setSubDView(v);
    if (m_hooks.setView) m_hooks.setView(dn::subdView());
    refresh();
}

void SubDPanel::refresh()
{
    if (m_refreshing) return;
    m_refreshing = true;
    if (m_hooks.mode)
        if (QAbstractButton* b = m_modes->button(m_hooks.mode())) b->setChecked(true);
    if (m_hooks.boxMode) m_box->setChecked(m_hooks.boxMode());
    const unsigned h = m_hooks.handles ? m_hooks.handles() : unsigned(dn::GumballAllHandles);
    for (QAbstractButton* b : m_handles->buttons()) b->setChecked(h != dn::GumballAllHandles && unsigned(m_handles->id(b)) == h);
    if (m_hooks.worldAxes) m_axes->button(m_hooks.worldAxes() ? 1 : 0)->setChecked(true);
    if (m_hooks.rotateSnap) {
        const int deg = int(std::lround(m_hooks.rotateSnap()));
        if (QAbstractButton* b = m_snap->button(deg == 15 || deg == 90 ? deg : 0)) b->setChecked(true);
    }
    const std::string axis = remembered("Symmetry", "Axis", "Off");
    const int axisId = axis == "X" ? 1 : axis == "Y" ? 2 : axis == "Z" ? 3 : 0;
    m_symmetry->button(axisId)->setChecked(true);
    m_frame->button(remembered("Symmetry", "Frame", "World") == "Local" ? 1 : 0)->setChecked(true);
    m_extrude->button(remembered("ExtrudeSubD", "Mode", "Region") == "Individual" ? 1 : 0)->setChecked(true);
    const std::string dir = remembered("SubDSplit", "Direction", "Auto");
    m_direction->button(dir == "Vertical" ? 1 : dir == "Horizontal" ? 2 : 0)->setChecked(true);
    const dn::SubDView& v = dn::subdView();
    m_auto->setChecked(v.level < 0);
    m_level->setValue(v.level < 0 ? 2 : v.level);
    m_levelText->setText(v.level < 0 ? QStringLiteral("Auto") : QString::number(v.level));
    m_net->setChecked(v.showNet);
    m_smooth->setChecked(v.showSmooth);
    m_opacity->setValue(int(std::lround(v.opacity * 100)));
    m_opacityText->setText(QStringLiteral("%1%").arg(int(std::lround(v.opacity * 100))));
    m_grid->button(v.gridLines)->setChecked(true);
    if (m_hooks.stats) m_stats->setText(m_hooks.stats());
    m_refreshing = false;
}

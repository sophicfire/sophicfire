// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GrowthPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Language.h"

namespace {

QString optionValue(const dn::Prompt& p, const char* name, bool* found = nullptr)
{
    for (const auto& o : p.options)
        if (o.name == name) {
            if (found) *found = true;
            return QString::fromStdString(o.value);
        }
    if (found) *found = false;
    return {};
}

QLabel* heading(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    return l;
}

}  // namespace

GrowthPanel::GrowthPanel(std::function<void(const QString&)> type, std::function<void()> done, QWidget* parent)
    : QWidget(parent), m_type(std::move(type)), m_done(std::move(done))
{
    setObjectName(QStringLiteral("growthPanel"));
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* titleRow = new QHBoxLayout;
    auto* icon = new QLabel(this);
    icon->setPixmap(QIcon(QStringLiteral(":/assets/icons/curve.diff_growth.svg")).pixmap(20, 20));
    titleRow->addWidget(icon);
    titleRow->addWidget(heading(qtr("Differential Growth"), this));
    titleRow->addStretch(1);
    box->addLayout(titleRow);
    m_readout = new QLabel(this);
    m_readout->setObjectName(QStringLiteral("growthReadout"));
    m_readout->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(m_readout);

    // Pause / Resume, Reset.
    auto* run = new QHBoxLayout;
    m_pause = new QPushButton(qtr("Pause"), this);
    m_pause->setObjectName(QStringLiteral("growthPause"));
    m_pause->setToolTip(qtr("Pause or go on growing (Space)"));
    connect(m_pause, &QPushButton::clicked, this, [this] { m_type(QStringLiteral("Pause")); });
    m_reset = new QPushButton(qtr("Reset"), this);
    m_reset->setObjectName(QStringLiteral("growthReset"));
    m_reset->setToolTip(qtr("Start again from the seed curve, with the settings as they are now"));
    connect(m_reset, &QPushButton::clicked, this, [this] { m_type(QStringLiteral("Reset")); });
    run->addWidget(m_pause);
    run->addWidget(m_reset);
    box->addLayout(run);
    m_state = new QLabel(this);
    m_state->setObjectName(QStringLiteral("growthState"));
    m_state->setWordWrap(true);
    box->addWidget(m_state);

    // Forces and growth.
    box->addWidget(heading(qtr("Growth"), this));
    auto* grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    int row = 0;
    addSlider(grid, row++, QStringLiteral("InsertDistance"), qtr("Insert distance"),
              qtr("A segment longer than this gets a new point in its middle"), {2, 14, 0.5});
    addSlider(grid, row++, QStringLiteral("RepulsionRadius"), qtr("Repulsion radius"), qtr("How far the points push each other away"), {6, 80, 1});
    addSlider(grid, row++, QStringLiteral("Repulsion"), qtr("Repulsion"), qtr("How hard the points push each other away"), {0.1, 6, 0.1});
    addSlider(grid, row++, QStringLiteral("Attraction"), qtr("Attraction"), qtr("Pull towards the two neighbours"), {0.05, 4, 0.05});
    addSlider(grid, row++, QStringLiteral("Alignment"), qtr("Alignment"), qtr("Pull towards the middle of the two neighbours (smoothing)"), {0, 3, 0.05});
    addSlider(grid, row++, QStringLiteral("Damping"), qtr("Damping"), qtr("How much of its speed a point keeps each step"), {0.05, 0.7, 0.05});
    addSlider(grid, row++, QStringLiteral("MaxVelocity"), qtr("Max velocity"), qtr("The fastest a point may move in one step"), {0.5, 5, 0.1});
    addSlider(grid, row++, QStringLiteral("StepsPerFrame"), qtr("Steps per frame"), qtr("Physics steps each time the view is drawn"), {1, 12, 1});
    addSlider(grid, row++, QStringLiteral("GrowEvery"), qtr("Grow every"), qtr("Frames between growth steps"), {1, 10, 1});
    addSlider(grid, row++, QStringLiteral("MaxPoints"), qtr("Max points"), qtr("Growth stops here; the line keeps settling"), {500, 15000, 500});
    box->addLayout(grid);
    m_fixEnds = new QCheckBox(qtr("Fix the ends of an open curve"), this);
    m_fixEnds->setObjectName(QStringLiteral("growthFixEnds"));
    connect(m_fixEnds, &QCheckBox::clicked, this, [this](bool on) { m_type(on ? QStringLiteral("FixEnds=Yes") : QStringLiteral("FixEnds=No")); });
    box->addWidget(m_fixEnds);

    // The drag brush.
    box->addWidget(heading(qtr("Disturb (drag in a viewport)"), this));
    auto* brush = new QGridLayout;
    brush->setColumnStretch(1, 1);
    m_disturb = new QComboBox(this);
    m_disturb->setObjectName(QStringLiteral("growthDisturb"));
    m_disturb->addItem(qtrAs("growth disturb", "Push"), QStringLiteral("Push"));
    m_disturb->addItem(qtrAs("growth disturb", "Pull"), QStringLiteral("Pull"));
    m_disturb->addItem(qtrAs("growth disturb", "Pinch"), QStringLiteral("Pinch"));
    m_disturb->setToolTip(qtr("Push away from the brush, pull towards it, or turn round it"));
    connect(m_disturb, &QComboBox::activated, this, [this](int) { m_type(QStringLiteral("Disturb=%1").arg(m_disturb->currentData().toString())); });
    brush->addWidget(new QLabel(qtr("Mode"), this), 0, 0);
    brush->addWidget(m_disturb, 0, 1, 1, 2);
    addSlider(brush, 1, QStringLiteral("DisturbRadius"), qtr("Radius"), qtr("The brush's radius ([ and ])"), {10, 200, 5});
    addSlider(brush, 2, QStringLiteral("DisturbStrength"), qtr("Strength"), qtr("How hard the brush pushes"), {1, 60, 1});
    box->addLayout(brush);

    // Walls.
    box->addWidget(heading(qtr("Boundary and obstacles"), this));
    auto* walls = new QGridLayout;
    m_boundary = new QPushButton(qtr("Pick Boundary"), this);
    m_boundary->setObjectName(QStringLiteral("growthBoundary"));
    m_boundary->setToolTip(qtr("Click a closed curve: the line grows only inside it"));
    connect(m_boundary, &QPushButton::clicked, this, [this] { m_type(QStringLiteral("Boundary")); });
    m_boundaryClear = new QPushButton(qtr("Clear"), this);
    m_boundaryClear->setObjectName(QStringLiteral("growthBoundaryClear"));
    connect(m_boundaryClear, &QPushButton::clicked, this, [this] { m_type(QStringLiteral("Boundary=None")); });
    m_obstacles = new QPushButton(qtr("Pick Obstacles"), this);
    m_obstacles->setObjectName(QStringLiteral("growthObstacles"));
    m_obstacles->setToolTip(qtr("Click curves the line grows around; Enter when done"));
    connect(m_obstacles, &QPushButton::clicked, this, [this] { m_type(QStringLiteral("Obstacles")); });
    m_obstaclesClear = new QPushButton(qtr("Clear"), this);
    m_obstaclesClear->setObjectName(QStringLiteral("growthObstaclesClear"));
    connect(m_obstaclesClear, &QPushButton::clicked, this, [this] { m_type(QStringLiteral("Obstacles=None")); });
    walls->addWidget(m_boundary, 0, 0);
    walls->addWidget(m_boundaryClear, 0, 1);
    walls->addWidget(m_obstacles, 1, 0);
    walls->addWidget(m_obstaclesClear, 1, 1);
    walls->setColumnStretch(0, 1);
    box->addLayout(walls);
    m_walls = new QLabel(this);
    m_walls->setObjectName(QStringLiteral("growthWalls"));
    m_walls->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(m_walls);

    // Output and Done.
    box->addWidget(heading(qtr("Result"), this));
    auto* out = new QHBoxLayout;
    out->addWidget(new QLabel(qtr("Output"), this));
    m_output = new QComboBox(this);
    m_output->setObjectName(QStringLiteral("growthOutput"));
    m_output->addItem(qtrAs("growth output", "Polyline"), QStringLiteral("Polyline"));
    m_output->addItem(qtrAs("growth output", "Curve"), QStringLiteral("Curve"));
    m_output->setToolTip(qtr("Polyline: the points as they are; Curve: a smooth curve within a tenth of the insert distance"));
    connect(m_output, &QComboBox::activated, this, [this](int) { m_type(QStringLiteral("Output=%1").arg(m_output->currentData().toString())); });
    out->addWidget(m_output, 1);
    box->addLayout(out);
    m_doneButton = new QPushButton(qtr("Done"), this);
    m_doneButton->setObjectName(QStringLiteral("growthDone"));
    m_doneButton->setToolTip(qtr("Keep the line (Enter)"));
    m_doneButton->setDefault(true);
    connect(m_doneButton, &QPushButton::clicked, this, [this] { m_done(); });
    box->addWidget(m_doneButton);
    auto* hint = new QLabel(qtr("Space pauses, a drag in a viewport disturbs the line, [ ] change the brush, Enter keeps it, Esc drops it."), this);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(hint);
    box->addStretch(1);
}

void GrowthPanel::addSlider(QGridLayout* grid, int row, const QString& option, const QString& label, const QString& tip, Range r)
{
    auto* s = new QSlider(Qt::Horizontal, this);
    s->setObjectName(QStringLiteral("growthSlider%1").arg(option));
    s->setRange(0, int(std::lround((r.hi - r.lo) / r.step)));
    s->setToolTip(tip);
    auto* value = new QLabel(this);
    value->setObjectName(QStringLiteral("growthValue%1").arg(option));
    value->setMinimumWidth(40);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* name = new QLabel(label, this);
    name->setToolTip(tip);
    grid->addWidget(name, row, 0);
    grid->addWidget(s, row, 1);
    grid->addWidget(value, row, 2);
    m_sliders[option] = s;
    m_values[option] = value;
    m_ranges[option] = r;
    // The value shows as it moves; it goes to the command when let go (or at once for a click or a key).
    connect(s, &QSlider::valueChanged, this, [this, option](int) {
        m_values[option]->setText(QString::number(sliderValue(option)));
    });
    connect(s, &QSlider::sliderReleased, this, [this, option] { sendSlider(option); });
    connect(s, &QSlider::actionTriggered, this, [this, s, option](int action) {
        if (action != QAbstractSlider::SliderMove) QTimer::singleShot(0, s, [this, option] { sendSlider(option); });
    });
}

void GrowthPanel::sendSlider(const QString& option)
{
    if (m_refreshing) return;
    m_type(QStringLiteral("%1=%2").arg(option, QString::number(sliderValue(option))));
}

QSlider* GrowthPanel::slider(const QString& option) const
{
    auto it = m_sliders.find(option);
    return it == m_sliders.end() ? nullptr : it->second;
}

double GrowthPanel::sliderValue(const QString& option) const
{
    const QSlider* s = slider(option);
    if (!s) return 0;
    const Range r = m_ranges.at(option);
    // Rounded to the step's decimals, so 0.05 steps read 0.35 and not 0.35000000000000003.
    const double v = r.lo + s->value() * r.step;
    return std::round(v * 1000) / 1000;
}

void GrowthPanel::setReadout(const QString& text) { m_readout->setText(text); }

void GrowthPanel::refresh(const dn::Prompt& p)
{
    bool growing = false, haveOptions = false;
    const QString paused = optionValue(p, "Pause", &growing);
    optionValue(p, "InsertDistance", &haveOptions);
    m_pause->setEnabled(growing);
    m_reset->setEnabled(growing);
    m_doneButton->setEnabled(growing);
    m_pause->setText(paused == QLatin1String("Yes") ? qtr("Resume") : qtr("Pause"));
    m_state->setText(QString::fromStdString(p.text));
    if (!haveOptions) return;  // picking a boundary or obstacles: the values stay as they were
    m_refreshing = true;
    for (auto& [option, s] : m_sliders) {
        const QString text = optionValue(p, option.toLatin1().constData());
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok) continue;
        if (!s->isSliderDown()) {
            const QSignalBlocker b(s);
            const Range r = m_ranges[option];
            s->setValue(int(std::lround((std::clamp(v, r.lo, r.hi) - r.lo) / r.step)));
        }
        m_values[option]->setText(text);  // the command's own value (it may lie outside the slider's range)
    }
    {
        const QSignalBlocker b1(m_disturb), b2(m_output), b3(m_fixEnds);
        m_disturb->setCurrentIndex(std::max(0, m_disturb->findData(optionValue(p, "Disturb"))));
        m_output->setCurrentIndex(std::max(0, m_output->findData(optionValue(p, "Output"))));
        m_fixEnds->setChecked(optionValue(p, "FixEnds") == QLatin1String("Yes"));
    }
    const QString boundary = optionValue(p, "Boundary"), obstacles = optionValue(p, "Obstacles");
    m_boundaryClear->setEnabled(boundary == QLatin1String("Curve"));
    m_obstaclesClear->setEnabled(obstacles != QLatin1String("0") && !obstacles.isEmpty());
    m_walls->setText(qtr("Boundary: %1. Obstacles: %2.")
                         .arg(boundary == QLatin1String("Curve") ? qtr("a curve") : qtr("none"), obstacles.isEmpty() ? QStringLiteral("0") : obstacles));
    m_refreshing = false;
}

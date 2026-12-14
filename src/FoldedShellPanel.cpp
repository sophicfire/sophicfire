// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FoldedShell's panel (batch 18, docs/commands/folded_shell.md, 修正 2026-11-17). Laid out as the Sculpt panel is: a bold
// title, rows of a label, a slider and its number, then the choices, the buttons and a grey hint.
#include "FoldedShellPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

#include "Language.h"
#include "core/CommandRunner.h"

namespace {

QString optionValue(const dn::Prompt& p, const char* name)
{
    for (const auto& o : p.options)
        if (o.name == name) return QString::fromStdString(o.value);
    return {};
}

}  // namespace

FoldedShellPanel::FoldedShellPanel(dn::CommandRunner& runner, std::function<void()> after, QWidget* parent)
    : QWidget(parent), m_runner(runner), m_after(std::move(after))
{
    setObjectName(QStringLiteral("foldedShellPanel"));
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* titleRow = new QHBoxLayout;
    auto* icon = new QLabel(this);
    icon->setPixmap(QIcon(QStringLiteral(":/assets/icons/surface.folded_shell.svg")).pixmap(22, 22));
    auto* title = new QLabel(qtr("Folded Shell"), this);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    titleRow->addWidget(icon);
    titleRow->addWidget(title);
    titleRow->addStretch(1);
    box->addLayout(titleRow);

    m_typeTimer = new QTimer(this);
    m_typeTimer->setSingleShot(true);
    m_typeTimer->setInterval(60);
    connect(m_typeTimer, &QTimer::timeout, this, [this] { flush(); });

    // The numbers: a slider for quick changes, a box for an exact value (and values past the slider's ends).
    struct Spec {
        const char* option;
        QString label, tip;
        double lo, hi;      // the slider's range
        double max;         // the box's
        double min;
        int decimals;
        double scale;
    };
    const Spec specs[] = {
        {"Width", qtr("Width"), qtr("The strips' width"), 1, 400, 1e6, 0.001, 2, 1},
        {"Folds", qtr("Folds"), qtr("Panels across each strip (ridge and valley folds alternate)"), 1, 64, 64, 1, 0, 1},
        {"Segments", qtr("Segments"), qtr("Segments along each strip"), 1, 128, 256, 1, 0, 1},
        {"Force", qtr("Force"), qtr("How hard the strips are pushed up"), 0, 3000, 100000, 0, 0, 1},
        {"RidgeStiffness", qtr("Ridge"), qtr("Stiffness along the ridge folds (lower rises more)"), 0.1, 100, 100, 0.1, 1, 10},
        {"ValleyStiffness", qtr("Valley"), qtr("Stiffness along the valley folds and the long edges"), 0.1, 100, 100, 0.1, 1, 10},
    };
    auto* form = new QGridLayout;
    form->setHorizontalSpacing(6);
    int r = 0;
    for (const Spec& s : specs) {
        const QString option = QString::fromLatin1(s.option);
        Row row;
        row.scale = s.scale;
        row.slider = new QSlider(Qt::Horizontal, this);
        row.slider->setObjectName(QStringLiteral("foldedShell%1Slider").arg(option));
        row.slider->setRange(int(std::lround(s.lo * s.scale)), int(std::lround(s.hi * s.scale)));
        row.slider->setToolTip(s.tip);
        row.spin = new QDoubleSpinBox(this);
        row.spin->setObjectName(QStringLiteral("foldedShell%1").arg(option));
        row.spin->setRange(s.min, s.max);
        row.spin->setDecimals(s.decimals);
        row.spin->setToolTip(s.tip);
        row.spin->setKeyboardTracking(false);
        auto* label = new QLabel(s.label, this);
        label->setToolTip(s.tip);
        form->addWidget(label, r, 0);
        form->addWidget(row.slider, r, 1);
        form->addWidget(row.spin, r, 2);
        ++r;
        QSlider* slider = row.slider;
        QDoubleSpinBox* spin = row.spin;
        const double scale = s.scale;
        connect(slider, &QSlider::valueChanged, this, [this, option, spin, scale](int v) {
            const double value = v / scale;
            {
                const QSignalBlocker b(spin);
                spin->setValue(value);
            }
            m_pending[option] = value;
            m_typeTimer->start();
        });
        connect(slider, &QSlider::sliderReleased, this, [this] { flush(); });
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, option, slider, scale](double v) {
            {
                const QSignalBlocker b(slider);
                slider->setValue(int(std::lround(v * scale)));
            }
            m_pending.erase(option);
            type(QStringLiteral("%1=%2").arg(option, QString::number(v, 'g', 10)));
        });
        m_rows[option] = row;
    }
    box->addLayout(form);

    // Supports, output, live.
    auto* choices = new QGridLayout;
    m_supports = new QComboBox(this);
    m_supports->setObjectName(QStringLiteral("foldedShellSupports"));
    m_supports->addItem(qtrAs("folded shell supports", "Ends"), QStringLiteral("Ends"));
    m_supports->addItem(qtrAs("folded shell supports", "Pick"), QStringLiteral("Pick"));
    m_supports->setToolTip(qtr("Ends: the network's free ends are pinned. Pick: click the points to pin"));
    connect(m_supports, &QComboBox::activated, this, [this](int) { type(QStringLiteral("Supports=%1").arg(m_supports->currentData().toString())); });
    m_output = new QComboBox(this);
    m_output->setObjectName(QStringLiteral("foldedShellOutput"));
    m_output->addItem(qtrAs("folded shell output", "SubD"), QStringLiteral("SubD"));
    m_output->addItem(qtrAs("folded shell output", "Mesh"), QStringLiteral("Mesh"));
    m_output->addItem(qtrAs("folded shell output", "Surfaces"), QStringLiteral("Surfaces"));
    m_output->addItem(qtrAs("folded shell output", "Lines"), QStringLiteral("Lines"));
    m_output->setToolTip(qtr("What Done makes: a creased SubD, a mesh, surfaces, or the fold lines on layers"));
    connect(m_output, &QComboBox::activated, this, [this](int) { type(QStringLiteral("Output=%1").arg(m_output->currentData().toString())); });
    m_live = new QCheckBox(qtr("Live"), this);
    m_live->setObjectName(QStringLiteral("foldedShellLive"));
    m_live->setToolTip(qtr("Live: the shell keeps shaping until Done. Off: this many steps"));
    m_steps = new QDoubleSpinBox(this);
    m_steps->setObjectName(QStringLiteral("foldedShellIterations"));
    m_steps->setDecimals(0);
    m_steps->setRange(1, 1000000);
    m_steps->setValue(200);
    m_steps->setKeyboardTracking(false);
    m_steps->setToolTip(m_live->toolTip());
    connect(m_live, &QCheckBox::clicked, this, [this](bool on) {
        type(on ? QStringLiteral("Iterations=Live") : QStringLiteral("Iterations=%1").arg(qlonglong(m_steps->value())));
    });
    connect(m_steps, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_live->isChecked()) type(QStringLiteral("Iterations=%1").arg(qlonglong(v)));
    });
    choices->addWidget(new QLabel(qtr("Supports"), this), 0, 0);
    choices->addWidget(m_supports, 0, 1, 1, 2);
    choices->addWidget(new QLabel(qtr("Output"), this), 1, 0);
    choices->addWidget(m_output, 1, 1, 1, 2);
    choices->addWidget(new QLabel(qtr("Iterations"), this), 2, 0);
    choices->addWidget(m_live, 2, 1);
    choices->addWidget(m_steps, 2, 2);
    box->addLayout(choices);

    // Run/Pause and Done.
    auto* buttons = new QHBoxLayout;
    m_run = new QPushButton(this);
    m_run->setObjectName(QStringLiteral("foldedShellRunPause"));
    m_run->setToolTip(qtr("Pause or go on shaping (Space)"));
    connect(m_run, &QPushButton::clicked, this, [this] {
        const bool paused = optionValue(m_runner.prompt(), "Pause") == QLatin1String("Yes");
        type(paused ? QStringLiteral("Pause=No") : QStringLiteral("Pause=Yes"));
    });
    m_done = new QPushButton(qtr("Done"), this);
    m_done->setObjectName(QStringLiteral("foldedShellDone"));
    m_done->setToolTip(qtr("Make the folded shell (Enter)"));
    m_done->setDefault(true);
    connect(m_done, &QPushButton::clicked, this, [this] {
        flush();
        if (!running()) return;
        m_runner.typed(std::string());
        if (m_after) m_after();
    });
    buttons->addWidget(m_run);
    buttons->addWidget(m_done);
    box->addLayout(buttons);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("foldedShellStatus"));
    box->addWidget(m_status);
    auto* hint = new QLabel(qtr("Drag a slider and the shell shapes again from flat. Space pauses, Enter or Done makes it, Esc cancels."), this);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(hint);
    box->addStretch(1);

    // The step count goes up while the shell shapes (the command steps in the window's timer, not through the prompt).
    m_statusTimer = new QTimer(this);
    m_statusTimer->setInterval(200);
    connect(m_statusTimer, &QTimer::timeout, this, [this] {
        if (!isVisible() || !running()) return;
        m_status->setText(QString::fromStdString(m_runner.preview(ON_3dPoint::UnsetPoint).readout));
    });
    m_statusTimer->start();
}

bool FoldedShellPanel::running() const { return m_runner.active() && m_runner.prompt().foldedShell; }

void FoldedShellPanel::type(const QString& text)
{
    if (!running()) return;
    m_runner.typed(text.toStdString());
    refresh();
    if (m_after) m_after();
}

void FoldedShellPanel::flush()
{
    m_typeTimer->stop();
    const auto pending = std::move(m_pending);
    m_pending.clear();
    for (const auto& [option, value] : pending) type(QStringLiteral("%1=%2").arg(option, QString::number(value, 'g', 10)));
}

QSlider* FoldedShellPanel::slider(const QString& option) const
{
    const auto it = m_rows.find(option);
    return it == m_rows.end() ? nullptr : it->second.slider;
}

QDoubleSpinBox* FoldedShellPanel::spin(const QString& option) const
{
    const auto it = m_rows.find(option);
    return it == m_rows.end() ? nullptr : it->second.spin;
}

void FoldedShellPanel::refresh()
{
    if (!running()) return;
    const dn::Prompt& p = m_runner.prompt();
    // While the command line asks for one value (Width <40>) the prompt has only that value's choices: kept as they are.
    if (optionValue(p, "Width").isEmpty()) return;
    for (auto& [option, row] : m_rows) {
        const QString v = optionValue(p, option.toLatin1().constData());
        if (v.isEmpty() || m_pending.count(option)) continue;
        bool ok = false;
        const double value = v.toDouble(&ok);
        if (!ok) continue;
        const QSignalBlocker b1(row.slider), b2(row.spin);
        if (!row.slider->isSliderDown()) row.slider->setValue(int(std::lround(value * row.scale)));
        if (!row.spin->hasFocus()) row.spin->setValue(value);
    }
    const QSignalBlocker b1(m_supports), b2(m_output), b3(m_live), b4(m_steps);
    m_supports->setCurrentIndex(std::max(0, m_supports->findData(optionValue(p, "Supports"))));
    m_output->setCurrentIndex(std::max(0, m_output->findData(optionValue(p, "Output"))));
    const QString iterations = optionValue(p, "Iterations");
    const bool live = iterations == QLatin1String("Live");
    m_live->setChecked(live);
    m_steps->setEnabled(!live);
    if (!live && !m_steps->hasFocus()) m_steps->setValue(iterations.toDouble());
    const bool paused = optionValue(p, "Pause") == QLatin1String("Yes");
    m_run->setEnabled(live);
    m_run->setText(paused ? qtr("Run") : qtr("Pause"));
    m_status->setText(QString::fromStdString(m_runner.preview(ON_3dPoint::UnsetPoint).readout));
}

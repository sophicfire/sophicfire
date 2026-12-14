// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDFR-2: SDFRegion's options as controls (see SdfRegionOptionsPanel.h).
#include "SdfRegionOptionsPanel.h"

#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Language.h"

namespace {

QString numText(double v) { return QString::number(v, 'g', 10); }

const dn::OptionState* optionNamed(const std::vector<dn::OptionState>& options, const char* name)
{
    for (const auto& o : options)
        if (QString::fromStdString(o.name).compare(QLatin1String(name), Qt::CaseInsensitive) == 0) return &o;
    return nullptr;
}

}  // namespace

SdfRegionOptionsPanel::SdfRegionOptionsPanel(std::function<void(const QString&)> type, std::function<void()> apply,
                                             std::function<void()> cancel, QWidget* parent)
    : QWidget(parent), m_type(std::move(type))
{
    setObjectName(QStringLiteral("sdfRegionPanel"));
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(0, 4, 0, 4);
    box->setSpacing(6);
    auto* title = new QLabel(qtr("Work an SDF shape into objects"), this);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    box->addWidget(title);

    auto* grid = new QGridLayout;
    grid->setSpacing(4);
    int row = 0;

    // Op: three buttons with icons, one checked.
    {
        auto* line = new QHBoxLayout;
        line->setSpacing(3);
        auto* group = new QButtonGroup(this);
        const std::pair<const char*, QString> ops[] = {{"Union", qtr("Union")}, {"Subtract", qtr("Subtract")}, {"Intersect", qtr("Intersect")}};
        const char* const icons[] = {"sdf.region_op_union", "sdf.region_op_subtract", "sdf.region_op_intersect"};
        const QString tips[] = {qtr("Add the SDF shape to the object"), qtr("Cut the SDF shape out of the object"),
                                qtr("Keep only where the object and the SDF shape overlap")};
        for (int i = 0; i < 3; ++i) {
            auto* b = new QToolButton(this);
            const QString name = QString::fromLatin1(ops[i].first);
            b->setObjectName(QStringLiteral("sdfRegionOp%1").arg(name));
            b->setText(ops[i].second);
            b->setIcon(QIcon(QStringLiteral(":/assets/icons/%1.svg").arg(QString::fromLatin1(icons[i]))));
            b->setIconSize(QSize(22, 22));
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setCheckable(true);
            b->setToolTip(tips[i]);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            group->addButton(b);
            connect(b, &QToolButton::clicked, this, [this, name] { m_type(QStringLiteral("Op=%1").arg(name)); });
            m_ops[name] = b;
            line->addWidget(b);
        }
        grid->addWidget(new QLabel(qtr("Operation"), this), row, 0);
        grid->addLayout(line, row++, 1, 1, 2);
    }

    // Blend: a slider (live while it moves) and a number box.
    {
        m_blendSlider = new QSlider(Qt::Horizontal, this);
        m_blendSlider->setObjectName(QStringLiteral("sdfRegionBlend"));
        m_blendSlider->setRange(0, 1000);
        m_blendSlider->setPageStep(50);
        const QString tip = qtr("The smooth radius of the seam between the object and the SDF shape (0: sharp)");
        m_blendSlider->setToolTip(tip);
        m_blendBox = new QDoubleSpinBox(this);
        m_blendBox->setObjectName(QStringLiteral("sdfRegionBlendBox"));
        m_blendBox->setButtonSymbols(QAbstractSpinBox::NoButtons);
        m_blendBox->setFixedWidth(64);
        m_blendBox->setDecimals(3);
        m_blendBox->setRange(0, 1e6);
        m_blendBox->setToolTip(tip);
        connect(m_blendSlider, &QSlider::valueChanged, this, [this] {
            m_type(QStringLiteral("%1Blend=%2").arg(m_blendSlider->isSliderDown() ? QStringLiteral("~") : QString(), numText(blendFromSlider())));
        });
        connect(m_blendSlider, &QSlider::sliderReleased, this, [this] { m_type(QStringLiteral("Blend=%1").arg(numText(blendFromSlider()))); });
        connect(m_blendBox, &QDoubleSpinBox::editingFinished, this, [this] { m_type(QStringLiteral("Blend=%1").arg(numText(m_blendBox->value()))); });
        grid->addWidget(new QLabel(qtr("Blend"), this), row, 0);
        grid->addWidget(m_blendSlider, row, 1);
        grid->addWidget(m_blendBox, row++, 2);
    }

    // Mode: three buttons.
    {
        auto* line = new QHBoxLayout;
        line->setSpacing(3);
        auto* group = new QButtonGroup(this);
        const std::pair<const char*, QString> modes[] = {{"Auto", qtr("Auto")}, {"Displace", qtrAs("sdf region mode", "Displace")}, {"Replace", qtrAs("sdf region mode", "Replace")}};
        const QString tips[] = {qtr("Displace where the surface can simply move along its normal, else Replace"),
                                qtr("Move the surface along its normal (the topology kept; a NURBS surface stays NURBS)"),
                                qtr("Rebuild the surface where it changes (holes, handles; closed objects; a mesh)")};
        for (int i = 0; i < 3; ++i) {
            auto* b = new QToolButton(this);
            const QString name = QString::fromLatin1(modes[i].first);
            b->setObjectName(QStringLiteral("sdfRegionMode%1").arg(name));
            b->setText(modes[i].second);
            b->setCheckable(true);
            b->setToolTip(tips[i]);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            group->addButton(b);
            connect(b, &QToolButton::clicked, this, [this, name] { m_type(QStringLiteral("Mode=%1").arg(name)); });
            m_modes[name] = b;
            line->addWidget(b);
        }
        grid->addWidget(new QLabel(qtr("Mode"), this), row, 0);
        grid->addLayout(line, row++, 1, 1, 2);
    }

    // MaxDepth and Resolution: number boxes.
    {
        m_maxDepth = new QDoubleSpinBox(this);
        m_maxDepth->setObjectName(QStringLiteral("sdfRegionMaxDepth"));
        m_maxDepth->setDecimals(3);
        m_maxDepth->setRange(0, 1e6);
        m_maxDepth->setSpecialValueText(qtr("Auto"));
        m_maxDepth->setToolTip(qtr("How far along the normal the surface may move (Auto: a quarter of the object's longest side)"));
        connect(m_maxDepth, &QDoubleSpinBox::editingFinished, this, [this] { m_type(QStringLiteral("MaxDepth=%1").arg(numText(m_maxDepth->value()))); });
        grid->addWidget(new QLabel(qtr("Max depth"), this), row, 0);
        grid->addWidget(m_maxDepth, row++, 1, 1, 2);
        m_resolution = new QSpinBox(this);
        m_resolution->setObjectName(QStringLiteral("sdfRegionResolution"));
        m_resolution->setRange(8, 512);
        m_resolution->setSingleStep(8);
        m_resolution->setToolTip(qtr("Cells along the object's longest side: how finely the changed part is made (the preview uses half)"));
        connect(m_resolution, &QSpinBox::editingFinished, this, [this] { m_type(QStringLiteral("Resolution=%1").arg(m_resolution->value())); });
        grid->addWidget(new QLabel(qtr("Resolution"), this), row, 0);
        grid->addWidget(m_resolution, row++, 1, 1, 2);
    }
    grid->setColumnStretch(1, 1);
    box->addLayout(grid);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("sdfRegionStatus"));
    m_status->setWordWrap(true);
    m_status->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(m_status);

    auto* ends = new QHBoxLayout;
    m_apply = new QPushButton(qtr("Apply"), this);
    m_apply->setObjectName(QStringLiteral("sdfRegionApply"));
    m_apply->setIcon(QIcon(QStringLiteral(":/assets/icons/sdf.sdf_region.svg")));
    m_apply->setToolTip(qtr("Make it (Enter)"));
    connect(m_apply, &QPushButton::clicked, this, [apply = std::move(apply)] { apply(); });
    m_cancel = new QPushButton(qtr("Cancel"), this);
    m_cancel->setObjectName(QStringLiteral("sdfRegionCancel"));
    m_cancel->setToolTip(qtr("Leave the objects as they were (Esc)"));
    connect(m_cancel, &QPushButton::clicked, this, [cancel = std::move(cancel)] { cancel(); });
    ends->addWidget(m_apply);
    ends->addWidget(m_cancel);
    box->addLayout(ends);
}

void SdfRegionOptionsPanel::refresh(const std::vector<dn::OptionState>& options)
{
    const dn::OptionState* op = optionNamed(options, "Op");
    const dn::OptionState* blend = optionNamed(options, "Blend");
    const dn::OptionState* mode = optionNamed(options, "Mode");
    const dn::OptionState* depth = optionNamed(options, "MaxDepth");
    const dn::OptionState* res = optionNamed(options, "Resolution");
    if (!op || !blend || !mode || !depth || !res) return;  // not SDFRegion's own prompt (a value being asked)
    for (auto& [name, b] : m_ops) {
        const QSignalBlocker s(b);
        b->setChecked(name.compare(QString::fromStdString(op->value), Qt::CaseInsensitive) == 0);
    }
    for (auto& [name, b] : m_modes) {
        const QSignalBlocker s(b);
        b->setChecked(name.compare(QString::fromStdString(mode->value), Qt::CaseInsensitive) == 0);
    }
    const double bv = QString::fromStdString(blend->value).toDouble();
    setBlendSlider(bv);
    if (!m_blendBox->hasFocus()) {
        const QSignalBlocker s(m_blendBox);
        m_blendBox->setValue(bv);
    }
    if (!m_maxDepth->hasFocus()) {
        const QSignalBlocker s(m_maxDepth);
        m_maxDepth->setValue(QString::fromStdString(depth->value).toDouble());
    }
    if (!m_resolution->hasFocus()) {
        const QSignalBlocker s(m_resolution);
        m_resolution->setValue(QString::fromStdString(res->value).toInt());
    }
}

void SdfRegionOptionsPanel::setStatus(const QString& text) { m_status->setText(text); }

QToolButton* SdfRegionOptionsPanel::opButton(const QString& op) const
{
    const auto it = m_ops.find(op);
    return it == m_ops.end() ? nullptr : it->second;
}

QToolButton* SdfRegionOptionsPanel::modeButton(const QString& mode) const
{
    const auto it = m_modes.find(mode);
    return it == m_modes.end() ? nullptr : it->second;
}

void SdfRegionOptionsPanel::setBlendSlider(double v)
{
    // The range stays as it is while the slider is held (else the value would jump under the cursor); otherwise it grows
    // to hold a larger value typed.
    if (!m_blendSlider->isSliderDown()) m_blendRange = std::max({20.0, 2 * v, m_blendRange});
    if (m_blendSlider->isSliderDown()) return;
    const QSignalBlocker s(m_blendSlider);
    m_blendSlider->setValue(int(std::lround(std::clamp(v / m_blendRange, 0.0, 1.0) * 1000)));
}

double SdfRegionOptionsPanel::blendFromSlider() const { return std::round(m_blendSlider->value() / 1000.0 * m_blendRange * 100) / 100; }

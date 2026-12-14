// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DisplayPanel.h"
#include "Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

DisplayPanel::DisplayPanel(Hooks hooks, QWidget* parent) : QWidget(parent), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("displayPanel"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    auto* title = new QLabel(qtr("<b>Display</b>"), this);
    v->addWidget(title);
    m_viewport = new QLabel(this);
    m_viewport->setObjectName(QStringLiteral("displayViewport"));
    v->addWidget(m_viewport);
    auto* form = new QFormLayout;
    m_mode = new QComboBox(this);
    m_mode->setObjectName(QStringLiteral("displayMode"));
    if (m_hooks.modes) m_mode->addItems(m_hooks.modes());
    form->addRow(qtr("Display mode"), m_mode);
    v->addLayout(form);
    auto* all = new QPushButton(qtr("Set all viewports"), this);
    all->setObjectName(QStringLiteral("displayAll"));
    all->setToolTip(qtr("Switch all four viewports to this display mode"));
    v->addWidget(all);
    m_flat = new QCheckBox(qtr("Flat shading"), this);
    m_flat->setObjectName(QStringLiteral("displayFlat"));
    m_flat->setToolTip(qtr("FlatShade: each triangle is shaded by its own plane, so the mesh faces show"));
    v->addWidget(m_flat);
    auto* refreshButton = new QPushButton(qtr("Refresh shading"), this);
    refreshButton->setObjectName(QStringLiteral("displayRefresh"));
    refreshButton->setToolTip(qtr("RefreshShade: make the display meshes again"));
    v->addWidget(refreshButton);
    v->addStretch(1);
    connect(m_mode, &QComboBox::currentTextChanged, this, [this](const QString& m) {
        if (!m_filling && m_hooks.setMode) m_hooks.setMode(m, false);
    });
    connect(all, &QPushButton::clicked, this, [this] {
        if (m_hooks.setMode) m_hooks.setMode(m_mode->currentText(), true);
    });
    connect(m_flat, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_filling && m_hooks.setFlat) m_hooks.setFlat(on);
    });
    connect(refreshButton, &QPushButton::clicked, this, [this] {
        if (m_hooks.refreshShade) m_hooks.refreshShade();
    });
    refresh();
}

void DisplayPanel::refresh()
{
    m_filling = true;
    m_viewport->setText(m_hooks.viewport ? m_hooks.viewport() : QString());
    if (m_hooks.mode) m_mode->setCurrentText(m_hooks.mode());
    m_flat->setChecked(m_hooks.flat && m_hooks.flat());
    m_filling = false;
}

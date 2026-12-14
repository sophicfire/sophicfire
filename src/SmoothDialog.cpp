// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SmoothDialog.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Language.h"

std::optional<dn::SmoothSettings> SmoothDialog::ask(QWidget* parent, const dn::SmoothSettings& start,
                                                    const std::function<void(const dn::SmoothSettings&)>& changed)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Smooth"));
    auto* factor = new QDoubleSpinBox(&dlg);
    factor->setRange(0.01, 1.0);
    factor->setSingleStep(0.05);
    factor->setDecimals(2);
    factor->setValue(start.factor);
    auto* steps = new QSpinBox(&dlg);
    steps->setRange(1, 1000);
    steps->setValue(start.steps);
    auto* x = new QCheckBox(QStringLiteral("X"), &dlg);
    auto* y = new QCheckBox(QStringLiteral("Y"), &dlg);
    auto* z = new QCheckBox(QStringLiteral("Z"), &dlg);
    x->setChecked(start.x);
    y->setChecked(start.y);
    z->setChecked(start.z);
    auto* fix = new QCheckBox(qtr("Fix boundaries"), &dlg);
    fix->setChecked(start.fixBoundaries);
    fix->setToolTip(qtr("The ends of open curves, the edges of surfaces and the naked edges of meshes stay where they are"));
    auto* world = new QRadioButton(qtr("World"), &dlg);
    auto* cplane = new QRadioButton(qtr("CPlane"), &dlg);
    (start.cplane ? cplane : world)->setChecked(true);

    auto* axes = new QHBoxLayout;
    axes->addWidget(x);
    axes->addWidget(y);
    axes->addWidget(z);
    axes->addStretch();
    auto* frame = new QHBoxLayout;
    frame->addWidget(world);
    frame->addWidget(cplane);
    frame->addStretch();
    auto* form = new QFormLayout;
    form->addRow(qtr("Smooth factor"), factor);
    form->addRow(qtr("Steps"), steps);
    form->addRow(qtr("Smooth along"), axes);
    form->addRow(qtr("Coordinates"), frame);
    form->addRow(QString(), fix);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    auto current = [&] {
        dn::SmoothSettings s;
        s.factor = factor->value();
        s.steps = steps->value();
        s.x = x->isChecked();
        s.y = y->isChecked();
        s.z = z->isChecked();
        s.fixBoundaries = fix->isChecked();
        s.cplane = cplane->isChecked();
        return s;
    };
    // The preview follows every change; OK needs an axis to move along.
    auto update = [&] {
        const dn::SmoothSettings s = current();
        buttons->button(QDialogButtonBox::Ok)->setEnabled(s.x || s.y || s.z);
        if (changed) changed(s);
    };
    QObject::connect(factor, &QDoubleSpinBox::valueChanged, &dlg, update);
    QObject::connect(steps, &QSpinBox::valueChanged, &dlg, update);
    for (QCheckBox* c : {x, y, z, fix}) QObject::connect(c, &QCheckBox::toggled, &dlg, update);
    QObject::connect(cplane, &QRadioButton::toggled, &dlg, update);

    auto* v = new QVBoxLayout(&dlg);
    v->addLayout(form);
    v->addWidget(buttons);
    update();  // the preview of the starting settings
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    return current();
}

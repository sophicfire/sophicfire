// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RelaxDialog.h"

#include <cmath>

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Language.h"

std::optional<dn::RelaxOptions> RelaxDialog::ask(QWidget* parent, const dn::RelaxOptions& start,
                                                 const std::function<void(const dn::RelaxOptions&)>& changed)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("SubDRelax"));
    auto* strength = new QSpinBox(&dlg);
    strength->setRange(1, 100);
    strength->setSuffix(QStringLiteral(" %"));
    strength->setValue(int(std::lround(start.strength * 100)));
    auto* iterations = new QSpinBox(&dlg);
    iterations->setRange(1, 200);
    iterations->setValue(start.iterations);
    auto* rings = new QSpinBox(&dlg);
    rings->setRange(0, 20);
    rings->setValue(start.rings);
    rings->setToolTip(qtr("Rings of points round the picked ones relaxed too, less the further out"));
    auto* boundary = new QCheckBox(qtr("Preserve boundary"), &dlg);
    boundary->setChecked(start.preserveBoundary);
    boundary->setToolTip(qtr("Points on open edges stay where they are"));
    auto* tangential = new QCheckBox(qtr("Tangential"), &dlg);
    tangential->setChecked(start.tangential);
    tangential->setToolTip(qtr("Points slide along the surface only, so the shape does not shrink"));
    auto* form = new QFormLayout;
    form->addRow(qtr("Strength"), strength);
    form->addRow(qtr("Iterations"), iterations);
    form->addRow(qtr("Rings"), rings);
    form->addRow(QString(), boundary);
    form->addRow(QString(), tangential);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto current = [&] {
        dn::RelaxOptions o;
        o.strength = strength->value() / 100.0;
        o.iterations = iterations->value();
        o.rings = rings->value();
        o.preserveBoundary = boundary->isChecked();
        o.tangential = tangential->isChecked();
        return o;
    };
    auto update = [&] {
        if (changed) changed(current());
    };
    for (QSpinBox* b : {strength, iterations, rings}) QObject::connect(b, &QSpinBox::valueChanged, &dlg, update);
    for (QCheckBox* c : {boundary, tangential}) QObject::connect(c, &QCheckBox::toggled, &dlg, update);
    auto* v = new QVBoxLayout(&dlg);
    v->addLayout(form);
    v->addWidget(buttons);
    update();
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    return current();
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ReduceDialog.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Language.h"

std::optional<dn::ReduceRequest> ReduceDialog::ask(QWidget* parent, const dn::ReduceRequest& start, long faces,
                                                   const std::function<void(const dn::ReduceRequest&)>& changed)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(qtr("Reduce Mesh"));
    auto* info = new QLabel(qtr("Selected meshes: %1 faces", faces), &dlg);
    auto* slider = new QSlider(Qt::Horizontal, &dlg);
    slider->setRange(1, 99);
    auto* percent = new QDoubleSpinBox(&dlg);
    percent->setRange(0.1, 99.9);
    percent->setDecimals(1);
    percent->setSuffix(QStringLiteral(" %"));
    auto* count = new QSpinBox(&dlg);
    count->setRange(4, int(std::min<long>(std::max<long>(faces, 4), 2000000000L)));
    const double startPercent = start.faces > 0 && faces > 0 ? 100.0 * double(start.faces) / double(faces) : start.percent;
    percent->setValue(std::clamp(startPercent, 0.1, 99.9));
    slider->setValue(int(std::lround(percent->value())));
    count->setValue(int(std::max(4.0, std::round(faces * percent->value() / 100.0))));
    auto* boundary = new QCheckBox(qtr("Keep boundary"), &dlg);
    boundary->setChecked(start.keepBoundary);
    boundary->setToolTip(qtr("The points on open edges stay where they are"));
    auto* creases = new QCheckBox(qtr("Keep creases"), &dlg);
    creases->setChecked(start.keepCreases);
    creases->setToolTip(qtr("The points on sharp edges (faces turning by more than 30 degrees) stay where they are"));

    auto* row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(percent);
    auto* form = new QFormLayout;
    form->addRow(info);
    form->addRow(qtr("Keep"), row);
    form->addRow(qtr("Face count"), count);
    form->addRow(QString(), boundary);
    form->addRow(QString(), creases);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    bool syncing = false;
    auto current = [&] {
        dn::ReduceRequest r;
        r.percent = percent->value();
        r.faces = count->value();
        r.keepBoundary = boundary->isChecked();
        r.keepCreases = creases->isChecked();
        return r;
    };
    // The preview waits for a short pause, so dragging the slider over a large mesh does not stall.
    QTimer pause;
    pause.setSingleShot(true);
    pause.setInterval(150);
    QObject::connect(&pause, &QTimer::timeout, &dlg, [&] {
        if (changed) changed(current());
    });
    QObject::connect(slider, &QSlider::valueChanged, &dlg, [&](int v) {
        if (syncing) return;
        syncing = true;
        percent->setValue(v);
        count->setValue(int(std::max(4.0, std::round(faces * v / 100.0))));
        syncing = false;
        pause.start();
    });
    QObject::connect(percent, &QDoubleSpinBox::valueChanged, &dlg, [&](double v) {
        if (syncing) return;
        syncing = true;
        slider->setValue(int(std::lround(v)));
        count->setValue(int(std::max(4.0, std::round(faces * v / 100.0))));
        syncing = false;
        pause.start();
    });
    QObject::connect(count, &QSpinBox::valueChanged, &dlg, [&](int v) {
        if (syncing) return;
        syncing = true;
        const double p = faces > 0 ? std::clamp(100.0 * v / double(faces), 0.1, 99.9) : 50.0;
        percent->setValue(p);
        slider->setValue(int(std::lround(p)));
        syncing = false;
        pause.start();
    });
    for (QCheckBox* c : {boundary, creases}) QObject::connect(c, &QCheckBox::toggled, &dlg, [&] { pause.start(); });

    auto* v = new QVBoxLayout(&dlg);
    v->addLayout(form);
    v->addWidget(buttons);
    if (changed) changed(current());  // the preview of the starting settings
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    return current();
}

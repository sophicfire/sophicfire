// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "QuadRemeshDialog.h"

#include <algorithm>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Language.h"

std::optional<dn::QuadRemeshSettings> QuadRemeshDialog::ask(QWidget* parent, const dn::QuadRemeshSettings& start, long faces,
                                                            const std::function<void(const dn::QuadRemeshSettings&)>& preview)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("QuadRemesh"));
    auto* info = new QLabel(qtr("Selected: %1 faces", faces), &dlg);
    auto* count = new QSpinBox(&dlg);
    count->setRange(8, 1000000);
    count->setSingleStep(100);
    count->setValue(start.targetQuads);
    auto* adaptive = new QSlider(Qt::Horizontal, &dlg);
    adaptive->setRange(0, 100);
    adaptive->setValue(int(start.adaptiveSize));
    auto* adaptiveText = new QLabel(QStringLiteral("%1 %").arg(adaptive->value()), &dlg);
    adaptiveText->setMinimumWidth(40);
    adaptive->setToolTip(qtr("How much smaller the quads get where the surface bends"));
    auto* hard = new QCheckBox(qtr("Detect hard edges"), &dlg);
    hard->setChecked(start.detectHardEdges);
    hard->setToolTip(qtr("Edges where faces meet at more than 30 degrees stay edges (creases in a SubD)"));
    auto* symmetry = new QComboBox(&dlg);
    symmetry->addItems({qtr("None"), QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z"), qtr("Auto")});
    symmetry->setCurrentIndex(std::clamp(start.symmetry, 0, dn::kQuadSymmetryAuto));
    symmetry->setToolTip(qtr("Remesh one side of the world plane across this axis and mirror it. Auto: when the object is the same on both sides"));
    auto* output = new QComboBox(&dlg);
    output->addItems({QStringLiteral("SubD"), qtr("Mesh")});
    output->setCurrentIndex(start.outputSubD ? 0 : 1);

    // Batch 18 (docs/commands/remesh_retopo.md): guide curves (picked with the objects), polygroups, painted density.
    auto* guides = new QLabel(qtr("Guide curves: %1 (select curves with the objects)", long(start.guides.size())), &dlg);
    auto* groups = new QCheckBox(qtr("Keep polygroups"), &dlg);
    groups->setChecked(start.keepPolygroups);
    groups->setToolTip(qtr("The borders between polygroups stay edges of the result"));
    auto* density = new QCheckBox(qtr("Use painted density"), &dlg);
    density->setChecked(start.densityPaint);
    density->setToolTip(qtr("Red painted areas get smaller quads, blue ones larger"));
    auto* row = new QHBoxLayout;
    row->addWidget(adaptive, 1);
    row->addWidget(adaptiveText);
    auto* form = new QFormLayout;
    form->addRow(info);
    form->addRow(qtr("Target quad count"), count);
    form->addRow(qtr("Adaptive size"), row);
    form->addRow(QString(), hard);
    form->addRow(qtr("Symmetry"), symmetry);
    form->addRow(qtr("Output"), output);
    form->addRow(guides);
    form->addRow(QString(), groups);
    form->addRow(QString(), density);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QPushButton* previewButton = buttons->addButton(qtr("Preview"), QDialogButtonBox::ActionRole);
    QPushButton* paintButton = buttons->addButton(qtr("Paint density..."), QDialogButtonBox::ActionRole);
    bool paint = false;
    QObject::connect(paintButton, &QPushButton::clicked, &dlg, [&] {
        paint = true;
        dlg.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(adaptive, &QSlider::valueChanged, &dlg, [adaptiveText](int v) { adaptiveText->setText(QStringLiteral("%1 %").arg(v)); });

    auto current = [&] {
        dn::QuadRemeshSettings s = start;
        s.targetQuads = count->value();
        s.adaptiveSize = adaptive->value();
        s.detectHardEdges = hard->isChecked();
        s.symmetry = symmetry->currentIndex();
        s.outputSubD = output->currentIndex() == 0;
        s.keepPolygroups = groups->isChecked();
        s.densityPaint = density->isChecked() || paint;
        s.paintRequested = paint;
        return s;
    };
    QObject::connect(previewButton, &QPushButton::clicked, &dlg, [&] {
        if (preview) preview(current());
    });

    auto* v = new QVBoxLayout(&dlg);
    v->addLayout(form);
    v->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    return current();
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TextObjectDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QVBoxLayout>

#include "Language.h"

namespace {
// The last settings used (docs/commands/text_object.md, item 6); the text itself starts empty each time.
TextSettings s_last = [] {
    TextSettings s;
    s.family = QStringLiteral("Helvetica");
    return s;
}();
}  // namespace

TextSettings TextObjectDialog::last() { return s_last; }

std::optional<TextSettings> TextObjectDialog::ask(QWidget* parent)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(qtr("Text Object"));
    auto* text = new QPlainTextEdit(&dlg);
    text->setPlaceholderText(qtr("Text (Enter for a new line)"));
    text->setMinimumSize(360, 110);
    auto* family = new QFontComboBox(&dlg);
    family->setCurrentFont(QFont(s_last.family));
    auto* bold = new QCheckBox(qtr("Bold"), &dlg);
    auto* italic = new QCheckBox(qtr("Italic"), &dlg);
    bold->setChecked(s_last.bold);
    italic->setChecked(s_last.italic);
    auto* height = new QDoubleSpinBox(&dlg);
    height->setRange(0.001, 1e6);
    height->setDecimals(3);
    height->setValue(s_last.height);
    auto* output = new QComboBox(&dlg);
    output->addItems({qtr("Curves"), qtr("Surfaces"), qtr("Solids")});
    output->setCurrentIndex(int(s_last.output));
    auto* thickness = new QDoubleSpinBox(&dlg);
    thickness->setRange(0.001, 1e6);
    thickness->setDecimals(3);
    thickness->setValue(s_last.thickness);
    thickness->setEnabled(s_last.output == dn::TextOutput::Solids);
    QObject::connect(output, &QComboBox::currentIndexChanged, thickness, [thickness](int i) { thickness->setEnabled(i == 2); });
    auto* align = new QComboBox(&dlg);
    align->addItems({qtr("Left"), qtr("Center"), qtr("Right")});
    align->setCurrentIndex(int(s_last.align));

    auto* style = new QHBoxLayout;
    style->addWidget(bold);
    style->addWidget(italic);
    style->addStretch(1);
    auto* form = new QFormLayout;
    form->addRow(qtr("Font"), family);
    form->addRow(QString(), style);
    form->addRow(qtr("Height"), height);
    form->addRow(QStringLiteral("Output"), output);
    form->addRow(qtr("Thickness"), thickness);
    form->addRow(qtr("Alignment"), align);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto* v = new QVBoxLayout(&dlg);
    v->addWidget(text);
    v->addLayout(form);
    v->addWidget(buttons);
    text->setFocus();
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    TextSettings s;
    s.text = text->toPlainText();
    s.family = family->currentFont().family();
    s.bold = bold->isChecked();
    s.italic = italic->isChecked();
    s.height = height->value();
    s.output = dn::TextOutput(output->currentIndex());
    s.thickness = thickness->value();
    s.align = TextSettings::Align(align->currentIndex());
    s_last = s;
    s_last.text.clear();
    return s;
}

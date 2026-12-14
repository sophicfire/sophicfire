// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AnnotationTextDialog.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "Language.h"

std::optional<dn::AnnotationRequest> AnnotationTextDialog::ask(QWidget* parent, const dn::AnnotationRequest& start)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QString::fromStdString(start.title));
    auto* text = new QPlainTextEdit(&dlg);
    text->setPlaceholderText(qtr("Text (Enter for a new line, ⌘Enter for OK)"));
    text->setMinimumSize(360, 110);
    text->setPlainText(QString::fromStdString(start.text));
    text->selectAll();
    auto* height = new QDoubleSpinBox(&dlg);
    height->setRange(0.001, 1e6);
    height->setDecimals(3);
    height->setValue(start.height);
    auto* form = new QFormLayout;
    if (start.heightShown) form->addRow(qtr("Height"), height);
    else height->hide();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    // OK is enabled only with some words.
    auto check = [&] { buttons->button(QDialogButtonBox::Ok)->setEnabled(!text->toPlainText().trimmed().isEmpty()); };
    QObject::connect(text, &QPlainTextEdit::textChanged, &dlg, check);
    check();
    // Cmd+Enter (or Ctrl+Enter) is OK: a plain Enter starts a new line.
    struct Keys : QObject {
        QDialog* d;
        explicit Keys(QDialog* dialog) : QObject(dialog), d(dialog) {}
        bool eventFilter(QObject*, QEvent* e) override
        {
            if (e->type() != QEvent::KeyPress) return false;
            auto* k = static_cast<QKeyEvent*>(e);
            if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && (k->modifiers() & Qt::ControlModifier)) {
                d->accept();
                return true;
            }
            return false;
        }
    };
    text->installEventFilter(new Keys(&dlg));
    auto* v = new QVBoxLayout(&dlg);
    v->addWidget(text);
    v->addLayout(form);
    v->addWidget(buttons);
    text->setFocus();
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    dn::AnnotationRequest out = start;
    out.text = text->toPlainText().toStdString();
    out.height = height->value();
    return out;
}

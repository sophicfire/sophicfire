// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71C: the "adjust the last step" panel (AdjustLastPanel.h).
#include "AdjustLastPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>

#include "Language.h"
#include "core/AdjustLast.h"

namespace {
constexpr int kPerRow = 3;  // values side by side, so the command area stays low
}

AdjustLastPanel::AdjustLastPanel(dn::AdjustLast& adjust, std::function<void(const QString&)> say, QWidget* parent)
    : QFrame(parent), m_adjust(adjust), m_say(std::move(say))
{
    setObjectName(QStringLiteral("AdjustLastPanel"));
    setFrameShape(QFrame::StyledPanel);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 3, 6, 3);
    v->setSpacing(2);
    auto* head = new QHBoxLayout;
    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    head->addWidget(m_title, 1);
    auto* close = new QToolButton(this);
    close->setText(QStringLiteral("×"));
    close->setAutoRaise(true);
    close->setToolTip(qtr("Close until the next step"));
    connect(close, &QToolButton::clicked, this, [this] {
        m_closed = true;
        hide();
    });
    head->addWidget(close);
    v->addLayout(head);
    m_rows = new QWidget(this);
    m_grid = new QGridLayout(m_rows);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(6);
    m_grid->setVerticalSpacing(2);
    v->addWidget(m_rows);
    hide();
}

void AdjustLastPanel::refresh()
{
    const dn::RunRecord* r = m_adjust.current();
    if (m_adjust.rerunning()) return;
    if (!r || m_adjust.values().empty()) {
        m_shownRevision = ~0ul;
        hide();
        return;
    }
    if (r->revision != m_shownRevision || r->name != m_shownName) {
        m_closed = false;  // a new step: shown again
        m_shownRevision = r->revision;
        m_shownName = r->name;
        build();
    }
    setVisible(!m_closed);
}

void AdjustLastPanel::build()
{
    while (QLayoutItem* item = m_grid->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->setObjectName(QString());  // not found again while it waits to be deleted
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    const dn::RunRecord* r = m_adjust.current();
    if (!r) return;
    m_title->setText(qtr("Adjust %1").arg(QString::fromStdString(r->name)));
    int i = 0;
    for (const dn::AdjustSlot& s : m_adjust.values()) {
        const QString key = QString::fromStdString(s.key);
        const int row = i / kPerRow, col = (i % kPerRow) * 2;
        ++i;
        auto* label = new QLabel(QString::fromStdString(s.label), m_rows);
        label->setToolTip(s.kind == dn::AdjustSlot::Kind::Answer ? qtr("Typed at the prompt \"%1\"").arg(QString::fromStdString(s.label))
                                                                 : qtr("Option %1").arg(key));
        m_grid->addWidget(label, row, col);
        if (!s.choices.empty()) {
            // Card 71F: an option with a fixed list of values (a node tool's choice) is a drop-down.
            auto* combo = new QComboBox(m_rows);
            combo->setObjectName(QStringLiteral("Value_") + key);
            for (const std::string& c : s.choices) combo->addItem(QString::fromStdString(c));
            combo->setCurrentText(QString::fromStdString(s.value));
            connect(combo, &QComboBox::currentTextChanged, this, [this, key](const QString& v) { commit(key, v); });
            m_grid->addWidget(combo, row, col + 1);
        } else if (s.yesNo) {
            auto* box = new QCheckBox(m_rows);
            box->setObjectName(QStringLiteral("Value_") + key);
            box->setChecked(QString::fromStdString(s.value).compare(QStringLiteral("Yes"), Qt::CaseInsensitive) == 0);
            connect(box, &QCheckBox::toggled, this, [this, key](bool on) { commit(key, on ? QStringLiteral("Yes") : QStringLiteral("No")); });
            m_grid->addWidget(box, row, col + 1);
        } else {
            auto* edit = new QLineEdit(QString::fromStdString(s.value), m_rows);
            edit->setObjectName(QStringLiteral("Value_") + key);
            edit->setMaximumWidth(s.number ? 80 : 140);
            const QString shown = edit->text();
            connect(edit, &QLineEdit::editingFinished, this, [this, key, edit, shown] {
                if (edit->text().trimmed() != shown) commit(key, edit->text().trimmed());
            });
            m_grid->addWidget(edit, row, col + 1);
        }
    }
}

void AdjustLastPanel::commit(const QString& key, const QString& value)
{
    const dn::AdjustLast::Result r = m_adjust.adjust({{key.toStdString(), value.toStdString()}});
    if (m_say) {
        if (!r.ok) m_say(QString::fromStdString(r.why));
        else if (!r.changed.empty())
            m_say(qtr("%1 adjusted: %2").arg(QString::fromStdString(r.command), QString::fromStdString(r.changed.front())) +
                  (r.viaHistory ? qtr(" (through its history)") : QString()));
    }
    // The rows are made again later (not inside the box's own signal).
    m_shownRevision = ~0ul;
    QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection);
    if (m_adjusted) m_adjusted();
}

bool AdjustLastPanel::editValue(const QString& key, const QString& value)
{
    const QString name = QStringLiteral("Value_") + key;
    if (auto* box = m_rows->findChild<QCheckBox*>(name)) {
        const bool on = value.compare(QStringLiteral("Yes"), Qt::CaseInsensitive) == 0 || value == u"1" ||
                        value.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
        if (box->isChecked() == on) return true;
        box->setChecked(on);
        return true;
    }
    if (auto* edit = m_rows->findChild<QLineEdit*>(name)) {
        edit->setText(value);
        emit edit->editingFinished();
        return true;
    }
    if (auto* combo = m_rows->findChild<QComboBox*>(name)) {  // card 71F
        const int i = combo->findText(value, Qt::MatchFixedString);
        if (i < 0) return false;
        combo->setCurrentIndex(i);
        return true;
    }
    return false;
}

QString AdjustLastPanel::shownValue(const QString& key) const
{
    const QString name = QStringLiteral("Value_") + key;
    if (auto* box = m_rows->findChild<QCheckBox*>(name)) return box->isChecked() ? QStringLiteral("Yes") : QStringLiteral("No");
    if (auto* edit = m_rows->findChild<QLineEdit*>(name)) return edit->text();
    if (auto* combo = m_rows->findChild<QComboBox*>(name)) return combo->currentText();  // card 71F
    return {};
}

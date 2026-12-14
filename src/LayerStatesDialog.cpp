// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LayerStatesDialog.h"
#include "Language.h"

#include <QHBoxLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/LayerTools.h"

LayerStatesDialog::LayerStatesDialog(dn::Document& doc, std::function<void(const QString&)> say, QWidget* parent)
    : QDialog(parent, Qt::Tool), m_doc(doc), m_say(std::move(say))
{
    setWindowTitle(qtr("Layer States"));
    setObjectName(QStringLiteral("LayerStates"));
    setModal(false);
    auto* v = new QVBoxLayout(this);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("LayerStatesList"));
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { restore(picked()); });
    v->addWidget(m_list, 1);
    auto* row = new QHBoxLayout;
    auto button = [&](const QString& text, const QString& shown, const std::function<void()>& run) {
        auto* b = new QPushButton(shown, this);
        b->setObjectName(QStringLiteral("LayerStates") + QString(text).remove(QStringLiteral("…")));
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        row->addWidget(b);
    };
    button(QStringLiteral("Save…"), qtr("Save…"), [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, qtr("Save Layer State"), qtr("Name"),
                                                   QLineEdit::Normal, picked(), &ok);
        if (ok) save(name.trimmed());
    });
    button(QStringLiteral("Restore"), qtr("Restore"), [this] { restore(picked()); });
    button(QStringLiteral("Rename…"), qtr("Rename…"), [this] {
        const QString from = picked();
        if (from.isEmpty()) return;
        bool ok = false;
        const QString to = QInputDialog::getText(this, qtr("Rename Layer State"), qtr("New name"),
                                                 QLineEdit::Normal, from, &ok);
        if (ok) rename(from, to.trimmed());
    });
    button(QStringLiteral("Delete"), qtr("Delete"), [this] { remove(picked()); });
    v->addLayout(row);
    resize(320, 260);
    refresh();
}

QString LayerStatesDialog::picked() const
{
    auto* it = m_list->currentItem();
    return it ? it->text() : QString();
}

void LayerStatesDialog::refresh()
{
    const QString keep = picked();
    m_list->clear();
    for (const dn::LayerState& s : m_doc.layerStates()) {
        m_list->addItem(QString::fromStdString(s.name));
        if (m_list->item(m_list->count() - 1)->text() == keep) m_list->setCurrentRow(m_list->count() - 1);
    }
}

bool LayerStatesDialog::save(const QString& name)
{
    std::string why;
    const bool ok = dn::saveLayerState(m_doc, name.toStdString(), &why);
    if (!ok) m_say(QString::fromStdString(why));
    else m_say(qtr("Layer state \"%1\" saved.", name));
    refresh();
    for (int r = 0; r < m_list->count(); ++r)
        if (m_list->item(r)->text().compare(name, Qt::CaseInsensitive) == 0) m_list->setCurrentRow(r);
    return ok;
}

bool LayerStatesDialog::restore(const QString& name)
{
    if (name.isEmpty()) return false;
    std::string why;
    bool ok = true;
    // One undo step (or part of the running command's).
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("LayerStateManager");
    ok = dn::restoreLayerState(m_doc, name.toStdString(), &why);
    if (own) m_doc.endUndo();
    m_say(ok ? qtr("Layer state \"%1\" restored.", name) : QString::fromStdString(why));
    return ok;
}

bool LayerStatesDialog::rename(const QString& name, const QString& to)
{
    std::string why;
    const bool ok = dn::renameLayerState(m_doc, name.toStdString(), to.toStdString(), &why);
    m_say(ok ? qtr("Layer state \"%1\" renamed \"%2\".", name, to) : QString::fromStdString(why));
    refresh();
    return ok;
}

bool LayerStatesDialog::remove(const QString& name)
{
    if (name.isEmpty()) return false;
    std::string why;
    const bool ok = dn::deleteLayerState(m_doc, name.toStdString(), &why);
    m_say(ok ? qtr("Layer state \"%1\" deleted.", name) : QString::fromStdString(why));
    refresh();
    return ok;
}

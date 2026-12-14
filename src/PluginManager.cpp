// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, plugins card (docs/commands/plugins.md): the Plugin Manager window. Our own words and layout.
#include "PluginManager.h"

#include <algorithm>

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Language.h"
#include "core/Plugins.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
const QColor kProblem(192, 32, 32);
}  // namespace

PluginManagerDialog::PluginManagerDialog(PluginManagerActions actions, QWidget* parent)
    : QDialog(parent), m_actions(std::move(actions))
{
    setObjectName(QStringLiteral("pluginManager"));
    setWindowTitle(qtr("Plugin Manager"));
    resize(640, 560);
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel(qtr("Plugins add commands and node kinds written in Python. They run in the computer's own python3, "
                                 "outside Sophicfire; their tier says what they may do through Sophicfire. Their Python code itself runs "
                                 "with your rights, so install only plugins you trust. Untick a plugin to turn it off."),
                             this);
    intro->setWordWrap(true);
    v->addWidget(intro);
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("pluginList"));
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({qtr("Plugin"), qtr("Version"), qtr("Tier"), qtr("Adds")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) m_tree->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_tree->setIconSize(QSize(20, 20));
    v->addWidget(m_tree, 1);
    m_folder = new QLabel(this);
    m_folder->setWordWrap(true);
    m_folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_folder);

    auto* row = new QHBoxLayout;
    auto* folder = new QPushButton(qtr("Install from Folder..."), this);
    folder->setToolTip(qtr("Copy a plugin's folder (one holding plugin.json) into the plugins folder."));
    auto* zip = new QPushButton(qtr("Install from Zip..."), this);
    zip->setToolTip(qtr("Unpack a .zip holding a plugin's folder into the plugins folder."));
    m_remove = new QPushButton(qtr("Remove"), this);
    m_remove->setToolTip(qtr("Move the selected plugin's folder to the Trash."));
    m_remove->setEnabled(false);
    row->addWidget(folder);
    row->addWidget(zip);
    row->addWidget(m_remove);
    row->addStretch();
    v->addLayout(row);
    auto* row2 = new QHBoxLayout;
    auto* reload = new QPushButton(qtr("Reload"), this);
    reload->setToolTip(qtr("Read the plugins folder again (new and changed plugins)."));
    auto* open = new QPushButton(qtr("Open Plugins Folder"), this);
    auto* nodes = new QPushButton(qtr("Node Packs..."), this);
    nodes->setToolTip(qtr("Every node kind by where it comes from, and the node packs (NodePluginList)."));
    auto* close = new QPushButton(qtr("Close"), this);
    row2->addWidget(reload);
    row2->addWidget(open);
    row2->addWidget(nodes);
    row2->addStretch();
    row2->addWidget(close);
    v->addLayout(row2);

    auto call = [this](const std::function<void()>& f) {
        if (f) f();
        refresh();
    };
    connect(folder, &QPushButton::clicked, this, [this, call] { call(m_actions.installFolder); });
    connect(zip, &QPushButton::clicked, this, [this, call] { call(m_actions.installZip); });
    connect(reload, &QPushButton::clicked, this, [this, call] { call(m_actions.reload); });
    connect(open, &QPushButton::clicked, this, [this] {
        if (m_actions.openFolder) m_actions.openFolder();
    });
    connect(nodes, &QPushButton::clicked, this, [this] {
        if (m_actions.openNodePacks) m_actions.openNodePacks();
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const QString id = currentId();
        if (!id.isEmpty() && m_actions.remove) m_actions.remove(id);
        refresh();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this] { selectionChanged(); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int column) {
        if (m_filling || column != 0 || it->parent()) return;
        const QString id = it->data(0, Qt::UserRole).toString();
        if (m_actions.setEnabled) m_actions.setEnabled(id, it->checkState(0) == Qt::Checked);
        // Filled again once the item has finished changing (refilling deletes it).
        QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection);
    });
    refresh();
}

QString PluginManagerDialog::currentId() const
{
    QTreeWidgetItem* it = m_tree->currentItem();
    while (it && it->parent()) it = it->parent();
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

void PluginManagerDialog::selectionChanged() { m_remove->setEnabled(!currentId().isEmpty()); }

void PluginManagerDialog::refresh()
{
    const QString keep = currentId();
    m_filling = true;
    m_tree->clear();
    using namespace dn::plugins;
    const auto& list = plugins();
    if (list.empty()) {
        auto* none = new QTreeWidgetItem(m_tree, {qtr("No plugins are installed. Install one from a folder or a .zip; "
                                                      "examples/plugins has an example.")});
        none->setFlags(Qt::ItemIsEnabled);
        none->setFirstColumnSpanned(true);
    }
    for (const Plugin& p : list) {
        const Manifest& m = p.manifest;
        QStringList adds;
        if (p.commands.size() == 1) adds << qtr("1 command");
        else if (!p.commands.empty()) adds << qtr("%1 commands", int(p.commands.size()));
        int kinds = 0;
        for (const dn::nodes::NodePack& np : dn::nodes::nodePacks())
            if (!p.nodePack.empty() && np.name == p.nodePack) kinds = int(np.kinds.size());
        if (kinds == 1) adds << qtr("1 node kind");
        else if (kinds) adds << qtr("%1 node kinds", kinds);
        auto* top = new QTreeWidgetItem(m_tree, {q(m.name), q(m.version), q(tierTitle(m.tier)), adds.join(QStringLiteral(", "))});
        top->setData(0, Qt::UserRole, q(m.id));
        top->setFlags(top->flags() | Qt::ItemIsUserCheckable);
        top->setCheckState(0, p.enabled ? Qt::Checked : Qt::Unchecked);
        top->setToolTip(0, q(m.id));
        top->setToolTip(2, q(tierSummary(m.tier)));
        QFont f = top->font(0);
        f.setBold(true);
        top->setFont(0, f);
        if (!p.loaded) {
            for (int c = 0; c < 4; ++c) top->setForeground(c, kProblem);
        } else if (!p.enabled) {
            for (int c = 0; c < 4; ++c) top->setForeground(c, QColor(140, 140, 140));
        }
        auto line = [&](const QString& text, const QColor& color = QColor()) {
            auto* it = new QTreeWidgetItem(top, {text});
            it->setFirstColumnSpanned(true);
            if (color.isValid()) it->setForeground(0, color);
            return it;
        };
        if (!m.description.empty()) line(q(m.description));
        if (!m.author.empty()) line(qtr("By %1", q(m.author)));
        line(qtr("Tier: %1. %2", q(tierTitle(m.tier)), q(tierSummary(m.tier))));
        for (const PluginCommand& c : m.commands) {
            if (std::find(p.commands.begin(), p.commands.end(), c.name) == p.commands.end()) continue;
            QStringList where;
            if (c.toolbar) where << qtr("Plugins tab");
            if (c.menu) where << qtr("Plugins menu");
            QTreeWidgetItem* it = line(qtr("Command %1 (%2)", q(c.name), where.isEmpty() ? qtr("typed only") : where.join(QStringLiteral(", "))));
            it->setToolTip(0, q(c.tooltip));
            if (!c.icon.empty()) it->setIcon(0, QIcon(QDir(q(p.folder)).filePath(q(c.icon))));
        }
        for (const dn::nodes::NodePack& np : dn::nodes::nodePacks())
            if (!p.nodePack.empty() && np.name == p.nodePack)
                for (const std::string& k : np.kinds) {
                    const dn::nodes::NodeKind* kind = dn::nodes::findKind(k);
                    line(qtr("Node %1", kind ? q(kind->name) : q(k)));
                }
        if (!m.minDnurbs.empty()) line(qtr("Needs Sophicfire %1 or newer", q(m.minDnurbs)));
        line(QDir::toNativeSeparators(q(p.folder)), QColor(110, 110, 110));
        for (const std::string& pr : p.problems) line(q(pr), kProblem);
        top->setExpanded(!p.problems.empty() || q(m.id) == keep);
        if (q(m.id) == keep) m_tree->setCurrentItem(top);
    }
    m_folder->setText(qtr("Plugins folder: %1", QDir::toNativeSeparators(m_actions.folder)));
    m_filling = false;
    selectionChanged();
}

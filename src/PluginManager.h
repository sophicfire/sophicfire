// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 23, plugins card (docs/commands/plugins.md): the Plugin Manager window (PlugInManager). Lists the installed
// plugins (core/Plugins.h) with a switch each, their version, tier and what they add; problems in red. Installs from a
// folder or a .zip, removes (to the Trash), reads the plugins folder again, opens it, and opens the node packs window.
// The window does the work through the callbacks; it reads the list itself from dn::plugins::plugins().

#include <QDialog>
#include <QString>
#include <functional>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

struct PluginManagerActions {
    std::function<void()> installFolder, installZip, reload, openFolder, openNodePacks;
    std::function<void(const QString& id)> remove;
    std::function<void(const QString& id, bool on)> setEnabled;
    QString folder;  // the plugins folder, shown at the bottom
};

class PluginManagerDialog : public QDialog {
public:
    PluginManagerDialog(PluginManagerActions actions, QWidget* parent = nullptr);
    // Fills the list again from dn::plugins::plugins() (after installing, removing, reloading).
    void refresh();
    QTreeWidget* tree() const { return m_tree; }
    // The id of the plugin the selected row belongs to (empty: none).
    QString currentId() const;

private:
    void selectionChanged();
    PluginManagerActions m_actions;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_folder = nullptr;
    QPushButton* m_remove = nullptr;
    bool m_filling = false;
};

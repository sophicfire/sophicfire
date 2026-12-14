// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, plugins card (docs/commands/plugins.md, section 5 rows 1, 4, 9): the Plugin Manager window's list, its switch
// and Remove, over a plugins folder holding the example plugin and a broken one. Called from the panel tests' main
// (tests/test_layers_panel.cpp). Running plugin commands is checked in the core tests (tests/test_plugins.cpp).
#include <QDir>
#include <QFile>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <cstdio>
#include <set>

#include "PluginManager.h"
#include "core/Plugins.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_plugin_manager.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void pluginManagerChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    namespace pl = dn::plugins;
    QTemporaryDir scratch;
    const QString folder = scratch.filePath(QStringLiteral("plugins"));
    CHECK(pl::installPlugin(DNURBS_SOURCE_DIR "/examples/plugins/random-points", folder.toStdString(), false) == "random-points");
    QDir().mkpath(folder + QStringLiteral("/broken"));
    QFile bad(folder + QStringLiteral("/broken/plugin.json"));
    CHECK(bad.open(QIODevice::WriteOnly));
    bad.write("{\"id\": \"Broken Id\", \"name\": \"Broken\", \"version\": \"1\"}");
    bad.close();
    std::set<std::string> off;
    pl::scanPlugins(folder.toStdString(), off, "0.0.1");

    QString switched, removed;
    bool switchedOn = true;
    PluginManagerActions a;
    a.folder = folder;
    a.setEnabled = [&](const QString& id, bool on) {
        switched = id;
        switchedOn = on;
        pl::setEnabled(id.toStdString(), on);
    };
    a.remove = [&](const QString& id) { removed = id; };
    PluginManagerDialog dlg(a);
    QTreeWidget* tree = dlg.tree();
    CHECK(tree->topLevelItemCount() == 2);
    QTreeWidgetItem* broken = nullptr;
    QTreeWidgetItem* rp = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = tree->topLevelItem(i);
        if (it->text(0) == QStringLiteral("Random Points")) rp = it;
        if (it->text(0) == QStringLiteral("Broken")) broken = it;
    }
    CHECK(rp && rp->text(1) == QStringLiteral("1.0.0") && rp->checkState(0) == Qt::Checked);
    CHECK(rp && rp->text(3).contains(QStringLiteral("1")));
    bool commandRow = false;
    for (int i = 0; rp && i < rp->childCount(); ++i)
        commandRow = commandRow || (rp->child(i)->text(0).contains(QStringLiteral("RandomPointsInBox")) && !rp->child(i)->icon(0).isNull());
    CHECK(commandRow);
    // The broken one: red, its problem listed under it.
    CHECK(broken && broken->foreground(0).color() == QColor(192, 32, 32) && broken->childCount() > 0);
    // Unticking turns it off through the window's callback; Remove names the selected plugin.
    rp->setCheckState(0, Qt::Unchecked);
    CHECK(switched == QStringLiteral("random-points") && !switchedOn);
    CHECK(pl::findPlugin("random-points") && !pl::findPlugin("random-points")->enabled);
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        if (tree->topLevelItem(i)->text(0) == QStringLiteral("Random Points")) tree->setCurrentItem(tree->topLevelItem(i)->child(0));
    CHECK(dlg.currentId() == QStringLiteral("random-points"));
    QPushButton* remove = nullptr;
    for (QPushButton* b : dlg.findChildren<QPushButton*>())
        if (b->text() == QStringLiteral("Remove")) remove = b;
    CHECK(remove && remove->isEnabled());
    if (remove) remove->click();
    CHECK(removed == QStringLiteral("random-points"));
    pl::scanPlugins(scratch.filePath(QStringLiteral("none")).toStdString(), off, "0.0.1");  // leave no plugins listed
}
